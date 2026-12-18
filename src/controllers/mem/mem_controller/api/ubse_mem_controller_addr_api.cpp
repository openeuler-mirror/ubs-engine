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
#include "ubse_mem_controller_addr_api.h"

#include <optional>

#include "ubse_com_module.h"
#include "ubse_context.h"
#include "ubse_election.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_mem_addr_forward.h"
#include "ubse_mem_advice.h"
#include "ubse_mem_clos_borrow_flow.h"
#include "ubse_mem_common_utils.h"
#include "ubse_mem_configuration.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_controller_msg.h"
#include "ubse_mem_debt_info_query.h"
#include "ubse_mem_debt_ledger.h"
#include "ubse_mem_global_ledger_summary_store.h"
#include "ubse_mem_scheduler_impl.h"
#include "ubse_mmi_def.h"
#include "ubse_node_controller_util.h"
#include "ubse_smbios.h"
#include "../logging_lock_guard.h"
#include "../ubse_mem_account.h"
#include "../ubse_mem_controller_api.h"
#include "../ubse_mem_controller_ledger.h"
#include "../ubse_mem_rpc_processor.h"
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
using namespace ubse::adapter_plugins::smbios;
using namespace ubse::adapter_plugins::mmi;

bool NodeControllerTryReadLock(const UbseMemAddrBorrowReq& req)
{
    if (req.importNodeId == req.exportNodeId) {
        UBSE_LOG_ERROR << "req.importNodeId=" << req.importNodeId << ", req.exportNodeId=" << req.exportNodeId
                       << ", requestId=" << req.requestId;
        return false;
    }
    UbseNodeControllerLockMgr::ReadLock(req.importNodeId);
    if (!UbseNodeControllerLockMgr::TryReadLock(req.exportNodeId)) {
        UbseNodeControllerLockMgr::ReadUnLock(req.importNodeId);
        UBSE_LOG_ERROR << "TryReadLock exportNode " << req.exportNodeId << " failed, requestId=" << req.requestId;
        return false;
    }
    return true;
}

void NodeControllerReadUnLock(const UbseMemAddrBorrowReq& req)
{
    UbseNodeControllerLockMgr::ReadUnLock(req.exportNodeId);
    UbseNodeControllerLockMgr::ReadUnLock(req.importNodeId);
}

size_t GetAddrReqSize(const UbseMemAddrBorrowReq& req)
{
    return util::GetAddrSize(req);
}

UbseResult SendAddrExportObj(const UbseMemAddrBorrowExportObj& exportObj, const bool isMaster,
                             const std::string& nodeId = "")
{
    return SendObj<UbseMemAddrBorrowExportObj>(nodeId, exportObj, isMaster);
}

uint32_t DoUbseMemAddrBorrow(const std::string& exportKey, const UbseMemAddrBorrowReq& req, UbseMemOperationResp& resp)
{
    UbseMemAddrBorrowImportObj importObj{};
    importObj.req = req;
    importObj.req.trustRingData.ClearReqSignedDataMemory();
    importObj.status.state = UBSE_MEM_SCHEDULING;
    UbseMemAddrBorrowExportObj exportObj{};
    // 算法判断是否成环
    if (!NodeControllerTryReadLock(req)) {
        BorrowFailedAdvice({MemFault::BORROW_SCHEDULE_FAILED, req.name, MemType::ADDR, GetAddrReqSize(req),
                            req.exportNodeId, req.importNodeId, req.requestNodeId});
        return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "node is online.", UBSE_ERR_INTERNAL,
                                          MemOperationType::ADDR_BORROW);
    }
    if (auto ret = SchedulerImpl::GetInstance().MemoryObjChangeHandler(importObj); ret != UBSE_OK) {
        NodeControllerReadUnLock(req);
        UBSE_LOG_ERROR << "[MMC] Failed to allocate, name=" << importObj.req.name
                       << ", requestNodeId=" << importObj.req.requestNodeId << ", " << FormatRetCode(ret);
        BorrowFailedAdvice({MemFault::BORROW_SCHEDULE_FAILED, req.name, MemType::ADDR, GetAddrReqSize(req),
                            req.exportNodeId, req.importNodeId, req.requestNodeId});
        return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Failed to allocate", UBSE_ERR_ALLOCATE,
                                          MemOperationType::ADDR_BORROW);
    }
    NodeControllerReadUnLock(req);
    FillImportNumaPortAndChipId(importObj.algoResult.exportNumaInfos[0].nodeId,
                                importObj.algoResult.exportNumaInfos[0].socketId, req.importNodeId,
                                importObj.algoResult.importNumaInfos);
    ConstructBorrowObjs(importObj, exportObj, req);
    UBSE_LOG_INFO << "[MMC] send  export obj, exportId=" << req.exportNodeId << ", importNodeId=" << req.importNodeId
                  << ", requestId=" << req.requestId;

    return LocalMasterStartBorrowExport(
        importObj, exportObj, req.exportNodeId, exportKey, MemType::ADDR, GetAddrReqSize(req),
        [](const auto& nodeId, const auto& obj) { return SendAddrExportObj(obj, true, nodeId); },
        [&](uint32_t, const auto&) {
            return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Failed to Send export.",
                                              UBSE_ERR_INTERNAL, MemOperationType::ADDR_BORROW);
        });
}

uint32_t UbseMemAddrBorrow(const UbseMemAddrBorrowReq& req, UbseMemOperationResp& resp,
                           const std::string& realRequestNodeId)
{
    resp.requestId = req.requestId;
    if (!IsMemBorrowFeatureSupported()) {
        BorrowFailedAdvice({MemFault::BORROW_CHIP_NOT_SUPPORTED, req.name, MemType::ADDR, GetAddrReqSize(req),
                            req.exportNodeId, req.importNodeId, req.requestNodeId});
        return BuildMemFeatureNotSupportedResp(resp, req.name, req.requestNodeId, MemOperationType::ADDR_BORROW);
    }
    UBSE_LOG_INFO << "[MMC] Addr borrow begins, name=" << req.name << ", requestNodeId=" << req.requestNodeId
                  << ", exportNodeId=" << req.exportNodeId << ", realRequestNodeId=" << realRequestNodeId
                  << ", importNodeId=" << req.importNodeId << ", exportPid=" << req.exportPid
                  << ", segCnt=" << req.exportAddrList.size()
                  << ", exportAccessMode=" << static_cast<uint32_t>(req.exportAccessMode);
    if (req.exportNodeId != realRequestNodeId) {
        return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "exportNodeId != realRequestNodeId",
                                          UBSE_ERR_INVALID_ARG);
    }
    // 根据pid获取sockectId, numaId
    uint32_t dstNuma{};
    uint32_t dstSocket{};
    if (WaitInitLedgerSuccess(req.importNodeId) != UBSE_OK) {
        BorrowFailedAdvice({MemFault::BORROW_IMPORT_IN_MAINTENANCE, req.name, MemType::ADDR, GetAddrReqSize(req),
                            req.exportNodeId, req.importNodeId, req.requestNodeId});
        return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "importNode is not working.",
                                          UBSE_ENGINE_ERR_IMPORT_LEDGERING, MemOperationType::ADDR_BORROW);
    }
    auto ret = GetNumaInfoFromAgent(req.exportNodeId, req.exportPid, dstNuma, dstSocket);
    if (ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::BORROW_FAULT_INTERNAL, req.name, MemType::ADDR, GetAddrReqSize(req),
                            req.exportNodeId, req.importNodeId, req.requestNodeId});
        return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Failed to get DstNuma by pid",
                                          UBSE_ERR_INTERNAL, MemOperationType::ADDR_BORROW);
    }
    auto copyReq = req;
    copyReq.dstNuma = dstNuma;
    copyReq.dstSocket = dstSocket;
    auto exportKey = GenerateExportObjKey(req.name, req.importNodeId);
    auto lock = LoggingLockGuard(exportKey);
    // Addr指定了exportNodeId  和 importNodeId
    auto errCode = CheckAddrResourceState(req.name, req.importNodeId);
    if (errCode != UBSE_ERR_NOT_EXIST) {
        UBSE_LOG_INFO << "[MMC] Addr resource state conflict, name=" << req.name
                      << ", importNodeId=" << req.importNodeId << ", errCode=" << errCode;
        BorrowFailedAdvice({MemFault::BORROW_NAME_EXIST, req.name, MemType::ADDR, GetAddrReqSize(req), req.exportNodeId,
                            req.importNodeId, req.requestNodeId});
        return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Resource Exist.", UBSE_ERR_EXISTED,
                                          MemOperationType::ADDR_BORROW);
    }

    return DoUbseMemAddrBorrow(exportKey, copyReq, resp);
}

void AddrExportUpdateState(UbseMemAddrBorrowExportObj& exportObj, const UbseMemState& state)
{
    UpdateResourceObjState<false>(exportObj, state);
}

void EraseAddrImport(const UbseMemAddrBorrowImportObj& importObj)
{
    EraseResourceObj(importObj);
}

UbseResult SendAddrImportObj(const UbseMemAddrBorrowImportObj& importObj, const bool isMaster,
                             const std::string& nodeId = "")
{
    return SendObj<UbseMemAddrBorrowImportObj>(nodeId, importObj, isMaster);
}

void EraseAddrExport(const UbseMemAddrBorrowExportObj& exportObj)
{
    EraseResourceObj<false>(exportObj);
}

void AddrImportUpdateState(UbseMemAddrBorrowImportObj& importObj, const UbseMemState& state)
{
    UpdateResourceObjState(importObj, state);
}

uint32_t FilterSocketId(UbseMemBorrowImportBaseObj& importObj)
{
    std::vector<account::UbseNumaNodeInfo> numaNodeInfos{};
    UbseResult ret = ubse::mem::account::UbseAllNumaInfo(numaNodeInfos);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "[MMC] Get All Numa Info Failed, " << FormatRetCode(ret);
        return ret;
    }
    for (auto& item : importObj.algoResult.exportNumaInfos) {
        for (const auto& numaInfo : numaNodeInfos) {
            if (item.nodeId == numaInfo.nodeId && item.numaId == numaInfo.numaId) {
                item.socketId = static_cast<int>(numaInfo.socketId);
                break;
            }
        }
    }
    return UBSE_OK;
}

void FillAddrImportObjAfterExportSuccess(const UbseMemAddrBorrowExportObj& exportObj,
                                         UbseMemAddrBorrowImportObj& importObj)
{
    importObj.status.expectState = UBSE_MEM_IMPORT_SUCCESS;
    importObj.exportObmmInfo = exportObj.status.exportObmmInfo;
    importObj.algoResult.exportNumaInfos = exportObj.algoResult.exportNumaInfos;
    importObj.algoResult.importNumaInfos = exportObj.algoResult.importNumaInfos;
    importObj.algoResult.attachSocketId = exportObj.algoResult.attachSocketId;
    importObj.req.trustRingData.lendSignedDatas = exportObj.req.trustRingData.lendSignedDatas;
    FilterSocketId(importObj);
}

namespace {
struct LocalMasterAddrBorrowOps : LocalMasterBorrowOps {
    static constexpr auto MEM_TYPE = MemType::ADDR;
    static constexpr auto OPERATION = MemOperationType::ADDR_BORROW;
    static constexpr bool STORE_EXPORT_BEFORE_PREPARE = true;
    static constexpr bool NOTIFY_AFTER_IMPORT_UPDATE = true;
    static constexpr bool NOTIFY_IMPORT_ON_EXPORT_FAILURE = true;
    static constexpr auto PREPARE_FAULT = MemFault::BORROW_FAULT_INTERNAL;
    static constexpr auto UpdateExport = AddrExportUpdateState;
    static constexpr auto UpdateImport = AddrImportUpdateState;
    static constexpr auto EraseExport = EraseAddrExport;
    static constexpr auto EraseImport = EraseAddrImport;
    static constexpr auto SendImport = SendAddrImportObj;
    static constexpr auto SendExport = SendAddrExportObj;

    static size_t GetSize(const UbseMemAddrBorrowExportObj&, const UbseMemAddrBorrowImportObj& importObj)
    {
        return GetAddrReqSize(importObj.req);
    }

    static uint32_t PrepareImport(const UbseMemAddrBorrowExportObj& exportObj, UbseMemAddrBorrowImportObj& importObj,
                                  const std::string& exportNodeId, const std::string& importNodeId)
    {
        FillAddrImportObjAfterExportSuccess(exportObj, importObj);
        if (UbseSmbios::GetInstance().IsClosType()) {
            return GetCnaInfoWhenImportClos(exportNodeId, importNodeId, importObj, UINT32_MAX);
        }
        return GetCnaInfoWhenImport(exportNodeId, importNodeId, importObj, true);
    }
};
} // namespace

uint32_t AddrExportExpectSuccessCallback(UbseMemOperationResp& resp, UbseMemAddrBorrowExportObj& exportObj,
                                         UbseMemAddrBorrowImportObj& importObj)
{
    return LocalMasterCompleteBorrowExport<LocalMasterAddrBorrowOps>(exportObj, importObj, resp);
}

uint32_t AddrExportExpectDestroyMasterCallback(UbseMemAddrBorrowExportObj& exportObj, UbseMemOperationResp& resp,
                                               const std::string& name)
{
    auto logEvent = [&](LocalMasterExportDestroyEvent event) {
        switch (event) {
            case LocalMasterExportDestroyEvent::DUPLICATE:
                UBSE_LOG_INFO << "No need to callback for export destroyed, name=" << name
                              << ", requestId=" << exportObj.req.requestId;
                break;
            case LocalMasterExportDestroyEvent::FAILED:
                break;
            case LocalMasterExportDestroyEvent::SUCCEEDED:
                UBSE_LOG_INFO << "[MMC] return success , requestId=" << exportObj.returnReq.requestId;
                break;
        }
    };
    return LocalMasterCompleteExportDestroy(
        exportObj, exportObj.req.exportNodeId, resp, AddrExportUpdateState, EraseAddrExport, logEvent,
        [&](const std::string& requestNodeId) {
            auto ret = BuildOperationRespWhenFail(resp, name, requestNodeId, "Failed to unexport.",
                                                  UBSE_ERR_UNIMPORT_SUCCESS, MemOperationType::ADDR_RETURN);
            if (ret != UBSE_OK) {
                BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, name, MemType::ADDR, 0,
                                    exportObj.req.exportNodeId, requestNodeId, requestNodeId});
            }
            return ret;
        },
        [&](const std::string& requestNodeId) {
            auto ret = BuildOperationRespWhenSuccess(resp, UBSE_OK, MemOperationType::ADDR_RETURN);
            if (ret != UBSE_OK) {
                BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, name, MemType::ADDR, 0,
                                    exportObj.req.exportNodeId, requestNodeId, requestNodeId});
            }
            return ret;
        });
}

static uint32_t DispatchAddrExportMasterCallback(const std::string&, UbseMemAddrBorrowExportObj& exportObj,
                                                 const std::string& importNodeId, const std::string& name)
{
    // ObjCallBackContext holds the resource lock while dispatching master callbacks.
    UBSE_LOG_INFO << "Addr export master callback, name=" << name << ", state=" << exportObj.status.state
                  << ", importNodeId=" << importNodeId;
    UbseMemOperationResp resp{.name = exportObj.req.name, .requestNodeId = exportObj.req.requestNodeId};
    // 归还逻辑
    if (exportObj.status.expectState == UBSE_MEM_EXPORT_DESTROYED) {
        return AddrExportExpectDestroyMasterCallback(exportObj, resp, name);
    }
    auto importObjPtr =
        UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().GetResource(importNodeId, name);
    if (!importObjPtr) {
        if (exportObj.status.expectState == UBSE_MEM_EXPORT_SUCCESS) {
            return LocalMasterRollbackOrphanExport(exportObj, exportObj.req.exportNodeId);
        }
        UBSE_LOG_ERROR << "Failed to find import obj, name=" << name;
        return UBSE_ERROR;
    }
    auto importObj = *importObjPtr;
    if (exportObj.status.expectState == UBSE_MEM_EXPORT_SUCCESS) {
        return AddrExportExpectSuccessCallback(resp, exportObj, importObj);
    }
    return UBSE_OK;
}

uint32_t UbseMemAddrBorrowExportObjCallback(const UbseMemAddrBorrowExportObj& exportObj)
{
    return ObjCallBack(exportObj);
}

uint32_t DealSendAddrUnExportObjFailed(UbseMemOperationResp& resp, const std::string& name,
                                       UbseMemAddrBorrowExportObj& exportObj)
{
    resp.name = name;
    UbseMemReturnReq req = exportObj.returnReq;
    resp.requestNodeId = req.requestNodeId;
    AddrExportUpdateState(exportObj, UBSE_MEM_EXPORT_SUCCESS);
    return BuildOperationRespWhenFail(resp, name, resp.requestNodeId, "Failed to send unExport.",
                                      UBSE_ERR_UNIMPORT_SUCCESS, MemOperationType::ADDR_RETURN);
}
uint32_t AddrRollbackAfterImportFailed(UbseMemOperationResp& resp, UbseMemAddrBorrowImportObj& importObj,
                                       const std::string& name, const std::string& importNodeId,
                                       const std::string& exportNodeId)
{
    UBSE_LOG_INFO << "[MMC] import failed, start rollback";
    auto exportKey = GenerateExportObjKey(name, importNodeId);
    EraseAddrImport(importObj);
    LocalMasterRollbackExportAfterImportFailure<UbseMemAddrBorrowExportObj>(
        exportNodeId, exportKey, [](auto&) {},
        [](const auto& nodeId, const auto& obj) { return SendAddrExportObj(obj, true, nodeId); },
        [&](auto& exportObj) {
            UBSE_LOG_ERROR << "Failed to send rollback addr export, requestId=" << importObj.req.requestId;
            AddrExportUpdateState(exportObj, UBSE_MEM_EXPORT_SUCCESS);
        });
    return BuildOperationRespWhenFail(resp, name, importObj.req.requestNodeId, "Failed to import.", importObj.errorCode,
                                      MemOperationType::ADDR_BORROW);
}

uint32_t AddrImportExpectSuccessMasterCallBack(UbseMemOperationResp& resp, const std::string& exportNodeId,
                                               const std::string& name, const std::string& importNodeId,
                                               UbseMemAddrBorrowImportObj& importObj)
{
    auto invalidResult = [&] {
        return BuildOperationRespWhenFail(resp, name, importObj.req.requestNodeId, "Invalid addr import result.",
                                          UBSE_ERR_INTERNAL, MemOperationType::ADDR_BORROW);
    };
    if (importObj.status.state == UBSE_MEM_IMPORT_SUCCESS && importObj.status.importResults.empty()) {
        return invalidResult();
    }
    if (!LocalMasterAcceptAgentReport<AgentReport::CREATED>(importObj)) {
        UBSE_LOG_INFO << "No need to callback for export created, name=" << name
                      << ", requestId=" << importObj.req.requestId;
        return UBSE_OK;
    }
    if (importObj.status.state == UBSE_MEM_IMPORT_SUCCESS) { // 导入成功
        UBSE_LOG_INFO << "[MMC] addr import successful" << importObj.status.state
                      << ", requestId=" << importObj.req.requestId;
        return LocalMasterCompleteImportSuccess<true>(
            importObj, [&] { return FillImportResponse(resp, importObj); }, AddrImportUpdateState,
            [&] { return BuildOperationRespWhenSuccess(resp, UBSE_OK, MemOperationType::ADDR_BORROW); }, invalidResult,
            [&](uint32_t) {
                BorrowFailedAdvice({MemFault::BORROW_MASTER_TO_REQ_SEND_FAILED, name, MemType::ADDR,
                                    GetAddrReqSize(importObj.req), exportNodeId, importNodeId,
                                    importObj.req.requestNodeId});
            });
    }
    UBSE_LOG_INFO << "[MMC] import failed, start rollback, requestId=" << importObj.req.requestId;
    // 导入失败 开始回滚
    return AddrRollbackAfterImportFailed(resp, importObj, name, importNodeId, exportNodeId);
}

uint32_t AddrImportExpectDestroyedMasterCallBack(UbseMemOperationResp& resp, const std::string& exportKey,
                                                 const std::string& exportNodeId, const std::string& name,
                                                 UbseMemAddrBorrowImportObj& importObj)
{
    auto req = importObj.returnReq;
    if (!LocalMasterAcceptAgentReport<AgentReport::DESTROYED>(importObj)) {
        UBSE_LOG_INFO << "No need to callback for export destroyed, name=" << name
                      << ", requestId=" << importObj.req.requestId;
        return UBSE_OK;
    }
    if (importObj.status.state == UBSE_MEM_IMPORT_DESTROYED) {
        EraseAddrImport(importObj);
        SchedulerImpl::GetInstance().MemoryObjChangeHandler(importObj);
        if (auto waitResult = WaitInitLedgerSuccess(exportNodeId); waitResult != UBSE_OK) {
            BorrowFailedAdvice({MemFault::RETURN_EXPORT_IN_MAINTENANCE, name, MemType::ADDR, 0, exportNodeId,
                                req.requestNodeId, req.requestNodeId});
            return BuildOperationRespWhenFail(resp, name, req.requestNodeId, "exportNode is not working.",
                                              UBSE_ERR_UNIMPORT_SUCCESS, MemOperationType::ADDR_RETURN);
        }
        auto result = LocalMasterSendExportDestroyAfterImport<UbseMemAddrBorrowExportObj>(
            exportNodeId, exportKey, req, [](auto&) {},
            [](const auto& nodeId, const auto& obj) { return SendAddrExportObj(obj, true, nodeId); },
            [&](auto& exportObj) {
                UBSE_LOG_ERROR << "Failed to send addr export, name=" << name;
                BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_EX_SEND_FAILED, name, MemType::ADDR, 0, exportNodeId,
                                    req.requestNodeId, req.requestNodeId});
                return DealSendAddrUnExportObjFailed(resp, name, exportObj);
            });
        if (result) {
            return *result;
        }
        UBSE_LOG_INFO << "Success to delete single export, requestId=" << importObj.returnReq.requestId;
        resp.requestNodeId = req.requestNodeId;
        auto ret = BuildOperationRespWhenSuccess(resp, UBSE_OK, MemOperationType::ADDR_RETURN);
        if (ret != UBSE_OK) {
            BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, name, MemType::ADDR, 0, exportNodeId,
                                req.requestNodeId, req.requestNodeId});
        }
        return ret;
    }
    AddrImportUpdateState(importObj, UBSE_MEM_IMPORT_SUCCESS);
    return BuildOperationRespWhenFail(resp, name, req.requestNodeId, "Failed to unimport", importObj.errorCode,
                                      MemOperationType::ADDR_RETURN);
}

static uint32_t DispatchAddrImportMasterCallback(UbseMemAddrBorrowImportObj& importObj, const std::string& name)
{
    // ObjCallBackContext holds the resource lock while dispatching master callbacks.
    UbseMemOperationResp resp{.name = importObj.req.name, .requestNodeId = importObj.req.requestNodeId};
    UBSE_LOG_INFO << "Addr import master callback name=" << name << ", state=" << importObj.status.state;
    auto exportKey = GenerateExportObjKey(name, importObj.req.importNodeId);
    auto importNodeId = importObj.req.importNodeId;
    auto exportNodeId = importObj.req.exportNodeId;
    if (importObj.status.expectState == UBSE_MEM_IMPORT_SUCCESS) {
        return AddrImportExpectSuccessMasterCallBack(resp, exportNodeId, name, importNodeId, importObj);
    }
    // 归还成功
    if (importObj.status.expectState == UBSE_MEM_IMPORT_DESTROYED) {
        return AddrImportExpectDestroyedMasterCallBack(resp, exportKey, exportNodeId, name, importObj);
    }
    return UBSE_OK;
}

uint32_t UbseMemAddrBorrowImportObjCallback(const UbseMemAddrBorrowImportObj& importObj)
{
    return ObjCallBack(importObj);
}

uint32_t DealSendAddrUnImportObjFailed(UbseMemAddrBorrowImportObj& importObj, const UbseMemReturnReq& req,
                                       UbseMemOperationResp& resp, const std::string& name)
{
    return LocalMasterRestoreReturnAfterSendFailure(
        importObj, req, resp, name, UBSE_MEM_IMPORT_SUCCESS, AddrImportUpdateState, "Failed to send importObj.",
        UBSE_MEMCONTROLLER_ERROR_UNIMPORT_FAILED, MemOperationType::ADDR_RETURN);
}

uint32_t HandlerDestroyExport(UbseMemAddrBorrowExportObj& exportObj, const UbseMemReturnReq& req,
                              UbseMemOperationResp& resp)
{
    return LocalMasterStartSingleExportReturn<ExportInfoCheck::BEFORE_STATE, true>(
        req, exportObj, AddrExportUpdateState,
        [](const auto& nodeId, const auto& obj) { return SendAddrExportObj(obj, true, nodeId); },
        [&] {
            return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "resource not found.",
                                              UBSE_ERR_NOT_EXIST, MemOperationType::ADDR_RETURN);
        },
        [&](const std::string& exportNodeId) {
            BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_EX_SEND_FAILED, req.name, MemType::ADDR, 0, exportNodeId,
                                req.importNodeId, req.requestNodeId});
            return DealSendAddrUnExportObjFailed(resp, req.name, exportObj);
        },
        [&] {
            return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "exportNumaInfos is empty.",
                                              UBSE_ERR_INTERNAL, MemOperationType::ADDR_RETURN);
        });
}

uint32_t AddrReturnExistImport(UbseMemAddrBorrowImportObj& importObj, UbseMemAddrBorrowExportObj& exportObj,
                               bool hasExport, const UbseMemReturnReq& req, UbseMemOperationResp& resp)
{
    auto name = req.name;
    auto requestNodeId = req.requestNodeId;
    // 有导入
    if (importObj.status.state == UBSE_MEM_EXPORT_DESTROYED) {
        BorrowFailedAdvice(
            {MemFault::RETURN_NAME_NOT_EXIST, name, MemType::ADDR, 0, "", req.importNodeId, requestNodeId});
        return BuildOperationRespWhenFail(resp, name, requestNodeId, "Resource not create.", UBSE_ERR_NOT_EXIST,
                                          MemOperationType::ADDR_RETURN);
    }
    if (importObj.status.state == UBSE_MEM_IMPORT_DESTROYED) {
        if (!hasExport || exportObj.status.state == UBSE_MEM_EXPORT_DESTROYED) {
            BorrowFailedAdvice(
                {MemFault::RETURN_NAME_NOT_EXIST, name, MemType::ADDR, 0, "", req.importNodeId, requestNodeId});
            return BuildOperationRespWhenFail(resp, name, requestNodeId, "Single import has destroyed.",
                                              UBSE_ERR_NOT_EXIST, MemOperationType::ADDR_RETURN);
        }
        return HandlerDestroyExport(exportObj, req, resp);
    }
    return LocalMasterSendUnimport<false>(
        importObj, req, AddrImportUpdateState,
        [](const auto& obj) { return SendAddrImportObj(obj, true, obj.req.importNodeId); },
        [&] {
            BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_IM_SEND_FAILED, name, MemType::ADDR, 0,
                                exportObj.algoResult.exportNumaInfos[0].nodeId, requestNodeId, requestNodeId});
            return DealSendAddrUnImportObjFailed(importObj, req, resp, name);
        });
}

bool CheckReturnNodeValid(std::string importNodeId, std::string exportNodeId, std::string realRequestNodeId)
{
    if (realRequestNodeId.empty()) {
        return false;
    }
    return (importNodeId == realRequestNodeId) || (exportNodeId == realRequestNodeId);
}

uint32_t UbseMemAddrReturn(const UbseMemReturnReq& req, UbseMemOperationResp& resp,
                           const std::string& realRequestNodeId)
{
    UBSE_LOG_INFO << "[MMC] Addr return begins, name=" << req.name << ", requestNodeId=" << req.requestNodeId
                  << ", importNodeId=" << req.importNodeId << ", realRequestNodeId=" << realRequestNodeId
                  << ", requestId=" << req.requestId;
    if (!IsMemBorrowFeatureSupported()) {
        BorrowFailedAdvice(
            {MemFault::RETURN_CHIP_NOT_SUPPORTED, req.name, MemType::ADDR, 0, "", req.importNodeId, req.requestNodeId});
        return BuildMemFeatureNotSupportedResp(resp, req.name, req.requestNodeId, MemOperationType::ADDR_RETURN);
    }
    auto exportKey = GenerateExportObjKey(req.name, req.importNodeId);
    auto lock = LoggingLockGuard(exportKey);
    UbseMemAddrBorrowImportObj importObj{};
    UbseMemAddrBorrowExportObj exportObj{};
    UbseMemBorrowStatus status{};
    auto loadResult = LocalMasterLoadReturnObjects<false>(
        req, status, importObj, exportObj, [](uint32_t ret) { return ret; },
        [&] {
            BorrowFailedAdvice({MemFault::RETURN_NAME_NOT_EXIST, req.name, MemType::ADDR, 0, "", req.requestNodeId,
                                req.requestNodeId});
            BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Memory does not exist", UBSE_ERR_NOT_EXIST,
                                       MemOperationType::ADDR_RETURN);
            return UBSE_ERR_NOT_EXIST;
        },
        [&](uint32_t ret) {
            UBSE_LOG_INFO << "resource is being borrowed or returned, name=" << req.name
                          << ", requestId=" << req.requestId;
            BorrowFailedAdvice(
                {MemFault::RETURN_REQ_CONFLICT, req.name, MemType::ADDR, 0, "", req.importNodeId, req.requestNodeId});
            BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "resource being borrowed or returned", ret,
                                       MemOperationType::ADDR_RETURN);
            return ret;
        });
    if (loadResult != UBSE_OK) {
        return loadResult;
    }
    exportObj.returnReq = req;
    importObj.returnReq = req;
    auto importNodeId = status.hasExport ? exportObj.req.importNodeId : importObj.req.importNodeId;
    auto exportNodeId = status.hasExport ? exportObj.req.exportNodeId : importObj.req.exportNodeId;
    if (!CheckReturnNodeValid(importNodeId, exportNodeId, realRequestNodeId)) {
        UBSE_LOG_ERROR << "[MMC] Addr return auth failed, name=" << req.name << ", importNodeId=" << importNodeId
                       << ", exportNodeId=" << exportNodeId << ", realRequestNodeId=" << realRequestNodeId;
        return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Error auth", UBSE_ERR_AUTH_FAILED,
                                          MemOperationType::ADDR_RETURN);
    }
    if (!status.hasImport) {
        return HandlerDestroyExport(exportObj, req, resp);
    }
    return AddrReturnExistImport(importObj, exportObj, status.hasExport, req, resp);
}

UbseResult CheckAddrResourceState(const std::string& name, const std::string& importNodeId)
{
    return CheckResourceState<UbseMemAddrBorrowImportObj, UbseMemAddrBorrowExportObj>(name, importNodeId);
}

namespace {
template <class Obj>
struct AddrResourceOps;

template <>
struct AddrResourceOps<UbseMemAddrBorrowImportObj> {
    static constexpr UbseMemState DESTROYED_STATE = UBSE_MEM_IMPORT_DESTROYED;
    static constexpr const char* OBJ_NAME = "addr import";

    static void Erase(const UbseMemAddrBorrowImportObj& obj)
    {
        EraseAddrImport(obj);
    }
    static void UpdateState(UbseMemAddrBorrowImportObj& obj, UbseMemState state)
    {
        AddrImportUpdateState(obj, state);
    }
    static void LogAdd(const UbseMemAddrBorrowImportObj& obj)
    {
        UBSE_LOG_INFO << "Add " << OBJ_NAME << ", name=" << obj.req.name << ", importNodeId=" << obj.req.importNodeId;
    }
    static uint32_t NotifyChange(UbseMemAddrBorrowImportObj& obj)
    {
        return SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj);
    }
};

template <>
struct AddrResourceOps<UbseMemAddrBorrowExportObj> {
    static constexpr UbseMemState DESTROYED_STATE = UBSE_MEM_EXPORT_DESTROYED;
    static constexpr UbseMemState DESTROYING_STATE = UBSE_MEM_EXPORT_DESTROYING;
    static constexpr const char* OBJ_NAME = "addr export";

    static void Erase(const UbseMemAddrBorrowExportObj& obj)
    {
        EraseAddrExport(obj);
    }
    static void UpdateState(UbseMemAddrBorrowExportObj& obj, UbseMemState state)
    {
        AddrExportUpdateState(obj, state);
    }
    static void LogAdd(const UbseMemAddrBorrowExportObj& obj)
    {
        UBSE_LOG_INFO << "Add " << OBJ_NAME << ", name=" << obj.req.name << ", importNodeId=" << obj.req.importNodeId;
    }
    static uint32_t NotifyChange(UbseMemAddrBorrowExportObj& obj)
    {
        return SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj);
    }
    static void LogDelete(const UbseMemAddrBorrowExportObj& obj)
    {
        UBSE_LOG_INFO << "Force delete, name=" << obj.req.name << ", importNodeId=" << obj.req.importNodeId;
    }
    static uint32_t SendDelete(const UbseMemAddrBorrowExportObj& obj)
    {
        return SendAddrExportObj(obj, true, obj.req.exportNodeId);
    }
};
} // namespace

uint32_t DeleteAddrExport(const UbseMemAddrBorrowExportObj& exportObj)
{
    return DeleteExportObj<UbseMemAddrBorrowExportObj, AddrResourceOps<UbseMemAddrBorrowExportObj>>(exportObj);
}

uint32_t AddAddrImport(const UbseMemAddrBorrowImportObj& importObj)
{
    return AddResourceObj<UbseMemAddrBorrowImportObj, AddrResourceOps<UbseMemAddrBorrowImportObj>>(importObj);
}

uint32_t AddAddrExport(const UbseMemAddrBorrowExportObj& exportObj)
{
    return AddResourceObj<UbseMemAddrBorrowExportObj, AddrResourceOps<UbseMemAddrBorrowExportObj>>(exportObj);
}

// ==================== CLOS 组网适配（全局主摘要账本 + 级联主落全量账） ====================

namespace {
// Pre-borrow state check by (name, importNodeId), same semantics as the non-CLOS local ledger
// (NOT_EXIST means borrowable).
static uint32_t GlobalMasterCheckAddrBorrowState(const std::string& name, const std::string& importNodeId)
{
    return GlobalMasterCheckBorrowState<&UbseGlobalLedgerSummaryStore::GetAddrExportItem,
                                        &UbseGlobalLedgerSummaryStore::GetAddrImportItem>(name, importNodeId);
}

// 借用路径回滚：导入失败/导出发送失败后，通知全局主账本并触发导出卸载
uint32_t GlobalMasterAddrRollbackExport(const UbseMemAddrBorrowImportObj& importObj, const std::string& exportNodeId)
{
    return GlobalMasterRollbackExport<UbseMemAddrBorrowExportObj,
                                      &UbseGlobalLedgerSummaryStore::RemoveNodeAddrImportItem>(
        importObj, exportNodeId, GlobalMasterUpdateSummary<&UbseGlobalLedgerSummaryStore::UpdateNodeAddrExportItem>,
        [&](const auto& exportObj) {
            auto ret = ForwardAddrExportObjToCascade(exportObj);
            if (ret != UBSE_OK) {
                UBSE_LOG_ERROR << "Failed to send rollback export, name=" << importObj.req.name << ", "
                               << FormatRetCode(ret);
            }
            return ret;
        },
        [](auto& failedObj) { SchedulerImpl::GetInstance().MemoryObjChangeHandler(failedObj); });
}

// 借用失败：先响应请求端，再回滚导出（对齐非 CLOS 的 LocalMasterRollbackBorrowAfterExport）
static uint32_t GlobalMasterRespondAndRollbackAddrBorrow(const UbseMemAddrBorrowImportObj& importObj,
                                                         const std::string& exportNodeId)
{
    return GlobalMasterRespondAndRollbackBorrow(importObj, exportNodeId, MemOperationType::ADDR_BORROW,
                                                GlobalMasterAddrRollbackExport);
}
} // namespace

uint32_t UbseMemAddrBorrowClos(const UbseMemAddrBorrowReq& req, UbseMemOperationResp& resp)
{
    UBSE_LOG_INFO << "Clos addr borrow begins, name=" << req.name << ", requestNodeId=" << req.requestNodeId
                  << ", requestId=" << req.requestId << ", exportNodeId=" << req.exportNodeId
                  << ", importNodeId=" << req.importNodeId;
    // Acquire after WaitInitLedgerSuccess and hold through scheduling and summary updates.
    std::optional<LoggingLockGuard> lock;
    auto admission = CheckBorrowAdmission(
        req, resp, MemType::ADDR, MemOperationType::ADDR_BORROW, GetAddrReqSize(req), req.exportNodeId,
        [](const auto&, auto&) { return UBSE_OK; },
        [&lock](const auto& name, const auto& importNodeId) {
            lock.emplace(GenerateExportObjKey(name, importNodeId));
            auto errCode = GlobalMasterCheckAddrBorrowState(name, importNodeId);
            if (errCode != UBSE_ERR_NOT_EXIST) {
                UBSE_LOG_INFO << "[MMC] Clos addr borrow rejected by state check, name=" << name
                              << ", importNodeId=" << importNodeId << ", errCode=" << errCode;
            }
            return errCode;
        });
    if (!admission.ready) {
        return admission.result;
    }
    // 创建父对象并调度（全局主拥有全局拓扑）
    UbseMemAddrBorrowImportObj importObj{};
    importObj.req = req;
    importObj.req.trustRingData.ClearReqSignedDataMemory();
    importObj.status.state = UBSE_MEM_SCHEDULING;
    if (!NodeControllerTryReadLock(req)) {
        BorrowFailedAdvice({MemFault::BORROW_SCHEDULE_FAILED, req.name, MemType::ADDR, GetAddrReqSize(req),
                            req.exportNodeId, req.importNodeId, req.requestNodeId});
        return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "node is online.", UBSE_ERR_INTERNAL,
                                          MemOperationType::ADDR_BORROW);
    }
    auto ret = SchedulerImpl::GetInstance().MemoryObjChangeHandler(importObj);
    NodeControllerReadUnLock(req);
    if (ret != UBSE_OK || importObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_ERROR << "[MMC] Failed to allocate, name=" << importObj.req.name
                       << ", requestNodeId=" << importObj.req.requestNodeId << ", " << FormatRetCode(ret)
                       << ", requestId=" << req.requestId;
        BorrowFailedAdvice({MemFault::BORROW_SCHEDULE_FAILED, req.name, MemType::ADDR, GetAddrReqSize(req),
                            req.exportNodeId, req.importNodeId, req.requestNodeId});
        return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Failed to allocate", UBSE_ERR_ALLOCATE,
                                          MemOperationType::ADDR_BORROW);
    }
    FillImportNumaPortAndChipId(importObj.algoResult.exportNumaInfos[0].nodeId,
                                importObj.algoResult.exportNumaInfos[0].socketId, req.importNodeId,
                                importObj.algoResult.importNumaInfos);
    UbseMemAddrBorrowExportObj exportObj{};
    ConstructBorrowObjs(importObj, exportObj, req);
    auto exportNodeId = req.exportNodeId;
    constexpr GlobalMasterBorrowOps<UbseMemAddrBorrowExportObj> mode{
        &UbseGlobalLedgerSummaryStore::PutNodeAddrExportItem,
        &UbseGlobalLedgerSummaryStore::PutNodeAddrImportItem,
        &UbseGlobalLedgerSummaryStore::RemoveNodeAddrExportItem,
        &UbseGlobalLedgerSummaryStore::RemoveNodeAddrImportItem,
        ForwardAddrExportObjToCascade,
        MemType::ADDR,
        MemOperationType::ADDR_BORROW};
    return GlobalMasterStartBorrowExport(mode, req, exportNodeId, GetAddrReqSize(req), exportObj, importObj, resp);
}

// ==================== 全局主 ADDR 导出/导入回调 + 级联主落账转发 ====================

namespace {
// 全局主处理导出结果（借用路径）：成功后构造导入对象下发导入级联主
static uint32_t GlobalMasterAddrExportSuccessHandle(const UbseMemAddrBorrowExportObj& exportObj,
                                                    const std::string& exportNodeId)
{
    auto updateExport = [](auto& store, const auto& obj, const auto& nodeId) {
        store.UpdateNodeAddrExportSuccess(nodeId, obj.req.name, obj.req.importNodeId,
                                          ClosMemIdsOf(obj.status.exportObmmInfo));
    };
    auto prepareImport = [](const auto& obj, auto& importObj, const auto& nodeId, const auto&) {
        FillAddrImportObjAfterExportSuccess(obj, importObj);
        auto ret = GetCnaInfoWhenImportClos(nodeId, obj.req.importNodeId, importObj, UINT32_MAX);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to get cna info when import, " << FormatRetCode(ret)
                           << ", requestId=" << obj.req.requestId;
        }
        return ret;
    };
    auto forwardImport = [&](const auto& importObj) {
        auto ret = ForwardAddrImportObjToCascade(importObj);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to send import to cascade master, name=" << exportObj.req.name
                           << ", requestId=" << exportObj.req.requestId;
        }
        return ret;
    };
    return GlobalMasterStartImportAfterExport<UbseMemAddrBorrowImportObj>(
        exportObj, exportNodeId, MemType::ADDR, GetAddrReqSize(exportObj.req), MemFault::BORROW_FAULT_INTERNAL,
        updateExport, prepareImport, GlobalMasterUpdateSummary<&UbseGlobalLedgerSummaryStore::UpdateNodeAddrImportItem>,
        forwardImport, GlobalMasterRespondAndRollbackAddrBorrow, &UbseGlobalLedgerSummaryStore::GetAddrImportItem,
        GlobalMasterAddrRollbackExport);
}

// 全局主处理导出卸载结果（归还/回滚路径）
static uint32_t GlobalMasterAddrExportDestroyHandle(const UbseMemAddrBorrowExportObj& exportObj,
                                                    const std::string& exportNodeId)
{
    return GlobalMasterHandleExportDestroy<&UbseGlobalLedgerSummaryStore::RemoveNodeAddrExportItem>(
        exportObj, exportNodeId, MemType::ADDR, MemOperationType::ADDR_RETURN, "Addr",
        GlobalMasterUpdateSummary<&UbseGlobalLedgerSummaryStore::UpdateNodeAddrExportItem>);
}

// 导入卸载完成后，从全量导入对象构造包含完整导出信息的导出卸载对象。
// agent 直接按收到的对象执行导出卸载。
static uint32_t GlobalMasterForwardAddrExportDestroyAfterImport(const UbseMemAddrBorrowImportObj& importObj,
                                                                const std::string& exportNodeId,
                                                                const std::string& importNodeId,
                                                                UbseMemOperationResp& resp)
{
    auto forward = [&](const auto& exportObj) {
        auto ret = ForwardAddrExportObjToCascade(exportObj);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to send unexport to cascade master, name=" << importObj.req.name
                           << ", requestId=" << importObj.returnReq.requestId;
        }
        return ret;
    };
    return GlobalMasterForwardExportDestroyAfterImport<UbseMemAddrBorrowExportObj>(
        importObj, exportNodeId, importNodeId, resp, MemType::ADDR, MemOperationType::ADDR_RETURN,
        "Failed to send unexport.", forward);
}

// 全局主处理导入卸载结果（归还路径）：成功后触发导出卸载
static uint32_t GlobalMasterAddrImportDestroyedHandle(const UbseMemAddrBorrowImportObj& importObj,
                                                      const std::string& importNodeId, const std::string& exportNodeId)
{
    return GlobalMasterHandleImportDestroyed<&UbseGlobalLedgerSummaryStore::GetAddrExportItem,
                                             &UbseGlobalLedgerSummaryStore::RemoveNodeAddrImportItem>(
        importObj, importNodeId, exportNodeId, MemType::ADDR, MemOperationType::ADDR_RETURN, "addr",
        GlobalMasterUpdateSummary<&UbseGlobalLedgerSummaryStore::UpdateNodeAddrImportItem>,
        GlobalMasterForwardAddrExportDestroyAfterImport);
}
} // namespace

uint32_t GlobalMasterHandlerAddrBorrowExportCallback(const UbseMemAddrBorrowExportObj& exportObj)
{
    UBSE_LOG_INFO << "Global master addr export callback, name=" << exportObj.req.name
                  << ", state=" << exportObj.status.state << ", requestId=" << exportObj.req.requestId;
    const auto& exportNodeId = exportObj.req.exportNodeId;
    if (exportNodeId.empty() || exportObj.req.importNodeId.empty()) {
        UBSE_LOG_ERROR << "Empty nodeId in addr export callback, requestId=" << exportObj.req.requestId;
        return UBSE_ERR_INVALID_ARG;
    }
    return GlobalMasterDispatchCallback<UbseMemAddrBorrowExportObj, &UbseGlobalLedgerSummaryStore::GetAddrExportItem>(
        exportObj, [&] { return GlobalMasterAddrExportDestroyHandle(exportObj, exportNodeId); },
        [&] { return GlobalMasterAddrExportSuccessHandle(exportObj, exportNodeId); },
        [&] {
            return GlobalMasterHandleExportFailure<&UbseGlobalLedgerSummaryStore::RemoveNodeAddrExportItem,
                                                   &UbseGlobalLedgerSummaryStore::RemoveNodeAddrImportItem>(
                exportObj, exportNodeId, MemOperationType::ADDR_BORROW,
                [](auto& failedObj) { SchedulerImpl::GetInstance().MemoryObjChangeHandler(failedObj); });
        });
}

uint32_t GlobalMasterHandlerAddrBorrowImportCallback(const UbseMemAddrBorrowImportObj& importObj)
{
    UBSE_LOG_INFO << "Global master addr import callback, name=" << importObj.req.name
                  << ", state=" << importObj.status.state << ", requestId=" << importObj.req.requestId;
    const auto& importNodeId = importObj.req.importNodeId;
    const auto& exportNodeId = importObj.req.exportNodeId;
    if (exportNodeId.empty() || importNodeId.empty()) {
        UBSE_LOG_ERROR << "Empty nodeId in addr import callback, requestId=" << importObj.req.requestId;
        return UBSE_ERR_INVALID_ARG;
    }
    return GlobalMasterDispatchCallback<UbseMemAddrBorrowImportObj, &UbseGlobalLedgerSummaryStore::GetAddrImportItem>(
        importObj, [&] { return GlobalMasterAddrImportDestroyedHandle(importObj, importNodeId, exportNodeId); },
        [&] {
            return GlobalMasterCompleteImportSuccess(
                importObj, importNodeId, exportNodeId, MemType::ADDR, GetAddrReqSize(importObj.req),
                [](auto& resp, const auto& obj) -> ClosImportSuccessPreparation {
                    if (!FillImportResponse(resp, obj)) {
                        return {false, BuildOperationRespWhenFail(resp, obj.req.name, obj.req.requestNodeId,
                                                                  "Invalid addr import result.", UBSE_ERR_INTERNAL,
                                                                  MemOperationType::ADDR_BORROW)};
                    }
                    UBSE_LOG_INFO << "Addr import is successful, name=" << obj.req.name
                                  << ", requestId=" << obj.req.requestId;
                    return {true, UBSE_OK};
                },
                [](auto& store, const auto& obj, const auto& nodeId) {
                    store.UpdateNodeAddrImportSuccess(nodeId, obj.req.name, nodeId, obj.status.importResults[0].numaId,
                                                      ClosMemIdsOf(obj.status.importResults));
                },
                [](auto& resp) { return BuildOperationRespWhenSuccess(resp, UBSE_OK, MemOperationType::ADDR_BORROW); });
        },
        [&] {
            return GlobalMasterHandleImportFailure(importObj, exportNodeId, MemOperationType::ADDR_BORROW,
                                                   GlobalMasterAddrRollbackExport);
        });
}

// ==================== 级联主处理全局主下发的 ADDR 对象 / 回告转发 ====================

uint32_t CascadeMasterHandlerGlobalAddrExportObj(const UbseMemAddrBorrowExportObj& exportObj)
{
    return CascadeMasterHandlerGlobalObj<UbseMemAddrBorrowExportObj, ForwardAddrExportCallbackToGlobal>(exportObj);
}

uint32_t CascadeMasterHandlerGlobalAddrImportObj(const UbseMemAddrBorrowImportObj& importObj)
{
    return CascadeMasterHandlerGlobalObj<UbseMemAddrBorrowImportObj, ForwardAddrImportCallbackToGlobal>(importObj);
}

uint32_t CascadeMasterForwardAddrExportCallback(const UbseMemAddrBorrowExportObj& exportObj)
{
    UBSE_LOG_INFO << "Cascade master forward addr export callback to global, name=" << exportObj.req.name
                  << ", state=" << exportObj.status.state << ", requestId=" << exportObj.req.requestId;
    return CascadeMasterForwardCallback<UbseMemAddrBorrowExportObj, ForwardAddrExportCallbackToGlobal>(exportObj);
}

uint32_t CascadeMasterForwardAddrImportCallback(const UbseMemAddrBorrowImportObj& importObj)
{
    UBSE_LOG_INFO << "Cascade master forward addr import callback to global, name=" << importObj.req.name
                  << ", state=" << importObj.status.state << ", requestId=" << importObj.req.requestId;
    return CascadeMasterForwardCallback<UbseMemAddrBorrowImportObj, ForwardAddrImportCallbackToGlobal>(importObj);
}

// ==================== 全局主 ADDR 归还 ====================

// 从导入级联主拉取全量导入对象：级联主持有全量副本，最小对象缺 exportNumaInfos 会被接收侧校验拒绝
static uint32_t GlobalMasterQueryAddrReturnFullImport(const UbseMemReturnReq& req, const std::string& importNodeId,
                                                      UbseMemAddrBorrowImportObj& fullImportObj,
                                                      UbseMemOperationResp& resp)
{
    return GlobalMasterQueryReturnFullObjOrRespond<false>(req, importNodeId, fullImportObj, resp,
                                                          MemOperationType::ADDR_RETURN, QueryAddrImport) ?
               UBSE_OK :
               UBSE_ERR_NOT_EXIST;
}

// 从导出级联主拉取全量导出对象：摘要缺 importNumaInfos，无法直接构造卸载载荷
static bool GlobalMasterQueryAddrReturnFullExport(const UbseMemReturnReq& req, const std::string& exportNodeId,
                                                  UbseMemAddrBorrowExportObj& fullExportObj, UbseMemOperationResp& resp)
{
    return GlobalMasterQueryReturnFullObjOrRespond<true>(req, exportNodeId, fullExportObj, resp,
                                                         MemOperationType::ADDR_RETURN, QueryAddrExport);
}

// 有导入账本：先卸载导入，由导入卸载回调再触发导出卸载
static uint32_t GlobalMasterStartAddrReturnExistImport(const UbseMemReturnReq& req,
                                                       const GlobalMasterReturnContext& ctx, UbseMemOperationResp& resp)
{
    return GlobalMasterStartReturnExistImport<UbseMemAddrBorrowImportObj>(
        req, ctx, resp, MemType::ADDR, MemOperationType::ADDR_RETURN, GlobalMasterQueryAddrReturnFullImport,
        ForwardAddrImportObjToCascade);
}

// 只有导出账本：直接下发导出卸载
static uint32_t GlobalMasterStartAddrReturnSingleExport(const UbseMemReturnReq& req,
                                                        const GlobalMasterReturnContext& ctx,
                                                        UbseMemOperationResp& resp)
{
    return GlobalMasterStartReturnSingleExport<UbseMemAddrBorrowExportObj>(
        req, ctx, resp, MemType::ADDR, MemOperationType::ADDR_RETURN, req.importNodeId,
        GlobalMasterQueryAddrReturnFullExport, ForwardAddrExportObjToCascade);
}

uint32_t UbseMemAddrReturnClos(const UbseMemReturnReq& req, UbseMemOperationResp& resp,
                               const std::string& realRequestNodeId)
{
    UBSE_LOG_INFO << "Start to clos addr return, name=" << req.name << ", requestNodeId=" << req.requestNodeId
                  << ", requestId=" << req.requestId << ", realRequestNodeId=" << realRequestNodeId;
    auto lock = LoggingLockGuard(GenerateExportObjKey(req.name, req.importNodeId));
    GlobalMasterReturnContext ctx{};
    auto admission = GlobalMasterCheckReturnAdmissionWithAuth(
        req, ctx, resp, MemType::ADDR, MemOperationType::ADDR_RETURN, &UbseGlobalLedgerSummaryStore::GetAddrExportItem,
        &UbseGlobalLedgerSummaryStore::GetAddrImportItem,
        [&](const UbseUdsInfo&, const GlobalMasterReturnContext& returnCtx) {
            return CheckReturnNodeValid(returnCtx.importNodeId, returnCtx.exportNodeId, realRequestNodeId);
        },
        [&](const UbseUdsInfo&) {
            UBSE_LOG_ERROR << "Addr return denied, name=" << req.name << ", realRequestNodeId=" << realRequestNodeId
                           << ", importNodeId=" << ctx.importNodeId << ", exportNodeId=" << ctx.exportNodeId;
        });
    if (!admission.ready) {
        return admission.result;
    }
    if (!ctx.hasImport) {
        return GlobalMasterStartAddrReturnSingleExport(req, ctx, resp);
    }
    return GlobalMasterStartAddrReturnExistImport(req, ctx, resp);
}
} // namespace ubse::mem::controller

namespace ubse::mem::traits {
common::def::UbseResult CallbackPolicy<UbseMemAddrBorrowImportObj>::MasterCallback(UbseMemAddrBorrowImportObj& obj,
                                                                                   const std::string&)
{
    return controller::DispatchAddrImportMasterCallback(obj, obj.req.name);
}

common::def::UbseResult CallbackPolicy<UbseMemAddrBorrowExportObj>::MasterCallback(UbseMemAddrBorrowExportObj& obj,
                                                                                   const std::string& execNodeId)
{
    return controller::DispatchAddrExportMasterCallback(execNodeId, obj, obj.req.importNodeId, obj.req.name);
}

} // namespace ubse::mem::traits
