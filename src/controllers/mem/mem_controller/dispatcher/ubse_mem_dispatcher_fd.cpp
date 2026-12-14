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

// FD SDK dispatcher implementation.
#include "../ubse_mem_controller_dispatcher.h"

#include <string>
#include <utility>
#include <vector>

#include "ubse_com_op_code.h"
#include "ubse_context.h"
#include "ubse_election.h"
#include "ubse_election_module.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_mem_advice.h"
#include "ubse_mem_buffer_convert.h"
#include "ubse_mem_controller_query_api.h"
#include "ubse_mem_rpc_processor.h"
#include "ubse_mem_sign_verifier.h"
#include "ubse_mem_util.h"
#include "ubse_mmi_def.h"
#include "ubse_mmi_interface.h"
#include "ubse_smbios.h"
#include "api/ubse_mem_controller_api_common.h"
#include "message/ubse_mem_simpo_types.h"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");
using namespace ubse::log;
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::adapter_plugins::smbios;
using namespace message;
using namespace ::api::server;
using namespace ubse::com;
using namespace ubse::mem::util;

UbseResult UbseMemControllerDispatcher::RegisterFdSdkDispatcherCreate()
{
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    auto ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                             static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_FD_CREATE),
                                             UbseMemFdBorrowDispatch, MEM_FD_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of UbseMemFdBorrowDispatch IPC-API failed, " << FormatRetCode(ret);
        return ret;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_FD_WITH_LEND_INFO),
                                        UbseMemFdBorrowWithLenderDispatch, MEM_FD_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of UbseMemFdBorrowWithLenderDispatch IPC-API failed, " << FormatRetCode(ret);
        return ret;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_FD_CREATE_WITH_CANDIDATE),
                                        UbseMemFdBorrowWithCandidate, MEM_FD_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of UbseMemFdBorrowWithCandidate IPC-API failed, " << FormatRetCode(ret);
        return ret;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_FD_PERMISSION),
                                        UbseMemFdPermissionDispatch, MEM_FD_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of UbseMemFdPermissionDispatch IPC-API failed, " << FormatRetCode(ret);
        return ret;
    }
    return UBSE_OK;
}

UbseResult UbseMemControllerDispatcher::RegisterFdSdkDispatcherDelete()
{
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    auto ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                             static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_FD_DELETE),
                                             UbseMemFdReturnDispatch, MEM_FD_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of UbseMemFdReturnDispatch IPC-API failed, " << FormatRetCode(ret);
        return ret;
    }
    return UBSE_OK;
}

UbseResult UbseMemControllerDispatcher::RegisterFdSdkDispatcherQuery()
{
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    auto ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                             static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_FD_GET),
                                             UbseMemFdGetDispatch, MEM_FD_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of UbseMemFdGetDispatch IPC-API failed, " << FormatRetCode(ret);
        return ret;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_FD_LIST), UbseMemFdListDispatch,
                                        MEM_FD_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of UbseMemFdListDispatch IPC-API failed, " << FormatRetCode(ret);
        return ret;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_FD_GET_MEM_ID_BY_IMPORT),
                                        UbseMemFdGetMemIdByImportDispatch, MEM_FD_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of UbseMemFdGetMemIdByImportDispatch IPC-API failed, " << FormatRetCode(ret);
        return ret;
    }
    return UBSE_OK;
}

UbseResult UbseMemControllerDispatcher::RegisterFdSdkDispatcher()
{
    auto ret = RegisterFdSdkDispatcherCreate();
    if (ret != UBSE_OK) {
        return ret;
    }
    ret = RegisterFdSdkDispatcherDelete();
    if (ret != UBSE_OK) {
        return ret;
    }
    ret = RegisterFdSdkDispatcherQuery();
    if (ret != UBSE_OK) {
        return ret;
    }
    return UBSE_OK;
}

uint32_t UbseMemControllerDispatcher::UbseMemFdBorrowRpc(UbseMemFdBorrowReq& req, const UbseRequestContext& context)
{
    std::string masterNodeId{};
    std::string localNodeId{};
    UbseMemControllerDispatcher dispatcher = UbseMemControllerDispatcher::GetInstance();
    auto ret = dispatcher.GetMasterAndLocalNodeId(masterNodeId, localNodeId);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to get master and local node id, "
                       << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return UBSE_ERROR;
    }
    req.importNodeId = localNodeId;
    req.requestNodeId = localNodeId;
    SetBaseReqInfo(req, context);
    ret = SetDefaultMemBorrowPrivData(req.ubseMemPrivData);
    if (ret != UBSE_OK) {
        auto fault = ret == UBSE_ERR_NOT_SUPPORTED ? MemFault::BORROW_CHIP_NOT_SUPPORTED :
                                                     MemFault::BORROW_FAULT_INTERNAL;
        BorrowFailedAdvice({fault, req.name, MemType::FD, req.size, "", req.importNodeId, req.requestNodeId});
        return ret;
    }

    if (IsHighSafety()) {
        if (const auto res =
                UbseMemSignVerifier::Sign("fd", req.trustRingData.reqSignedData, req.trustRingData.trustRingId);
            res != UBSE_OK) {
            UBSE_LOG_ERROR << "Sign for request failed, " << FormatRetCode(res);
            return res;
        }
    }

    SendParam sendParam{masterNodeId, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW),
                        static_cast<uint16_t>(UbseMemBorrowCallbackOpCode::UBSE_MEM_FD_BORROW)};
    auto comModule = ubse::context::UbseContext::GetInstance().GetModule<ubse::com::UbseComModule>();
    if (comModule == nullptr) {
        UBSE_LOG_ERROR << "Getting ComModule failed.";
        return UBSE_ERROR_NULLPTR;
    }

    UbseMemFdBorrowReqSimpoPtr ubseRequestPtr = new (std::nothrow) UbseMemFdBorrowReqSimpo();
    if (ubseRequestPtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr";
        return UBSE_ERROR_NULLPTR;
    }
    ubseRequestPtr->SetUbseMesgInfo(req);
    UbseBaseMessagePtr ubseResponsePtr = new (std::nothrow) UbseMemCallbackMessage();
    if (ubseResponsePtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr";
        return UBSE_ERROR_NULLPTR;
    }
    ret = comModule->RpcSend(sendParam, ubseRequestPtr, ubseResponsePtr);
    if (ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::BORROW_REQ_SEND_FAILED, req.name, MemType::FD, req.size, "", req.importNodeId,
                            req.requestNodeId});
        UBSE_LOG_ERROR << "Failed to Send to fd borrow req to master, " << FormatRetCode(ret);
        return ret;
    }
    UBSE_LOG_INFO << "Success to Send to fd borrow req to master, requestId=" << req.requestId;
    return UBSE_OK;
}

uint32_t UbseMemControllerDispatcher::UbseMemFdBorrowDispatch(const UbseIpcMessage& buffer,
                                                              const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "UbseMemFdBorrowDispatch, requestId=" << context.requestId;
    // buffer 转结构
    UbseMemFdBorrowReq req{};
    auto ret = UbseMemCreateReqUnpack(buffer, req);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "UbseMemFdBorrowReq unpack failed, " << FormatRetCode(ret);
        return ret;
    }
    return UbseMemFdBorrowRpc(req, context);
}

uint32_t UbseMemControllerDispatcher::UbseMemFdBorrowWithLenderDispatch(const UbseIpcMessage& buffer,
                                                                        const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "UbseMemFdBorrowWithLenderDispatch, requestId=" << context.requestId;
    // buffer 转结构
    UbseMemFdBorrowReq req{};
    auto ret = UbseMemCreateWithLenderReqUnpack(buffer, req);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "UbseMemFdBorrowReq unpack failed, " << FormatRetCode(ret);
        return ret;
    }
    return UbseMemFdBorrowRpc(req, context);
}

uint32_t UbseMemControllerDispatcher::UbseMemFdBorrowWithCandidate(const UbseIpcMessage& buffer,
                                                                   const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "UbseMemFdBorrowWithCandidate, requestId=" << context.requestId;
    // buffer 转结构
    UbseMemFdBorrowReq req{};
    auto ret = UbseMemCreateWithCandidateReqUnpack(buffer, req);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "UbseMemFdBorrowReq unpack failed, " << FormatRetCode(ret);
        return ret;
    }
    return UbseMemFdBorrowRpc(req, context);
}

uint32_t UbseMemControllerDispatcher::UbseMemFdReturnDispatch(const UbseIpcMessage& buffer,
                                                              const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "UbseMemFdReturnDispatch, requestId=" << context.requestId;
    UbseMemReturnReq req{};
    std::string masterNodeId;
    std::string localNodeId;
    if (auto ret = GetInstance().GetMasterAndLocalNodeId(masterNodeId, localNodeId); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get master and local node id, " << FormatRetCode(ret);
        return ret;
    }
    if (auto ret = UbseMemFdDeleteReqUnpack(buffer, req); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to unpack req, " << FormatRetCode(ret);
        return ret;
    }
    req.requestNodeId = localNodeId;
    req.importNodeId = localNodeId;
    SetBaseReqInfo(req, context);
    SendParam sendParam{masterNodeId, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP),
                        static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_FD_RETURN)};
    auto comModule = ubse::context::UbseContext::GetInstance().GetModule<ubse::com::UbseComModule>();
    if (comModule == nullptr) {
        UBSE_LOG_ERROR << "Getting ComModule failed.";
        return UBSE_ERROR_NULLPTR;
    }

    UbseMemReturnReqSimpoPtr ubseRequestPtr = new (std::nothrow) UbseMemReturnReqSimpo();
    if (ubseRequestPtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr";
        return UBSE_ERROR_NULLPTR;
    }
    ubseRequestPtr->SetUbseMemReturnReq(req);
    UbseBaseMessagePtr ubseResponsePtr = new (std::nothrow) UbseMemCallbackMessage();
    if (ubseResponsePtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto ret = comModule->RpcSend(sendParam, ubseRequestPtr, ubseResponsePtr);
    if (ret != UBSE_OK) {
        BorrowFailedAdvice(
            {MemFault::RETURN_REQ_SEND_FAILED, req.name, MemType::FD, 0, "", req.importNodeId, req.requestNodeId});
        UBSE_LOG_ERROR << "Failed to Send fd borrow request, " << FormatRetCode(ret);
        return ret;
    }
    return UBSE_OK;
}

uint32_t UbseMemControllerDispatcher::UbseMemFdPermissionDispatch(const UbseIpcMessage& buffer,
                                                                  const UbseRequestContext& context)
{
    std::string masterNodeId{};
    std::string localNodeId{};
    if (UbseSmbios::GetInstance().IsClosType()) {
        // The local cascade master holds the full FD import object needed for permission checks.
        ubse::election::UbseRoleInfo currentRoleInfo{};
        if (auto ret = ubse::election::UbseGetCurrentNodeInfo(currentRoleInfo); ret != UBSE_OK) {
            UBSE_LOG_ERROR << "failed to get current node info, " << FormatRetCode(ret)
                           << ", requestId=" << context.requestId;
            return ret;
        }
        localNodeId = std::move(currentRoleInfo.nodeId);
        auto electionModule = ubse::context::UbseContext::GetInstance().GetModule<ubse::election::UbseElectionModule>();
        if (electionModule == nullptr) {
            UBSE_LOG_ERROR << "Getting the election module failed, requestId=" << context.requestId;
            return UBSE_ERROR_NULLPTR;
        }
        ubse::election::Node localMaster{};
        if (auto ret = electionModule->GetLocalMasterNode(localMaster); ret != UBSE_OK) {
            UBSE_LOG_ERROR << "failed to get local master node, " << FormatRetCode(ret)
                           << ", requestId=" << context.requestId;
            return ret;
        }
        if (localMaster.id.empty()) {
            UBSE_LOG_ERROR << "local master node ID is empty, requestId=" << context.requestId;
            return UBSE_ERR_NODE_NOT_EXIST;
        }
        masterNodeId = std::move(localMaster.id);
    } else {
        auto ret = GetInstance().GetMasterAndLocalNodeId(masterNodeId, localNodeId);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "failed to get master and local node id, " << FormatRetCode(ret)
                           << ", requestId=" << context.requestId;
            return UBSE_ERROR;
        }
    }
    UbseMemFdPermissionReq fdPermissionReq{};
    auto ret = UbseMemFdPermissionReqUnpack(buffer, fdPermissionReq);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to unpack fd permission, "
                       << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return ret;
    }
    fdPermissionReq.requestNodeId = localNodeId;
    SetBaseReqInfo(fdPermissionReq, context);
    UbseBaseMessagePtr reqMessagePtr = new (std::nothrow) UbseMemFdPermissionReqMessage(fdPermissionReq);
    if (reqMessagePtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new reqMessagePtr";
        return UBSE_ERROR_NULLPTR;
    }
    UbseBaseMessagePtr respMessagePtr = new (std::nothrow) UbseMemFdPermissionRespMessage();
    if (respMessagePtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new respMessagePtr";
        return UBSE_ERROR_NULLPTR;
    }

    SendParam sendParam{masterNodeId, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP),
                        static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_FD_PERMISSION)};
    auto comModule = ubse::context::UbseContext::GetInstance().GetModule<ubse::com::UbseComModule>();
    if (comModule == nullptr) {
        UBSE_LOG_ERROR << "Getting ComModule failed.";
        return UBSE_ERROR_NULLPTR;
    }

    ret = comModule->RpcSend(sendParam, reqMessagePtr, respMessagePtr);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to Send to master, " << FormatRetCode(ret) << ", requestId=" << context.requestId;
        return ret;
    }
    UBSE_LOG_INFO << "Success to Send to master";
    auto response = UbseBaseMessage::DeConvert<UbseMemFdPermissionRespMessage>(respMessagePtr);
    if (response == nullptr) {
        UBSE_LOG_ERROR << "Failed to deserialize fd permission response";
        return UBSE_ERROR_NULLPTR;
    }
    auto fdPermissionResp = response->fdPermissionResp;
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<UbseApiServerModule>();
    if (apiServer == nullptr) {
        UBSE_LOG_ERROR << "Failed to get api server";
        return UBSE_ERROR_NULLPTR;
    }
    UbseIpcMessage responseMessage{nullptr, 0};
    return apiServer->SendResponse(fdPermissionResp.result, fdPermissionResp.requestId, responseMessage);
}

uint32_t UbseMemControllerDispatcher::UbseMemFdGetDispatch(const UbseIpcMessage& buffer,
                                                           const UbseRequestContext& context)
{
    std::string name{};
    auto ret = UbseMemNameUnpack(buffer, name);
    if (ret != UBSE_OK) {
        return ret;
    }
    UbseUdsInfo udsInfo = GenUdsInfo(context);
    ubse::mem::def::UbseMemFdDesc fdDesc;
    UbseIpcMessage resp{};
    ret = ubse::mem::controller::UbseMemFdGet(name, fdDesc, &udsInfo);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "UbseMemFdGet failed, " << FormatRetCode(ret);
        return ret;
    }
    // 打包
    ret = UbseMemFdDescPack(fdDesc, resp);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "UbseMemFdDescPack failed, " << FormatRetCode(ret);
        return ret;
    }
    auto apiServerModule = ubse::context::UbseContext::GetInstance().GetModule<UbseApiServerModule>();
    if (apiServerModule == nullptr) {
        UBSE_LOG_ERROR << "Get api server module failed";
        delete[] resp.buffer;
        resp.buffer = nullptr;
        return UBSE_ERROR_NULLPTR;
    }
    ret = apiServerModule->SendResponse(UBSE_OK, context.requestId, resp);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "TopologyInfoQuery response send failed, " << FormatRetCode(ret);
    }
    delete[] resp.buffer;
    resp.buffer = nullptr;
    return ret;
}
uint32_t UbseMemControllerDispatcher::UbseMemFdListDispatch(const UbseIpcMessage& buffer,
                                                            const UbseRequestContext& context)
{
    std::vector<ubse::mem::def::UbseMemFdDesc> fdList{};
    UbseUdsInfo udsInfo = GenUdsInfo(context);
    auto ret = UbseMemFdList(udsInfo, fdList);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "UbseMemFdList failed, " << FormatRetCode(ret);
        return ret;
    }
    UbseIpcMessage resp{};
    ret = UbseMemFdDescListPack(fdList, resp);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "UbseMemFdDescListPack failed, " << FormatRetCode(ret);
        return ret;
    }
    auto apiServerModule = ubse::context::UbseContext::GetInstance().GetModule<UbseApiServerModule>();
    if (apiServerModule == nullptr) {
        UBSE_LOG_ERROR << "Get api server module failed";
        delete[] resp.buffer;
        resp.buffer = nullptr;
        return UBSE_ERROR_NULLPTR;
    }
    ret = apiServerModule->SendResponse(UBSE_OK, context.requestId, resp);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "TopologyInfoQuery response send failed, " << FormatRetCode(ret);
    }
    delete[] resp.buffer;
    resp.buffer = nullptr;
    return ret;
}

uint32_t UbseMemControllerDispatcher::UbseMemFdGetMemIdByImportDispatch(const UbseIpcMessage& buffer,
                                                                        const UbseRequestContext& context)
{
    return UbseMemGetMemIdByImportDispatch(buffer, context, static_cast<uint32_t>(UbseMemBorrowType::FD_BORROW));
}

} // namespace ubse::mem::controller
