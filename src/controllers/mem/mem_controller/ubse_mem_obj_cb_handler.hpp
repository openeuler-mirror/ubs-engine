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
// 操作码区分 Agent 履行和结果回告，回告按拓扑路由至 LocalMaster 或 CascadeMaster。

// 入队时仅履行任务需要登记；中心侧任务在执行时选择本地主处理或级联主转发。
namespace ubse::mem::controller {

template <typename ObjType>
class ObjAgentHandler : public com::UbseComBaseMessageHandler {
public:
    com::UbseResult Handle(const com::UbseBaseMessagePtr& req, const com::UbseBaseMessagePtr& rsp,
                           com::UbseComBaseMessageHandlerCtxPtr ctx) override;
    uint16_t GetOpCode() override;
    uint16_t GetModuleCode() override;
};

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

#define UBSE_DECLARE_OBJ_CB_HANDLER(ObjType)          \
    extern template class ObjAgentHandler<ObjType>;  \
    extern template class ObjCbHandler<ObjType>;
UBSE_MEM_RPC_OBJ_TYPES(UBSE_DECLARE_OBJ_CB_HANDLER)
#undef UBSE_DECLARE_OBJ_CB_HANDLER

} // namespace ubse::mem::controller

#endif // UBSE_MEM_OBJ_CB_HANDLER_H
