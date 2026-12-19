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

#include <utility>

#include "ubse_election.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_mem_debt_ledger.h"
#include "../logging_lock_guard.h"
#include "traits/ubse_obj_traits.hpp"
#include "ubse_mem_controller_common_api.hpp"

#define MODULE_LOG_NAME "ubse"

// 运行层级：多层共用（Agent / LocalMaster），双层 CLOS 中兼任履行节点的级联主也走 Agent 分支
// 职责与流向：ObjCallBackContext::ObjCallBack 按目标节点和对象状态分流至 Agent 履行或 LocalMaster 回调。

// 借用对象回调上下文：统一 agent 侧/中心侧分流、幂等判断、账本维护与回告。
// 类型差异通过 ObjTraits（opCode/执行器/key）与 CallbackPolicy（账本策略钩子、中心侧处理）注入。
namespace ubse::mem::controller {

template <class Obj>
class ObjCallBackContext {
public:
    ObjCallBackContext(const Obj& driveObj, std::string name, const std::string& execNodeId)
        : driveObj_(driveObj),
          name_(std::move(name)),
          execNodeId_(execNodeId),
          driveState_(driveObj_.status.state)
    {
    }

    common::def::UbseResult ObjCallBack()
    {
        if (execNodeId_.empty()) {
            UBSE_LOG_ERROR << "Empty execNodeId in ObjCallBack, name=" << name_;
            return UBSE_ERROR_INVAL;
        }
        using Policy = traits::CallbackPolicy<Obj>;
        election::UbseRoleInfo currentNodeInfo{};
        auto ret = election::UbseGetCurrentNodeInfo(currentNodeInfo);
        if constexpr (Policy::CHECK_CURRENT_NODE_RESULT) {
            if (ret != UBSE_OK) {
                return ret;
            }
        }
        const bool execute = ret == UBSE_OK && execNodeId_ == currentNodeInfo.nodeId &&
                             IsExecState(driveObj_.status.state);
        bool sendBack = false;
        {
            auto lock = LoggingLockGuard(traits::ObjTraits<Obj>::GetLockKey(driveObj_));

            // 履行侧先完成账本更新，再在资源锁外回告 master。
            if (execute) {
                sendBack = ExecutorCallBack();
            } else {
                return Policy::MasterCallback(driveObj_, execNodeId_);
            }
        }
        return sendBack ? SendBack() : UBSE_OK;
    }

private:
    static bool IsExecState(adapter_plugins::mmi::UbseMemState state)
    {
        return state == traits::ObjTraits<Obj>::RUNNING_STATE || state == traits::ObjTraits<Obj>::DESTROYING_STATE;
    }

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

    // 回告 master，失败时按 Policy 上报告警；主节点由发送层动态解析（SendObj 内部重试时逐次刷新），
    // 保证选举切换窗口内 agent 本地执行与回告解耦：执行不依赖主节点是否就绪。
    common::def::UbseResult SendBack()
    {
        auto ret = SendObj<Obj>("", driveObj_, false);
        if (ret != UBSE_OK) {
            traits::CallbackPolicy<Obj>::AdviceSendFailed(driveObj_, driveState_);
        }
        return ret;
    }

    // Agent-side execution: idempotency check -> execute -> store -> reply
    bool ExecutorCallBack()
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

        Policy::Ledger::Before(debtMap, execNodeId_, name_, driveObj_);
        typename traits::ObjTraits<Obj>::ExecutorType executor;
        const auto ret = executor.Execute(driveObj_);
        if (ret != UBSE_OK) {
            driveObj_.errorCode = ret;
        }
        driveObj_.status.state = (ret != UBSE_OK) ? FailedState(driveState_) : completedState;

        const bool runFailed = ret != UBSE_OK && !isDestroying; // 执行失败 且 不是销毁方向（借用/归还方向失败）
        const bool destroyed = ret == UBSE_OK && isDestroying; // 执行成功 且 销毁方向（销毁真正完成）
        if (ret != UBSE_OK && isDestroying) {
            // 归还失败时本地恢复借用成功态，回告仍保留归还上下文。
            Obj storedObj = driveObj_;
            storedObj.returnReq = {};
            storedObj.status.expectState = driveObj_.status.state;
            storedObj.errorCode = UBSE_OK;
            Policy::Ledger::After(debtMap, execNodeId_, name_, storedObj, runFailed, destroyed);
        } else {
            Policy::Ledger::After(debtMap, execNodeId_, name_, driveObj_, runFailed, destroyed);
        }
        return true;
    }

    Obj driveObj_{};
    std::string name_;
    std::string execNodeId_;
    adapter_plugins::mmi::UbseMemState driveState_{};
};

// 回调入口工厂：构造上下文并同步执行
template <class Obj>
common::def::UbseResult ObjCallBack(const Obj& obj)
{
    ObjCallBackContext<Obj> ctx(obj, traits::ObjTraits<Obj>::GetKey(obj), traits::ObjTraits<Obj>::GetNodeId(obj));
    return ctx.ObjCallBack();
}

} // namespace ubse::mem::controller

#undef MODULE_LOG_NAME

#endif // UBSE_MEM_OBJ_CALL_BACK_HPP
