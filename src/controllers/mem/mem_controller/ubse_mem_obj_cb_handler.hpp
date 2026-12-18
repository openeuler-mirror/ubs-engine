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

#ifndef UBSE_MEM_OBJ_CB_HANDLER_H
#define UBSE_MEM_OBJ_CB_HANDLER_H

#include "ubse_com_base.h"
#include "ubse_mmi_interface.h"
#include "traits/ubse_obj_traits.hpp"

// 运行层级：多层共用（Agent / LocalMaster / CascadeMaster）
// 职责与流向：对象 RPC 入口先按目标节点和状态判断是否由 Agent 履行，否则按拓扑路由至 LocalMaster 或 CascadeMaster。

// 模板化借用对象回调 RPC handler：反序列化/校验/opCode/模块码均取自 ObjTraits；
// 履行侧（本节点为目标节点且对象处于执行态）和非履行侧的本地路由（非 CLOS 或单层 CLOS）均调用 Traits::LOCAL_CALLBACK；
// 其余 CLOS 回调调用 Traits::CLOS_FORWARD_CALLBACK，由级联主落账并转发至全局主。
// 成员函数定义与显式实例化见 ubse_mem_rpc_processor.cpp（头文件只留声明，避免日志模块名扩散）。
namespace ubse::mem::controller {

template <typename ObjType>
class ObjCbHandler : public com::UbseComBaseMessageHandler {
public:
    com::UbseResult Handle(const com::UbseBaseMessagePtr& req, const com::UbseBaseMessagePtr& rsp,
                           com::UbseComBaseMessageHandlerCtxPtr ctx) override;

    uint16_t GetOpCode() override;

    uint16_t GetModuleCode() override;
};

// Aliases used by UT; registration uses RegisterObjCbHandler<ObjType> in ubse_mem_rpc_processor.cpp.
using UbseMemFdBorrowExportObjCallbackMessageHandler = ObjCbHandler<adapter_plugins::mmi::UbseMemFdBorrowExportObj>;
using UbseMemFdBorrowImportObjCallbackMessageHandler = ObjCbHandler<adapter_plugins::mmi::UbseMemFdBorrowImportObj>;
using UbseMemNumaBorrowExportObjCallbackMessageHandler = ObjCbHandler<adapter_plugins::mmi::UbseMemNumaBorrowExportObj>;
using UbseMemNumaBorrowImportObjCallbackMessageHandler = ObjCbHandler<adapter_plugins::mmi::UbseMemNumaBorrowImportObj>;
using UbseMemAddrBorrowExportObjCallbackMessageHandler = ObjCbHandler<adapter_plugins::mmi::UbseMemAddrBorrowExportObj>;
using UbseMemAddrBorrowImportObjCallbackMessageHandler = ObjCbHandler<adapter_plugins::mmi::UbseMemAddrBorrowImportObj>;
using UbseMemShareBorrowExportObjCallbackMessageHandler =
    ObjCbHandler<adapter_plugins::mmi::UbseMemShareBorrowExportObj>;
using UbseMemShareBorrowImportObjCallbackMessageHandler =
    ObjCbHandler<adapter_plugins::mmi::UbseMemShareBorrowImportObj>;

#define UBSE_DECLARE_OBJ_CB_HANDLER(ObjType) extern template class ObjCbHandler<ObjType>;
UBSE_MEM_RPC_OBJ_TYPES(UBSE_DECLARE_OBJ_CB_HANDLER)
#undef UBSE_DECLARE_OBJ_CB_HANDLER

} // namespace ubse::mem::controller

#endif // UBSE_MEM_OBJ_CB_HANDLER_H
