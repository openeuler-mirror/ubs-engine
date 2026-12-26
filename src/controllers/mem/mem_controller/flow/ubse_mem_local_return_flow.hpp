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

#ifndef UBSE_MEM_LOCAL_RETURN_FLOW_HPP
#define UBSE_MEM_LOCAL_RETURN_FLOW_HPP

#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_debt_info_query.h"
#include "ubse_mem_scheduler_impl.h"

// 运行层级：LocalMaster（单层 CLOS / 电组网）
// 职责与流向：加载归还对象，向 Agent 下发卸载请求并处理销毁回调。

namespace ubse::mem::controller {

// FD 和 NUMA 在此等待导入对账。
// ADDR 不等待，并将 WaitForLedger 设为 false。
template <bool WaitForLedger, class ImportObj, class ExportObj, class Req, class OnWaitFailure, class OnMissing,
          class OnConflict>
uint32_t LocalMasterLoadReturnObjects(const Req& req, UbseMemBorrowStatus& status, ImportObj& importObj,
                                      ExportObj& exportObj, OnWaitFailure onWaitFailure, OnMissing onMissing,
                                      OnConflict onConflict)
{
    if constexpr (WaitForLedger) {
        if (auto ret = WaitInitLedgerSuccess(req.importNodeId); ret != UBSE_OK) {
            return onWaitFailure(ret);
        }
    }
    auto [importPtr, exportPtr] = debt::FindBorrowObjPair<ImportObj, ExportObj>(req.name, req.importNodeId);
    if (!importPtr && !exportPtr) {
        return onMissing();
    }
    status.hasImport = importPtr != nullptr;
    status.hasExport = exportPtr != nullptr;
    auto stage = GetMemStageByImportObjState(importPtr);
    if (stage != UbseMemStage::UBSE_CREATING && stage != UbseMemStage::UBSE_DELETING) {
        stage = GetMemStageByExportObjState(exportPtr);
    }
    if (stage == UbseMemStage::UBSE_CREATING || stage == UbseMemStage::UBSE_DELETING) {
        return onConflict(stage == UbseMemStage::UBSE_CREATING ? UBSE_ERR_CREATING : UBSE_ERR_DELETING);
    }
    importObj = status.hasImport ? *importPtr : ImportObj{};
    exportObj = status.hasExport ? *exportPtr : ExportObj{};
    return UBSE_OK;
}

enum class ExportInfoCheck
{
    BEFORE_STATE,
    AFTER_STATE,
};

// NUMA 在设置销毁状态之后检查位置信息，ADDR 和 FD 在此之前检查。
// ADDR 还会在下发前持久化销毁状态。
template <ExportInfoCheck CheckInfo, bool PersistDestroying, class ExportObj, class Req, class UpdateExport,
          class SendExport, class OnDestroyed, class OnSendFailure, class OnMissingInfo>
uint32_t LocalMasterStartSingleExportReturn(const Req& req, ExportObj& exportObj, UpdateExport updateExport,
                                            SendExport sendExport, OnDestroyed onDestroyed, OnSendFailure onSendFailure,
                                            OnMissingInfo onMissingInfo)
{
    if (exportObj.status.state == adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYED) {
        return onDestroyed();
    }
    if constexpr (CheckInfo == ExportInfoCheck::BEFORE_STATE) {
        if (exportObj.algoResult.exportNumaInfos.empty()) {
            return onMissingInfo();
        }
    }
    exportObj.req.requestId = req.requestId;
    exportObj.status.expectState = adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYED;
    exportObj.status.state = adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYING;
    exportObj.isDestroyedReportReceived = false;
    if constexpr (CheckInfo == ExportInfoCheck::AFTER_STATE) {
        if (exportObj.algoResult.exportNumaInfos.empty()) {
            return onMissingInfo();
        }
    }
    if constexpr (PersistDestroying) {
        updateExport(exportObj, adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYING);
    }
    const auto& exportNodeId = exportObj.algoResult.exportNumaInfos[0].nodeId;
    if (sendExport(exportNodeId, exportObj) != UBSE_OK) {
        return onSendFailure(exportNodeId);
    }
    return UBSE_OK;
}

enum class LocalMasterExportDestroyEvent
{
    DUPLICATE,
    FAILED,
    SUCCEEDED,
};

// onResult 统一承接失败与成功两种结果，由 event 区分分支，避免同签名的 onFailure/onSuccess 被写反。
template <class ExportObj, class UpdateExport, class EraseExport, class LogEvent, class OnResult>
uint32_t LocalMasterCompleteExportDestroy(ExportObj& exportObj, const std::string& exportNodeId,
                                          UbseMemOperationResp& resp, UpdateExport updateExport,
                                          EraseExport eraseExport, LogEvent logEvent, OnResult onResult)
{
    const auto& name = exportObj.req.name;
    if (!HasAgentAlreadyReported<ExportObj>(GenerateExportObjKey(name, exportObj.req.importNodeId), exportNodeId,
                                            &ExportObj::isDestroyedReportReceived)) {
        logEvent(LocalMasterExportDestroyEvent::DUPLICATE);
        return UBSE_OK;
    }
    exportObj.isDestroyedReportReceived = true;
    const auto& requestNodeId = exportObj.returnReq.requestNodeId;
    resp.requestNodeId = requestNodeId;
    resp.requestId = exportObj.returnReq.requestId;
    if (exportObj.status.state == adapter_plugins::mmi::UBSE_MEM_EXPORT_SUCCESS) {
        logEvent(LocalMasterExportDestroyEvent::FAILED);
        updateExport(exportObj, adapter_plugins::mmi::UBSE_MEM_EXPORT_SUCCESS);
        return requestNodeId.empty() ? UBSE_OK : onResult(LocalMasterExportDestroyEvent::FAILED, requestNodeId);
    }
    logEvent(LocalMasterExportDestroyEvent::SUCCEEDED);
    eraseExport(exportObj);
    scheduler::SchedulerImpl::GetInstance().MemoryObjChangeHandler(exportObj);
    return requestNodeId.empty() ? UBSE_OK : onResult(LocalMasterExportDestroyEvent::SUCCEEDED, requestNodeId);
}

// 显式表达是否把 requestId 拷贝到响应中，避免调用点出现裸 bool 模板实参。
struct WithResponseRequestId {
    static constexpr bool setResponseRequestId = true;
};

struct WithoutResponseRequestId {
    static constexpr bool setResponseRequestId = false;
};

// 一次归还下发失败的响应上下文：name/message/errorCode/operation 仅用于构造失败响应，成组传入避免平铺 4 个参数。
struct ReturnFailCtx {
    std::string name;
    std::string message;
    uint32_t errorCode;
    adapter_plugins::mmi::MemOperationType operation;
};

// 下发失败时先恢复为之前的成功状态，再上报该失败。
// NUMA 还会把 requestId 拷贝到响应中；FD 和 ADDR 保持不变。
template <class RequestIdPolicy = WithoutResponseRequestId, class Obj, class Req, class Update>
uint32_t LocalMasterRestoreReturnAfterSendFailure(Obj& obj, const Req& req, UbseMemOperationResp& resp,
                                                  const ReturnFailCtx& ctx,
                                                  adapter_plugins::mmi::UbseMemState successState, Update update)
{
    resp.name = ctx.name;
    resp.requestNodeId = req.requestNodeId;
    if constexpr (RequestIdPolicy::setResponseRequestId) {
        resp.requestId = req.requestId;
    }
    update(obj, successState);
    return BuildOperationRespWhenFail(resp, ctx.name, req.requestNodeId, ctx.message, ctx.errorCode, ctx.operation);
}

} // namespace ubse::mem::controller

#endif // UBSE_MEM_LOCAL_RETURN_FLOW_HPP
