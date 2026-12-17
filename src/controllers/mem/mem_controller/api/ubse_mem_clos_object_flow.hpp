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

#ifndef UBSE_MEM_CLOS_OBJECT_FLOW_HPP
#define UBSE_MEM_CLOS_OBJECT_FLOW_HPP

#include <algorithm>

#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_debt_ledger.h"
#include "../logging_lock_guard.h"
#include "traits/ubse_obj_traits.hpp"
#include "ubse_mem_controller_common_api.hpp"

#define MODULE_LOG_NAME "ubse"

namespace ubse::mem::controller {

template <typename Obj>
bool MatchesClosDeleteMemIds(const Obj& obj, const Obj& existingObj)
{
    auto matches = [](const auto& lhs, const auto& rhs) {
        return lhs.empty() || rhs.empty() ||
               (lhs.size() == rhs.size() &&
                std::is_permutation(lhs.begin(), lhs.end(), rhs.begin(),
                                    [](const auto& a, const auto& b) { return a.memId == b.memId; }));
    };
    if constexpr (traits::ObjTraits<Obj>::IS_IMPORT) {
        return matches(obj.status.importResults, existingObj.status.importResults);
    } else {
        return matches(obj.status.exportObmmInfo, existingObj.status.exportObmmInfo);
    }
}

// ForwardToGlobal 只执行 RPC 转发；调用期间仍持有资源锁，不能传入会再次加锁的回调入口。
// 级联主收到全局主的销毁对象：以本地全量账本为准下发，失败时恢复原状态。
template <typename Obj, auto ForwardToGlobal>
uint32_t CascadeMasterHandleGlobalObjDelete(const Obj& obj)
{
    using Traits = traits::ObjTraits<Obj>;
    const auto& nodeId = Traits::GetNodeId(obj);
    const auto key = Traits::GetKey(obj);
    auto& debtMap = debt::UbseMemDebtLedger::GetInstance().GetDebtMap<Obj>();
    auto existingObj = debtMap.GetResource(nodeId, key);
    if (!existingObj || existingObj->status.state == Traits::DESTROYED_STATE) {
        Obj callbackObj = obj;
        callbackObj.status.state = Traits::DESTROYED_STATE;
        callbackObj.status.expectState = Traits::DESTROYED_STATE;
        debtMap.RemoveResource(nodeId, key);
        return ForwardToGlobal(callbackObj);
    }
    auto rejectDelete = [&](Obj failObj, uint32_t errCode) {
        failObj.status.state = Traits::SUCCESS_STATE;
        failObj.status.expectState = Traits::DESTROYED_STATE;
        failObj.errorCode = errCode;
        return ForwardToGlobal(failObj);
    };
    if (existingObj->status.state == Traits::DESTROYING_STATE) {
        if (existingObj->req.requestId == obj.req.requestId) {
            return UBSE_OK;
        }
        return rejectDelete(obj, UBSE_ERR_DELETING);
    }
    if (existingObj->status.state != Traits::SUCCESS_STATE) {
        return rejectDelete(obj, UBSE_ERR_CREATING);
    }
    if (!MatchesClosDeleteMemIds(obj, *existingObj)) {
        UBSE_LOG_WARN << "Delete memId mismatch for " << Traits::OBJ_NAME << ", name=" << obj.req.name
                                    << ", nodeId=" << nodeId << ", requestId=" << obj.req.requestId;
        return rejectDelete(obj, UBSE_ERR_NOT_EXIST);
    }

    Obj storeObj = *existingObj;
    storeObj.req.requestId = obj.req.requestId;
    storeObj.returnReq = obj.returnReq;
    storeObj.status.state = Traits::DESTROYING_STATE;
    storeObj.status.expectState = Traits::DESTROYED_STATE;
    debtMap.PutResource(nodeId, key, storeObj);
    if (auto ret = SendObj<Obj>(nodeId, storeObj, true); ret != UBSE_OK) {
        Obj restoredObj = *existingObj;
        restoredObj.req.requestId = obj.req.requestId;
        restoredObj.returnReq = {};
        restoredObj.status.expectState = Traits::SUCCESS_STATE;
        debtMap.PutResource(nodeId, key, restoredObj);
        return rejectDelete(storeObj, ret);
    }
    return UBSE_OK;
}

// 级联主收到全局主的借用对象：已成功时幂等回告，否则落账并下发执行节点。
template <typename Obj, auto ForwardToGlobal>
uint32_t CascadeMasterHandleGlobalObjBorrow(const Obj& obj)
{
    using Traits = traits::ObjTraits<Obj>;
    const auto& nodeId = Traits::GetNodeId(obj);
    const auto key = Traits::GetKey(obj);
    auto& debtMap = debt::UbseMemDebtLedger::GetInstance().GetDebtMap<Obj>();
    auto existingObj = debtMap.GetResource(nodeId, key);
    if (existingObj && existingObj->status.state == Traits::DESTROYED_STATE) {
        debtMap.RemoveResource(nodeId, key);
        existingObj.reset();
    }
    auto rejectBorrow = [&](uint32_t errCode) {
        Obj failObj = obj;
        failObj.status.state = Traits::DESTROYED_STATE;
        failObj.status.expectState = Traits::SUCCESS_STATE;
        failObj.errorCode = errCode;
        return ForwardToGlobal(failObj);
    };
    // 卸载尚未完成时拒绝新借用，避免覆盖本地全量账本和卸载回调的匹配状态。
    if (existingObj && (existingObj->status.expectState == Traits::DESTROYED_STATE ||
                        existingObj->status.state == Traits::DESTROYING_STATE)) {
        return rejectBorrow(UBSE_ERR_DELETING);
    }
    if (existingObj && existingObj->status.state == Traits::RUNNING_STATE &&
        existingObj->req.requestId == obj.req.requestId) {
        return UBSE_OK;
    }
    if (existingObj && existingObj->status.state != Traits::SUCCESS_STATE &&
        existingObj->req.requestId != obj.req.requestId) {
        UBSE_LOG_WARN << "Conflicting " << Traits::OBJ_NAME << ", name=" << obj.req.name
                                    << ", importNodeId=" << obj.req.importNodeId
                                    << ", storedRequestId=" << existingObj->req.requestId
                                    << ", requestId=" << obj.req.requestId;
        return rejectBorrow(UBSE_ERR_CREATING);
    }
    if (existingObj && existingObj->status.state == Traits::SUCCESS_STATE) {
        Obj callbackObj = *existingObj;
        callbackObj.req.requestNodeId = obj.req.requestNodeId;
        callbackObj.req.requestId = obj.req.requestId;
        callbackObj.status.expectState = Traits::SUCCESS_STATE;
        return ForwardToGlobal(callbackObj);
    }

    Obj storeObj = obj;
    storeObj.status.state = Traits::RUNNING_STATE;
    storeObj.status.expectState = Traits::SUCCESS_STATE;
    debtMap.PutResource(nodeId, key, storeObj);
    if (auto ret = SendObj<Obj>(nodeId, storeObj, true); ret != UBSE_OK) {
        debtMap.RemoveResource(nodeId, key);
        return rejectBorrow(ret);
    }
    return UBSE_OK;
}

template <typename Obj, auto ForwardToGlobal>
uint32_t CascadeMasterHandlerGlobalObj(const Obj& obj)
{
    using Traits = traits::ObjTraits<Obj>;
    auto lock = LoggingLockGuard(Traits::GetLockKey(obj));
    if (Traits::GetNodeId(obj).empty()) {
        UBSE_LOG_ERROR << "Empty nodeId in cascade global " << Traits::OBJ_NAME
                                     << " handler, name=" << obj.req.name << ", requestId=" << obj.req.requestId;
        Obj failObj = obj;
        const bool isDelete = (obj.status.expectState == Traits::DESTROYED_STATE);
        failObj.status.state = isDelete ? Traits::SUCCESS_STATE : Traits::DESTROYED_STATE;
        failObj.status.expectState = isDelete ? Traits::DESTROYED_STATE : Traits::SUCCESS_STATE;
        failObj.errorCode = UBSE_ERR_INVALID_ARG;
        return ForwardToGlobal(failObj);
    }
    if (obj.status.expectState == Traits::DESTROYED_STATE) {
        return CascadeMasterHandleGlobalObjDelete<Obj, ForwardToGlobal>(obj);
    }
    return CascadeMasterHandleGlobalObjBorrow<Obj, ForwardToGlobal>(obj);
}

} // namespace ubse::mem::controller

#undef MODULE_LOG_NAME

#endif // UBSE_MEM_CLOS_OBJECT_FLOW_HPP
