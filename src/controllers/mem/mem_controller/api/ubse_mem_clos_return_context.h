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

#ifndef UBSE_MEM_CLOS_RETURN_CONTEXT_H
#define UBSE_MEM_CLOS_RETURN_CONTEXT_H

#include "ubse_mem_advice.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_controller_def.h"
#include "ubse_mem_global_ledger_summary_store.h"

// 运行层级：GlobalMaster（双层 CLOS）
// 职责与流向：加载全局账本摘要，校验归还状态和请求权限，判断是否允许归还。

namespace ubse::mem::controller {

struct GlobalMasterReturnContext {
    UbseGlobalLedgerSummaryItem exportItem{};
    UbseGlobalLedgerSummaryItem importItem{};
    std::string importNodeId{};
    std::string exportNodeId{};
    bool hasExport{false};
    bool hasImport{false};
};

using ClosSummaryGetter = UbseResult (UbseGlobalLedgerSummaryStore::*)(const std::string&, const std::string&,
                                                                       UbseGlobalLedgerSummaryItem&) const;

inline uint32_t GlobalMasterCheckReturnItemState(const UbseMemReturnReq& req, const UbseGlobalLedgerSummaryItem& item,
                                                 UbseMemState successState, UbseMemState destroyingState, MemType type,
                                                 MemOperationType operation, UbseMemOperationResp& resp)
{
    if (item.state == successState) {
        return UBSE_OK;
    }
    if (item.state == UBSE_MEM_EXPORT_DESTROYED || item.state == UBSE_MEM_IMPORT_DESTROYED) {
        BorrowFailedAdvice(
            {MemFault::RETURN_NAME_NOT_EXIST, req.name, type, 0, "", req.importNodeId, req.requestNodeId});
        BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Memory does not exist", UBSE_ERR_NOT_EXIST,
                                   operation);
        return UBSE_ERR_NOT_EXIST;
    }
    auto errCode = item.state == destroyingState ? UBSE_ERR_DELETING : UBSE_ERR_CREATING;
    BorrowFailedAdvice({MemFault::RETURN_REQ_CONFLICT, req.name, type, 0, "", req.importNodeId, req.requestNodeId});
    BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "resource is being borrowed or returned.", errCode,
                               operation);
    return errCode;
}

inline uint32_t GlobalMasterLoadReturnContext(const UbseMemReturnReq& req, GlobalMasterReturnContext& ctx,
                                              UbseMemOperationResp& resp, ClosSummaryGetter getExport,
                                              ClosSummaryGetter getImport, MemType type, MemOperationType operation)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    ctx.importNodeId = req.importNodeId;
    ctx.hasExport = (store.*getExport)(req.name, ctx.importNodeId, ctx.exportItem) == UBSE_OK &&
                    ctx.exportItem.state != UBSE_MEM_EXPORT_DESTROYED;
    ctx.hasImport = (store.*getImport)(req.name, ctx.importNodeId, ctx.importItem) == UBSE_OK &&
                    ctx.importItem.state != UBSE_MEM_IMPORT_DESTROYED;
    if (!ctx.hasExport && !ctx.hasImport) {
        BorrowFailedAdvice(
            {MemFault::RETURN_NAME_NOT_EXIST, req.name, type, 0, "", req.importNodeId, req.requestNodeId});
        BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Memory does not exist", UBSE_ERR_NOT_EXIST,
                                   operation);
        return UBSE_ERR_NOT_EXIST;
    }
    if (ctx.hasExport) {
        ctx.exportNodeId = ctx.exportItem.exportNumaInfos.empty() ? "" : ctx.exportItem.exportNumaInfos[0].nodeId;
        auto errCode = GlobalMasterCheckReturnItemState(req, ctx.exportItem, UBSE_MEM_EXPORT_SUCCESS,
                                                        UBSE_MEM_EXPORT_DESTROYING, type, operation, resp);
        if (errCode != UBSE_OK) {
            return errCode;
        }
    } else if (ctx.hasImport && !ctx.importItem.exportNumaInfos.empty()) {
        // 仅剩导入记录时，FD/NUMA/ADDR 仍需识别原导出节点。
        ctx.exportNodeId = ctx.importItem.exportNumaInfos[0].nodeId;
    }
    if (ctx.hasImport) {
        auto errCode = GlobalMasterCheckReturnItemState(req, ctx.importItem, UBSE_MEM_IMPORT_SUCCESS,
                                                        UBSE_MEM_IMPORT_DESTROYING, type, operation, resp);
        if (errCode != UBSE_OK) {
            return errCode;
        }
    }
    return UBSE_OK;
}

struct ClosReturnAdmission {
    bool ready{false};
    uint32_t result{UBSE_OK};
};

template <class CheckPermission, class OnAuthFailure>
ClosReturnAdmission GlobalMasterCheckReturnAdmissionWithAuth(const UbseMemReturnReq& req,
                                                             GlobalMasterReturnContext& ctx, UbseMemOperationResp& resp,
                                                             MemType type, MemOperationType operation,
                                                             ClosSummaryGetter getExport, ClosSummaryGetter getImport,
                                                             CheckPermission checkPermission,
                                                             OnAuthFailure onAuthFailure)
{
    InitializeResponse(req, resp);
    if (!IsMemBorrowFeatureSupported()) {
        BorrowFailedAdvice(
            {MemFault::RETURN_CHIP_NOT_SUPPORTED, req.name, type, 0, "", req.requestNodeId, req.requestNodeId});
        return {false, BuildMemFeatureNotSupportedResp(resp, req.name, req.requestNodeId, operation)};
    }
    if (auto errCode = GlobalMasterLoadReturnContext(req, ctx, resp, getExport, getImport, type, operation);
        errCode != UBSE_OK) {
        return {false, errCode};
    }
    const auto& udsInfo = ctx.hasExport ? ctx.exportItem.userInfo : ctx.importItem.userInfo;
    if (!checkPermission(udsInfo, ctx)) {
        onAuthFailure(udsInfo);
        BorrowFailedAdvice(
            {MemFault::RETURN_AUTH_FAILED, req.name, type, 0, ctx.exportNodeId, req.importNodeId, req.requestNodeId});
        return {false, BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Error auth", UBSE_ERR_AUTH_FAILED,
                                                  operation)};
    }
    return {true, UBSE_OK};
}

template <class OnAuthFailure>
ClosReturnAdmission GlobalMasterCheckReturnAdmission(const UbseMemReturnReq& req, const std::string& realRequestNodeId,
                                                     GlobalMasterReturnContext& ctx, UbseMemOperationResp& resp,
                                                     MemType type, MemOperationType operation,
                                                     ClosSummaryGetter getExport, ClosSummaryGetter getImport,
                                                     OnAuthFailure onAuthFailure)
{
    return GlobalMasterCheckReturnAdmissionWithAuth(
        req, ctx, resp, type, operation, getExport, getImport,
        [&](const UbseUdsInfo& udsInfo, const GlobalMasterReturnContext& returnCtx) {
            return CheckCommonReturnPermission(udsInfo, req.udsInfo, realRequestNodeId, returnCtx.importNodeId,
                                               returnCtx.exportNodeId);
        },
        onAuthFailure);
}

} // namespace ubse::mem::controller

#endif // UBSE_MEM_CLOS_RETURN_CONTEXT_H
