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
#include "ubse_mem_controller_fd_api.h"

#include <optional>

#include "ubse_com_module.h"
#include "ubse_com_op_code.h"
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_logger_audit.h"
#include "ubse_mem_advice.h"
#include "ubse_mem_clos_borrow_flow.h"
#include "ubse_mem_common_utils.h"
#include "ubse_mem_configuration.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_debt_ledger.h"
#include "ubse_mem_fd_forward.h"
#include "ubse_mem_global_ledger_summary_store.h"
#include "ubse_mem_scheduler_impl.h"
#include "ubse_mem_util.h"
#include "ubse_node_controller_util.h"
#include "ubse_smbios.h"
#include "../logging_lock_guard.h"
#include "../message/ubse_mem_operation_resp_simpo.h"
#include "../message/ubse_mem_simpo_types.h"
#include "../ubse_mem_account.h"
#include "../ubse_mem_controller_api.h"
#include "../ubse_mem_controller_ledger.h"
#include "../ubse_mem_controller_msg.h"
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

// MODULE_LOG_NAME 由本文件定义（框架头文件均为纯声明，不提供模块名）
namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");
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
using namespace ubse::mem::util;
using namespace ubse::mem::controller::debt;
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::adapter_plugins::smbios;

void ConstructFdObjs(UbseMemFdBorrowImportObj& importObj, UbseMemFdBorrowExportObj& exportObj,
                     const UbseMemFdBorrowReq& req)
{
    ConstructBorrowObjs(importObj, exportObj, req);
}

UbseResult DoSendFdExportObj(const UbseMemFdBorrowReq& req, UbseMemOperationResp& resp,
                             UbseMemFdBorrowImportObj importObj)
{
    UbseMemFdBorrowExportObj exportObj{};
    ConstructFdObjs(importObj, exportObj, req);
    auto exportObjKey = GenerateExportObjKey(req.name, req.importNodeId);
    auto exportNodeId = exportObj.algoResult.exportNumaInfos[0].nodeId;
    // 放入导出对象、导入对象
    UBSE_LOG_INFO << "FdExportObj and importObj stored, name=" << req.name << ", requestNodeId=" << req.requestNodeId
                  << ", requestId=" << req.requestId;

    auto onSendFailure = [&](UbseResult ret, const std::string& nodeId) {
        BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Failed to Send export, export node is " + nodeId,
                                   UBSE_ERR_INTERNAL, MemOperationType::FD_BORROW);
        return ret;
    };
    return LocalMasterStartBorrowExport(
        importObj, exportObj, exportNodeId, exportObjKey, MemType::FD, req.size,
        [](const std::string& nodeId, const auto& obj) { return SendObj<UbseMemFdBorrowExportObj>(nodeId, obj, true); },
        onSendFailure);
}

static uint32_t AllocateFdImportWithRetry(UbseMemFdBorrowImportObj& importObj, const std::string& importNodeId)
{
    return AllocateWithRetry([&] {
        UbseNodeControllerLockMgr::ReadLock(importNodeId);
        auto ret = SchedulerImpl::GetInstance().MemoryObjChangeHandler(importObj);
        UbseNodeControllerLockMgr::ReadUnLock(importNodeId);
        return ret;
    });
}

static void LogFdScheduleFailure(const UbseMemFdBorrowImportObj& obj, UbseResult ret)
{
    UBSE_LOG_ERROR << "[MMC] Failed to allocate, name=" << obj.req.name << ", requestNodeId=" << obj.req.requestNodeId
                   << ", " << FormatRetCode(ret) << ", requestId=" << obj.req.requestId;
}

uint32_t UbseMemFdBorrow(const UbseMemFdBorrowReq& req, UbseMemOperationResp& resp)
{
    UBSE_LOG_INFO << "Fd borrow begins, name=" << req.name << ", requestNodeId=" << req.requestNodeId
                  << ", requestId=" << req.requestId;
    auto lock = LoggingLockGuard(GenerateExportObjKey(req.name, req.importNodeId));
    auto admission = CheckBorrowAdmission<false>(
        req, resp, MemType::FD, MemOperationType::FD_BORROW, req.size, "", [](const auto&, auto&) { return UBSE_OK; },
        CheckFdResourceState);
    if (!admission.ready) {
        return admission.result;
    }
    // 创建父对象
    UbseMemFdBorrowImportObj importObj{};
    auto schedule = ScheduleBorrowImport(
        req, importObj, resp, MemType::FD, MemOperationType::FD_BORROW, req.size, "",
        [&](auto& obj) { return AllocateFdImportWithRetry(obj, req.importNodeId); }, LogFdScheduleFailure);
    if (!schedule.ready) {
        return schedule.result;
    }
    FillImportNumaPortAndChipId(importObj.algoResult.exportNumaInfos[0].nodeId,
                                importObj.algoResult.exportNumaInfos[0].socketId, req.importNodeId,
                                importObj.algoResult.importNumaInfos);
    // 下发对象执行
    return DoSendFdExportObj(req, resp, importObj);
}

bool FindFdBorrowObjByName(const UbseMemFdPermissionReq& req, UbseMemFdBorrowImportObj& importObj)
{
    auto importObjPtr = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowImportObj>().GetResource(
        req.requestNodeId, req.name);
    if (!importObjPtr) {
        return false;
    }
    if (importObjPtr->status.state != UBSE_MEM_IMPORT_SUCCESS) {
        return false;
    }
    importObj = *importObjPtr;
    return true;
}

UbseResult SendFdImportObjForPermission(const std::string& nodeId, const UbseMemFdBorrowImportObj& importObj)
{
    auto comModule = UbseContext::GetInstance().GetModule<UbseComModule>();
    if (comModule == nullptr) {
        UBSE_LOG_ERROR << "Failed to get comModule, requestId=" << importObj.req.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    SendParam sendParam(
        nodeId, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP),
        static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_FD_BORROW_IMPORT_OBJ_FOR_PERMISSION_CALLBACK));
    UbseMemFdBorrowImportobjSimpoPtr ptr = new (std::nothrow)
        ubse::simpo::util::UbseAutoSimpo<UbseMemFdBorrowImportObj>();
    if (ptr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr, requestId=" << importObj.req.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    ptr->SetUbseMesgInfo(importObj);
    UbseMemOperationRespSimpoPtr ubseResponsePtr = new (std::nothrow) UbseMemOperationRespSimpo();
    if (ubseResponsePtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr, requestId=" << importObj.req.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    // 主节点向从借用侧发送
    UbseResult ret = UBSE_OK;
    for (int i = 0; i < SEND_RETRY_TIMES; i++) {
        ret = comModule->RpcSend(sendParam, ptr, ubseResponsePtr);
        if (ret == UBSE_OK) {
            auto resp = ubseResponsePtr->GetUbseMemOperationResp();
            if (resp.errorCode != UBSE_OK) {
                UBSE_LOG_ERROR << "Failed to importObj for permission, name=" << importObj.req.name
                               << ", requestId=" << importObj.req.requestId;
                return UBSE_ERROR;
            }
            UBSE_LOG_INFO << "Success to importObj for permission, name=" << importObj.req.name
                          << ", requestId=" << importObj.req.requestId;
            return UBSE_OK;
        }
        UBSE_LOG_ERROR << "Failed to Send to importObj for permission, name=" << importObj.req.name
                       << ", wait to retry, requestId=" << importObj.req.requestId;
        sleep(SEND_RETRY_DURATION);
    }
    UBSE_LOG_ERROR << "Failed to Send to importObj for permission, name=" << importObj.req.name
                   << ", requestId=" << importObj.req.requestId;
    return ret;
}

void FdImportUpdatePermission(UbseMemFdBorrowImportObj& importObj)
{
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowImportObj>().PutResource(importObj.req.importNodeId,
                                                                                        importObj.req.name, importObj);
}

uint32_t UbseMemFdPermission(const UbseMemFdPermissionReq& req, const std::string& realRequestNodeId)
{
    auto name = req.name;
    UBSE_LOG_INFO << "Fd permission begins, name=" << req.name << ", requestId=" << req.requestId;
    auto exportKey = GenerateExportObjKey(req.name, req.requestNodeId);
    auto lock = LoggingLockGuard(exportKey);
    UbseMemFdBorrowImportObj importObj{};
    if (!IsMemBorrowFeatureSupported()) {
        return UBSE_ERR_NOT_SUPPORTED;
    }

    if (!FindFdBorrowObjByName(req, importObj)) {
        UBSE_LOG_ERROR << "name=" << req.name << " not exist successfully borrow";
        return UBSE_ERR_NOT_EXIST;
    }
    if (!CheckCommonReturnPermission(importObj.req.udsInfo, req.udsInfo, realRequestNodeId,
                                     importObj.req.importNodeId)) {
        UBSE_LOG_ERROR << "name=" << req.name << " auth failed, req username=" << req.udsInfo.username
                       << ", req uid=" << req.udsInfo.uid << ", import obj username=" << importObj.req.udsInfo.username
                       << ", import obj uid=" << importObj.req.udsInfo.uid
                       << ", realRequestNodeId=" << realRequestNodeId;
        return UBSE_ERR_AUTH_FAILED;
    }
    importObj.req.owner = req.fdOwner;
    //  下发importObj,设置属主和权限
    auto ret = SendFdImportObjForPermission(importObj.req.importNodeId, importObj);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "name=" << req.name << " set permission failed";
        return UBSE_ERR_INTERNAL;
    }
    // 更新FdImport
    FdImportUpdatePermission(importObj);
    return UBSE_OK;
}

uint32_t UbseMemFdBorrowImportObjForPermissionCallback(const UbseMemFdBorrowImportObj& importObj)
{
    auto name = importObj.req.name;
    UBSE_LOG_INFO << "Fd import for permission agent callback. name=" << name << ", state=" << importObj.status.state
                  << ", requestId=" << importObj.req.requestId;
    auto requestNodeId = importObj.req.requestNodeId;
    auto copy = importObj;
    auto ret = UbseMmiInterface::GetInstance().FdImportPermissionExecutor(copy);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to permission, name=" << name << ", requestId=" << importObj.req.requestId;
        return ret;
    }
    UBSE_LOG_INFO << "Success to permission fd, name=" << name << ", requestId=" << importObj.req.requestId;
    UBSE_AUDIT_RUNTIME_ALLOC << name << " on Node: " << importObj.req.importNodeId << " FdMemory Set Import permission"
                             << "uid:" << std::to_string(importObj.req.owner.uid)
                             << "gid:" << std::to_string(importObj.req.owner.gid)
                             << "pid:" << std::to_string(importObj.req.owner.pid)
                             << "mode:" << std::to_string(importObj.req.owner.mode) << " Success";
    FdImportUpdatePermission(copy);
    return UBSE_OK;
}

void FdExportUpdateState(UbseMemFdBorrowExportObj& exportObj, const UbseMemState& state)
{
    UpdateResourceObjState(exportObj, state);
}

void EraseFdExport(const UbseMemFdBorrowExportObj& exportObj)
{
    EraseResourceObj(exportObj);
}

void FdImportUpdateState(UbseMemFdBorrowImportObj& importObj, const UbseMemState& state)
{
    UpdateResourceObjState(importObj, state);
}

void EraseFdImport(const UbseMemFdBorrowImportObj& importObj)
{
    EraseResourceObj(importObj);
}

uint32_t DealSendFdUnImportObjFailed(UbseMemFdBorrowImportObj& importObj, const UbseMemReturnReq& req,
                                     UbseMemOperationResp& resp, const std::string& name)
{
    return LocalMasterRestoreReturnAfterSendFailure(
        importObj, req, resp, name, UBSE_MEM_IMPORT_SUCCESS, FdImportUpdateState, "Failed to send importObj.",
        UBSE_MEMCONTROLLER_ERROR_UNIMPORT_FAILED, MemOperationType::FD_RETURN);
}

uint32_t DealSendFdUnExportObjFailed(UbseMemOperationResp& resp, const UbseMemReturnReq& req, const std::string& name,
                                     UbseMemFdBorrowExportObj& exportObj)
{
    return LocalMasterRestoreReturnAfterSendFailure(exportObj, req, resp, name, UBSE_MEM_EXPORT_SUCCESS,
                                                    FdExportUpdateState, "Failed to send unimport.",
                                                    UBSE_ERR_UNIMPORT_SUCCESS, MemOperationType::FD_RETURN);
}

bool FdImportFillResp(UbseMemOperationResp& resp, const UbseMemFdBorrowImportObj& importObj)
{
    if (!FillImportResponse(resp, importObj)) {
        UBSE_LOG_ERROR << "Fd import success has no import results, name=" << importObj.req.name
                       << ", requestId=" << importObj.req.requestId;
        return false;
    }
    uint64_t realSize{};
    for (const auto& numaInfo : importObj.algoResult.exportNumaInfos) {
        SafeAdd(realSize, numaInfo.size, realSize);
    }
    resp.realSize = std::to_string(realSize);
    return true;
}

// ==================== 中心侧回调：接入 CallbackPolicy ====================

namespace fd_policy {
struct LocalMasterFdBorrowOps : LocalMasterBorrowOps {
    static constexpr auto MEM_TYPE = MemType::FD;
    static constexpr auto OPERATION = MemOperationType::FD_BORROW;
    static constexpr const char* EXPORT_FAILURE_MSG = "Failed to export";
    static constexpr auto UpdateExport = FdExportUpdateState;
    static constexpr auto UpdateImport = FdImportUpdateState;
    static constexpr auto EraseExport = EraseFdExport;
    static constexpr auto EraseImport = EraseFdImport;

    static size_t GetSize(const UbseMemFdBorrowExportObj& exportObj, const UbseMemFdBorrowImportObj&)
    {
        return exportObj.req.size;
    }

    static const std::string& GetAdviceRequestNodeId(const UbseMemFdBorrowExportObj& exportObj,
                                                     const UbseMemFdBorrowImportObj&)
    {
        return exportObj.req.requestNodeId;
    }

    static uint32_t PrepareImport(const UbseMemFdBorrowExportObj& exportObj, UbseMemFdBorrowImportObj& importObj,
                                  const std::string& exportNodeId, const std::string& importNodeId)
    {
        importObj.exportObmmInfo = exportObj.status.exportObmmInfo;
        if (UbseSmbios::GetInstance().IsClosType()) {
            return GetCnaInfoWhenImportClos(exportNodeId, importNodeId, importObj, UINT32_MAX);
        }
        return GetCnaInfoWhenImport(exportNodeId, importNodeId, importObj, true);
    }
};

// 导出成功（借用路径）：填充导入对象并下发导入节点
uint32_t FdExportExpectSuccessHandle(UbseMemOperationResp& resp, UbseMemFdBorrowExportObj& exportObj,
                                     UbseMemFdBorrowImportObj& importObj)
{
    return LocalMasterCompleteBorrowExport<LocalMasterFdBorrowOps>(exportObj, importObj, resp);
}

// 导出卸载结果（归还/回滚路径）
uint32_t FdExportExpectDestroyHandle(UbseMemOperationResp& resp, UbseMemFdBorrowExportObj& exportObj,
                                     const std::string& exportNodeId, const std::string& name)
{
    auto logEvent = [&](LocalMasterExportDestroyEvent event) {
        switch (event) {
            case LocalMasterExportDestroyEvent::DUPLICATE:
                UBSE_LOG_INFO << "No need to callback for export destroyed, name=" << name
                              << ", requestId=" << exportObj.req.requestId;
                break;
            case LocalMasterExportDestroyEvent::FAILED:
                UBSE_LOG_INFO << "Export return is unsuccessful, wait to ledger, name=" << name
                              << ", requestId=" << exportObj.req.requestId;
                break;
            case LocalMasterExportDestroyEvent::SUCCEEDED:
                UBSE_LOG_INFO << "Export return is successful, name=" << name
                              << ", requestId=" << exportObj.req.requestId;
                break;
        }
    };
    auto onFailure = [&](const std::string& requestNodeId) {
        auto ret = BuildOperationRespWhenFail(resp, name, requestNodeId, "Failed to unexport", exportObj.errorCode,
                                              MemOperationType::FD_RETURN);
        if (ret != UBSE_OK) {
            BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, name, MemType::FD, 0, exportNodeId,
                                exportObj.req.importNodeId, requestNodeId});
        }
        return ret;
    };
    auto onSuccess = [&](const std::string& requestNodeId) {
        auto ret = BuildOperationRespWhenSuccess(resp, UBSE_OK, MemOperationType::FD_RETURN);
        if (ret != UBSE_OK) {
            BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, name, MemType::FD, 0, exportNodeId,
                                exportObj.req.importNodeId, requestNodeId});
        }
        return ret;
    };
    return LocalMasterCompleteExportDestroy(exportObj, exportNodeId, resp, FdExportUpdateState, EraseFdExport, logEvent,
                                            onFailure, onSuccess);
}

// 导入成功（借用路径）
uint32_t FdImportExpectSuccessHandle(UbseMemOperationResp& resp, UbseMemFdBorrowImportObj& importObj,
                                     const std::string& name, const std::string& importNodeId,
                                     const std::string& exportNodeId)
{
    UBSE_LOG_INFO << "Fd import expect success callback, name=" << name << ", requestId=" << importObj.req.requestId;
    if (!LocalMasterAcceptAgentReport<AgentReport::CREATED>(importObj)) {
        UBSE_LOG_INFO << "No need to callback for import created, name=" << name
                      << ", requestId=" << importObj.req.requestId;
        return UBSE_OK;
    }
    if (importObj.status.state == UBSE_MEM_IMPORT_SUCCESS) { // 导入成功
        return LocalMasterCompleteImportSuccess<true>(
            importObj, [&] { return FdImportFillResp(resp, importObj); }, FdImportUpdateState,
            [&] { return BuildOperationRespWhenSuccess(resp, UBSE_OK); },
            [&] {
                return BuildOperationRespWhenFail(resp, name, importObj.req.requestNodeId, "Invalid fd import result.",
                                                  UBSE_ERR_INTERNAL, MemOperationType::FD_BORROW);
            },
            [&](uint32_t) {
                BorrowFailedAdvice({MemFault::BORROW_MASTER_TO_REQ_SEND_FAILED, name, MemType::FD, importObj.req.size,
                                    exportNodeId, importNodeId, importObj.req.requestNodeId});
            });
    }
    // 导入失败 开始回滚
    UBSE_LOG_INFO << "Failed to import, begin to rollback, name=" << name << ", requestId=" << importObj.req.requestId;
    EraseFdImport(importObj);
    auto copy = importObj;
    copy.status.state = UbseMemState::UBSE_MEM_STATE_FAILED; // 通知算法
    SchedulerImpl::GetInstance().MemoryObjChangeHandler(copy);
    auto exportObj = LocalMasterRollbackExportAfterImportFailure<UbseMemFdBorrowExportObj>(
        exportNodeId, GenerateExportObjKey(name, importNodeId),
        [&](auto& obj) { obj.req.requestId = importObj.req.requestId; },
        [](const auto& nodeId, const auto& obj) { return SendObj<UbseMemFdBorrowExportObj>(nodeId, obj, true); },
        [&](auto& obj) {
            UBSE_LOG_ERROR << "Failed to send rollback export, requestId=" << importObj.req.requestId;
            FdExportUpdateState(obj, UBSE_MEM_EXPORT_SUCCESS);
        });
    if (exportObj) {
        return BuildOperationRespWhenFail(resp, name, exportObj->req.requestNodeId, "Failed to import.",
                                          importObj.errorCode, MemOperationType::FD_BORROW);
    }
    return BuildOperationRespWhenFail(resp, name, importObj.req.requestNodeId, "Failed to import.", importObj.errorCode,
                                      MemOperationType::FD_BORROW);
}

// 导入卸载成功路径：触发导出卸载
uint32_t FdImportExpectDestroySuccessPath(UbseMemOperationResp& resp, UbseMemFdBorrowImportObj& importObj,
                                          const std::string& name, const std::string& exportNodeId,
                                          const std::string& importNodeId)
{
    auto req = importObj.returnReq;

    EraseFdImport(importObj);
    SchedulerImpl::GetInstance().MemoryObjChangeHandler(importObj);
    auto exportKey = GenerateExportObjKey(name, importNodeId);
    auto waitResult = WaitInitLedgerSuccess(exportNodeId);
    if (waitResult != UBSE_OK) {
        BorrowFailedAdvice({MemFault::RETURN_EXPORT_IN_MAINTENANCE, name, MemType::FD, 0, exportNodeId, importNodeId,
                            req.requestNodeId});
        return BuildOperationRespWhenFail(resp, name, req.requestNodeId, "exportNode is not working.",
                                          UBSE_ERR_UNIMPORT_SUCCESS, MemOperationType::FD_RETURN);
    }
    auto result = LocalMasterSendExportDestroyAfterImport<UbseMemFdBorrowExportObj>(
        exportNodeId, exportKey, req, [&](auto& obj) { obj.req.requestId = importObj.req.requestId; },
        [](const auto& nodeId, const auto& obj) { return SendObj<UbseMemFdBorrowExportObj>(nodeId, obj, true); },
        [&](auto& obj) {
            UBSE_LOG_ERROR << "Failed to send export, name=" << name << ", requestId=" << importObj.req.requestId;
            BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_EX_SEND_FAILED, name, MemType::FD, 0, exportNodeId,
                                importNodeId, req.requestNodeId});
            return DealSendFdUnExportObjFailed(resp, req, name, obj);
        });
    if (result) {
        return *result;
    }
    // 删除单导入
    UBSE_LOG_INFO << "Success to delete single import, requestId=" << importObj.req.requestId;
    resp.name = name;
    resp.requestNodeId = req.requestNodeId;
    if (auto ret = BuildOperationRespWhenSuccess(resp, UBSE_OK, MemOperationType::FD_RETURN); ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, name, MemType::FD, 0, exportNodeId,
                            importNodeId, req.requestNodeId});
        return ret;
    }
    return UBSE_OK;
}

// 失败路径：import 未成功销毁时的处理
uint32_t FdImportExpectDestroyFailPath(UbseMemOperationResp& resp, UbseMemFdBorrowImportObj& importObj,
                                       const std::string& name, const std::string& exportNodeId,
                                       const std::string& importNodeId)
{
    auto req = importObj.returnReq;

    UBSE_LOG_INFO << "Failed to unimport, name=" << name << ", requestId=" << importObj.req.requestId;
    FdImportUpdateState(importObj, UBSE_MEM_IMPORT_SUCCESS);

    if (auto ret = BuildOperationRespWhenFail(resp, name, req.requestNodeId, "Failed to unimport.", importObj.errorCode,
                                              MemOperationType::FD_RETURN);
        ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, name, MemType::FD, 0, exportNodeId,
                            importNodeId, req.requestNodeId});
        return ret;
    }
    return UBSE_OK;
}

// 导入卸载结果（归还路径）
uint32_t FdImportExpectDestroyHandle(UbseMemOperationResp& resp, UbseMemFdBorrowImportObj& importObj,
                                     const std::string& name, const std::string& exportNodeId,
                                     const std::string& importNodeId)
{
    UBSE_LOG_INFO << "Fd import expect destroy callback, name=" << name
                  << ", requestId=" << importObj.returnReq.requestId;
    if (!LocalMasterAcceptAgentReport<AgentReport::DESTROYED>(importObj)) {
        UBSE_LOG_INFO << "No need to callback for import destroyed, name=" << name
                      << ", requestId=" << importObj.req.requestId;
        return UBSE_OK;
    }
    if (importObj.status.state == UBSE_MEM_IMPORT_DESTROYED) {
        return FdImportExpectDestroySuccessPath(resp, importObj, name, exportNodeId, importNodeId);
    }
    return FdImportExpectDestroyFailPath(resp, importObj, name, exportNodeId, importNodeId);
}
} // namespace fd_policy
} // namespace ubse::mem::controller

// ==================== FD CallbackPolicy 特化实现（中心侧处理 + 回告告警） ====================
namespace ubse::mem::traits {
using namespace ubse::mem::controller;

common::def::UbseResult CallbackPolicy<UbseMemFdBorrowExportObj>::ExportExpectSuccess(
    UbseMemFdBorrowExportObj& exportObj, const std::string& execNodeId)
{
    const auto& name = exportObj.req.name;
    const auto& importNodeId = exportObj.req.importNodeId;
    UBSE_LOG_INFO << "Fd export master callback, name=" << name << ", state=" << exportObj.status.state
                  << ", requestId=" << exportObj.req.requestId;
    UbseMemOperationResp resp{
        .name = exportObj.req.name, .requestNodeId = exportObj.req.requestNodeId, .requestId = exportObj.req.requestId};
    UbseMemFdBorrowImportObj importObj{};
    auto importObjPtr =
        UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowImportObj>().GetResource(importNodeId, name);
    if (!importObjPtr) {
        return LocalMasterRollbackOrphanExport(exportObj, execNodeId);
    }
    importObj = *importObjPtr;
    return fd_policy::FdExportExpectSuccessHandle(resp, exportObj, importObj);
}

common::def::UbseResult CallbackPolicy<UbseMemFdBorrowExportObj>::ExportExpectDestroy(
    UbseMemFdBorrowExportObj& exportObj, const std::string& execNodeId)
{
    UBSE_LOG_INFO << "Fd export master callback, name=" << exportObj.req.name << ", state=" << exportObj.status.state
                  << ", requestId=" << exportObj.req.requestId;
    UbseMemOperationResp resp{
        .name = exportObj.req.name, .requestNodeId = exportObj.req.requestNodeId, .requestId = exportObj.req.requestId};
    return fd_policy::FdExportExpectDestroyHandle(resp, exportObj, execNodeId, exportObj.req.name);
}

void CallbackPolicy<UbseMemFdBorrowExportObj>::AdviceSendFailed(const UbseMemFdBorrowExportObj& obj,
                                                                UbseMemState driveState)
{
    std::string exportNodeId = obj.algoResult.exportNumaInfos.empty() ? "" : obj.algoResult.exportNumaInfos[0].nodeId;
    if (driveState == UBSE_MEM_EXPORT_RUNNING) {
        BorrowFailedAdvice({MemFault::BORROW_EXPORT_SEND_FAILED, obj.req.name, MemType::FD, obj.req.size, exportNodeId,
                            obj.req.importNodeId, obj.req.requestNodeId});
        return;
    }
    BorrowFailedAdvice({MemFault::RETURN_EXPORT_SEND_FAILED, obj.req.name, MemType::FD, 0, exportNodeId,
                        obj.req.importNodeId, obj.req.requestNodeId});
}

common::def::UbseResult CallbackPolicy<UbseMemFdBorrowImportObj>::ImportExpectSuccess(
    UbseMemFdBorrowImportObj& importObj, const std::string& execNodeId)
{
    const auto& name = importObj.req.name;
    UBSE_LOG_INFO << "Fd import master callback. name=" << name << ", state=" << importObj.status.state
                  << ", requestId=" << importObj.req.requestId;
    if (importObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_WARN << "The importObj with no export numa info will be ignored.";
        return UBSE_ERROR;
    }
    const auto& exportNodeId = importObj.algoResult.exportNumaInfos[0].nodeId;
    UbseMemOperationResp resp{
        .name = importObj.req.name, .requestNodeId = importObj.req.requestNodeId, .requestId = importObj.req.requestId};
    return fd_policy::FdImportExpectSuccessHandle(resp, importObj, name, execNodeId, exportNodeId);
}

common::def::UbseResult CallbackPolicy<UbseMemFdBorrowImportObj>::ImportExpectDestroy(
    UbseMemFdBorrowImportObj& importObj, const std::string& execNodeId)
{
    const auto& name = importObj.req.name;
    UBSE_LOG_INFO << "Fd import master callback. name=" << name << ", state=" << importObj.status.state
                  << ", requestId=" << importObj.req.requestId;
    if (importObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_WARN << "The importObj with no export numa info will be ignored.";
        return UBSE_ERROR;
    }
    const auto& exportNodeId = importObj.algoResult.exportNumaInfos[0].nodeId;
    UbseMemOperationResp resp{
        .name = importObj.req.name, .requestNodeId = importObj.req.requestNodeId, .requestId = importObj.req.requestId};
    return fd_policy::FdImportExpectDestroyHandle(resp, importObj, name, exportNodeId, execNodeId);
}

void CallbackPolicy<UbseMemFdBorrowImportObj>::AdviceSendFailed(const UbseMemFdBorrowImportObj& obj,
                                                                UbseMemState driveState)
{
    std::string exportNodeId = obj.algoResult.exportNumaInfos.empty() ? "" : obj.algoResult.exportNumaInfos[0].nodeId;
    if (driveState == UBSE_MEM_IMPORT_RUNNING) {
        BorrowFailedAdvice({MemFault::BORROW_IMPORT_SEND_FAILED, obj.req.name, MemType::FD, obj.req.size, exportNodeId,
                            obj.req.importNodeId, obj.req.requestNodeId});
        return;
    }
    BorrowFailedAdvice({MemFault::RETURN_IMPORT_SEND_FAILED, obj.req.name, MemType::FD, 0, exportNodeId,
                        obj.req.importNodeId, obj.req.requestNodeId});
}
} // namespace ubse::mem::traits

namespace ubse::mem::controller {

// ==================== 回调入口（RPC handler/UT 使用，内部走 ObjCallBackContext） ====================

uint32_t UbseMemFdBorrowExportObjCallback(const UbseMemFdBorrowExportObj& exportObj)
{
    UBSE_LOG_INFO << "Fd export callback, requestId=" << exportObj.req.requestId;
    return ObjCallBack(exportObj);
}

uint32_t UbseMemFdBorrowImportObjCallback(const UbseMemFdBorrowImportObj& importObj)
{
    UBSE_LOG_INFO << "Fd import callback, requestId=" << importObj.req.requestId;
    return ObjCallBack(importObj);
}

uint32_t HandleSingleExportReturn(const UbseMemReturnReq& req, UbseMemOperationResp& resp,
                                  UbseMemFdBorrowExportObj& exportObj)
{
    return LocalMasterStartSingleExportReturn<ExportInfoCheck::BEFORE_STATE, false>(
        req, exportObj, FdExportUpdateState,
        [](const auto& nodeId, const auto& obj) { return SendObj<UbseMemFdBorrowExportObj>(nodeId, obj, true); },
        [&] {
            return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "single export has destroyed.",
                                              UBSE_ERR_NOT_EXIST, MemOperationType::FD_RETURN);
        },
        [&](const std::string& nodeId) {
            BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_EX_SEND_FAILED, req.name, MemType::FD, 0, nodeId,
                                req.requestNodeId, req.requestNodeId});
            return DealSendFdUnExportObjFailed(resp, req, req.name, exportObj);
        },
        [&] {
            BorrowFailedAdvice(
                {MemFault::RETURN_FAULT_INTERNAL, req.name, MemType::FD, 0, "", req.requestNodeId, req.requestNodeId});
            return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId,
                                              "Single export failed get exportNumaInfos.", UBSE_ERR_INTERNAL,
                                              MemOperationType::FD_RETURN);
        });
}

uint32_t FdReturnExistImport(UbseMemFdBorrowImportObj& importObj, UbseMemFdBorrowExportObj& exportObj, bool hasExport,
                             const UbseMemReturnReq& req, UbseMemOperationResp& resp)
{
    auto name = req.name;
    auto requestNodeId = req.requestNodeId;
    auto exportNodeId = exportObj.algoResult.exportNumaInfos.empty() ? "" :
                                                                       exportObj.algoResult.exportNumaInfos[0].nodeId;
    // 有导入
    if (importObj.status.state == UBSE_MEM_EXPORT_DESTROYED) {
        BorrowFailedAdvice(
            {MemFault::RETURN_NAME_NOT_EXIST, name, MemType::FD, 0, exportNodeId, requestNodeId, requestNodeId});
        return BuildOperationRespWhenFail(resp, name, requestNodeId, "Resource has destroyed.", UBSE_ERR_NOT_EXIST,
                                          MemOperationType::FD_RETURN);
    }
    if (importObj.status.state == UBSE_MEM_IMPORT_DESTROYED) {
        if (!hasExport || exportObj.status.state == UBSE_MEM_EXPORT_DESTROYED) {
            BorrowFailedAdvice(
                {MemFault::RETURN_NAME_NOT_EXIST, name, MemType::FD, 0, exportNodeId, requestNodeId, requestNodeId});
            return BuildOperationRespWhenFail(resp, name, requestNodeId, "Single import has destroyed.",
                                              UBSE_ERR_NOT_EXIST, MemOperationType::FD_RETURN);
        }
        exportObj.req.requestId = req.requestId;
        exportObj.status.expectState = UBSE_MEM_EXPORT_DESTROYED;
        exportObj.status.state = UBSE_MEM_EXPORT_DESTROYING;
        if (auto ret = SendObj<UbseMemFdBorrowExportObj>(exportNodeId, exportObj, true); ret != UBSE_OK) {
            BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_EX_SEND_FAILED, name, MemType::FD, 0, exportNodeId,
                                importObj.req.importNodeId, importObj.req.requestNodeId});
            DealSendFdUnExportObjFailed(resp, req, name, exportObj);
            return UBSE_ERROR;
        }
        return UBSE_OK;
    }
    return LocalMasterSendUnimport(
        importObj, req, FdImportUpdateState,
        [](const auto& obj) { return SendObj<UbseMemFdBorrowImportObj>(obj.req.importNodeId, obj, true); },
        [&] {
            BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_IM_SEND_FAILED, name, MemType::FD, 0, exportNodeId,
                                importObj.req.importNodeId, importObj.req.requestNodeId});
            return DealSendFdUnImportObjFailed(importObj, req, resp, name);
        });
}

static uint32_t ReturnFailed(const UbseMemReturnReq& req, UbseMemOperationResp& resp, uint32_t errCode,
                             const std::string& errMsg)
{
    auto ret =
        BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, errMsg, errCode, MemOperationType::FD_RETURN);
    if (ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, req.name, MemType::FD, 0, "", req.importNodeId,
                            req.requestNodeId});
    }
    return ret;
}

uint32_t CheckFdReturn(const UbseMemReturnReq& req, UbseMemBorrowStatus& status, std::string& errMsg,
                       UbseMemFdBorrowExportObj& exportObj, UbseMemFdBorrowImportObj& importObj)
{
    return LocalMasterLoadReturnObjects<true>(
        req, status, importObj, exportObj,
        [&](uint32_t ret) {
            BorrowFailedAdvice({MemFault::RETURN_IMPORT_IN_MAINTENANCE, req.name, MemType::FD, 0, "", req.importNodeId,
                                req.requestNodeId});
            errMsg = "importNode is not ok.";
            return ret;
        },
        [&] {
            BorrowFailedAdvice(
                {MemFault::RETURN_NAME_NOT_EXIST, req.name, MemType::FD, 0, "", req.importNodeId, req.requestNodeId});
            errMsg = "Memory does not exist";
            return UBSE_ERR_NOT_EXIST;
        },
        [&](uint32_t ret) {
            UBSE_LOG_INFO << "resource is being borrowed or returned, name=" << req.name;
            BorrowFailedAdvice(
                {MemFault::RETURN_REQ_CONFLICT, req.name, MemType::FD, 0, "", req.importNodeId, req.requestNodeId});
            errMsg = "resource is being borrowed or returned.";
            return ret;
        });
}

uint32_t UbseMemFdReturn(const UbseMemReturnReq& req, UbseMemOperationResp& resp, const std::string& realRequestNodeId)
{
    UBSE_LOG_INFO << "Start to fd return, name=" << req.name << ", requestNodeId=" << req.requestNodeId
                  << ", requestId=" << req.requestId << ", realRequestNodeId=" << realRequestNodeId;
    auto exportKey = GenerateExportObjKey(req.name, req.requestNodeId);
    auto lock = LoggingLockGuard(exportKey);
    InitializeResponse(req, resp);
    if (!IsMemBorrowFeatureSupported()) {
        BorrowFailedAdvice(
            {MemFault::RETURN_CHIP_NOT_SUPPORTED, req.name, MemType::FD, 0, "", req.requestNodeId, req.requestNodeId});
        return BuildMemFeatureNotSupportedResp(resp, req.name, req.requestNodeId, MemOperationType::FD_RETURN);
    }
    UbseMemFdBorrowExportObj exportObj{};
    UbseMemFdBorrowImportObj importObj{};
    UbseMemBorrowStatus status{};
    std::string errMsg{};
    if (auto ret = CheckFdReturn(req, status, errMsg, exportObj, importObj); ret != UBSE_OK) {
        return ReturnFailed(req, resp, ret, errMsg);
    }
    if (status.hasExport && exportObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_ERROR << "FD export object has no export NUMA info, name=" << req.name
                       << ", requestId=" << req.requestId;
        BorrowFailedAdvice(
            {MemFault::RETURN_FAULT_INTERNAL, req.name, MemType::FD, 0, "", req.importNodeId, req.requestNodeId});
        return ReturnFailed(req, resp, UBSE_ERR_INTERNAL, "FD export object has no export NUMA info.");
    }
    auto udsInfo = status.hasExport ? exportObj.req.udsInfo : importObj.req.udsInfo;
    auto exportNodeId = status.hasExport ? exportObj.algoResult.exportNumaInfos[0].nodeId : "";
    auto importNodeId = status.hasExport ? exportObj.req.importNodeId : importObj.req.importNodeId;
    if (!CheckCommonReturnPermission(udsInfo, req.udsInfo, realRequestNodeId, importNodeId, exportNodeId)) {
        UBSE_LOG_ERROR << "Error auth, object username=" << udsInfo.username << ", uid=" << udsInfo.uid
                       << ", current req username=" << req.udsInfo.username << ", uid=" << req.udsInfo.uid
                       << ", realRequestNodeId=" << realRequestNodeId << ", importNodeId=" << req.importNodeId
                       << ", exportNodeId=" << exportNodeId;
        BorrowFailedAdvice(
            {MemFault::RETURN_AUTH_FAILED, req.name, MemType::FD, 0, exportNodeId, importNodeId, req.requestNodeId});
        return ReturnFailed(req, resp, UBSE_ERR_AUTH_FAILED, "Error auth");
    }
    exportObj.returnReq = req;
    importObj.returnReq = req;
    if (!status.hasImport) {
        return HandleSingleExportReturn(req, resp, exportObj);
    }
    return FdReturnExistImport(importObj, exportObj, status.hasExport, req, resp);
}

uint32_t CheckFdResourceState(const std::string& name, const std::string& importNodeId)
{
    return CheckResourceState<UbseMemFdBorrowImportObj, UbseMemFdBorrowExportObj>(name, importNodeId);
}

namespace {
template <class Obj>
struct FdResourceOps;

template <>
struct FdResourceOps<UbseMemFdBorrowImportObj> {
    static constexpr UbseMemState DESTROYED_STATE = UBSE_MEM_IMPORT_DESTROYED;
    static constexpr const char* OBJ_NAME = "fd import";

    static void Erase(const UbseMemFdBorrowImportObj& obj)
    {
        EraseFdImport(obj);
    }
    static void UpdateState(UbseMemFdBorrowImportObj& obj, UbseMemState state)
    {
        FdImportUpdateState(obj, state);
    }
    static void LogAdd(const UbseMemFdBorrowImportObj& obj)
    {
        UBSE_LOG_INFO << "Add " << OBJ_NAME << ", name=" << obj.req.name << ", importNodeId=" << obj.req.importNodeId;
    }
    static uint32_t NotifyChange(UbseMemFdBorrowImportObj& obj)
    {
        return SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj);
    }
};

template <>
struct FdResourceOps<UbseMemFdBorrowExportObj> {
    static constexpr UbseMemState DESTROYED_STATE = UBSE_MEM_EXPORT_DESTROYED;
    static constexpr UbseMemState DESTROYING_STATE = UBSE_MEM_EXPORT_DESTROYING;
    static constexpr const char* OBJ_NAME = "fd export";

    static void Erase(const UbseMemFdBorrowExportObj& obj)
    {
        EraseFdExport(obj);
    }
    static void UpdateState(UbseMemFdBorrowExportObj& obj, UbseMemState state)
    {
        FdExportUpdateState(obj, state);
    }
    static void LogAdd(const UbseMemFdBorrowExportObj& obj)
    {
        UBSE_LOG_INFO << "Add " << OBJ_NAME << ", name=" << obj.req.name << ", importNodeId=" << obj.req.importNodeId;
    }
    static uint32_t NotifyChange(UbseMemFdBorrowExportObj& obj)
    {
        return SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj);
    }
    static void LogDelete(const UbseMemFdBorrowExportObj& obj)
    {
        UBSE_LOG_INFO << "Force delete. name=" << obj.req.name << ", importNodeId=" << obj.req.importNodeId;
    }
    static uint32_t SendDelete(const UbseMemFdBorrowExportObj& obj)
    {
        if (obj.algoResult.exportNumaInfos.empty()) {
            UBSE_LOG_WARN << "The exportObj with no export numa info will be ignored.";
            return UBSE_ERROR;
        }
        return SendObj<UbseMemFdBorrowExportObj>(obj.algoResult.exportNumaInfos[0].nodeId, obj, true);
    }
};
} // namespace

uint32_t DeleteFdExport(const UbseMemFdBorrowExportObj& exportObj)
{
    return DeleteExportObj<UbseMemFdBorrowExportObj, FdResourceOps<UbseMemFdBorrowExportObj>>(exportObj);
}

uint32_t AddFdImport(const UbseMemFdBorrowImportObj& importObj)
{
    return AddResourceObj<UbseMemFdBorrowImportObj, FdResourceOps<UbseMemFdBorrowImportObj>>(importObj);
}

uint32_t AddFdExport(const UbseMemFdBorrowExportObj& exportObj)
{
    return AddResourceObj<UbseMemFdBorrowExportObj, FdResourceOps<UbseMemFdBorrowExportObj>>(exportObj);
}

// ==================== CLOS 组网适配（全局主摘要账本 + 级联主落全量账） ====================

namespace {
// Pre-borrow state check by (name, importNodeId), same semantics as the non-CLOS local ledger
// (NOT_EXIST means borrowable).
static uint32_t GlobalMasterCheckFdBorrowState(const std::string& name, const std::string& importNodeId)
{
    return GlobalMasterCheckBorrowState<&UbseGlobalLedgerSummaryStore::GetFdExportItem,
                                        &UbseGlobalLedgerSummaryStore::GetFdImportItem>(name, importNodeId);
}

// 借用路径回滚：导入失败/导出发送失败后，通知全局主账本并触发导出卸载
uint32_t GlobalMasterFdRollbackExport(const UbseMemFdBorrowImportObj& importObj, const std::string& exportNodeId)
{
    auto ret =
        GlobalMasterRollbackExport<UbseMemFdBorrowExportObj, &UbseGlobalLedgerSummaryStore::RemoveNodeFdImportItem>(
            importObj, exportNodeId, GlobalMasterUpdateSummary<&UbseGlobalLedgerSummaryStore::UpdateNodeFdExportItem>,
            ForwardFdExportObjToCascade,
            [](auto& failedObj) { return SchedulerImpl::GetInstance().MemoryObjChangeHandler(failedObj); });
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to send rollback export, name=" << importObj.req.name << ", " << FormatRetCode(ret);
    }
    return ret;
}

// 借用失败：先响应请求端，再回滚导出（对齐非 CLOS 的 LocalMasterRollbackBorrowAfterExport）
static uint32_t GlobalMasterRespondAndRollbackFdBorrow(const UbseMemFdBorrowImportObj& importObj,
                                                       const std::string& exportNodeId)
{
    return GlobalMasterRespondAndRollbackBorrow(importObj, exportNodeId, MemOperationType::FD_BORROW,
                                                GlobalMasterFdRollbackExport);
}
} // namespace

uint32_t UbseMemFdBorrowClos(const UbseMemFdBorrowReq& req, UbseMemOperationResp& resp)
{
    UBSE_LOG_INFO << "Clos fd borrow begins, name=" << req.name << ", requestNodeId=" << req.requestNodeId
                  << ", requestId=" << req.requestId;
    std::optional<LoggingLockGuard> lock;
    auto checkResource = [&lock](const auto& name, const auto& importNodeId) {
        lock.emplace(GenerateExportObjKey(name, importNodeId));
        return GlobalMasterCheckFdBorrowState(name, importNodeId);
    };
    auto admission = CheckBorrowAdmission(
        req, resp, MemType::FD, MemOperationType::FD_BORROW, req.size, "", [](const auto&, auto&) { return UBSE_OK; },
        checkResource);
    if (!admission.ready) {
        return admission.result;
    }
    // 创建父对象并调度（全局主拥有全局拓扑）
    UbseMemFdBorrowImportObj importObj{};
    auto allocate = [&](auto& obj) {
        return AllocateFdImportWithRetry(obj, req.importNodeId);
    };
    auto schedule = ScheduleBorrowImport(req, importObj, resp, MemType::FD, MemOperationType::FD_BORROW, req.size, "",
                                         allocate, LogFdScheduleFailure);
    if (!schedule.ready) {
        return schedule.result;
    }
    FillImportNumaPortAndChipId(importObj.algoResult.exportNumaInfos[0].nodeId,
                                importObj.algoResult.exportNumaInfos[0].socketId, req.importNodeId,
                                importObj.algoResult.importNumaInfos);
    UbseMemFdBorrowExportObj exportObj{};
    ConstructFdObjs(importObj, exportObj, req);
    const auto& exportNodeId = exportObj.algoResult.exportNumaInfos[0].nodeId;
    constexpr GlobalMasterBorrowOps<UbseMemFdBorrowExportObj> mode{
        &UbseGlobalLedgerSummaryStore::PutNodeFdExportItem,
        &UbseGlobalLedgerSummaryStore::PutNodeFdImportItem,
        &UbseGlobalLedgerSummaryStore::RemoveNodeFdExportItem,
        &UbseGlobalLedgerSummaryStore::RemoveNodeFdImportItem,
        ForwardFdExportObjToCascade,
        MemType::FD,
        MemOperationType::FD_BORROW};
    return GlobalMasterStartBorrowExport(mode, req, exportNodeId, req.size, exportObj, importObj, resp);
}

// 全局主处理导出结果（借用路径）：成功后构造导入对象下发导入级联主
static uint32_t GlobalMasterFdExportSuccessHandle(const UbseMemFdBorrowExportObj& exportObj,
                                                  const std::string& exportNodeId)
{
    auto updateExport = [](auto& store, const auto& obj, const auto& nodeId) {
        store.UpdateNodeFdExportSuccess(nodeId, obj.req.name, obj.req.importNodeId,
                                        ClosMemIdsOf(obj.status.exportObmmInfo));
    };
    auto prepareImport = [](const auto& obj, auto& importObj, const auto& nodeId, const auto&) {
        auto ret = GetCnaInfoWhenImportClos(nodeId, obj.req.importNodeId, importObj, UINT32_MAX);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to get cna info when import, " << FormatRetCode(ret)
                           << ", requestId=" << obj.req.requestId;
        }
        return ret;
    };
    auto forwardImport = [&](const auto& importObj) {
        auto ret = ForwardFdImportObjToCascade(importObj);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to send import to cascade master, name=" << exportObj.req.name
                           << ", requestId=" << exportObj.req.requestId;
        }
        return ret;
    };
    return GlobalMasterStartImportAfterExport<UbseMemFdBorrowImportObj>(
        exportObj, exportNodeId, MemType::FD, exportObj.req.size, MemFault::BORROW_FAULT_IMPORT_INTERNAL, updateExport,
        prepareImport, GlobalMasterUpdateSummary<&UbseGlobalLedgerSummaryStore::UpdateNodeFdImportItem>, forwardImport,
        GlobalMasterRespondAndRollbackFdBorrow, &UbseGlobalLedgerSummaryStore::GetFdImportItem,
        GlobalMasterFdRollbackExport);
}

// 全局主处理导出卸载结果（归还/回滚路径）
static uint32_t GlobalMasterFdExportDestroyHandle(const UbseMemFdBorrowExportObj& exportObj,
                                                  const std::string& exportNodeId)
{
    return GlobalMasterHandleExportDestroy<&UbseGlobalLedgerSummaryStore::RemoveNodeFdExportItem>(
        exportObj, exportNodeId, MemType::FD, MemOperationType::FD_RETURN, "Fd",
        GlobalMasterUpdateSummary<&UbseGlobalLedgerSummaryStore::UpdateNodeFdExportItem>);
}

static uint32_t GlobalMasterFdExportFailureHandle(const UbseMemFdBorrowExportObj& exportObj,
                                                  const std::string& exportNodeId)
{
    UBSE_LOG_ERROR << "Fd export is unsuccessful, name=" << exportObj.req.name
                   << ", requestId=" << exportObj.req.requestId;
    return GlobalMasterHandleExportFailure<&UbseGlobalLedgerSummaryStore::RemoveNodeFdExportItem,
                                           &UbseGlobalLedgerSummaryStore::RemoveNodeFdImportItem>(
        exportObj, exportNodeId, MemOperationType::FD_BORROW,
        [](auto& failedObj) { SchedulerImpl::GetInstance().MemoryObjChangeHandler(failedObj); });
}

uint32_t GlobalMasterHandlerFdBorrowExportCallback(const UbseMemFdBorrowExportObj& exportObj)
{
    UBSE_LOG_INFO << "Global master fd export callback, name=" << exportObj.req.name
                  << ", state=" << exportObj.status.state << ", requestId=" << exportObj.req.requestId;
    if (exportObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_ERROR << "The exportObj with no export numa info will be ignored, name=" << exportObj.req.name;
        return UBSE_ERROR;
    }
    const auto& exportNodeId = exportObj.algoResult.exportNumaInfos[0].nodeId;
    if (exportNodeId.empty() || exportObj.req.importNodeId.empty()) {
        UBSE_LOG_ERROR << "Empty nodeId in fd export callback, requestId=" << exportObj.req.requestId;
        return UBSE_ERR_INVALID_ARG;
    }
    return GlobalMasterDispatchCallback<UbseMemFdBorrowExportObj, &UbseGlobalLedgerSummaryStore::GetFdExportItem>(
        exportObj, [&] { return GlobalMasterFdExportDestroyHandle(exportObj, exportNodeId); },
        [&] { return GlobalMasterFdExportSuccessHandle(exportObj, exportNodeId); },
        [&] { return GlobalMasterFdExportFailureHandle(exportObj, exportNodeId); });
}

// 导入卸载完成后，从全量导入对象构造包含完整导出信息的导出卸载对象。
// agent 直接按收到的对象执行导出卸载。
static uint32_t GlobalMasterForwardFdExportDestroyAfterImport(const UbseMemFdBorrowImportObj& importObj,
                                                              const std::string& exportNodeId,
                                                              const std::string& importNodeId,
                                                              UbseMemOperationResp& resp)
{
    auto forward = [&](const UbseMemFdBorrowExportObj& exportObj) {
        auto ret = ForwardFdExportObjToCascade(exportObj);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to send unexport to cascade master, name=" << importObj.req.name
                           << ", requestId=" << importObj.returnReq.requestId;
        }
        return ret;
    };
    return GlobalMasterForwardExportDestroyAfterImport<UbseMemFdBorrowExportObj>(
        importObj, exportNodeId, importNodeId, resp, MemType::FD, MemOperationType::FD_RETURN,
        "Failed to send unexport.", forward);
}

// 全局主处理导入卸载结果（归还路径）：成功后触发导出卸载
static uint32_t GlobalMasterFdImportDestroyedHandle(const UbseMemFdBorrowImportObj& importObj,
                                                    const std::string& importNodeId, const std::string& exportNodeId)
{
    return GlobalMasterHandleImportDestroyed<&UbseGlobalLedgerSummaryStore::GetFdExportItem,
                                             &UbseGlobalLedgerSummaryStore::RemoveNodeFdImportItem>(
        importObj, importNodeId, exportNodeId, MemType::FD, MemOperationType::FD_RETURN, "fd",
        GlobalMasterUpdateSummary<&UbseGlobalLedgerSummaryStore::UpdateNodeFdImportItem>,
        GlobalMasterForwardFdExportDestroyAfterImport);
}

static uint32_t GlobalMasterFdImportSuccessHandle(const UbseMemFdBorrowImportObj& importObj,
                                                  const std::string& importNodeId, const std::string& exportNodeId)
{
    auto prepareResponse = [](auto& resp, const auto& obj) -> ClosImportSuccessPreparation {
        if (!FdImportFillResp(resp, obj)) {
            return {false,
                    BuildOperationRespWhenFail(resp, obj.req.name, obj.req.requestNodeId, "Invalid fd import result.",
                                               UBSE_ERR_INTERNAL, MemOperationType::FD_BORROW)};
        }
        UBSE_LOG_INFO << "Fd import is successful, name=" << obj.req.name << ", requestId=" << obj.req.requestId;
        return {true, UBSE_OK};
    };
    auto updateSummary = [](auto& store, const auto& obj, const auto& nodeId) {
        store.UpdateNodeFdImportSuccess(nodeId, obj.req.name, nodeId, ClosMemIdsOf(obj.status.importResults));
    };
    return GlobalMasterCompleteImportSuccess(importObj, importNodeId, exportNodeId, MemType::FD, importObj.req.size,
                                             prepareResponse, updateSummary,
                                             [](auto& resp) { return BuildOperationRespWhenSuccess(resp, UBSE_OK); });
}

static uint32_t GlobalMasterFdImportFailureHandle(const UbseMemFdBorrowImportObj& importObj,
                                                  const std::string& exportNodeId)
{
    UBSE_LOG_ERROR << "Fd import is unsuccessful, begin to rollback, name=" << importObj.req.name
                   << ", requestId=" << importObj.req.requestId;
    return GlobalMasterHandleImportFailure(importObj, exportNodeId, MemOperationType::FD_BORROW,
                                           GlobalMasterFdRollbackExport);
}

uint32_t GlobalMasterHandlerFdBorrowImportCallback(const UbseMemFdBorrowImportObj& importObj)
{
    UBSE_LOG_INFO << "Global master fd import callback, name=" << importObj.req.name
                  << ", state=" << importObj.status.state << ", requestId=" << importObj.req.requestId;
    const auto& importNodeId = importObj.req.importNodeId;
    if (importNodeId.empty()) {
        UBSE_LOG_ERROR << "Empty nodeId in fd import callback, requestId=" << importObj.req.requestId;
        return UBSE_ERR_INVALID_ARG;
    }
    static const std::string EMPTY_NODE_ID;
    const auto& exportNodeId =
        importObj.algoResult.exportNumaInfos.empty() ? EMPTY_NODE_ID : importObj.algoResult.exportNumaInfos[0].nodeId;
    return GlobalMasterDispatchCallback<UbseMemFdBorrowImportObj, &UbseGlobalLedgerSummaryStore::GetFdImportItem>(
        importObj, [&] { return GlobalMasterFdImportDestroyedHandle(importObj, importNodeId, exportNodeId); },
        [&] { return GlobalMasterFdImportSuccessHandle(importObj, importNodeId, exportNodeId); },
        [&] { return GlobalMasterFdImportFailureHandle(importObj, exportNodeId); });
}

// 从导入级联主拉取全量导入对象：级联主持有全量副本，最小对象缺 importNumaInfos 会被接收侧校验拒绝
static uint32_t GlobalMasterQueryFdReturnFullImport(const UbseMemReturnReq& req, const std::string& importNodeId,
                                                    UbseMemFdBorrowImportObj& fullImportObj, UbseMemOperationResp& resp)
{
    return GlobalMasterQueryReturnFullObjOrRespond<false>(req, importNodeId, fullImportObj, resp,
                                                          MemOperationType::FD_RETURN, QueryFdImport) ?
               UBSE_OK :
               UBSE_ERR_NOT_EXIST;
}

// 从导出级联主拉取全量导出对象：摘要缺 importNumaInfos，无法直接构造卸载载荷
static bool GlobalMasterQueryFdReturnFullExport(const UbseMemReturnReq& req, const std::string& exportNodeId,
                                                UbseMemFdBorrowExportObj& fullExportObj, UbseMemOperationResp& resp)
{
    return GlobalMasterQueryReturnFullObjOrRespond<true>(req, exportNodeId, fullExportObj, resp,
                                                         MemOperationType::FD_RETURN, QueryFdExport);
}

// 有导入账本：先卸载导入，由导入卸载回调再触发导出卸载
static uint32_t GlobalMasterStartFdReturnExistImport(const UbseMemReturnReq& req, const GlobalMasterReturnContext& ctx,
                                                     UbseMemOperationResp& resp)
{
    return GlobalMasterStartReturnExistImport<UbseMemFdBorrowImportObj>(
        req, ctx, resp, MemType::FD, MemOperationType::FD_RETURN, GlobalMasterQueryFdReturnFullImport,
        ForwardFdImportObjToCascade);
}

// 只有导出账本：直接下发导出卸载
static uint32_t GlobalMasterStartFdReturnSingleExport(const UbseMemReturnReq& req, const GlobalMasterReturnContext& ctx,
                                                      UbseMemOperationResp& resp)
{
    return GlobalMasterStartReturnSingleExport<UbseMemFdBorrowExportObj>(
        req, ctx, resp, MemType::FD, MemOperationType::FD_RETURN, req.importNodeId, GlobalMasterQueryFdReturnFullExport,
        ForwardFdExportObjToCascade);
}

uint32_t UbseMemFdReturnClos(const UbseMemReturnReq& req, UbseMemOperationResp& resp,
                             const std::string& realRequestNodeId)
{
    UBSE_LOG_INFO << "Start to clos fd return, name=" << req.name << ", requestNodeId=" << req.requestNodeId
                  << ", requestId=" << req.requestId << ", realRequestNodeId=" << realRequestNodeId;
    auto lock = LoggingLockGuard(GenerateExportObjKey(req.name, req.importNodeId));
    GlobalMasterReturnContext ctx{};
    auto admission = GlobalMasterCheckReturnAdmission(
        req, realRequestNodeId, ctx, resp, MemType::FD, MemOperationType::FD_RETURN,
        &UbseGlobalLedgerSummaryStore::GetFdExportItem, &UbseGlobalLedgerSummaryStore::GetFdImportItem,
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
        return GlobalMasterStartFdReturnSingleExport(req, ctx, resp);
    }
    return GlobalMasterStartFdReturnExistImport(req, ctx, resp);
}

namespace {
// 级联主转发请求到全局主的类型差异：转发函数/操作类型/失败文案
template <typename Req>
struct CascadeMasterFdForwardTraits;

template <>
struct CascadeMasterFdForwardTraits<UbseMemFdBorrowReq> {
    static constexpr MemOperationType OPERATION_TYPE = MemOperationType::FD_BORROW;
    static constexpr const char* FAIL_MSG = "Failed to send fd borrow req to Global Master";
    static UbseResult Forward(const UbseMemFdBorrowReq& req)
    {
        return ForwardFdBorrowReqToGlobal(req);
    }
};

template <>
struct CascadeMasterFdForwardTraits<UbseMemReturnReq> {
    static constexpr MemOperationType OPERATION_TYPE = MemOperationType::FD_RETURN;
    static constexpr const char* FAIL_MSG = "Failed to send fd return req to Global Master";
    static UbseResult Forward(const UbseMemReturnReq& req)
    {
        return ForwardFdReturnReqToGlobal(req);
    }
};

} // namespace

void CascadeMasterSendFdBorrowReqToGlobalMaster(const UbseMemFdBorrowReq& req, UbseMemOperationResp& resp)
{
    CascadeMasterSendReqToGlobalMaster<UbseMemFdBorrowReq, CascadeMasterFdForwardTraits<UbseMemFdBorrowReq>>(req, resp);
}

void CascadeMasterSendFdReturnReqToGlobalMaster(const UbseMemReturnReq& req, UbseMemOperationResp& resp)
{
    CascadeMasterSendReqToGlobalMaster<UbseMemReturnReq, CascadeMasterFdForwardTraits<UbseMemReturnReq>>(req, resp);
}

// ==================== 级联主处理全局主下发的对象 ====================

uint32_t CascadeMasterHandlerGlobalFdExportObj(const UbseMemFdBorrowExportObj& exportObj)
{
    UBSE_LOG_INFO << "Cascade master handle global fd export obj, name=" << exportObj.req.name
                  << ", state=" << exportObj.status.state << ", requestId=" << exportObj.req.requestId;
    return CascadeMasterHandlerGlobalObj<UbseMemFdBorrowExportObj, ForwardFdExportCallbackToGlobal>(exportObj);
}

uint32_t CascadeMasterHandlerGlobalFdImportObj(const UbseMemFdBorrowImportObj& importObj)
{
    UBSE_LOG_INFO << "Cascade master handle global fd import obj, name=" << importObj.req.name
                  << ", state=" << importObj.status.state << ", requestId=" << importObj.req.requestId;
    return CascadeMasterHandlerGlobalObj<UbseMemFdBorrowImportObj, ForwardFdImportCallbackToGlobal>(importObj);
}

uint32_t CascadeMasterForwardFdExportCallback(const UbseMemFdBorrowExportObj& exportObj)
{
    UBSE_LOG_INFO << "Cascade master forward fd export callback to global, name=" << exportObj.req.name
                  << ", state=" << exportObj.status.state << ", requestId=" << exportObj.req.requestId;
    if (exportObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_ERROR << "The exportObj with no export numa info, name=" << exportObj.req.name;
        return UBSE_ERROR;
    }
    return CascadeMasterForwardCallback<UbseMemFdBorrowExportObj, ForwardFdExportCallbackToGlobal>(exportObj);
}

uint32_t CascadeMasterForwardFdImportCallback(const UbseMemFdBorrowImportObj& importObj)
{
    UBSE_LOG_INFO << "Cascade master forward fd import callback to global, name=" << importObj.req.name
                  << ", state=" << importObj.status.state << ", requestId=" << importObj.req.requestId;
    return CascadeMasterForwardCallback<UbseMemFdBorrowImportObj, ForwardFdImportCallbackToGlobal>(importObj);
}

} // namespace ubse::mem::controller
