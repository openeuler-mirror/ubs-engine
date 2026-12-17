/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025. All rights reserved.
 
 * UBS RMRS is licensed under the Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *      http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#include "over_commit_fault_node_module.h"
#include <algorithm>
#include <future>
#include <limits>
#include <mutex>
#include <set>
#include "ubse_error.h"
#include "ubse_node_controller.h"
#include "OsHelper/OsHelper.h"
#include "collect_util.h"
#include "common_delete_func.h"
#include "fault_node_module.h"
#include "mem_borrow_executor.h"
#include "mempool_borrow_module.h"
#include "mp_configuration.h"
#include "mp_memory_info.h"
#include "over_commit_fault_management_handler.h"
#include "over_commit_fault_memid_module.h"
#include "over_commit_pid_fault_pipeline.h"
#include "over_commit_storage.h"
#include "process_mem_pid_manager_def.h"
#include "rmrs_resource_query.h"
#include "securec.h"

namespace mempooling {
using namespace ubse::mem::controller;
// 全局 pending 迁移状态表：借用成功但迁移失败的 PID
constexpr uint64_t KB_TO_B = 1024;
constexpr uint64_t MB_TO_KBYTES = 1024;
constexpr uint64_t NUM_TO_RATIO = 100;

// 远端借出方可控的字符串(如 debtInfo.name)记日志前清洗控制字符, 避免日志注入
static std::string SanitizeLogText(const std::string& str)
{
    std::string sanitized;
    sanitized.reserve(str.size());
    for (const char ch : str) {
        const auto c = static_cast<unsigned char>(ch);
        sanitized.push_back((c < 0x20 || c == 0x7f) ? ' ' : ch);
    }
    return sanitized;
}

MpResult OverCommitFaultNodeModule::ProcessBorrowOutNodeFault(const std::string& nodeId)
{
    LOG_DEBUG << "ProcessBorrowOutNodeFault start.";

    // 配置开关: PID粒度故障处理新路径
    if (MpConfiguration::GetInstance().GetPidFaultHandleEnabled()) {
        LOG_INFO << "PidFaultHandle enabled, entering PID-granularity path.";
        // Query阶段禁用的pid名单由PID流程带回，任一步失败统一恢复冷热流动
        std::unordered_map<std::string, std::vector<pid_t>> disabledPids;
        auto ret = PidFaultPipeline::ProcessBorrowOutNodeFaultByPid(nodeId, disabledPids);
        if (ret != MEM_POOLING_OK) {
            LOG_ERROR << "ProcessBorrowOutNodeFaultByPid failed.";
            for (const auto& [borrowInNodeId, pids] : disabledPids) {
                if (!pids.empty()) {
                    OverCommitFaultMemIdModule::Instance().EnableSmapProcessMigrateRpc(pids, borrowInNodeId);
                }
            }
        }
        return ret;
    }

    // 原有路径: 保持不变
    if (MpConfiguration::GetInstance().GetMpSceneType() == MpSceneType::VIRTUAL_SCENE &&
        MpConfiguration::GetInstance().GetMultiNumaScene() == true) {
        // 多numa场景+虚机场景
        auto ret = ProcessBorrowOutNodeFaultMultiNuma(nodeId);
        if (ret != MEM_POOLING_OK) {
            LOG_ERROR << "ProcessBorrowOutNodeFaultMultiNuma failed.";
            return ret;
        }
    } else {
        auto ret = ProcessBorrowOutNodeFaultByMemId(nodeId);
        if (ret != MEM_POOLING_OK) {
            LOG_ERROR << "ProcessBorrowOutNodeFaultByMemId failed.";
            return ret;
        }
        OverCommitFaultMemIdModule::Instance().ClearFaultBidBorrowedMap();
    }

    LOG_DEBUG << "ProcessBorrowOutNodeFault end.";
    return MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::ProcessBorrowOutNodeFaultByMemId(const std::string& nodeId)
{
    MpResult res = MEM_POOLING_OK;
    LOG_DEBUG << "ProcessBorrowOutNodeFaultByMemId start.";
    // 根据内存账本获取所有借入节点信息
    std::vector<UbseNumaMemoryDebtInfo> debtInfos;
    UbseResult retErrorCode = UbseGetNumaMemDebtInfoWithNode(nodeId, debtInfos);
    if (retErrorCode != UBSE_OK && retErrorCode != UBSE_MEMCONTROLLER_ERROR_PAR_SUCCESS) {
        LOG_WARN << "Get Debt failed , retErrorCode=" << static_cast<uint32_t>(retErrorCode) << ",nodeId=" << nodeId
                 << ".";
        return MEM_POOLING_ERROR;
    }
    // 如果借用记录是空的 说明不需要做任何处理 直接返回
    if (debtInfos.empty()) {
        LOG_WARN << "DebtInfos empty.";
        return res;
    }

    for (const auto& debt : debtInfos) {
        //  检查remoteNumaId是否有效
        if (debt.remoteNumaId <= 0) {
            LOG_WARN << "Invalid remoteNumaId=" << debt.remoteNumaId << ", skipping for fault node=" << nodeId
                     << ", borrowNodeId=" << debt.borrowNodeId << ".";
            continue;
        }

        // 处理gFaultNumaMap
        LOG_DEBUG << "Add FaultNuma, numaId=" << debt.remoteNumaId << ", nodeId=" << debt.borrowNodeId << ".";
        FaultNuma::Instance().AddFaultNuma(debt.borrowNodeId, static_cast<uint32_t>(debt.remoteNumaId));
    }

    MpResult result = MEM_POOLING_OK;
    int count{0};
    int errCount{0};
    // 执行借用 交给memId级别故障处理
    for (auto& debt : debtInfos) {
        if (debt.lentNodeId != nodeId) {
            continue;
        }

        if (debt.borrowMemId.empty()) {
            LOG_ERROR << "debt content is invalid, memId list is empty, borrowId=" << debt.name << ".";
            return res;
        }
        LOG_DEBUG << "Change to MemIdFaultManage, param_nid=" << debt.borrowNodeId
                  << ", param_memId=" << debt.borrowMemId[0] << ".";
        auto ret = OverCommitFaultMemIdModule::Instance().MemIdFaultManage(debt.borrowNodeId, debt.borrowMemId[0]);
        if (ret != MEM_POOLING_OK) {
            LOG_ERROR << "MemIdFaultManage failed, param_nid=" << debt.borrowNodeId
                      << ", param_memId=" << debt.borrowMemId[0] << ".";
            result = MEM_POOLING_ERROR;
            errCount++;
        }
        count++;
    }

    LOG_INFO << "Finished faultHandle, Print FaultNUma.";
    FaultNuma::Instance().PrintFaultNuma();
    if (result != MEM_POOLING_OK) {
        LOG_WARN << "ProcessBorrowOutNodeFaultByMemId failed, errCount=" << errCount << ", totalCount=" << count << ".";
        return MEM_POOLING_ERROR;
    }

    LOG_INFO << "ProcessBorrowOutNodeFaultByMemId Success, totalCount=" << count << ".";
    return res;
}

MpResult OverCommitFaultNodeModule::ProcessBorrowOutNodeFaultMultiNuma(const std::string& nodeId)
{
    MpResult res = MEM_POOLING_OK;
    LOG_DEBUG << "ProcessBorrowOutNodeFaultMultiNuma start.";

    // 查询账本信息
    std::vector<BorrowRecord> borrowRecords;
    MpResult ret = BorrowRecordHelper::Instance().CollectBorrowRecordsWithFault(nodeId, borrowRecords);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "CollectBorrowRecords failed.";
        return MEM_POOLING_ERROR;
    }

    // 如果借用记录是空的 说明不需要做任何处理 直接返回
    if (borrowRecords.empty()) {
        LOG_WARN << "DebtInfos empty.";
        return res;
    }

    // 获取所有故障的远端numa，并按借入节点分组，按序处理每个借入节点的每个远端numa
    ret = HandleFaultRemoteNumasPerBorrowNode(nodeId, borrowRecords);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "HandleFaultRemoteNumasPerBorrowNode failed.";
        return MEM_POOLING_ERROR;
    }

    LOG_DEBUG << "ProcessBorrowOutNodeFaultMultiNuma end.";

    return MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::HandleFaultRemoteNumasPerBorrowNode(const std::string& nodeId,
                                                                        const std::vector<BorrowRecord>& borrowRecords)
{
    LOG_DEBUG << "HandleFaultRemoteNumasPerBorrowNode start.";
    std::unordered_map<std::string, std::vector<BorrowRecord>> FaultRecordOfNodes; // key: nodeId, value: faultRecord

    // 获取所有故障的远端numa，并按借入节点分组
    for (auto& record : borrowRecords) {
        if (record.borrowRemoteNuma != -1) {
            FaultRecordOfNodes[record.borrowNode].push_back(record);
        }
    }

    // rpc到每个借入节点
    for (auto& faultRecord : FaultRecordOfNodes) {
        std::string borrowInNodeId = faultRecord.first;
        FaultRecordsInNode faultRecordsInNode{nodeId, faultRecord.second};
        LOG_WARN << "Begin rpc to node" << borrowInNodeId << " to process fault.";
        ubse::com::UbseComEndpoint endpoint_ms = {.moduleId = MP_MODULE_CODE,
                                                  .serviceId = message::OPCODE_OVER_COMMIT_FAULT_NUMA_PROCESS,
                                                  .address = borrowInNodeId};
        rmrs::serialize::RmrsOutStream builder;
        builder << faultRecordsInNode;
        UbseByteBuffer reqData = {
            .data = builder.GetBufferPointer(), .len = builder.GetSize(), .freeFunc = DefaultFreeFunc};

        uint32_t retHandler;
        uint32_t ret =
            UbseRpcSend(endpoint_ms, reqData, &retHandler,
                        mempooling::over_commit::OverCommitFaultManagementHandler::FaultNumaProcessResHandler);
        if (ret != MEM_POOLING_OK || retHandler != MEM_POOLING_OK) {
            LOG_ERROR << "Borrower node processing failed. "
                      << "nodeId=" << nodeId << ", rpc_ret=" << ret << ", handler_ret=" << retHandler << ".";
            return MEM_POOLING_ERROR;
        }
    }
    LOG_DEBUG << "HandleFaultRemoteNumasPerBorrowNode end.";
    return MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::GetVmListByRemoteNumaId(
    uint16_t remoteNumaId, std::vector<mempooling::exportV2::VmDomainInfo>& vmDomainInfos)
{
    std::vector<mempooling::exportV2::VmDomainInfo> vmDomainInfosRaw;

    MpResult ret = mempooling::exportV2::Exporter::GetVmInfoImmediately(vmDomainInfosRaw);
    if (MEM_POOLING_OK != ret) {
        LOG_ERROR << "[OverCommit][FaultManagement] GetVmInfoImmediately failed.";
        return MEM_POOLING_ERROR;
    }
    if (vmDomainInfosRaw.empty()) {
        LOG_DEBUG << "CurRemoteNode vm empty, numaId=" << remoteNumaId << ".";
        return MEM_POOLING_OK;
    }

    LOG_INFO << "Enter vmDomainInfos.";
    for (const mempooling::exportV2::VmDomainInfo& vmDomainInfo : vmDomainInfosRaw) {
        for (const auto& [_, numaInfo] : vmDomainInfo.numaInfo) {
            if (numaInfo.isLocal == false && numaInfo.numaId == remoteNumaId) {
                vmDomainInfos.push_back(vmDomainInfo);
                LOG_DEBUG << "Find vm=" << vmDomainInfo.metaData.name << " on remote numa " << remoteNumaId << ".";
                LOG_DEBUG << "VM detail is" << vmDomainInfo.ToString() << ".";
                break;
            }
        }
    }
    LOG_DEBUG << "vmDomainInfos size()=" << vmDomainInfos.size() << ".";
    return MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::BorrowMemoryByBorrowIds(const std::vector<BorrowRecord>& borrowRecords,
                                                            std::vector<RemoteNumaFault>& remoteNumas)
{
    LOG_DEBUG << "BorrowMemoryByBorrowIds start.";

    for (auto& record : borrowRecords) {
        SrcMemoryBorrowParam srcParam;
        srcParam.srcNid = record.borrowNode;
        srcParam.srcNumaId = record.borrowLocalNuma;
        srcParam.uid = record.uid;
        srcParam.username = record.username;
        uint16_t socketId = 0;
        MpResult retCode = MemManager::Instance().GetSocketId(srcParam.srcNid, srcParam.srcNumaId, socketId);
        if (retCode != MEM_POOLING_OK) {
            LOG_ERROR << "GetSocketId failed. ret=" << retCode << ".";
            return retCode;
        }

        srcParam.srcSocketId = static_cast<int16_t>(socketId);
        LOG_DEBUG << "GetSocketId success. socketId=" << srcParam.srcSocketId << ".";
        // KB转byte
        std::vector<uint64_t> borrowSizes{record.size * KB};

        // uds获取水线
        WaterMark waterMark;
        auto ret = OverCommitFaultMemIdModule::Instance().GetWaterMark(waterMark);
        if (ret != MEM_POOLING_OK) {
            LOG_ERROR << "GetWaterMark failed.";
            return MEM_POOLING_ERROR;
        }
        MemBorrowExecuteResult borrowExecuteResult;
        ret = MempoolBorrowModule::MemBorrowExecuteInOverCommit(
            srcParam, borrowSizes,
            mempooling::WaterMark({.highWaterMark = waterMark.highWaterMark, .lowWaterMark = waterMark.lowWaterMark}),
            borrowExecuteResult, true);
        LOG_DEBUG << "MemBorrowExecute Result=" << borrowExecuteResult.ToString() << ".";
        if (ret != MEM_POOLING_OK) {
            LOG_ERROR << "MemBorrowExecute failed. ret=" << ret << ".";
            continue;
        } else if (borrowExecuteResult.borrowIds.empty() || borrowExecuteResult.presentNumaId.empty()) {
            LOG_ERROR << "MemBorrowExecute mpResult is empty.";
            continue;
        }
        RemoteNumaFault remoteNUMA(record.borrowLocalNuma, borrowExecuteResult.presentNumaId[0], record.size, record);
        remoteNumas.push_back(remoteNUMA);
    }
    LOG_DEBUG << "BorrowMemoryByBorrowIds end.";
    return MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::CalculateRemainingQuotaOnFaultNuma(const mempooling::outinterface::VMInfo& vm)
{
    uint64_t actualUsage = vm.totalLocalUsedMem + vm.totalRemoteUsedMem;
    double maxBorrowDouble = actualUsage * (static_cast<double>(vm.ratio) / 100.0);
    uint64_t maxBorrow = static_cast<uint64_t>(maxBorrowDouble + 1);
    return maxBorrow;
}

MpResult OverCommitFaultNodeModule::GetVmRatioOnFaultNumaBySmap(
    const int16_t faultNumaId, std::unordered_map<pid_t, mempooling::outinterface::VMInfo>& vmInfos)
{
    LOG_DEBUG << "GetVmRatioOnFaultNumaBySmap start.";
    const auto smapQueryProcessConfig = mempooling::smap::SmapModule::GetSmapGetRemoteProcessesFunc();
    if (smapQueryProcessConfig == nullptr) {
        LOG_ERROR << "[Rebalance] smapQueryProcessConfig is null.";
        return MEM_POOLING_ERROR;
    }
    smap::ProcessPayload processPayload[MpSmapHelper::SMAP_QUERY_PID_NUM];
    int retLen = 0;
    // retLen长度不会超过MP_SMAP_QUERY_PID_NUM，不会越界
    auto ret = static_cast<MpResult>(
        smapQueryProcessConfig(faultNumaId, processPayload, MpSmapHelper::SMAP_QUERY_PID_NUM, &retLen));
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "Query config failed for NUMA=" << faultNumaId << ".";
        return MEM_POOLING_ERROR;
    }

    for (int i = 0; i < retLen; ++i) {
        const auto& n = processPayload[i];
        vmInfos[n.pid].ratio = n.ratio;
        LOG_DEBUG << "After get ratio from smap, vms details are " << vmInfos[n.pid].ToString();
    }
    LOG_DEBUG << "GetVmRatioOnFaultNumaBySmap end.";
    return MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::EvaculateVmsStrategy(
    const std::unordered_map<pid_t, mempooling::outinterface::VMInfo>& vmInfos,
    const std::vector<RemoteNumaFault>& remoteNumas, std::vector<mempooling::outinterface::VMResult>& vmResults)
{
    LOG_DEBUG << "EvaculateVmsStrategy start.";

    std::vector<std::pair<pid_t, uint64_t>> pid2RemainingQuotaMap;
    for (const auto& pair : vmInfos) {
        pid2RemainingQuotaMap.push_back(std::make_pair(pair.first, CalculateRemainingQuotaOnFaultNuma(pair.second)));
    }

    mempooling::outinterface::VMMemMigrateStrategy s;

    s.SortVmsByRemainingQuota(pid2RemainingQuotaMap);

    // 遍历pid2RemainingQuota，对每个pid逐一生成迁移策略（一个pid可生成多个迁移策略结果）
    for (auto& vm : pid2RemainingQuotaMap) {
        LOG_DEBUG << "VM pid=" << vm.first
                  << " start to generate migrate strategy, which's remainingQuota=" << vm.second << ".";

        if (vm.second == 0) {
            LOG_DEBUG << "VM pid=" << vm.first << "has Allocated All mem to Remote Num.";
            continue;
        }
        // 生成迁移策略
        // vm的剩余可迁出配额(remainingQuota)在生成策略时会被消费
        std::vector<mempooling::outinterface::RemoteNUMA> remoteNUMAsForVmStrategy;
        for (auto& remoteNumaTmp : remoteNumas) {
            mempooling::outinterface::RemoteNUMA remoteNUMA(remoteNumaTmp.remoteNumaId, remoteNumaTmp.borrowSize);
            remoteNUMAsForVmStrategy.push_back(remoteNUMA);
        }
        auto strategyReturnValue = s.AllocateMemoryToRemoteVm(vmInfos, remoteNUMAsForVmStrategy, vm, vmResults);
        if (strategyReturnValue == MEM_POOLING_ERROR) {
            LOG_ERROR << "Allocating mem to VM returns a failure. vmPid=" << vm.first << ".";
            return strategyReturnValue;
        }
    }

    if (vmResults.empty()) {
        LOG_ERROR << "vmResults is empty.";
        return MEM_POOLING_ERROR;
    }

    LOG_DEBUG << "EvaculateVmsStrategy end.";
    return MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::ReSetRemoteNumaInfo(const std::vector<RemoteNumaFault>& remoteNumas)
{
    LOG_DEBUG << "ReSetRemoteNumaInfo start.";

    if (remoteNumas.empty()) {
        LOG_ERROR << "RemoteNumas is empty.";
        return MEM_POOLING_ERROR;
    }

    // remoteNumas中带的账本都是本节点的账本，从账本中获取本节点Id
    std::string localNodeId = remoteNumas[0].borrowRecord.borrowNode;

    std::vector<BorrowRecord> borrowRecordsNew;
    auto ret = BorrowRecordHelper::Instance().CollectBorrowRecordsWithFault(localNodeId, borrowRecordsNew);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "Query borrow record failed. localNodeId=" << localNodeId << ".";
        return MEM_POOLING_ERROR;
    }

    std::unordered_set<uint16_t> localNumaIdSet;
    std::unordered_set<uint16_t> remoteNumaIdSet;

    // 筛出本地numaId
    for (auto& remoteNuma : remoteNumas) {
        localNumaIdSet.insert(remoteNuma.localNumaId);
        remoteNumaIdSet.insert(remoteNuma.remoteNumaId);
    }

    for (auto& localNumaId : localNumaIdSet) {
        std::unordered_map<uint16_t, uint64_t> remoteNumaMemMap;
        for (auto& borrowRecord : borrowRecordsNew) {
            if (borrowRecord.borrowLocalNuma == localNumaId) {
                remoteNumaMemMap[borrowRecord.borrowRemoteNuma] += borrowRecord.size;
            }
        }

        for (auto& remoteNuma : remoteNumaMemMap) {
            if (remoteNumaIdSet.find(remoteNuma.first) == remoteNumaIdSet.end()) {
                continue;
            }
            ret = SetSmapRemoteNumaInfoExec(localNumaId, remoteNuma.first, remoteNuma.second);
            if (ret != MEM_POOLING_OK) {
                LOG_ERROR << "SetSmapRemoteNumaInfoExec failed.";
                return ret;
            }
        }
    }
    LOG_DEBUG << "ReSetRemoteNumaInfo end.";
    return MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::EnablePidMigrate(int enable, int flags, std::vector<pid_t>& pids,
                                                     const std::vector<mempooling::outinterface::VMResult>& vmResults)
{
    LOG_DEBUG << "DisalbePidMigrate start.";

    int retSmap = MpSmapHelper::SmapEnableProcessMigrateHelper(pids.data(), pids.size(), enable, flags);
    if (MEM_POOLING_OK != static_cast<MpResult>(retSmap)) {
        LOG_ERROR << "SmapEnableProcessMigrateHelper faild enable=" << enable << ", retSmap=" << retSmap << ".";
        return MEM_POOLING_ERROR;
    } else {
        LOG_DEBUG << "SmapEnableProcessMigrateHelper Success. enable=" << enable << ".";
    }

    LOG_DEBUG << "DisalbePidMigrate end.";
    return MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::SmapMigrateRemoteToRemote(
    const int16_t& faultNumaId, const std::unordered_map<pid_t, mempooling::outinterface::VMInfo>& vmInfos,
    const std::vector<mempooling::outinterface::VMResult>& vmResults)
{
    LOG_DEBUG << "SmapMigrateRemoteToRemote start.";

    for (size_t i = 0; i < vmResults.size(); i++) {
        auto it = vmInfos.find(vmResults[i].pid);
        if (it == vmInfos.end()) {
            LOG_ERROR << "pid " << vmResults[i].pid << " not found in vmInfos";
            return MEM_POOLING_ERROR;
        }

        MigrateEscapeMsg msg;
        msg.count = 1;
        int msgIndex = 0;

        msg.payload[msgIndex].pid = vmResults[i].pid;
        msg.payload[msgIndex].srcNid = faultNumaId;
        msg.payload[msgIndex].destNid = vmResults[i].remoteNumaId;
        uint64_t usageMem = it->second.totalLocalUsedMem + it->second.totalRemoteUsedMem;
        uint64_t remoteNumaMem = vmResults[i].size;
        LOG_DEBUG << "The pid=" << vmResults[i].pid << " should migrate " << remoteNumaMem
                  << " byte to remoteNuma=" << vmResults[i].remoteNumaId << ".";
        if (usageMem == 0) {
            // 理论上不存在该情况，仅用来做防御
            LOG_ERROR << "The pid=" << vmResults[i].pid << " has no mem used, skip migrate.";
            continue;
        }
        msg.payload[msgIndex].ratio = static_cast<int>((static_cast<double>(remoteNumaMem) * 100.0) / usageMem);

        msg.payload[msgIndex].migrateMode = MIG_RATIO_MODE;

        MpResult retRemote = MpSmapHelper::SmapMigratePidMultiRemoteNumaHelperWithRetry(msg);
        if (MEM_POOLING_OK == retRemote) {
            LOG_DEBUG << "SmapMigratePidMultiRemoteNumaHelperWithRetry succeed.";
            continue;
        }
        std::vector<mempooling::exportV2::NumaInfo> numaInfos;
        auto ret = mempooling::exportV2::Exporter::GetNumaInfoImmediately(numaInfos);
        if (ret != MEM_POOLING_OK) {
            LOG_ERROR << "GetNumaInfoImmediately failed.";
            return MEM_POOLING_ERROR;
        }

        for (auto& numaInfo : numaInfos) {
            if (numaInfo.metaData.numaId == faultNumaId && numaInfo.metaData.isLocal != true) {
                LOG_INFO << "Fault remote numa=" << faultNumaId << "has alread returned.";
                return MEM_POOLING_OK;
            }
        }

        LOG_ERROR << "SmapMigratePidRemoteNumaHelper failed ret=" << retRemote << ".";
        return MEM_POOLING_ERROR;
    }

    LOG_DEBUG << "SmapMigrateRemoteToRemote end.";
    return MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::EvaculateVmsExecute(
    const int16_t& faultNumaId, const std::unordered_map<pid_t, mempooling::outinterface::VMInfo>& vmInfos,
    const std::vector<RemoteNumaFault> remoteNumas, const std::vector<mempooling::outinterface::VMResult>& vmResults)
{
    LOG_DEBUG << "EvaculateVmsExecute start.";

    // 0. 获取pid列表
    std::set<pid_t> pidSet;
    for (auto& vmResult : vmResults) {
        pidSet.insert(vmResult.pid);
    }
    std::vector<pid_t> pids(pidSet.begin(), pidSet.end());
    for (std::size_t i = 0; i < pids.size(); i++) {
        LOG_DEBUG << "Migrate Pids, index=" << i << ", pid=" << pids[i] << ".";
    }

    // 1. 调用远端pid迁移到远端接口，关闭pid级别冷热迁移，pids不会为空
    auto ret = EnablePidMigrate(0, 0, pids, vmResults);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "DisalbePidMigrate failed.";
        return MEM_POOLING_ERROR;
    }

    // 2. 执行pid级别远端迁远端
    ret = SmapMigrateRemoteToRemote(faultNumaId, vmInfos, vmResults); // 10G  10%
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "SmapMigrateRemoteToRemote failed.";
        return MEM_POOLING_ERROR;
    }

    //  3. 新节点 setRemoteNumaInfo                                   //  8G
    ret = ReSetRemoteNumaInfo(remoteNumas);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "ReSetRemoteNumaInfo failed.";
        return MEM_POOLING_ERROR;
    }

    // 4. 开启pid级别冷热流动
    ret = EnablePidMigrate(1, 0, pids, vmResults);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "EnablePidMigrate failed.";
        return MEM_POOLING_ERROR;
    }

    LOG_DEBUG << "EvaculateVmsExecute end.";
    return MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::EvaculateVmsStrategyByLocalNuma(
    const int16_t localNumaId, const std::unordered_map<pid_t, mempooling::outinterface::VMInfo>& vmInfos,
    const std::vector<RemoteNumaFault>& remoteNumas, std::vector<mempooling::outinterface::VMResult>& vmResults)
{
    LOG_DEBUG << "EvaculateVmsFromFaultNuma start.";
    LOG_DEBUG << "Begin generating strategy for localNumaId=" << localNumaId << ".";
    // 获取在localNumaId上的虚机信息
    std::unordered_map<pid_t, mempooling::outinterface::VMInfo> vmInfosOfLocalNuma;

    for (const auto& vmPair : vmInfos) {
        const auto& vmInfo = vmPair.second;

        for (const auto& numaInfo : vmInfo.metaNumaInfos) {
            if (numaInfo.isLocalNuma && numaInfo.numaId == localNumaId) {
                vmInfosOfLocalNuma.emplace(vmPair.first, vmInfo);
                break;
            }
        }
    }

    // 获取借入方为localNumaId上的账本信息
    std::vector<RemoteNumaFault> remoteNumasOnLocal;
    for (auto& remoteNuma : remoteNumas) {
        if (remoteNuma.localNumaId == localNumaId) {
            remoteNumasOnLocal.push_back(remoteNuma);
        }
    }

    auto ret = EvaculateVmsStrategy(vmInfosOfLocalNuma, remoteNumasOnLocal, vmResults);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "EvaculateVmsStrategy failed.";
        return MEM_POOLING_ERROR;
    }
    LOG_DEBUG << "EvaculateVmsFromFaultNuma end.";
    return MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::EvaculateVmsFromFaultNuma(
    const std::unordered_map<int16_t, std::set<int16_t>>& remoteNumaId2LocalNumaId, const int16_t faultNumaId,
    std::unordered_map<pid_t, mempooling::outinterface::VMInfo>& vmInfos, std::vector<RemoteNumaFault>& remoteNumas)
{
    LOG_DEBUG << "EvaculateVmsFromFaultNuma start.";

    // 1. 从smap中获取虚机在远端numa上的比例，该比例用于后续计算该虚机的可迁出配额
    auto ret = GetVmRatioOnFaultNumaBySmap(faultNumaId, vmInfos);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "GetVmRatioOnFaultNumaBySmap failed.";
        return MEM_POOLING_ERROR;
    }

    std::vector<mempooling::outinterface::VMResult> vmResults;

    auto it = remoteNumaId2LocalNumaId.find(faultNumaId);
    if (it == remoteNumaId2LocalNumaId.end()) {
        LOG_ERROR << "FaultNumaId=" << faultNumaId << " not found in remoteNumaId2LocalNumaId.";
        return MEM_POOLING_ERROR;
    }

    // 2. 按本地numa分组决策：每个虚机只有一个本地numa
    for (const auto& localNumaId : it->second) {
        std::vector<mempooling::outinterface::VMResult> vmResultsOfLocalNuma;
        ret = EvaculateVmsStrategyByLocalNuma(localNumaId, vmInfos, remoteNumas, vmResultsOfLocalNuma);
        if (ret != MEM_POOLING_OK) {
            LOG_ERROR << "EvaculateVmsStrategyByLocalNuma failed.";
            return MEM_POOLING_ERROR;
        }
        vmResults.insert(vmResults.end(), vmResultsOfLocalNuma.begin(), vmResultsOfLocalNuma.end());
    }

    for (auto& vmResult : vmResults) {
        LOG_DEBUG << "Vm strategy results are " << vmResult.ToString();
    }

    // 3. 决策虽然是分开的，但是执行同时进行
    ret = EvaculateVmsExecute(faultNumaId, vmInfos, remoteNumas, vmResults);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "EvaculateVmsExecute failed.";
        return MEM_POOLING_ERROR;
    }

    LOG_DEBUG << "EvaculateVmsFromFaultNuma end.";
    return MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::ConvertVminfoFormat(
    const std::vector<mempooling::exportV2::VmDomainInfo>& vmDomainInfos,
    std::unordered_map<pid_t, mempooling::outinterface::VMInfo>& vmInfos)
{
    for (const auto& vmDomainInfo : vmDomainInfos) {
        mempooling::outinterface::VMInfo vmInfo;
        vmInfo.pid = vmDomainInfo.metaData.pid;
        for (auto& numaInfo : vmDomainInfo.numaInfo) {
            mempooling::MetaNumaInfo metaNumaInfo;
            metaNumaInfo.numaId = numaInfo.first;
            metaNumaInfo.isLocalNuma = numaInfo.second.isLocal;
            metaNumaInfo.numaUsedMem = numaInfo.second.usedMem;
            metaNumaInfo.socketId = numaInfo.second.socketId;
            if (metaNumaInfo.isLocalNuma) {
                vmInfo.totalLocalUsedMem += metaNumaInfo.numaUsedMem;
            } else {
                vmInfo.totalRemoteUsedMem += metaNumaInfo.numaUsedMem;
            }
            vmInfo.metaNumaInfos.push_back(metaNumaInfo);
        }
        vmInfos[vmInfo.pid] = vmInfo;
        LOG_DEBUG << "Vm detail is " << vmInfo.ToString();
    }

    return MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::ExecuteFaultMemoryBorrow(const std::vector<BorrowRecord>& borrowRecords,
                                                             std::vector<RemoteNumaFault>& remoteNumas)
{
    LOG_DEBUG << "ExecuteFaultMemoryBorrow start.";
    // 1. 基于borrowId借内存
    auto ret = BorrowMemoryByBorrowIds(borrowRecords, remoteNumas);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "BorrowMemoryByBorrowIds failed, ret=" << ret << ".";
        return MEM_POOLING_ERROR;
    }
    // 1.1 借用到的远端numa列表，如果为空，失败
    if (remoteNumas.empty()) {
        LOG_ERROR << "No memory was borrowed and the fault handling failed.";
        return MEM_POOLING_ERROR;
    }

    // 2. 将借来的内存分大页
    if (MpConfiguration::GetInstance().GetPageType() == PageType::PAGE_2M) {
        std::vector<uint64_t> remoteNumaIds;
        std::vector<uint64_t> borrowSizes;
        for (auto remoteNuma : remoteNumas) {
            remoteNumaIds.push_back(remoteNuma.remoteNumaId);
            borrowSizes.push_back(remoteNuma.borrowSize * KB);
        }
        LOG_INFO << "Param remoteNumaIds[0] = " << remoteNumaIds[0];
        LOG_INFO << "Param borrowSizes[0] = " << borrowSizes[0] << "Byte";
        MpResult retAllocate = MpSmapHelper::GetInstance().AllocateHugePages(remoteNumaIds, borrowSizes);
        if (retAllocate != MEM_POOLING_OK) {
            LOG_ERROR << "AllocateHugePages Failed.";
            return MEM_POOLING_ERROR;
        }
        LOG_INFO << "AllocateHugePages Success.";
    }
    LOG_DEBUG << "ExecuteFaultMemoryBorrow end.";
    return MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::ReturnFaultRemoteNumaMemory(const int16_t faultNumaId,
                                                                const std::vector<BorrowRecord>& borrowRecords,
                                                                const std::vector<RemoteNumaFault>& remoteNumas)
{
    LOG_DEBUG << "ReturnFaultRemoteNumaMemory start.";
    // key : localNumaId, value: the localNuma used mem in faultNumaId
    std::unordered_map<int16_t, uint64_t> localNumaId2RemoteSize;
    for (auto& record : borrowRecords) {
        uint64_t newSize = localNumaId2RemoteSize[record.borrowLocalNuma] + record.size;
        if (newSize < localNumaId2RemoteSize[record.borrowLocalNuma]) {
            LOG_ERROR << "LocalNumaId2RemoteSize overflow, localNumaId=" << record.borrowLocalNuma << ".";
            return MEM_POOLING_ERROR;
        }
        localNumaId2RemoteSize[record.borrowLocalNuma] = newSize;
    }

    // 重新set远端使用量
    for (auto& remoteNuma : remoteNumas) {
        if (remoteNuma.borrowRecord.size > localNumaId2RemoteSize[remoteNuma.localNumaId]) {
            LOG_ERROR << "LocalNumaId2RemoteSize underflow, localNumaId=" << remoteNuma.localNumaId << ".";
            localNumaId2RemoteSize[remoteNuma.localNumaId] = 0;
        } else {
            localNumaId2RemoteSize[remoteNuma.localNumaId] -= remoteNuma.borrowRecord.size;
        }
    }

    for (auto& record : localNumaId2RemoteSize) {
        LOG_DEBUG << "LocalNumaId=" << record.first << ", remoteSize=" << record.second;
        auto ret = SetSmapRemoteNumaInfoExec(record.first, faultNumaId, record.second);
        if (ret != MEM_POOLING_OK) {
            LOG_ERROR << "SetSmapRemoteNumaInfoExec failed, ret=" << ret << ".";
            return MEM_POOLING_ERROR;
        }
    }

    MpResult finalRet = MEM_POOLING_OK;
    for (auto& remoteNuma : remoteNumas) {
        LOG_DEBUG << "Begin to free BorrowId=" << remoteNuma.borrowRecord.name;
        MpResult ret = MemBorrowExecutor::Instance().MemFreeWithOps(remoteNuma.borrowRecord.name, true, true, true);
        if (ret != MEM_POOLING_OK) {
            LOG_ERROR << "MemFreeWithOps failed, ret=" << ret << ", borrowId=" << remoteNuma.borrowRecord.name << ".";
            finalRet = MEM_POOLING_ERROR;
            // 故障场景下继续归还，不中断
        }
    }
    LOG_DEBUG << "ReturnFaultRemoteNumaMemory end.";
    return finalRet;
}

MpResult OverCommitFaultNodeModule::BorrowIdGroupProcess(
    const std::unordered_map<int16_t, std::set<int16_t>>& remoteNumaId2LocalNumaId, const int16_t faultNumaId,
    const std::vector<BorrowRecord>& borrowRecords,
    std::unordered_map<pid_t, mempooling::outinterface::VMInfo>& vmInfos)
{
    LOG_DEBUG << "BorrowIdGroupProcess start.";
    std::vector<RemoteNumaFault> remoteNumas;
    // 0. 先调Ubturbo，禁用冷热流动, 如果失败，也不借内存了
    vector<pid_t> pids;
    for (auto pid : vmInfos) {
        pids.push_back(pid.first);
    }
    // 防御性编程，实际上调用链保证了pids非空
    if (pids.empty()) {
        LOG_ERROR << "No pids found in vmInfos, skip SmapEnableProcessMigrateHelper.";
        return MEM_POOLING_ERROR;
    }
    auto ret = MpSmapHelper::SmapEnableProcessMigrateHelper(pids.data(), pids.size(), 0, 0);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "Failed to disable smap pid migrate.";
        return MEM_POOLING_ERROR;
    }
    if (PidSmapEnableCompleted::Instance().Update(pids) != MEM_POOLING_OK) {
        UBSE_LOGGER_ERROR(MP_MODULE_NAME, MP_MODULE_CODE) << "RemoteNumaMigrate, PidSmapEnable update failed.";
        return MEM_POOLING_ERROR;
    }

    // 1. 根据故障numa上的借用记录，新借来相同借入方、大小、用户的内存
    ret = ExecuteFaultMemoryBorrow(borrowRecords, remoteNumas);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "ExecuteFaultMemoryBorrow failed, ret=" << ret << ".";
        MpSmapHelper::RollBackSmapEnablePids(pids);
        return MEM_POOLING_ERROR;
    }

    // 2. 则将虚机挪到借来的内存上，直到任一方资源耗尽
    ret = EvaculateVmsFromFaultNuma(remoteNumaId2LocalNumaId, faultNumaId, vmInfos, remoteNumas);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "EvaculateVmsFromFaultNuma failed, ret=" << ret << ".";
        MpSmapHelper::RollBackSmapEnablePids(pids);
        return MEM_POOLING_ERROR;
    }

    // 3. 将故障numa的所有内存归还
    ret = ReturnFaultRemoteNumaMemory(faultNumaId, borrowRecords, remoteNumas);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "ReturnFaultRemoteNumaMemory failed, ret=" << ret << ".";
        return MEM_POOLING_ERROR;
    }
    LOG_DEBUG << "BorrowIdGroupProcess end.";
    return MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::RemovePidsOnRemoteNuma(int16_t remoteNumaId)
{
    const auto smapQueryProcessConfig = mempooling::smap::SmapModule::GetSmapGetRemoteProcessesFunc();
    if (smapQueryProcessConfig == nullptr) {
        LOG_WARN << "smapQueryProcessConfig is null, continue returning memory.";
        return MEM_POOLING_OK;
    }

    smap::ProcessPayload processPayload[MpSmapHelper::SMAP_QUERY_PID_NUM];
    int retLen = 0;
    auto smapRet = smapQueryProcessConfig(remoteNumaId, processPayload, MpSmapHelper::SMAP_QUERY_PID_NUM, &retLen);
    if (smapRet != MEM_POOLING_OK) {
        LOG_WARN << "smapQueryProcessConfig failed for numa " << remoteNumaId << ", ret=" << smapRet
                 << ", continue returning memory.";
        return MEM_POOLING_OK;
    }

    if (retLen <= 0) {
        return MEM_POOLING_OK;
    }
    MpResult ret = MEM_POOLING_OK;
    std::vector<pid_t> pidsToRemove;
    for (int i = 0; i < retLen; ++i) {
        uint8_t migrateMode = processPayload[i].migrateMode;
        if ((processPayload[i].ratio > 0 && migrateMode == static_cast<uint8_t>(MIG_RATIO_MODE)) ||
            (processPayload[i].memSize > 0 && migrateMode == static_cast<uint8_t>(MIG_MEMSIZE_MODE))) {
            LOG_ERROR << "Detected pid " << processPayload[i].pid << " remotesize > 0.";
            ret = MEM_POOLING_ERROR;
        } else {
            pidsToRemove.push_back(processPayload[i].pid);
        }
    }
    LOG_INFO << "Found " << pidsToRemove.size() << " pids on remote numa " << remoteNumaId
             << ", removing before return.";
    (void)MpSmapHelper::SmapRemovePidsHelper(pidsToRemove, remoteNumaId);
    return ret;
}

MpResult OverCommitFaultNodeModule::ProcessSingleFaultRemoteNuma(
    const std::pair<const int16_t, std::vector<BorrowRecord>>& remoteNumaPair,
    const std::unordered_map<int16_t, std::set<int16_t>>& remoteNumaId2LocalNumaId)
{
    LOG_DEBUG << "ProcessSingleFaultRemoteNuma start.";
    std::vector<mempooling::exportV2::VmDomainInfo> vmDomainInfos;
    MpResult ret = GetVmListByRemoteNumaId(remoteNumaPair.first, vmDomainInfos);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "GetVmListByRemoteNumaId failed.";
        return MEM_POOLING_ERROR;
    }
    // 2.1 如果这个远端numa上没有虚机，则直接归还这个远端
    if (vmDomainInfos.empty()) {
        LOG_DEBUG << "There is no vm in remote numa" << remoteNumaPair.first << ", begin to free memory.";
        if (RemovePidsOnRemoteNuma(remoteNumaPair.first) != MEM_POOLING_OK) {
            LOG_ERROR << "RemovePidsOnRemoteNuma Failed.";
            return MEM_POOLING_ERROR;
        }
        for (auto& record : remoteNumaPair.second) {
            MpResult ret = MemBorrowExecutor::Instance().MemFreeWithOps(record.name, true, false, true);
            if (ret != MEM_POOLING_OK) {
                LOG_ERROR << "MemFreeWithOps failed, ret=" << ret << ", borrowId=" << record.name << ".";
                return MEM_POOLING_ERROR;
            }
        }
        return MEM_POOLING_OK;
    }
    // 2.2 否则继续进行故障处理
    std::unordered_map<pid_t, mempooling::outinterface::VMInfo> vmInfos;
    ret = ConvertVminfoFormat(vmDomainInfos, vmInfos);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "ConvertVminfoFormat failed, ret=" << ret << ".";
        return MEM_POOLING_ERROR;
    }
    ret = BorrowIdGroupProcess(remoteNumaId2LocalNumaId, remoteNumaPair.first, remoteNumaPair.second, vmInfos);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "BorrowIdGroupProcess failed, ret=" << ret << ".";
        return MEM_POOLING_ERROR;
    }
    LOG_DEBUG << "ProcessSingleFaultRemoteNuma end.";
    return MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::BorrowInNodeProcess(const FaultRecordsInNode& faultRecordsInNode)
{
    LOG_DEBUG << "BorrowInNodeProcess start.";

    // key: remoteNumaId, value: borrowRecords
    std::unordered_map<int16_t, std::vector<BorrowRecord>> remoteNumaId2RecordMap;
    // key: remoteNumaId, value: localNumaId
    std::unordered_map<int16_t, std::set<int16_t>> remoteNumaId2LocalNumaId;
    // 1. 获取每个远端numa的借用记录、本地numa
    for (auto& record : faultRecordsInNode.faultRecords) {
        remoteNumaId2RecordMap[record.borrowRemoteNuma].push_back(record);
        remoteNumaId2LocalNumaId[record.borrowRemoteNuma].insert(record.borrowLocalNuma);
    }
    MpResult res = MEM_POOLING_OK;
    // 2. 遍历每个远端numa，获取与该远端numa相关的虚机信息
    for (auto& remoteNumaPair : remoteNumaId2RecordMap) {
        auto ret = ProcessSingleFaultRemoteNuma(remoteNumaPair, remoteNumaId2LocalNumaId);
        if (ret != MEM_POOLING_OK) {
            LOG_ERROR << "ProcessSingleFaultRemoteNuma failed, remoteNumaId=" << remoteNumaPair.first
                      << ", ret=" << ret;
            // 故障场景下继续处理
            res = MEM_POOLING_ERROR;
        }
        MpResult retBorrowIdInFaultProcess = BorrowIdInFaultProcess::Instance().Clear();
        if (retBorrowIdInFaultProcess != MEM_POOLING_OK) {
            UBSE_LOGGER_ERROR(MP_MODULE_NAME, MP_MODULE_CODE)
                << "[MemReturn] Clear fault process borrowId failed. ret=" << retBorrowIdInFaultProcess << ".";
        }
    }
    LOG_DEBUG << "BorrowInNodeProcess end.";
    return res;
}

BorrowRecord ConvertDebtInfoToBorrowRecord(const UbseNumaMemoryDebtInfo& debtInfo, ProcessMemUsrInfo& usrInfo)
{
    BorrowRecord record;
    // 结构体默认 borrowLocalNuma=0 会误判为本地 NUMA 0，未知来源必须用 -1 表示
    record.borrowLocalNuma = -1;
    record.name = debtInfo.name;
    record.size = debtInfo.size;
    record.borrowNode = debtInfo.borrowNodeId;
    record.borrowMemId = debtInfo.borrowMemId;
    record.lentNode = debtInfo.lentNodeId;
    record.lentMemId = debtInfo.lentMemId;
    if (debtInfo.remoteNumaId < -1 || debtInfo.remoteNumaId > INT16_MAX) {
        LOG_ERROR << "Invalid remote NUMA id: " << debtInfo.remoteNumaId;
        record.borrowRemoteNuma = -1;
    } else {
        record.borrowRemoteNuma = static_cast<int16_t>(debtInfo.remoteNumaId);
    }
    record.uid = debtInfo.uid;
    record.username = debtInfo.username;

    if (!debtInfo.borrowSocketIdList.empty()) {
        record.borrowSocketId = static_cast<uint16_t>(debtInfo.borrowSocketIdList[0]);
    }
    if (!debtInfo.lentSocketIdList.empty()) {
        record.lentSocketId = static_cast<uint16_t>(debtInfo.lentSocketIdList[0]);
    }

    if (!debtInfo.lentNumaIdList.empty() && !debtInfo.lentNumaSizeList.empty()) {
        size_t numaCount = std::min(debtInfo.lentNumaIdList.size(), debtInfo.lentNumaSizeList.size());
        for (size_t i = 0; i < numaCount; ++i) {
            LentNuma numa;
            numa.numaId = debtInfo.lentNumaIdList[i];
            numa.lentSize = debtInfo.lentNumaSizeList[i];
            record.lentNuma.push_back(numa);
        }
    }

    // 借用侧本地 NUMA（srcNuma）在账本创建时已写入 usrInfo，此处只解析一次并回填到聚合账本；
    // 仅在 IsValidBorrowIdFormat(pluginId == PROCESS_MEM) 的债务上调用，读取安全。
    // 解析失败或值越界时保持 -1（未知），避免截断成看似合法的 NUMA。
    usrInfo = {};
    if (memcpy_s(&usrInfo, sizeof(usrInfo), debtInfo.usrInfo, sizeof(ProcessMemUsrInfo)) == EOK) {
        if (usrInfo.srcNuma >= -1 && usrInfo.srcNuma <= std::numeric_limits<int16_t>::max()) {
            record.borrowLocalNuma = static_cast<int16_t>(usrInfo.srcNuma);
        } else {
            LOG_WARN << "[FaultManager][Simplified] invalid usrInfo.srcNuma=" << usrInfo.srcNuma
                     << ", keep unknown(-1), debt=" << SanitizeLogText(debtInfo.name) << ".";
        }
    }

    return record;
}

MpResult AggregatePidBorrowRecords(const std::vector<UbseNumaMemoryDebtInfo>& debtInfos,
                                   std::unordered_map<pid_t, std::vector<BorrowRecord>>& pidBorrowMap,
                                   std::unordered_map<pid_t, int64_t>& pidStartTimeMap)
{
    if (debtInfos.empty()) {
        LOG_WARN << "[FaultManager] AggregatePidBorrowRecords: debtInfos empty.";
        return MEM_POOLING_OK;
    }

    for (const auto& debtInfo : debtInfos) {
        if (!MemBorrowExecutor::IsValidBorrowIdFormat(debtInfo)) {
            LOG_WARN << "[FaultManager][Simplified] Skipping debt with invalid borrowId format: "
                     << SanitizeLogText(debtInfo.name) << ".";
            continue;
        }

        ProcessMemUsrInfo usrInfo{};
        BorrowRecord record = ConvertDebtInfoToBorrowRecord(debtInfo, usrInfo);

        pid_t pid = static_cast<pid_t>(usrInfo.pid);
        pidBorrowMap[pid].push_back(record);
        pidStartTimeMap[pid] = usrInfo.startTime;
    }

    for (auto& entry : pidBorrowMap) {
        std::sort(entry.second.begin(), entry.second.end(),
                  [](const BorrowRecord& a, const BorrowRecord& b) { return a.size > b.size; });
    }

    return MEM_POOLING_OK;
}

bool CollectPidBorrowInfo(const std::vector<BorrowRecord>& records, PidBorrowContext& ctx)
{
    if (records.empty()) {
        return false;
    }

    for (const auto& record : records) {
        ctx.oldBorrowIds.push_back(record.name);
        if (record.borrowRemoteNuma >= 0) {
            uint16_t numaId = static_cast<uint16_t>(record.borrowRemoteNuma);
            ctx.remoteNumaIds.push_back(numaId);
            ctx.remoteNumaSizeMap[numaId] += record.size;
            ctx.numaToBorrowIds[numaId].push_back(record.name);
        }
        if (ctx.borrowNodeId.empty()) {
            ctx.borrowNodeId = record.borrowNode;
            ctx.borrowSocketId = record.borrowSocketId;
            ctx.uid = record.uid;
            ctx.username = record.username;
        } else if (ctx.borrowNodeId != record.borrowNode || ctx.uid != record.uid) {
            LOG_WARN << "[FaultManager][Simplified] Inconsistent borrow info for pid=" << ctx.pid
                     << ", expected nodeId=" << ctx.borrowNodeId << " uid=" << ctx.uid
                     << ", got nodeId=" << record.borrowNode << " uid=" << record.uid << ".";
        }
    }

    if (ctx.borrowNodeId.empty()) {
        LOG_ERROR << "[FaultManager][Simplified] Invalid borrowNodeId for pid=" << ctx.pid << ".";
        return false;
    }
    return true;
}

BorrowForPidResult ExecuteBorrowForPid(const PidBorrowContext& ctx)
{
    BorrowForPidResult result;
    SrcMemoryBorrowParam srcParam;
    srcParam.srcNid = ctx.borrowNodeId;
    srcParam.srcSocketId = ctx.borrowSocketId;
    srcParam.uid = ctx.uid;
    srcParam.username = ctx.username;

    WaterMark waterMark;
    auto waterMarkRet = OverCommitFaultMemIdModule::Instance().GetWaterMark(waterMark);
    if (waterMarkRet != MEM_POOLING_OK) {
        LOG_ERROR << "[FaultManager][Simplified] GetWaterMark failed for pid=" << ctx.pid << ".";
        result.status = MEM_POOLING_FAULT_BORROW_MEM_ERROR;
        return result;
    }
    auto waterMarkVal =
        mempooling::WaterMark({.highWaterMark = waterMark.highWaterMark, .lowWaterMark = waterMark.lowWaterMark});
    MemBorrowExecuteResult borrowExecuteResult;
    ProcessMemUsrInfo processMemUsrInfo = {
        .pluginId = UsrInfoPluginType::PROCESS_MEM, .pid = ctx.pid, .startTime = ctx.startTime};

    // 量纲路径：主节点已决策 (node,socket,size) 拆分；
    // 空决策或存在 lendSizeKB==0 的目标（无量纲）时直接失败，不回退 legacy 借用
    const bool hasDimensionedTargets =
        !ctx.allocLendTargets.empty() &&
        std::all_of(ctx.allocLendTargets.begin(), ctx.allocLendTargets.end(),
                    [](const SimplifiedFaultPidAllocTarget& t) { return t.lendSizeKB > 0; });
    if (hasDimensionedTargets) {
        // 按 srcFaultNumaId 分组构建 FaultBorrowSplit 列表
        std::vector<FaultBorrowSplit> splits;
        splits.reserve(ctx.allocLendTargets.size());
        // 校验每组 sum vs remoteNumaSizeMap
        std::unordered_map<uint16_t, uint64_t> splitSum;
        for (const auto& target : ctx.allocLendTargets) {
            splits.push_back({target.srcFaultNumaId, target.lendNodeId, target.lendSocketId,
                              target.lendSizeKB * KB_TO_B, target.srcNuma}); // KB→字节
            splitSum[target.srcFaultNumaId] += target.lendSizeKB;
        }
        bool sumMismatch = false;
        for (const auto& [oldNumaId, sumKB] : splitSum) {
            auto expectedIt = ctx.remoteNumaSizeMap.find(oldNumaId);
            uint64_t expectedKB = expectedIt != ctx.remoteNumaSizeMap.end() ? expectedIt->second / KB_TO_B : 0;
            if (sumKB != expectedKB) {
                LOG_WARN << "[FaultManager][Simplified] Split sum mismatch for oldNumaId=" << oldNumaId
                         << ", splitSumKB=" << sumKB << ", expectedKB=" << expectedKB << " (use master split).";
                sumMismatch = true;
            }
        }
        if (sumMismatch) {
            LOG_WARN << "[FaultManager][Simplified] Split sum mismatch detected, proceeding with master splits.";
        }

        auto ret = MempoolBorrowModule::MemBorrowExecuteSplitsForFaultInOverCommit(
            srcParam, splits, waterMarkVal, borrowExecuteResult, processMemUsrInfo);

        // The per-numa contract requires all N independent borrows to succeed; a partial
        // success (some borrowIds returned, some missing) is treated as a hard failure so
        // the caller can retry with the full set. We do not silently discard the partial
        // result because the returned borrowIds would otherwise leak: the new remote
        // NUMAs are unrelated to the old ones and no migration would be scheduled for the
        // missing ones.
        if (ret != MEM_POOLING_OK || borrowExecuteResult.borrowIds.size() != splits.size() ||
            borrowExecuteResult.presentNumaId.size() != splits.size()) {
            LOG_ERROR << "[FaultManager][Simplified] MemBorrowExecuteSplits failed for pid=" << ctx.pid
                      << ", expected=" << splits.size() << ", got borrowIds=" << borrowExecuteResult.borrowIds.size()
                      << ", presentNumaId=" << borrowExecuteResult.presentNumaId.size() << ".";
            result.status = MEM_POOLING_FAULT_BORROW_MEM_ERROR;
            return result;
        }

        result.perNuma.reserve(splits.size());
        for (size_t i = 0; i < splits.size(); ++i) {
            PerRemoteNumaBorrowResult entry;
            entry.oldNumaId = splits[i].oldNumaId;
            entry.newNumaId = borrowExecuteResult.presentNumaId[i];
            entry.borrowSizeKB = splits[i].sizeBytes / KB_TO_B; // 字节→KB，存为KB以与现有结构体一致
            entry.newBorrowId = borrowExecuteResult.borrowIds[i];
            result.perNuma.push_back(std::move(entry));
        }
        result.status = MEM_POOLING_OK;
        LOG_DEBUG << "[FaultManager][Simplified] Borrow success (master splits), pid=" << ctx.pid
                  << ", perNumaBorrows.size=" << result.perNuma.size() << ".";
        return result;
    }

    // 主节点未下发有效量纲决策（理论不可达，版本偏差防御）：直接失败，由调用方重试
    LOG_ERROR << "[FaultManager][Simplified] Invalid or empty lend decision from master, pid=" << ctx.pid
              << ", targetCount=" << ctx.allocLendTargets.size() << ".";
    result.status = MEM_POOLING_FAULT_BORROW_MEM_ERROR;
    return result;
}

MpResult ExecuteMigrateForPidWithNuma(pid_t pid, const std::vector<PerRemoteNumaBorrowResult>& perNumaBorrows)
{
    if (perNumaBorrows.empty()) {
        LOG_ERROR << "[FaultManager][Simplified] No per-numa borrow entries for pending pid=" << pid << ".";
        return MEM_POOLING_ERROR;
    }
    if (perNumaBorrows.size() > static_cast<size_t>(MAX_NR_MIGRATE_ESCAPE)) {
        LOG_ERROR << "[FaultManager][Simplified] Too many per-numa entries for pending pid=" << pid
                  << ", count=" << perNumaBorrows.size() << ", max=" << MAX_NR_MIGRATE_ESCAPE << ".";
        return MEM_POOLING_ERROR;
    }

    // Each entry migrates a single old remote NUMA to its own new remote NUMA. With the
    // master-split path, destination NUMAs may be legitimately shared by multiple splits
    // and pids (same lender node+socket), so destinations are NOT reserved here.
    // IsReserved only rejects targeting a NUMA that is currently being evacuated
    // (reserved by the fault-source pre-check in ProcessSimplifiedFaultPids).
    FaultNumaReservedGuard reservedGuard;
    FaultNumaLockGuard lockGuard;
    for (const auto& entry : perNumaBorrows) {
        if (FaultNumaReservedLock::Instance().IsReserved(entry.newNumaId)) {
            LOG_ERROR << "[FaultManager][Simplified] Fault target NUMA already reserved, newNumaId=" << entry.newNumaId
                      << ".";
            return MEM_POOLING_ERROR;
        }
        reservedGuard.numaIds.push_back(entry.newNumaId);
        FaultNumaLock::Instance().AcquireShared(entry.newNumaId);
        lockGuard.sharedNumaIds.push_back(entry.newNumaId);
    }

    MigrateEscapeMsg msg{};
    for (size_t idx = 0; idx < perNumaBorrows.size(); ++idx) {
        const auto& entry = perNumaBorrows[idx];
        msg.payload[idx].pid = pid;
        msg.payload[idx].srcNid = static_cast<int>(entry.oldNumaId);
        msg.payload[idx].destNid = static_cast<int>(entry.newNumaId);
        msg.payload[idx].migrateMode = MIG_MEMSIZE_MODE;
        msg.payload[idx].memSize = 0;
    }
    msg.count = static_cast<int>(perNumaBorrows.size());

    std::vector<UbseNumaMemoryDebtInfo> allDebtInfos;
    if (MemBorrowExecutor::GetDebtInfosWithRetry(allDebtInfos) != MEM_POOLING_OK) {
        LOG_ERROR << "[FaultManager][Simplified] GetDebtInfosWithRetry failed for pending pid=" << pid << ".";
        return MEM_POOLING_ERROR;
    }
    auto validDebtInfos = MemBorrowExecutor::FilterValidDebtInfos(allDebtInfos);

    // Publish per-(oldNuma -> newNuma, size) to smap so the migration actually moves
    // the right amount. We avoid collapsing sizes across newNumaIds: each new NUMA
    // gets its own entry. A failure here is logged but does not abort the migration,
    // matching the previous behavior.
    std::vector<over_commit::MemBorrowInfoWithSrc> setInfos;
    setInfos.reserve(perNumaBorrows.size());
    for (const auto& entry : perNumaBorrows) {
        uint64_t totalBorrowedKB = MemBorrowExecutor::SumDebtInfosSizeBytesForRemoteNuma(
                                       validDebtInfos, static_cast<int16_t>(entry.newNumaId)) /
                                   1024;
        over_commit::MemBorrowInfoWithSrc info{
            .srcNumaId = entry.oldNumaId, .presentNumaId = entry.newNumaId, .borrowSize = totalBorrowedKB};
        setInfos.push_back(info);
    }
    auto setRet = MpSmapHelper::SetSmapRemoteNumaInfo(-1, setInfos);
    if (setRet != MEM_POOLING_OK) {
        LOG_ERROR << "[FaultManager][Simplified] SetSmapRemoteNumaInfo failed for pending pid=" << pid
                  << ", numEntries=" << setInfos.size() << ".";
    }

    MpResult ret = MpSmapHelper::SmapMigratePidMultiRemoteNumaHelperWithRetry(msg);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "[FaultManager][Simplified] SmapMigratePidMultiRemoteNumaHelperWithRetry"
                  << " failed for pending pid=" << pid;
        return MEM_POOLING_ERROR;
    }
    return MEM_POOLING_OK;
}

MpResult FinalizePidProcessing(const PidBorrowContext& ctx,
                               const std::vector<PerRemoteNumaBorrowResult>& perNumaBorrows,
                               const std::vector<uint16_t>& migratedNumaIds,
                               std::unordered_set<std::string>& freedOldBorrowIds)
{
    std::vector<pid_t> pids{ctx.pid};
    auto smapRet = MpSmapHelper::SmapEnableProcessMigrateHelper(pids.data(), pids.size(), 1, 0);
    if (smapRet != MEM_POOLING_OK) {
        LOG_WARN << "[FaultManager][Simplified] Enable smap migrate failed for pid=" << ctx.pid << ".";
    }

    // Build (oldNumaId -> newBorrowId) lookup so we can rewrite the BorrowIdRedirection
    // entry for each released old borrowId to the correct new borrowId. This avoids
    // having a single "newBorrowId" parameter that incorrectly aggregates destinations.
    // 拆分后一个旧NUMA有多个newBorrowId，选借出量最大的进行redirect（部分归还语义，其余由水线归还）
    std::unordered_map<uint16_t, std::string> newBorrowIdByOldNuma;
    std::unordered_map<uint16_t, uint64_t> maxBorrowSizeByOldNuma;
    for (const auto& entry : perNumaBorrows) {
        auto it = maxBorrowSizeByOldNuma.find(entry.oldNumaId);
        if (it == maxBorrowSizeByOldNuma.end() || entry.borrowSizeKB > it->second) {
            maxBorrowSizeByOldNuma[entry.oldNumaId] = entry.borrowSizeKB;
            newBorrowIdByOldNuma[entry.oldNumaId] = entry.newBorrowId;
        }
    }

    MpResult finalRet = MEM_POOLING_OK;
    for (auto oldNumaId : migratedNumaIds) {
        auto borrowIdsIt = ctx.numaToBorrowIds.find(oldNumaId);
        if (borrowIdsIt == ctx.numaToBorrowIds.end()) {
            LOG_WARN << "[FaultManager][Simplified] No old borrowIds recorded for migrated oldNumaId=" << oldNumaId
                     << ", pid=" << ctx.pid << ".";
            continue;
        }
        const std::string& newBorrowId = newBorrowIdByOldNuma.count(oldNumaId) ? newBorrowIdByOldNuma[oldNumaId] : "";
        for (const auto& oldBorrowId : borrowIdsIt->second) {
            if (freedOldBorrowIds.count(oldBorrowId) > 0) {
                LOG_DEBUG << "[FaultManager][Simplified] Skip already freed oldBorrowId=" << oldBorrowId << ".";
                continue;
            }
            MpResult ret = MemBorrowExecutor::Instance().MemFreeWithOpsForProcessMem(oldBorrowId, false, true);
            if (ret != UBSE_ERR_NOT_EXIST && ret != MEM_POOLING_OK) {
                LOG_ERROR << "[FaultManager][Simplified] MemFreeWithOps failed for oldBorrowId=" << oldBorrowId << ".";
                finalRet = MEM_POOLING_FAULT_RETURN_MEM_ERROR;
                continue;
            }
            freedOldBorrowIds.insert(oldBorrowId);
            if (!newBorrowId.empty() &&
                BorrowIdRedirection::Instance().Update(oldBorrowId, newBorrowId) != MEM_POOLING_OK) {
                LOG_ERROR << "[FaultManager][Simplified] Update BorrowIdRedirection failed for " << oldBorrowId;
                finalRet = MEM_POOLING_FAULT_RETURN_MEM_ERROR;
            }
        }
    }

    LOG_DEBUG << "[FaultManager][Simplified] Finalize done, pid=" << ctx.pid
              << ", migratedNumaIds.size=" << migratedNumaIds.size()
              << ", freedOldBorrowIds.size=" << freedOldBorrowIds.size() << ".";
    return finalRet;
}

bool CanDirectlyReturnRemoteNumas(const std::vector<uint16_t>& remoteNumaIds)
{
    if (remoteNumaIds.empty()) {
        return false;
    }
    for (auto numaId : remoteNumaIds) {
        std::vector<smap::ProcessPayload> processPayloadList;
        MpResult queryRet = MpSmapHelper::SmapQueryProcessConfigHelper(numaId, processPayloadList);

        if (!processPayloadList.empty()) {
            for (auto& processPayload : processPayloadList) {
                if (processPayload.migrateMode == 0 && processPayload.ratio > 0) {
                    LOG_INFO << "[FaultManager][Simplified] Pid=" << processPayload.pid << " migrate "
                             << "to Numa " << numaId << " " << processPayload.ratio
                             << " percent, cannot directly return.";
                    return false;
                } else if (processPayload.migrateMode == 1 && processPayload.memSize > 0) {
                    LOG_INFO << "[FaultManager][Simplified] Pid=" << processPayload.pid << " migrate "
                             << "to Numa " << numaId << " " << processPayload.memSize << " KB, cannot directly return.";
                    return false;
                }
            }
        }

        exportV2::NumaInfo info;
        if (exportV2::OsHelper::GetMemInfoByNumaId(numaId, info) != MEM_POOLING_OK) {
            LOG_WARN << "[FaultManager][Simplified] GetMemInfoByNumaId failed for numaId=" << numaId << ".";
            return false;
        }
        if (info.metaData.memFree != info.metaData.memTotal) {
            LOG_INFO << "[FaultManager][Simplified] NumaId=" << numaId << " not idle, memFree=" << info.metaData.memFree
                     << ", memTotal=" << info.metaData.memTotal << ".";
            return false;
        }
    }
    LOG_INFO << "[FaultManager][Simplified] All remote NUMAs have no processes and are idle, count="
             << remoteNumaIds.size() << ".";
    return true;
}

MpResult FreeBorrowIdsDirectly(const std::vector<std::string>& borrowIds, const std::string& tag)
{
    MpResult finalRet = MEM_POOLING_OK;
    for (const auto& borrowId : borrowIds) {
        MpResult ret = MemBorrowExecutor::Instance().MemFreeWithOps(borrowId, true, false, true);
        if (ret != MEM_POOLING_OK) {
            LOG_ERROR << "[FaultManager][Simplified] " << tag << " MemFreeWithOps failed for borrowId=" << borrowId
                      << ".";
            finalRet = MEM_POOLING_ERROR;
        } else {
            LOG_INFO << "[FaultManager][Simplified] " << tag << " freed borrowId=" << borrowId << ".";
        }
    }
    return finalRet;
}

MpResult ProcessSinglePidFault(pid_t pid, int64_t startTime, const std::vector<BorrowRecord>& records,
                               const std::vector<SimplifiedFaultPidAllocTarget>& allocTargets)
{
    auto& module = OverCommitFaultNodeModule::Instance();
    auto& pendingMigrations = module.GetPendingMigrations();
    PendingMigrationState copiedState;
    bool hasPending = false;
    {
        std::lock_guard<std::mutex> lock(module.GetPendingMigrationsMutex());
        auto pendingIt = pendingMigrations.find(pid);
        if (pendingIt != pendingMigrations.end()) {
            copiedState = pendingIt->second;
            hasPending = true;
        }
    }

    if (hasPending) {
        MpResult result = ProcessPendingMigration(pid, copiedState);
        // Re-acquire lock to write back the modified state, or erase if fully completed
        std::lock_guard<std::mutex> lock(module.GetPendingMigrationsMutex());
        auto it = pendingMigrations.find(pid);
        if (it != pendingMigrations.end()) {
            if (result == MEM_POOLING_OK && copiedState.migrated &&
                copiedState.freedOldBorrowIds.size() >= copiedState.oldBorrowIds.size()) {
                pendingMigrations.erase(it);
                LOG_INFO << "[FaultManager][Simplified] Pending migration completed for pid=" << pid;
            } else {
                it->second = copiedState;
            }
        }
        return result;
    }

    return ProcessNewBorrowFlow(pid, startTime, records, allocTargets);
}

MpResult ProcessPendingMigration(pid_t pid, PendingMigrationState& state)
{
    if (!state.migrated && CanDirectlyReturnRemoteNumas(state.remoteNumaIds)) {
        LOG_INFO << "[FaultManager][Simplified] All remote NUMAs have no processes and are idle for pending pid=" << pid
                 << ", skipping migrate, proceeding to FreeOldBorrowIds.";
        state.migrated = true;
        for (auto& kv : state.numaMigrated) {
            kv.second = true;
        }
    }

    if (!state.migrated) {
        // Build the list of (oldNumaId, newBorrowId, newNumaId) entries that have not
        // yet been successfully migrated; we pass only these to
        // ExecuteMigrateForPidWithNuma so that an already-migrated NUMA is not re-run
        // and the corresponding old borrowIds can be released independently.
        std::vector<PerRemoteNumaBorrowResult> remaining;
        remaining.reserve(state.perNumaBorrows.size());
        for (const auto& entry : state.perNumaBorrows) {
            auto it = state.numaMigrated.find(entry.oldNumaId);
            if (it == state.numaMigrated.end() || !it->second) {
                remaining.push_back(entry);
            }
        }
        if (!remaining.empty()) {
            LOG_INFO << "[FaultManager][Simplified] Found pending migration for pid=" << pid
                     << ", remaining=" << remaining.size() << "/" << state.perNumaBorrows.size() << ".";

            std::vector<pid_t> pids{pid};
            auto smapRet = MpSmapHelper::SmapEnableProcessMigrateHelper(pids.data(), pids.size(), 0, 0);
            if (smapRet != MEM_POOLING_OK) {
                LOG_ERROR << "[FaultManager][Simplified] Disable smap migrate failed for pending pid=" << pid << ".";
                return MEM_POOLING_FAULT_MIGRATE_ERROR;
            }

            MpResult ret = ExecuteMigrateForPidWithNuma(pid, remaining);
            if (ret != MEM_POOLING_OK) {
                LOG_ERROR << "[FaultManager][Simplified] Pending migrate failed for pid=" << pid
                          << ", remaining=" << remaining.size() << " retained.";
                MpSmapHelper::SmapEnableProcessMigrateHelper(pids.data(), pids.size(), 1, 0);
                return MEM_POOLING_FAULT_MIGRATE_ERROR;
            }
            MpSmapHelper::SmapEnableProcessMigrateHelper(pids.data(), pids.size(), 1, 0);
            for (const auto& entry : remaining) {
                state.numaMigrated[entry.oldNumaId] = true;
            }
        }
        bool allMigrated = true;
        for (const auto& kv : state.numaMigrated) {
            if (!kv.second) {
                allMigrated = false;
                break;
            }
        }
        state.migrated = allMigrated;
    }

    // Build the migratedNumaIds list from the per-NUMA flags. FinalizePidProcessing
    // uses this to release only the old borrowIds whose source NUMA has been migrated.
    // For backward compatibility with legacy pending states that were recorded before
    // the per-numa redesign (no perNumaBorrows, no numaMigrated map), fall back to the
    // recorded remoteNumaIds whenever the migrated flag is set.
    std::vector<uint16_t> migratedNumaIds;
    if (state.migrated) {
        if (!state.numaMigrated.empty()) {
            migratedNumaIds.reserve(state.numaMigrated.size());
            for (const auto& kv : state.numaMigrated) {
                if (kv.second) {
                    migratedNumaIds.push_back(kv.first);
                }
            }
        } else {
            migratedNumaIds = state.remoteNumaIds;
        }
    }

    PidBorrowContext ctx;
    ctx.pid = state.pid;
    ctx.numaToBorrowIds = state.numaToBorrowIds;
    return FinalizePidProcessing(ctx, state.perNumaBorrows, migratedNumaIds, state.freedOldBorrowIds);
}

void RecordPendingMigrationState(const PidBorrowContext& ctx,
                                 const std::vector<PerRemoteNumaBorrowResult>& perNumaBorrows)
{
    auto& pendingMigrations = OverCommitFaultNodeModule::Instance().GetPendingMigrations();

    PendingMigrationState pendingState;
    pendingState.perNumaBorrows = perNumaBorrows;
    // Populate the convenience single-NUMA accessors so ProcessPendingMigration and
    // older call sites that read newBorrowId / newRemoteNumaId keep working when the
    // process has exactly one old remote NUMA (the common case).
    if (perNumaBorrows.size() == 1) {
        pendingState.newBorrowId = perNumaBorrows[0].newBorrowId;
        pendingState.newRemoteNumaId = perNumaBorrows[0].newNumaId;
    } else if (!perNumaBorrows.empty()) {
        // Multi-remote-NUMA case: pick a representative newBorrowId/newRemoteNumaId for
        // logging only. The per-NUMA paths must not rely on these fields.
        pendingState.newBorrowId = perNumaBorrows[0].newBorrowId;
        pendingState.newRemoteNumaId = perNumaBorrows[0].newNumaId;
    }
    pendingState.oldBorrowIds = ctx.oldBorrowIds;
    pendingState.borrowNodeId = ctx.borrowNodeId;
    pendingState.pid = ctx.pid;
    pendingState.remoteNumaIds = ctx.remoteNumaIds;
    pendingState.remoteNumaSizeMap = ctx.remoteNumaSizeMap;
    pendingState.numaToBorrowIds = ctx.numaToBorrowIds;
    pendingState.migrated = false;
    pendingState.numaMigrated.clear();
    for (const auto& entry : perNumaBorrows) {
        pendingState.numaMigrated[entry.oldNumaId] = false;
    }
    {
        // 借入节点进程级并行处理：写 pending 迁移表需加锁
        std::lock_guard<std::mutex> lock(OverCommitFaultNodeModule::Instance().GetPendingMigrationsMutex());
        pendingMigrations[ctx.pid] = std::move(pendingState);
    }
    LOG_INFO << "[FaultManager][Simplified] Borrow success for pid=" << ctx.pid
             << ", perNumaBorrows.size=" << perNumaBorrows.size() << ", pending state recorded.";
}

MpResult ProcessNewBorrowFlow(pid_t pid, int64_t startTime, const std::vector<BorrowRecord>& records,
                              const std::vector<SimplifiedFaultPidAllocTarget>& allocTargets)
{
    auto& pendingMigrations = OverCommitFaultNodeModule::Instance().GetPendingMigrations();

    PidBorrowContext ctx;
    ctx.pid = pid;
    ctx.startTime = startTime;
    // 主节点决策目标（节点+socket+chunk+量纲）：按 srcFaultNumaId 分组排序，保证目标选择确定性
    ctx.allocLendTargets = allocTargets; // 直接复制（含 lendNodeId/lendSocketId/srcFaultNumaId/lendSizeKB）
    // 虽然 AllocatePidsToSockets 已保证无严格重复，但防御性去重（键为 nodeId+socketId+srcFaultNumaId+srcNuma）
    // 仅 srcNuma 不同的目标必须都保留，故排序与去重键均纳入 srcNuma。
    std::sort(ctx.allocLendTargets.begin(), ctx.allocLendTargets.end(),
              [](const SimplifiedFaultPidAllocTarget& a, const SimplifiedFaultPidAllocTarget& b) {
                  if (a.srcFaultNumaId != b.srcFaultNumaId) {
                      return a.srcFaultNumaId < b.srcFaultNumaId;
                  }
                  if (a.srcNuma != b.srcNuma) {
                      return a.srcNuma < b.srcNuma;
                  }
                  if (a.lendSocketId != b.lendSocketId) {
                      return a.lendSocketId < b.lendSocketId;
                  }
                  return a.lendNodeId < b.lendNodeId;
              });
    ctx.allocLendTargets.erase(
        std::unique(ctx.allocLendTargets.begin(), ctx.allocLendTargets.end(),
                    [](const SimplifiedFaultPidAllocTarget& a, const SimplifiedFaultPidAllocTarget& b) {
                        return a.lendNodeId == b.lendNodeId && a.lendSocketId == b.lendSocketId &&
                               a.srcFaultNumaId == b.srcFaultNumaId && a.srcNuma == b.srcNuma;
                    }),
        ctx.allocLendTargets.end());
    // 上限检查前移到发起借用之前，避免先借后失败导致已借资源滞留 pending 状态
    if (ctx.allocLendTargets.size() > static_cast<size_t>(MAX_NR_MIGRATE_ESCAPE)) {
        LOG_ERROR << "[FaultManager][Simplified] target count exceeds migrate limit, pid=" << ctx.pid
                  << ", count=" << ctx.allocLendTargets.size() << ", max=" << MAX_NR_MIGRATE_ESCAPE
                  << ", reason=srcNuma granularity too fine.";
        return MEM_POOLING_FAULT_BORROW_MEM_ERROR;
    }
    if (!CollectPidBorrowInfo(records, ctx)) {
        return MEM_POOLING_FAULT_RESOURCE_COLLECT_ERROR;
    }

    if (CanDirectlyReturnRemoteNumas(ctx.remoteNumaIds)) {
        LOG_INFO << "[FaultManager][Simplified] All remote NUMAs have no processes and are idle for pid=" << pid
                 << ", directly freeing old borrowIds.";
        MpResult freeRet = FreeBorrowIdsDirectly(ctx.oldBorrowIds, "ProcessNewBorrowFlow-PreCheck");
        if (freeRet == MEM_POOLING_OK) {
            std::lock_guard<std::mutex> lock(OverCommitFaultNodeModule::Instance().GetPendingMigrationsMutex());
            pendingMigrations.erase(pid);
        }
        return freeRet == MEM_POOLING_OK ? MEM_POOLING_OK : MEM_POOLING_FAULT_RETURN_MEM_ERROR;
    }

    std::vector<pid_t> pids{pid};
    auto smapRet = MpSmapHelper::SmapEnableProcessMigrateHelper(pids.data(), pids.size(), 0, 0);
    if (smapRet != MEM_POOLING_OK) {
        LOG_ERROR << "[FaultManager][Simplified] Disable smap migrate failed for pid=" << pid << ".";
        return MEM_POOLING_FAULT_MIGRATE_ERROR;
    }

    BorrowForPidResult borrowResult = ExecuteBorrowForPid(ctx);
    if (borrowResult.status != MEM_POOLING_OK) {
        LOG_ERROR << "[FaultManager][Simplified] ExecuteBorrowForPid failed for pid=" << ctx.pid << ".";
        MpSmapHelper::SmapEnableProcessMigrateHelper(pids.data(), pids.size(), 1, 0);
        return MEM_POOLING_FAULT_BORROW_MEM_ERROR;
    }

    RecordPendingMigrationState(ctx, borrowResult.perNuma);

    MpResult ret = ExecuteMigrateForPidWithNuma(ctx.pid, borrowResult.perNuma);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "[FaultManager][Simplified] ExecuteMigrateForPid failed for pid=" << ctx.pid
                  << ", perNumaBorrows.size=" << borrowResult.perNuma.size() << " retained for retry.";
        (void)MpSmapHelper::SmapEnableProcessMigrateHelper(pids.data(), pids.size(), 1, 0);
        return MEM_POOLING_FAULT_MIGRATE_ERROR;
    }

    {
        std::lock_guard<std::mutex> pendingLock(OverCommitFaultNodeModule::Instance().GetPendingMigrationsMutex());
        auto pendingIt = pendingMigrations.find(pid);
        if (pendingIt != pendingMigrations.end()) {
            auto& state = pendingIt->second;
            for (const auto& entry : borrowResult.perNuma) {
                state.numaMigrated[entry.oldNumaId] = true;
            }
            bool allMigrated = true;
            for (const auto& kv : state.numaMigrated) {
                if (!kv.second) {
                    allMigrated = false;
                    break;
                }
            }
            state.migrated = allMigrated;
        }
    }

    std::vector<uint16_t> migratedNumaIds;
    migratedNumaIds.reserve(borrowResult.perNuma.size());
    for (const auto& entry : borrowResult.perNuma) {
        migratedNumaIds.push_back(entry.oldNumaId);
    }

    std::unordered_set<std::string> freedOldBorrowIds;
    ret = FinalizePidProcessing(ctx, borrowResult.perNuma, migratedNumaIds, freedOldBorrowIds);
    if (ret == MEM_POOLING_OK) {
        std::lock_guard<std::mutex> lock(OverCommitFaultNodeModule::Instance().GetPendingMigrationsMutex());
        pendingMigrations.erase(pid);
        LOG_INFO << "[FaultManager][Simplified] Process pid=" << pid << " completed, pending state cleared.";
    }
    return ret == MEM_POOLING_OK ? MEM_POOLING_OK : MEM_POOLING_FAULT_RETURN_MEM_ERROR;
}

void RegroupByBorrowNode(const std::string& nodeId,
                         const std::unordered_map<pid_t, std::vector<BorrowRecord>>& pidBorrowMap,
                         const std::unordered_map<pid_t, int64_t>& pidStartTimeMap,
                         std::unordered_map<std::string, SimplifiedFaultRecordsInNode>& borrowerData)
{
    for (const auto& [pid, records] : pidBorrowMap) {
        for (const auto& rec : records) {
            std::string borrowNode = rec.borrowNode;
            if (borrowerData.count(borrowNode) == 0) {
                borrowerData[borrowNode].faultNodeId = nodeId;
            }
            borrowerData[borrowNode].pidBorrowMap[pid].push_back(rec);
            if (pidStartTimeMap.count(pid)) {
                borrowerData[borrowNode].pidStartTimeMap[pid] = pidStartTimeMap.at(pid);
            }
        }
    }
}

MpResult SendSimplifiedFaultToBorrower(const std::string& nodeId, const std::string& borrowNode,
                                       const SimplifiedFaultRecordsInNode& data)
{
    LOG_WARN << "[FaultManager][Simplified] Begin rpc to node " << borrowNode << " to process fault.";
    ubse::com::UbseComEndpoint endpoint = {.moduleId = MP_MODULE_CODE,
                                           .serviceId = message::OPCODE_OVER_COMMIT_FAULT_NUMA_PROCESS_SIMPLIFIED,
                                           .address = borrowNode};
    rmrs::serialize::RmrsOutStream builder;
    SimplifiedFaultRecordsInNodeSerialization(builder, data);
    UbseByteBuffer reqData = {
        .data = builder.GetBufferPointer(), .len = builder.GetSize(), .freeFunc = DefaultFreeFunc};
    uint32_t retHandler = MEM_POOLING_OK;
    uint32_t ret =
        UbseRpcSend(endpoint, reqData, &retHandler,
                    mempooling::over_commit::OverCommitFaultManagementHandler::SimplifiedFaultNumaProcessResHandler);
    if (ret != MEM_POOLING_OK) {
        // B2 节点通信失败
        LOG_ERROR << "[FaultManager][FaultLentNode][BorrowOutFaultFail] phase=SIMPLIFIED_RPC, nodeId=" << nodeId
                  << ", borrowNode=" << borrowNode << ", err=" << MEM_POOLING_FAULT_IPC_ERROR
                  << ", reason=rpc_send_fail.";
        return MEM_POOLING_FAULT_IPC_ERROR;
    }
    if (retHandler != MEM_POOLING_OK) {
        LOG_ERROR << "[FaultManager][FaultLentNode][BorrowOutFaultFail] phase=SIMPLIFIED_BORROWER, nodeId=" << nodeId
                  << ", borrowNode=" << borrowNode << ", err=" << retHandler << ", reason=borrower_processing_fail.";
        // 透传借入侧具体错误码
        return static_cast<MpResult>(retHandler);
    }
    return MEM_POOLING_OK;
}

MpResult CollectClusterSocketQueue(
    const std::string& faultNodeId, const std::unordered_set<std::string>& borrowerNodes,
    std::unordered_map<int, std::vector<SimplifiedSocketCapacity>>& socketQueueBySocketId)
{
    socketQueueBySocketId.clear();
    // A1 集群节点配置为空
    std::vector<std::string> allNodeIds = MpConfiguration::GetInstance().GetNodeIds();
    if (allNodeIds.empty()) {
        LOG_ERROR << "[FaultManager][Simplified] All nodeId list is empty, faultNodeId=" << faultNodeId << ".";
        return MEM_POOLING_FAULT_RESOURCE_COLLECT_ERROR;
    }
    // 排除故障节点与借入节点（借入节点不参与借出，避免循环借用）
    std::vector<std::string> candidateNodes;
    for (const auto& nodeId : allNodeIds) {
        if (nodeId == faultNodeId || borrowerNodes.count(nodeId) > 0) {
            continue;
        }
        candidateNodes.push_back(nodeId);
    }
    // C1 借出方无可用
    if (candidateNodes.empty()) {
        LOG_ERROR << "[FaultManager][Simplified] No candidate lend node, faultNodeId=" << faultNodeId << ".";
        return MEM_POOLING_FAULT_LACK_REMOTE_MEM_ERROR;
    }
    // A2 资源采集失败：直接使用本地账本接口获取各候选节点的 NUMA/socket 信息
    // 节点级blockSize（芯片表项拆分粒度，单位M）来自nodeController，用于可借出内存对齐
    auto nodeMap = ubse::nodeController::UbseNodeController::GetInstance().GetAllNodes();
    for (const auto& nodeId : candidateNodes) {
        std::vector<UbseNodeNumaInfo> numaNodeInfos;
        UbseResult ubseRet = UbseGetNodeNumaInfoByNodeId(nodeId, numaNodeInfos);
        if (ubseRet != UBSE_OK) {
            LOG_ERROR << "[FaultManager][Simplified] UbseGetNodeNumaInfoByNodeId failed, nodeId=" << nodeId
                      << ", ret=" << ubseRet << ".";
            return MEM_POOLING_FAULT_RESOURCE_COLLECT_ERROR;
        }
        // blockSize单位M，换算为KB作为可借出内存的对齐粒度；查询不到节点信息时退化为不对齐
        uint64_t blockSizeKb = 0;
        auto nodeInfoIt = nodeMap.find(nodeId);
        if (nodeInfoIt != nodeMap.end()) {
            blockSizeKb = static_cast<uint64_t>(nodeInfoIt->second.blockSize) * MB_TO_KBYTES;
        }
        if (blockSizeKb == 0) {
            LOG_WARN << "[FaultManager][Simplified] blockSize invalid, skip align, nodeId=" << nodeId << ".";
        }
        // 按 socket 聚合可借出内存
        std::unordered_map<uint32_t, uint64_t> socketCanBorrowMem;
        for (const auto& numa : numaNodeInfos) {
            uint64_t reservedMem = (numa.memTotal / MB_TO_KBYTES) * numa.mReservedMemRatio / NUM_TO_RATIO;
            uint64_t freeMem = numa.memFree / MB_TO_KBYTES;
            uint64_t borrowableMem = std::min(freeMem, reservedMem);
            // borrowableMem单位KB，按blockSize向下取整，保证可借出容量为blockSize整数倍
            if (blockSizeKb > 0) {
                borrowableMem = (borrowableMem / blockSizeKb) * blockSizeKb;
            }
            if (borrowableMem > 0) {
                socketCanBorrowMem[numa.socketId] += borrowableMem;
                LOG_INFO << "Node " << nodeId << ", Socket " << numa.socketId << ", canBorrowMem " << borrowableMem;
            }
        }
        for (const auto& [socketId, canBorrowMem] : socketCanBorrowMem) {
            socketQueueBySocketId[static_cast<int>(socketId)].push_back({nodeId, canBorrowMem, blockSizeKb});
        }
    }
    // 所有候选节点均无可借内存
    if (socketQueueBySocketId.empty()) {
        LOG_ERROR << "[FaultManager][Simplified] No borrowable memory in cluster, faultNodeId=" << faultNodeId << ".";
        return MEM_POOLING_FAULT_LACK_REMOTE_MEM_ERROR;
    }
    return MEM_POOLING_OK;
}

MpResult AllocatePidsToSockets(const std::unordered_map<pid_t, std::vector<PidChunkInfo>>& pidChunks,
                               std::unordered_map<int, std::vector<SimplifiedSocketCapacity>>& socketQueueBySocketId,
                               std::unordered_map<pid_t, std::vector<SimplifiedFaultPidAllocTarget>>& pidAllocMap,
                               std::vector<pid_t>& unallocatedPids)
{
    pidAllocMap.clear();
    unallocatedPids.clear();

    // 每个（节点,socket）的剩余可借容量账本：携带该节点借出粒度 blockSizeKb
    // （0=节点信息无效，不对齐），用于 take 的 block 取整防御
    struct NodeSocketKey {
        int socketId;
        std::string nodeId;
        bool operator==(const NodeSocketKey& other) const
        {
            return socketId == other.socketId && nodeId == other.nodeId;
        }
    };
    struct NodeSocketKeyHash {
        std::size_t operator()(const NodeSocketKey& k) const
        {
            return std::hash<int>{}(k.socketId) ^ (std::hash<std::string>{}(k.nodeId) << 1);
        }
    };
    struct NodeLedgerEntry {
        uint64_t remainingCap = 0;
        uint64_t blockSizeKb = 0;
    };
    std::unordered_map<NodeSocketKey, NodeLedgerEntry, NodeSocketKeyHash> nodeRemaining;
    for (const auto& [socketId, nodes] : socketQueueBySocketId) {
        for (const auto& node : nodes) {
            nodeRemaining[{socketId, node.nodeId}] = {node.canBorrowMem, node.blockSizeKb};
        }
    }

    // 进程按总占用大小升序
    std::vector<pid_t> pidOrder;
    std::unordered_map<pid_t, uint64_t> pidTotalSize;
    for (const auto& [pid, chunks] : pidChunks) {
        uint64_t total = 0;
        for (const auto& chunk : chunks) {
            total += chunk.sizeKB;
        }
        pidTotalSize[pid] = total;
        pidOrder.push_back(pid);
    }
    std::sort(pidOrder.begin(), pidOrder.end(), [&](pid_t a, pid_t b) {
        if (pidTotalSize[a] != pidTotalSize[b]) {
            return pidTotalSize[a] < pidTotalSize[b];
        }
        return a < b;
    });

    LOG_INFO << "[FaultManager][Simplified] AllocatePidsToSockets start, pidCount=" << pidOrder.size()
             << ", nodeSocketCount=" << nodeRemaining.size() << ".";

    for (pid_t pid : pidOrder) {
        std::vector<SimplifiedFaultPidAllocTarget> allocTargets;
        bool success = true;
        for (const auto& chunk : pidChunks.at(pid)) {
            uint64_t remaining = chunk.sizeKB;
            // 逐（节点,socket）目标扣减余量账
            while (remaining > 0 && !nodeRemaining.empty()) {
                // 选目标 socket：首选 chunk 的 socket，无容量时选总余量最大的 socket
                int targetSocketId = -1;
                {
                    bool preferredAlive = false;
                    for (const auto& [key, entry] : nodeRemaining) {
                        if (key.socketId == chunk.preferredSocketId && entry.remainingCap > 0) {
                            preferredAlive = true;
                            break;
                        }
                    }
                    if (preferredAlive) {
                        targetSocketId = chunk.preferredSocketId;
                    } else {
                        std::unordered_map<int, uint64_t> socketTotal;
                        for (const auto& [key, entry] : nodeRemaining) {
                            if (entry.remainingCap > 0) {
                                socketTotal[key.socketId] += entry.remainingCap;
                            }
                        }
                        uint64_t bestTotal = 0;
                        for (const auto& [sid, total] : socketTotal) {
                            if (total > bestTotal) {
                                bestTotal = total;
                                targetSocketId = sid;
                            }
                        }
                    }
                }
                if (targetSocketId < 0) {
                    break;
                }

                // 选该 socket 内余量最大的节点（tie-break 取小 nodeId）
                std::string bestNode;
                uint64_t bestNodeCap = 0;
                for (const auto& [key, entry] : nodeRemaining) {
                    if (key.socketId != targetSocketId) {
                        continue;
                    }
                    if (entry.remainingCap > bestNodeCap ||
                        (entry.remainingCap == bestNodeCap && (bestNode.empty() || key.nodeId < bestNode))) {
                        bestNodeCap = entry.remainingCap;
                        bestNode = key.nodeId;
                    }
                }
                if (bestNode.empty() || bestNodeCap == 0) {
                    break;
                }

                NodeSocketKey nsk{targetSocketId, bestNode};
                auto& entry = nodeRemaining[nsk];
                uint64_t take = std::min(remaining, entry.remainingCap);
                if (entry.blockSizeKb > 0) {
                    take = take / entry.blockSizeKb * entry.blockSizeKb;
                }
                if (take == 0) {
                    LOG_ERROR << "[FaultManager][Simplified] take floored to zero, node=" << bestNode
                              << ", blockSizeKb=" << entry.blockSizeKb << ", remaining=" << remaining << ".";
                    break;
                }
                remaining -= take;
                entry.remainingCap -= take;
                LOG_DEBUG << "[FaultManager][Simplified] Allocate pid=" << pid << ", take=" << take
                          << "KB from node=" << bestNode << ", socketId=" << targetSocketId
                          << " (preferred=" << chunk.preferredSocketId << "), blockSizeKb=" << entry.blockSizeKb << ".";
                allocTargets.push_back(
                    {bestNode, static_cast<uint16_t>(targetSocketId), chunk.faultNumaId, take, chunk.srcNuma});
                if (entry.remainingCap == 0) {
                    nodeRemaining.erase(nsk);
                }
            }
            if (remaining > 0) {
                success = false;
                break;
            }
        }
        if (success) {
            size_t targetCount = allocTargets.size();
            pidAllocMap[pid] = std::move(allocTargets);
            LOG_INFO << "[FaultManager][Simplified] Allocate pid=" << pid << " success, targetCount=" << targetCount
                     << ".";
        } else {
            unallocatedPids.push_back(pid);
            LOG_WARN << "[FaultManager][Simplified] Allocate pid=" << pid << " failed, cluster memory insufficient.";
        }
    }

    LOG_INFO << "[FaultManager][Simplified] AllocatePidsToSockets end, allocatedCount=" << pidAllocMap.size()
             << ", unallocatedCount=" << unallocatedPids.size() << ".";
    return MEM_POOLING_OK;
}

// 按 (源NUMA, 故障NUMA) 聚合每个 pid 的占用大小（字节→KB），并记录每个组合所属 socketId 与 NUMA id
void BuildPidChunks(const std::unordered_map<pid_t, std::vector<BorrowRecord>>& pidBorrowMap,
                    std::unordered_map<pid_t, std::vector<PidChunkInfo>>& pidChunks)
{
    for (const auto& [pid, records] : pidBorrowMap) {
        // 每个 (srcNuma, faultNuma) 组合上的总大小及其所属 socket，std::map 保证确定性顺序
        std::map<std::pair<int16_t, int16_t>, uint64_t> numaSizeMap;
        std::map<std::pair<int16_t, int16_t>, uint16_t> numaSocketMap;
        for (const auto& rec : records) {
            // NOTE: rec.size 在此路径为字节；不要改为 KB，否则下方除以 KB_TO_B 会错位
            std::pair<int16_t, int16_t> key{rec.borrowLocalNuma, rec.borrowRemoteNuma};
            numaSizeMap[key] += rec.size;
            numaSocketMap[key] = rec.lentSocketId;
        }
        std::vector<PidChunkInfo> chunks;
        for (const auto& [key, size] : numaSizeMap) {
            const int16_t faultNuma = key.second;
            if (faultNuma < 0) {
                LOG_WARN << "[FaultManager][Simplified] skip unknown faultNuma=" << faultNuma
                         << ", srcNuma=" << key.first << ", sizeBytes=" << size << ".";
                continue;
            }
            chunks.push_back({size / KB_TO_B, numaSocketMap[key], static_cast<uint16_t>(faultNuma), key.first});
        }
        if (!chunks.empty()) {
            pidChunks[pid] = std::move(chunks);
        }
    }
}

// 按借入节点重组并携带分配结果，仅保留分配成功的 pid；全部未分配时条目为空被整体移除
static void BuildBorrowerData(const std::string& nodeId,
                              const std::unordered_map<pid_t, std::vector<BorrowRecord>>& pidBorrowMap,
                              const std::unordered_map<pid_t, int64_t>& pidStartTimeMap,
                              const std::unordered_map<pid_t, std::vector<SimplifiedFaultPidAllocTarget>>& pidAllocMap,
                              std::unordered_map<std::string, SimplifiedFaultRecordsInNode>& borrowerData)
{
    RegroupByBorrowNode(nodeId, pidBorrowMap, pidStartTimeMap, borrowerData);
    for (auto& [borrowNode, data] : borrowerData) {
        for (auto it = data.pidBorrowMap.begin(); it != data.pidBorrowMap.end();) {
            auto allocIt = pidAllocMap.find(it->first);
            if (allocIt == pidAllocMap.end()) {
                data.pidStartTimeMap.erase(it->first);
                it = data.pidBorrowMap.erase(it);
            } else {
                data.pidAllocMap[it->first] = allocIt->second;
                for (const auto& target : allocIt->second) {
                    LOG_INFO << "[FaultManager][Simplified] Allocate pid=" << it->first
                             << " -> borrowNode=" << borrowNode << ", targetNode=" << target.lendNodeId
                             << ", targetSocketId=" << target.lendSocketId << ".";
                }
                ++it;
            }
        }
    }
    for (auto it = borrowerData.begin(); it != borrowerData.end();) {
        if (it->second.pidBorrowMap.empty()) {
            it = borrowerData.erase(it);
        } else {
            ++it;
        }
    }
}

// 节点间并行下发并汇总：逐级透传首个具体错误码，存在未分配进程时返回内存不足
static MpResult SendToBorrowersAndAggregate(
    const std::string& nodeId, const std::unordered_map<std::string, SimplifiedFaultRecordsInNode>& borrowerData,
    const std::vector<pid_t>& unallocatedPids)
{
    std::vector<std::future<std::pair<std::string, MpResult>>> futures;
    futures.reserve(borrowerData.size());
    for (const auto& [borrowNode, data] : borrowerData) {
        futures.push_back(std::async(std::launch::async, [nodeId, borrowNode, data]() {
            MpResult r = SendSimplifiedFaultToBorrower(nodeId, borrowNode, data);
            return std::make_pair(borrowNode, r);
        }));
    }

    // 结果汇总：逐级透传首个具体错误码（参考 FragmentHandleFault/ProcessBorrowOutNodeFaultParallel）
    MpResult finalResult = MEM_POOLING_ERROR;
    int errCount = 0;
    for (auto& f : futures) {
        auto [borrowNode, r] = f.get();
        if (r != MEM_POOLING_OK) {
            finalResult = get_higher_priority_error(r, finalResult);
            LOG_ERROR << "[FaultManager][FaultLentNode][BorrowOutFaultFail] phase=SIMPLIFIED_AGGREGATE, nodeId="
                      << nodeId << ", borrowNode=" << borrowNode << ", err=" << r << ".";
            errCount++;
        } else {
            LOG_INFO << "[FaultManager][Simplified] Borrower node processing success, nodeId=" << nodeId
                     << ", borrowNode=" << borrowNode << ".";
        }
    }
    if (errCount == 0 && !unallocatedPids.empty()) {
        finalResult = MEM_POOLING_FAULT_LACK_REMOTE_MEM_ERROR;
        LOG_ERROR << "[FaultManager][FaultLentNode][BorrowOutFaultFail] phase=SIMPLIFIED_UNALLOCATED, nodeId=" << nodeId
                  << ", err=" << MEM_POOLING_FAULT_LACK_REMOTE_MEM_ERROR << ", reason=insufficient_cluster_memory.";
    }
    return (errCount > 0 || !unallocatedPids.empty()) ? finalResult : MEM_POOLING_OK;
}

MpResult OverCommitFaultNodeModule::ProcessBorrowOutNodeFaultSimplified(const std::string& nodeId)
{
    LOG_INFO << "[FaultManager][Simplified] Start, nodeId=" << nodeId << ".";

    std::vector<UbseNumaMemoryDebtInfo> debtInfos;
    UbseResult retErrorCode = UbseGetNumaMemDebtInfoWithNode(nodeId, debtInfos);
    if (retErrorCode != UBSE_OK && retErrorCode != UBSE_MEMCONTROLLER_ERROR_PAR_SUCCESS) {
        LOG_ERROR << "[FaultManager][FaultLentNode][BorrowOutFaultFail] phase=SIMPLIFIED_DEBT, nodeId=" << nodeId
                  << ", err=" << MEM_POOLING_FAULT_RESOURCE_COLLECT_ERROR << ", reason=get_debt_info_fail.";
        return MEM_POOLING_FAULT_RESOURCE_COLLECT_ERROR;
    }
    if (debtInfos.empty()) {
        LOG_INFO << "[FaultManager][Simplified] No debt infos, nothing to process.";
        return MEM_POOLING_OK;
    }

    std::unordered_map<pid_t, std::vector<BorrowRecord>> pidBorrowMap;
    std::unordered_map<pid_t, int64_t> pidStartTimeMap;
    MpResult ret = AggregatePidBorrowRecords(debtInfos, pidBorrowMap, pidStartTimeMap);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "[FaultManager][FaultLentNode][BorrowOutFaultFail] phase=SIMPLIFIED_AGGREGATE_PID, nodeId="
                  << nodeId << ", err=" << MEM_POOLING_FAULT_RESOURCE_COLLECT_ERROR
                  << ", reason=aggregate_pid_borrow_records_fail.";
        return MEM_POOLING_FAULT_RESOURCE_COLLECT_ERROR;
    }
    if (pidBorrowMap.empty()) {
        LOG_INFO << "[FaultManager][Simplified] No pid borrow records, nothing to process.";
        return MEM_POOLING_OK;
    }

    // 借入节点集合（本事件不参与借出）
    std::unordered_set<std::string> borrowerNodes;
    for (const auto& [pid, records] : pidBorrowMap) {
        for (const auto& rec : records) {
            borrowerNodes.insert(rec.borrowNode);
        }
    }

    // 1. 收集集群可借出内存视图（排除故障节点与借入节点，按 socketId 分组）
    std::unordered_map<int, std::vector<SimplifiedSocketCapacity>> socketQueueBySocketId;
    ret = CollectClusterSocketQueue(nodeId, borrowerNodes, socketQueueBySocketId);
    if (ret != MEM_POOLING_OK) {
        LOG_ERROR << "[FaultManager][FaultLentNode][BorrowOutFaultFail] phase=SIMPLIFIED_COLLECT_CLUSTER, nodeId="
                  << nodeId << ", err=" << ret << ", reason=collect_cluster_socket_queue_fail.";
        return ret;
    }

    // 2. 按 (源NUMA, 故障NUMA) 聚合每个 pid 的占用，构建分块（大小, 首选socketId, 故障NUMA id, 源NUMA）
    std::unordered_map<pid_t, std::vector<PidChunkInfo>> pidChunks;
    BuildPidChunks(pidBorrowMap, pidChunks);

    // 3. 按 socketId 亲和分配（每 pid 跨多个 socket，优先分配同 socket；按（节点,socket）扣减并记录量纲）
    std::unordered_map<pid_t, std::vector<SimplifiedFaultPidAllocTarget>> pidAllocMap;
    std::vector<pid_t> unallocatedPids;
    AllocatePidsToSockets(pidChunks, socketQueueBySocketId, pidAllocMap, unallocatedPids);
    if (!unallocatedPids.empty()) {
        LOG_WARN << "[FaultManager][Simplified] Unallocated pids due to insufficient cluster memory, count="
                 << unallocatedPids.size() << ".";
    }

    // 4. 按借入节点重组并携带分配结果（仅下发分配成功的 pid）
    std::unordered_map<std::string, SimplifiedFaultRecordsInNode> borrowerData;
    BuildBorrowerData(nodeId, pidBorrowMap, pidStartTimeMap, pidAllocMap, borrowerData);
    if (borrowerData.empty()) {
        LOG_ERROR << "[FaultManager][FaultLentNode][BorrowOutFaultFail] phase=SIMPLIFIED_ALLOCATE, nodeId=" << nodeId
                  << ", err=" << MEM_POOLING_FAULT_LACK_REMOTE_MEM_ERROR
                  << ", reason=no_allocatable_pid_insufficient_memory.";
        return MEM_POOLING_FAULT_LACK_REMOTE_MEM_ERROR;
    }

    // 5. 节点间并行下发并汇总结果
    MpResult finalResult = SendToBorrowersAndAggregate(nodeId, borrowerData, unallocatedPids);

    if (finalResult != MEM_POOLING_OK) {
        LOG_ERROR << "[FaultManager][FaultLentNode][BorrowOutFaultFail] phase=SIMPLIFIED_SEND, nodeId=" << nodeId
                  << ", err=" << finalResult << ".";
    }
    LOG_INFO << "[FaultManager][Simplified] End, result=" << finalResult << ".";
    return finalResult;
}

// 注意：SimplifiedFaultPidAllocTarget 新增 srcNuma 后线格式与旧版本不兼容（无版本号），
// 主节点与借入节点必须同版本构建。
void SimplifiedFaultRecordsInNodeSerialization(rmrs::serialize::RmrsOutStream& out,
                                               const SimplifiedFaultRecordsInNode& records)
{
    out << records.faultNodeId;
    out << records.pidBorrowMap;
    out << records.pidStartTimeMap;
    out << records.pidAllocMap;
}

MpResult SimplifiedFaultRecordsInNodeDeserialization(rmrs::serialize::RmrsInStream& in,
                                                     SimplifiedFaultRecordsInNode& records)
{
    in >> records.faultNodeId;
    in >> records.pidBorrowMap;
    in >> records.pidStartTimeMap;
    in >> records.pidAllocMap;
    if (!in.Check()) {
        LOG_ERROR << "SimplifiedFaultRecordsInNodeDeserialization failed: stream check error.";
        return MEM_POOLING_ERROR;
    }
    return MEM_POOLING_OK;
}

} // namespace mempooling
