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

namespace ubse::mem::controller {

template <class Req, class Ops>
void ForwardClosRequest(const Req& req, UbseMemOperationResp& resp)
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
    UBSE_LOGGER_ERROR("ubse", 0) << "Failed to forward " << ObjTrait::OBJ_NAME << " callback, name=" << obj.req.name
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
        UBSE_LOGGER_INFO("ubse", 0) << "Ignoring invalid " << Traits::OBJ_NAME << " callback, name=" << obj.req.name
                                    << ", requestId=" << obj.req.requestId << ", state=" << obj.status.state
                                    << ", expectState=" << obj.status.expectState;
        return false;
    }
    return true;
}

// 远端执行时按待处理状态落账，销毁成功可在删账后重试转发。
// 级联主兼任执行节点时，共享账本可能已由执行侧更新或删账，此时直接转发匹配的回调。
template <class Obj, auto ForwardToGlobal>
uint32_t ForwardClosCallback(const Obj& obj)
{
    using Traits = traits::ObjTraits<Obj>;
    auto lock = LoggingLockGuard(GenerateExportObjKey(obj.req.name, obj.req.importNodeId));
    auto& debtMap = debt::UbseMemDebtLedger::GetInstance().GetDebtMap<Obj>();
    const auto& nodeId = Traits::GetNodeId(obj);
    if (nodeId.empty()) {
        return UBSE_ERROR;
    }
    if (!IsValidClosCallbackState(obj)) {
        return UBSE_OK;
    }
    const bool returning = obj.status.expectState == Traits::DESTROYED_STATE;
    const bool isLocalExecNode = (nodeId == util::GetCurNodeId());
    const auto key = Traits::GetKey(obj);
    auto existing = debtMap.GetResource(nodeId, key);
    if (!existing) {
        if (obj.status.state == Traits::DESTROYED_STATE && (returning || isLocalExecNode)) {
            auto ret = ForwardToGlobal(obj);
            if (ret != UBSE_OK) {
                ReportForwardFailure(obj, ret, true);
            }
            return ret;
        }
        UBSE_LOGGER_INFO("ubse", 0) << "Ignoring " << Traits::OBJ_NAME
                                    << " callback: no local object, name=" << obj.req.name
                                    << ", requestId=" << obj.req.requestId << ", state=" << obj.status.state
                                    << ", expectState=" << obj.status.expectState;
        return UBSE_OK;
    }
    if (isLocalExecNode && existing->req.requestId == obj.req.requestId &&
        existing->status.state == Traits::SUCCESS_STATE && existing->status.expectState == Traits::SUCCESS_STATE &&
        obj.status.state == Traits::SUCCESS_STATE) {
        auto ret = ForwardToGlobal(obj);
        if (ret != UBSE_OK) {
            ReportForwardFailure(obj, ret, false);
        }
        return ret;
    }
    const auto pendingState = returning ? Traits::DESTROYING_STATE : Traits::RUNNING_STATE;
    if (existing->req.requestId != obj.req.requestId || existing->status.expectState != obj.status.expectState ||
        existing->status.state != pendingState) {
        UBSE_LOGGER_INFO("ubse", 0) << "Ignoring mismatched " << Traits::OBJ_NAME << " callback, name=" << obj.req.name
                                    << ", stored requestId=" << existing->req.requestId
                                    << ", stored state=" << existing->status.state
                                    << ", stored expectState=" << existing->status.expectState
                                    << ", incoming requestId=" << obj.req.requestId
                                    << ", incoming state=" << obj.status.state
                                    << ", incoming expectState=" << obj.status.expectState;
        return UBSE_OK;
    }
    // Restore the pending object on failure so a matching callback can be retried.
    if (obj.status.state == Traits::DESTROYED_STATE) {
        debtMap.RemoveResource(nodeId, key);
    } else if (returning) {
        Obj storedObj = obj;
        storedObj.returnReq = {};
        storedObj.status.expectState = Traits::SUCCESS_STATE;
        storedObj.errorCode = UBSE_OK;
        debtMap.PutResource(nodeId, key, storedObj);
    } else {
        debtMap.PutResource(nodeId, key, obj);
    }
    auto ret = ForwardToGlobal(obj);
    if (ret != UBSE_OK) {
        debtMap.PutResource(nodeId, key, *existing);
        ReportForwardFailure(obj, ret, false);
        return ret;
    }
    return UBSE_OK;
}

} // namespace ubse::mem::controller

#endif // UBSE_MEM_CLOS_CALLBACK_FLOW_HPP
