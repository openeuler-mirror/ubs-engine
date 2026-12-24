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

#ifndef UBSE_MEM_CLOS_CALLBACK_FLOW_HPP
#define UBSE_MEM_CLOS_CALLBACK_FLOW_HPP

#include "ubse_logger.h"
#include "ubse_mem_advice.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_debt_ledger.h"
#include "ubse_mem_util.h"
#include "../logging_lock_guard.h"
#include "traits/ubse_obj_traits.hpp"

#define MODULE_LOG_NAME "ubse"

// 运行层级：CascadeMaster（双层 CLOS），与 GlobalMaster 共用 IsValidClosCallbackState
// 职责与流向：向全局主转发请求；收到 Agent 回告后更新本域账本，再向全局主转发。

namespace ubse::mem::controller {

template <class Req, class Ops>
void CascadeMasterSendReqToGlobalMaster(const Req& req, UbseMemOperationResp& resp)
{
    resp.requestId = req.requestId;
    resp.name = req.name;
    if (Ops::Forward(req) != UBSE_OK) {
        BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, Ops::FAIL_MSG, UBSE_ERR_COM_FAILED,
                                   Ops::OPERATION_TYPE);
    }
}

template <class Obj>
void ReportForwardFailure(const Obj& obj, uint32_t result, bool localObjectMissing)
{
    using ObjTrait = traits::ObjTraits<Obj>;
    const bool returning = obj.status.expectState == ObjTrait::DESTROYED_STATE;
    UBSE_LOG_ERROR << "Failed to forward " << ObjTrait::OBJ_NAME << " callback, name=" << obj.req.name
                   << ", requestId=" << obj.req.requestId << ", result=" << result;
    const auto fault = ObjTrait::IS_IMPORT ?
                           (returning ? MemFault::RETURN_IMPORT_SEND_FAILED : MemFault::BORROW_IMPORT_SEND_FAILED) :
                           (returning ? MemFault::RETURN_EXPORT_SEND_FAILED : MemFault::BORROW_EXPORT_SEND_FAILED);
    size_t adviceSize = 0;
    if (!localObjectMissing) {
        if constexpr (ObjTrait::MEM_TYPE == MemType::ADDR) {
            adviceSize = ubse::mem::util::GetAddrSize(obj.req);
        } else {
            adviceSize = obj.req.size;
        }
    }
    BorrowFailedAdvice(
        {fault, obj.req.name, ObjTrait::MEM_TYPE, adviceSize, "", obj.req.importNodeId, obj.req.requestNodeId});
}

template <class Obj>
bool IsValidClosCallbackState(const Obj& obj)
{
    using Traits = traits::ObjTraits<Obj>;
    const bool validExpect = obj.status.expectState == Traits::DESTROYED_STATE ||
                             obj.status.expectState == Traits::SUCCESS_STATE;
    const bool validState = obj.status.state == Traits::SUCCESS_STATE || obj.status.state == Traits::DESTROYED_STATE;
    if (!validExpect || !validState) {
        UBSE_LOG_INFO << "Ignoring invalid " << Traits::OBJ_NAME << " callback, name=" << obj.req.name
                      << ", requestId=" << obj.req.requestId << ", state=" << obj.status.state
                      << ", expectState=" << obj.status.expectState;
        return false;
    }
    return true;
}

template <class Obj>
auto ExpectedClosPendingState(const Obj& obj)
{
    using Traits = traits::ObjTraits<Obj>;
    return obj.status.expectState == Traits::DESTROYED_STATE ? Traits::DESTROYING_STATE : Traits::RUNNING_STATE;
}

enum class CascadeCallbackAction
{
    IGNORE,
    FORWARD_ONLY,
    UPDATE_AND_FORWARD
};

template <class Obj>
CascadeCallbackAction ResolveCascadeCallbackAction(const Obj& obj, const Obj* stored)
{
    using Traits = traits::ObjTraits<Obj>;
    const bool returning = obj.status.expectState == Traits::DESTROYED_STATE;
    const bool localExecutor = Traits::GetNodeId(obj) == util::GetCurNodeId();
    if (!stored) {
        // 归还成功后可重试转发；本地执行侧也可能已经删账。
        if (obj.status.state == Traits::DESTROYED_STATE && (returning || localExecutor)) {
            return CascadeCallbackAction::FORWARD_ONLY;
        }
        UBSE_LOG_INFO << "Ignoring " << Traits::OBJ_NAME << " callback: no local object, name=" << obj.req.name
                      << ", requestId=" << obj.req.requestId << ", state=" << obj.status.state
                      << ", expectState=" << obj.status.expectState;
        return CascadeCallbackAction::IGNORE;
    }

    const bool sameRequest = stored->req.requestId == obj.req.requestId;
    // 级联主兼任执行节点时，借用成功或归还失败可能已由执行侧恢复为已借用状态。
    if (localExecutor && sameRequest && stored->status.state == Traits::SUCCESS_STATE &&
        stored->status.expectState == Traits::SUCCESS_STATE && obj.status.state == Traits::SUCCESS_STATE) {
        return CascadeCallbackAction::FORWARD_ONLY;
    }
    const auto pendingState = ExpectedClosPendingState(obj);
    if (sameRequest && stored->status.expectState == obj.status.expectState && stored->status.state == pendingState) {
        return CascadeCallbackAction::UPDATE_AND_FORWARD;
    }
    UBSE_LOG_INFO << "Ignoring mismatched " << Traits::OBJ_NAME << " callback, name=" << obj.req.name
                  << ", stored requestId=" << stored->req.requestId << ", stored state=" << stored->status.state
                  << ", stored expectState=" << stored->status.expectState
                  << ", incoming requestId=" << obj.req.requestId << ", incoming state=" << obj.status.state
                  << ", incoming expectState=" << obj.status.expectState;
    return CascadeCallbackAction::IGNORE;
}

template <class Obj, class DebtMap>
void ApplyCascadeCallbackToDebt(const Obj& obj, DebtMap& debtMap, const std::string& key)
{
    using Traits = traits::ObjTraits<Obj>;
    const auto& nodeId = Traits::GetNodeId(obj);
    if (obj.status.state == Traits::DESTROYED_STATE) {
        // 借用失败和归还成功都不再保留借用记录。
        debtMap.RemoveResource(nodeId, key);
    } else if (obj.status.expectState == Traits::DESTROYED_STATE) {
        // 归还失败只恢复本域账本，向全局主转发的仍是原始失败回调。
        Obj borrowed = obj;
        borrowed.returnReq = {};
        borrowed.status.expectState = Traits::SUCCESS_STATE;
        borrowed.errorCode = UBSE_OK;
        debtMap.PutResource(nodeId, key, borrowed);
    } else {
        debtMap.PutResource(nodeId, key, obj);
    }
}

template <class Obj, auto ForwardToGlobal>
uint32_t CascadeMasterForwardCallback(const Obj& obj)
{
    using Traits = traits::ObjTraits<Obj>;
    auto lock = LoggingLockGuard(GenerateExportObjKey(obj.req.name, obj.req.importNodeId));
    const auto& nodeId = Traits::GetNodeId(obj);
    if (nodeId.empty()) {
        return UBSE_ERROR;
    }
    if (!IsValidClosCallbackState(obj)) {
        return UBSE_OK;
    }

    auto& debtMap = debt::UbseMemDebtLedger::GetInstance().GetDebtMap<Obj>();
    const auto key = Traits::GetKey(obj);
    auto existing = debtMap.GetResource(nodeId, key);
    const auto action = ResolveCascadeCallbackAction(obj, existing.get());
    if (action == CascadeCallbackAction::IGNORE) {
        return UBSE_OK;
    }
    if (action == CascadeCallbackAction::UPDATE_AND_FORWARD) {
        ApplyCascadeCallbackToDebt(obj, debtMap, key);
    }

    const auto ret = ForwardToGlobal(obj);
    if (ret != UBSE_OK) {
        // 只回滚本次落账，保留待处理状态以便重试。
        if (action == CascadeCallbackAction::UPDATE_AND_FORWARD) {
            debtMap.PutResource(nodeId, key, *existing);
        }
        ReportForwardFailure(obj, ret, !existing);
    }
    return ret;
}

} // namespace ubse::mem::controller

#undef MODULE_LOG_NAME

#endif // UBSE_MEM_CLOS_CALLBACK_FLOW_HPP
