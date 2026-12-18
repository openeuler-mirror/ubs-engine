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

#ifndef UBSE_MEM_CLOS_CB_HANDLER_H
#define UBSE_MEM_CLOS_CB_HANDLER_H

#include "ubse_com_base.h"
#include "traits/ubse_clos_flow_traits.hpp"

// 运行层级：多层共用（跨主节点 CLOS RPC）
// 职责与流向：*GlobalToCascade* 流程在 CascadeMaster 执行，其余请求和回调在 GlobalMaster 执行。

// 模板化 CLOS 回调 handler：反序列化/校验/异步执行/opCode/模块码均取自 Flow traits
// （同一 payload 可对应多个方向，故按流程而非 payload 索引）。
// 新增流程：在 UBSE_CLOS_FLOWS 中追加一行即可，实例化/注册随清单展开。
// 成员函数定义与显式实例化见 ubse_mem_rpc_processor.cpp（头文件只留声明，避免日志模块名扩散）。
namespace ubse::mem::controller {

template <typename Flow>
class ClosCbHandler : public com::UbseComBaseMessageHandler {
public:
    com::UbseResult Handle(const com::UbseBaseMessagePtr& req, const com::UbseBaseMessagePtr& rsp,
                           com::UbseComBaseMessageHandlerCtxPtr ctx) override;

    uint16_t GetOpCode() override;

    uint16_t GetModuleCode() override;
};

#define UBSE_DECLARE_CLOS_HANDLER(Flow) extern template class ClosCbHandler<traits::Flow>;
UBSE_CLOS_FLOWS(UBSE_DECLARE_CLOS_HANDLER)
#undef UBSE_DECLARE_CLOS_HANDLER

} // namespace ubse::mem::controller

#endif // UBSE_MEM_CLOS_CB_HANDLER_H
