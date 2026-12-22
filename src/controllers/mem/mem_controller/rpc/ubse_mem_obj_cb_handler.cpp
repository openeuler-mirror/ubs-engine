// Copyright (c) Huawei Technologies Co., Ltd. 2026-2026. All rights reserved.

#include "ubse_mem_rpc_processor.h"

#include <memory>
#include <string>
#include <utility>

#include "ubse_election.h"
#include "ubse_mem_agent_task_manager.h"
#include "ubse_mem_controller_api_common.h"
#include "api/ubse_mem_controller_helper.h"
#include "trace_context.h"
#include "traits/ubse_obj_traits.hpp"
#include "agent_executor/ubse_mem_obj_call_back.hpp"
#include "ubse_mem_obj_cb_handler.hpp"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");
using namespace ubse::com;
using namespace ubse::election;
using namespace ubse::context;
using namespace ubse::mem::util;

// ObjCbHandler member definitions and explicit instantiations (declared in ubse_mem_obj_cb_handler.hpp).
template <typename ObjType>
UbseResult ObjCbHandler<ObjType>::Handle(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp,
                                         UbseComBaseMessageHandlerCtxPtr ctx)
{
    using Traits = traits::ObjTraits<ObjType>;
    auto request = UbseBaseMessage::DeConvert<typename Traits::SimpoType>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto obj = Traits::FromSimpo(*request.Get());
    if (auto ret = Traits::Validate(obj); ret != UBSE_OK) {
        UBSE_LOG_ERROR << Traits::OBJ_NAME << " is invalid, please check the obj";
        return ret;
    }
    auto resourceExecutor = GetExecutor("ubseMemController");
    if (resourceExecutor == nullptr) {
        UBSE_LOG_ERROR << "Get ubseMemController fail";
        return UBSE_ERROR;
    }
    // 使用线程池异步执行
    std::string traceId = TraceContext::GetTraceId();
    auto objPtr = std::make_shared<ObjType>(std::move(obj));
    bool submitted = false;
    if (traits::IsObjExecutionRequest(*objPtr, GetCurNodeId())) {
        // 履行侧
        auto taskId = UbseMemAgentTaskManager::GenerateTaskId();
        UbseMemAgentTaskManager::AddTaskObj(taskId, *objPtr);
        submitted = resourceExecutor->Execute([traceId = std::move(traceId), objPtr = std::move(objPtr), taskId]() {
            TraceContext::SetTraceId(traceId);
            Traits::HandleExecutorOrLocalMaster(*objPtr);
            UbseMemAgentTaskManager::DeleteTaskObj(taskId);
            TraceContext::Clear();
        });
        if (!submitted) {
            UbseMemAgentTaskManager::DeleteTaskObj(taskId);
        }
    } else {
        submitted = resourceExecutor->Execute([traceId = std::move(traceId), objPtr = std::move(objPtr)]() {
            TraceContext::SetTraceId(traceId);
            if (SelectMemRequestRoute() == MemRequestRoute::LOCAL) {
                Traits::HandleExecutorOrLocalMaster(*objPtr);
            } else {
                // CLOS组网：级联主落账并转发agent上报到全局主
                Traits::CascadeMasterHandleObjResult(*objPtr);
            }
            TraceContext::Clear();
        });
    }
    if (!submitted) {
        UBSE_LOG_ERROR << "Failed to submit callback to ubseMemController executor, opCode=" << GetOpCode();
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

template <typename ObjType>
uint16_t ObjCbHandler<ObjType>::GetOpCode()
{
    return static_cast<uint16_t>(traits::ObjTraits<ObjType>::OP_CODE);
}

template <typename ObjType>
uint16_t ObjCbHandler<ObjType>::GetModuleCode()
{
    return static_cast<uint16_t>(traits::ObjTraits<ObjType>::MODULE_CODE);
}

#define UBSE_INSTANTIATE_OBJ_CB_HANDLER(ObjType) template class ObjCbHandler<ObjType>;
UBSE_MEM_RPC_OBJ_TYPES(UBSE_INSTANTIATE_OBJ_CB_HANDLER)
#undef UBSE_INSTANTIATE_OBJ_CB_HANDLER
} // namespace ubse::mem::controller
