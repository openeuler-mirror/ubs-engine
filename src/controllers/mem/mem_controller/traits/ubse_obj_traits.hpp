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
#include "ubse_mem_advice.h"
#include "ubse_mem_util.h"
#include "ubse_mmi_def.h"
#include "agent_executor/ubse_mem_obj_executor.hpp"
#include "message/ubse_mem_share_borrow_exportobj_simpo.h"
#include "message/ubse_mem_share_borrow_importobj_simpo.h"
#include "message/ubse_mem_simpo_types.h"

// 运行层级：多层共用（Agent / LocalMaster / CascadeMaster）
// 职责与流向：三者共用 ObjTraits；CallbackPolicy 提供 Agent 侧钩子和 LocalMaster 侧的 MasterCallback。

// 借用对象类型清单：新增可模板化类型时在此追加一行；
// 回调 handler 的 extern template/显式实例化/注册与对象下发、回告接口实例化均由此清单展开。
#define UBSE_MEM_OBJ_TYPES(X)                                   \
    X(::ubse::adapter_plugins::mmi::UbseMemFdBorrowExportObj)   \
    X(::ubse::adapter_plugins::mmi::UbseMemFdBorrowImportObj)   \
    X(::ubse::adapter_plugins::mmi::UbseMemNumaBorrowExportObj) \
    X(::ubse::adapter_plugins::mmi::UbseMemNumaBorrowImportObj) \
    X(::ubse::adapter_plugins::mmi::UbseMemAddrBorrowExportObj) \
    X(::ubse::adapter_plugins::mmi::UbseMemAddrBorrowImportObj)

#define UBSE_MEM_RPC_OBJ_TYPES(X)                                \
    UBSE_MEM_OBJ_TYPES(X)                                        \
    X(::ubse::adapter_plugins::mmi::UbseMemShareBorrowExportObj) \
    X(::ubse::adapter_plugins::mmi::UbseMemShareBorrowImportObj)

// SHARE export and import objects use the same RPC handler template;
// each type's callback owns its state machine.
// Callback and CLOS cascade-forward entry points referenced by the traits below;
// defined in the per-type API .cpp files.
namespace ubse::mem::controller {
common::def::UbseResult CascadeMasterForwardFdExportCallback(
    const adapter_plugins::mmi::UbseMemFdBorrowExportObj& exportObj);
common::def::UbseResult CascadeMasterForwardFdImportCallback(
    const adapter_plugins::mmi::UbseMemFdBorrowImportObj& importObj);
template <class Obj>
common::def::UbseResult ExecuteAgentObj(const Obj& obj);
template <class Obj>
common::def::UbseResult LocalMasterHandleObjResult(const Obj& obj);
uint32_t ExecuteAgentObj(const adapter_plugins::mmi::UbseMemShareBorrowExportObj& obj);
uint32_t ExecuteAgentObj(const adapter_plugins::mmi::UbseMemShareBorrowImportObj& obj);
uint32_t LocalMasterHandleObjResult(const adapter_plugins::mmi::UbseMemShareBorrowExportObj& obj);
uint32_t LocalMasterHandleObjResult(const adapter_plugins::mmi::UbseMemShareBorrowImportObj& obj);
uint32_t CascadeMasterForwardNumaExportCallback(const adapter_plugins::mmi::UbseMemNumaBorrowExportObj& obj);
uint32_t CascadeMasterForwardNumaImportCallback(const adapter_plugins::mmi::UbseMemNumaBorrowImportObj& obj);
uint32_t CascadeMasterForwardAddrExportCallback(const adapter_plugins::mmi::UbseMemAddrBorrowExportObj& obj);
uint32_t CascadeMasterForwardAddrImportCallback(const adapter_plugins::mmi::UbseMemAddrBorrowImportObj& obj);
uint32_t CascadeMasterHandlerAgentBorrowExportCallback(const adapter_plugins::mmi::UbseMemShareBorrowExportObj& obj);
uint32_t CascadeMasterHandlerAgentDeleteExportCallback(const adapter_plugins::mmi::UbseMemShareBorrowExportObj& obj);
uint32_t CascadeMasterHandlerAgentAttachImportCallback(const adapter_plugins::mmi::UbseMemShareBorrowImportObj& obj);
uint32_t CascadeMasterHandlerAgentDetachImportCallback(const adapter_plugins::mmi::UbseMemShareBorrowImportObj& obj);
} // namespace ubse::mem::controller

namespace ubse::mem::traits {
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::com;
using namespace ubse::mem::controller::message;
using controller::CascadeMasterForwardFdExportCallback;
using controller::CascadeMasterForwardFdImportCallback;

template <class Obj>
struct ObjHandlers {
    using Handler = common::def::UbseResult (*)(const Obj&);
    static constexpr Handler HandleAgent = &controller::ExecuteAgentObj;
    static constexpr Handler HandleLocalMaster = &controller::LocalMasterHandleObjResult;
};

template <class T>
struct ObjTraits;

template <class T>
struct CallbackPolicy;

template <class Obj>
bool IsObjExecutionRequest(const Obj& obj, const std::string& currentNodeId)
{
    using Traits = ObjTraits<Obj>;
    return Traits::GetNodeId(obj) == currentNodeId &&
           (obj.status.state == Traits::RUNNING_STATE || obj.status.state == Traits::DESTROYING_STATE);
}

template <>
struct ObjTraits<UbseMemFdBorrowImportObj> : ObjHandlers<UbseMemFdBorrowImportObj> {
    static constexpr UbseModuleCode MODULE_CODE = UbseModuleCode::UBSE_MEM_BORROW;
    static constexpr UbseMemBorrowCallbackOpCode OP_CODE =
        UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_BORROW_IMPORT_OBJ_CALLBACK;
    static constexpr auto EXECUTE_OP_CODE = UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_BORROW_IMPORT_OBJ_EXECUTE;
    using SimpoType = UbseMemFdBorrowImportobjSimpo;
    using RefSimpoType = UbseMemFdBorrowImportobjSimpoPtr;
    using ExecutorType = obj::executor::AgentFdImportExecutor;
    static constexpr const char* OBJ_NAME = "fd importObj";
    static constexpr controller::MemType MEM_TYPE = controller::MemType::FD;
    static constexpr bool IS_IMPORT = true;
    static constexpr UbseMemState RUNNING_STATE = UBSE_MEM_IMPORT_RUNNING;
    static constexpr UbseMemState SUCCESS_STATE = UBSE_MEM_IMPORT_SUCCESS;
    static constexpr UbseMemState DESTROYING_STATE = UBSE_MEM_IMPORT_DESTROYING;
    static constexpr UbseMemState DESTROYED_STATE = UBSE_MEM_IMPORT_DESTROYED;
    static UbseMemFdBorrowImportObj FromSimpo(UbseMemFdBorrowImportobjSimpo& simpo)
    {
        return simpo.GetUbseMesgInfo();
    }
    static void ToSimpo(UbseMemFdBorrowImportobjSimpo& simpo, const UbseMemFdBorrowImportObj& obj)
    {
        simpo.SetUbseMesgInfo(obj);
    }
    static std::string GetKey(const UbseMemFdBorrowImportObj& obj)
    {
        return obj.req.name;
    }
    static const std::string& GetNodeId(const UbseMemFdBorrowImportObj& obj)
    {
        return obj.req.importNodeId;
    }
    // 回调加锁粒度：与导出对象一致的 exportKey
    static std::string GetLockKey(const UbseMemFdBorrowImportObj& obj)
    {
        return obj.req.name + "_" + obj.req.importNodeId;
    }
    static constexpr auto* CascadeMasterHandleObjResult = &CascadeMasterForwardFdImportCallback;
    template <typename T>
    static common::def::UbseResult Validate(const T& obj)
    {
        return ubse::mem::util::MemoryBorrowRpcObjCheck(obj);
    }
};

template <>
struct ObjTraits<UbseMemFdBorrowExportObj> : ObjHandlers<UbseMemFdBorrowExportObj> {
    static constexpr UbseModuleCode MODULE_CODE = UbseModuleCode::UBSE_MEM_BORROW;
    static constexpr UbseMemBorrowCallbackOpCode OP_CODE =
        UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_BORROW_EXPORT_OBJ_CALLBACK;
    static constexpr auto EXECUTE_OP_CODE = UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_BORROW_EXPORT_OBJ_EXECUTE;
    using SimpoType = UbseMemFdBorrowExportobjSimpo;
    using RefSimpoType = UbseMemFdBorrowExportobjSimpoPtr;
    using ExecutorType = obj::executor::AgentFdExportExecutor;
    static constexpr const char* OBJ_NAME = "fd exportObj";
    static constexpr controller::MemType MEM_TYPE = controller::MemType::FD;
    static constexpr bool IS_IMPORT = false;
    static constexpr UbseMemState RUNNING_STATE = UBSE_MEM_EXPORT_RUNNING;
    static constexpr UbseMemState SUCCESS_STATE = UBSE_MEM_EXPORT_SUCCESS;
    static constexpr UbseMemState DESTROYING_STATE = UBSE_MEM_EXPORT_DESTROYING;
    static constexpr UbseMemState DESTROYED_STATE = UBSE_MEM_EXPORT_DESTROYED;
    static UbseMemFdBorrowExportObj FromSimpo(UbseMemFdBorrowExportobjSimpo& simpo)
    {
        return simpo.GetUbseMesgInfo();
    }
    static void ToSimpo(UbseMemFdBorrowExportobjSimpo& simpo, const UbseMemFdBorrowExportObj& obj)
    {
        simpo.SetUbseMesgInfo(obj);
    }
    static std::string GetKey(const UbseMemFdBorrowExportObj& obj)
    {
        return obj.req.name + "_" + obj.req.importNodeId;
    }
    // 公开入口（如 UbseMemFdBorrowExportObjCallback）无 Validate 兜底，空数组返回空串防御越界
    static const std::string& GetNodeId(const UbseMemFdBorrowExportObj& obj)
    {
        static const std::string EMPTY_NODE_ID;
        return obj.algoResult.exportNumaInfos.empty() ? EMPTY_NODE_ID : obj.algoResult.exportNumaInfos[0].nodeId;
    }
    static size_t GetSize(const UbseMemFdBorrowExportObj& obj)
    {
        return obj.req.size;
    }
    static std::string GetLockKey(const UbseMemFdBorrowExportObj& obj)
    {
        return obj.req.name + "_" + obj.req.importNodeId;
    }
    static constexpr auto* CascadeMasterHandleObjResult = &CascadeMasterForwardFdExportCallback;
    template <typename T>
    static common::def::UbseResult Validate(const T& obj)
    {
        return ubse::mem::util::MemoryBorrowRpcObjCheck(obj);
    }
};

template <>
struct ObjTraits<UbseMemNumaBorrowImportObj> : ObjHandlers<UbseMemNumaBorrowImportObj> {
    static constexpr UbseModuleCode MODULE_CODE = UbseModuleCode::UBSE_MEM_BORROW;
    static constexpr UbseMemBorrowCallbackOpCode OP_CODE =
        UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_BORROW_IMPORT_OBJ_CALLBACK;
    static constexpr auto EXECUTE_OP_CODE = UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_BORROW_IMPORT_OBJ_EXECUTE;
    using SimpoType = UbseMemNumaBorrowImportobjSimpo;
    using RefSimpoType = UbseMemNumaBorrowImportobjSimpoPtr;
    using ExecutorType = obj::executor::AgentNumaImportExecutor;
    static constexpr const char* OBJ_NAME = "numa importObj";
    static constexpr controller::MemType MEM_TYPE = controller::MemType::NUMA;
    static constexpr bool IS_IMPORT = true;
    static constexpr UbseMemState RUNNING_STATE = UBSE_MEM_IMPORT_RUNNING;
    static constexpr UbseMemState SUCCESS_STATE = UBSE_MEM_IMPORT_SUCCESS;
    static constexpr UbseMemState DESTROYING_STATE = UBSE_MEM_IMPORT_DESTROYING;
    static constexpr UbseMemState DESTROYED_STATE = UBSE_MEM_IMPORT_DESTROYED;
    static std::string GetKey(const UbseMemNumaBorrowImportObj& obj)
    {
        return obj.req.name;
    }
    static UbseMemNumaBorrowImportObj FromSimpo(UbseMemNumaBorrowImportobjSimpo& simpo)
    {
        return simpo.GetUbseMesgInfo();
    }
    static void ToSimpo(UbseMemNumaBorrowImportobjSimpo& simpo, const UbseMemNumaBorrowImportObj& obj)
    {
        simpo.SetUbseMesgInfo(obj);
    }
    static const std::string& GetNodeId(const UbseMemNumaBorrowImportObj& obj)
    {
        return obj.req.importNodeId;
    }
    static constexpr auto* CascadeMasterHandleObjResult = &controller::CascadeMasterForwardNumaImportCallback;
    static common::def::UbseResult Validate(const UbseMemNumaBorrowImportObj& obj)
    {
        return ubse::mem::util::MemoryBorrowRpcObjCheck(obj);
    }
    static std::string GetLockKey(const UbseMemNumaBorrowImportObj& obj)
    {
        return obj.req.name + "_" + obj.req.importNodeId;
    }
};

template <>
struct ObjTraits<UbseMemNumaBorrowExportObj> : ObjHandlers<UbseMemNumaBorrowExportObj> {
    static constexpr UbseModuleCode MODULE_CODE = UbseModuleCode::UBSE_MEM_BORROW;
    static constexpr UbseMemBorrowCallbackOpCode OP_CODE =
        UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_BORROW_EXPORT_OBJ_CALLBACK;
    static constexpr auto EXECUTE_OP_CODE = UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_BORROW_EXPORT_OBJ_EXECUTE;
    using SimpoType = UbseMemNumaBorrowExportobjSimpo;
    using RefSimpoType = UbseMemNumaBorrowExportobjSimpoPtr;
    using ExecutorType = obj::executor::AgentNumaExportExecutor;
    static constexpr const char* OBJ_NAME = "numa exportObj";
    static constexpr controller::MemType MEM_TYPE = controller::MemType::NUMA;
    static constexpr bool IS_IMPORT = false;
    static constexpr UbseMemState RUNNING_STATE = UBSE_MEM_EXPORT_RUNNING;
    static constexpr UbseMemState SUCCESS_STATE = UBSE_MEM_EXPORT_SUCCESS;
    static constexpr UbseMemState DESTROYING_STATE = UBSE_MEM_EXPORT_DESTROYING;
    static constexpr UbseMemState DESTROYED_STATE = UBSE_MEM_EXPORT_DESTROYED;
    static std::string GetKey(const UbseMemNumaBorrowExportObj& obj)
    {
        return obj.req.name + "_" + obj.req.importNodeId;
    }
    static UbseMemNumaBorrowExportObj FromSimpo(UbseMemNumaBorrowExportobjSimpo& simpo)
    {
        return simpo.GetUbseMesgInfo();
    }
    static void ToSimpo(UbseMemNumaBorrowExportobjSimpo& simpo, const UbseMemNumaBorrowExportObj& obj)
    {
        simpo.SetUbseMesgInfo(obj);
    }
    static const std::string& GetNodeId(const UbseMemNumaBorrowExportObj& obj)
    {
        static const std::string EMPTY_NODE_ID;
        return obj.algoResult.exportNumaInfos.empty() ? EMPTY_NODE_ID : obj.algoResult.exportNumaInfos[0].nodeId;
    }
    static size_t GetSize(const UbseMemNumaBorrowExportObj& obj)
    {
        return obj.req.size;
    }
    static constexpr auto* CascadeMasterHandleObjResult = &controller::CascadeMasterForwardNumaExportCallback;
    static common::def::UbseResult Validate(const UbseMemNumaBorrowExportObj& obj)
    {
        return ubse::mem::util::MemoryBorrowRpcObjCheck(obj);
    }
    static std::string GetLockKey(const UbseMemNumaBorrowExportObj& obj)
    {
        return obj.req.name + "_" + obj.req.importNodeId;
    }
};

template <>
struct ObjTraits<UbseMemAddrBorrowImportObj> : ObjHandlers<UbseMemAddrBorrowImportObj> {
    static constexpr UbseModuleCode MODULE_CODE = UbseModuleCode::UBSE_MEM_BORROW;
    static constexpr UbseMemBorrowCallbackOpCode OP_CODE =
        UbseMemBorrowCallbackOpCode::UBSE_MEM_ADDR_BORROW_IMPORT_OBJ_CALLBACK;
    static constexpr auto EXECUTE_OP_CODE = UbseMemBorrowCallbackOpCode::UBSE_MEM_ADDR_BORROW_IMPORT_OBJ_EXECUTE;
    using SimpoType = UbseMemAddrBorrowImportobjSimpo;
    using RefSimpoType = UbseMemAddrBorrowImportobjSimpoPtr;
    using ExecutorType = obj::executor::AgentAddrImportExecutor;
    static constexpr const char* OBJ_NAME = "addr importObj";
    static constexpr controller::MemType MEM_TYPE = controller::MemType::ADDR;
    static constexpr bool IS_IMPORT = true;
    static constexpr UbseMemState RUNNING_STATE = UBSE_MEM_IMPORT_RUNNING;
    static constexpr UbseMemState SUCCESS_STATE = UBSE_MEM_IMPORT_SUCCESS;
    static constexpr UbseMemState DESTROYING_STATE = UBSE_MEM_IMPORT_DESTROYING;
    static constexpr UbseMemState DESTROYED_STATE = UBSE_MEM_IMPORT_DESTROYED;
    static std::string GetKey(const UbseMemAddrBorrowImportObj& obj)
    {
        return obj.req.name;
    }
    static UbseMemAddrBorrowImportObj FromSimpo(UbseMemAddrBorrowImportobjSimpo& simpo)
    {
        return simpo.GetUbseMesgInfo();
    }
    static void ToSimpo(UbseMemAddrBorrowImportobjSimpo& simpo, const UbseMemAddrBorrowImportObj& obj)
    {
        simpo.SetUbseMesgInfo(obj);
    }
    static const std::string& GetNodeId(const UbseMemAddrBorrowImportObj& obj)
    {
        return obj.req.importNodeId;
    }
    static constexpr auto* CascadeMasterHandleObjResult = &controller::CascadeMasterForwardAddrImportCallback;
    static common::def::UbseResult Validate(const UbseMemAddrBorrowImportObj& obj)
    {
        return ubse::mem::util::MemoryBorrowRpcObjCheck(obj);
    }
    static std::string GetLockKey(const UbseMemAddrBorrowImportObj& obj)
    {
        return obj.req.name + "_" + obj.req.importNodeId;
    }
};

template <>
struct ObjTraits<UbseMemAddrBorrowExportObj> : ObjHandlers<UbseMemAddrBorrowExportObj> {
    static constexpr UbseModuleCode MODULE_CODE = UbseModuleCode::UBSE_MEM_BORROW;
    static constexpr UbseMemBorrowCallbackOpCode OP_CODE =
        UbseMemBorrowCallbackOpCode::UBSE_MEM_ADDR_BORROW_EXPORT_OBJ_CALLBACK;
    static constexpr auto EXECUTE_OP_CODE = UbseMemBorrowCallbackOpCode::UBSE_MEM_ADDR_BORROW_EXPORT_OBJ_EXECUTE;
    using SimpoType = UbseMemAddrBorrowExportobjSimpo;
    using RefSimpoType = UbseMemAddrBorrowExportobjSimpoPtr;
    using ExecutorType = obj::executor::AgentAddrExportExecutor;
    static constexpr const char* OBJ_NAME = "addr exportObj";
    static constexpr controller::MemType MEM_TYPE = controller::MemType::ADDR;
    static constexpr bool IS_IMPORT = false;
    static constexpr UbseMemState RUNNING_STATE = UBSE_MEM_EXPORT_RUNNING;
    static constexpr UbseMemState SUCCESS_STATE = UBSE_MEM_EXPORT_SUCCESS;
    static constexpr UbseMemState DESTROYING_STATE = UBSE_MEM_EXPORT_DESTROYING;
    static constexpr UbseMemState DESTROYED_STATE = UBSE_MEM_EXPORT_DESTROYED;
    static std::string GetKey(const UbseMemAddrBorrowExportObj& obj)
    {
        return obj.req.name + "_" + obj.req.importNodeId;
    }
    static UbseMemAddrBorrowExportObj FromSimpo(UbseMemAddrBorrowExportobjSimpo& simpo)
    {
        return simpo.GetUbseMesgInfo();
    }
    static void ToSimpo(UbseMemAddrBorrowExportobjSimpo& simpo, const UbseMemAddrBorrowExportObj& obj)
    {
        simpo.SetUbseMesgInfo(obj);
    }
    static const std::string& GetNodeId(const UbseMemAddrBorrowExportObj& obj)
    {
        return obj.req.exportNodeId;
    }
    static size_t GetSize(const UbseMemAddrBorrowExportObj& obj)
    {
        return util::GetAddrSize(obj.req);
    }
    static constexpr auto* CascadeMasterHandleObjResult = &controller::CascadeMasterForwardAddrExportCallback;
    static common::def::UbseResult Validate(const UbseMemAddrBorrowExportObj& obj)
    {
        return ubse::mem::util::MemoryBorrowRpcObjCheck(obj);
    }
    static std::string GetLockKey(const UbseMemAddrBorrowExportObj& obj)
    {
        return obj.req.name + "_" + obj.req.importNodeId;
    }
};

template <>
struct ObjTraits<UbseMemShareBorrowExportObj> : ObjHandlers<UbseMemShareBorrowExportObj> {
    static constexpr UbseModuleCode MODULE_CODE = UbseModuleCode::UBSE_MEM_BORROW;
    static constexpr UbseMemBorrowCallbackOpCode OP_CODE =
        UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_EXPORT_OBJ_CALLBACK;
    static constexpr auto EXECUTE_OP_CODE = UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_EXPORT_OBJ_EXECUTE;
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
    static common::def::UbseResult Validate(const UbseMemShareBorrowExportObj& obj)
    {
        return ubse::mem::util::ShareBorrowRpcObjCheck(obj);
    }
    static common::def::UbseResult CascadeMasterHandleObjResult(const UbseMemShareBorrowExportObj& obj)
    {
        return obj.status.expectState == UBSE_MEM_EXPORT_DESTROYED ?
                   controller::CascadeMasterHandlerAgentDeleteExportCallback(obj) :
                   controller::CascadeMasterHandlerAgentBorrowExportCallback(obj);
    }
};

template <>
struct ObjTraits<UbseMemShareBorrowImportObj> : ObjHandlers<UbseMemShareBorrowImportObj> {
    static constexpr UbseModuleCode MODULE_CODE = UbseModuleCode::UBSE_MEM_BORROW;
    static constexpr UbseMemBorrowCallbackOpCode OP_CODE =
        UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_IMPORT_OBJ_CALLBACK;
    static constexpr auto EXECUTE_OP_CODE = UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_IMPORT_OBJ_EXECUTE;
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
    static common::def::UbseResult Validate(const UbseMemShareBorrowImportObj& obj)
    {
        return ubse::mem::util::ShareBorrowRpcObjCheck(obj);
    }
    static common::def::UbseResult CascadeMasterHandleObjResult(const UbseMemShareBorrowImportObj& obj)
    {
        return obj.status.expectState == UBSE_MEM_IMPORT_DESTROYED ?
                   controller::CascadeMasterHandlerAgentDetachImportCallback(obj) :
                   controller::CascadeMasterHandlerAgentAttachImportCallback(obj);
    }
};

// CallbackPolicy: 将 FD 与其他类型的回调行为差异收拢到 Policy 特化中，
// AgentObjContext 使用账本策略，LocalMasterHandleObjResult 调用 MasterCallback。
namespace detail {
struct StoredBeforeExecutionLedgerPolicy {
    template <class Map, class Obj>
    static void Before(Map& map, const std::string& nodeId, const std::string& key, const Obj& obj)
    {
        map.PutResource(nodeId, key, obj);
    }

    template <class Map, class Obj>
    static void After(Map& map, const std::string& nodeId, const std::string& key, const Obj& obj, bool runFailed,
                      bool destroyed)
    {
        if (runFailed || destroyed) {
            map.RemoveResource(nodeId, key);
        } else {
            map.PutResource(nodeId, key, obj);
        }
    }
};

struct DecoderStagedImportLedgerPolicy {
    template <class Map, class Obj>
    static void Before(Map&, const std::string&, const std::string&, const Obj&)
    {
    }

    template <class Map, class Obj>
    static void After(Map& map, const std::string& nodeId, const std::string& key, const Obj& obj, bool runFailed,
                      bool destroyed)
    {
        if (destroyed) {
            map.RemoveResource(nodeId, key);
        } else if (!runFailed) {
            map.PutResource(nodeId, key, obj);
        }
    }
};

template <class Obj>
struct CallbackPolicyBase {
    // agent 侧钩子
    using Ledger = StoredBeforeExecutionLedgerPolicy;
    static constexpr bool DESTROYED_IS_IDEMPOTENT = true;

    // 回告 master 失败时的告警（默认无）
    static void AdviceSendFailed(const Obj&, UbseMemState) {}

    static common::def::UbseResult MasterCallback(Obj& obj, const std::string& execNodeId)
    {
        using Policy = CallbackPolicy<Obj>;
        switch (obj.status.expectState) {
            case UBSE_MEM_IMPORT_SUCCESS:
                return Policy::ImportExpectSuccess(obj, execNodeId);
            case UBSE_MEM_IMPORT_DESTROYED:
                return Policy::ImportExpectDestroy(obj, execNodeId);
            case UBSE_MEM_EXPORT_SUCCESS:
                return Policy::ExportExpectSuccess(obj, execNodeId);
            case UBSE_MEM_EXPORT_DESTROYED:
                return Policy::ExportExpectDestroy(obj, execNodeId);
            default:
                return UBSE_OK;
        }
    }

    // 防御性兜底：导出对象不会收到 IMPORT_* 期望态，导入对象不会收到 EXPORT_* 期望态
    static common::def::UbseResult ExportExpectSuccess(Obj&, const std::string&)
    {
        return UBSE_ERROR;
    }
    static common::def::UbseResult ExportExpectDestroy(Obj&, const std::string&)
    {
        return UBSE_ERROR;
    }
    static common::def::UbseResult ImportExpectSuccess(Obj&, const std::string&)
    {
        return UBSE_ERROR;
    }
    static common::def::UbseResult ImportExpectDestroy(Obj&, const std::string&)
    {
        return UBSE_ERROR;
    }
};
} // namespace detail

// FD 导出对象回调策略（中心侧处理方法定义于 ubse_mem_controller_fd_api.cpp）
template <>
struct CallbackPolicy<UbseMemFdBorrowExportObj> : detail::CallbackPolicyBase<UbseMemFdBorrowExportObj> {
    static common::def::UbseResult ExportExpectSuccess(UbseMemFdBorrowExportObj& obj, const std::string& execNodeId);
    static common::def::UbseResult ExportExpectDestroy(UbseMemFdBorrowExportObj& obj, const std::string& execNodeId);
    static void AdviceSendFailed(const UbseMemFdBorrowExportObj& obj, UbseMemState driveState);
};

// FD 导入对象回调策略：与 NUMA/ADDR 对齐，采用 DecoderStagedImportLedgerPolicy，
// 在 GetDecoderImportMutex() 锁内完成 Decoder 安装后立即落账，防止周期巡检误删活跃表项。
template <>
struct CallbackPolicy<UbseMemFdBorrowImportObj> : detail::CallbackPolicyBase<UbseMemFdBorrowImportObj> {
    using Ledger = detail::DecoderStagedImportLedgerPolicy;

    static common::def::UbseResult ImportExpectSuccess(UbseMemFdBorrowImportObj& obj, const std::string& execNodeId);
    static common::def::UbseResult ImportExpectDestroy(UbseMemFdBorrowImportObj& obj, const std::string& execNodeId);
    static void AdviceSendFailed(const UbseMemFdBorrowImportObj& obj, UbseMemState driveState);
};

// 导入对象统一在 Decoder 锁内落账、MMI 失败时清理；导出对象在执行前落账、失败与销毁成功删除本地账本。
namespace detail {
template <class Obj>
struct ImportCallbackPolicy : CallbackPolicyBase<Obj> {
    using Ledger = DecoderStagedImportLedgerPolicy;
};

template <class Obj>
struct ExportCallbackPolicy : CallbackPolicyBase<Obj> {
};
} // namespace detail

template <>
struct CallbackPolicy<UbseMemNumaBorrowImportObj> : detail::ImportCallbackPolicy<UbseMemNumaBorrowImportObj> {
    static common::def::UbseResult MasterCallback(UbseMemNumaBorrowImportObj& obj, const std::string& execNodeId);
    static void AdviceSendFailed(const UbseMemNumaBorrowImportObj& obj, UbseMemState driveState);
};

template <>
struct CallbackPolicy<UbseMemNumaBorrowExportObj> : detail::ExportCallbackPolicy<UbseMemNumaBorrowExportObj> {
    static common::def::UbseResult MasterCallback(UbseMemNumaBorrowExportObj& obj, const std::string& execNodeId);
    static void AdviceSendFailed(const UbseMemNumaBorrowExportObj& obj, UbseMemState driveState);
};

template <>
struct CallbackPolicy<UbseMemAddrBorrowImportObj> : detail::ImportCallbackPolicy<UbseMemAddrBorrowImportObj> {
    static constexpr bool DESTROYED_IS_IDEMPOTENT = false;
    static common::def::UbseResult MasterCallback(UbseMemAddrBorrowImportObj& obj, const std::string& execNodeId);
    static void AdviceSendFailed(const UbseMemAddrBorrowImportObj& obj, UbseMemState driveState);
};

template <>
struct CallbackPolicy<UbseMemAddrBorrowExportObj> : detail::ExportCallbackPolicy<UbseMemAddrBorrowExportObj> {
    static common::def::UbseResult MasterCallback(UbseMemAddrBorrowExportObj& obj, const std::string& execNodeId);
    static void AdviceSendFailed(const UbseMemAddrBorrowExportObj& obj, UbseMemState driveState);
};

} // namespace ubse::mem::traits

#endif // UBSE_OBJ_TRAITS_H
