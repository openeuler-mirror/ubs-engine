/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2026-2026. All rights reserved.
 * ubs-engine is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#ifndef UBSE_MEM_LOCAL_BORROW_FLOW_HPP
#define UBSE_MEM_LOCAL_BORROW_FLOW_HPP

#include <cstddef>
#include <optional>
#include <type_traits>
#include <utility>

#include "ubse_logger.h"
#include "ubse_mem_advice.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_debt_ledger.h"
#include "ubse_mem_scheduler_impl.h"
#include "ubse_mmi_interface.h"
#include "traits/ubse_obj_traits.hpp"
#include "ubse_mem_controller_common_api.hpp"

#define MODULE_LOG_NAME "ubse"

// 运行层级：LocalMaster（单层 CLOS / 电组网）
// 职责与流向：向 Agent 下发导出，根据回告推进导入、完成借用或回滚。

namespace ubse::mem::controller {

enum class AgentReport
{
    CREATED,
    DESTROYED
};

template <AgentReport Report, class Obj>
bool LocalMasterAcceptAgentReport(Obj& obj)
{
    constexpr auto flag = Report == AgentReport::CREATED ? &Obj::isCreateReportReceived :
                                                           &Obj::isDestroyedReportReceived;
    using Traits = traits::ObjTraits<Obj>;
    if (!HasAgentAlreadyReported<Obj>(Traits::GetKey(obj), Traits::GetNodeId(obj), flag)) {
        return false;
    }
    obj.*flag = true;
    return true;
}

// Called after the mode has obtained import connection information. FD and NUMA
// use this order; mode-specific send failure and rollback stay with the caller.
template <class ExportObj, class ImportObj, class UpdateExport, class UpdateImport>
void LocalMasterAdvanceImportAfterExport(ExportObj& exportObj, ImportObj& importObj, UpdateExport updateExport,
                                         UpdateImport updateImport)
{
    updateExport(exportObj, exportObj.status.state);
    importObj.status.expectState = adapter_plugins::mmi::UBSE_MEM_IMPORT_SUCCESS;
    importObj.status.state = adapter_plugins::mmi::UBSE_MEM_EXPORT_SUCCESS;
    importObj.req.trustRingData.lendSignedDatas = exportObj.req.trustRingData.lendSignedDatas;
    importObj.isCreateReportReceived = false;
    scheduler::SchedulerImpl::GetInstance().MemoryObjChangeHandler(exportObj);
    updateImport(importObj, adapter_plugins::mmi::UBSE_MEM_IMPORT_RUNNING);
}

// Store both sides before forwarding the export. A send failure removes both
// ledger entries and releases the scheduler allocation. The mode supplies its
// send operation and response semantics.
template <class ImportObj, class ExportObj, class SendExport, class OnSendFailure>
uint32_t LocalMasterStartBorrowExport(const ImportObj& importObj, ExportObj& exportObj, const std::string& exportNodeId,
                                      const std::string& exportKey, MemType type, size_t size, SendExport sendExport,
                                      OnSendFailure onSendFailure)
{
    const auto& req = importObj.req;
    auto& ledger = debt::UbseMemDebtLedger::GetInstance();
    ledger.GetDebtMap<ExportObj>().PutResource(exportNodeId, exportKey, exportObj);
    ledger.GetDebtMap<ImportObj>().PutResource(req.importNodeId, req.name, importObj);

    auto ret = sendExport(exportNodeId, exportObj);
    if (ret == UBSE_OK) {
        return UBSE_OK;
    }
    ledger.GetDebtMap<ExportObj>().RemoveResource(exportNodeId, exportKey);
    ledger.GetDebtMap<ImportObj>().RemoveResource(req.importNodeId, req.name);
    exportObj.status.state = adapter_plugins::mmi::UBSE_MEM_STATE_FAILED;
    scheduler::SchedulerImpl::GetInstance().MemoryObjChangeHandler(exportObj);
    BorrowFailedAdvice({MemFault::BORROW_MASTER_TO_EX_SEND_FAILED, req.name, type, size, exportNodeId, req.importNodeId,
                        req.requestNodeId});
    return onSendFailure(ret, exportNodeId);
}

// The response fields can be filled before or after the ledger update. The
// caller owns the mode-specific response and failure advice.
template <bool FillBeforeUpdate, class ImportObj, class FillResponse, class UpdateImport, class SendResponse,
          class OnFillFailure, class OnSendFailure>
uint32_t LocalMasterCompleteImportSuccess(ImportObj& importObj, FillResponse fillResponse, UpdateImport updateImport,
                                          SendResponse sendResponse, OnFillFailure onFillFailure,
                                          OnSendFailure onSendFailure)
{
    if constexpr (FillBeforeUpdate) {
        if (!fillResponse()) {
            return onFillFailure();
        }
    }
    updateImport(importObj, importObj.status.state);
    if constexpr (!FillBeforeUpdate) {
        if (!fillResponse()) {
            return onFillFailure();
        }
    }
    scheduler::SchedulerImpl::GetInstance().MemoryObjChangeHandler(importObj);
    auto ret = sendResponse();
    if (ret != UBSE_OK) {
        onSendFailure(ret);
    }
    return ret;
}

// Fault cleanup can remove the import placeholder before the local export reports back.
template <class ExportObj>
uint32_t LocalMasterRollbackOrphanExport(ExportObj& exportObj, const std::string& exportNodeId)
{
    using Traits = traits::ObjTraits<ExportObj>;
    auto& exportMap = debt::UbseMemDebtLedger::GetInstance().GetDebtMap<ExportObj>();
    const auto exportKey = Traits::GetKey(exportObj);
    auto existingExport = exportMap.GetResource(exportNodeId, exportKey);
    if (exportNodeId.empty() || !existingExport) {
        UBSE_LOG_ERROR << "Failed to find local export after import removal, name=" << exportObj.req.name
                       << ", requestId=" << exportObj.req.requestId;
        return UBSE_ERROR;
    }
    // A stale/replayed callback (requestId mismatch) or an entry that has already left RUNNING
    // (e.g. SUCCESS/DESTROYING) must not drop a valid export from the ledger.
    if (existingExport->req.requestId != exportObj.req.requestId ||
        existingExport->status.state != Traits::RUNNING_STATE) {
        UBSE_LOG_INFO << "Ignoring mismatched export callback after import removal, name=" << exportObj.req.name
                                     << ", storedRequestId=" << existingExport->req.requestId
                                     << ", storedState=" << existingExport->status.state
                                     << ", incomingRequestId=" << exportObj.req.requestId;
        return UBSE_OK;
    }
    if (exportObj.status.state != Traits::SUCCESS_STATE) {
        exportMap.RemoveResource(exportNodeId, exportKey);
        exportObj.status.state = Traits::DESTROYED_STATE;
        scheduler::SchedulerImpl::GetInstance().MemoryObjChangeHandler(exportObj);
        return UBSE_OK;
    }
    auto destroyObj = exportObj;
    destroyObj.status.state = Traits::DESTROYING_STATE;
    destroyObj.status.expectState = Traits::DESTROYED_STATE;
    destroyObj.returnReq = {};
    destroyObj.isDestroyedReportReceived = false;
    exportMap.PutResource(exportNodeId, exportKey, destroyObj);
    if (auto ret = SendObj<ExportObj>(exportNodeId, destroyObj, true); ret != UBSE_OK) {
        destroyObj.status.state = Traits::SUCCESS_STATE;
        destroyObj.status.expectState = Traits::SUCCESS_STATE;
        exportMap.PutResource(exportNodeId, exportKey, destroyObj);
        UBSE_LOG_ERROR << "Failed to roll back orphan local export, name=" << exportObj.req.name
                       << ", exportNodeId=" << exportNodeId << ", " << ubse::log::FormatRetCode(ret);
        return UBSE_ERROR;
    }
    UBSE_LOG_WARN << "Import removed, rolling back orphan local export, name=" << exportObj.req.name
                  << ", exportNodeId=" << exportNodeId << ", requestId=" << exportObj.req.requestId;
    return UBSE_OK;
}

// The caller decides when to notify the scheduler and how to respond after a
// failed import. Only the export ledger transition and rollback send are shared.
template <class ExportObj, class PrepareExport, class SendExport, class OnSendFailure, class OnStored = std::nullptr_t>
std::optional<ExportObj> LocalMasterRollbackExportAfterImportFailure(const std::string& exportNodeId,
                                                                     const std::string& exportKey,
                                                                     PrepareExport prepareExport, SendExport sendExport,
                                                                     OnSendFailure onSendFailure,
                                                                     OnStored onStored = nullptr)
{
    auto& exportMap = debt::UbseMemDebtLedger::GetInstance().GetDebtMap<ExportObj>();
    auto existing = exportMap.GetResource(exportNodeId, exportKey);
    if (!existing) {
        return std::nullopt;
    }
    auto exportObj = *existing;
    exportObj.status.state = adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYING;
    exportObj.status.expectState = adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYED;
    prepareExport(exportObj);
    exportMap.PutResource(exportNodeId, exportKey, exportObj);
    if constexpr (!std::is_same_v<OnStored, std::nullptr_t>) {
        onStored(exportObj);
    }
    if (sendExport(exportNodeId, exportObj) != UBSE_OK) {
        onSendFailure(exportObj);
    }
    return {std::move(exportObj)};
}

// Connection setup or forwarding failed after export completed. The response
// and transport remain mode-specific, while the rollback order is shared.
template <class ExportObj, class ImportObj, class UpdateExport, class EraseImport, class Respond, class SendExport>
uint32_t LocalMasterRollbackBorrowAfterExport(ExportObj& exportObj, ImportObj& importObj,
                                              const std::string& exportNodeId, UpdateExport updateExport,
                                              EraseImport eraseImport, Respond respond, SendExport sendExport)
{
    exportObj.status.expectState = adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYED;
    updateExport(exportObj, adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYING);
    eraseImport(importObj);
    importObj.status.state = adapter_plugins::mmi::UBSE_MEM_STATE_FAILED;
    scheduler::SchedulerImpl::GetInstance().MemoryObjChangeHandler(importObj);
    respond();
    return sendExport(exportNodeId, exportObj);
}

// Shared defaults for FD/NUMA; each API supplies its state helpers, metadata
// and connection setup. ADDR overrides the ordering and failure notification.
struct LocalMasterBorrowOps {
    static constexpr bool STORE_EXPORT_BEFORE_PREPARE = false;
    static constexpr bool NOTIFY_AFTER_IMPORT_UPDATE = false;
    static constexpr bool NOTIFY_IMPORT_ON_EXPORT_FAILURE = false;
    static constexpr auto PREPARE_FAULT = MemFault::BORROW_FAULT_IMPORT_INTERNAL;
    static constexpr const char* EXPORT_FAILURE_MSG = "Failed to export.";

    template <class ExportObj, class ImportObj>
    static size_t GetSize(const ExportObj&, const ImportObj& importObj)
    {
        return importObj.req.size;
    }

    template <class ExportObj, class ImportObj>
    static const std::string& GetAdviceRequestNodeId(const ExportObj& exportObj, const ImportObj&)
    {
        return exportObj.req.importNodeId;
    }

    template <class Obj>
    static uint32_t SendImport(const Obj& obj, bool isMaster, const std::string& nodeId)
    {
        return SendObj(nodeId, obj, isMaster);
    }

    template <class Obj>
    static uint32_t SendExport(const Obj& obj, bool isMaster, const std::string& nodeId)
    {
        return SendObj(nodeId, obj, isMaster);
    }
};

// FD/NUMA notify the scheduler before storing the running import. ADDR stores
// the export before preparing the import, and notifies after storing the import.
template <class Ops, class ExportObj, class ImportObj>
uint32_t LocalMasterCompleteBorrowExport(ExportObj& exportObj, ImportObj& importObj, UbseMemOperationResp& resp)
{
    const auto& name = exportObj.req.name;
    const auto& exportNodeId = traits::ObjTraits<ExportObj>::GetNodeId(exportObj);
    if (exportNodeId.empty()) {
        UBSE_LOG_ERROR << "Empty exportNodeId in CompleteLocalBorrowExport, name=" << name
                       << ", requestId=" << exportObj.req.requestId;
        return UBSE_ERROR_INVAL;
    }
    const auto& importNodeId = exportObj.req.importNodeId;
    const auto size = Ops::GetSize(exportObj, importObj);
    if (!LocalMasterAcceptAgentReport<AgentReport::CREATED>(exportObj)) {
        UBSE_LOG_INFO << "Ignore duplicate export created callback, name=" << name
                      << ", requestId=" << exportObj.req.requestId;
        return UBSE_OK;
    }
    if (exportObj.status.state != adapter_plugins::mmi::UBSE_MEM_EXPORT_SUCCESS) {
        UBSE_LOG_ERROR << "Failed to export, start to rollback. name=" << name
                       << ", requestId=" << exportObj.req.requestId << ", state=" << exportObj.status.state << ", "
                       << ubse::log::FormatRetCode(exportObj.errorCode);
        Ops::EraseExport(exportObj);
        Ops::EraseImport(importObj);
        if constexpr (Ops::NOTIFY_IMPORT_ON_EXPORT_FAILURE) {
            importObj.status.state = adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYED;
            scheduler::SchedulerImpl::GetInstance().MemoryObjChangeHandler(importObj);
        } else {
            auto failedObj = exportObj;
            failedObj.status.state = adapter_plugins::mmi::UBSE_MEM_STATE_FAILED;
            scheduler::SchedulerImpl::GetInstance().MemoryObjChangeHandler(failedObj);
        }
        return BuildOperationRespWhenFail(resp, name, exportObj.req.requestNodeId, Ops::EXPORT_FAILURE_MSG,
                                          exportObj.errorCode, Ops::OPERATION);
    }
    if constexpr (Ops::STORE_EXPORT_BEFORE_PREPARE) {
        Ops::UpdateExport(exportObj, exportObj.status.state);
    }
    auto ret = Ops::PrepareImport(exportObj, importObj, exportNodeId, importNodeId);
    const bool prepared = ret == UBSE_OK;
    if (prepared) {
        if constexpr (Ops::NOTIFY_AFTER_IMPORT_UPDATE) {
            importObj.isCreateReportReceived = false;
            Ops::UpdateImport(importObj, adapter_plugins::mmi::UBSE_MEM_IMPORT_RUNNING);
            scheduler::SchedulerImpl::GetInstance().MemoryObjChangeHandler(exportObj);
        } else {
            LocalMasterAdvanceImportAfterExport(exportObj, importObj, Ops::UpdateExport, Ops::UpdateImport);
        }
        ret = Ops::SendImport(importObj, true, importNodeId);
        if (ret == UBSE_OK) {
            return UBSE_OK;
        }
    }
    UBSE_LOG_ERROR << "Failed to " << (prepared ? "send" : "prepare") << " import, name=" << name
                   << ", requestId=" << exportObj.req.requestId << ", " << ubse::log::FormatRetCode(ret);
    const auto fault = prepared ? MemFault::BORROW_MASTER_TO_IM_SEND_FAILED : Ops::PREPARE_FAULT;
    BorrowFailedAdvice({fault, name, Ops::MEM_TYPE, size, exportNodeId, importNodeId,
                        Ops::GetAdviceRequestNodeId(exportObj, importObj)});
    return LocalMasterRollbackBorrowAfterExport(
        exportObj, importObj, exportNodeId, Ops::UpdateExport, Ops::EraseImport,
        [&] {
            BuildOperationRespWhenFail(resp, name, exportObj.req.requestNodeId, "Failed to import", UBSE_ERR_INTERNAL,
                                       Ops::OPERATION);
        },
        [&](const auto& nodeId, const auto& obj) { return Ops::SendExport(obj, true, nodeId); });
}

// Called after the import ledger entry has been removed and the export node
// has passed its maintenance check. An empty result means a single import.
template <class ExportObj, class ReturnReq, class PrepareExport, class SendExport, class OnSendFailure>
std::optional<uint32_t> LocalMasterSendExportDestroyAfterImport(const std::string& exportNodeId,
                                                                const std::string& exportKey, const ReturnReq& req,
                                                                PrepareExport prepareExport, SendExport sendExport,
                                                                OnSendFailure onSendFailure)
{
    auto& exportMap = debt::UbseMemDebtLedger::GetInstance().GetDebtMap<ExportObj>();
    auto existing = exportMap.GetResource(exportNodeId, exportKey);
    if (!existing) {
        return std::nullopt;
    }
    auto exportObj = *existing;
    exportObj.status.state = adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYING;
    exportObj.status.expectState = adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYED;
    exportObj.returnReq = req;
    exportObj.isDestroyedReportReceived = false;
    prepareExport(exportObj);
    exportMap.PutResource(exportNodeId, exportKey, exportObj);
    if (sendExport(exportNodeId, exportObj) != UBSE_OK) {
        return onSendFailure(exportObj);
    }
    return UBSE_OK;
}

// ADDR keeps the existing request ID during local return; SetRequestId is false
// for that mode.
template <bool SetRequestId = true, class ImportObj, class ReturnReq, class UpdateImport, class SendImport,
          class OnSendFailure>
uint32_t LocalMasterSendUnimport(ImportObj& importObj, const ReturnReq& req, UpdateImport updateImport,
                                 SendImport sendImport, OnSendFailure onSendFailure)
{
    importObj.status.expectState = adapter_plugins::mmi::UBSE_MEM_IMPORT_DESTROYED;
    importObj.status.state = adapter_plugins::mmi::UBSE_MEM_IMPORT_DESTROYING;
    if constexpr (SetRequestId) {
        importObj.req.requestId = req.requestId;
    }
    importObj.isDestroyedReportReceived = false;
    updateImport(importObj, adapter_plugins::mmi::UBSE_MEM_IMPORT_DESTROYING);
    if (sendImport(importObj) != UBSE_OK) {
        return onSendFailure();
    }
    return UBSE_OK;
}

} // namespace ubse::mem::controller

#undef MODULE_LOG_NAME

#endif // UBSE_MEM_LOCAL_BORROW_FLOW_HPP
