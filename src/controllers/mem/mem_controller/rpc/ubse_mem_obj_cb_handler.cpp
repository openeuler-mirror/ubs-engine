// Copyright (c) Huawei Technologies Co., Ltd. 2026-2026. All rights reserved.

#include "ubse_mem_obj_cb_handler.hpp"

#include <memory>
#include <string>
#include <utility>

#include "ubse_election.h"
#include "ubse_mem_agent_task_manager.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_rpc_processor.h"
#include "agent_executor/ubse_mem_obj_call_back.hpp"
#include "api/ubse_mem_controller_helper.h"
#include "trace_context.h"
#include "traits/ubse_obj_traits.hpp"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");
using namespace ubse::com;
using namespace ubse::election;
using namespace ubse::context;
using namespace ubse::mem::util;

namespace {
template <typename ObjType, typename Submit>
UbseResult HandleObjMessage(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp, Submit submit)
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
    auto ret = submit(resourceExecutor, std::make_shared<ObjType>(std::move(obj)));
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to submit " << Traits::OBJ_NAME << ", ret=" << ret;
        response->data = SYNC_FAILED;
        return ret;
    }
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}
} // namespace

template <typename ObjType>
UbseResult ObjAgentHandler<ObjType>::Handle(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp,
                                            UbseComBaseMessageHandlerCtxPtr ctx)
{
    using Traits = traits::ObjTraits<ObjType>;
    return HandleObjMessage<ObjType>(req, rsp, [](const auto& executor, auto obj) -> UbseResult {
        if (!traits::IsCurrentNodeTarget(*obj, GetCurNodeId())) {
            UBSE_LOG_ERROR << "Invalid execution target for " << Traits::OBJ_NAME;
            return UBSE_ERROR_INVAL;
        }
        auto taskId = UbseMemAgentTaskManager::GenerateTaskId();
        UbseMemAgentTaskManager::AddTaskObj(taskId, *obj);
        auto submitted = executor->Execute([traceId = TraceContext::GetTraceId(), obj = std::move(obj), taskId]() {
            TraceContext::SetTraceId(traceId);
            // 入队到执行之间节点角色可能变化，执行前按最新节点信息复核一次。
            UbseRoleInfo currentNodeInfo{};
            if (UbseGetCurrentNodeInfo(currentNodeInfo) == UBSE_OK &&
                traits::IsCurrentNodeTarget(*obj, currentNodeInfo.nodeId)) {
                Traits::HandleAgent(*obj);
            } else {
                UBSE_LOG_ERROR << "Invalid execution target for " << Traits::OBJ_NAME;
            }
            UbseMemAgentTaskManager::DeleteTaskObj(taskId);
            TraceContext::Clear();
        });
        if (!submitted) {
            UbseMemAgentTaskManager::DeleteTaskObj(taskId);
            return UBSE_ERROR;
        }
        return UBSE_OK;
    });
}

template <typename ObjType>
uint16_t ObjAgentHandler<ObjType>::GetOpCode()
{
    return static_cast<uint16_t>(traits::ObjTraits<ObjType>::EXECUTE_OP_CODE);
}

template <typename ObjType>
uint16_t ObjAgentHandler<ObjType>::GetModuleCode()
{
    return static_cast<uint16_t>(traits::ObjTraits<ObjType>::MODULE_CODE);
}

template <typename ObjType>
UbseResult ObjCbHandler<ObjType>::Handle(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp,
                                         UbseComBaseMessageHandlerCtxPtr ctx)
{
    using Traits = traits::ObjTraits<ObjType>;
    return HandleObjMessage<ObjType>(req, rsp, [](const auto& executor, auto obj) -> UbseResult {
        auto submitted = executor->Execute([traceId = TraceContext::GetTraceId(), obj = std::move(obj)]() {
            TraceContext::SetTraceId(traceId);
            if (Traits::GetNodeId(*obj).empty()) {
                UBSE_LOG_ERROR << "Empty execution node in result for " << Traits::OBJ_NAME;
            } else if (SelectMemRequestRoute() == MemRequestRoute::LOCAL) {
                Traits::HandleLocalMaster(*obj);
            } else {
                Traits::CascadeMasterHandleObjResult(*obj);
            }
            TraceContext::Clear();
        });
        return submitted ? UBSE_OK : UBSE_ERROR;
    });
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

#define UBSE_INSTANTIATE_OBJ_CB_HANDLER(ObjType) \
    template class ObjAgentHandler<ObjType>;     \
    template class ObjCbHandler<ObjType>;
UBSE_MEM_RPC_OBJ_TYPES(UBSE_INSTANTIATE_OBJ_CB_HANDLER)
#undef UBSE_INSTANTIATE_OBJ_CB_HANDLER
} // namespace ubse::mem::controller
