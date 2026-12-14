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

#include "ubse_mem_fd_forward.h"

#include "ubse_com_op_code.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_mem_forward_base.h"
#include "../message/ubse_mem_return_req_simpo.h"
#include "../message/ubse_mem_simpo_types.h"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");

using ubse::com::UbseMemBorrowCallbackOpCode;
using ubse::mem::controller::message::UbseMemFdBorrowExportobjSimpo;
using ubse::mem::controller::message::UbseMemFdBorrowImportobjSimpo;
using ubse::mem::controller::message::UbseMemFdBorrowReqSimpo;
using ubse::mem::controller::message::UbseMemReturnReqSimpo;

namespace {

constexpr uint16_t FdBorrowReqToGlobalOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_BORROW_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

constexpr uint16_t FdReturnReqToGlobalOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_RETURN_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

constexpr uint16_t FdExportObjToCascadeOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_BORROW_GLOBAL_MASTER_TO_EXPORT_CASCADE_MASTER);
}

constexpr uint16_t FdImportObjToCascadeOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_BORROW_GLOBAL_MASTER_TO_IMPORT_CASCADE_MASTER);
}

constexpr uint16_t FdExportCallbackToGlobalOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_BORROW_EXPORT_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

constexpr uint16_t FdImportCallbackToGlobalOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_BORROW_IMPORT_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

void SetFdExportObj(UbseMemFdBorrowExportobjSimpo* simpo, const UbseMemFdBorrowExportObj& obj)
{
    simpo->SetUbseMesgInfo(obj);
}

void SetFdImportObj(UbseMemFdBorrowImportobjSimpo* simpo, const UbseMemFdBorrowImportObj& obj)
{
    simpo->SetUbseMesgInfo(obj);
}

void SetFdBorrowReq(UbseMemFdBorrowReqSimpo* simpo, const UbseMemFdBorrowReq& req)
{
    simpo->SetUbseMesgInfo(req);
}

void SetFdReturnReq(UbseMemReturnReqSimpo* simpo, const UbseMemReturnReq& req)
{
    simpo->SetUbseMemReturnReq(req);
}

} // namespace

// ==================== 级联主请求上转到全局主 ====================

UbseResult ForwardFdBorrowReqToGlobal(const UbseMemFdBorrowReq& req)
{
    return SendToGlobalMasterWithRetry<UbseMemFdBorrowReqSimpo, UbseMemFdBorrowReq>(
        FdBorrowReqToGlobalOpCode(), req, SetFdBorrowReq, BuildReqLogTag("fd borrow req to Global Master", req));
}

UbseResult ForwardFdReturnReqToGlobal(const UbseMemReturnReq& req)
{
    return SendToGlobalMasterWithRetry<UbseMemReturnReqSimpo, UbseMemReturnReq>(
        FdReturnReqToGlobalOpCode(), req, SetFdReturnReq, BuildReqLogTag("fd return req to Global Master", req));
}

// ==================== 全局主下发对象到级联主 ====================

UbseResult ForwardFdExportObjToCascade(const UbseMemFdBorrowExportObj& exportObj)
{
    if (exportObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_ERROR << "empty exportNumaInfos, name=" << exportObj.req.name;
        return UBSE_ERROR;
    }
    return SendToCascadeMasterWithRetry<UbseMemFdBorrowExportobjSimpo, UbseMemFdBorrowExportObj>(
        exportObj.algoResult.exportNumaInfos[0].nodeId, FdExportObjToCascadeOpCode(), exportObj, SetFdExportObj,
        BuildLogTag("fd exportObj to export cascade master", exportObj), "export");
}

UbseResult ForwardFdImportObjToCascade(const UbseMemFdBorrowImportObj& importObj)
{
    return SendToCascadeMasterWithRetry<UbseMemFdBorrowImportobjSimpo, UbseMemFdBorrowImportObj>(
        importObj.req.importNodeId, FdImportObjToCascadeOpCode(), importObj, SetFdImportObj,
        BuildLogTag("fd importObj to import cascade master", importObj), "import");
}

// ==================== 级联主回调上报到全局主 ====================

UbseResult ForwardFdExportCallbackToGlobal(const UbseMemFdBorrowExportObj& exportObj)
{
    return SendToGlobalMasterWithRetry<UbseMemFdBorrowExportobjSimpo, UbseMemFdBorrowExportObj>(
        FdExportCallbackToGlobalOpCode(), exportObj, SetFdExportObj,
        BuildLogTag("fd export callback to Global Master", exportObj));
}

UbseResult ForwardFdImportCallbackToGlobal(const UbseMemFdBorrowImportObj& importObj)
{
    return SendToGlobalMasterWithRetry<UbseMemFdBorrowImportobjSimpo, UbseMemFdBorrowImportObj>(
        FdImportCallbackToGlobalOpCode(), importObj, SetFdImportObj,
        BuildLogTag("fd import callback to Global Master", importObj));
}

} // namespace ubse::mem::controller
