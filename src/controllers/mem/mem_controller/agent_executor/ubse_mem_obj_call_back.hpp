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

#ifndef UBSE_MEM_OBJ_CALL_BACK_HPP
#define UBSE_MEM_OBJ_CALL_BACK_HPP

#include <string>

#include "ubse_election.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_mem_debt_ledger.h"
#include "../logging_lock_guard.h"
#include "traits/ubse_obj_traits.hpp"
#include "ubse_mem_controller_common_api.hpp"

#define MODULE_LOG_NAME "ubse"

namespace ubse::mem::controller {

// Agent 履行上下文：负责幂等判断、资源操作、账本维护和结果回告。
template <class Obj>
class AgentObjContext {
public:
    explicit AgentObjContext(const Obj& driveObj)
        : driveObj_(driveObj),
          name_(traits::ObjTraits<Obj>::GetKey(driveObj)),
          execNodeId_(traits::ObjTraits<Obj>::GetNodeId(driveObj)),
          driveState_(driveObj_.status.state)
    {
    }

    common::def::UbseResult ExecuteObj()
    {
        bool sendBack;
        {
            auto lock = LoggingLockGuard(traits::ObjTraits<Obj>::GetLockKey(driveObj_));
            sendBack = ExecuteAndUpdateLedger();
        }
        // 回告可能触发同一对象的处理，必须在资源锁外发送。
        return sendBack ? SendBack() : UBSE_OK;
    }

private:
    // 执行态 -> 完成态
    static adapter_plugins::mmi::UbseMemState CompletedState(adapter_plugins::mmi::UbseMemState state)
    {
        switch (state) {
            case adapter_plugins::mmi::UBSE_MEM_IMPORT_RUNNING:
                return adapter_plugins::mmi::UBSE_MEM_IMPORT_SUCCESS;
            case adapter_plugins::mmi::UBSE_MEM_IMPORT_DESTROYING:
                return adapter_plugins::mmi::UBSE_MEM_IMPORT_DESTROYED;
            case adapter_plugins::mmi::UBSE_MEM_EXPORT_RUNNING:
                return adapter_plugins::mmi::UBSE_MEM_EXPORT_SUCCESS;
            case adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYING:
                return adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYED;
            default:
                return state;
        }
    }

    // 执行态 -> 失败回滚态
    static adapter_plugins::mmi::UbseMemState FailedState(adapter_plugins::mmi::UbseMemState state)
    {
        switch (state) {
            case adapter_plugins::mmi::UBSE_MEM_IMPORT_RUNNING:
                return adapter_plugins::mmi::UBSE_MEM_IMPORT_DESTROYED;
            case adapter_plugins::mmi::UBSE_MEM_IMPORT_DESTROYING:
                return adapter_plugins::mmi::UBSE_MEM_IMPORT_SUCCESS;
            case adapter_plugins::mmi::UBSE_MEM_EXPORT_RUNNING:
                return adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYED;
            case adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYING:
                return adapter_plugins::mmi::UBSE_MEM_EXPORT_SUCCESS;
            default:
                return state;
        }
    }

    // 回告 master，失败时按 Policy 上报告警；主节点由发送层动态解析（回告重试时逐次刷新），
    // 保证选举切换窗口内 agent 本地执行与回告解耦：执行不依赖主节点是否就绪。
    common::def::UbseResult SendBack()
    {
        auto ret = ReportObjResultToMaster(driveObj_);
        if (ret != UBSE_OK) {
            traits::CallbackPolicy<Obj>::AdviceSendFailed(driveObj_, driveState_);
        }
        return ret;
    }

    // 返回值表示是否需要回告，而不是资源操作是否成功。
    bool ExecuteAndUpdateLedger()
    {
        using Policy = traits::CallbackPolicy<Obj>;
        auto& debtMap = debt::UbseMemDebtLedger::GetInstance().GetDebtMap<Obj>();
        auto existing = debtMap.GetResource(execNodeId_, name_);
        auto completedState = CompletedState(driveState_);
        const bool isDestroying = driveState_ == traits::ObjTraits<Obj>::DESTROYING_STATE;

        // 幂等：销毁请求重复（本地无账本或已是销毁完成态），按策略回告完成态
        if (isDestroying &&
            (!existing || (Policy::DESTROYED_IS_IDEMPOTENT && existing->status.state == completedState))) {
            driveObj_.status.state = completedState;
            if (existing) {
                debtMap.RemoveResource(execNodeId_, name_);
            }
            return true;
        }
        // 幂等：执行请求重复且已完成
        if (!isDestroying && existing && existing->status.state == completedState) {
            return false;
        }

        Policy::Ledger::BeforeExecute(debtMap, execNodeId_, name_, driveObj_);
        typename traits::ObjTraits<Obj>::ExecutorType executor;
        const auto ret = executor.Execute(driveObj_);
        if (ret != UBSE_OK) {
            driveObj_.errorCode = ret;
        }
        driveObj_.status.state = (ret != UBSE_OK) ? FailedState(driveState_) : completedState;

        const bool borrowFailed = ret != UBSE_OK && !isDestroying;
        const bool destroySucceeded = ret == UBSE_OK && isDestroying;
        if (ret != UBSE_OK && isDestroying) {
            // 归还失败时本地恢复借用成功态，回告仍保留归还上下文。
            Obj storedObj = driveObj_;
            storedObj.returnReq = {};
            storedObj.status.expectState = driveObj_.status.state;
            storedObj.errorCode = UBSE_OK;
            Policy::Ledger::AfterExecute(debtMap, execNodeId_, name_, storedObj, borrowFailed, destroySucceeded);
        } else {
            Policy::Ledger::AfterExecute(debtMap, execNodeId_, name_, driveObj_, borrowFailed, destroySucceeded);
        }
        return true;
    }

    Obj driveObj_{};
    std::string name_;
    std::string execNodeId_;
    adapter_plugins::mmi::UbseMemState driveState_{};
};

template <class Obj>
common::def::UbseResult ExecuteAgentObj(const Obj& obj)
{
    return AgentObjContext<Obj>(obj).ExecuteObj();
}

template <class Obj>
common::def::UbseResult LocalMasterHandleObjResult(const Obj& obj)
{
    using Traits = traits::ObjTraits<Obj>;
    auto result = obj;
    auto lock = LoggingLockGuard(Traits::GetLockKey(obj));
    return traits::CallbackPolicy<Obj>::MasterCallback(result, Traits::GetNodeId(obj));
}

// 本地公开回调的统一分流入口：当前节点是履行目标则由 Agent 履行，否则交本地主节点处理。
// FD/NUMA/ADDR/SHARE 的公开回调共用；RPC 侧的 EXECUTE 操作码路径见 ObjAgentHandler。
template <class Obj>
common::def::UbseResult ObjCallBack(const Obj& obj)
{
    // 空履行节点直接拒绝，避免落到本地主分支（保持既有错误码）。
    if (traits::ObjTraits<Obj>::GetNodeId(obj).empty()) {
        return UBSE_ERROR_INVAL;
    }
    election::UbseRoleInfo currentNodeInfo{};
    auto ret = election::UbseGetCurrentNodeInfo(currentNodeInfo);
    if (ret != UBSE_OK) {
        return ret;
    }
    if (traits::IsCurrentNodeTarget(obj, currentNodeInfo.nodeId)) {
        return ExecuteAgentObj(obj);
    }
    return LocalMasterHandleObjResult(obj);
}

} // namespace ubse::mem::controller

#undef MODULE_LOG_NAME

#endif // UBSE_MEM_OBJ_CALL_BACK_HPP
