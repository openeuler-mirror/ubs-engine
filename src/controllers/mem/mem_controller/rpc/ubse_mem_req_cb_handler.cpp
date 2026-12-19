// Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.

#include "ubse_mem_rpc_processor.h"

#include <string>
#include <utility>

#include "ubse_mem_controller_api_common.h"
#include "trace_context.h"
#include "ubse_mem_clos_cb_handler.hpp"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");
using namespace ubse::com;
using namespace ubse::context;
using namespace ubse::mem::util;

// ReqCbHandler member definitions and explicit instantiations (declared in ubse_mem_req_cb_handler.hpp).
template <typename Flow>
UbseResult ReqCbHandler<Flow>::Handle(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp,
                                      UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<typename Flow::SimpoType>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto resourceExecutor = GetExecutor("ubseMemController");
    if (resourceExecutor == nullptr) {
        UBSE_LOG_ERROR << "Get ubseMemController fail";
        return UBSE_ERROR;
    }
    // 使用线程池异步执行
    std::string traceId = TraceContext::GetTraceId();
    const bool submitted = resourceExecutor->Execute([request = std::move(request), traceId = std::move(traceId),
                                                      realRequestNodeId = Flow::GetRealRequestNodeId(ctx)]() {
        TraceContext::SetTraceId(traceId);
        Flow::Dispatch(*request.Get(), realRequestNodeId);
        TraceContext::Clear();
    });
    if (!submitted) {
        UBSE_LOG_ERROR << "Failed to submit request callback to ubseMemController executor, opCode=" << GetOpCode();
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

template <typename Flow>
uint16_t ReqCbHandler<Flow>::GetOpCode()
{
    return static_cast<uint16_t>(Flow::OP_CODE);
}

template <typename Flow>
uint16_t ReqCbHandler<Flow>::GetModuleCode()
{
    return static_cast<uint16_t>(Flow::MODULE_CODE);
}

#define UBSE_INSTANTIATE_REQ_CB_HANDLER(Flow) template class ReqCbHandler<traits::Flow>;
UBSE_MEM_REQ_FLOWS(UBSE_INSTANTIATE_REQ_CB_HANDLER)
#undef UBSE_INSTANTIATE_REQ_CB_HANDLER

// ==================== CLOS组网回调 handler 模板实现 ====================

template <typename Flow>
UbseResult ClosCbHandler<Flow>::Handle(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp,
                                       UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<typename Flow::SimpoType>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    if (auto ret = Flow::Validate(*request.Get()); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "CLOS callback payload is invalid, ret=" << ret;
        response->data = SYNC_FAILED;
        return ret;
    }
    auto resourceExecutor = GetExecutor("ubseMemController");
    if (resourceExecutor == nullptr) {
        UBSE_LOG_ERROR << "Get ubseMemController fail";
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    std::string traceId = TraceContext::GetTraceId();
    const bool submitted = resourceExecutor->Execute([request = std::move(request), traceId = std::move(traceId)]() {
        TraceContext::SetTraceId(traceId);
        Flow::Invoke(*request.Get());
        TraceContext::Clear();
    });
    if (!submitted) {
        UBSE_LOG_ERROR << "Failed to submit CLOS callback to ubseMemController, opCode=" << GetOpCode();
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

template <typename Flow>
uint16_t ClosCbHandler<Flow>::GetOpCode()
{
    return static_cast<uint16_t>(Flow::OP_CODE);
}

template <typename Flow>
uint16_t ClosCbHandler<Flow>::GetModuleCode()
{
    return static_cast<uint16_t>(Flow::MODULE_CODE);
}

// Explicit instantiation: flow lists UBSE_CLOS_FD_FLOWS / UBSE_CLOS_NUMA_FLOWS / UBSE_CLOS_ADDR_FLOWS
#define UBSE_INSTANTIATE_CLOS_FLOW(Flow) template class ClosCbHandler<traits::Flow>;
UBSE_CLOS_FD_FLOWS(UBSE_INSTANTIATE_CLOS_FLOW)
UBSE_CLOS_NUMA_FLOWS(UBSE_INSTANTIATE_CLOS_FLOW)
UBSE_CLOS_ADDR_FLOWS(UBSE_INSTANTIATE_CLOS_FLOW)
#undef UBSE_INSTANTIATE_CLOS_FLOW
} // namespace ubse::mem::controller
