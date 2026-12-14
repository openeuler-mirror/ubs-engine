/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2026-2026. All rights reserved.
 * ubs-engine is licensed under the Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#include "ubse_mem_numa_forward.h"

#include "ubse_com_op_code.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_mem_forward_base.h"
#include "../message/ubse_mem_return_req_simpo.h"
#include "../message/ubse_mem_simpo_types.h"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");

using ubse::com::UbseMemBorrowCallbackOpCode;
using ubse::mem::controller::message::UbseMemNumaBorrowExportobjSimpo;
using ubse::mem::controller::message::UbseMemNumaBorrowImportobjSimpo;
using ubse::mem::controller::message::UbseMemNumaBorrowReqSimpo;
using ubse::mem::controller::message::UbseMemReturnReqSimpo;

namespace {

constexpr uint16_t NumaBorrowReqToGlobalOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_BORROW_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

constexpr uint16_t NumaReturnReqToGlobalOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_RETURN_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

constexpr uint16_t NumaExportObjToCascadeOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_BORROW_GLOBAL_MASTER_TO_EXPORT_CASCADE_MASTER);
}

constexpr uint16_t NumaImportObjToCascadeOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_BORROW_GLOBAL_MASTER_TO_IMPORT_CASCADE_MASTER);
}

constexpr uint16_t NumaExportCallbackToGlobalOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_BORROW_EXPORT_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

constexpr uint16_t NumaImportCallbackToGlobalOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_BORROW_IMPORT_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

void SetNumaExportObj(UbseMemNumaBorrowExportobjSimpo* simpo, const UbseMemNumaBorrowExportObj& obj)
{
    simpo->SetUbseMesgInfo(obj);
}

void SetNumaImportObj(UbseMemNumaBorrowImportobjSimpo* simpo, const UbseMemNumaBorrowImportObj& obj)
{
    simpo->SetUbseMesgInfo(obj);
}

void SetNumaBorrowReq(UbseMemNumaBorrowReqSimpo* simpo, const UbseMemNumaBorrowReq& req)
{
    simpo->SetUbseMesgInfo(req);
}

void SetNumaReturnReq(UbseMemReturnReqSimpo* simpo, const UbseMemReturnReq& req)
{
    simpo->SetUbseMemReturnReq(req);
}

} // namespace

// ==================== 级联主请求上转到全局主 ====================

UbseResult ForwardNumaBorrowReqToGlobal(const UbseMemNumaBorrowReq& req)
{
    return SendToGlobalMasterWithRetry<UbseMemNumaBorrowReqSimpo, UbseMemNumaBorrowReq>(
        NumaBorrowReqToGlobalOpCode(), req, SetNumaBorrowReq, BuildReqLogTag("numa borrow req to Global Master", req));
}

UbseResult ForwardNumaReturnReqToGlobal(const UbseMemReturnReq& req)
{
    return SendToGlobalMasterWithRetry<UbseMemReturnReqSimpo, UbseMemReturnReq>(
        NumaReturnReqToGlobalOpCode(), req, SetNumaReturnReq, BuildReqLogTag("numa return req to Global Master", req));
}

// ==================== 全局主下发对象到级联主 ====================

UbseResult ForwardNumaExportObjToCascade(const UbseMemNumaBorrowExportObj& exportObj)
{
    if (exportObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_ERROR << "empty exportNumaInfos, name=" << exportObj.req.name;
        return UBSE_ERROR;
    }
    return SendToCascadeMasterWithRetry<UbseMemNumaBorrowExportobjSimpo, UbseMemNumaBorrowExportObj>(
        exportObj.algoResult.exportNumaInfos[0].nodeId, NumaExportObjToCascadeOpCode(), exportObj, SetNumaExportObj,
        BuildLogTag("numa exportObj to export cascade master", exportObj), "export");
}

UbseResult ForwardNumaImportObjToCascade(const UbseMemNumaBorrowImportObj& importObj)
{
    return SendToCascadeMasterWithRetry<UbseMemNumaBorrowImportobjSimpo, UbseMemNumaBorrowImportObj>(
        importObj.req.importNodeId, NumaImportObjToCascadeOpCode(), importObj, SetNumaImportObj,
        BuildLogTag("numa importObj to import cascade master", importObj), "import");
}

// ==================== 级联主回调上报到全局主 ====================

UbseResult ForwardNumaExportCallbackToGlobal(const UbseMemNumaBorrowExportObj& exportObj)
{
    return SendToGlobalMasterWithRetry<UbseMemNumaBorrowExportobjSimpo, UbseMemNumaBorrowExportObj>(
        NumaExportCallbackToGlobalOpCode(), exportObj, SetNumaExportObj,
        BuildLogTag("numa export callback to Global Master", exportObj));
}

UbseResult ForwardNumaImportCallbackToGlobal(const UbseMemNumaBorrowImportObj& importObj)
{
    return SendToGlobalMasterWithRetry<UbseMemNumaBorrowImportobjSimpo, UbseMemNumaBorrowImportObj>(
        NumaImportCallbackToGlobalOpCode(), importObj, SetNumaImportObj,
        BuildLogTag("numa import callback to Global Master", importObj));
}

} // namespace ubse::mem::controller
