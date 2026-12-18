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

#ifndef UBSE_MEM_BORROW_ADMISSION_HPP
#define UBSE_MEM_BORROW_ADMISSION_HPP

#include "ubse_mem_advice.h"
#include "ubse_mem_controller_api_common.h"

// 运行层级：多层共用（LocalMaster / GlobalMaster）
// 职责与流向：共用 CheckBorrowAdmission 校验借用准入；FD 和 NUMA 还共用 ScheduleBorrowImport 调度导入。

namespace ubse::mem::controller {

struct BorrowAdmission {
    bool ready{false};
    uint32_t result{UBSE_OK};
};

// The caller supplies validation and the resource lookup for its ledger.
// Local FD and NUMA initialize only requestId; CLOS also initializes the response name.
template <bool SetResponseName = true, class Req, class Validate, class CheckResource>
BorrowAdmission CheckBorrowAdmission(const Req& req, UbseMemOperationResp& resp, MemType type,
                                     MemOperationType operation, size_t size, const std::string& exportNodeId,
                                     Validate validate, CheckResource checkResource)
{
    resp.requestId = req.requestId;
    if constexpr (SetResponseName) {
        resp.name = req.name;
    }
    if (!IsMemBorrowFeatureSupported()) {
        BorrowFailedAdvice({MemFault::BORROW_CHIP_NOT_SUPPORTED, req.name, type, size, exportNodeId, req.importNodeId,
                            req.requestNodeId});
        return {false, BuildMemFeatureNotSupportedResp(resp, req.name, req.requestNodeId, operation)};
    }
    if (auto ret = validate(req, resp); ret != UBSE_OK) {
        return {false, ret};
    }
    if (WaitInitLedgerSuccess(req.importNodeId) != UBSE_OK) {
        BorrowFailedAdvice({MemFault::BORROW_IMPORT_IN_MAINTENANCE, req.name, type, size, exportNodeId,
                            req.importNodeId, req.requestNodeId});
        return {false, BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "importNode is not working.",
                                                  UBSE_ENGINE_ERR_IMPORT_LEDGERING, operation)};
    }
    const auto errCode = checkResource(req.name, req.importNodeId);
    if (errCode != UBSE_ERR_NOT_EXIST) {
        BorrowFailedAdvice(
            {MemFault::BORROW_NAME_EXIST, req.name, type, size, exportNodeId, req.importNodeId, req.requestNodeId});
        return {false,
                BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Resource Exist.", errCode, operation)};
    }
    return {true, UBSE_OK};
}

// The caller supplies its scheduling policy, including retries and node locks.
template <class Req, class ImportObj, class Allocate, class LogFailure>
BorrowAdmission ScheduleBorrowImport(const Req& req, ImportObj& importObj, UbseMemOperationResp& resp, MemType type,
                                     MemOperationType operation, size_t size, const std::string& exportNodeId,
                                     Allocate allocate, LogFailure logFailure)
{
    importObj.req = req;
    importObj.req.trustRingData.ClearReqSignedDataMemory();
    importObj.status.state = UBSE_MEM_SCHEDULING;
    const auto ret = allocate(importObj);
    if (ret == UBSE_OK && !importObj.algoResult.exportNumaInfos.empty()) {
        return {true, UBSE_OK};
    }
    logFailure(importObj, ret);
    BorrowFailedAdvice(
        {MemFault::BORROW_SCHEDULE_FAILED, req.name, type, size, exportNodeId, req.importNodeId, req.requestNodeId});
    return {false, BuildOperationRespWhenFail(resp, req.name, req.requestNodeId, "Failed to allocate",
                                              UBSE_ERR_ALLOCATE, operation)};
}

} // namespace ubse::mem::controller

#endif // UBSE_MEM_BORROW_ADMISSION_HPP
