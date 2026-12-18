/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * ubs-engine is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 * http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#include "ubse_mem_controller_numa_api.h"

#include <optional>

#include "ubse_com_module.h"
#include "ubse_context.h"
#include "ubse_election.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_mem_advice.h"
#include "ubse_mem_clos_borrow_flow.h"
#include "ubse_mem_common_utils.h"
#include "ubse_mem_configuration.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_controller_pre_online.h"
#include "ubse_mem_debt_info_query.h"
#include "ubse_mem_debt_ledger.h"
#include "ubse_mem_global_ledger_summary_store.h"
#include "ubse_mem_numa_forward.h"
#include "ubse_mem_scheduler_impl.h"
#include "ubse_node_controller.h"
#include "ubse_node_controller_util.h"
#include "ubse_smbios.h"
#include "ubse_topo_util.h"
#include "../logging_lock_guard.h"
#include "../ubse_mem_account.h"
#include "../ubse_mem_controller_api.h"
#include "../ubse_mem_controller_ledger.h"
#include "../ubse_mem_controller_msg.h"
#include "../ubse_mem_rpc_processor.h"
#include "ubse_mem_allocate_retry.hpp"
#include "ubse_mem_borrow_admission.hpp"
#include "ubse_mem_clos_callback_flow.hpp"
#include "ubse_mem_clos_global_callback.hpp"
#include "ubse_mem_clos_obj_build.hpp"
#include "ubse_mem_clos_object_flow.hpp"
#include "ubse_mem_clos_result.hpp"
#include "ubse_mem_clos_return_flow.hpp"
#include "ubse_mem_controller_common_api.hpp"
#include "ubse_mem_controller_resource_api.hpp"
#include "ubse_mem_local_borrow_flow.hpp"
#include "ubse_mem_local_return_flow.hpp"
#include "ubse_mem_obj_call_back.hpp"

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
using namespace ubse::mmi;
using namespace ubse::mem::strategy;
using namespace ubse::mem::controller::debt;
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::utils;
using namespace ubse::adapter_plugins::smbios;

bool CheckSpecifyLink(const UbseMemNumaBorrowReq& req)
{
    if (IsSameSocketMultiPortTopo()) {
        if (req.linkInfo.lenderPort != -1) {
            return true;
        }
        return false;
    }
    return true;
}

static UbseResult NumaAllocate(const UbseMemNumaBorrowReq& req, UbseMemNumaBorrowImportObj& importObj)
{
    return AllocateWithRetry([&] {
        UbseNodeControllerLockMgr::ReadLock(req.importNodeId);
        auto ret = SchedulerImpl::GetInstance().MemoryObjChangeHandler(importObj);
        UbseNodeControllerLockMgr::ReadUnLock(req.importNodeId);
        return ret;
    });
}

uint32_t GetPortId(const UbseCpuInfo& cpuInfo, UbseMemDebtNumaInfo& numaInfo, const std::string& nodeId)
{
    for (const auto& portInfo : cpuInfo.portInfos) {
        if (portInfo.second.portStatus == PortStatus::UP && portInfo.second.remoteSlotId == nodeId) {
            UBSE_LOG_INFO << "portId=" << portInfo.second.portId;
            if (ubse::utils::ConvertStrToUint32(portInfo.second.portId, numaInfo.portId) != UBSE_OK) {
                UBSE_LOG_ERROR << "Failed to convert portId from string to int, portId=" << portInfo.second.portId;
                return UBSE_ERROR;
            }
            return UBSE_OK;
        }
    }
    UBSE_LOG_ERROR << "Can not find portId.";
    return UBSE_ERROR;
}

uint32_t FillChipIdAndPortIdByNodeId(const ubse::nodeController::UbseNodeInfo& nodeInfo, UbseMemDebtNumaInfo& numaInfo,
                                     const std::string& nodeId)
{
    for (const auto& cpuInfo : nodeInfo.cpuInfos) {
        if (cpuInfo.second.socketId == numaInfo.socketId) {
            auto ret = ubse::utils::ConvertStrToUint32(cpuInfo.second.chipId, numaInfo.chipId);
            if (ret != UBSE_OK) {
                UBSE_LOG_ERROR << "Failed to conver chipId from string to int, nodeId=" << numaInfo.nodeId
                               << ", socketId=" << numaInfo.socketId << ", chipId=" << numaInfo.chipId;
                return UBSE_ERROR;
            }
            UBSE_LOG_INFO << "SocketId=" << numaInfo.socketId << ", chipId=" << numaInfo.chipId;
            ret = GetPortId(cpuInfo.second, numaInfo, nodeId);
            if (ret != UBSE_OK) {
                UBSE_LOG_ERROR << "Failed to get portId, nodeId=" << numaInfo.nodeId
                               << ", socketId=" << numaInfo.socketId;
                return UBSE_ERROR;
            }
            return UBSE_OK;
        }
    }
    UBSE_LOG_ERROR << "Failed to find corresponding socket, nodeId=" << numaInfo.nodeId
                   << ", socketId=" << numaInfo.socketId;
    return UBSE_ERROR;
}

uint32_t FillChipIdAndPortIdForImport(const ubse::nodeController::UbseNodeInfo& nodeInfo, UbseMemDebtNumaInfo& numaInfo)
{
    for (const auto& cpuInfo : nodeInfo.cpuInfos) {
        if (cpuInfo.second.socketId == numaInfo.socketId) {
            auto ret = ubse::utils::ConvertStrToUint32(cpuInfo.second.chipId, numaInfo.chipId);
            if (ret != UBSE_OK) {
                UBSE_LOG_ERROR << "Failed to get portId, nodeId=" << numaInfo.nodeId
                               << ", socketId=" << numaInfo.socketId;
                return UBSE_ERROR;
            }
            return UBSE_OK;
        }
    }
    UBSE_LOG_ERROR << "Failed to find corresponding socket, nodeId=" << numaInfo.nodeId
                   << ", socketId=" << numaInfo.socketId;
    return UBSE_ERROR;
}

uint32_t ConstructNumaObjs(UbseMemNumaBorrowImportObj& importObj, UbseMemNumaBorrowExportObj& exportObj,
                           const UbseMemNumaBorrowReq& req)
{
    ConstructBorrowObjs(importObj, exportObj, req);
    return UBSE_OK;
}

UbseResult SendNumaExportObj(const UbseMemNumaBorrowExportObj& exportObj, const bool isMaster,
                             const std::string& nodeId = "")
{
    return SendObj<UbseMemNumaBorrowExportObj>(nodeId, exportObj, isMaster);
}

bool ValidSocketAndNumaIdParams(const UbseMemNumaBorrowReq& req)
{
    if (req.linkInfo.lenderSocketId == ubse::adapter_plugins::mmi::INVALID_SOCKET_ID) {
        return true;
    }
    if (req.lenderLocs.empty()) {
        return true;
    }
    std::string lenderNodeId = req.lenderLocs[0].nodeId;
    auto nodeInfo = UbseNodeController::GetInstance().GetNodeById(lenderNodeId);
    for (const auto& lenderLoc : req.lenderLocs) {
        bool found = false;
        for (const auto& [location, info] : nodeInfo.numaInfos) {
            if (lenderLoc.numaId == location.numaId && location.nodeId == lenderLoc.nodeId &&
                req.linkInfo.lenderSocketId == info.socketId) {
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
    }
    return true;
}

namespace {
// 指定链路借用的出借端口；未指定与 FD 一致传 UINT32_MAX
uint32_t NumaLenderPortOf(const UbseMemNumaBorrowReq& req)
{
    return req.linkInfo.lenderPort >= 0 ? static_cast<uint32_t>(req.linkInfo.lenderPort) : UINT32_MAX;
}
} // namespace

static bool ValidClosSpecifiedLink(const UbseMemNumaBorrowReq& req, int* resolvedAttachSocketId = nullptr)
{
    if (!UbseSmbios::GetInstance().IsClosType()) {
        return true;
    }
    const bool hasSocket = req.linkInfo.lenderSocketId != INVALID_SOCKET_ID;
    const bool hasPort = req.linkInfo.lenderPort != INVALID_PORT_ID;
    if (!hasSocket && !hasPort) {
        return true;
    }
    if (req.linkInfo.lenderNode.empty() || !hasSocket || !hasPort || req.linkInfo.lenderSocketId < 0 ||
        req.linkInfo.lenderPort < 0) {
        UBSE_LOG_ERROR << "Invalid specified CLOS link, lenderNode=" << req.linkInfo.lenderNode
                       << ", lenderSocketId=" << req.linkInfo.lenderSocketId
                       << ", lenderPort=" << req.linkInfo.lenderPort;
        return false;
    }

    // Reuse share attach's authoritative CLOS port-pair lookup before scheduling/export.
    UbseMemNumaBorrowImportObj linkCheckObj{};
    linkCheckObj.algoResult.exportNumaInfos.push_back(
        {.nodeId = req.linkInfo.lenderNode, .socketId = req.linkInfo.lenderSocketId});
    const auto ret =
        GetCnaInfoWhenImportClos(req.linkInfo.lenderNode, req.importNodeId, linkCheckObj, NumaLenderPortOf(req));
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Specified CLOS link is not available, lenderNode=" << req.linkInfo.lenderNode
                       << ", lenderSocketId=" << req.linkInfo.lenderSocketId
                       << ", lenderPort=" << req.linkInfo.lenderPort << ", importNode=" << req.importNodeId;
        return false;
    }
    if (req.srcSocket >= 0 && static_cast<uint32_t>(req.srcSocket) != linkCheckObj.algoResult.attachSocketId) {
        UBSE_LOG_ERROR << "Specified CLOS link peer socket does not match srcSocket, peerSocketId="
                       << linkCheckObj.algoResult.attachSocketId << ", srcSocket=" << req.srcSocket;
        return false;
    }
    if (resolvedAttachSocketId != nullptr) {
        *resolvedAttachSocketId = static_cast<int>(linkCheckObj.algoResult.attachSocketId);
    }
    return true;
}

uint32_t CheckReqValid(const UbseMemNumaBorrowReq& req, UbseMemOperationResp& resp, int* resolvedAttachSocketId)
{
    auto requestNodeId = req.requestNodeId;
    auto name = req.name;
    if (!CheckSpecifyLink(req)) {
        BorrowFailedAdvice(
            {MemFault::BORROW_CHECK_FAILED, name, MemType::NUMA, req.size, "", requestNodeId, requestNodeId});
        BuildOperationRespWhenFail(resp, name, requestNodeId,
                                   "The current networking only support "
                                   "borrowing memory via a specific link.",
                                   UBSE_ERR_LINK_NOT_ALLOWED, MemOperationType::NUMA_BORROW);
        return UBSE_ERR_LINK_NOT_ALLOWED;
    }
    if (!ValidSocketAndNumaIdParams(req)) {
        BorrowFailedAdvice(
            {MemFault::BORROW_CHECK_FAILED, name, MemType::NUMA, req.size, "", requestNodeId, requestNodeId});
        BuildOperationRespWhenFail(resp, name, requestNodeId, "Invalid NumaId", UBSE_ERR_NUMA_ID_IS_NOT_IN_SOCKET,
                                   MemOperationType::NUMA_BORROW);
        return UBSE_ERR_NUMA_ID_IS_NOT_IN_SOCKET;
    }
    if (!ValidClosSpecifiedLink(req, resolvedAttachSocketId)) {
        BorrowFailedAdvice(
            {MemFault::BORROW_CHECK_FAILED, name, MemType::NUMA, req.size, "", requestNodeId, requestNodeId});
        BuildOperationRespWhenFail(resp, name, requestNodeId, "Invalid specified CLOS link", UBSE_ERR_LINK_NOT_ALLOWED,
                                   MemOperationType::NUMA_BORROW);
        return UBSE_ERR_LINK_NOT_ALLOWED;
    }
    return UBSE_OK;
}

uint32_t UbseMemNumaBorrow(const UbseMemNumaBorrowReq& req, UbseMemOperationResp& resp)
{
    UBSE_LOG_INFO << "Numa borrow begins, name=" << req.name << ", requestNodeId=" << req.requestNodeId
                  << ", requestId=" << req.requestId;
    auto exportKey = GenerateExportObjKey(req.name, req.importNodeId);
    auto lock = LoggingLockGuard(exportKey);
    auto requestNodeId = req.requestNodeId;
    auto importNodeId = req.importNodeId;
    auto name = req.name;
    int resolvedAttachSocketId = INVALID_SOCKET_ID;
    auto validate = [&resolvedAttachSocketId](const auto& request, auto& response) {
        return CheckReqValid(request, response, &resolvedAttachSocketId);
    };
    auto admission = CheckBorrowAdmission<false>(req, resp, MemType::NUMA, MemOperationType::NUMA_BORROW, req.size, "",
                                                 validate, CheckNumaResourceState);
    if (!admission.ready) {
        return admission.result;
    }
    std::optional<UbseMemNumaBorrowReq> patchedReq;
    if (req.srcSocket < 0 && resolvedAttachSocketId >= 0) {
        patchedReq.emplace(req);
        patchedReq->srcSocket = resolvedAttachSocketId;
    }
    const auto& effectiveReq = patchedReq ? *patchedReq : req;

    UbseMemNumaBorrowImportObj importObj{};
    auto schedule = ScheduleBorrowImport(
        effectiveReq, importObj, resp, MemType::NUMA, MemOperationType::NUMA_BORROW, effectiveReq.size, "",
        [&](auto& obj) { return NumaAllocate(effectiveReq, obj); },
        [&](const auto& obj, auto ret) {
            UBSE_LOG_ERROR << "[MMC] Failed to allocate, name=" << obj.req.name
                           << ", requestNodeId=" << obj.req.requestNodeId << ", " << FormatRetCode(ret)
                           << ", requestId=" << effectiveReq.requestId;
        });
    if (!schedule.ready) {
        return schedule.result;
    }
    // 填充importNumaInfos的portId和chipId
    FillImportNumaPortAndChipId(importObj.algoResult.exportNumaInfos[0].nodeId,
                                importObj.algoResult.exportNumaInfos[0].socketId, effectiveReq.importNodeId,
                                importObj.algoResult.importNumaInfos, NumaLenderPortOf(effectiveReq));
    // 更改状态 存储并下发
    UbseMemNumaBorrowExportObj exportObj{};
    if (const auto res = ConstructNumaObjs(importObj, exportObj, effectiveReq); res != UBSE_OK) {
        BorrowFailedAdvice(
            {MemFault::BORROW_FAULT_INTERNAL, name, MemType::NUMA, effectiveReq.size, "", importNodeId, requestNodeId});
        return BuildOperationRespWhenFail(resp, name, requestNodeId, "Failed to Construct numa objs", UBSE_ERR_INTERNAL,
                                          ubse::adapter_plugins::mmi::MemOperationType::NUMA_BORROW);
    }
    const auto& exportNodeId = exportObj.algoResult.exportNumaInfos[0].nodeId;
    return LocalMasterStartBorrowExport(
        importObj, exportObj, exportNodeId, GenerateExportObjKey(name, importNodeId), MemType::NUMA, effectiveReq.size,
        [](const auto& nodeId, const auto& obj) { return SendNumaExportObj(obj, true, nodeId); },
        [&](uint32_t, const auto& nodeId) {
            return BuildOperationRespWhenFail(resp, name, requestNodeId,
                                              "Failed to Send export, exportNodeId is " + nodeId, UBSE_ERR_INTERNAL,
                                              MemOperationType::NUMA_BORROW);
        });
}

void NumaExportUpdateState(UbseMemNumaBorrowExportObj& exportObj, const UbseMemState& state)
{
    UpdateResourceObjState(exportObj, state);
}

void EraseNumaExport(const UbseMemNumaBorrowExportObj& exportObj)
{
    EraseResourceObj(exportObj);
}

void NumaImportUpdateState(UbseMemNumaBorrowImportObj& importObj, const UbseMemState& state)
{
    UpdateResourceObjState(importObj, state);
}

void EraseNumaImport(const UbseMemNumaBorrowImportObj& importObj)
{
    EraseResourceObj(importObj);
}

UbseResult SendNumaImportObj(const UbseMemNumaBorrowImportObj& importObj, const bool isMaster,
                             const std::string& nodeId = "")
{
    return SendObj<UbseMemNumaBorrowImportObj>(nodeId, importObj, isMaster);
}

namespace {
struct LocalMasterNumaBorrowOps : LocalMasterBorrowOps {
    static constexpr auto MEM_TYPE = MemType::NUMA;
    static constexpr auto OPERATION = MemOperationType::NUMA_BORROW;
    static constexpr auto UpdateExport = NumaExportUpdateState;
    static constexpr auto UpdateImport = NumaImportUpdateState;
    static constexpr auto EraseExport = EraseNumaExport;
    static constexpr auto EraseImport = EraseNumaImport;
    static constexpr auto SendImport = SendNumaImportObj;
    static constexpr auto SendExport = SendNumaExportObj;

    static uint32_t PrepareImport(const UbseMemNumaBorrowExportObj& exportObj, UbseMemNumaBorrowImportObj& importObj,
                                  const std::string& exportNodeId, const std::string& importNodeId)
    {
        importObj.exportObmmInfo = exportObj.status.exportObmmInfo;
        if (UbseSmbios::GetInstance().IsClosType()) {
            return GetCnaInfoWhenImportClos(exportNodeId, importNodeId, importObj, NumaLenderPortOf(importObj.req));
        }
        return GetCnaInfoForNumaBorrow(exportNodeId, importNodeId, importObj);
    }
};
} // namespace

uint32_t NumaExportExpectSuccessMasterCallback(UbseMemOperationResp& resp, UbseMemNumaBorrowExportObj& exportObj,
                                               UbseMemNumaBorrowImportObj& importObj)
{
    return LocalMasterCompleteBorrowExport<LocalMasterNumaBorrowOps>(exportObj, importObj, resp);
}

uint32_t NumaExportExpectDestroyMasterCallback(UbseMemOperationResp& resp, UbseMemNumaBorrowExportObj& exportObj,
                                               const std::string& exportNodeId, const std::string& name)
{
    auto logEvent = [&](LocalMasterExportDestroyEvent event) {
        switch (event) {
            case LocalMasterExportDestroyEvent::DUPLICATE:
                UBSE_LOG_INFO << "No need to callback for export destroyed, name=" << name
                              << ", requestId=" << exportObj.req.requestId;
                break;
            case LocalMasterExportDestroyEvent::FAILED:
                UBSE_LOG_INFO << "Numa export expect destroy callback. name=" << name
                              << ", requestId=" << exportObj.req.requestId;
                break;
            case LocalMasterExportDestroyEvent::SUCCEEDED:
                UBSE_LOG_INFO << "Success to unexport, name=" << name << ", exportNodeId=" << exportNodeId
                              << ", requestId=" << exportObj.req.requestId;
                break;
        }
    };
    return LocalMasterCompleteExportDestroy(
        exportObj, exportNodeId, resp, NumaExportUpdateState, EraseNumaExport, logEvent,
        [&](const std::string& requestNodeId) {
            return BuildOperationRespWhenFail(resp, name, requestNodeId, "Failed to unexport", exportObj.errorCode,
                                              MemOperationType::NUMA_RETURN);
        },
        [&](const std::string& requestNodeId) {
            auto ret = BuildOperationRespWhenSuccess(resp, UBSE_OK, MemOperationType::NUMA_RETURN);
            if (ret != UBSE_OK) {
                BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, name, MemType::NUMA, 0, exportNodeId,
                                    exportObj.req.importNodeId, requestNodeId});
            }
            return ret;
        });
}

static uint32_t DispatchNumaExportMasterCallback(const std::string& exportNodeId, UbseMemNumaBorrowExportObj& exportObj,
                                                 const std::string& importNodeId, const std::string& name)
{
    // ObjCallBackContext holds the resource lock while dispatching master callbacks.
    UBSE_LOG_INFO << "Numa export master callback. name=" << name << ", state=" << exportObj.status.state
                  << ", requestId=" << exportObj.req.requestId;
    UbseMemOperationResp resp{
        .name = exportObj.req.name, .requestNodeId = exportObj.req.requestNodeId, .requestId = exportObj.req.requestId};
    UbseMemNumaBorrowImportObj importObj{};
    // 归还逻辑
    if (exportObj.status.expectState == UBSE_MEM_EXPORT_DESTROYED) { // 归还失败
        return NumaExportExpectDestroyMasterCallback(resp, exportObj, exportNodeId, name);
    }
    auto importObjPtr =
        UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowImportObj>().GetResource(importNodeId, name);
    if (importObjPtr == nullptr) {
        if (exportObj.status.expectState == UBSE_MEM_EXPORT_SUCCESS) {
            return LocalMasterRollbackOrphanExport(exportObj, exportNodeId);
        }
        UBSE_LOG_ERROR << "Failed to find import obj, name=" << name << ", requestId=" << exportObj.req.requestId;
        return UBSE_ERROR;
    }
    importObj = *importObjPtr;
    if (exportObj.status.expectState == UBSE_MEM_EXPORT_SUCCESS) {
        return NumaExportExpectSuccessMasterCallback(resp, exportObj, importObj);
    }
    return UBSE_OK;
}

uint32_t UbseMemNumaBorrowExportObjCallback(const UbseMemNumaBorrowExportObj& exportObj)
{
    return ObjCallBack(exportObj);
}

uint32_t NumaImportExpectSuccessMasterCallBack(UbseMemOperationResp& resp, const std::string& exportNodeId,
                                               const std::string& name, const std::string& importNodeId,
                                               UbseMemNumaBorrowImportObj& importObj)
{
    UBSE_LOG_INFO << "Numa import expect success callback. name=" << name << ", requestId=" << resp.requestId;
    if (!LocalMasterAcceptAgentReport<AgentReport::CREATED>(importObj)) {
        UBSE_LOG_INFO << "No need to callback for import created, name=" << name
                      << ", requestId=" << importObj.req.requestId;
        return UBSE_OK;
    }
    if (importObj.status.state == UBSE_MEM_IMPORT_SUCCESS) { // 导入成功
        return LocalMasterCompleteImportSuccess<false>(
            importObj, [&] { return FillImportResponse(resp, importObj); }, NumaImportUpdateState,
            [&] { return BuildOperationRespWhenSuccess(resp, UBSE_OK, MemOperationType::NUMA_BORROW); },
            [&] {
                UBSE_LOG_WARN << "The importObj with no import result will be ignored.";
                return UBSE_ERROR;
            },
            [&](uint32_t) {
                BorrowFailedAdvice({MemFault::BORROW_MASTER_TO_REQ_SEND_FAILED, name, MemType::NUMA, importObj.req.size,
                                    exportNodeId, importNodeId, importNodeId});
            });
    }
    // 导入失败 开始回滚
    UBSE_LOG_ERROR << "Failed to import, name=" << name << ", importNodeId=" << importNodeId
                   << ", requestId=" << importObj.req.requestId;
    EraseNumaImport(importObj);
    LocalMasterRollbackExportAfterImportFailure<UbseMemNumaBorrowExportObj>(
        exportNodeId, GenerateExportObjKey(name, importNodeId), [](auto&) {},
        [](const auto& nodeId, const auto& obj) { return SendNumaExportObj(obj, true, nodeId); },
        [&](auto& obj) {
            UBSE_LOG_ERROR << "Failed to send rollback export. name=" << name
                           << ", requestId=" << importObj.req.requestId;
            NumaExportUpdateState(obj, UBSE_MEM_EXPORT_SUCCESS);
        },
        [&](const auto&) {
            auto copy = importObj;
            copy.status.state = UBSE_MEM_STATE_FAILED;
            SchedulerImpl::GetInstance().MemoryObjChangeHandler(copy);
        });
    return BuildOperationRespWhenFail(resp, name, importObj.req.requestNodeId, "Failed to import", importObj.errorCode,
                                      MemOperationType::NUMA_BORROW);
}

uint32_t DealSendNumaUnExportObjFailed(UbseMemOperationResp& resp, const std::string& name,
                                       UbseMemNumaBorrowExportObj& exportObj)
{
    return LocalMasterRestoreReturnAfterSendFailure<true>(
        exportObj, exportObj.returnReq, resp, name, UBSE_MEM_EXPORT_SUCCESS, NumaExportUpdateState,
        "Failed to send unexport.", UBSE_ERR_UNIMPORT_SUCCESS, MemOperationType::NUMA_RETURN);
}

static uint32_t HandleSingleImportDeletion(UbseMemOperationResp& resp, const std::string& name,
                                           const UbseMemReturnReq& req)
{
    UBSE_LOG_INFO << "Success to delete single import, requestId=" << req.requestId;
    resp.name = name;
    resp.requestNodeId = req.requestNodeId;

    uint32_t ret;
    if (ret = BuildOperationRespWhenSuccess(resp, UBSE_OK, MemOperationType::NUMA_RETURN); ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, name, MemType::NUMA, 0, "", req.importNodeId,
                            req.importNodeId});
    }
    return ret;
}

static uint32_t HandleImportDestroyedFailure(UbseMemOperationResp& resp, const std::string& name,
                                             const std::string& importNodeId, UbseMemNumaBorrowImportObj& importObj)
{
    UBSE_LOG_ERROR << "Failed to unimport, name=" << name << ", importNodeId=" << importNodeId
                   << ", requestId=" << importObj.req.requestId;
    NumaImportUpdateState(importObj, UBSE_MEM_IMPORT_SUCCESS);
    return BuildOperationRespWhenFail(resp, name, importObj.returnReq.requestNodeId, "Failed to unimport.",
                                      importObj.errorCode, MemOperationType::NUMA_RETURN);
}

static uint32_t HandleImportDestroyedSuccess(UbseMemOperationResp& resp, const std::string& exportNodeId,
                                             const std::string& name, const std::string& importNodeId,
                                             UbseMemNumaBorrowImportObj& importObj)
{
    EraseNumaImport(importObj);
    SchedulerImpl::GetInstance().MemoryObjChangeHandler(importObj);

    if (auto waitResult = WaitInitLedgerSuccess(exportNodeId); waitResult != UBSE_OK) {
        BorrowFailedAdvice(
            {MemFault::RETURN_EXPORT_IN_MAINTENANCE, name, MemType::NUMA, 0, exportNodeId, importNodeId, importNodeId});
        return BuildOperationRespWhenFail(resp, name, importObj.returnReq.requestNodeId, "exportNode is not working.",
                                          UBSE_ERR_UNIMPORT_SUCCESS, MemOperationType::NUMA_RETURN);
    }

    auto result = LocalMasterSendExportDestroyAfterImport<UbseMemNumaBorrowExportObj>(
        exportNodeId, GenerateExportObjKey(name, importNodeId), importObj.returnReq,
        [&](auto& obj) { obj.req.requestId = importObj.req.requestId; },
        [](const auto& nodeId, const auto& obj) { return SendNumaExportObj(obj, true, nodeId); },
        [&](auto& obj) {
            BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_EX_SEND_FAILED, name, MemType::NUMA, 0, exportNodeId,
                                importNodeId, importNodeId});
            return DealSendNumaUnExportObjFailed(resp, name, obj);
        });
    if (result) {
        return *result;
    }
    return HandleSingleImportDeletion(resp, name, importObj.returnReq);
}

uint32_t NumaImportExpectDestroyedMasterCallBack(UbseMemOperationResp& resp, const std::string& exportNodeId,
                                                 const std::string& name, const std::string& importNodeId,
                                                 UbseMemNumaBorrowImportObj& importObj)
{
    UBSE_LOG_INFO << "Numa import expect destroy callback. name=" << name << ", requestId=" << importObj.req.requestId;
    if (!LocalMasterAcceptAgentReport<AgentReport::DESTROYED>(importObj)) {
        UBSE_LOG_INFO << "No need to callback for import destoryed, name=" << name
                      << ", requestId=" << importObj.req.requestId;
        return UBSE_OK;
    }
    if (importObj.status.state == UBSE_MEM_IMPORT_DESTROYED) {
        return HandleImportDestroyedSuccess(resp, exportNodeId, name, importNodeId, importObj);
    }

    return HandleImportDestroyedFailure(resp, name, importNodeId, importObj);
}

static uint32_t DispatchNumaImportMasterCallback(UbseMemNumaBorrowImportObj& importObj, const std::string& name)
{
    // ObjCallBackContext holds the resource lock while dispatching master callbacks.
    UBSE_LOG_INFO << "Numa import master callback. name=" << name << ", state=" << importObj.status.state
                  << ", requestId=" << importObj.req.requestId;
    UbseMemOperationResp resp{
        .name = importObj.req.name, .requestNodeId = importObj.req.requestNodeId, .requestId = importObj.req.requestId};
    auto importNodeId = importObj.req.importNodeId;
    if (importObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_WARN << "The importObj with no export numa info will be ignored.";
        return UBSE_ERROR;
    }
    auto exportNodeId = importObj.algoResult.exportNumaInfos[0].nodeId;
    if (importObj.status.expectState == UBSE_MEM_IMPORT_SUCCESS) {
        return NumaImportExpectSuccessMasterCallBack(resp, exportNodeId, name, importNodeId, importObj);
    }
    // 归还成功
    if (importObj.status.expectState == UBSE_MEM_IMPORT_DESTROYED) {
        return NumaImportExpectDestroyedMasterCallBack(resp, exportNodeId, name, importNodeId, importObj);
    }
    return UBSE_OK;
}

uint32_t UbseMemNumaBorrowImportObjCallback(const UbseMemNumaBorrowImportObj& importObj)
{
    return ObjCallBack(importObj);
}

uint32_t DealSendNumaUnImportObjFailed(UbseMemNumaBorrowImportObj& importObj, const UbseMemReturnReq& req,
                                       UbseMemOperationResp& resp, const std::string& name)
{
    return LocalMasterRestoreReturnAfterSendFailure(
        importObj, req, resp, name, UBSE_MEM_IMPORT_SUCCESS, NumaImportUpdateState, "Failed to send importObj.",
        UBSE_MEMCONTROLLER_ERROR_UNIMPORT_FAILED, MemOperationType::NUMA_RETURN);
}

uint32_t NumaReturnExistImport(UbseMemNumaBorrowImportObj& importObj, bool hasExport,
                               UbseMemNumaBorrowExportObj& exportObj, const UbseMemReturnReq& req,
                               UbseMemOperationResp& resp)
{
    auto name = req.name;
    auto requestNodeId = req.requestNodeId;
    auto exportNodeId = exportObj.algoResult.exportNumaInfos.empty() ? "" :
                                                                       exportObj.algoResult.exportNumaInfos[0].nodeId;
    // 有导入
    if (importObj.status.state == UBSE_MEM_EXPORT_DESTROYED) {
        BorrowFailedAdvice(
            {MemFault::RETURN_NAME_NOT_EXIST, name, MemType::NUMA, 0, exportNodeId, requestNodeId, requestNodeId});
        return BuildOperationRespWhenFail(resp, name, requestNodeId, "Resource not create.", UBSE_ERR_NOT_EXIST,
                                          MemOperationType::NUMA_RETURN);
    }
    if (importObj.status.state == UBSE_MEM_IMPORT_DESTROYED) {
        if (!hasExport || exportObj.status.state == UBSE_MEM_EXPORT_DESTROYED) {
            BorrowFailedAdvice(
                {MemFault::RETURN_NAME_NOT_EXIST, name, MemType::NUMA, 0, exportNodeId, requestNodeId, requestNodeId});
            return BuildOperationRespWhenFail(resp, name, requestNodeId, "Single import has destroyed.",
                                              UBSE_ERR_NOT_EXIST, MemOperationType::NUMA_RETURN);
        }
        exportObj.status.expectState = UBSE_MEM_EXPORT_DESTROYED;
        exportObj.status.state = UBSE_MEM_EXPORT_DESTROYING;
        exportObj.req.requestId = req.requestId;
        if (auto ret = SendNumaExportObj(exportObj, true, exportObj.algoResult.exportNumaInfos[0].nodeId);
            ret != UBSE_OK) {
            BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_EX_SEND_FAILED, name, MemType::NUMA, 0, exportNodeId,
                                requestNodeId, requestNodeId});
            DealSendNumaUnExportObjFailed(resp, name, exportObj);
            return UBSE_ERROR;
        }
        return UBSE_OK;
    }
    return LocalMasterSendUnimport(
        importObj, req, NumaImportUpdateState,
        [](const auto& obj) { return SendNumaImportObj(obj, true, obj.req.importNodeId); },
        [&] {
            BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_IM_SEND_FAILED, name, MemType::NUMA, 0, exportNodeId,
                                requestNodeId, requestNodeId});
            return DealSendNumaUnImportObjFailed(importObj, req, resp, name);
        });
}

// 处理只有导出对象的情况
uint32_t HandleSingleExportReturn(const UbseMemReturnReq& req, UbseMemOperationResp& resp,
                                  UbseMemNumaBorrowExportObj& exportObj)
{
    return LocalMasterStartSingleExportReturn<ExportInfoCheck::AFTER_STATE, false>(
        req, exportObj, NumaExportUpdateState,
        [](const auto& nodeId, const auto& obj) { return SendNumaExportObj(obj, true, nodeId); },
        [&] {
            return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Single export has destroyed.",
                                              UBSE_ERR_NOT_EXIST, MemOperationType::NUMA_RETURN);
        },
        [&](const std::string& exportNodeId) {
            BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_EX_SEND_FAILED, req.name, MemType::NUMA, 0, exportNodeId,
                                req.requestNodeId, req.requestNodeId});
            return DealSendNumaUnExportObjFailed(resp, req.name, exportObj);
        },
        [&] {
            BorrowFailedAdvice({MemFault::RETURN_FAULT_INTERNAL, req.name, MemType::NUMA, 0, "", req.requestNodeId,
                                req.requestNodeId});
            return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId,
                                              "Single export failed get exportNumaInfos.", UBSE_ERR_INTERNAL,
                                              MemOperationType::NUMA_RETURN);
        });
}

static uint32_t ReturnFailed(const UbseMemReturnReq& req, UbseMemOperationResp& resp, uint32_t errCode,
                             const std::string& errMsg)
{
    auto ret =
        BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, errMsg, errCode, MemOperationType::NUMA_RETURN);
    if (ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, req.name, MemType::NUMA, 0, "",
                            req.importNodeId, req.requestNodeId});
    }
    return ret;
}

uint32_t CheckNumaReturn(const UbseMemReturnReq& req, UbseMemBorrowStatus& status, std::string& errMsg,
                         UbseMemNumaBorrowExportObj& exportObj, UbseMemNumaBorrowImportObj& importObj)
{
    return LocalMasterLoadReturnObjects<true>(
        req, status, importObj, exportObj,
        [&](uint32_t ret) {
            BorrowFailedAdvice({MemFault::RETURN_IMPORT_IN_MAINTENANCE, req.name, MemType::NUMA, 0, "",
                                req.importNodeId, req.requestNodeId});
            errMsg = "importNode is not ok";
            return ret;
        },
        [&] {
            BorrowFailedAdvice(
                {MemFault::RETURN_NAME_NOT_EXIST, req.name, MemType::NUMA, 0, "", req.importNodeId, req.requestNodeId});
            errMsg = "Memory does not exist";
            return UBSE_ERR_NOT_EXIST;
        },
        [&](uint32_t ret) {
            UBSE_LOG_INFO << "resource is being borrowed or returned, name=" << req.name;
            BorrowFailedAdvice(
                {MemFault::RETURN_REQ_CONFLICT, req.name, MemType::NUMA, 0, "", req.importNodeId, req.requestNodeId});
            errMsg = "resource being borrowed or returned";
            return ret;
        });
}

uint32_t UbseMemNumaReturn(const UbseMemReturnReq& req, UbseMemOperationResp& resp,
                           const std::string& realRequestNodeId)
{
    UBSE_LOG_INFO << "Start to numa return, name=" << req.name << ", requestNodeId=" << req.requestNodeId
                  << ", requestId=" << req.requestId << ", realRequestNodeId=" << realRequestNodeId;
    auto exportKey = GenerateExportObjKey(req.name, req.requestNodeId);
    auto lock = LoggingLockGuard(exportKey);
    InitializeResponse(req, resp);
    if (!IsMemBorrowFeatureSupported()) {
        BorrowFailedAdvice(
            {MemFault::RETURN_CHIP_NOT_SUPPORTED, req.name, MemType::NUMA, 0, "", req.importNodeId, req.requestNodeId});
        return BuildMemFeatureNotSupportedResp(resp, req.name, req.requestNodeId, MemOperationType::NUMA_RETURN);
    }
    UbseMemNumaBorrowExportObj exportObj{};
    UbseMemNumaBorrowImportObj importObj{};
    UbseMemBorrowStatus status{};
    std::string errMsg;
    if (auto ret = CheckNumaReturn(req, status, errMsg, exportObj, importObj); ret != UBSE_OK) {
        return ReturnFailed(req, resp, ret, errMsg);
    }
    auto udsInfo = status.hasExport ? exportObj.req.udsInfo : importObj.req.udsInfo;
    auto exportNodeId = status.hasExport ? exportObj.algoResult.exportNumaInfos[0].nodeId : "";
    auto importNodeId = status.hasExport ? exportObj.req.importNodeId : importObj.req.importNodeId;
    if (!CheckCommonReturnPermission(udsInfo, req.udsInfo, realRequestNodeId, importNodeId, exportNodeId)) {
        UBSE_LOG_ERROR << "Error auth, object username=" << udsInfo.username << ", uid=" << udsInfo.uid
                       << ", current req username=" << req.udsInfo.username << ", uid=" << req.udsInfo.uid
                       << ", realRequestNodeId=" << realRequestNodeId << ", importNodeId=" << importNodeId
                       << ", exportNodeId=" << exportNodeId;
        BorrowFailedAdvice(
            {MemFault::RETURN_AUTH_FAILED, req.name, MemType::NUMA, 0, exportNodeId, importNodeId, req.requestNodeId});
        return ReturnFailed(req, resp, UBSE_ERR_AUTH_FAILED, "Error auth");
    }
    exportObj.returnReq = req;
    importObj.returnReq = req;
    if (!status.hasImport) {
        return HandleSingleExportReturn(req, resp, exportObj);
    }
    return NumaReturnExistImport(importObj, status.hasExport, exportObj, req, resp);
}

uint32_t CheckNumaResourceState(const std::string& name, const std::string& importNodeId)
{
    return CheckResourceState<UbseMemNumaBorrowImportObj, UbseMemNumaBorrowExportObj>(name, importNodeId);
}

namespace {
template <class Obj>
struct NumaResourceOps;

template <>
struct NumaResourceOps<UbseMemNumaBorrowImportObj> {
    static constexpr UbseMemState DESTROYED_STATE = UBSE_MEM_IMPORT_DESTROYED;
    static constexpr const char* OBJ_NAME = "numa import";

    static void Erase(const UbseMemNumaBorrowImportObj& obj)
    {
        EraseNumaImport(obj);
    }
    static void UpdateState(UbseMemNumaBorrowImportObj& obj, UbseMemState state)
    {
        NumaImportUpdateState(obj, state);
    }
    static void LogAdd(const UbseMemNumaBorrowImportObj& obj)
    {
        UBSE_LOG_INFO << "Add " << OBJ_NAME << ", name=" << obj.req.name << ", importNodeId=" << obj.req.importNodeId;
    }
    static uint32_t NotifyChange(UbseMemNumaBorrowImportObj& obj)
    {
        return SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj);
    }
};

template <>
struct NumaResourceOps<UbseMemNumaBorrowExportObj> {
    static constexpr UbseMemState DESTROYED_STATE = UBSE_MEM_EXPORT_DESTROYED;
    static constexpr UbseMemState DESTROYING_STATE = UBSE_MEM_EXPORT_DESTROYING;
    static constexpr const char* OBJ_NAME = "numa export";

    static void Erase(const UbseMemNumaBorrowExportObj& obj)
    {
        EraseNumaExport(obj);
    }
    static void UpdateState(UbseMemNumaBorrowExportObj& obj, UbseMemState state)
    {
        NumaExportUpdateState(obj, state);
    }
    static void LogAdd(const UbseMemNumaBorrowExportObj& obj)
    {
        UBSE_LOG_INFO << "Add " << OBJ_NAME << ", name=" << obj.req.name << ", importNodeId=" << obj.req.importNodeId;
    }
    static uint32_t NotifyChange(UbseMemNumaBorrowExportObj& obj)
    {
        return SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj);
    }
    static void LogDelete(const UbseMemNumaBorrowExportObj& obj)
    {
        UBSE_LOG_INFO << "Force delete. name=" << obj.req.name << ", importNodeId=" << obj.req.importNodeId;
    }
    static uint32_t SendDelete(const UbseMemNumaBorrowExportObj& obj)
    {
        if (obj.algoResult.exportNumaInfos.empty()) {
            UBSE_LOG_WARN << "The exportObj with no export numa info will be ignored.";
            return UBSE_ERROR;
        }
        return SendNumaExportObj(obj, true, obj.algoResult.exportNumaInfos[0].nodeId);
    }
};
} // namespace

uint32_t DeleteNumaExport(const UbseMemNumaBorrowExportObj& exportObj)
{
    return DeleteExportObj<UbseMemNumaBorrowExportObj, NumaResourceOps<UbseMemNumaBorrowExportObj>>(exportObj);
}

uint32_t AddNumaImport(const UbseMemNumaBorrowImportObj& importObj)
{
    return AddResourceObj<UbseMemNumaBorrowImportObj, NumaResourceOps<UbseMemNumaBorrowImportObj>>(importObj);
}

uint32_t AddNumaExport(const UbseMemNumaBorrowExportObj& exportObj)
{
    return AddResourceObj<UbseMemNumaBorrowExportObj, NumaResourceOps<UbseMemNumaBorrowExportObj>>(exportObj);
}

// ==================== CLOS 组网适配（全局主摘要账本 + 级联主落全量账） ====================

namespace {
// Pre-borrow state check by (name, importNodeId), same semantics as the non-CLOS local ledger
// (NOT_EXIST means borrowable).
static uint32_t GlobalMasterCheckNumaBorrowState(const std::string& name, const std::string& importNodeId)
{
    return GlobalMasterCheckBorrowState<&UbseGlobalLedgerSummaryStore::GetNumaExportItem,
                                        &UbseGlobalLedgerSummaryStore::GetNumaImportItem>(name, importNodeId);
}

// 借用路径回滚：导入失败/导出发送失败后，通知全局主账本并触发导出卸载
uint32_t GlobalMasterNumaRollbackExport(const UbseMemNumaBorrowImportObj& importObj, const std::string& exportNodeId)
{
    return GlobalMasterRollbackExport<UbseMemNumaBorrowExportObj,
                                      &UbseGlobalLedgerSummaryStore::RemoveNodeNumaImportItem>(
        importObj, exportNodeId, GlobalMasterUpdateSummary<&UbseGlobalLedgerSummaryStore::UpdateNodeNumaExportItem>,
        [&](const auto& exportObj) {
            auto ret = ForwardNumaExportObjToCascade(exportObj);
            if (ret != UBSE_OK) {
                UBSE_LOG_ERROR << "Failed to send rollback export, name=" << importObj.req.name << ", "
                               << FormatRetCode(ret);
            }
            return ret;
        },
        [](auto& failedObj) { SchedulerImpl::GetInstance().MemoryObjChangeHandler(failedObj); });
}

// 借用失败：先响应请求端，再回滚导出
static uint32_t GlobalMasterRespondAndRollbackNumaBorrow(const UbseMemNumaBorrowImportObj& importObj,
                                                         const std::string& exportNodeId)
{
    return GlobalMasterRespondAndRollbackBorrow(importObj, exportNodeId, MemOperationType::NUMA_BORROW,
                                                GlobalMasterNumaRollbackExport);
}
} // namespace

uint32_t UbseMemNumaBorrowClos(const UbseMemNumaBorrowReq& req, UbseMemOperationResp& resp)
{
    UBSE_LOG_INFO << "Clos numa borrow begins, name=" << req.name << ", requestNodeId=" << req.requestNodeId
                  << ", requestId=" << req.requestId;
    // Acquire after WaitInitLedgerSuccess and hold through scheduling and summary updates.
    std::optional<LoggingLockGuard> lock;
    int resolvedAttachSocketId = INVALID_SOCKET_ID;
    auto validate = [&resolvedAttachSocketId](const auto& request, auto& response) {
        return CheckReqValid(request, response, &resolvedAttachSocketId);
    };
    auto checkResource = [&lock](const auto& name, const auto& importNodeId) {
        lock.emplace(GenerateExportObjKey(name, importNodeId));
        return GlobalMasterCheckNumaBorrowState(name, importNodeId);
    };
    auto admission = CheckBorrowAdmission(req, resp, MemType::NUMA, MemOperationType::NUMA_BORROW, req.size, "",
                                          validate, checkResource);
    if (!admission.ready) {
        return admission.result;
    }
    std::optional<UbseMemNumaBorrowReq> patchedReq;
    if (req.srcSocket < 0 && resolvedAttachSocketId >= 0) {
        patchedReq.emplace(req);
        patchedReq->srcSocket = resolvedAttachSocketId;
    }
    const auto& effectiveReq = patchedReq ? *patchedReq : req;
    // 创建父对象并调度（全局主拥有全局拓扑）
    UbseMemNumaBorrowImportObj importObj{};
    auto schedule = ScheduleBorrowImport(
        effectiveReq, importObj, resp, MemType::NUMA, MemOperationType::NUMA_BORROW, effectiveReq.size, "",
        [&](auto& obj) { return NumaAllocate(effectiveReq, obj); },
        [&](const auto& obj, auto ret) {
            UBSE_LOG_ERROR << "[MMC] Failed to allocate, name=" << obj.req.name
                           << ", requestNodeId=" << obj.req.requestNodeId << ", " << FormatRetCode(ret)
                           << ", requestId=" << effectiveReq.requestId;
        });
    if (!schedule.ready) {
        return schedule.result;
    }
    // 填充importNumaInfos的portId和chipId
    FillImportNumaPortAndChipId(importObj.algoResult.exportNumaInfos[0].nodeId,
                                importObj.algoResult.exportNumaInfos[0].socketId, effectiveReq.importNodeId,
                                importObj.algoResult.importNumaInfos, NumaLenderPortOf(effectiveReq));
    UbseMemNumaBorrowExportObj exportObj{};
    if (const auto res = ConstructNumaObjs(importObj, exportObj, effectiveReq); res != UBSE_OK) {
        BorrowFailedAdvice({MemFault::BORROW_FAULT_INTERNAL, effectiveReq.name, MemType::NUMA, effectiveReq.size, "",
                            effectiveReq.importNodeId, effectiveReq.requestNodeId});
        return BuildOperationRespWhenFail(resp, effectiveReq.name, effectiveReq.requestNodeId,
                                          "Failed to Construct numa objs", UBSE_ERR_INTERNAL,
                                          MemOperationType::NUMA_BORROW);
    }
    const auto& exportNodeId = exportObj.algoResult.exportNumaInfos[0].nodeId;
    constexpr GlobalMasterBorrowOps<UbseMemNumaBorrowExportObj> mode{
        &UbseGlobalLedgerSummaryStore::PutNodeNumaExportItem,
        &UbseGlobalLedgerSummaryStore::PutNodeNumaImportItem,
        &UbseGlobalLedgerSummaryStore::RemoveNodeNumaExportItem,
        &UbseGlobalLedgerSummaryStore::RemoveNodeNumaImportItem,
        ForwardNumaExportObjToCascade,
        MemType::NUMA,
        MemOperationType::NUMA_BORROW};
    return GlobalMasterStartBorrowExport(mode, effectiveReq, exportNodeId, effectiveReq.size, exportObj, importObj,
                                         resp);
}

// 全局主处理导出结果（借用路径）：成功后构造导入对象下发导入级联主
static uint32_t GlobalMasterNumaExportSuccessHandle(const UbseMemNumaBorrowExportObj& exportObj,
                                                    const std::string& exportNodeId)
{
    // 端口选择由 NUMA 链路参数决定，传给公共流程的 prepareImport 回调。
    auto prepareImport = [](const auto& obj, auto& importObj, const auto& nodeId, const auto&) {
        auto ret = GetCnaInfoWhenImportClos(nodeId, obj.req.importNodeId, importObj, NumaLenderPortOf(obj.req));
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to get cna info when import, " << FormatRetCode(ret)
                           << ", requestId=" << obj.req.requestId;
        }
        return ret;
    };
    auto forwardImport = [&](const auto& importObj) {
        auto ret = ForwardNumaImportObjToCascade(importObj);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to send import to cascade master, name=" << exportObj.req.name
                           << ", requestId=" << exportObj.req.requestId;
        }
        return ret;
    };
    return GlobalMasterStartImportAfterExport<UbseMemNumaBorrowImportObj>(
        exportObj, exportNodeId, MemType::NUMA, exportObj.req.size, MemFault::BORROW_FAULT_IMPORT_INTERNAL,
        [](auto& store, const auto& obj, const auto& nodeId) {
            store.UpdateNodeNumaExportSuccess(nodeId, obj.req.name, obj.req.importNodeId,
                                              ClosMemIdsOf(obj.status.exportObmmInfo));
        },
        prepareImport, GlobalMasterUpdateSummary<&UbseGlobalLedgerSummaryStore::UpdateNodeNumaImportItem, -1>,
        forwardImport, GlobalMasterRespondAndRollbackNumaBorrow, &UbseGlobalLedgerSummaryStore::GetNumaImportItem,
        GlobalMasterNumaRollbackExport);
}

// 全局主处理导出卸载结果（归还/回滚路径）
static uint32_t GlobalMasterNumaExportDestroyHandle(const UbseMemNumaBorrowExportObj& exportObj,
                                                    const std::string& exportNodeId)
{
    return GlobalMasterHandleExportDestroy<&UbseGlobalLedgerSummaryStore::RemoveNodeNumaExportItem>(
        exportObj, exportNodeId, MemType::NUMA, MemOperationType::NUMA_RETURN, "Numa",
        GlobalMasterUpdateSummary<&UbseGlobalLedgerSummaryStore::UpdateNodeNumaExportItem>);
}

uint32_t GlobalMasterHandlerNumaBorrowExportCallback(const UbseMemNumaBorrowExportObj& exportObj)
{
    UBSE_LOG_INFO << "Global master numa export callback, name=" << exportObj.req.name
                  << ", state=" << exportObj.status.state << ", requestId=" << exportObj.req.requestId;
    if (exportObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_ERROR << "The exportObj with no export numa info will be ignored, name=" << exportObj.req.name;
        return UBSE_ERROR;
    }
    const auto& exportNodeId = exportObj.algoResult.exportNumaInfos[0].nodeId;
    if (exportNodeId.empty() || exportObj.req.importNodeId.empty()) {
        UBSE_LOG_ERROR << "Empty nodeId in numa export callback, requestId=" << exportObj.req.requestId;
        return UBSE_ERR_INVALID_ARG;
    }
    return GlobalMasterDispatchCallback<UbseMemNumaBorrowExportObj, &UbseGlobalLedgerSummaryStore::GetNumaExportItem>(
        exportObj, [&] { return GlobalMasterNumaExportDestroyHandle(exportObj, exportNodeId); },
        [&] { return GlobalMasterNumaExportSuccessHandle(exportObj, exportNodeId); },
        [&] {
            return GlobalMasterHandleExportFailure<&UbseGlobalLedgerSummaryStore::RemoveNodeNumaExportItem,
                                                   &UbseGlobalLedgerSummaryStore::RemoveNodeNumaImportItem>(
                exportObj, exportNodeId, MemOperationType::NUMA_BORROW,
                [](auto& failedObj) { SchedulerImpl::GetInstance().MemoryObjChangeHandler(failedObj); });
        });
}

// 导入卸载完成后，从全量导入对象构造包含完整导出信息的导出卸载对象。
// agent 直接按收到的对象执行导出卸载。
static uint32_t GlobalMasterForwardNumaExportDestroyAfterImport(const UbseMemNumaBorrowImportObj& importObj,
                                                                const std::string& exportNodeId,
                                                                const std::string& importNodeId,
                                                                UbseMemOperationResp& resp)
{
    auto forward = [&](const auto& exportObj) {
        auto ret = ForwardNumaExportObjToCascade(exportObj);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to send unexport to cascade master, name=" << importObj.req.name
                           << ", requestId=" << importObj.returnReq.requestId;
        }
        return ret;
    };
    return GlobalMasterForwardExportDestroyAfterImport<UbseMemNumaBorrowExportObj>(
        importObj, exportNodeId, importNodeId, resp, MemType::NUMA, MemOperationType::NUMA_RETURN,
        "Failed to send unexport.", forward);
}

// 全局主处理导入卸载结果（归还路径）：成功后触发导出卸载
static uint32_t GlobalMasterNumaImportDestroyedHandle(const UbseMemNumaBorrowImportObj& importObj,
                                                      const std::string& importNodeId, const std::string& exportNodeId)
{
    return GlobalMasterHandleImportDestroyed<&UbseGlobalLedgerSummaryStore::GetNumaExportItem,
                                             &UbseGlobalLedgerSummaryStore::RemoveNodeNumaImportItem>(
        importObj, importNodeId, exportNodeId, MemType::NUMA, MemOperationType::NUMA_RETURN, "numa",
        GlobalMasterUpdateSummary<&UbseGlobalLedgerSummaryStore::UpdateNodeNumaImportItem, -1>,
        GlobalMasterForwardNumaExportDestroyAfterImport);
}

uint32_t GlobalMasterHandlerNumaBorrowImportCallback(const UbseMemNumaBorrowImportObj& importObj)
{
    UBSE_LOG_INFO << "Global master numa import callback, name=" << importObj.req.name
                  << ", state=" << importObj.status.state << ", requestId=" << importObj.req.requestId;
    const auto& importNodeId = importObj.req.importNodeId;
    if (importNodeId.empty()) {
        UBSE_LOG_ERROR << "Empty nodeId in numa import callback, requestId=" << importObj.req.requestId;
        return UBSE_ERR_INVALID_ARG;
    }
    static const std::string EMPTY_NODE_ID;
    const auto& exportNodeId =
        importObj.algoResult.exportNumaInfos.empty() ? EMPTY_NODE_ID : importObj.algoResult.exportNumaInfos[0].nodeId;
    return GlobalMasterDispatchCallback<UbseMemNumaBorrowImportObj, &UbseGlobalLedgerSummaryStore::GetNumaImportItem>(
        importObj, [&] { return GlobalMasterNumaImportDestroyedHandle(importObj, importNodeId, exportNodeId); },
        [&] {
            return GlobalMasterCompleteImportSuccess(
                importObj, importNodeId, exportNodeId, MemType::NUMA, importObj.req.size,
                [](auto& resp, const auto& obj) -> ClosImportSuccessPreparation {
                    if (!FillImportResponse(resp, obj)) {
                        return {false, BuildOperationRespWhenFail(resp, obj.req.name, obj.req.requestNodeId,
                                                                  "Invalid numa import result.", UBSE_ERR_INTERNAL,
                                                                  MemOperationType::NUMA_BORROW)};
                    }
                    UBSE_LOG_INFO << "Numa import is successful, name=" << obj.req.name
                                  << ", requestId=" << obj.req.requestId;
                    return {true, UBSE_OK};
                },
                [](auto& store, const auto& obj, const auto& nodeId) {
                    // NUMA keeps the remote numaId in the summary for borrow_detail.
                    store.UpdateNodeNumaImportSuccess(nodeId, obj.req.name, nodeId, obj.status.importResults[0].numaId,
                                                      ClosMemIdsOf(obj.status.importResults));
                },
                [](auto& resp) { return BuildOperationRespWhenSuccess(resp, UBSE_OK, MemOperationType::NUMA_BORROW); });
        },
        [&] {
            return GlobalMasterHandleImportFailure(importObj, exportNodeId, MemOperationType::NUMA_BORROW,
                                                   GlobalMasterNumaRollbackExport);
        });
}

// 从导入级联主拉取全量导入对象：级联主持有全量副本，最小对象缺 importNumaInfos 会被接收侧校验拒绝
static uint32_t GlobalMasterQueryNumaReturnFullImport(const UbseMemReturnReq& req, const std::string& importNodeId,
                                                      UbseMemNumaBorrowImportObj& fullImportObj,
                                                      UbseMemOperationResp& resp)
{
    return GlobalMasterQueryReturnFullObjOrRespond<false>(req, importNodeId, fullImportObj, resp,
                                                          MemOperationType::NUMA_RETURN, QueryNumaImport) ?
               UBSE_OK :
               UBSE_ERR_NOT_EXIST;
}

// 从导出级联主拉取全量导出对象：摘要缺 importNumaInfos，无法直接构造卸载载荷
static bool GlobalMasterQueryNumaReturnFullExport(const UbseMemReturnReq& req, const std::string& exportNodeId,
                                                  UbseMemNumaBorrowExportObj& fullExportObj, UbseMemOperationResp& resp)
{
    return GlobalMasterQueryReturnFullObjOrRespond<true>(req, exportNodeId, fullExportObj, resp,
                                                         MemOperationType::NUMA_RETURN, QueryNumaExport);
}

// 有导入账本：先卸载导入，由导入卸载回调再触发导出卸载
static uint32_t GlobalMasterStartNumaReturnExistImport(const UbseMemReturnReq& req,
                                                       const GlobalMasterReturnContext& ctx, UbseMemOperationResp& resp)
{
    return GlobalMasterStartReturnExistImport<UbseMemNumaBorrowImportObj>(
        req, ctx, resp, MemType::NUMA, MemOperationType::NUMA_RETURN, GlobalMasterQueryNumaReturnFullImport,
        ForwardNumaImportObjToCascade);
}

// 只有导出账本：直接下发导出卸载
static uint32_t GlobalMasterStartNumaReturnSingleExport(const UbseMemReturnReq& req,
                                                        const GlobalMasterReturnContext& ctx,
                                                        UbseMemOperationResp& resp)
{
    return GlobalMasterStartReturnSingleExport<UbseMemNumaBorrowExportObj>(
        req, ctx, resp, MemType::NUMA, MemOperationType::NUMA_RETURN, req.importNodeId,
        GlobalMasterQueryNumaReturnFullExport, ForwardNumaExportObjToCascade);
}

uint32_t UbseMemNumaReturnClos(const UbseMemReturnReq& req, UbseMemOperationResp& resp,
                               const std::string& realRequestNodeId)
{
    UBSE_LOG_INFO << "Start to clos numa return, name=" << req.name << ", requestNodeId=" << req.requestNodeId
                  << ", requestId=" << req.requestId << ", realRequestNodeId=" << realRequestNodeId;
    auto lock = LoggingLockGuard(GenerateExportObjKey(req.name, req.importNodeId));
    GlobalMasterReturnContext ctx{};
    auto admission = GlobalMasterCheckReturnAdmission(
        req, realRequestNodeId, ctx, resp, MemType::NUMA, MemOperationType::NUMA_RETURN,
        &UbseGlobalLedgerSummaryStore::GetNumaExportItem, &UbseGlobalLedgerSummaryStore::GetNumaImportItem,
        [&](const auto& udsInfo) {
            UBSE_LOG_ERROR << "Error auth, object username=" << udsInfo.username << ", uid=" << udsInfo.uid
                           << ", current req username=" << req.udsInfo.username << ", uid=" << req.udsInfo.uid
                           << ", realRequestNodeId=" << realRequestNodeId << ", importNodeId=" << req.importNodeId
                           << ", exportNodeId=" << ctx.exportNodeId;
        });
    if (!admission.ready) {
        return admission.result;
    }
    if (!ctx.hasImport) {
        return GlobalMasterStartNumaReturnSingleExport(req, ctx, resp);
    }
    return GlobalMasterStartNumaReturnExistImport(req, ctx, resp);
}

// ==================== 级联主：请求上转与对象下发 ====================

namespace {
template <class Req>
struct CascadeMasterNumaForwardTraits;

template <>
struct CascadeMasterNumaForwardTraits<UbseMemNumaBorrowReq> {
    static constexpr MemOperationType OPERATION_TYPE = MemOperationType::NUMA_BORROW;
    static constexpr const char* FAIL_MSG = "Failed to send numa borrow req to Global Master";
    static UbseResult Forward(const UbseMemNumaBorrowReq& req)
    {
        return ForwardNumaBorrowReqToGlobal(req);
    }
};

template <>
struct CascadeMasterNumaForwardTraits<UbseMemReturnReq> {
    static constexpr MemOperationType OPERATION_TYPE = MemOperationType::NUMA_RETURN;
    static constexpr const char* FAIL_MSG = "Failed to send numa return req to Global Master";
    static UbseResult Forward(const UbseMemReturnReq& req)
    {
        return ForwardNumaReturnReqToGlobal(req);
    }
};
} // namespace

void CascadeMasterSendNumaBorrowReqToGlobalMaster(const UbseMemNumaBorrowReq& req, UbseMemOperationResp& resp)
{
    CascadeMasterSendReqToGlobalMaster<UbseMemNumaBorrowReq, CascadeMasterNumaForwardTraits<UbseMemNumaBorrowReq>>(
        req, resp);
}

void CascadeMasterSendNumaReturnReqToGlobalMaster(const UbseMemReturnReq& req, UbseMemOperationResp& resp)
{
    CascadeMasterSendReqToGlobalMaster<UbseMemReturnReq, CascadeMasterNumaForwardTraits<UbseMemReturnReq>>(req, resp);
}

uint32_t CascadeMasterHandlerGlobalNumaExportObj(const UbseMemNumaBorrowExportObj& exportObj)
{
    return CascadeMasterHandlerGlobalObj<UbseMemNumaBorrowExportObj, ForwardNumaExportCallbackToGlobal>(exportObj);
}

uint32_t CascadeMasterHandlerGlobalNumaImportObj(const UbseMemNumaBorrowImportObj& importObj)
{
    return CascadeMasterHandlerGlobalObj<UbseMemNumaBorrowImportObj, ForwardNumaImportCallbackToGlobal>(importObj);
}

uint32_t CascadeMasterForwardNumaExportCallback(const UbseMemNumaBorrowExportObj& exportObj)
{
    UBSE_LOG_INFO << "Cascade master forward numa export callback to global, name=" << exportObj.req.name
                  << ", state=" << exportObj.status.state << ", requestId=" << exportObj.req.requestId;
    if (exportObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_ERROR << "The exportObj with no export numa info, name=" << exportObj.req.name;
        return UBSE_ERROR;
    }
    return CascadeMasterForwardCallback<UbseMemNumaBorrowExportObj, ForwardNumaExportCallbackToGlobal>(exportObj);
}

uint32_t CascadeMasterForwardNumaImportCallback(const UbseMemNumaBorrowImportObj& importObj)
{
    UBSE_LOG_INFO << "Cascade master forward numa import callback to global, name=" << importObj.req.name
                  << ", state=" << importObj.status.state << ", requestId=" << importObj.req.requestId;
    return CascadeMasterForwardCallback<UbseMemNumaBorrowImportObj, ForwardNumaImportCallbackToGlobal>(importObj);
}
} // namespace ubse::mem::controller

namespace ubse::mem::traits {
common::def::UbseResult CallbackPolicy<UbseMemNumaBorrowImportObj>::MasterCallback(UbseMemNumaBorrowImportObj& obj,
                                                                                   const std::string&)
{
    return controller::DispatchNumaImportMasterCallback(obj, obj.req.name);
}

common::def::UbseResult CallbackPolicy<UbseMemNumaBorrowExportObj>::MasterCallback(UbseMemNumaBorrowExportObj& obj,
                                                                                   const std::string& execNodeId)
{
    return controller::DispatchNumaExportMasterCallback(execNodeId, obj, obj.req.importNodeId, obj.req.name);
}

} // namespace ubse::mem::traits
