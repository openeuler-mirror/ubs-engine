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

#ifndef UBSE_REQ_FLOW_TRAITS_H
#define UBSE_REQ_FLOW_TRAITS_H

#include <string>

#include "ubse_com_base.h"
#include "ubse_com_op_code.h"
#include "ubse_logger.h"
#include "ubse_mmi_interface.h"
#include "api/ubse_mem_addr_forward.h"
#include "api/ubse_mem_controller_addr_api.h"
#include "api/ubse_mem_controller_api_common.h"
#include "api/ubse_mem_controller_fd_api.h"
#include "api/ubse_mem_controller_helper.h"
#include "api/ubse_mem_controller_numa_api.h"
#include "api/ubse_mem_controller_share_api.h"
#include "message/ubse_mem_return_req_simpo.h"
#include "message/ubse_mem_share_attach_req_simpo.h"
#include "message/ubse_mem_share_borrow_req_simpo.h"
#include "message/ubse_mem_share_detach_req_simpo.h"
#include "message/ubse_mem_simpo_types.h"

// UBSE_MEM_REQ_FLOWS 仅展开 ReqCbHandler 的 extern template 声明和显式实例化。
// MemScheduleHandler 在 RegisterShareBorrowHandlers 和 RegisterReturnHandler 中注册 handler。
#define UBSE_MEM_REQ_FLOWS(X) \
    X(FdBorrowReqFlow)        \
    X(NumaBorrowReqFlow)      \
    X(AddrBorrowReqFlow)      \
    X(ShareBorrowReqFlow)     \
    X(ShareAttachReqFlow)     \
    X(ShareDetachReqFlow)     \
    X(FdReturnReqFlow)        \
    X(NumaReturnReqFlow)      \
    X(AddrReturnReqFlow)      \
    X(ShareReturnReqFlow)

namespace ubse::mem::traits {
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::com;
using namespace ubse::mem::controller::message;

// 通用请求流程：SIMPO 类型 + 操作码 + 模块码 + 分发函数
template <typename SimpoT, auto FlowOpCode, auto FlowModuleCode, void (*InvokeFn)(SimpoT&, const std::string&)>
struct ReqFlow {
    using SimpoType = SimpoT;
    static constexpr auto OP_CODE = FlowOpCode;
    static constexpr auto MODULE_CODE = FlowModuleCode;

    // 默认不依赖投递上下文，需要源节点 ID 的流程用 ReqFlowWithNodeId
    static std::string GetRealRequestNodeId(const UbseComBaseMessageHandlerCtxPtr&)
    {
        return {};
    }

    static void Dispatch(SimpoT& request, const std::string& realRequestNodeId)
    {
        InvokeFn(request, realRequestNodeId);
    }
};

template <typename SimpoT, auto FlowOpCode, auto FlowModuleCode, void (*InvokeFn)(SimpoT&, const std::string&)>
struct ReqFlowWithNodeId : ReqFlow<SimpoT, FlowOpCode, FlowModuleCode, InvokeFn> {
    static std::string GetRealRequestNodeId(const UbseComBaseMessageHandlerCtxPtr& ctx)
    {
        return ctx != nullptr ? ctx->GetDstId() : std::string{};
    }
};

namespace adapter {
template <class Req, class Local, class Forward>
void DispatchMemRequest(const Req& req, UbseMemOperationResp& resp, MemOperationType operation, Local local,
                        Forward forward)
{
    resp.requestId = req.requestId;
    switch (controller::SelectMemRequestRoute()) {
        case controller::MemRequestRoute::LOCAL:
            local();
            break;
        case controller::MemRequestRoute::FORWARD:
            forward();
            break;
        case controller::MemRequestRoute::ERROR:
            // Preserve the SHARE fallback: retry master lookup and keep operation-specific failure handling.
            if (operation == MemOperationType::SHARED_BORROW || operation == MemOperationType::SHARED_ATTACH ||
                operation == MemOperationType::SHARED_DETACH || operation == MemOperationType::SHARED_RETURN) {
                forward();
                break;
            }
            controller::BuildOperationRespWhenFail(resp, req.name, req.requestNodeId,
                                                   "Failed to get memory request topology", UBSE_ERR_INTERNAL,
                                                   operation);
            break;
    }
}

inline void RejectForward(UbseMemOperationResp& resp, const std::string& name, const std::string& realRequestNodeId,
                          uint32_t errorCode, MemOperationType operation)
{
    if (realRequestNodeId.empty()) {
        UBSE_LOGGER_ERROR("ubse", 0) << "Cannot forward request without realRequestNodeId, requestId=" << resp.requestId
                                     << ", errorCode=" << errorCode;
        return;
    }
    controller::BuildOperationRespWhenFail(resp, name, realRequestNodeId, "Node ID does not match realRequestNodeId",
                                           errorCode, operation);
}

inline void FdBorrowReqInvoke(UbseMemFdBorrowReqSimpo& request, const std::string&)
{
    auto req = request.GetUbseMesgInfo();
    UbseMemOperationResp resp{};
    DispatchMemRequest(
        req, resp, MemOperationType::FD_BORROW, [&] { controller::UbseMemFdBorrow(req, resp); },
        [&] { controller::CascadeMasterSendFdBorrowReqToGlobalMaster(req, resp); });
}

inline void NumaBorrowReqInvoke(UbseMemNumaBorrowReqSimpo& request, const std::string&)
{
    auto req = request.GetUbseMesgInfo();
    UbseMemOperationResp resp{};
    DispatchMemRequest(
        req, resp, MemOperationType::NUMA_BORROW, [&] { controller::UbseMemNumaBorrow(req, resp); },
        [&] { controller::CascadeMasterSendNumaBorrowReqToGlobalMaster(req, resp); });
}

inline void AddrBorrowReqInvoke(UbseMemAddrBorrowReqSimpo& request, const std::string& realRequestNodeId)
{
    auto req = request.GetUbseMesgInfo();
    UbseMemOperationResp resp{};
    DispatchMemRequest(
        req, resp, MemOperationType::ADDR_BORROW, [&] { controller::UbseMemAddrBorrow(req, resp, realRequestNodeId); },
        [&] {
            if (realRequestNodeId.empty() || req.exportNodeId != realRequestNodeId ||
                req.requestNodeId != realRequestNodeId) {
                RejectForward(resp, req.name, realRequestNodeId, UBSE_ERR_INVALID_ARG, MemOperationType::ADDR_BORROW);
                return;
            }
            controller::CascadeMasterSendAddrBorrowReqToGlobalMaster(req, resp);
        });
}

inline void ShareBorrowReqInvoke(UbseMemShareBorrowReqSimpo& request, const std::string&)
{
    auto req = request.GetUbseMemShareBorrowReq();
    UbseMemOperationResp resp{};
    DispatchMemRequest(
        req, resp, MemOperationType::SHARED_BORROW, [&] { controller::UbseMemShareBorrow(req, resp); },
        [&] { controller::CascadeMasterSendBorrowReqToGlobalMaster(req, resp); });
}

inline void ShareAttachReqInvoke(UbseMemShareAttachReqSimpo& request, const std::string&)
{
    auto req = request.GetUbseMemShareAttachReq();
    UbseMemOperationResp resp{};
    DispatchMemRequest(
        req, resp, MemOperationType::SHARED_ATTACH, [&] { controller::UbseMemShareAttach(req, resp); },
        [&] { controller::CascadeMasterSendAttachReqToGlobalMaster(req, resp); });
}

inline void ShareDetachReqInvoke(UbseMemShareDetachReqSimpo& request, const std::string& realRequestNodeId)
{
    auto req = request.GetUbseMemShareDetachReq();
    UbseMemOperationResp resp{};
    DispatchMemRequest(
        req, resp, MemOperationType::SHARED_DETACH,
        [&] { controller::UbseMemShareDetach(req, resp, realRequestNodeId); },
        [&] { controller::UbseMemShareCascadeDetach(req, resp, realRequestNodeId); });
}

inline void FdReturnReqInvoke(UbseMemReturnReqSimpo& request, const std::string& realRequestNodeId)
{
    auto req = request.GetUbseMemReturnReq();
    UbseMemOperationResp resp{};
    DispatchMemRequest(
        req, resp, MemOperationType::FD_RETURN, [&] { controller::UbseMemFdReturn(req, resp, realRequestNodeId); },
        [&] {
            if (realRequestNodeId.empty() || req.requestNodeId != realRequestNodeId) {
                RejectForward(resp, req.name, realRequestNodeId, UBSE_ERR_AUTH_FAILED, MemOperationType::FD_RETURN);
                return;
            }
            controller::CascadeMasterSendFdReturnReqToGlobalMaster(req, resp);
        });
}

inline void NumaReturnReqInvoke(UbseMemReturnReqSimpo& request, const std::string& realRequestNodeId)
{
    auto req = request.GetUbseMemReturnReq();
    UbseMemOperationResp resp{};
    DispatchMemRequest(
        req, resp, MemOperationType::NUMA_RETURN, [&] { controller::UbseMemNumaReturn(req, resp, realRequestNodeId); },
        [&] {
            if (realRequestNodeId.empty() || req.requestNodeId != realRequestNodeId) {
                RejectForward(resp, req.name, realRequestNodeId, UBSE_ERR_AUTH_FAILED, MemOperationType::NUMA_RETURN);
                return;
            }
            controller::CascadeMasterSendNumaReturnReqToGlobalMaster(req, resp);
        });
}

inline void AddrReturnReqInvoke(UbseMemReturnReqSimpo& request, const std::string& realRequestNodeId)
{
    auto req = request.GetUbseMemReturnReq();
    UbseMemOperationResp resp{};
    DispatchMemRequest(
        req, resp, MemOperationType::ADDR_RETURN, [&] { controller::UbseMemAddrReturn(req, resp, realRequestNodeId); },
        [&] {
            if (realRequestNodeId.empty() || req.requestNodeId != realRequestNodeId) {
                RejectForward(resp, req.name, realRequestNodeId, UBSE_ERR_AUTH_FAILED, MemOperationType::ADDR_RETURN);
                return;
            }
            controller::CascadeMasterSendAddrReturnReqToGlobalMaster(req, resp);
        });
}

inline void ShareReturnReqInvoke(UbseMemReturnReqSimpo& request, const std::string& realRequestNodeId)
{
    auto req = request.GetUbseMemReturnReq();
    UbseMemOperationResp resp{};
    DispatchMemRequest(
        req, resp, MemOperationType::SHARED_RETURN,
        [&] { controller::UbseMemShareReturn(req, resp, realRequestNodeId); },
        [&] { controller::CascadeMasterSendReturnReqToGlobalMaster(req, resp); });
}
} // namespace adapter

using FdBorrowReqFlow = ReqFlow<UbseMemFdBorrowReqSimpo, UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_BORROW,
                                UbseModuleCode::UBSE_MEM_BORROW, &adapter::FdBorrowReqInvoke>;

using NumaBorrowReqFlow = ReqFlow<UbseMemNumaBorrowReqSimpo, UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_BORROW,
                                  UbseModuleCode::UBSE_MEM_BORROW, &adapter::NumaBorrowReqInvoke>;

using AddrBorrowReqFlow =
    ReqFlowWithNodeId<UbseMemAddrBorrowReqSimpo, UbseMemBorrowCallbackOpCode::UBSE_MEM_ADDR_BORROW,
                      UbseModuleCode::UBSE_MEM_BORROW, &adapter::AddrBorrowReqInvoke>;

using ShareBorrowReqFlow = ReqFlow<UbseMemShareBorrowReqSimpo, UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW,
                                   UbseModuleCode::UBSE_MEM_BORROW, &adapter::ShareBorrowReqInvoke>;

using ShareAttachReqFlow = ReqFlow<UbseMemShareAttachReqSimpo, UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_ATTACH,
                                   UbseModuleCode::UBSE_MEM_BORROW, &adapter::ShareAttachReqInvoke>;

using ShareDetachReqFlow =
    ReqFlowWithNodeId<UbseMemShareDetachReqSimpo, UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_DETACH,
                      UbseModuleCode::UBSE_MEM_BORROW, &adapter::ShareDetachReqInvoke>;

using FdReturnReqFlow = ReqFlowWithNodeId<UbseMemReturnReqSimpo, UbseMemRespCtrlOpCode::UBSE_MEM_FD_RETURN,
                                          UbseModuleCode::UBSE_MEM_RESP, &adapter::FdReturnReqInvoke>;

using NumaReturnReqFlow = ReqFlowWithNodeId<UbseMemReturnReqSimpo, UbseMemRespCtrlOpCode::UBSE_MEM_NUMA_RETURN,
                                            UbseModuleCode::UBSE_MEM_RESP, &adapter::NumaReturnReqInvoke>;

using AddrReturnReqFlow = ReqFlowWithNodeId<UbseMemReturnReqSimpo, UbseMemRespCtrlOpCode::UBSE_MEM_ADDR_RETURN,
                                            UbseModuleCode::UBSE_MEM_RESP, &adapter::AddrReturnReqInvoke>;

using ShareReturnReqFlow = ReqFlowWithNodeId<UbseMemReturnReqSimpo, UbseMemRespCtrlOpCode::UBSE_MEM_SHARE_RETURN,
                                             UbseModuleCode::UBSE_MEM_RESP, &adapter::ShareReturnReqInvoke>;

} // namespace ubse::mem::traits

#endif // UBSE_REQ_FLOW_TRAITS_H
