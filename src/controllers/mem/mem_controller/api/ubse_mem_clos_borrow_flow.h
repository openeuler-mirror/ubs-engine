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

#ifndef UBSE_MEM_CLOS_BORROW_FLOW_H
#define UBSE_MEM_CLOS_BORROW_FLOW_H

#include <type_traits>

#include "ubse_mem_advice.h"
#include "ubse_mem_clos_result.hpp"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_global_ledger_summary_store.h"
#include "ubse_mem_scheduler_impl.h"
#include "ubse_mmi_def.h"
#include "ubse_mmi_interface.h"
#include "traits/ubse_obj_traits.hpp"
#include "ubse_mem_clos_obj_build.hpp"

#define MODULE_LOG_NAME "ubse"

// 运行层级：GlobalMaster（双层 CLOS）
// 职责与流向：向级联主下发导出，导出成功后推进导入，处理借用成功与失败回滚。

namespace ubse::mem::controller {

template <class ExportObj>
struct GlobalMasterBorrowOps {
    using Store = UbseGlobalLedgerSummaryStore;
    using Item = UbseGlobalLedgerSummaryItem;
    void (Store::*putExport)(const std::string&, const Item&);
    void (Store::*putImport)(const std::string&, const Item&);
    void (Store::*removeExport)(const std::string&, const std::string&, const std::string&);
    void (Store::*removeImport)(const std::string&, const std::string&, const std::string&);
    UbseResult (*forwardExport)(const ExportObj&);
    MemType type;
    MemOperationType operation;
};

template <class Req>
UbseGlobalLedgerSummaryItem GlobalMasterBuildBorrowSummary(const Req& req, const UbseMemAlgoResult& algo,
                                                           UbseMemState state)
{
    UbseGlobalLedgerSummaryItem item{};
    item.name = req.name;
    item.importNodeId = req.importNodeId;
    item.requestId = req.requestId;
    item.requestNodeId = req.requestNodeId;
    item.blockSize = algo.blockSize;
    item.state = state;
    item.exportNumaInfos = algo.exportNumaInfos;
    item.userInfo = req.udsInfo;
    if constexpr (std::is_same_v<Req, UbseMemNumaBorrowReq>) {
        FillSummaryMetadata(item, req);
    } else if constexpr (std::is_same_v<Req, UbseMemAddrBorrowReq>) {
        FillSummaryMetadata(item, req);
    }
    return item;
}

template <class ExportObj, auto RemoveImport, class ImportObj, class UpdateExport, class ForwardExport,
          class NotifyFailed>
uint32_t GlobalMasterRollbackExport(const ImportObj& importObj, const std::string& exportNodeId,
                                    UpdateExport updateExport, ForwardExport forwardExport, NotifyFailed notifyFailed)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    const auto& importNodeId = importObj.req.importNodeId;
    (store.*RemoveImport)(importNodeId, importObj.req.name, importNodeId);
    auto failedObj = importObj;
    failedObj.status.state = UbseMemState::UBSE_MEM_STATE_FAILED;
    notifyFailed(failedObj);

    auto exportObj = BuildClosExportDestroyObj<ExportObj>(importObj);
    // Rollback is internal: a second fault must not turn the original borrow into a client return failure.
    store.UpdateClosTransition(traits::ObjTraits<ExportObj>::MEM_TYPE, true, exportNodeId, importObj.req.name,
                               importNodeId, UBSE_MEM_EXPORT_DESTROYING, importObj.req.requestId, "");
    auto ret = forwardExport(exportObj);
    if (ret != UBSE_OK) {
        updateExport(store, exportNodeId, importObj.req.name, importNodeId, UBSE_MEM_EXPORT_SUCCESS);
    }
    return ret;
}

template <class ImportObj, class Rollback>
uint32_t GlobalMasterRespondAndRollbackBorrow(const ImportObj& importObj, const std::string& exportNodeId,
                                              MemOperationType operation, Rollback rollback)
{
    UbseMemOperationResp resp{};
    resp.name = importObj.req.name;
    resp.requestNodeId = importObj.req.requestNodeId;
    resp.requestId = importObj.req.requestId;
    auto ret = BuildOperationRespWhenFail(resp, importObj.req.name, importObj.req.requestNodeId, "Failed to import",
                                          UBSE_ERR_INTERNAL, operation);
    rollback(importObj, exportNodeId);
    return ret;
}

// 账本摘要访问按 MemType 收敛，调用点不再各自组合 updateExport/updateImport/getImport 三件套。
template <MemType Type>
struct ClosSummaryAccess;

template <>
struct ClosSummaryAccess<MemType::FD> {
    static common::def::UbseResult GetImport(UbseGlobalLedgerSummaryStore& store, const std::string& name,
                                             const std::string& importNodeId, UbseGlobalLedgerSummaryItem& item)
    {
        return store.GetFdImportItem(name, importNodeId, item);
    }
    static bool UpdateExport(UbseGlobalLedgerSummaryStore& store,
                             const adapter_plugins::mmi::UbseMemFdBorrowExportObj& obj, const std::string& nodeId)
    {
        return store.UpdateNodeFdExportSuccess(nodeId, obj.req.name, obj.req.importNodeId,
                                               ClosMemIdsOf(obj.status.exportObmmInfo));
    }
    static bool UpdateImport(UbseGlobalLedgerSummaryStore& store, const std::string& nodeId, const std::string& name,
                             const std::string& importNodeId, UbseMemState state)
    {
        return store.UpdateNodeFdImportItem(nodeId, name, importNodeId, state);
    }
};

template <>
struct ClosSummaryAccess<MemType::NUMA> {
    static common::def::UbseResult GetImport(UbseGlobalLedgerSummaryStore& store, const std::string& name,
                                             const std::string& importNodeId, UbseGlobalLedgerSummaryItem& item)
    {
        return store.GetNumaImportItem(name, importNodeId, item);
    }
    static bool UpdateExport(UbseGlobalLedgerSummaryStore& store,
                             const adapter_plugins::mmi::UbseMemNumaBorrowExportObj& obj, const std::string& nodeId)
    {
        return store.UpdateNodeNumaExportSuccess(nodeId, obj.req.name, obj.req.importNodeId,
                                                 ClosMemIdsOf(obj.status.exportObmmInfo));
    }
    static bool UpdateImport(UbseGlobalLedgerSummaryStore& store, const std::string& nodeId, const std::string& name,
                             const std::string& importNodeId, UbseMemState state)
    {
        return store.UpdateNodeNumaImportItem(nodeId, name, importNodeId, state);
    }
};

template <>
struct ClosSummaryAccess<MemType::ADDR> {
    static common::def::UbseResult GetImport(UbseGlobalLedgerSummaryStore& store, const std::string& name,
                                             const std::string& importNodeId, UbseGlobalLedgerSummaryItem& item)
    {
        return store.GetAddrImportItem(name, importNodeId, item);
    }
    static bool UpdateExport(UbseGlobalLedgerSummaryStore& store,
                             const adapter_plugins::mmi::UbseMemAddrBorrowExportObj& obj, const std::string& nodeId)
    {
        return store.UpdateNodeAddrExportSuccess(nodeId, obj.req.name, obj.req.importNodeId,
                                                 ClosMemIdsOf(obj.status.exportObmmInfo));
    }
    static bool UpdateImport(UbseGlobalLedgerSummaryStore& store, const std::string& nodeId, const std::string& name,
                             const std::string& importNodeId, UbseMemState state)
    {
        return store.UpdateNodeAddrImportItem(nodeId, name, importNodeId, state);
    }
};

template <class ExportObj, class ImportObj>
void GlobalMasterMarkImportRunning(const ExportObj& exportObj, ImportObj& importObj)
{
    using SummaryAccess = ClosSummaryAccess<traits::ObjTraits<ExportObj>::MEM_TYPE>;
    importObj.status.expectState = UBSE_MEM_IMPORT_SUCCESS;
    importObj.status.state = UBSE_MEM_IMPORT_RUNNING;
    importObj.req.trustRingData.lendSignedDatas = exportObj.req.trustRingData.lendSignedDatas;
    auto notifyObj = exportObj;
    scheduler::SchedulerImpl::GetInstance().MemoryObjChangeHandler(notifyObj);
    const auto& req = exportObj.req;
    SummaryAccess::UpdateImport(UbseGlobalLedgerSummaryStore::GetInstance(), req.importNodeId, req.name,
                                req.importNodeId, UBSE_MEM_IMPORT_RUNNING);
}

// 导入占位丢失时故障流程已响应请求端，只回收导出；其他失败由 rollback 响应并回滚。
template <class ImportObj, class ExportObj, class PrepareImport, class ForwardImport, class Rollback,
          class RollbackExportOnly>
uint32_t GlobalMasterStartImportAfterExport(const ExportObj& exportObj, const std::string& exportNodeId,
                                            PrepareImport prepareImport, ForwardImport forwardImport, Rollback rollback,
                                            RollbackExportOnly rollbackExportOnly)
{
    const auto& name = exportObj.req.name;
    const auto& importNodeId = exportObj.req.importNodeId;
    using Traits = traits::ObjTraits<ExportObj>;
    using SummaryAccess = ClosSummaryAccess<Traits::MEM_TYPE>;
    constexpr MemType type = Traits::MEM_TYPE;
    constexpr MemFault prepareFault = (type == MemType::ADDR) ? MemFault::BORROW_FAULT_INTERNAL
                                                              : MemFault::BORROW_FAULT_IMPORT_INTERNAL;
    const size_t size = Traits::GetSize(exportObj);
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    ImportObj importObj{};
    importObj.req = exportObj.req;
    importObj.algoResult = exportObj.algoResult;
    importObj.exportObmmInfo = exportObj.status.exportObmmInfo;

    UbseGlobalLedgerSummaryItem importSummary{};
    if (SummaryAccess::GetImport(store, name, importNodeId, importSummary) != UBSE_OK) {
        UBSE_LOG_WARN << "Import removed, rolling back export only, name=" << name
                      << ", importNodeId=" << importNodeId << ", requestId=" << exportObj.req.requestId;
        return rollbackExportOnly(importObj, exportNodeId);
    }
    if constexpr (type == MemType::ADDR) {
        if (exportObj.status.exportObmmInfo.empty()) {
            UBSE_LOG_ERROR << "Invalid ADDR export result, name=" << name;
            importObj.errorCode = UBSE_ERR_INTERNAL;
            return rollback(importObj, exportNodeId);
        }
    }
    SummaryAccess::UpdateExport(store, exportObj, exportNodeId);
    if (prepareImport(exportObj, importObj, exportNodeId, importSummary) != UBSE_OK) {
        BorrowFailedAdvice({prepareFault, name, type, size, exportNodeId, importNodeId, exportObj.req.requestNodeId});
        return rollback(importObj, exportNodeId);
    }
    GlobalMasterMarkImportRunning(exportObj, importObj);
    if (forwardImport(importObj) != UBSE_OK) {
        BorrowFailedAdvice({MemFault::BORROW_MASTER_TO_IM_SEND_FAILED, name, type, size, exportNodeId, importNodeId,
                            exportObj.req.requestNodeId});
        return rollback(importObj, exportNodeId);
    }
    return UBSE_OK;
}

struct ClosImportSuccessPreparation {
    bool ready{false};
    uint32_t result{UBSE_OK};
};

// Preserve each mode's result validation and response fields before changing the summary to success.
template <class ImportObj, class PrepareResponse, class UpdateSummary, class SendResponse>
uint32_t GlobalMasterCompleteImportSuccess(const ImportObj& importObj, const std::string& importNodeId,
                                           const std::string& exportNodeId, MemType type, size_t size,
                                           PrepareResponse prepareResponse, UpdateSummary updateSummary,
                                           SendResponse sendResponse)
{
    const auto& name = importObj.req.name;
    UbseMemOperationResp resp{
        .name = name, .requestNodeId = importObj.req.requestNodeId, .requestId = importObj.req.requestId};
    auto preparation = prepareResponse(resp, importObj);
    if (!preparation.ready) {
        return preparation.result;
    }
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    updateSummary(store, importObj, importNodeId);
    auto notifyObj = importObj;
    scheduler::SchedulerImpl::GetInstance().MemoryObjChangeHandler(notifyObj);
    auto ret = sendResponse(resp);
    if (ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::BORROW_MASTER_TO_REQ_SEND_FAILED, name, type, size, exportNodeId, importNodeId,
                            importObj.req.requestNodeId});
    }
    return ret;
}

// All three modes persist both summaries before forwarding the export. A send failure
// must remove both entries and release the scheduler's allocation.
template <class Req, class ExportObj, class ImportObj>
uint32_t GlobalMasterStartBorrowExport(const GlobalMasterBorrowOps<ExportObj>& mode, const Req& req,
                                       const std::string& exportNodeId, size_t size, ExportObj& exportObj,
                                       const ImportObj& importObj, UbseMemOperationResp& resp)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    // ConstructBorrowObjs gives both objects the same algoResult and initial state.
    auto summary = GlobalMasterBuildBorrowSummary(req, exportObj.algoResult, exportObj.status.state);
    (store.*mode.putExport)(exportNodeId, summary);
    if (importObj.status.state != exportObj.status.state) {
        summary = GlobalMasterBuildBorrowSummary(req, importObj.algoResult, importObj.status.state);
    }
    (store.*mode.putImport)(req.importNodeId, summary);
    auto ret = mode.forwardExport(exportObj);
    if (ret == UBSE_OK) {
        return UBSE_OK;
    }
    (store.*mode.removeExport)(exportNodeId, req.name, req.importNodeId);
    (store.*mode.removeImport)(req.importNodeId, req.name, req.importNodeId);
    exportObj.status.state = UBSE_MEM_STATE_FAILED;
    scheduler::SchedulerImpl::GetInstance().MemoryObjChangeHandler(exportObj);
    BorrowFailedAdvice({MemFault::BORROW_MASTER_TO_EX_SEND_FAILED, req.name, mode.type, size, exportNodeId,
                        req.importNodeId, req.requestNodeId});
    BuildOperationRespWhenFail(resp, req.name, req.requestNodeId,
                               "Failed to Send export, export node is " + exportNodeId, UBSE_ERR_INTERNAL,
                               mode.operation);
    return ret;
}

} // namespace ubse::mem::controller

#undef MODULE_LOG_NAME

#endif // UBSE_MEM_CLOS_BORROW_FLOW_H
