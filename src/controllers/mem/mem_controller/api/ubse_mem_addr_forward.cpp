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

#include "ubse_mem_addr_forward.h"

#include <string>

#include "ubse_com_op_code.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_mem_advice.h"
#include "ubse_mem_controller_addr_api.h"
#include "ubse_mem_controller_msg.h"
#include "ubse_mem_forward_base.h"
#include "../message/ubse_mem_return_req_simpo.h"
#include "../message/ubse_mem_simpo_types.h"
#include "ubse_mem_clos_callback_flow.hpp"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");

using ubse::com::UbseMemBorrowCallbackOpCode;
using ubse::mem::controller::message::UbseMemAddrBorrowExportobjSimpo;
using ubse::mem::controller::message::UbseMemAddrBorrowImportobjSimpo;
using ubse::mem::controller::message::UbseMemAddrBorrowReqSimpo;
using ubse::mem::controller::message::UbseMemReturnReqSimpo;

namespace {

constexpr uint16_t AddrBorrowReqToGlobalOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_ADDR_BORROW_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

constexpr uint16_t AddrReturnReqToGlobalOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_ADDR_RETURN_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

constexpr uint16_t AddrExportObjToCascadeOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_ADDR_BORROW_GLOBAL_MASTER_TO_EXPORT_CASCADE_MASTER);
}

constexpr uint16_t AddrImportObjToCascadeOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_ADDR_BORROW_GLOBAL_MASTER_TO_IMPORT_CASCADE_MASTER);
}

constexpr uint16_t AddrExportCallbackToGlobalOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_ADDR_BORROW_EXPORT_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

constexpr uint16_t AddrImportCallbackToGlobalOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_ADDR_BORROW_IMPORT_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

void SetAddrExportObj(UbseMemAddrBorrowExportobjSimpo* simpo, const UbseMemAddrBorrowExportObj& obj)
{
    simpo->SetUbseMesgInfo(obj);
}

void SetAddrImportObj(UbseMemAddrBorrowImportobjSimpo* simpo, const UbseMemAddrBorrowImportObj& obj)
{
    simpo->SetUbseMesgInfo(obj);
}

void SetAddrBorrowReq(UbseMemAddrBorrowReqSimpo* simpo, const UbseMemAddrBorrowReq& req)
{
    simpo->SetUbseMesgInfo(req);
}

void SetAddrReturnReq(UbseMemReturnReqSimpo* simpo, const UbseMemReturnReq& req)
{
    simpo->SetUbseMemReturnReq(req);
}

} // namespace

// ==================== 级联主请求上转到全局主 ====================

UbseResult ForwardAddrBorrowReqToGlobal(const UbseMemAddrBorrowReq& req)
{
    return SendToGlobalMasterWithRetry<UbseMemAddrBorrowReqSimpo, UbseMemAddrBorrowReq>(
        AddrBorrowReqToGlobalOpCode(), req, SetAddrBorrowReq, BuildReqLogTag("addr borrow req to Global Master", req));
}

UbseResult ForwardAddrReturnReqToGlobal(const UbseMemReturnReq& req)
{
    return SendToGlobalMasterWithRetry<UbseMemReturnReqSimpo, UbseMemReturnReq>(
        AddrReturnReqToGlobalOpCode(), req, SetAddrReturnReq, BuildReqLogTag("addr return req to Global Master", req));
}

namespace {
template <class Req>
struct CascadeMasterAddrForwardTraits;

template <>
struct CascadeMasterAddrForwardTraits<UbseMemAddrBorrowReq> {
    static constexpr MemOperationType OPERATION_TYPE = MemOperationType::ADDR_BORROW;
    static constexpr const char* FAIL_MSG = "Failed to send addr borrow req to Global Master";
    static UbseResult Forward(const UbseMemAddrBorrowReq& req)
    {
        return ForwardAddrBorrowReqToGlobal(req);
    }
};

template <>
struct CascadeMasterAddrForwardTraits<UbseMemReturnReq> {
    static constexpr MemOperationType OPERATION_TYPE = MemOperationType::ADDR_RETURN;
    static constexpr const char* FAIL_MSG = "Failed to send addr return req to Global Master";
    static UbseResult Forward(const UbseMemReturnReq& req)
    {
        return ForwardAddrReturnReqToGlobal(req);
    }
};
} // namespace

void CascadeMasterSendAddrBorrowReqToGlobalMaster(const UbseMemAddrBorrowReq& req, UbseMemOperationResp& resp)
{
    resp.requestId = req.requestId;
    resp.name = req.name;
    // Comparing exportNodeId with requestNodeId checks only the payload, not the transport sender's identity.
    if (req.exportNodeId.empty() || req.exportNodeId != req.requestNodeId) {
        UBSE_LOG_ERROR << "Addr borrow rejected due to inconsistent exportNodeId: exportNodeId=" << req.exportNodeId
                       << ", requestNodeId=" << req.requestNodeId << ", name=" << req.name
                       << ", requestId=" << req.requestId;
        BuildOperationRespWhenFail(resp, req.name, req.requestNodeId,
                                   "exportNodeId is empty or differs from requestNodeId", UBSE_ERR_INVALID_ARG,
                                   MemOperationType::ADDR_BORROW);
        return;
    }
    // The node receiving the agent request fills dstNuma and dstSocket via GetNumaInfoFromAgent:
    // the Global Master over multi-hop COM for direct requests, or the local cascade master for local requests.
    uint32_t dstNuma{};
    uint32_t dstSocket{};
    if (GetNumaInfoFromAgent(req.exportNodeId, req.exportPid, dstNuma, dstSocket) != UBSE_OK) {
        BorrowFailedAdvice({MemFault::BORROW_FAULT_INTERNAL, req.name, MemType::ADDR, GetAddrReqSize(req),
                            req.exportNodeId, req.importNodeId, req.requestNodeId});
        BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Failed to get DstNuma by pid", UBSE_ERR_INTERNAL,
                                   MemOperationType::ADDR_BORROW);
        return;
    }
    auto copyReq = req;
    copyReq.dstNuma = dstNuma;
    copyReq.dstSocket = dstSocket;
    CascadeMasterSendReqToGlobalMaster<UbseMemAddrBorrowReq, CascadeMasterAddrForwardTraits<UbseMemAddrBorrowReq>>(
        copyReq, resp);
}

void CascadeMasterSendAddrReturnReqToGlobalMaster(const UbseMemReturnReq& req, UbseMemOperationResp& resp)
{
    CascadeMasterSendReqToGlobalMaster<UbseMemReturnReq, CascadeMasterAddrForwardTraits<UbseMemReturnReq>>(req, resp);
}

// ==================== 全局主下发对象到级联主 ====================

UbseResult ForwardAddrExportObjToCascade(const UbseMemAddrBorrowExportObj& exportObj)
{
    auto ret = SendToCascadeMasterWithRetry<UbseMemAddrBorrowExportobjSimpo, UbseMemAddrBorrowExportObj>(
        exportObj.req.exportNodeId, AddrExportObjToCascadeOpCode(), exportObj, SetAddrExportObj,
        BuildLogTag("addr exportObj to export cascade master", exportObj), "export");
    return ret;
}

UbseResult ForwardAddrImportObjToCascade(const UbseMemAddrBorrowImportObj& importObj)
{
    auto ret = SendToCascadeMasterWithRetry<UbseMemAddrBorrowImportobjSimpo, UbseMemAddrBorrowImportObj>(
        importObj.req.importNodeId, AddrImportObjToCascadeOpCode(), importObj, SetAddrImportObj,
        BuildLogTag("addr importObj to import cascade master", importObj), "import");
    return ret;
}

// ==================== 级联主回调上报到全局主 ====================

UbseResult ForwardAddrExportCallbackToGlobal(const UbseMemAddrBorrowExportObj& exportObj)
{
    return SendToGlobalMasterWithRetry<UbseMemAddrBorrowExportobjSimpo, UbseMemAddrBorrowExportObj>(
        AddrExportCallbackToGlobalOpCode(), exportObj, SetAddrExportObj,
        BuildLogTag("addr export callback to Global Master", exportObj));
}

UbseResult ForwardAddrImportCallbackToGlobal(const UbseMemAddrBorrowImportObj& importObj)
{
    return SendToGlobalMasterWithRetry<UbseMemAddrBorrowImportobjSimpo, UbseMemAddrBorrowImportObj>(
        AddrImportCallbackToGlobalOpCode(), importObj, SetAddrImportObj,
        BuildLogTag("addr import callback to Global Master", importObj));
}

} // namespace ubse::mem::controller
