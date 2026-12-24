/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * ubs-engine is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */
#include "ubse_mem_controller_share_api.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>

#include "ubse_com_module.h"
#include "ubse_context.h"
#include "ubse_election.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_logger_audit.h"
#include "ubse_mem_advice.h"
#include "ubse_mem_common_utils.h"
#include "ubse_mem_configuration.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_debt_ledger.h"
#include "ubse_mem_decoder_utils.h"
#include "ubse_mem_scheduler_impl.h"
#include "ubse_mem_sei_degrade.h"
#include "ubse_mem_sign_verifier.h"
#include "ubse_mem_util.h"
#include "ubse_node.h"
#include "ubse_node_controller.h"
#include "ubse_node_controller_util.h"
#include "ubse_topo_util.h"
#include "../logging_lock_guard.h"
#include "../ubse_mem_account.h"
#include "../ubse_mem_async_processor.h"
#include "../ubse_mem_controller_api.h"
#include "../ubse_mem_controller_ledger.h"
#include "../ubse_mem_rpc_processor.h"
#include "message/ubse_mem_simpo_types.h"
#include "migrate/ubse_mem_controller_migrate_api.h"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");
using namespace ubse::election;
using namespace ubse::log;
using namespace ubse::mem::scheduler;
using namespace ubse::nodeController;
using namespace ubse::common::def;
using namespace ubse::context;
using namespace ubse::task_executor;
using namespace ubse::com;
using namespace message;
using namespace ubse::mem::strategy;
using namespace ubse::mem::util;
using namespace ubse::mem::controller::debt;
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::utils;

const std::string ClusterHandlerKey = "NODE_CLUSTER_HDL";

const auto SWITCH_GAP_END_SETTLE_TIME = std::chrono::milliseconds(1500);

void FindShareBorrowObjByNameWhenBorrow(const std::string& name, std::vector<UbseMemShareBorrowExportObj>& exportObjs,
                                        std::vector<UbseMemShareBorrowImportObj>& importObjs)
{
    auto& ledger = UbseMemDebtLedger::GetInstance();
    auto& exportMap = ledger.GetDebtMap<UbseMemShareBorrowExportObj>();
    auto& importMap = ledger.GetDebtMap<UbseMemShareBorrowImportObj>();

    auto allExportNodeMaps = exportMap.GetAllNodeMaps();
    for (const auto& [nodeId, nodeMap] : allExportNodeMaps) {
        auto allExportResources = nodeMap->GetAll();
        for (const auto& [resId, objPtr] : allExportResources) {
            if (objPtr->req.name == name && (objPtr->status.state != UBSE_MEM_EXPORT_DESTROYED)) {
                UBSE_LOG_INFO << "obj state is " << static_cast<uint32_t>(objPtr->status.state);
                exportObjs.push_back(*objPtr);
            }
        }
    }

    auto allImportNodeMaps = importMap.GetAllNodeMaps();
    for (const auto& [nodeId, nodeMap] : allImportNodeMaps) {
        auto allImportResources = nodeMap->GetAll();
        for (const auto& [resId, objPtr] : allImportResources) {
            if (objPtr->req.name == name && (objPtr->status.state != UBSE_MEM_IMPORT_DESTROYED)) {
                UBSE_LOG_INFO << "obj state is " << static_cast<uint32_t>(objPtr->status.state);
                importObjs.push_back(*objPtr);
            }
        }
    }
}

void NodeControllerReadLock(const UbseMemShareBorrowReq& req)
{
    if (!req.baseNodeId.empty()) {
        UbseNodeControllerLockMgr::ReadLock(req.baseNodeId);
    }
}

void NodeControllerReadUnLock(const UbseMemShareBorrowReq& req)
{
    if (!req.baseNodeId.empty()) {
        UbseNodeControllerLockMgr::ReadUnLock(req.baseNodeId);
    }
}

uint32_t SetNodeIndex(UbseMemShareBorrowReq& req)
{
    int index = 0;
    for (ubse::adapter_plugins::mmi::UbseNodeInfo& nodeInfo : req.shmRegion.nodelist) {
        ubse::nodeController::UbseNodeInfo node = UbseNodeController::GetInstance().GetNodeById(nodeInfo.nodeId);
        if (node.nodeId.empty()) {
            UBSE_LOG_WARN << "[MMC] Failed to SetNodeIndex, nodeId= " << nodeInfo.nodeId;
            continue;
        }
        // 使用nodeId作为Index
        try {
            nodeInfo.index = std::stoi(node.nodeId) - 1;
        } catch (const std::invalid_argument& e) {
            nodeInfo.index = index++;
            UBSE_LOG_ERROR << "Invalid argument: " << e.what();
        } catch (const std::out_of_range& e) {
            nodeInfo.index = index++;
            UBSE_LOG_ERROR << "Out of range: " << e.what();
        }
    }
    return UBSE_OK;
}

void NormalizeShareRegion(UbseMemShareBorrowReq& req)
{
    if (req.shmRegion.nodeNum != 0 || !req.shmRegion.nodelist.empty()) {
        return;
    }

    auto nodeInfos = UbseNodeController::GetInstance().GetAllNodes();
    req.shmRegion.nodeNum = nodeInfos.size();
    for (const auto& [_, nodeInfo] : nodeInfos) {
        ubse::adapter_plugins::mmi::UbseNodeInfo ubseNodeInfo{nodeInfo.slotId, nodeInfo.nodeId, nodeInfo.hostName};
        req.shmRegion.nodelist.push_back(ubseNodeInfo);
    }
}

static UbseResult ShareAllocate(const UbseMemShareBorrowReq& req, UbseMemShareBorrowExportObj& exportObj)
{
    uint8_t retryTimes = ALLOCATE_RETRY_TIME;
    auto ret = UBSE_OK;
    while (retryTimes--) {
        NodeControllerReadLock(req);
        ret = SchedulerImpl::GetInstance().MemoryObjChangeHandler(exportObj);
        NodeControllerReadUnLock(req);
        if (ret == UBSE_SCHEDULER_ERROR_NODE_RECONCILE) {
            std::this_thread::sleep_for(std::chrono::milliseconds(SLEEP_TIME));
            UBSE_LOG_WARN << "retry time is " << ALLOCATE_RETRY_TIME - retryTimes << ", no node can be lend";
            continue;
        }
        break;
    }
    return ret;
}

UbseResult AgentSendShareExportObj(const std::shared_ptr<UbseComModule>& comModule, SendParam& sendParam,
                                   UbseMemShareBorrowExportobjSimpoPtr& ptr, UbseBaseMessagePtr& ubseResponsePtr,
                                   const UbseMemShareBorrowExportObj& exportObj)
{
    const uint32_t maxRetryTimes = GetWaitTimeOut() / SEND_RETRY_DURATION;
    auto ret = UBSE_ERROR;
    uint32_t retryCount = 0;
    while (ret != UBSE_OK && retryCount < maxRetryTimes) {
        std::string masterId{};
        ret = UbseGetMasterNodeId(masterId);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Get master nodeId failed, " << FormatRetCode(ret);
            retryCount++;
            sleep(SEND_RETRY_DURATION);
            continue;
        }
        sendParam.SetRemoteId(masterId);
        ret = comModule->RpcSend(sendParam, ptr, ubseResponsePtr);
        if (ret == UBSE_OK) {
            break;
        }
        UBSE_LOG_ERROR << "Send to exportObj, name=" << exportObj.req.name
                       << ", requestNodeId=" << exportObj.req.requestNodeId << ", requestId=" << exportObj.req.requestId
                       << ", masterNodeId=" << sendParam.GetRemoteId() << " failed, " << FormatRetCode(ret);
        retryCount++;
        sleep(SEND_RETRY_DURATION);
    }
    return ret;
}

UbseResult SendShareExportObj(const UbseMemShareBorrowExportObj& exportObj, const bool isMaster,
                              const std::string& nodeId = "")
{
    auto comModule = UbseContext::GetInstance().GetModule<UbseComModule>();
    if (comModule == nullptr) {
        UBSE_LOG_ERROR << "Failed to get comModule."
                       << ", requestId=" << exportObj.req.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    SendParam sendParam(nodeId, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW),
                        static_cast<uint16_t>(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_EXPORT_OBJ_CALLBACK));
    UbseMemShareBorrowExportobjSimpoPtr ptr = new (std::nothrow) UbseMemShareBorrowExportobjSimpo();
    if (ptr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr, requestId=" << exportObj.req.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    ptr->SetUbseMesgInfo(exportObj);
    UbseBaseMessagePtr ubseResponsePtr = new (std::nothrow) UbseMemCallbackMessage();
    if (ubseResponsePtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ubseResponsePtr, requestId=" << exportObj.req.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    // 主节点向从履行侧发送
    UbseResult ret = UBSE_OK;
    if (isMaster) {
        for (int i = 0; i < SEND_RETRY_TIMES; i++) {
            ret = comModule->RpcSend(sendParam, ptr, ubseResponsePtr);
            if (ret == UBSE_OK) {
                UBSE_LOG_INFO << "Success to send exportObj, name is " << exportObj.req.name
                              << ", requestNodeId=" << exportObj.req.requestNodeId
                              << ", requestId=" << exportObj.req.requestId;
                return UBSE_OK;
            }
            UBSE_LOG_ERROR << "Failed to Send to exportObj, name=" << exportObj.req.name
                           << ", requestNodeId=" << exportObj.req.requestNodeId << ", wait to retry"
                           << ", requestId=" << exportObj.req.requestId;
            sleep(SEND_RETRY_DURATION);
        }
        UBSE_LOG_ERROR << "Failed to Send to exportObj, name=" << exportObj.req.name
                       << ", requestNodeId=" << exportObj.req.requestNodeId
                       << ", requestId=" << exportObj.req.requestId;
        return ret;
    }

    // 履行侧发回
    return AgentSendShareExportObj(comModule, sendParam, ptr, ubseResponsePtr, exportObj);
}

uint32_t HandleSendExportError(UbseMemOperationResp& resp, const UbseMemShareBorrowReq& req,
                               const UbseMemShareBorrowExportObj& exportObj)
{
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowExportObj>().RemoveResource(
        exportObj.algoResult.exportNumaInfos[0].nodeId, req.name);

    auto copy = exportObj;
    copy.status.state = UBSE_MEM_STATE_FAILED;
    SchedulerImpl::GetInstance().MemoryObjChangeHandler(copy);

    BuildOperationRespWhenFail(
        resp, req.name, req.requestNodeId,
        "Failed to Send export, exportNodeId is " + exportObj.algoResult.exportNumaInfos[0].nodeId, UBSE_ERR_INTERNAL,
        MemOperationType::SHARED_BORROW);
    return UBSE_ERR_INTERNAL;
}

bool ValidateAffinityParams(const UbseMemShareBorrowReq& req)
{
    if (!req.withAffinity.enableCreateWithAffinity) {
        return true;
    }
    if (req.withAffinity.createReqNodeId.empty()) {
        UBSE_LOG_ERROR << "Invalid affinity parameters: nodeId is empty" << req.withAffinity.createReqNodeId
                       << ",socketId=" << req.withAffinity.affinitySocketId;
        return false;
    }
    auto nodeInfo = UbseNodeController::GetInstance().GetNodeById(req.withAffinity.createReqNodeId);
    bool found = false;
    for (const auto& [location, info] : nodeInfo.numaInfos) {
        if (info.socketId == req.withAffinity.affinitySocketId) {
            found = true;
            break;
        }
    }
    if (!found) {
        UBSE_LOG_ERROR << "Invalid affinity parameters: socketId=" << req.withAffinity.affinitySocketId;
    }
    return found;
}

/* 借出对象登记账本(导出节点视角): 普通借用路径专用(迁移 新导出准备 在 migrate_api.cpp 直调账本同款操作) */
static void RegisterExportObjectDebtInfo(const UbseMemShareBorrowExportObj& exportObj, const std::string& name)
{
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowExportObj>().PutResource(
        exportObj.algoResult.exportNumaInfos[0].nodeId, name, exportObj);
}

static uint32_t ShareBorrowFailed(const UbseMemShareBorrowReq& req, UbseMemOperationResp& resp, const std::string& msg,
                                  uint32_t errCode, MemFault faultCode)
{
    BorrowFailedAdvice({faultCode, req.name, MemType::SHM, req.size, "", "", req.requestNodeId});
    BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, msg, errCode, MemOperationType::SHARED_BORROW);
    return errCode;
}

/* 统一决策入口: 特性检查 + (非迁移)名字存在性检查 + 亲和性校验 + SetNodeIndex + ShareAllocate。
 * isMigrate=true: 跳过名字存在性检查(老obj必然存在, 互斥由迁移会话保证)。
 * 成功时 exportObj.algoResult 已填好决策结果; 失败返回 API 级错误码, 由调用方构建 resp/advice。 */
uint32_t ShareBorrowSchedule(const UbseMemShareBorrowReq& req, UbseMemShareBorrowExportObj& exportObj, bool isMigrate)
{
    if (!IsMemShareModeFeatureSupported(req.ubseMemPrivData.cacheableFlag)) {
        return UBSE_ERR_NOT_SUPPORTED;
    }
    if (!isMigrate) {
        std::vector<UbseMemShareBorrowExportObj> exportObjs;
        std::vector<UbseMemShareBorrowImportObj> importObjs;
        FindShareBorrowObjByNameWhenBorrow(req.name, exportObjs, importObjs);
        if (!exportObjs.empty() || !importObjs.empty()) {
            return UBSE_ERR_EXISTED;
        }
    }
    if (!ValidateAffinityParams(req)) {
        return UBSE_ERR_SHM_AFFINITY_PARAMS_ABNORMAL;
    }
    exportObj.req = req;
    exportObj.req.isMigrate = isMigrate;
    exportObj.status.state = UBSE_MEM_SCHEDULING;
    if (SetNodeIndex(exportObj.req) != UBSE_OK) {
        UBSE_LOG_ERROR << "[MMC] Failed to SetNodeIndex, name=" << exportObj.req.name
                       << ", requestNodeId=" << exportObj.req.requestNodeId << ", requestId=" << req.requestId;
        return UBSE_ERR_INTERNAL;
    }
    auto ret = ShareAllocate(req, exportObj);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "[MMC] Failed to allocate, name=" << exportObj.req.name
                       << ", requestNodeId=" << exportObj.req.requestNodeId << ", " << FormatRetCode(ret)
                       << ", requestId=" << req.requestId;
        return UBSE_ERR_ALLOCATE;
    }
    return UBSE_OK;
}

uint32_t UbseMemShareBorrow(const UbseMemShareBorrowReq& req, UbseMemOperationResp& resp)
{
    UbseMemShareBorrowReq normalizedReq = req;
    NormalizeShareRegion(normalizedReq);

    UBSE_LOG_INFO << "Share borrow begins, name=" << normalizedReq.name << ", requestNodeId=" << req.requestNodeId
                  << ", requestId=" << normalizedReq.requestId;
    auto lock = LoggingLockGuard(normalizedReq.name);
    auto requestNodeId = normalizedReq.requestNodeId;
    auto name = normalizedReq.name;
    resp.name = name;
    resp.requestId = normalizedReq.requestId;
    if (const auto ret = UbseMemShmMigrateService::GetInstance().CheckOperationAllowed(name); ret != UBSE_OK) {
        return ShareBorrowFailed(normalizedReq, resp,
                                 "Migration blocks new use; check migration status and error code.", ret,
                                 MemFault::BORROW_NAME_EXIST);
    }
    UbseMemShareBorrowExportObj exportObj;
    auto ret = ShareBorrowSchedule(normalizedReq, exportObj, false);
    if (ret == UBSE_ERR_NOT_SUPPORTED) {
        BorrowFailedAdvice(
            {MemFault::SHARED_CHIP_MODE_NOT_SUPPORTED, name, MemType::SHM, req.size, "", "", requestNodeId});
        BuildMemFeatureNotSupportedResp(resp, name, requestNodeId, MemOperationType::SHARED_BORROW);
        return ret;
    }
    if (ret == UBSE_ERR_EXISTED) {
        return ShareBorrowFailed(normalizedReq, resp, "Resource Exist.", UBSE_ERR_EXISTED, MemFault::BORROW_NAME_EXIST);
    }
    if (ret == UBSE_ERR_SHM_AFFINITY_PARAMS_ABNORMAL) {
        return ShareBorrowFailed(normalizedReq, resp, "Invalid Affinity parameters",
                                 UBSE_ERR_SHM_AFFINITY_PARAMS_ABNORMAL, MemFault::SHARED_BORROW_CHECK_FAILED);
    }
    if (ret == UBSE_ERR_INTERNAL) {
        return ShareBorrowFailed(normalizedReq, resp, "SetNodeIndex Failed.", UBSE_ERR_INTERNAL,
                                 MemFault::BORROW_SCHEDULE_FAILED);
    }
    if (ret != UBSE_OK) {
        return ShareBorrowFailed(normalizedReq, resp, "Failed to allocate", UBSE_ERR_ALLOCATE,
                                 MemFault::BORROW_SCHEDULE_FAILED);
    }
    exportObj.status.state = UBSE_MEM_EXPORT_RUNNING;
    exportObj.status.expectState = UBSE_MEM_EXPORT_SUCCESS;
    RegisterExportObjectDebtInfo(exportObj, name);
    ret = SendShareExportObj(exportObj, true, exportObj.algoResult.exportNumaInfos[0].nodeId);
    if (ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::BORROW_MASTER_TO_EX_SEND_FAILED, normalizedReq.name, MemType::SHM,
                            normalizedReq.size, exportObj.algoResult.exportNumaInfos[0].nodeId, "", req.requestNodeId});
        return HandleSendExportError(resp, normalizedReq, exportObj);
    }
    return UBSE_OK;
}

void FindShareBorrowObjByName(const std::string& name, std::vector<UbseMemShareBorrowExportObj>& exportObjs,
                              std::vector<UbseMemShareBorrowImportObj>& importObjs)
{
    auto [exportObjTmp, importObjTmps] = GetMaxRefCountExportObj(name);
    if (exportObjTmp) {
        UBSE_LOG_INFO << "obj_state=" << static_cast<uint32_t>(exportObjTmp->status.state);
        if (exportObjTmp->status.state == UBSE_MEM_EXPORT_SUCCESS) {
            exportObjs.push_back(*exportObjTmp);
        }
    }
    for (const auto& importObjTmp : importObjTmps) {
        UBSE_LOG_INFO << "obj_state=" << static_cast<uint32_t>(importObjTmp->status.state);
        if (importObjTmp->status.state != UBSE_MEM_IMPORT_DESTROYED) {
            importObjs.push_back(*importObjTmp);
        }
    }
    if (!exportObjs.empty() || !importObjs.empty()) {
        UBSE_LOG_INFO << "export_obj_size=" << exportObjs.size() << ", import_obj_size=" << importObjs.size();
    }
}

bool CheckRegions(const UbseMemShareAttachReq& req, const UbseMemShareBorrowExportObj& exportObj)
{
    UBSE_LOG_INFO << "Share import node id=" << req.importNodeId << ", requestId=" << req.requestId;
    if (exportObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_ERROR << "Export's exportNumaInfo is empty, requestId=" << req.requestId;
        return false;
    }
    for (const auto& node : exportObj.req.shmRegion.nodelist) {
        UBSE_LOG_INFO << "Share region node=" << node.nodeId << ", requestId=" << req.requestId;
        if (node.nodeId == req.importNodeId) {
            return true;
        }
    }
    UBSE_LOG_ERROR << "Failed to check share regions, requestId=" << req.requestId;
    return false;
}

bool ExistImportObj(const std::string& name, const std::string& nodeId,
                    const std::vector<UbseMemShareBorrowImportObj>& existImportObjs,
                    UbseMemShareBorrowImportObj& importObj)
{
    for (const auto& existImportObj : existImportObjs) {
        if (existImportObj.req.name == name && existImportObj.importNodeId == nodeId &&
            existImportObj.status.state != UBSE_MEM_IMPORT_DESTROYED) {
            importObj = existImportObj;
            return true;
        }
    }
    return false;
}

uint32_t ExistImportObjHandler(const UbseMemShareAttachReq& req, UbseMemShareBorrowImportObj importObj,
                               UbseMemOperationResp& resp, const std::string& name, const std::string& requestNodeId)
{
    for (const auto importResult : importObj.status.importResults) {
        resp.memIdList.push_back(importResult.memId);
    }
    if (!importObj.status.importResults.empty()) {
        resp.remoteNumaId = importObj.status.importResults[0].numaId;
    }
    resp.name = name;
    resp.requestNodeId = requestNodeId;
    uint64_t realSize{};
    for (const auto& numaInfo : importObj.algoResult.exportNumaInfos) {
        SafeAdd(realSize, numaInfo.size, realSize);
    }
    resp.realSize = std::to_string(realSize);
    BuildOperationRespWhenFail(resp, name, requestNodeId, "The importNodeId has attached.", UBSE_ERR_EXISTED,
                               MemOperationType::SHARED_ATTACH);
    return UBSE_ERR_EXISTED;
}

UbseResult ShmAttachPreCheck(const UbseMemShareAttachReq& req, UbseMemOperationResp& resp,
                             const std::vector<UbseMemShareBorrowExportObj>& exportObjs,
                             const std::vector<UbseMemShareBorrowImportObj>& importObjs,
                             UbseMemShareBorrowImportObj importObj)
{
    if (exportObjs.size() != 1 || exportObjs[0].algoResult.exportNumaInfos.empty() ||
        exportObjs[0].status.exportObmmInfo.empty()) {
        BorrowFailedAdvice({MemFault::SHARED_ATTACH_CHECK_FAILED, req.name, MemType::SHM, req.size, "",
                            req.importNodeId, req.importNodeId});
        BuildOperationRespWhenFail(resp, req.name, req.importNodeId, "exportObj is Invaild.", UBSE_ERR_NOT_EXIST,
                                   MemOperationType::SHARED_ATTACH);
        return UBSE_ERROR;
    }
    if (!CheckRegions(req, exportObjs[0])) {
        BorrowFailedAdvice({MemFault::SHARED_ATTACH_CHECK_FAILED, req.name, MemType::SHM, req.size, "",
                            req.importNodeId, req.importNodeId});
        BuildOperationRespWhenFail(resp, req.name, req.importNodeId, "The node is not true region.", UBSE_ERR_INTERNAL,
                                   MemOperationType::SHARED_ATTACH);
        return UBSE_ERROR_ACCES;
    }
    if (!exportObjs[0].req.udsInfo.CheckPermission(req.udsInfo)) {
        UBSE_LOG_ERROR << "name=" << req.name << " auth failed,req username=" << req.udsInfo.username
                       << ", req uid=" << req.udsInfo.uid
                       << ", export obj username=" << exportObjs[0].req.udsInfo.username
                       << ", export obj uid=" << exportObjs[0].req.udsInfo.uid;
        BorrowFailedAdvice({MemFault::SHARED_ATTACH_AUTH_FAILED, req.name, MemType::SHM, req.size, "", req.importNodeId,
                            req.importNodeId});
        BuildOperationRespWhenFail(resp, req.name, req.importNodeId, "Error auth", UBSE_ERR_AUTH_FAILED,
                                   MemOperationType::SHARED_ATTACH);
        return UBSE_ERROR_ACCES;
    }
    if (ExistImportObj(req.name, req.importNodeId, importObjs, importObj)) {
        BorrowFailedAdvice(
            {MemFault::SHARED_ATTACH_EXIST, req.name, MemType::SHM, req.size, "", req.importNodeId, req.importNodeId});
        ExistImportObjHandler(req, importObj, resp, req.name, req.importNodeId);
        return UBSE_ERR_EXISTED;
    }
    return UBSE_OK;
}

void ShareImportUpdateState(UbseMemShareBorrowImportObj& importObj, const UbseMemState& state)
{
    importObj.status.state = state;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowImportObj>().PutResource(
        importObj.importNodeId, importObj.req.name, importObj);
}

void ConstructShareImportObj(UbseMemShareBorrowImportObj& importObj, const UbseMemShareAttachReq& req)
{
    if (req.size == 0) {
        importObj.shareAttr.size = importObj.req.size;
    } else {
        importObj.shareAttr.size = req.size;
        importObj.req.size = req.size;
    }
    importObj.shareAttr.gid = req.udsInfo.gid;
    importObj.shareAttr.uid = req.udsInfo.uid;
    importObj.shareAttr.owner.uid = req.owner.uid;
    importObj.shareAttr.owner.gid = req.owner.gid;
    importObj.shareAttr.owner.pid = req.owner.pid;
    importObj.shareAttr.owner.mode = req.owner.mode;
    importObj.importNodeId = req.importNodeId;
    importObj.req.name = req.name;
    importObj.req.udsInfo = req.udsInfo;
    importObj.req.requestId = req.requestId;
    importObj.req.requestNodeId = req.requestNodeId;
    importObj.status.expectState = UBSE_MEM_IMPORT_SUCCESS;
    importObj.status.state = UBSE_MEM_IMPORT_RUNNING;
    ShareImportUpdateState(importObj, UBSE_MEM_IMPORT_RUNNING);
}

UbseResult AgentSendShareImportObj(const std::shared_ptr<UbseComModule>& comModule, SendParam& sendParam,
                                   UbseMemShareBorrowImportobjSimpoPtr& ptr, UbseBaseMessagePtr& ubseResponsePtr,
                                   const UbseMemShareBorrowImportObj& importObj)
{
    const uint32_t maxRetryTimes = GetWaitTimeOut() / SEND_RETRY_DURATION;
    auto ret = UBSE_ERROR;
    uint32_t retryCount = 0;
    while (ret != UBSE_OK && retryCount < maxRetryTimes) {
        std::string masterId{};
        ret = UbseGetMasterNodeId(masterId);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Get master nodeId failed, " << FormatRetCode(ret);
            retryCount++;
            sleep(SEND_RETRY_DURATION);
            continue;
        }
        sendParam.SetRemoteId(masterId);
        ret = comModule->RpcSend(sendParam, ptr, ubseResponsePtr);
        if (ret == UBSE_OK) {
            break;
        }
        UBSE_LOG_ERROR << "Send to importObj, name=" << importObj.req.name
                       << ", requestNodeId=" << importObj.req.requestNodeId << ", requestId=" << importObj.req.requestId
                       << ", masterNodeId=" << sendParam.GetRemoteId() << " failed, " << FormatRetCode(ret);
        retryCount++;
        sleep(SEND_RETRY_DURATION);
    }
    return ret;
}

UbseResult SendShareImportObj(const UbseMemShareBorrowImportObj& importObj, const bool isMaster,
                              const std::string& nodeId = "")
{
    auto comModule = UbseContext::GetInstance().GetModule<UbseComModule>();
    if (comModule == nullptr) {
        UBSE_LOG_ERROR << "Failed to get comModule."
                       << ", requestId=" << importObj.req.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    SendParam sendParam(nodeId, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW),
                        static_cast<uint16_t>(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_IMPORT_OBJ_CALLBACK));
    UbseMemShareBorrowImportobjSimpoPtr ptr = new (std::nothrow) UbseMemShareBorrowImportobjSimpo();
    if (ptr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr."
                       << ", requestId=" << importObj.req.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    ptr->SetUbseMesgInfo(importObj);
    UbseBaseMessagePtr ubseResponsePtr = new (std::nothrow) UbseMemCallbackMessage();
    if (ubseResponsePtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ubseResponsePtr."
                       << ", requestId=" << importObj.req.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    // 主节点向从履行侧发送
    UbseResult ret = UBSE_OK;
    if (isMaster) {
        for (int i = 0; i < SEND_RETRY_TIMES; i++) {
            ret = comModule->RpcSend(sendParam, ptr, ubseResponsePtr);
            if (ret == UBSE_OK) {
                UBSE_LOG_INFO << "Success to send importObj, name=" << importObj.req.name
                              << ", requestNodeId=" << importObj.req.requestNodeId
                              << ", requestId=" << importObj.req.requestId;
                return UBSE_OK;
            }
            UBSE_LOG_ERROR << "Failed to Send to importObj, name=" << importObj.req.name
                           << ", requestNodeId=" << importObj.req.requestNodeId << ", wait to retry"
                           << ", requestId=" << importObj.req.requestId;
            sleep(SEND_RETRY_DURATION);
        }
        UBSE_LOG_ERROR << "Failed to Send to importObj, name=" << importObj.req.name
                       << ", requestNodeId=" << importObj.req.requestNodeId
                       << ", requestId=" << importObj.req.requestId;
        return ret;
    }

    // 履行侧发回
    return AgentSendShareImportObj(comModule, sendParam, ptr, ubseResponsePtr, importObj);
}

std::string GetChipInfoBySocketId(const ubse::nodeController::UbseNodeInfo& nodeInfo, uint32_t socketId)
{
    for (const auto& [loc, cpuInfo] : nodeInfo.cpuInfos) {
        if (cpuInfo.socketId == socketId) {
            UBSE_LOG_INFO << "chipId=" << cpuInfo.chipId;
            return cpuInfo.chipId;
        }
    }
    UBSE_LOG_ERROR << "Can't find chipId in nodeInfo, socketId=" << socketId << " node Id=" << nodeInfo.nodeId;
    return "";
}

void GetPortCnaByPortId(const nodeController::UbseNodeInfo& remoteInfo, const std::string& importSlotId,
                        const std::string& importChipId, const uint32_t portId, uint32_t& portCna)
{
    for (const auto& cpuInfo : remoteInfo.cpuInfos) {
        for (const auto& [key, portInfo] : cpuInfo.second.portInfos) {
            if (portInfo.remoteSlotId != importSlotId || portInfo.remoteChipId != importChipId ||
                portInfo.portId != std::to_string(portId)) {
                continue;
            }
            portCna = portInfo.portCna;
            return;
        }
    }
    portCna = UINT32_MAX;
}

void GetMinPortInfoByCpuInfo(const nodeController::UbseNodeInfo& remoteInfo, const std::string& importSlotId,
                             const std::string& importChipId, uint32_t& minPortId, uint32_t& minPortCna)
{
    for (const auto& cpuInfo : remoteInfo.cpuInfos) {
        for (const auto& [key, portInfo] : cpuInfo.second.portInfos) {
            if (portInfo.remoteSlotId != importSlotId || portInfo.remoteChipId != importChipId) {
                continue;
            }
            uint32_t selfPortId{};
            auto ret = ubse::utils::ConvertStrToUint32(portInfo.portId, selfPortId);
            if (ret != UBSE_OK) {
                UBSE_LOG_ERROR << "portGroupIdStr(" << portInfo.portId << ") is invalid.";
                minPortId = UINT32_MAX;
                return;
            }
            minPortId > selfPortId ? minPortId = selfPortId, minPortCna = portInfo.portCna : 0;
        }
    }
}

uint32_t GetPortInfo(const std::string& importNodeId, const UbseMemShareBorrowImportObj& importObj,
                     const std::string& remoteNode, uint32_t& portId, uint32_t& portCna)
{
    auto nodeInfo = UbseNodeController::GetInstance().GetNodeById(importNodeId);
    auto remoteInfo = UbseNodeController::GetInstance().GetNodeById(remoteNode);
    std::string importChipId{};
    ubse::nodeController::UbseNodeMemCnaInfoInput cnaInput{};
    cnaInput.borrowNodeId = importNodeId;
    cnaInput.exportNodeId = remoteNode;
    cnaInput.exportSocketId = std::to_string(importObj.algoResult.exportNumaInfos[0].socketId);
    ubse::nodeController::UbseNodeMemCnaInfoOutput cnaOutput;
    if (auto ret = ubse::nodeController::UbseNodeMemGetTopologyCnaInfo(cnaInput, cnaOutput); ret != 0) {
        UBSE_LOG_ERROR << "Failed to get cna, borrowNodeId=" << cnaInput.borrowNodeId
                       << ", exportNodeId=" << cnaInput.exportNodeId << ", socketId=" << cnaInput.exportSocketId;
        return UBSE_ERROR;
    }

    uint32_t borrowSocketId{};
    auto ret = ubse::utils::ConvertStrToUint32(cnaOutput.borrowSocketId, borrowSocketId);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "portGroupIdStr(" << cnaOutput.borrowSocketId << ") is invalid.";
        return ret;
    }

    importChipId = GetChipInfoBySocketId(nodeInfo, borrowSocketId);
    if (importChipId.empty()) {
        return UBSE_ERROR;
    }
    if (importObj.req.lenderInfo.portId != UINT32_MAX) {
        GetPortCnaByPortId(remoteInfo, cnaInput.borrowNodeId, importChipId, portId, portCna);
    } else {
        GetMinPortInfoByCpuInfo(remoteInfo, cnaInput.borrowNodeId, importChipId, portId, portCna);
    }
    UBSE_LOG_INFO << "portCna=" << portCna << ", portId=" << portId;
    if (portCna == UINT32_MAX) {
        UBSE_LOG_ERROR << "Failed Get minPortCna from topoInfo";
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

uint32_t GetCnaTopoByPeerNodeInfo(const UbseMemShareAttachReq& req, const UbseMemShareBorrowExportObj& exportObj,
                                  UbseMemOperationResp& resp, UbseMemShareBorrowImportObj& importObj)
{
    auto remoteNode = exportObj.algoResult.exportNumaInfos[0].nodeId;
    if (exportObj.algoResult.exportNumaInfos[0].nodeId == req.importNodeId) {
        return UBSE_OK;
    }

    UBSE_LOG_INFO << "req info: importNodeId=" << req.importNodeId << ", exportNodeId=" << remoteNode
                  << " export socketId=" << exportObj.algoResult.exportNumaInfos[0].socketId;
    auto ret = GetCnaInfoWhenImport(exportObj.algoResult.exportNumaInfos[0].nodeId, req.importNodeId, importObj, false,
                                    importObj.req.lenderInfo.portId);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get cna info when import, " << FormatRetCode(ret)
                       << ", requestId=" << req.requestId;
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

uint32_t PrepareShareAttachImportObj(const UbseMemShareAttachReq& req, UbseMemOperationResp& resp,
                                     UbseMemShareBorrowImportObj& importObj)
{
    std::vector<UbseMemShareBorrowExportObj> exportObjs{};
    std::vector<UbseMemShareBorrowImportObj> importObjs{};
    FindShareBorrowObjByName(req.name, exportObjs, importObjs);
    if (const auto ret = ShmAttachPreCheck(req, resp, exportObjs, importObjs, importObj); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "precheck failed, " << FormatRetCode(ret) << ", requestId=" << req.requestId;
        return ret;
    }
    if (!IsMemShareModeFeatureSupported(exportObjs[0].req.ubseMemPrivData.cacheableFlag)) {
        BorrowFailedAdvice({MemFault::SHARED_CHIP_MODE_NOT_SUPPORTED, req.name, MemType::SHM, req.size, "",
                            req.requestNodeId, req.requestNodeId});
        BuildMemFeatureNotSupportedResp(resp, req.name, req.requestNodeId, MemOperationType::SHARED_ATTACH);
        return UBSE_ERR_NOT_SUPPORTED;
    }

    importObj.exportObmmInfo = exportObjs[0].status.exportObmmInfo;
    importObj.migrateInfos = exportObjs[0].migrateInfos;
    for (auto& info : importObj.migrateInfos) {
        info = ShmMigrateImportInfo(info);
    }
    importObj.algoResult = exportObjs[0].algoResult;
    importObj.req = exportObjs[0].req;
    if (GetCnaTopoByPeerNodeInfo(req, exportObjs[0], resp, importObj) != UBSE_OK) {
        BorrowFailedAdvice({MemFault::SHARED_FAULT_ATTACH_INTERNAL, req.name, MemType::SHM, req.size,
                            importObj.algoResult.exportNumaInfos[0].nodeId, req.importNodeId, req.requestNodeId});
        BuildOperationRespWhenFail(resp, req.name, req.importNodeId, "Failed to get cna info when import",
                                   UBSE_ERR_INTERNAL, MemOperationType::SHARED_ATTACH);
        return UBSE_ERR_INTERNAL;
    }
    // 共享借用算法阶段无importNumaInfos，需从exportNumaInfos和CNA信息构造导入端numa信息
    importObj.algoResult.importNumaInfos.push_back(
        {req.importNodeId, static_cast<int>(importObj.algoResult.attachSocketId),
         importObj.algoResult.exportNumaInfos[0].numaId, importObj.algoResult.exportNumaInfos[0].size});
    FillImportNumaPortAndChipId(importObj.algoResult.exportNumaInfos[0].nodeId,
                                importObj.algoResult.exportNumaInfos[0].socketId, req.importNodeId,
                                importObj.algoResult.importNumaInfos);
    return UBSE_OK;
}

uint32_t UbseMemShareAttach(const UbseMemShareAttachReq& req, UbseMemOperationResp& resp)
{
    UBSE_LOG_INFO << "Share attach begins, name=" << req.name << ", requestNodeId=" << req.requestNodeId
                  << ", requestId=" << req.requestId;
    auto lock = LoggingLockGuard(req.name + "_" + req.requestNodeId);
    // deleteAndBorrowLock 避免attach时获取到export对象后, delete紧跟着对export进行删除,导致单边导入账本
    auto deleteAndBorrowLock = LoggingLockGuard(req.name, LoggingLockGuard::LockType::READ);
    resp.requestId = req.requestId;
    if (const auto ret = UbseMemShmMigrateService::GetInstance().CheckOperationAllowed(req.name); ret != UBSE_OK) {
        BuildOperationRespWhenFail(resp, req.name, req.requestNodeId,
                                   "Migration blocks new use; check migration status and error code.", ret,
                                   MemOperationType::SHARED_ATTACH);
        return ret;
    }
    if (!IsMemShareFeatureSupported()) {
        BorrowFailedAdvice(
            {MemFault::SHARED_CHIP_NOT_SUPPORTED, req.name, MemType::SHM, req.size, "", "", req.requestNodeId});
        BuildMemFeatureNotSupportedResp(resp, req.name, req.requestNodeId, MemOperationType::SHARED_ATTACH);
        return UBSE_ERR_NOT_SUPPORTED;
    }
    if (req.importNodeId.empty()) {
        BorrowFailedAdvice(
            {MemFault::SHARED_ATTACH_CHECK_FAILED, req.name, MemType::SHM, req.size, "", "", req.requestNodeId});
        BuildOperationRespWhenFail(resp, req.name, req.importNodeId, "attach with no node is invalid.",
                                   UBSE_ERR_SHM_NODE_EMPTY, MemOperationType::SHARED_ATTACH);
        return UBSE_ERR_SHM_NODE_EMPTY;
    }
    if (WaitInitLedgerSuccess(req.importNodeId) != UBSE_OK) {
        BorrowFailedAdvice({MemFault::BORROW_IMPORT_IN_MAINTENANCE, req.name, MemType::SHM, req.size, "",
                            req.importNodeId, req.requestNodeId});
        BuildOperationRespWhenFail(resp, req.name, req.importNodeId, "importNode is not working.",
                                   UBSE_ENGINE_ERR_IMPORT_LEDGERING, MemOperationType::SHARED_ATTACH);
        return UBSE_ENGINE_ERR_IMPORT_LEDGERING;
    }
    UbseNodeControllerLockMgr::WriteLock(ClusterHandlerKey);
    UbseMemShareBorrowImportObj importObj{};
    auto ret = PrepareShareAttachImportObj(req, resp, importObj);
    if (ret != UBSE_OK) {
        UbseNodeControllerLockMgr::WriteUnLock(ClusterHandlerKey);
        return ret;
    }
    importObj.req.trustRingData.ClearReqSignedDataMemory(); // 清除import对象里请求签名信息
    UBSE_LOG_INFO << "import size=" << importObj.req.size << ", requestId=" << req.requestId;
    ConstructShareImportObj(importObj, req);
    UbseNodeControllerLockMgr::WriteUnLock(ClusterHandlerKey);
    if (auto ret = SendShareImportObj(importObj, true, req.importNodeId); ret != UBSE_OK) {
        UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowImportObj>().RemoveResource(
            importObj.importNodeId, req.name);
        BorrowFailedAdvice({MemFault::BORROW_MASTER_TO_IM_SEND_FAILED, req.name, MemType::SHM, req.size,
                            importObj.algoResult.exportNumaInfos[0].nodeId, req.importNodeId, req.requestNodeId});
        BuildOperationRespWhenFail(resp, req.name, req.importNodeId, "Failed to Send import", UBSE_ERR_INTERNAL,
                                   MemOperationType::SHARED_ATTACH);
        return UBSE_ERR_INTERNAL;
    }
    return UBSE_OK;
}

static uint32_t ShareDetachFailed(const UbseMemShareDetachReq& req, UbseMemOperationResp& resp, const std::string& msg,
                                  uint32_t errCode, MemFault faultCode)
{
    BorrowFailedAdvice({faultCode, req.name, MemType::SHM, 0, "", req.unImportNodeId, req.requestNodeId});
    BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, msg, errCode, MemOperationType::SHARED_DETACH);
    return errCode;
}
static uint32_t ShareDetachRollback(UbseMemShareBorrowImportObj& importObj, const UbseMemShareDetachReq& req,
                                    UbseMemOperationResp& resp, uint32_t ret)
{
    importObj.status.expectState = UBSE_MEM_IMPORT_SUCCESS;
    ShareImportUpdateState(importObj, UBSE_MEM_IMPORT_SUCCESS);
    BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Failed to Send import", UBSE_ERR_INTERNAL,
                               MemOperationType::SHARED_DETACH);
    return UBSE_ERR_INTERNAL;
}

uint32_t UbseMemShareDetach(const UbseMemShareDetachReq& req, UbseMemOperationResp& resp,
                            const std::string& realRequestNodeId)
{
    UBSE_LOG_INFO << "Share detach begins, name=" << req.name << ", requestNodeId=" << req.requestNodeId
                  << ", requestId=" << req.requestId << ", realRequestNodeId=" << realRequestNodeId;
    auto lock = LoggingLockGuard(req.name + "_" + req.requestNodeId);
    auto migrateLock = LoggingLockGuard(req.name, LoggingLockGuard::LockType::READ);
    resp.requestId = req.requestId;
    if (const auto ret = UbseMemShmMigrateService::GetInstance().CheckOperationAllowed(req.name, true);
        ret != UBSE_OK) {
        return ShareDetachFailed(req, resp, "Migration in progress blocks detach.", ret,
                                 MemFault::SHARED_DETACH_REQ_CONFLICT);
    }
    if (!IsMemShareFeatureSupported()) {
        BorrowFailedAdvice(
            {MemFault::SHARED_RETURN_CHIP_NOT_SUPPORTED, req.name, MemType::SHM, 0, "", "", req.requestNodeId});
        BuildMemFeatureNotSupportedResp(resp, req.name, req.requestNodeId, MemOperationType::SHARED_DETACH);
        return UBSE_ERR_NOT_SUPPORTED;
    }
    if (req.unImportNodeId.empty()) {
        return ShareDetachFailed(req, resp, "Detach with no node is invalid.", UBSE_ERR_SHM_NODE_EMPTY,
                                 MemFault::SHARED_FAULT_DETACH_INTERNAL);
    }
    if (WaitInitLedgerSuccess(req.unImportNodeId) != UBSE_OK) {
        return ShareDetachFailed(req, resp, "importNode is not ok", UBSE_ENGINE_ERR_IMPORT_LEDGERING,
                                 MemFault::RETURN_IMPORT_IN_MAINTENANCE);
    }
    std::vector<UbseMemShareBorrowExportObj> exportObjs{};
    std::vector<UbseMemShareBorrowImportObj> importObjs{};
    UbseMemShareBorrowImportObj importObj{};
    FindShareBorrowObjByName(req.name, exportObjs, importObjs);
    if (!ExistImportObj(req.name, req.unImportNodeId, importObjs, importObj)) {
        return ShareDetachFailed(req, resp, "Detach is not allowed, because the node is not attach.",
                                 UBSE_ERR_SHM_NO_ATTACH, MemFault::SHARED_DETACH_NOT_EXIST);
    }
    UbseMemStage memStage = GetMemStageByShareImportObjState(importObj, true);
    if (memStage == UbseMemStage::UBSE_CREATING || memStage == UbseMemStage::UBSE_DELETING) {
        UBSE_LOG_INFO << "resource is being borrowed or returned, name=" << req.name;
        auto ret = (memStage == UbseMemStage::UBSE_CREATING) ? UBSE_ERR_CREATING : UBSE_ERR_DELETING;
        return ShareDetachFailed(req, resp, "resource being borrowed or returned", ret,
                                 MemFault::SHARED_DETACH_REQ_CONFLICT);
    }
    if (!CheckShareDetachPermission(importObj.req.udsInfo, req.udsInfo, realRequestNodeId, importObj.importNodeId)) {
        UBSE_LOG_ERROR << "name=" << req.name << " auth failed,req username=" << req.udsInfo.username
                       << ", req uid=" << req.udsInfo.uid
                       << ", importObj obj username=" << importObj.req.udsInfo.username
                       << ", import obj uid=" << importObj.req.udsInfo.uid << "importObj.importNodeId"
                       << importObj.importNodeId << ", realRequestNodeId=" << realRequestNodeId;
        return ShareDetachFailed(req, resp, "Error auth.", UBSE_ERR_AUTH_FAILED, MemFault::SHARED_DETACH_AUTH_FAILED);
    }
    importObj.req.requestId = req.requestId;
    importObj.status.expectState = UBSE_MEM_IMPORT_DESTROYED;
    importObj.status.state = UBSE_MEM_IMPORT_DESTROYING;
    importObj.isDestroyedReportReceived = false;
    ShareImportUpdateState(importObj, UBSE_MEM_IMPORT_DESTROYING);
    //  下发importObj;
    if (auto ret = SendShareImportObj(importObj, true, req.unImportNodeId); ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_IM_SEND_FAILED, req.name, MemType::SHM, 0,
                            importObj.algoResult.exportNumaInfos[0].nodeId, req.unImportNodeId, req.requestNodeId});
        return ShareDetachRollback(importObj, req, resp, ret);
    }
    return UBSE_OK;
}

void ShareExportUpdateState(UbseMemShareBorrowExportObj& exportObj, const UbseMemState& state)
{
    if (exportObj.algoResult.exportNumaInfos.empty()) {
        return;
    }
    exportObj.status.state = state;
    UBSE_LOG_INFO << "Update share export state, name=" << exportObj.req.name << ", state=" << state
                  << ", requestId=" << exportObj.req.requestId;
    auto& ledger = UbseMemDebtLedger::GetInstance();
    ledger.GetDebtMap<UbseMemShareBorrowExportObj>().PutResource(exportObj.algoResult.exportNumaInfos[0].nodeId,
                                                                 exportObj.req.name, exportObj);
}

void EraseShareExport(const UbseMemShareBorrowExportObj& exportObj)
{
    if (exportObj.algoResult.exportNumaInfos.empty()) {
        return;
    }
    auto exportNodeId = exportObj.algoResult.exportNumaInfos[0].nodeId;
    auto name = exportObj.req.name;
    UBSE_LOG_INFO << "Erase share export, name=" << exportObj.req.name << ", requestId=" << exportObj.req.requestId;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowExportObj>().RemoveResource(exportNodeId, name);
}

void EraseShareImport(const UbseMemShareBorrowImportObj& importObj)
{
    auto name = importObj.req.name;
    auto importNodeId = importObj.importNodeId;
    UBSE_LOG_INFO << "Erase share import, name=" << importObj.req.name << ", requestId=" << importObj.req.requestId;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowImportObj>().RemoveResource(importNodeId, name);
}

void ShareExportFillResp(UbseMemOperationResp& resp, const UbseMemShareBorrowExportObj& exportObj)
{
    for (const auto obmmInfo : exportObj.status.exportObmmInfo) {
        resp.memIdList.push_back(obmmInfo.memId);
    }
}

uint32_t SendShareExport(const UbseMemShareBorrowExportObj& exportObj, const std::string& name,
                         const std::string& exportNodeId)
{
    auto res = SendShareExportObj(exportObj, false);
    if (res != UBSE_OK) {
        BorrowFailedAdvice({MemFault::BORROW_EXPORT_SEND_FAILED, name, MemType::SHM, exportObj.req.size, exportNodeId,
                            "", exportObj.req.requestNodeId});
    }
    return res;
}

uint32_t ShareExportExecute(UbseMemShareBorrowExportObj& exportObj, const std::string& exportNodeId)
{
    UBSE_LOG_INFO << "share migrate export, name=" << exportObj.req.name << ", requestId=" << exportObj.req.requestId;
    auto name = exportObj.req.name;
    auto requestNodeId = exportObj.req.requestNodeId;
    ShareExportUpdateState(exportObj, UBSE_MEM_EXPORT_RUNNING);
    if (auto ret = UbseMmiInterface::GetInstance().ShmExportExecutor(exportObj); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to export, name=" << name << ", requestNodeId=" << requestNodeId
                       << ", requestId=" << exportObj.req.requestId;
        BorrowFailedAdvice({MemFault::BORROW_OBMM_EXPORT_FAILED, name, MemType::SHM, exportObj.req.size, exportNodeId,
                            "", requestNodeId});
        exportObj.errorCode = ret;
        exportObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
        EraseShareExport(exportObj);
        return ret;
    }
    UBSE_LOG_INFO << "Success to export share, name=" << name << ", requestId=" << exportObj.req.requestId;
    UBSE_AUDIT_RUNTIME_ALLOC << name << " on Node: " << exportNodeId << " ShareMemory Export"
                             << std::to_string(exportObj.req.size) << "Bytes Success";
    // 高安配置下签名并验签
    if (IsHighSafety()) {
        UbseExportSignReq trustReq{exportObj.req.trustRingData.reqSignedData, "share"};
        trustReq.exportObmmInfo = exportObj.status.exportObmmInfo;
        trustReq.trustRingId = exportObj.req.trustRingData.trustRingId;
        if (const auto ret = UbseMemSignVerifier::SignAndVerify(trustReq, exportObj.req.trustRingData.lendSignedDatas);
            ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to sign for lend information, " << FormatRetCode(ret);
            exportObj.errorCode = ret;
            exportObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
            EraseShareExport(exportObj);
            return ret;
        }
    }
    exportObj.req.trustRingData.ClearReqSignedDataMemory();
    ShareExportUpdateState(exportObj, UBSE_MEM_EXPORT_SUCCESS);
    return UBSE_OK;
}

uint32_t ShareExportRunningAgentCallback(UbseMemOperationResp& resp, UbseMemShareBorrowExportObj& exportObj,
                                         const std::string& name, const std::string& requestNodeId,
                                         const std::string& exportNodeId)
{
    UBSE_LOG_INFO << "Share export running agent callback. name=" << name << ", requestId=" << exportObj.req.requestId;
    auto& ledger = UbseMemDebtLedger::GetInstance();
    auto existingObj = ledger.GetDebtMap<UbseMemShareBorrowExportObj>().GetResource(exportNodeId, exportObj.req.name);
    if (existingObj && existingObj->status.state == ubse::adapter_plugins::mmi::UBSE_MEM_EXPORT_SUCCESS) {
        return UBSE_OK;
    }
    if (auto ret = ShareExportExecute(exportObj, exportNodeId); ret != UBSE_OK) {
        // 账本清理由异步归还链负责。
        return SendShareExport(exportObj, name, exportNodeId);
    }
    return SendShareExport(exportObj, name, exportNodeId);
}

uint32_t ShareExportDestroyingAgentCallback(UbseMemOperationResp& resp, UbseMemShareBorrowExportObj& exportObj,
                                            const std::string& name, const std::string& requestNodeId,
                                            const std::string& exportNodeId)
{
    UBSE_LOG_INFO << "Share export Destroying agent callback. name=" << name
                  << ", requestId=" << exportObj.req.requestId;
    // 如果Agent侧不存在或DESTROYED，则直接返回已销毁.
    auto objPtr =
        UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowExportObj>().GetResource(exportNodeId, name);
    bool directReply = (objPtr == nullptr);
    if (directReply) {
        exportObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
        if (auto ret = SendShareExportObj(exportObj, false); ret != UBSE_OK) {
            BorrowFailedAdvice(
                {MemFault::RETURN_EXPORT_SEND_FAILED, name, MemType::SHM, 0, exportNodeId, "", requestNodeId});
            return ret;
        }
        return UBSE_OK;
    }
    ShareExportUpdateState(exportObj, UBSE_MEM_EXPORT_DESTROYING);
    if (auto ret = UbseMmiInterface::GetInstance().ShmUnExportExecutor(exportObj); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Success to unexport, name=" << name << ", requestId=" << exportObj.req.requestId;
        BorrowFailedAdvice(
            {MemFault::RETURN_OBMM_EXPORT_FAILED, name, MemType::SHM, 0, exportNodeId, "", requestNodeId});
        exportObj.errorCode = ret;
        ShareExportUpdateState(exportObj, UBSE_MEM_EXPORT_SUCCESS);
        if (ret = SendShareExportObj(exportObj, false); ret != UBSE_OK) {
            BorrowFailedAdvice(
                {MemFault::RETURN_EXPORT_SEND_FAILED, name, MemType::SHM, 0, exportNodeId, "", requestNodeId});
        }
        return ret;
    }
    UBSE_LOG_INFO << "Success to unexport share, name=" << name << ", requestId=" << exportObj.req.requestId;
    UBSE_AUDIT_RUNTIME_DEALLOC << name << " on Node: " << exportNodeId << " ShareMemory UnExport "
                               << std::to_string(exportObj.req.size) << " Bytes Success";
    exportObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
    EraseShareExport(exportObj);
    if (auto ret = SendShareExportObj(exportObj, false); ret != UBSE_OK) {
        BorrowFailedAdvice(
            {MemFault::RETURN_EXPORT_SEND_FAILED, name, MemType::SHM, 0, exportNodeId, "", requestNodeId});
        return ret;
    }
    return UBSE_OK;
}

uint32_t ShareExportAgentCallback(const std::string& exportNodeId, UbseMemShareBorrowExportObj& exportObj,
                                  const std::string& name)
{
    UBSE_LOG_INFO << "Share export agent callback name=" << name << ", state=" << exportObj.status.state
                  << ", requestId=" << exportObj.req.requestId;
    auto lock = LoggingLockGuard(name);
    UbseMemOperationResp resp{
        .name = exportObj.req.name, .requestNodeId = exportObj.req.requestNodeId, .requestId = exportObj.req.requestId};
    auto requestNodeId = exportObj.req.requestNodeId;
    if (exportObj.status.state == UBSE_MEM_EXPORT_RUNNING) {
        return ShareExportRunningAgentCallback(resp, exportObj, name, requestNodeId, exportNodeId);
    }
    return ShareExportDestroyingAgentCallback(resp, exportObj, name, requestNodeId, exportNodeId);
}

static void EraseReleasedShareMigrateSession(const std::string& name)
{
    // 调用方持有同名资源锁。旧源删除完成不代表整个共享内存已释放，
    // 必须检查所有节点的导出和导入账本，不能只依赖当前名称索引。
    const auto hasResource = [&name](const auto& maps) {
        for (const auto& [nodeId, nodeMap] : maps) {
            if (nodeMap != nullptr && nodeMap->Get(name) != nullptr) {
                UBSE_LOG_INFO << "Retain migrate session while shared resource exists, name=" << name
                              << ", nodeId=" << nodeId;
                return true;
            }
        }
        return false;
    };
    auto& ledger = UbseMemDebtLedger::GetInstance();
    if (hasResource(ledger.GetDebtMap<UbseMemShareBorrowExportObj>().GetAllNodeMaps()) ||
        hasResource(ledger.GetDebtMap<UbseMemShareBorrowImportObj>().GetAllNodeMaps())) {
        return;
    }
    UbseMemShmMigrateSessionManager::GetInstance().EraseTerminalSession(name);
}

static uint32_t ShareExportReturnCallback(const std::string& exportNodeId, UbseMemShareBorrowExportObj& exportObj,
                                          UbseMemOperationResp& resp)
{
    // DeleteShareExport的内部清理没有请求方；账本已删除时，重复通知不再回收账户。
    if (exportObj.returnReq.requestNodeId.empty() &&
        UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowExportObj>().GetResource(
            exportNodeId, exportObj.req.name) == nullptr) {
        return UBSE_OK;
    }
    // 迟到回包防护：任何账户或账本变更前，先核验回包是否属于当前账本资源；
    // 上一轮删除结果与当前迁移标记或设备memId不一致时只记录，不操作当前资源。
    const auto current = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowExportObj>().GetResource(
        exportNodeId, exportObj.req.name);
    if (current != nullptr && !IsSameExportResource(*current, exportObj)) {
        UBSE_LOG_WARN << "Ignore stale export delete result, name=" << exportObj.req.name << ", nodeId=" << exportNodeId
                      << ", requestId=" << exportObj.req.requestId << ", currentState=" << current->status.state
                      << ", resultState=" << exportObj.status.state;
        return UBSE_OK;
    }
    if (!HasAgentAlreadyReported<UbseMemShareBorrowExportObj>(
            exportObj.req.name, exportNodeId, &UbseMemShareBorrowExportObj::isDestroyedReportReceived)) {
        UBSE_LOG_INFO << "No need to callback for export destroyed, name=" << exportObj.req.name
                      << ", requestId=" << exportObj.req.requestId;
        return UBSE_OK;
    }
    exportObj.isDestroyedReportReceived = true;
    auto req = exportObj.returnReq;
    std::string requestNodeId = req.requestNodeId;
    resp.requestNodeId = requestNodeId;
    resp.requestId = req.requestId;
    if (exportObj.status.state == UBSE_MEM_EXPORT_DESTROYED) {
        UBSE_LOG_INFO << "shm callback exportObjStateChange, name=" << exportObj.req.name
                      << ", requestId=" << exportObj.req.requestId;
        // 先确认调度账户回收，避免账本先删后账户失败。
        if (const auto ret = SchedulerImpl::GetInstance().MemoryObjChangeHandler(exportObj); ret != UBSE_OK) {
            UBSE_LOG_ERROR << "shm export account cleanup failed, name=" << exportObj.req.name << ", ret=" << ret;
            return ret;
        }
        EraseShareExport(exportObj);
        EraseReleasedShareMigrateSession(exportObj.req.name);
        UBSE_LOG_INFO << "shm return, name=" << exportObj.req.name << ", requestId=" << exportObj.req.requestId;
        // requestNodeId为空则当前场景为对账删除导出账本
        if (requestNodeId.empty()) {
            return UBSE_OK;
        }
        if (auto ret = BuildOperationRespWhenSuccess(resp, UBSE_OK, MemOperationType::SHARED_RETURN); ret != UBSE_OK) {
            BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, exportObj.req.name, MemType::SHM, 0,
                                exportNodeId, "", exportObj.req.requestNodeId});
            return ret;
        }
        return UBSE_OK;
    }
    // 归还失败
    ShareExportUpdateState(exportObj, UBSE_MEM_EXPORT_SUCCESS);
    // requestNodeId为空则当前场景为对账删除导出账本
    if (requestNodeId.empty()) {
        return UBSE_OK;
    }
    auto ret = BuildOperationRespWhenFail(resp, exportObj.req.name, requestNodeId, "Failed to unexport",
                                          exportObj.errorCode, MemOperationType::SHARED_RETURN);
    if (ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, exportObj.req.name, MemType::SHM, 0,
                            exportNodeId, "", exportObj.req.requestNodeId});
    }
    return exportObj.errorCode;
}

uint32_t ShareExportMasterCallback(const std::string& exportNodeId, UbseMemShareBorrowExportObj& exportObj)
{
    UBSE_LOG_INFO << "Share export master callback name=" << exportObj.req.name << ", state=" << exportObj.status.state
                  << ", requestId=" << exportObj.req.requestId;
    auto lock = LoggingLockGuard(exportObj.req.name);
    auto name = exportObj.req.name;
    UbseMemOperationResp resp{
        .name = exportObj.req.name, .requestNodeId = exportObj.req.requestNodeId, .requestId = exportObj.req.requestId};
    if (exportObj.status.expectState == UBSE_MEM_EXPORT_SUCCESS) {
        if (!HasAgentAlreadyReported<UbseMemShareBorrowExportObj>(
                exportObj.req.name, exportNodeId, &UbseMemShareBorrowExportObj::isCreateReportReceived)) {
            UBSE_LOG_INFO << "No need to callback for export created, name=" << exportObj.req.name
                          << ", requestId=" << exportObj.req.requestId;
            return UBSE_OK;
        }
        exportObj.isCreateReportReceived = true;
        auto copy = exportObj;
        if (exportObj.status.state == UBSE_MEM_EXPORT_DESTROYED) {
            EraseShareExport(exportObj);
            copy.status.state = UBSE_MEM_STATE_FAILED;
            SchedulerImpl::GetInstance().MemoryObjChangeHandler(copy);
            BuildOperationRespWhenFail(resp, exportObj.req.name, exportObj.req.requestNodeId, "Failed to export",
                                       exportObj.errorCode, MemOperationType::SHARED_BORROW);
            return exportObj.errorCode;
        }
        ShareExportFillResp(resp, exportObj);
        ShareExportUpdateState(exportObj, UBSE_MEM_EXPORT_SUCCESS);
        SchedulerImpl::GetInstance().MemoryObjChangeHandler(copy);
        UBSE_LOG_INFO << "this is shm callback before shm exportObjstateChange, name=" << exportObj.req.name
                      << ", requestId=" << exportObj.req.requestId;
        auto ret = BuildOperationRespWhenSuccess(resp, UBSE_OK, MemOperationType::SHARED_BORROW);
        if (ret != UBSE_OK) {
            BorrowFailedAdvice({MemFault::BORROW_MASTER_TO_REQ_SEND_FAILED, exportObj.req.name, MemType::SHM,
                                exportObj.req.size, exportNodeId, "", exportObj.req.requestNodeId});
        }
        return ret;
    }
    // 归还逻辑
    if (exportObj.status.expectState == UBSE_MEM_EXPORT_DESTROYED) {
        return ShareExportReturnCallback(exportNodeId, exportObj, resp);
    }
    return UBSE_OK;
}

uint32_t UbseMemShareBorrowExportObjCallback(const UbseMemShareBorrowExportObj& exportObj)
{
    UbseRoleInfo currentNodeInfo{};
    UbseGetCurrentNodeInfo(currentNodeInfo);
    if (exportObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_WARN << "The exportObj with no export numa info will be ignored.";
        return UBSE_ERROR;
    }
    auto exportNodeId = exportObj.algoResult.exportNumaInfos[0].nodeId;
    auto name = exportObj.req.name;
    auto copy = exportObj;

    if (exportNodeId == currentNodeInfo.nodeId &&
        (exportObj.status.state == UBSE_MEM_EXPORT_RUNNING || exportObj.status.state == UBSE_MEM_EXPORT_DESTROYING)) {
        return ShareExportAgentCallback(exportNodeId, copy, name);
    }
    return ShareExportMasterCallback(exportNodeId, copy);
}
void ShareImportFillResp(UbseMemOperationResp& resp, const UbseMemShareBorrowImportObj& importObj)
{
    for (const auto& importResult : importObj.status.importResults) {
        resp.memIdList.push_back(importResult.memId);
    }
    uint64_t realSize{};
    for (const auto& numaInfo : importObj.algoResult.exportNumaInfos) {
        realSize += numaInfo.size;
    }
    resp.realSize = std::to_string(realSize);
}

uint32_t RealImportDecoder(const std::pair<uint32_t, uint32_t>& chipDiePair, UbseMemShareBorrowImportObj& importObj)
{
    std::pair<uint32_t, uint32_t> remoteChipDiePair{};
    auto res = decoder::utils::MemDecoderUtils::GetChipAndDieId(importObj.algoResult.exportNumaInfos[0].socketId,
                                                                remoteChipDiePair);
    if (res != UBSE_OK) {
        UBSE_LOG_ERROR << "GetChipAndDieId by socketId failed";
        BorrowFailedAdvice({MemFault::BORROW_FAULT_IMPORT_INTERNAL, importObj.req.name, MemType::SHM,
                            importObj.req.size, importObj.algoResult.exportNumaInfos[0].nodeId, importObj.importNodeId,
                            importObj.importNodeId});
        return UBSE_ERR_INTERNAL;
    }
    decoder::utils::ImportDecoderParam importParam{};
    decoder::utils::MemDecoderUtils::SetImportDecoderParam(importParam, importObj.req.ubseMemPrivData);
    importParam.isHighSafety = IsHighSafety();
    importParam.trustRingData = importObj.req.trustRingData;
    importParam.type = decoder::utils::DecoderBorrowType::SHARE;
    res = ImportToAddDecoderEntry(chipDiePair, importObj.exportObmmInfo, importParam, importObj.status);
    if (res != UBSE_OK) {
        UBSE_LOG_ERROR << "ImportToAddDecoderEntry failed, res=" << res;
        BorrowFailedAdvice({MemFault::BORROW_DECODE_FAILED, importObj.req.name, MemType::SHM, importObj.req.size,
                            importObj.algoResult.exportNumaInfos[0].nodeId, importObj.importNodeId,
                            importObj.importNodeId});
        uint8_t decoderId = decoder::utils::MemDecoderUtils::GetDecoderIdByPrivData(importObj.req.ubseMemPrivData);
        UnimportToDelDecoderEntry(chipDiePair, importObj.status, decoderId);
        return UBSE_ERR_INTERNAL;
    }
    importObj.req.trustRingData.ClearLendSignedDataMemory();
    return UBSE_OK;
}

uint32_t ShareImportRunningHandler(UbseMemOperationResp& resp, UbseMemShareBorrowImportObj& importObj,
                                   const std::string& name, const std::string& requestNodeId)
{
    UBSE_LOG_INFO << "ShareImportRunningAgent callback. name=" << name << ", requestId=" << importObj.req.requestId;
    auto oldImportObjPtr = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowImportObj>().GetResource(
        importObj.importNodeId, importObj.req.name);
    if (oldImportObjPtr && oldImportObjPtr->status.state == ubse::adapter_plugins::mmi::UBSE_MEM_IMPORT_SUCCESS) {
        return UBSE_OK;
    }
    bool realExe = importObj.importNodeId == importObj.algoResult.exportNumaInfos[0].nodeId ? false : true;
    std::pair<uint32_t, uint32_t> chipDiePair{};
    if (realExe) {
        auto res = decoder::utils::MemDecoderUtils::GetChipAndDieId(importObj.algoResult.attachSocketId, chipDiePair);
        if (res != UBSE_OK) {
            UBSE_LOG_ERROR << "GetChipAndDieId by socketId failed";
            BorrowFailedAdvice({MemFault::BORROW_FAULT_IMPORT_INTERNAL, importObj.req.name, MemType::SHM,
                                importObj.req.size, importObj.algoResult.exportNumaInfos[0].nodeId,
                                importObj.importNodeId, importObj.importNodeId});
            return UBSE_ERR_INTERNAL;
        }
    }
    {
        std::shared_lock lock(GetDecoderImportMutex());
        if (realExe) {
            if (auto ret = RealImportDecoder(chipDiePair, importObj); ret != UBSE_OK) {
                return ret;
            }
        }
        ShareImportUpdateState(importObj, UBSE_MEM_IMPORT_RUNNING);
    }
    if (auto ret = UbseMmiInterface::GetInstance().ShmImportExecutor(importObj); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to import, name=" << name << ", requestNodeId=" << requestNodeId
                       << ", requestId=" << importObj.req.requestId;
        BorrowFailedAdvice({MemFault::BORROW_OBMM_IMPORT_FAILED, name, MemType::SHM, importObj.req.size,
                            importObj.algoResult.exportNumaInfos[0].nodeId, requestNodeId, requestNodeId});
        if (realExe) {
            uint8_t decoderId = decoder::utils::MemDecoderUtils::GetDecoderIdByPrivData(importObj.req.ubseMemPrivData);
            UnimportToDelDecoderEntry(chipDiePair, importObj.status, decoderId);
        }
        EraseShareImport(importObj);
        return ret;
    }
    UBSE_LOG_INFO << "Success to import share, name=" << name << ", requestId=" << importObj.req.requestId;
    UBSE_AUDIT_RUNTIME_ALLOC << name << " on Node: " << importObj.importNodeId << " ShareMemory Import "
                             << std::to_string(importObj.req.size) << " Bytes Success";
    AsyncTryEnableSei();
    return UBSE_OK;
}

uint32_t ShareImportRunningAgentCallBack(UbseMemOperationResp& resp, UbseMemShareBorrowImportObj& importObj,
                                         const std::string& name, const std::string& requestNodeId)
{
    auto nowObjPtr = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowImportObj>().GetResource(
        importObj.importNodeId, importObj.req.name);
    if (nowObjPtr && nowObjPtr->status.state == ubse::adapter_plugins::mmi::UBSE_MEM_IMPORT_SUCCESS) {
        return UBSE_OK;
    }
    auto res = ShareImportRunningHandler(resp, importObj, name, requestNodeId);
    if (res != UBSE_OK) {
        importObj.errorCode = res;
        importObj.status.state = UBSE_MEM_IMPORT_DESTROYED;
    } else {
        ShareImportUpdateState(importObj, UBSE_MEM_IMPORT_SUCCESS);
    }
    if (res = SendShareImportObj(importObj, false); res != UBSE_OK) {
        BorrowFailedAdvice({MemFault::BORROW_IMPORT_SEND_FAILED, importObj.req.name, MemType::SHM, importObj.req.size,
                            importObj.algoResult.exportNumaInfos[0].nodeId, importObj.importNodeId, requestNodeId});
    }
    return res;
}

UbseMemShareBorrowImportObj BuildShareUnimportRequest(const UbseMemShareBorrowImportObj& importObj)
{
    auto request = importObj;
    const auto exp = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowExportObj>().GetResource(
        importObj.importNodeId, importObj.req.name);
    if (!exp) {
        return request;
    }
    std::unordered_set<uint64_t> exportIds;
    for (const auto& block : exp->status.exportObmmInfo) {
        if (block.memIdStatus != UB_MEM_SWITCHING && block.desc.length != 0) {
            exportIds.insert(block.memId);
        }
    }
    auto& results = request.status.importResults;
    const auto before = results.size();
    results.erase(std::remove_if(results.begin(), results.end(),
                                 [&](const auto& block) { return exportIds.count(block.memId) != 0; }),
                  results.end());
    if (before != results.size()) {
        UBSE_LOG_INFO << "Unimport skips blocks has exported, name=" << importObj.req.name
                      << ", requestId=" << importObj.req.requestId << ", total=" << before
                      << ", skipped=" << (before - results.size());
    }
    return request;
}

bool CloseStuckSwitchGapBlocks(const UbseMemShareBorrowImportObj& importObj)
{
    if (!UbseMmiInterface::GetInstance().IsShmSwitchSupported()) {
        UBSE_LOG_WARN << "shm switch not supported, name=" << importObj.req.name;
        return false;
    }
    const auto& importResults = importObj.status.importResults;
    bool triggered = false;
    for (size_t b = 0; b < importResults.size(); ++b) {
        ubse::adapter_plugins::mmi::ObmmSwitchState switchState{};
        if (UbseMmiInterface::GetInstance().ReadShmSwitchState(importResults[b].memId, switchState) != UBSE_OK) {
            UBSE_LOG_WARN << "Read switch state failed during unimport, name=" << importObj.req.name
                          << ", indexId=" << b << ", memId=" << importResults[b].memId;
            continue;
        }
        // obmm gap态：等待switch_end，其余状态不执行end
        if (switchState != ubse::adapter_plugins::mmi::ObmmSwitchState::AWAIT_READY) {
            continue;
        }
        UbseMemShmSwitchObj device{};
        device.name = importObj.req.name;
        device.importNodeId = importObj.importNodeId;
        device.oldImportMemId = importResults[b].memId;
        triggered = true;
        const auto ret = UbseMmiInterface::GetInstance().ShmSwitchEndExecutor(device, false);
        UBSE_LOG_WARN << "Close stuck switch gap on unimport, name=" << importObj.req.name << ", indexId=" << b
                      << ", memId=" << importResults[b].memId << ", ret=" << ret;
    }
    return triggered;
}

uint32_t ShareImportDestroyingHandler(UbseMemOperationResp& resp, UbseMemShareBorrowImportObj& importObj,
                                      const std::string& name, const std::string& requestNodeId)
{
    UBSE_LOG_INFO << "Share import destroying agent callback. name=" << name
                  << ", requestId=" << importObj.req.requestId;
    // 如果Agent侧不存在或DESTROYED，则直接返回已销毁.
    auto objPtr = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowImportObj>().GetResource(
        importObj.importNodeId, name);
    bool directReply = (objPtr == nullptr);
    if (directReply) {
        return UBSE_OK;
    }
    ShareImportUpdateState(importObj, UBSE_MEM_IMPORT_DESTROYING);
    auto request = BuildShareUnimportRequest(importObj);
    auto ret = UbseMmiInterface::GetInstance().ShmUnImportExecutor(request);
    if (ret != UBSE_OK && CloseStuckSwitchGapBlocks(request)) {
        std::this_thread::sleep_for(SWITCH_GAP_END_SETTLE_TIME); // 等待end(0)生效,兜底路径耗时长可接受
        // 残留gap已通过end(0)回退结束切换，重试一次unimport
        UBSE_LOG_WARN << "Retry share unimport after closing stuck switch gap, name=" << name
                      << ", requestId=" << importObj.req.requestId;
        ret = UbseMmiInterface::GetInstance().ShmUnImportExecutor(request);
    }
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to unimport name=" << name << ", requestId=" << importObj.req.requestId;
        BorrowFailedAdvice({MemFault::RETURN_OBMM_IMPORT_FAILED, importObj.req.name, MemType::SHM, 0,
                            importObj.algoResult.exportNumaInfos[0].nodeId, importObj.importNodeId, requestNodeId});
        return ret;
    }
    UBSE_LOG_INFO << "Success to unimport share. name=" << name << ", requestId=" << importObj.req.requestId;
    UBSE_AUDIT_RUNTIME_DEALLOC << name << " on Node: " << importObj.importNodeId << " ShareMemory UnImport "
                               << std::to_string(importObj.req.size) << " Bytes Success";

    bool realExe = !(importObj.importNodeId == importObj.algoResult.exportNumaInfos[0].nodeId);
    if (realExe) {
        std::pair<uint32_t, uint32_t> chipDiePair{};
        auto res = decoder::utils::MemDecoderUtils::GetChipAndDieId(importObj.algoResult.attachSocketId, chipDiePair);
        if (res != UBSE_OK) {
            UBSE_LOG_ERROR << "GetChipAndDieId by socketId failed";
        }
        uint8_t decoderId = decoder::utils::MemDecoderUtils::GetDecoderIdByPrivData(importObj.req.ubseMemPrivData);
        UnimportToDelDecoderEntry(chipDiePair, importObj.status, decoderId);
    }
    if (!importObj.status.decoderResult.empty()) {
        UBSE_LOG_ERROR << "UnimportToDelDecoderEntry failed";
    }
    return UBSE_OK;
}

uint32_t ShareImportDestroyingAgentCallBack(UbseMemOperationResp& resp, UbseMemShareBorrowImportObj& importObj,
                                            const std::string& name, const std::string& requestNodeId)
{
    auto res = ShareImportDestroyingHandler(resp, importObj, name, requestNodeId);
    if (res != UBSE_OK) {
        importObj.errorCode = res;
        ShareImportUpdateState(importObj, UBSE_MEM_IMPORT_ABNORMAL);
        UBSE_LOG_ERROR << "ShareUnImport Failed, Failed count:" << ++g_shareUnimportFailedCount
                       << ". advice: Caller should clear memory and retry. "
                       << "If failures persist, migrate the workload and restart the host.";
    } else {
        importObj.status.state = UBSE_MEM_IMPORT_DESTROYED;
        EraseShareImport(importObj);
        AsyncTryDisableSei();
    }
    if (auto ret = SendShareImportObj(importObj, false); ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::RETURN_IMPORT_SEND_FAILED, name, MemType::SHM, 0,
                            importObj.algoResult.exportNumaInfos[0].nodeId, importObj.importNodeId, requestNodeId});
        return ret;
    }
    return UBSE_OK;
}

uint32_t ShareImportAgentCallBack(UbseMemShareBorrowImportObj& importObj, const std::string& name,
                                  const std::string& requestNodeId)
{
    UBSE_LOG_INFO << "Share import agent callback. name=" << name << ", state=" << importObj.status.state
                  << ", requestId=" << importObj.req.requestId;
    auto lock = LoggingLockGuard(name);
    UbseMemOperationResp resp{
        .name = importObj.req.name, .requestNodeId = importObj.req.requestNodeId, .requestId = importObj.req.requestId};
    if (importObj.status.state == UBSE_MEM_IMPORT_RUNNING) {
        return ShareImportRunningAgentCallBack(resp, importObj, name, requestNodeId);
    }
    // 如果Agent侧不存在或DESTROYED，则直接返回已销毁.
    return ShareImportDestroyingAgentCallBack(resp, importObj, name, requestNodeId);
}

static uint32_t ShareImportMasterCreateCallback(UbseMemShareBorrowImportObj& importObj, UbseMemOperationResp& resp)
{
    if (!HasAgentAlreadyReported<UbseMemShareBorrowImportObj>(importObj.req.name, importObj.importNodeId,
                                                              &UbseMemShareBorrowImportObj::isCreateReportReceived)) {
        UBSE_LOG_INFO << "No need to callback for export created, name=" << importObj.req.name
                      << ", requestId=" << importObj.req.requestId;
        return UBSE_OK;
    }
    importObj.isCreateReportReceived = true;
    if (importObj.status.state == UBSE_MEM_IMPORT_SUCCESS) {
        ShareImportUpdateState(importObj, importObj.status.state);
        ShareImportFillResp(resp, importObj);
        UBSE_LOG_INFO << "this is shm callback before shm importObjstateChange, name=" << importObj.req.name
                      << ", requestId=" << importObj.req.requestId;
        SchedulerImpl::GetInstance().MemoryObjChangeHandler(importObj);
        if (auto ret = BuildOperationRespWhenSuccess(resp, UBSE_OK, MemOperationType::SHARED_ATTACH); ret != UBSE_OK) {
            BorrowFailedAdvice({MemFault::BORROW_MASTER_TO_REQ_SEND_FAILED, importObj.req.name, MemType::SHM,
                                importObj.req.size, importObj.algoResult.exportNumaInfos[0].nodeId,
                                importObj.importNodeId, importObj.req.requestNodeId});
            return ret;
        }
        return UBSE_OK;
    }
    EraseShareImport(importObj);
    auto ret = BuildOperationRespWhenFail(resp, importObj.req.name, importObj.req.requestNodeId, "Failed to import.",
                                          importObj.errorCode, MemOperationType::SHARED_ATTACH);
    if (ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::BORROW_MASTER_TO_REQ_SEND_FAILED, importObj.req.name, MemType::SHM,
                            importObj.req.size, importObj.algoResult.exportNumaInfos[0].nodeId, importObj.importNodeId,
                            importObj.req.requestNodeId});
    }
    return importObj.errorCode;
}

static uint32_t ShareImportMasterDestroyCallback(UbseMemShareBorrowImportObj& importObj, UbseMemOperationResp& resp)
{
    if (!HasAgentAlreadyReported<UbseMemShareBorrowImportObj>(
            importObj.req.name, importObj.importNodeId, &UbseMemShareBorrowImportObj::isDestroyedReportReceived)) {
        UBSE_LOG_INFO << "No need to callback for export destroyed, name=" << importObj.req.name
                      << ", requestId=" << importObj.req.requestId;
        return UBSE_OK;
    }
    importObj.isDestroyedReportReceived = true;
    if (importObj.status.state == UBSE_MEM_IMPORT_DESTROYED) {
        EraseShareImport(importObj);
        UBSE_LOG_INFO << "this is shm callback before shm importObjstateChange, name=" << importObj.req.name
                      << ", requestId=" << importObj.req.requestId;
        SchedulerImpl::GetInstance().MemoryObjChangeHandler(importObj);
        if (resp.requestNodeId.empty()) {
            // 迁移场景为无请求方删除，不再构建响应
            UBSE_LOG_WARN << "resp.requestNodeId is empty, skip to report";
            return UBSE_OK;
        }
        auto ret = BuildOperationRespWhenSuccess(resp, UBSE_OK, MemOperationType::SHARED_DETACH);
        if (ret != UBSE_OK) {
            BorrowFailedAdvice(
                {MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, importObj.req.name, MemType::SHM, 0,
                 importObj.algoResult.exportNumaInfos.empty() ? "" : importObj.algoResult.exportNumaInfos[0].nodeId,
                 importObj.importNodeId, importObj.req.requestNodeId});
        }
        return ret;
    }
    ShareImportUpdateState(importObj, importObj.status.state);
    if (resp.requestNodeId.empty()) {
        UBSE_LOG_WARN << "resp.requestNodeId is empty, skip to report";
        return importObj.errorCode;
    }
    auto ret = BuildOperationRespWhenFail(resp, importObj.req.name, importObj.req.requestNodeId, "Failed to unimport.",
                                          importObj.errorCode, MemOperationType::SHARED_DETACH);
    if (ret != UBSE_OK) {
        BorrowFailedAdvice(
            {MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, importObj.req.name, MemType::SHM, 0,
             importObj.algoResult.exportNumaInfos.empty() ? "" : importObj.algoResult.exportNumaInfos[0].nodeId,
             importObj.importNodeId, importObj.req.requestNodeId});
    }
    return importObj.errorCode;
}

uint32_t ShareImportMasterCallBack(UbseMemShareBorrowImportObj& importObj)
{
    UBSE_LOG_INFO << "Share import master callback. name=" << importObj.req.name << ", state=" << importObj.status.state
                  << ", requestId=" << importObj.req.requestId;
    auto lock = LoggingLockGuard(importObj.req.name);
    UbseMemOperationResp resp{
        .name = importObj.req.name, .requestNodeId = importObj.req.requestNodeId, .requestId = importObj.req.requestId};

    if (importObj.status.expectState == UBSE_MEM_IMPORT_SUCCESS) {
        return ShareImportMasterCreateCallback(importObj, resp);
    }
    if (importObj.status.expectState == UBSE_MEM_IMPORT_DESTROYED) {
        return ShareImportMasterDestroyCallback(importObj, resp);
    }
    return UBSE_OK;
}

uint32_t UbseMemShareBorrowImportObjCallback(const UbseMemShareBorrowImportObj& importObj)
{
    UbseRoleInfo currentNodeInfo{};
    UbseGetCurrentNodeInfo(currentNodeInfo);

    auto importNodeId = importObj.importNodeId;
    auto name = importObj.req.name;
    auto copy = importObj;
    if (importNodeId == currentNodeInfo.nodeId &&
        (importObj.status.state == UBSE_MEM_IMPORT_RUNNING || importObj.status.state == UBSE_MEM_IMPORT_DESTROYING)) {
        return ShareImportAgentCallBack(copy, name, importNodeId);
    }

    return ShareImportMasterCallBack(copy);
}
uint32_t DealSendShareUnExportObjFailed(UbseMemShareBorrowExportObj& exportObj, const UbseMemReturnReq& req,
                                        UbseMemOperationResp& resp, const std::string& name)
{
    resp.name = name;
    resp.requestNodeId = req.requestNodeId;
    ShareExportUpdateState(exportObj, UBSE_MEM_EXPORT_SUCCESS);
    BuildOperationRespWhenFail(resp, name, req.requestNodeId, "Failed to send exportObj.", UBSE_ERR_UNIMPORT_SUCCESS,
                               MemOperationType::SHARED_RETURN);
    return UBSE_ERR_UNIMPORT_SUCCESS;
}

static uint32_t ReturnFailed(const UbseMemReturnReq& req, UbseMemOperationResp& resp, uint32_t errCode,
                             const std::string& errMsg)
{
    auto ret =
        BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, errMsg, errCode, MemOperationType::SHARED_RETURN);
    if (ret != UBSE_OK) {
        BorrowFailedAdvice(
            {MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, req.name, MemType::SHM, 0, "", "", req.requestNodeId});
    }
    return errCode;
}

static uint32_t ShareReturnValidate(const UbseMemReturnReq& req, const std::string& realRequestNodeId,
                                    UbseMemShareBorrowExportObj& exportObj, std::string& errMsg)
{
    std::vector<UbseMemShareBorrowExportObj> exportObjs;
    std::vector<UbseMemShareBorrowImportObj> importObjs;
    FindShareBorrowObjByName(req.name, exportObjs, importObjs);
    if (!importObjs.empty()) {
        BorrowFailedAdvice({MemFault::SHARED_RETURN_IN_ATTACH, req.name, MemType::SHM, 0, "", "", req.requestNodeId});
        errMsg = "Resource attached.";
        return UBSE_ERR_SHM_ATTACH_USING;
    }
    if (exportObjs.empty()) {
        BorrowFailedAdvice({MemFault::RETURN_NAME_NOT_EXIST, req.name, MemType::SHM, 0, "", "", req.requestNodeId});
        errMsg = "Memory does not exist";
        return UBSE_ERR_NOT_EXIST;
    }
    exportObj = exportObjs[0];
    std::string enode = exportObj.algoResult.exportNumaInfos.empty() ? "" :
                                                                       exportObj.algoResult.exportNumaInfos[0].nodeId;
    auto memStage = GetMemStageByExportObjState(exportObj, true);
    if (memStage == UbseMemStage::UBSE_CREATING || memStage == UbseMemStage::UBSE_DELETING) {
        UBSE_LOG_INFO << "resource is being borrowed or returned, name=" << req.name;
        auto ret = (memStage == UbseMemStage::UBSE_CREATING) ? UBSE_ERR_CREATING : UBSE_ERR_DELETING;
        BorrowFailedAdvice({MemFault::RETURN_REQ_CONFLICT, req.name, MemType::SHM, 0, enode, "", req.requestNodeId});
        errMsg = "resource being borrowed or returned";
        return ret;
    }
    if (!CheckShareReturnPermission(exportObj.req.udsInfo, req.udsInfo, realRequestNodeId, exportObj.req.shmRegion)) {
        std::string shmRegionIds;
        for (const auto& node : exportObj.req.shmRegion.nodelist)
            shmRegionIds += node.nodeId + ", ";
        UBSE_LOG_ERROR << "name=" << req.name << " auth failed, reqUid=" << req.udsInfo.uid
                       << ", objUid=" << exportObj.req.udsInfo.uid << ", realRequestNodeId=" << realRequestNodeId
                       << ", shmRegionIds=" << shmRegionIds;
        BorrowFailedAdvice(
            {MemFault::SHARED_RETURN_REG_FAILED, req.name, MemType::SHM, 0, enode, "", req.requestNodeId});
        errMsg = "Error auth";
        return UBSE_ERR_AUTH_FAILED;
    }
    return UBSE_OK;
}

uint32_t UbseMemShareReturn(const UbseMemReturnReq& req, UbseMemOperationResp& resp,
                            const std::string& realRequestNodeId)
{
    UBSE_LOG_INFO << "Start to share return, name=" << req.name << ", requestNodeId=" << req.requestNodeId
                  << ", requestId=" << req.requestId << ", realRequestNodeId=" << realRequestNodeId;
    auto lock = LoggingLockGuard(req.name);
    InitializeResponse(req, resp);
    if (const auto ret = UbseMemShmMigrateService::GetInstance().CheckOperationAllowed(req.name, true);
        ret != UBSE_OK) {
        return ReturnFailed(req, resp, ret, "Migration in progress blocks delete.");
    }
    if (!IsMemShareFeatureSupported()) {
        BorrowFailedAdvice(
            {MemFault::SHARED_RETURN_CHIP_NOT_SUPPORTED, req.name, MemType::SHM, 0, "", "", req.requestNodeId});
        BuildMemFeatureNotSupportedResp(resp, req.name, req.requestNodeId, MemOperationType::SHARED_RETURN);
        return UBSE_ERR_NOT_SUPPORTED;
    }
    UbseMemShareBorrowExportObj exportObj;
    std::string errMsg;
    if (auto ret = ShareReturnValidate(req, realRequestNodeId, exportObj, errMsg); ret != UBSE_OK) {
        return ReturnFailed(req, resp, ret, errMsg);
    }
    exportObj.status.expectState = UBSE_MEM_EXPORT_DESTROYED;
    exportObj.returnReq = req;
    exportObj.isDestroyedReportReceived = false;
    ShareExportUpdateState(exportObj, UBSE_MEM_EXPORT_DESTROYING);
    if (auto ret = SendShareExportObj(exportObj, true, exportObj.algoResult.exportNumaInfos[0].nodeId);
        ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_EX_SEND_FAILED, req.name, MemType::SHM, 0,
                            exportObj.algoResult.exportNumaInfos[0].nodeId, "", req.requestNodeId});
        return DealSendShareUnExportObjFailed(exportObj, req, resp, req.name);
    }
    return UBSE_OK;
}

uint32_t UpdateFaultShareExportObj(const std::string& nodeId, uint64_t memId, const std::string& memName,
                                   UbMemFaultType type)
{
    UBSE_LOG_INFO << "[MEM_CONTROLLER] Started to update shared memory debt due to fault.";
    auto& exportMap = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowExportObj>();
    auto objPtr = exportMap.GetResource(nodeId, memName);
    if (!objPtr) {
        UBSE_LOG_ERROR << "[MEM_CONTROLLER] Failed to find fault memory by name=" << memName << ".";
        return UBSE_ERROR;
    }

    auto obj = *objPtr;
    auto obmmItor = std::find_if(obj.status.exportObmmInfo.begin(), obj.status.exportObmmInfo.end(),
                                 [&](const UbseMemObmmInfo& info) -> bool { return info.memId == memId; });
    if (obmmItor == obj.status.exportObmmInfo.end()) {
        UBSE_LOG_ERROR << "[MEM_CONTROLLER] Failed to find fault memory by memId=" << memId << ".";
        return UBSE_ERROR;
    }
    obmmItor->memIdStatus = type;
    exportMap.PutResource(nodeId, memName, obj);
    UBSE_LOG_INFO << "[MEM_CONTROLLER] Succeed to update the state of export memId= " << memId
                  << " to fault type=" << static_cast<uint16_t>(obmmItor->memIdStatus) << ".";
    return UBSE_OK;
}

uint32_t AddShareImport(const UbseMemShareBorrowImportObj& importObj)
{
    auto copy = importObj;
    if (copy.status.state == UBSE_MEM_IMPORT_DESTROYED) {
        const auto ret = SchedulerImpl::GetInstance().MemoryObjChangeHandler(copy);
        if (ret != UBSE_OK) {
            return ret;
        }
        EraseShareImport(copy);
        return UBSE_OK;
    }
    UBSE_LOG_INFO << "Add share import, name=" << copy.req.name << ", import node=" << importObj.importNodeId;
    ShareImportUpdateState(copy, copy.status.state);
    return SchedulerImpl::GetInstance().MemoryObjChangeHandler(copy);
}

uint32_t AddShareExport(const UbseMemShareBorrowExportObj& exportObj)
{
    auto copy = exportObj;
    if (copy.status.state == UBSE_MEM_EXPORT_DESTROYED) {
        const auto ret = SchedulerImpl::GetInstance().MemoryObjChangeHandler(copy);
        if (ret != UBSE_OK) {
            return ret;
        }
        EraseShareExport(copy);
        return UBSE_OK;
    }
    UBSE_LOG_INFO << "Add share export, name=" << copy.req.name;
    ShareExportUpdateState(copy, copy.status.state);
    return SchedulerImpl::GetInstance().MemoryObjChangeHandler(copy);
}

uint32_t DeleteShareExport(const UbseMemShareBorrowExportObj& exportObj)
{
    auto copy = exportObj;
    copy.status.expectState = UBSE_MEM_EXPORT_DESTROYED;
    copy.status.state = UBSE_MEM_EXPORT_DESTROYING;
    // 新一轮删除请求需复位防重标记，否则上一轮失败回包遗留的true会使本次成功回包被忽略。
    copy.isDestroyedReportReceived = false;
    if (exportObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_WARN << "The exportObj with no export numa info will be ignored.";
        return UBSE_ERROR;
    }
    UBSE_LOG_INFO << "Force delete. name=" << copy.req.name;
    ShareExportUpdateState(copy, UBSE_MEM_EXPORT_DESTROYING);
    return SendShareExportObj(copy, true, exportObj.algoResult.exportNumaInfos[0].nodeId);
}

uint32_t DeleteShareImport(const UbseMemShareBorrowImportObj& importObj)
{
    auto copy = importObj;
    copy.status.expectState = UBSE_MEM_IMPORT_DESTROYED;
    copy.status.state = UBSE_MEM_IMPORT_DESTROYING;
    copy.isDestroyedReportReceived = false;
    if (importObj.importNodeId.empty()) {
        UBSE_LOG_WARN << "The importObj with no import node will be ignored, name=" << copy.req.name;
        return UBSE_ERROR;
    }
    UBSE_LOG_INFO << "Force delete import. name=" << copy.req.name << ", importNodeId=" << copy.importNodeId
                  << ", requestId=" << copy.req.requestId;
    ShareImportUpdateState(copy, UBSE_MEM_IMPORT_DESTROYING);
    return SendShareImportObj(copy, true, importObj.importNodeId);
}
} // namespace ubse::mem::controller
