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

#ifndef UBSE_CLOS_FLOW_TRAITS_H
#define UBSE_CLOS_FLOW_TRAITS_H

#include <type_traits>

#include "ubse_com_op_code.h"
#include "ubse_mem_util.h"
#include "ubse_mmi_interface.h"
#include "api/ubse_mem_controller_addr_api.h"
#include "api/ubse_mem_controller_fd_api.h"
#include "api/ubse_mem_controller_numa_api.h"
#include "message/ubse_mem_return_req_simpo.h"
#include "message/ubse_mem_simpo_types.h"

// 运行层级：多层共用（跨主节点 CLOS RPC）
// 职责与流向：*GlobalToCascade* 流程在 CascadeMaster 执行，其余请求和回调在 GlobalMaster 执行。

// CLOS 回调流程 traits：同一 payload 类型会挂在多个操作码上（如导出对象同时用于
// GlobalToCascade / CascadeToGlobal 两个方向），因此按“流程”而非 payload 类型索引。
// 通用流程用 ClosFlow<Payload, OpCode, InvokeFn> 描述；新增流程在对应类型清单中追加一行，
// 并在下方提供 adapter 函数与 using 别名。handler 的 extern template/显式实例化/注册均由清单展开。
#define UBSE_CLOS_FD_FLOWS(X)          \
    X(FdClosBorrowGlobalMasterFlow)    \
    X(FdClosReturnGlobalMasterFlow)    \
    X(FdClosExportGlobalToCascadeFlow) \
    X(FdClosExportCascadeToGlobalFlow) \
    X(FdClosImportGlobalToCascadeFlow) \
    X(FdClosImportCascadeToGlobalFlow)

#define UBSE_CLOS_NUMA_FLOWS(X)          \
    X(NumaClosBorrowGlobalMasterFlow)    \
    X(NumaClosReturnGlobalMasterFlow)    \
    X(NumaClosExportGlobalToCascadeFlow) \
    X(NumaClosExportCascadeToGlobalFlow) \
    X(NumaClosImportGlobalToCascadeFlow) \
    X(NumaClosImportCascadeToGlobalFlow)

#define UBSE_CLOS_ADDR_FLOWS(X)          \
    X(AddrClosBorrowGlobalMasterFlow)    \
    X(AddrClosReturnGlobalMasterFlow)    \
    X(AddrClosExportGlobalToCascadeFlow) \
    X(AddrClosExportCascadeToGlobalFlow) \
    X(AddrClosImportGlobalToCascadeFlow) \
    X(AddrClosImportCascadeToGlobalFlow)

#define UBSE_CLOS_FLOWS(X) UBSE_CLOS_FD_FLOWS(X) UBSE_CLOS_NUMA_FLOWS(X) UBSE_CLOS_ADDR_FLOWS(X)

namespace ubse::mem::traits {
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::com;
using namespace ubse::mem::controller::message;

namespace detail {
// 对象类 payload（含 algoResult）沿用借用对象校验；请求类 payload 无统一校验，直接放行
template <typename T, typename = void>
struct ClosFlowValidate {
    static common::def::UbseResult Run(T&)
    {
        return UBSE_OK;
    }
};

template <typename T>
struct ClosFlowValidate<T, std::void_t<decltype(std::declval<T&>().GetUbseMesgInfo().algoResult)>> {
    static common::def::UbseResult Run(T& request)
    {
        return ubse::mem::util::MemoryBorrowRpcObjCheck(request.GetUbseMesgInfo());
    }
};
} // namespace detail

template <typename T>
struct ClosFlowBase {
    using SimpoType = T;
    static constexpr UbseModuleCode MODULE_CODE = UbseModuleCode::UBSE_MEM_BORROW;
    static common::def::UbseResult Validate(T& request)
    {
        return detail::ClosFlowValidate<T>::Run(request);
    }
};

// 通用 CLOS 流程：payload 类型 + 操作码 + 回调函数即构成一个流程
template <typename SimpoT, auto FlowOpCode, void (*InvokeFn)(SimpoT&)>
struct ClosFlow : ClosFlowBase<SimpoT> {
    static constexpr auto OP_CODE = FlowOpCode;
    static void Invoke(SimpoT& request)
    {
        InvokeFn(request);
    }
};

// --- FD 流程实现（全局主 <-> 级联主） ---
namespace adapter {
inline void FdClosBorrowGlobalMasterInvoke(UbseMemFdBorrowReqSimpo& request)
{
    UbseMemOperationResp resp{};
    controller::UbseMemFdBorrowClos(request.GetUbseMesgInfo(), resp);
}

inline void FdClosReturnGlobalMasterInvoke(UbseMemReturnReqSimpo& request)
{
    auto returnReq = request.GetUbseMemReturnReq();
    // requestNodeId 为原始请求节点（由请求侧 dispatcher 填充），用于权限校验
    UbseMemOperationResp resp{};
    controller::UbseMemFdReturnClos(returnReq, resp, returnReq.requestNodeId);
}

inline void FdClosExportGlobalToCascadeInvoke(UbseMemFdBorrowExportobjSimpo& request)
{
    controller::CascadeMasterHandlerGlobalFdExportObj(request.GetUbseMesgInfo());
}

inline void FdClosExportCascadeToGlobalInvoke(UbseMemFdBorrowExportobjSimpo& request)
{
    controller::GlobalMasterHandlerFdBorrowExportCallback(request.GetUbseMesgInfo());
}

inline void FdClosImportGlobalToCascadeInvoke(UbseMemFdBorrowImportobjSimpo& request)
{
    controller::CascadeMasterHandlerGlobalFdImportObj(request.GetUbseMesgInfo());
}

inline void FdClosImportCascadeToGlobalInvoke(UbseMemFdBorrowImportobjSimpo& request)
{
    controller::GlobalMasterHandlerFdBorrowImportCallback(request.GetUbseMesgInfo());
}

// --- NUMA 流程实现（全局主 <-> 级联主） ---
inline void NumaClosBorrowGlobalMasterInvoke(UbseMemNumaBorrowReqSimpo& request)
{
    UbseMemOperationResp resp{};
    controller::UbseMemNumaBorrowClos(request.GetUbseMesgInfo(), resp);
}

inline void NumaClosReturnGlobalMasterInvoke(UbseMemReturnReqSimpo& request)
{
    auto returnReq = request.GetUbseMemReturnReq();
    // requestNodeId 为原始请求节点（由请求侧 dispatcher 填充），用于权限校验
    UbseMemOperationResp resp{};
    controller::UbseMemNumaReturnClos(returnReq, resp, returnReq.requestNodeId);
}

inline void NumaClosExportGlobalToCascadeInvoke(UbseMemNumaBorrowExportobjSimpo& request)
{
    controller::CascadeMasterHandlerGlobalNumaExportObj(request.GetUbseMesgInfo());
}

inline void NumaClosExportCascadeToGlobalInvoke(UbseMemNumaBorrowExportobjSimpo& request)
{
    controller::GlobalMasterHandlerNumaBorrowExportCallback(request.GetUbseMesgInfo());
}

inline void NumaClosImportGlobalToCascadeInvoke(UbseMemNumaBorrowImportobjSimpo& request)
{
    controller::CascadeMasterHandlerGlobalNumaImportObj(request.GetUbseMesgInfo());
}

inline void NumaClosImportCascadeToGlobalInvoke(UbseMemNumaBorrowImportobjSimpo& request)
{
    controller::GlobalMasterHandlerNumaBorrowImportCallback(request.GetUbseMesgInfo());
}

// --- ADDR 流程实现（全局主 <-> 级联主） ---
inline void AddrClosBorrowGlobalMasterInvoke(UbseMemAddrBorrowReqSimpo& request)
{
    UbseMemOperationResp resp{};
    controller::UbseMemAddrBorrowClos(request.GetUbseMesgInfo(), resp);
}

inline void AddrClosReturnGlobalMasterInvoke(UbseMemReturnReqSimpo& request)
{
    auto returnReq = request.GetUbseMemReturnReq();
    // requestNodeId 为原始请求节点（由请求侧 dispatcher 填充），用于权限校验
    UbseMemOperationResp resp{};
    controller::UbseMemAddrReturnClos(returnReq, resp, returnReq.requestNodeId);
}

inline void AddrClosExportGlobalToCascadeInvoke(UbseMemAddrBorrowExportobjSimpo& request)
{
    controller::CascadeMasterHandlerGlobalAddrExportObj(request.GetUbseMesgInfo());
}

inline void AddrClosExportCascadeToGlobalInvoke(UbseMemAddrBorrowExportobjSimpo& request)
{
    controller::GlobalMasterHandlerAddrBorrowExportCallback(request.GetUbseMesgInfo());
}

inline void AddrClosImportGlobalToCascadeInvoke(UbseMemAddrBorrowImportobjSimpo& request)
{
    controller::CascadeMasterHandlerGlobalAddrImportObj(request.GetUbseMesgInfo());
}

inline void AddrClosImportCascadeToGlobalInvoke(UbseMemAddrBorrowImportobjSimpo& request)
{
    controller::GlobalMasterHandlerAddrBorrowImportCallback(request.GetUbseMesgInfo());
}
} // namespace adapter

using FdClosBorrowGlobalMasterFlow =
    ClosFlow<UbseMemFdBorrowReqSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_BORROW_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER,
             &adapter::FdClosBorrowGlobalMasterInvoke>;

using FdClosReturnGlobalMasterFlow =
    ClosFlow<UbseMemReturnReqSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_RETURN_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER,
             &adapter::FdClosReturnGlobalMasterInvoke>;

using FdClosExportGlobalToCascadeFlow =
    ClosFlow<UbseMemFdBorrowExportobjSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_BORROW_GLOBAL_MASTER_TO_EXPORT_CASCADE_MASTER,
             &adapter::FdClosExportGlobalToCascadeInvoke>;

using FdClosExportCascadeToGlobalFlow =
    ClosFlow<UbseMemFdBorrowExportobjSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_BORROW_EXPORT_CASCADE_MASTER_TO_GLOBAL_MASTER,
             &adapter::FdClosExportCascadeToGlobalInvoke>;

using FdClosImportGlobalToCascadeFlow =
    ClosFlow<UbseMemFdBorrowImportobjSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_BORROW_GLOBAL_MASTER_TO_IMPORT_CASCADE_MASTER,
             &adapter::FdClosImportGlobalToCascadeInvoke>;

using FdClosImportCascadeToGlobalFlow =
    ClosFlow<UbseMemFdBorrowImportobjSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_BORROW_IMPORT_CASCADE_MASTER_TO_GLOBAL_MASTER,
             &adapter::FdClosImportCascadeToGlobalInvoke>;

// NUMA 流程与 FD 一一对应，payload 换 NUMA simpo 类型，opCode 换 NUMA CLOS 回调码
using NumaClosBorrowGlobalMasterFlow =
    ClosFlow<UbseMemNumaBorrowReqSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_BORROW_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER,
             &adapter::NumaClosBorrowGlobalMasterInvoke>;

using NumaClosReturnGlobalMasterFlow =
    ClosFlow<UbseMemReturnReqSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_RETURN_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER,
             &adapter::NumaClosReturnGlobalMasterInvoke>;

using NumaClosExportGlobalToCascadeFlow =
    ClosFlow<UbseMemNumaBorrowExportobjSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_BORROW_GLOBAL_MASTER_TO_EXPORT_CASCADE_MASTER,
             &adapter::NumaClosExportGlobalToCascadeInvoke>;

using NumaClosExportCascadeToGlobalFlow =
    ClosFlow<UbseMemNumaBorrowExportobjSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_BORROW_EXPORT_CASCADE_MASTER_TO_GLOBAL_MASTER,
             &adapter::NumaClosExportCascadeToGlobalInvoke>;

using NumaClosImportGlobalToCascadeFlow =
    ClosFlow<UbseMemNumaBorrowImportobjSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_BORROW_GLOBAL_MASTER_TO_IMPORT_CASCADE_MASTER,
             &adapter::NumaClosImportGlobalToCascadeInvoke>;

using NumaClosImportCascadeToGlobalFlow =
    ClosFlow<UbseMemNumaBorrowImportobjSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_BORROW_IMPORT_CASCADE_MASTER_TO_GLOBAL_MASTER,
             &adapter::NumaClosImportCascadeToGlobalInvoke>;

// ADDR 流程与 FD/NUMA 一一对应，payload 换 ADDR simpo 类型，opCode 换 ADDR CLOS 回调码
using AddrClosBorrowGlobalMasterFlow =
    ClosFlow<UbseMemAddrBorrowReqSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_ADDR_BORROW_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER,
             &adapter::AddrClosBorrowGlobalMasterInvoke>;

using AddrClosReturnGlobalMasterFlow =
    ClosFlow<UbseMemReturnReqSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_ADDR_RETURN_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER,
             &adapter::AddrClosReturnGlobalMasterInvoke>;

using AddrClosExportGlobalToCascadeFlow =
    ClosFlow<UbseMemAddrBorrowExportobjSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_ADDR_BORROW_GLOBAL_MASTER_TO_EXPORT_CASCADE_MASTER,
             &adapter::AddrClosExportGlobalToCascadeInvoke>;

using AddrClosExportCascadeToGlobalFlow =
    ClosFlow<UbseMemAddrBorrowExportobjSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_ADDR_BORROW_EXPORT_CASCADE_MASTER_TO_GLOBAL_MASTER,
             &adapter::AddrClosExportCascadeToGlobalInvoke>;

using AddrClosImportGlobalToCascadeFlow =
    ClosFlow<UbseMemAddrBorrowImportobjSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_ADDR_BORROW_GLOBAL_MASTER_TO_IMPORT_CASCADE_MASTER,
             &adapter::AddrClosImportGlobalToCascadeInvoke>;

using AddrClosImportCascadeToGlobalFlow =
    ClosFlow<UbseMemAddrBorrowImportobjSimpo,
             UbseMemBorrowCallbackOpCode::UBSE_MEM_ADDR_BORROW_IMPORT_CASCADE_MASTER_TO_GLOBAL_MASTER,
             &adapter::AddrClosImportCascadeToGlobalInvoke>;

} // namespace ubse::mem::traits

#endif // UBSE_CLOS_FLOW_TRAITS_H
