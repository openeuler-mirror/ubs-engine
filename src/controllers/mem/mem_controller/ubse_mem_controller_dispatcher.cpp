/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * ubs-engine is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#include "ubse_mem_controller_dispatcher.h"
#include <string>

#include "ubse_com_op_code.h"
#include "ubse_context.h"
#include "ubse_election.h"
#include "ubse_election_def.h"
#include "ubse_election_module.h"
#include "ubse_error.h"
#include "ubse_ipc_common.h"
#include "ubse_logger.h"
#include "ubse_mem_advice.h"
#include "ubse_mem_api.h"
#include "ubse_mem_buffer_convert.h"
#include "ubse_mem_controller_api.h"
#include "ubse_mem_controller_helper.h"
#include "ubse_mem_controller_query_api.h"
#include "ubse_mem_debt_info.h"
#include "ubse_mem_rpc_processor.h"
#include "ubse_mem_sign_verifier.h"
#include "ubse_mem_util.h"
#include "ubse_mmi_def.h"
#include "ubse_mmi_interface.h"
#include "ubse_node_controller.h"
#include "ubse_str_util.h"
#include "api/ubse_mem_controller_api_common.h"
#include "message/ubse_mem_controller_def_serial.h"
#include "ubs_engine_mem.h"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");
using namespace ubse::log;
using namespace ubse::adapter_plugins::mmi;
using namespace message;
using namespace ubse::election;
using namespace ::api::server;
using namespace ubse::nodeController;
using namespace ubse::com;
using namespace ubse::utils;
using namespace ubse::node::api;
using namespace ubse::mem::util;
using namespace ubse::mem::controller;
using namespace ubse::context;

const std::string MEM_SHM_PERMISSION = "mem.shm";
const std::string MEM_FD_PERMISSION = "mem.fd";
const std::string MEM_NUMA_PERMISSION = "mem.numa";

UbseResult UbseMemControllerDispatcher::RegisterCliDispatcher()
{
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR;
    }
    auto ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                             static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_CLI_NODE_BORROW),
                                             UbseMemNodeBorrowInfoDispatch);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of NodeBorrowInfo IPC-API failed, " << FormatRetCode(ret);
        return UBSE_ERROR;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_CLI_NODE_LEND),
                                        UbseMemNodeLendInfoDispatch);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of NodeLendInfo IPC-API failed, " << FormatRetCode(ret);
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

UbseResult UbseMemControllerDispatcher::RegisterSdkDispatcher()
{
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    apiServer->RegisterIpcHandler(UBSE_LONG_LINK_REGISTER, UBSE_LONGLINK_FAULT_SHM, nullptr, MEM_SHM_PERMISSION);
    apiServer->RegisterIpcHandler(UBSE_LONG_LINK_REGISTER, UBSE_LONGLINK_FAULT_FD, nullptr, MEM_FD_PERMISSION);
    apiServer->RegisterIpcHandler(UBSE_LONG_LINK_REGISTER, UBSE_LONGLINK_FAULT_NUMA, nullptr, MEM_NUMA_PERMISSION);

    auto ret = RegisterShmSdkDispatcher();
    if (ret != UBSE_OK) {
        return ret;
    }
    ret = RegisterNumaSdkDispatcher();
    if (ret != UBSE_OK) {
        return ret;
    }
    ret = RegisterCliDispatcher();
    if (ret != UBSE_OK) {
        return ret;
    }
    return RegisterFdSdkDispatcher();
}

void SetBaseReqInfo(UbseMemBaseBorrowReq& req, const UbseRequestContext& context)
{
    req.requestId = context.requestId;
    req.udsInfo = GenUdsInfo(context);
}

uint32_t UbseMemGetMemIdByImportDispatch(const UbseIpcMessage& buffer, const UbseRequestContext& context,
                                         const uint32_t& borrowType)
{
    if (buffer.buffer == nullptr) {
        UBSE_LOG_ERROR << "buffer.buffer is null";
        return UBSE_ERROR_NULLPTR;
    }
    def::UbseMemIdQueryRequest request{};
    if (UbseMemGetMemIdByImportReqUnpack(buffer, request) != UBSE_OK) {
        UBSE_LOG_ERROR << "deserialize failed";
        return UBSE_ERROR_DESERIALIZE_FAILED;
    }
    UbseUdsInfo udsInfo = GenUdsInfo(context);
    UbseRoleInfo currentRoleInfo{};
    if (auto ret = UbseGetCurrentNodeInfo(currentRoleInfo); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get current node info, " << FormatRetCode(ret);
        return ret;
    }
    request.importNodeId = currentRoleInfo.nodeId;
    request.udsInfo = udsInfo;
    request.borrowType = borrowType;
    def::UbseExportMemDesc memDesc{};
    auto ret = UbseMemIdGetByImportMemId(request, memDesc);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "UbseMemGetMemIdByImport failed, " << FormatRetCode(ret);
        return ret;
    }
    UbseIpcMessage resp{};
    UbseMemGetMemIdByImportResponsePack(memDesc, resp);
    auto apiServerModule = UbseContext::GetInstance().GetModule<UbseApiServerModule>();
    if (apiServerModule == nullptr) {
        UBSE_LOG_ERROR << "Get api server module failed";
        SafeDeleteArray(resp.buffer);
        return UBSE_ERROR_NULLPTR;
    }
    ret = apiServerModule->SendResponse(UBSE_OK, context.requestId, resp);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << " UbseMemGetMemIdByImport response send failed, " << FormatRetCode(ret);
    }
    SafeDeleteArray(resp.buffer);
    return ret;
}

UbseResult UbseMemControllerDispatcher::GetMasterAndLocalNodeId(std::string& masterNodeId, std::string& localNodeId)
{
    // 获取主节点以及当前节点
    UbseRoleInfo masterInfo{};
    if (const auto ret = UbseGetMasterInfo(masterInfo); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get master info, " << FormatRetCode(ret);
        return ret;
    }
    UbseRoleInfo currentRoleInfo{};
    if (auto ret = UbseGetCurrentNodeInfo(currentRoleInfo); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get current node info, " << FormatRetCode(ret);
        return ret;
    }
    masterNodeId = std::move(masterInfo.nodeId);
    localNodeId = std::move(currentRoleInfo.nodeId);
    return UBSE_OK;
}

uint32_t UbseMemControllerDispatcher::UbseMemNodeBorrowInfoDispatch(const UbseIpcMessage& buffer,
                                                                    const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "UbseMemNodeBorrowInfo, requestId=" << context.requestId;
    std::vector<def::UbseNodeBorrowInfo> nodeBorrowInfo{};
    auto ret = UbseMemNodeBorrowInfoQuery(nodeBorrowInfo);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to query node borrow info, " << FormatRetCode(ret);
        return ret;
    }
    // 优先导入节点排序
    std::sort(nodeBorrowInfo.begin(), nodeBorrowInfo.end(),
              [](const def::UbseNodeBorrowInfo& a, const def::UbseNodeBorrowInfo& b) {
                  if (a.borrowSlotId == b.borrowSlotId) {
                      return a.lendSlotId < b.lendSlotId;
                  }
                  return a.borrowSlotId < b.borrowSlotId;
              });
    serial::UbseSerialization serialization{};
    if (!UbseNodeBorrowInfosSerialize(serialization, nodeBorrowInfo)) {
        return UBSE_ERROR;
    }
    auto apiServerModule = ubse::context::UbseContext::GetInstance().GetModule<UbseApiServerModule>();
    if (apiServerModule == nullptr) {
        UBSE_LOG_ERROR << "Get api server module failed";
        return UBSE_ERROR_NULLPTR;
    }
    UbseIpcMessage response{serialization.GetBuffer(), static_cast<uint32_t>(serialization.GetLength())};
    if (!response.buffer) {
        UBSE_LOG_ERROR << "Serialization response failed.";
        return UBSE_ERROR_NULLPTR;
    }
    ret = apiServerModule->SendResponse(UBSE_OK, context.requestId, response);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << " NodeBorrowHandle response send failed, " << FormatRetCode(ret);
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

uint32_t UbseMemControllerDispatcher::UbseMemNodeLendInfoDispatch(const UbseIpcMessage& buffer,
                                                                  const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "UbseMemNodeLendInfo, requestId=" << context.requestId;
    std::vector<def::UbseNodeBorrowInfo> nodeBorrowInfo{};
    auto ret = UbseMemNodeBorrowInfoQuery(nodeBorrowInfo);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to query node borrow info, " << FormatRetCode(ret);
        return ret;
    }
    // 优先导出节点排序
    std::sort(nodeBorrowInfo.begin(), nodeBorrowInfo.end(),
              [](const def::UbseNodeBorrowInfo& a, const def::UbseNodeBorrowInfo& b) {
                  if (a.lendSlotId == b.lendSlotId) {
                      return a.borrowSlotId < b.borrowSlotId;
                  }
                  return a.lendSlotId < b.lendSlotId;
              });
    serial::UbseSerialization serialization{};
    if (!UbseNodeBorrowInfosSerialize(serialization, nodeBorrowInfo)) {
        return UBSE_ERROR;
    }
    auto apiServerModule = ubse::context::UbseContext::GetInstance().GetModule<UbseApiServerModule>();
    if (apiServerModule == nullptr) {
        UBSE_LOG_ERROR << "Get api server module failed";
        return UBSE_ERROR_NULLPTR;
    }
    UbseIpcMessage response{serialization.GetBuffer(), static_cast<uint32_t>(serialization.GetLength())};
    if (!response.buffer) {
        UBSE_LOG_ERROR << "Serialization response failed.";
        return UBSE_ERROR_NULLPTR;
    }
    ret = apiServerModule->SendResponse(UBSE_OK, context.requestId, response);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << " NodeLendHandle response send failed, " << FormatRetCode(ret);
        return UBSE_ERROR;
    }
    return UBSE_OK;
}
} // namespace ubse::mem::controller
