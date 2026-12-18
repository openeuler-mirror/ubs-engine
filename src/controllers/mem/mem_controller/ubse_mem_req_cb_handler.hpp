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

#ifndef UBSE_MEM_REQ_CB_HANDLER_H
#define UBSE_MEM_REQ_CB_HANDLER_H

#include "ubse_com_base.h"
#include "traits/ubse_req_flow_traits.hpp"

// 运行层级：多层共用（LocalMaster / CascadeMaster）
// 职责与流向：客户端借用、归还 RPC 入口通过 DispatchMemRequest 将请求路由至 LocalMaster 或 CascadeMaster。

// 模板化请求入口 handler：SIMPO 反序列化、异步投递、opCode/模块码均取自 Flow traits。
// 新增请求入口：补齐 UBSE_MEM_REQ_FLOWS 和 handler 别名，并在 MemScheduleHandler 中注册。
// 成员函数定义与显式实例化见 ubse_mem_rpc_processor.cpp（头文件只留声明，避免日志模块名扩散）。
namespace ubse::mem::controller {

template <typename Flow>
class ReqCbHandler : public com::UbseComBaseMessageHandler {
public:
    com::UbseResult Handle(const com::UbseBaseMessagePtr& req, const com::UbseBaseMessagePtr& rsp,
                           com::UbseComBaseMessageHandlerCtxPtr ctx) override;

    uint16_t GetOpCode() override;

    uint16_t GetModuleCode() override;
};

// Handler aliases used by registration and UT.
using UbseMemFdBorrowMessageHandler = ReqCbHandler<traits::FdBorrowReqFlow>;
using UbseMemNumaBorrowMessageHandler = ReqCbHandler<traits::NumaBorrowReqFlow>;
using UbseMemAddrBorrowMessageHandler = ReqCbHandler<traits::AddrBorrowReqFlow>;
using UbseMemShareBorrowMessageHandler = ReqCbHandler<traits::ShareBorrowReqFlow>;
using UbseMemShareAttachMessageHandler = ReqCbHandler<traits::ShareAttachReqFlow>;
using UbseMemShareDetachMessageHandler = ReqCbHandler<traits::ShareDetachReqFlow>;
using UbseMemFdReturnHandler = ReqCbHandler<traits::FdReturnReqFlow>;
using UbseMemNumaReturnHandler = ReqCbHandler<traits::NumaReturnReqFlow>;
using UbseMemAddrReturnHandler = ReqCbHandler<traits::AddrReturnReqFlow>;
using UbseMemShareReturnHandler = ReqCbHandler<traits::ShareReturnReqFlow>;

#define UBSE_DECLARE_REQ_CB_HANDLER(Flow) extern template class ReqCbHandler<traits::Flow>;
UBSE_MEM_REQ_FLOWS(UBSE_DECLARE_REQ_CB_HANDLER)
#undef UBSE_DECLARE_REQ_CB_HANDLER

} // namespace ubse::mem::controller

#endif // UBSE_MEM_REQ_CB_HANDLER_H
