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

#ifndef UBSE_MEM_CLOS_GLOBAL_CALLBACK_HPP
#define UBSE_MEM_CLOS_GLOBAL_CALLBACK_HPP

#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_global_ledger_summary_store.h"
#include "../logging_lock_guard.h"
#include "traits/ubse_obj_traits.hpp"
#include "ubse_mem_clos_callback_flow.hpp"

// 运行层级：GlobalMaster（双层 CLOS）
// 职责与流向：分发级联主上报的导入、导出回调，处理借用失败。

namespace ubse::mem::controller {

// 调用方负责对象校验；借用回调须匹配摘要的状态和请求 ID。
// 三个处理函数分别处理销毁、借用成功和借用失败。
template <class Obj, auto GetSummary, class OnDestroy, class OnSuccess, class OnFailure>
uint32_t GlobalMasterDispatchCallback(const Obj& obj, OnDestroy onDestroy, OnSuccess onSuccess, OnFailure onFailure)
{
    using Traits = traits::ObjTraits<Obj>;
    if (!IsValidClosCallbackState(obj)) {
        return UBSE_OK;
    }
    auto lock = LoggingLockGuard(GenerateExportObjKey(obj.req.name, obj.req.importNodeId));
    UbseGlobalLedgerSummaryItem item{};
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    if ((store.*GetSummary)(obj.req.name, obj.req.importNodeId, item) != UBSE_OK ||
        item.requestId != obj.req.requestId) {
        return UBSE_OK;
    }
    if (obj.status.expectState == Traits::DESTROYED_STATE) {
        return item.state == Traits::DESTROYING_STATE ? onDestroy() : UBSE_OK;
    }
    if (item.state != Traits::RUNNING_STATE) {
        return UBSE_OK;
    }
    return obj.status.state == Traits::DESTROYED_STATE ? onFailure() : onSuccess();
}

template <auto RemoveExport, auto RemoveImport, class ExportObj, class Notify>
uint32_t GlobalMasterHandleExportFailure(const ExportObj& obj, const std::string& exportNodeId,
                                         MemOperationType operation, Notify notify)
{
    const auto& name = obj.req.name;
    const auto& importNodeId = obj.req.importNodeId;
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    (store.*RemoveExport)(exportNodeId, name, importNodeId);
    (store.*RemoveImport)(importNodeId, name, importNodeId);
    auto failedObj = obj;
    failedObj.status.state = UBSE_MEM_STATE_FAILED;
    notify(failedObj);
    UbseMemOperationResp resp{.name = name, .requestNodeId = obj.req.requestNodeId, .requestId = obj.req.requestId};
    return BuildOperationRespWhenFail(resp, name, obj.req.requestNodeId, "Failed to export", obj.errorCode, operation);
}

template <class ImportObj, class Rollback>
uint32_t GlobalMasterHandleImportFailure(const ImportObj& obj, const std::string& exportNodeId,
                                         MemOperationType operation, Rollback rollback)
{
    rollback(obj, exportNodeId);
    UbseMemOperationResp resp{
        .name = obj.req.name, .requestNodeId = obj.req.requestNodeId, .requestId = obj.req.requestId};
    return BuildOperationRespWhenFail(resp, obj.req.name, obj.req.requestNodeId, "Failed to import.", obj.errorCode,
                                      operation);
}

} // namespace ubse::mem::controller

#endif // UBSE_MEM_CLOS_GLOBAL_CALLBACK_HPP
