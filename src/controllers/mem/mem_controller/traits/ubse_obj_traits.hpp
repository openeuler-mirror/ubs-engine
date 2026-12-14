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

#ifndef UBSE_OBJ_TRAITS_H
#define UBSE_OBJ_TRAITS_H

#include "ubse_com_op_code.h"
#include "ubse_mem_util.h"
#include "ubse_mmi_def.h"
#include "message/ubse_mem_share_borrow_exportobj_simpo.h"
#include "message/ubse_mem_share_borrow_importobj_simpo.h"

#define UBSE_MEM_RPC_OBJ_TYPES(X)                                \
    X(::ubse::adapter_plugins::mmi::UbseMemShareBorrowExportObj) \
    X(::ubse::adapter_plugins::mmi::UbseMemShareBorrowImportObj)

// SHARE export and import objects use the same RPC handler template;
// each type's callback owns its state machine.
// Callback and CLOS cascade-forward entry points referenced by the traits below;
// defined in the per-type API .cpp files.
namespace ubse::mem::controller {
uint32_t UbseMemShareBorrowExportObjCallback(const adapter_plugins::mmi::UbseMemShareBorrowExportObj& obj);
uint32_t UbseMemShareBorrowImportObjCallback(const adapter_plugins::mmi::UbseMemShareBorrowImportObj& obj);
uint32_t CascadeMasterHandlerAgentBorrowExportCallback(const adapter_plugins::mmi::UbseMemShareBorrowExportObj& obj);
uint32_t CascadeMasterHandlerAgentDeleteExportCallback(const adapter_plugins::mmi::UbseMemShareBorrowExportObj& obj);
uint32_t CascadeMasterHandlerAgentAttachImportCallback(const adapter_plugins::mmi::UbseMemShareBorrowImportObj& obj);
uint32_t CascadeMasterHandlerAgentDetachImportCallback(const adapter_plugins::mmi::UbseMemShareBorrowImportObj& obj);
} // namespace ubse::mem::controller

namespace ubse::mem::traits {
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::com;
using namespace ubse::mem::controller::message;

template <class T>
struct ObjTraits;

template <>
struct ObjTraits<UbseMemShareBorrowExportObj> {
    static constexpr UbseModuleCode MODULE_CODE = UbseModuleCode::UBSE_MEM_BORROW;
    static constexpr UbseMemBorrowCallbackOpCode OP_CODE =
        UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_EXPORT_OBJ_CALLBACK;
    using SimpoType = UbseMemShareBorrowExportobjSimpo;
    static constexpr const char* OBJ_NAME = "share exportObj";
    static constexpr UbseMemState RUNNING_STATE = UBSE_MEM_EXPORT_RUNNING;
    static constexpr UbseMemState DESTROYING_STATE = UBSE_MEM_EXPORT_DESTROYING;
    static UbseMemShareBorrowExportObj FromSimpo(UbseMemShareBorrowExportobjSimpo& simpo)
    {
        return simpo.GetUbseMemShareBorrowExportObj();
    }
    // exportNumaInfos 为空时返回空串，避免越界。
    static const std::string& GetNodeId(const UbseMemShareBorrowExportObj& obj)
    {
        static const std::string EMPTY_NODE_ID;
        return obj.algoResult.exportNumaInfos.empty() ? EMPTY_NODE_ID : obj.algoResult.exportNumaInfos[0].nodeId;
    }
    static constexpr auto* LOCAL_CALLBACK = &controller::UbseMemShareBorrowExportObjCallback;
    static common::def::UbseResult Validate(const UbseMemShareBorrowExportObj& obj)
    {
        return ubse::mem::util::ShareBorrowRpcObjCheck(obj);
    }
    static common::def::UbseResult CLOS_FORWARD_CALLBACK(const UbseMemShareBorrowExportObj& obj)
    {
        return obj.status.expectState == UBSE_MEM_EXPORT_DESTROYED ?
                   controller::CascadeMasterHandlerAgentDeleteExportCallback(obj) :
                   controller::CascadeMasterHandlerAgentBorrowExportCallback(obj);
    }
};

template <>
struct ObjTraits<UbseMemShareBorrowImportObj> {
    static constexpr UbseModuleCode MODULE_CODE = UbseModuleCode::UBSE_MEM_BORROW;
    static constexpr UbseMemBorrowCallbackOpCode OP_CODE =
        UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_IMPORT_OBJ_CALLBACK;
    using SimpoType = UbseMemShareBorrowImportobjSimpo;
    static constexpr const char* OBJ_NAME = "share importObj";
    static constexpr UbseMemState RUNNING_STATE = UBSE_MEM_IMPORT_RUNNING;
    static constexpr UbseMemState DESTROYING_STATE = UBSE_MEM_IMPORT_DESTROYING;
    static UbseMemShareBorrowImportObj FromSimpo(UbseMemShareBorrowImportobjSimpo& simpo)
    {
        return simpo.GetUbseMemShareBorrowImportObj();
    }
    static const std::string& GetNodeId(const UbseMemShareBorrowImportObj& obj)
    {
        return obj.importNodeId;
    }
    static constexpr auto* LOCAL_CALLBACK = &controller::UbseMemShareBorrowImportObjCallback;
    static common::def::UbseResult Validate(const UbseMemShareBorrowImportObj& obj)
    {
        return ubse::mem::util::ShareBorrowRpcObjCheck(obj);
    }
    static common::def::UbseResult CLOS_FORWARD_CALLBACK(const UbseMemShareBorrowImportObj& obj)
    {
        return obj.status.expectState == UBSE_MEM_IMPORT_DESTROYED ?
                   controller::CascadeMasterHandlerAgentDetachImportCallback(obj) :
                   controller::CascadeMasterHandlerAgentAttachImportCallback(obj);
    }
};

} // namespace ubse::mem::traits

#endif // UBSE_OBJ_TRAITS_H
