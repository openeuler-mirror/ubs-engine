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

#ifndef UBSE_MEM_CLOS_RETURN_FLOW_HPP
#define UBSE_MEM_CLOS_RETURN_FLOW_HPP

#include "ubse_logger.h"
#include "ubse_mem_clos_return_context.h"
#include "ubse_mem_controller_def.h"
#include "ubse_mem_scheduler_impl.h"
#include "ubse_mem_clos_obj_build.hpp"

#define MODULE_LOG_NAME "ubse"

// 运行层级：GlobalMaster（双层 CLOS）
// 职责与流向：向级联主查询完整对象，下发卸载请求并处理销毁回调。

namespace ubse::mem::controller {

inline bool IsClosReturnObjectValid(const UbseMemAlgoResult& algo)
{
    return !algo.exportNumaInfos.empty() && !algo.importNumaInfos.empty() &&
           algo.exportNumaInfos.size() == algo.importNumaInfos.size();
}

enum class ClosFullQueryResult
{
    SUCCESS,
    QUERY_FAILED,
    INVALID_OBJECT,
};

template <bool IsExport, class Obj, class Query>
ClosFullQueryResult GlobalMasterQueryReturnFullObj(const UbseMemReturnReq& req, const std::string& nodeId, Obj& obj,
                                                   Query query)
{
    def::UbseMemDebtQueryRequest queryReq{};
    queryReq.name = req.name;
    queryReq.importNodeId = req.importNodeId;
    if constexpr (IsExport) {
        queryReq.exportNodeId = nodeId;
    } else {
        queryReq.importNodeId = nodeId;
    }
    if (query(queryReq, obj, true) != UBSE_OK || obj.req.name.empty()) {
        return ClosFullQueryResult::QUERY_FAILED;
    }
    if (!IsClosReturnObjectValid(obj.algoResult)) {
        return ClosFullQueryResult::INVALID_OBJECT;
    }
    return ClosFullQueryResult::SUCCESS;
}

template <bool IsExport, class Obj, class Query>
bool GlobalMasterQueryReturnFullObjOrRespond(const UbseMemReturnReq& req, const std::string& nodeId, Obj& obj,
                                             UbseMemOperationResp& resp, MemOperationType operation, Query query)
{
    const auto result = GlobalMasterQueryReturnFullObj<IsExport>(req, nodeId, obj, query);
    if (result == ClosFullQueryResult::SUCCESS) {
        return true;
    }
    const char* kind = IsExport ? "export" : "import";
    if (result == ClosFullQueryResult::QUERY_FAILED) {
        UBSE_LOG_ERROR << "Failed to query full " << kind << " obj from Cascade Master, name=" << req.name
                       << ", nodeId=" << nodeId << ", requestId=" << req.requestId;
        BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, std::string("Failed to query ") + kind + " obj.",
                                   UBSE_ERR_NOT_EXIST, operation);
        return false;
    }
    const auto& algo = obj.algoResult;
    UBSE_LOG_ERROR << "Full " << kind << " obj is invalid, name=" << req.name
                   << ", exportNumaInfos=" << algo.exportNumaInfos.size()
                   << ", importNumaInfos=" << algo.importNumaInfos.size() << ", requestId=" << req.requestId;
    BuildOperationRespWhenFail(resp, req.name, req.requestNodeId,
                               std::string(IsExport ? "Export" : "Import") + " obj is invalid.", UBSE_ERR_NOT_EXIST,
                               operation);
    return false;
}

template <auto Update, int64_t... ExtraArgs>
bool GlobalMasterUpdateSummary(UbseGlobalLedgerSummaryStore& store, const std::string& nodeId, const std::string& name,
                               const std::string& importNodeId, UbseMemState state)
{
    return (store.*Update)(nodeId, name, importNodeId, state, ExtraArgs...);
}

// The caller (GlobalMasterDispatchCallback) holds the borrow key lock and has verified
// that the summary is DESTROYING with a matching requestId.
template <auto RemoveExport, class ExportObj, class UpdateExport>
uint32_t GlobalMasterHandleExportDestroy(const ExportObj& exportObj, const std::string& exportNodeId, MemType type,
                                         MemOperationType operation, const char* modeName, UpdateExport updateExport)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    const auto& name = exportObj.req.name;
    const auto& importNodeId = exportObj.req.importNodeId;
    const auto& req = exportObj.returnReq;
    const auto& requestNodeId = req.requestNodeId;
    UbseMemOperationResp resp{.name = name, .requestNodeId = requestNodeId, .requestId = req.requestId};
    if (exportObj.status.state == UBSE_MEM_EXPORT_DESTROYED) {
        UBSE_LOG_INFO << modeName << " export return is successful, name=" << name
                      << ", requestId=" << exportObj.req.requestId;
        (store.*RemoveExport)(exportNodeId, name, importNodeId);
        auto notifyObj = exportObj;
        scheduler::SchedulerImpl::GetInstance().MemoryObjChangeHandler(notifyObj);
        if (requestNodeId.empty()) {
            return UBSE_OK;
        }
        auto ret = BuildOperationRespWhenSuccess(resp, UBSE_OK, operation);
        if (ret != UBSE_OK) {
            BorrowFailedAdvice(
                {MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, name, type, 0, exportNodeId, importNodeId, requestNodeId});
        }
        return ret;
    }
    UBSE_LOG_ERROR << modeName << " export return is unsuccessful, name=" << name
                   << ", requestId=" << exportObj.req.requestId;
    updateExport(store, exportNodeId, name, importNodeId, UBSE_MEM_EXPORT_SUCCESS);
    if (requestNodeId.empty()) {
        return UBSE_OK;
    }
    auto ret =
        BuildOperationRespWhenFail(resp, name, requestNodeId, "Failed to unexport", exportObj.errorCode, operation);
    if (ret != UBSE_OK) {
        BorrowFailedAdvice(
            {MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, name, type, 0, exportNodeId, importNodeId, requestNodeId});
    }
    return ret;
}

template <auto GetExport, auto RemoveImport, class ImportObj, class UpdateImport, class ForwardExport>
uint32_t GlobalMasterHandleImportDestroyed(const ImportObj& importObj, const std::string& importNodeId,
                                           const std::string& exportNodeId, MemType type, MemOperationType operation,
                                           const char* modeName, UpdateImport updateImport, ForwardExport forwardExport)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    const auto& name = importObj.req.name;
    const auto& req = importObj.returnReq;
    UbseMemOperationResp resp{.name = name, .requestNodeId = req.requestNodeId, .requestId = req.requestId};
    if (importObj.status.state != UBSE_MEM_IMPORT_DESTROYED) {
        UBSE_LOG_ERROR << "Failed to unimport " << modeName << ", name=" << name
                       << ", requestId=" << importObj.req.requestId;
        updateImport(store, importNodeId, name, importNodeId, UBSE_MEM_IMPORT_SUCCESS);
        if (req.requestNodeId.empty()) {
            return UBSE_OK;
        }
        auto ret = BuildOperationRespWhenFail(resp, name, req.requestNodeId, "Failed to unimport.", importObj.errorCode,
                                              operation);
        if (ret != UBSE_OK) {
            BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, name, type, 0, exportNodeId, importNodeId,
                                req.requestNodeId});
        }
        return ret;
    }
    (store.*RemoveImport)(importNodeId, name, importNodeId);
    auto notifyObj = importObj;
    scheduler::SchedulerImpl::GetInstance().MemoryObjChangeHandler(notifyObj);
    UbseGlobalLedgerSummaryItem exportItem{};
    if ((store.*GetExport)(name, importNodeId, exportItem) != UBSE_OK ||
        exportItem.state == UBSE_MEM_EXPORT_DESTROYED) {
        UBSE_LOG_INFO << "Success to delete single import, name=" << name << ", requestId=" << req.requestId;
        if (req.requestNodeId.empty()) {
            return UBSE_OK;
        }
        auto ret = BuildOperationRespWhenSuccess(resp, UBSE_OK, operation);
        if (ret != UBSE_OK) {
            BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, name, type, 0, exportNodeId, importNodeId,
                                req.requestNodeId});
        }
        return ret;
    }
    return forwardExport(importObj, exportNodeId, importNodeId, resp);
}

// 原子记录销毁状态和请求信息；转发失败时恢复原摘要。
template <class Obj, class Forward>
bool GlobalMasterForwardDestroyTransition(Obj& obj, bool isExport, const std::string& summaryNodeId,
                                          const std::string& name, const std::string& importNodeId, MemType type,
                                          uint64_t requestId, Forward forward)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    const auto destroyingState = isExport ? UBSE_MEM_EXPORT_DESTROYING : UBSE_MEM_IMPORT_DESTROYING;
    ClosTransitionSnapshot previous{};
    if (!store.UpdateClosTransition(type, isExport, summaryNodeId, name, importNodeId, destroyingState, requestId,
                                    obj.returnReq.requestNodeId, &previous)) {
        return false;
    }
    if (forward(obj) == UBSE_OK) {
        return true;
    }
    store.UpdateClosTransition(type, isExport, summaryNodeId, name, importNodeId, previous.state, previous.requestId,
                               previous.requestNodeId);
    return false;
}

template <class ExportObj, class ImportObj, class Forward>
uint32_t GlobalMasterForwardExportDestroyAfterImport(const ImportObj& importObj, const std::string& exportNodeId,
                                                     const std::string& importNodeId, UbseMemOperationResp& resp,
                                                     MemType type, MemOperationType operation,
                                                     const std::string& failureMessage, Forward forward)
{
    auto exportObj = BuildClosExportDestroyObj<ExportObj>(importObj);
    const auto& req = importObj.returnReq;
    exportObj.req.requestId = req.requestId;
    exportObj.returnReq = req;
    if (GlobalMasterForwardDestroyTransition(exportObj, true, exportNodeId, importObj.req.name, importNodeId, type,
                                             req.requestId, forward)) {
        return UBSE_OK;
    }
    BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_EX_SEND_FAILED, importObj.req.name, type, 0, exportNodeId,
                        importNodeId, req.requestNodeId});
    return BuildOperationRespWhenFail(resp, importObj.req.name, req.requestNodeId, failureMessage,
                                      UBSE_ERR_UNIMPORT_SUCCESS, operation);
}

template <class ImportObj, class Forward>
uint32_t GlobalMasterDispatchUnimport(const UbseMemReturnReq& req, const GlobalMasterReturnContext& ctx,
                                      ImportObj& importObj, UbseMemOperationResp& resp, MemType type,
                                      MemOperationType operation, Forward forward)
{
    importObj.req.name = req.name;
    importObj.req.importNodeId = ctx.importNodeId;
    importObj.req.requestNodeId = req.requestNodeId;
    importObj.req.requestId = req.requestId;
    importObj.req.udsInfo = ctx.importItem.userInfo;
    importObj.status.state = UBSE_MEM_IMPORT_DESTROYING;
    importObj.status.expectState = UBSE_MEM_IMPORT_DESTROYED;
    importObj.returnReq = req;
    if (GlobalMasterForwardDestroyTransition(importObj, false, ctx.importNodeId, req.name, ctx.importNodeId, type,
                                             req.requestId, forward)) {
        return UBSE_OK;
    }
    BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_IM_SEND_FAILED, req.name, type, 0, ctx.exportNodeId,
                        ctx.importNodeId, req.requestNodeId});
    return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Failed to send importObj.",
                                      UBSE_MEMCONTROLLER_ERROR_UNIMPORT_FAILED, operation);
}

template <class ExportObj, class Forward>
uint32_t GlobalMasterDispatchUnexport(const UbseMemReturnReq& req, const GlobalMasterReturnContext& ctx,
                                      ExportObj& exportObj, UbseMemOperationResp& resp, MemType type,
                                      MemOperationType operation, const std::string& failureAdviceImportNode,
                                      Forward forward)
{
    exportObj.req.requestId = req.requestId;
    exportObj.req.requestNodeId = req.requestNodeId;
    exportObj.req.importNodeId = req.importNodeId;
    exportObj.status.state = UBSE_MEM_EXPORT_DESTROYING;
    exportObj.status.expectState = UBSE_MEM_EXPORT_DESTROYED;
    exportObj.returnReq = req;
    if (GlobalMasterForwardDestroyTransition(exportObj, true, ctx.exportNodeId, req.name, req.importNodeId, type,
                                             req.requestId, forward)) {
        return UBSE_OK;
    }
    BorrowFailedAdvice({MemFault::RETURN_MASTER_TO_EX_SEND_FAILED, req.name, type, 0, ctx.exportNodeId,
                        failureAdviceImportNode, req.requestNodeId});
    return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Failed to send unexport.",
                                      UBSE_ERR_UNIMPORT_SUCCESS, operation);
}

template <class ImportObj, class QueryImport, class ForwardImport>
uint32_t GlobalMasterStartReturnExistImport(const UbseMemReturnReq& req, const GlobalMasterReturnContext& ctx,
                                            UbseMemOperationResp& resp, MemType type, MemOperationType operation,
                                            QueryImport queryImport, ForwardImport forwardImport)
{
    if (auto ret = WaitInitLedgerSuccess(ctx.importNodeId); ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::RETURN_IMPORT_IN_MAINTENANCE, req.name, type, 0, ctx.exportNodeId,
                            ctx.importNodeId, req.requestNodeId});
        return BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "importNode is not ok.", ret, operation);
    }
    ImportObj importObj{};
    if (auto ret = queryImport(req, ctx.importNodeId, importObj, resp); ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::RETURN_IMPORT_QUERY_FAILED, req.name, type, 0, ctx.exportNodeId, ctx.importNodeId,
                            req.requestNodeId});
        return ret;
    }
    return GlobalMasterDispatchUnimport(req, ctx, importObj, resp, type, operation, forwardImport);
}

template <class ExportObj, class QueryExport, class ForwardExport>
uint32_t GlobalMasterStartReturnSingleExport(const UbseMemReturnReq& req, const GlobalMasterReturnContext& ctx,
                                             UbseMemOperationResp& resp, MemType type, MemOperationType operation,
                                             const std::string& failureAdviceImportNode, QueryExport queryExport,
                                             ForwardExport forwardExport)
{
    ExportObj exportObj{};
    if (!queryExport(req, ctx.exportNodeId, exportObj, resp)) {
        BorrowFailedAdvice({MemFault::RETURN_EXPORT_QUERY_FAILED, req.name, type, 0, ctx.exportNodeId, req.importNodeId,
                            req.requestNodeId});
        return UBSE_ERR_NOT_EXIST;
    }
    return GlobalMasterDispatchUnexport(req, ctx, exportObj, resp, type, operation, failureAdviceImportNode,
                                        forwardExport);
}

} // namespace ubse::mem::controller

#undef MODULE_LOG_NAME

#endif // UBSE_MEM_CLOS_RETURN_FLOW_HPP
