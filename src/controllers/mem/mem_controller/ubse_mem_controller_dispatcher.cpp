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

template <class TReq>
UbseResult SendToMasterIfNotMaster(std::string& masterNodeId, TReq& requestPtr, uint16_t moduleCode, uint16_t opCode)
{
    UbseBaseMessagePtr ubseResponsePtr = new (std::nothrow) UbseMemCallbackMessage();
    SendParam sendParam{masterNodeId, moduleCode, opCode};
    if (ubseResponsePtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ubseResponsePtr.";
        return UBSE_ERROR_NULLPTR;
    }
    auto comModule = ubse::context::UbseContext::GetInstance().GetModule<UbseComModule>();
    if (comModule == nullptr) {
        UBSE_LOG_ERROR << "Getting ComModule failed.";
        return UBSE_ERROR_NULLPTR;
    }
    auto ret = comModule->RpcSend(sendParam, requestPtr, ubseResponsePtr);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to Send to master, " << FormatRetCode(ret);
        return ret;
    }

    UBSE_LOG_INFO << "Success to Send to master, masterNodeId=" << masterNodeId;
    return ret;
}

UbseResult UbseMemControllerDispatcher::RegisterShmSdkDispatcherCreate()
{
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR;
    }
    auto ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                             static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_SHM_CREATE),
                                             MemShmCreateDispatcher, MEM_SHM_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of MemShmCreateDispatcher IPC-API failed, " << FormatRetCode(ret);
        return UBSE_ERROR;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_SHM_CREATE_WITH_AFFINITY),
                                        MemShmCreateDispatcherWithAffinity, MEM_SHM_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of MemShmCreateWithAffinityDispatcher IPC-API failed, " << FormatRetCode(ret);
        return UBSE_ERROR;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_SHM_CREATE_WITH_LENDER),
                                        MemShmCreateDispatcherWithLender, MEM_SHM_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of MemShmCreateDispatcherWithLender IPC-API failed, " << FormatRetCode(ret);
        return UBSE_ERROR;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_SHM_ATTACH),
                                        MemShmAttachDispatcher, MEM_SHM_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of MemShmAttachDispatcher IPC-API failed, " << FormatRetCode(ret);
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

UbseResult UbseMemControllerDispatcher::RegisterShmSdkDispatcherDelete()
{
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    auto ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                             static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_SHM_DETACH),
                                             MemShmDetachDispatcher, MEM_SHM_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of MemShmDetachDispatcher IPC-API failed, " << FormatRetCode(ret);
        return UBSE_ERROR;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_SHM_DELETE),
                                        MemShmReturnDispatcher, MEM_SHM_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of MemShmReturnDispatcher IPC-API failed, " << FormatRetCode(ret);
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

UbseResult UbseMemControllerDispatcher::RegisterShmSdkDispatcherQuery()
{
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR;
    }
    auto ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                             static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_SHM_GET),
                                             MemShmGetDispatcher, MEM_SHM_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of MemShmGetDispatcher IPC-API failed, " << FormatRetCode(ret);
        return UBSE_ERROR;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_SHM_LIST), MemShmListDispatcher,
                                        MEM_SHM_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of MemShmListDispatcher IPC-API failed, " << FormatRetCode(ret);
        return UBSE_ERROR;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_SHM_LIST_WITH_PREFIX),
                                        MemShmListWithPrefixDispatcher, MEM_SHM_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of MemShmListWithPrefixDispatcher IPC-API failed, " << FormatRetCode(ret);
        return UBSE_ERROR;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_SHM_MEMID_STATUS_GET),
                                        MemShmMemFaultGet, MEM_SHM_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of MemShmMemFaultGet IPC-API failed, " << FormatRetCode(ret);
        return UBSE_ERROR;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_SHM_GET_MEM_ID_BY_IMPORT),
                                        UbseMemShmGetMemIdByImportDispatch, MEM_SHM_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of UbseMemShmGetMemIdByImportDispatch IPC-API failed, " << FormatRetCode(ret);
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

UbseResult UbseMemControllerDispatcher::RegisterShmSdkDispatcher()
{
    auto ret = RegisterShmSdkDispatcherCreate();
    if (ret != UBSE_OK) {
        return ret;
    }
    ret = RegisterShmSdkDispatcherDelete();
    if (ret != UBSE_OK) {
        return ret;
    }
    ret = RegisterShmSdkDispatcherQuery();
    if (ret != UBSE_OK) {
        return ret;
    }
    return UBSE_OK;
}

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

inline void fillShmBorrowReqFlag(UbseMemShareBorrowReq& shareBorrowReq, uint64_t flag)
{
    // ubseMemPrivData adTrOchip赋默认值1和cacheableFlag赋默认值0
    shareBorrowReq.ubseMemPrivData.onePth = 1;
    shareBorrowReq.ubseMemPrivData.wrDelayComp = 0;
    shareBorrowReq.ubseMemPrivData.reduceDelayComp = 0;
    shareBorrowReq.ubseMemPrivData.cmoDelayComp = 0;
    shareBorrowReq.ubseMemPrivData.so = 0;
    shareBorrowReq.ubseMemPrivData.adTrOchip = 1;
    shareBorrowReq.ubseMemPrivData.cacheableFlag = 0;
    shareBorrowReq.shmAnonymous = false;

    if ((flag & UBS_MEM_FLAG_NO_WR_DELAY) != 0) {
        shareBorrowReq.ubseMemPrivData.wrDelayComp = 1;
        shareBorrowReq.ubseMemPrivData.reduceDelayComp = 1;
        shareBorrowReq.ubseMemPrivData.cmoDelayComp = 1;
    }
    if ((flag & UBS_MEM_FLAG_SHM_ANONYMOUS) != 0) {
        shareBorrowReq.shmAnonymous = true;
    }
    if ((flag & UBS_MEM_FLAG_CACHEABLE) != 0) {
        shareBorrowReq.ubseMemPrivData.cacheableFlag = 1;
    }
}

UbseResult UbseMemControllerDispatcher::ShmDispatcherToShmReq(const def::UbseMemShmDispatcher& memShmDispatcher,
                                                              UbseMemShareBorrowReq& shareBorrowReq)
{
    shareBorrowReq.name = memShmDispatcher.name;
    shareBorrowReq.size = memShmDispatcher.size;
    // 填充flag
    fillShmBorrowReqFlag(shareBorrowReq, memShmDispatcher.flag);
    error_t cpyRet =
        memcpy_s(shareBorrowReq.usrInfo, UBSE_MAX_USR_INFO_LEN, memShmDispatcher.usrInfo, UBSE_MAX_USR_INFO_LEN);
    if (cpyRet != EOK) {
        UBSE_LOG_ERROR << "usrInfo cpy failed, ret:" << cpyRet;
        return UBSE_ERROR;
    }
    shareBorrowReq.shmRegion.nodeNum = memShmDispatcher.shmRegion.nodeCnt;
    for (int i = 0; i < shareBorrowReq.shmRegion.nodeNum; i++) {
        ubse::adapter_plugins::mmi::UbseNodeInfo ubseNodeInfo;
        ubseNodeInfo.index = memShmDispatcher.shmRegion.slotIds[i];
        const std::string shmNodeId = std::to_string(memShmDispatcher.shmRegion.slotIds[i]);
        ubseNodeInfo.nodeId = shmNodeId;
        shareBorrowReq.shmRegion.nodelist.push_back(ubseNodeInfo);
    }

    // 回填provider
    for (int i = 0; i < memShmDispatcher.provider.nodeCnt; i++) {
        shareBorrowReq.providerList.push_back(std::to_string(memShmDispatcher.provider.slotIds[i]));
    }
    // 回填affinitySocketId
    shareBorrowReq.withAffinity.affinitySocketId = memShmDispatcher.affinitySocketId;
    return UBSE_OK;
}
UbseResult UbseMemControllerDispatcher::BufferToShmBorrowReq(const UbseIpcMessage& buffer,
                                                             UbseMemShareBorrowReqSimpoPtr& reqSimpo,
                                                             const std::string& requestNodeId,
                                                             const UbseRequestContext& context, bool withAffinity)
{
    def::UbseMemShmDispatcher shmDispatcher;
    uint32_t ret = UBSE_OK;
    if (withAffinity) {
        ret = UbseMemShmCreateWithAffinityReqUnpack(buffer, shmDispatcher);
    } else {
        ret = UbseMemShmCreateReqUnpack(buffer, shmDispatcher);
    }
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "shm create req unpack failed, " << FormatRetCode(ret) + ", requestId=";
        return ret;
    }
    UbseMemShareBorrowReq shareBorrowReq{};
    shareBorrowReq.requestNodeId = requestNodeId;
    SetBaseReqInfo(shareBorrowReq, context);
    ret = ShmDispatcherToShmReq(shmDispatcher, shareBorrowReq);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "ShmDispatcherToShmReq failed, " << FormatRetCode(ret) + ", requestId=";
        return ret;
    }

    reqSimpo = new (std::nothrow) UbseMemShareBorrowReqSimpo();
    if (reqSimpo == nullptr) {
        UBSE_LOG_ERROR << "new obj failed.";
        return UBSE_ERROR_NULLPTR;
    }
    reqSimpo->SetUbseMemShareBorrowReq(shareBorrowReq);
    return UBSE_OK;
}
UbseResult UbseMemControllerDispatcher::BufferToShmAttachReq(const UbseIpcMessage& buffer,
                                                             UbseMemShareAttachReqSimpoPtr& reqSimpo,
                                                             std::string& requestNodeId,
                                                             const UbseRequestContext& context)
{
    UbseMemShareAttachReq shareAttachReq{};
    auto ret = UbseMemShmAttachReqUnpack(buffer, shareAttachReq);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "shm create req unpack failed, " << FormatRetCode(ret) + ", requestId=";
        return ret;
    }
    shareAttachReq.requestNodeId = requestNodeId;
    shareAttachReq.importNodeId = requestNodeId;
    SetBaseReqInfo(shareAttachReq, context);
    reqSimpo = new (std::nothrow) UbseMemShareAttachReqSimpo();
    if (reqSimpo == nullptr) {
        UBSE_LOG_ERROR << "new obj failed.";
        return UBSE_ERROR_NULLPTR;
    }
    reqSimpo->SetUbseMemShareAttachReq(shareAttachReq);
    return UBSE_OK;
}
UbseResult UbseMemControllerDispatcher::BufferToShmGetReq(const UbseIpcMessage& buffer, std::string& name)
{
    if (const auto ret = UbseMemShmGetReqUnpack(buffer, name); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "shm get req unpack failed, " << FormatRetCode(ret) + ", requestId=";
        return ret;
    }
    return UBSE_OK;
}
UbseResult UbseMemControllerDispatcher::BufferToShmStatusGetReq(const UbseIpcMessage& buffer, std::string& name)
{
    if (const auto ret = UbseMemShmtatusGetReqUnPack(buffer, name); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "shm status get req unpack failed, " << FormatRetCode(ret) + ", requestId=";
        return ret;
    }
    return UBSE_OK;
}
UbseResult UbseMemControllerDispatcher::BufferToShmDetachReq(const UbseIpcMessage& buffer,
                                                             UbseMemShareDetachReqSimpoPtr& reqSimpo,
                                                             std::string& requestNodeId,
                                                             const UbseRequestContext& context)
{
    UbseMemShareDetachReq shareDetachReq{};
    auto ret = UbseMemShmDetachReqUnpack(buffer, shareDetachReq);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "shm create req unpack failed, " << FormatRetCode(ret) + ", requestId=";
        return ret;
    }
    shareDetachReq.requestNodeId = requestNodeId;
    shareDetachReq.unImportNodeId = requestNodeId;
    SetBaseReqInfo(shareDetachReq, context);
    reqSimpo = new (std::nothrow) UbseMemShareDetachReqSimpo();
    if (reqSimpo == nullptr) {
        UBSE_LOG_ERROR << "new obj failed.";
        return UBSE_ERROR_NULLPTR;
    }
    reqSimpo->SetUbseMemShareDetachReq(shareDetachReq);
    return UBSE_OK;
}
UbseResult UbseMemControllerDispatcher::BufferToShmReturnReq(const UbseIpcMessage& buffer,
                                                             UbseMemReturnReqSimpoPtr& reqSimpo,
                                                             std::string& requestNodeId,
                                                             const UbseRequestContext& context)
{
    UbseMemReturnReq shareRetrunReq{};
    if (auto ret = UbseMemShmDeleteReqUnpack(buffer, shareRetrunReq); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "shm create req unpack failed, " << FormatRetCode(ret) + ", requestId=";
        return ret;
    }
    shareRetrunReq.requestNodeId = requestNodeId;
    SetBaseReqInfo(shareRetrunReq, context);
    shareRetrunReq.uid = context.clientInfo.uid;
    shareRetrunReq.gid = context.clientInfo.gid;
    reqSimpo = new (std::nothrow) UbseMemReturnReqSimpo();
    if (reqSimpo == nullptr) {
        UBSE_LOG_ERROR << "new obj failed.";
        return UBSE_ERROR_NULLPTR;
    }
    reqSimpo->SetUbseMemReturnReq(shareRetrunReq);
    return UBSE_OK;
}
uint32_t UbseMemControllerDispatcher::MemShmBorrowRespDispatcher(UbseMemOperationResp& resp)
{
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    UbseIpcMessage message{};
    // 结构转换
    const auto ret = apiServer->SendResponse(resp.errorCode, resp.requestId, message);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to send response, response errorcode=" << resp.errorCode
                       << ", requestId=" << resp.requestId;
    }
    return ret;
}
uint32_t UbseMemControllerDispatcher::MemShmAttachRespDispatcher(UbseMemOperationResp& resp)
{
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    UbseIpcMessage message{};
    // 根据name回查账本
    def::UbseMemShmDesc shmDesc{};
    auto ret = UbseMemShmGetByNodeId(resp.name, shmDesc, resp.requestNodeId);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "failed to get shm desc, " << FormatRetCode(ret);
    }
    // 结构转换
    UbseMemShmAttachResponsePack(shmDesc, message);
    ret = apiServer->SendResponse(resp.errorCode, resp.requestId, message);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to send response, response errorcode=" << resp.errorCode
                       << ", requestId=" << resp.requestId;
    }
    delete[] message.buffer;
    message.buffer = nullptr;
    return ret;
}
uint32_t UbseMemControllerDispatcher::MemShmDetachRespDispatcher(UbseMemOperationResp& resp)
{
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    // 取requestId， 发给ApiServer
    UbseIpcMessage message{};
    // 结构转换
    return apiServer->SendResponse(resp.errorCode, resp.requestId, message);
}
uint32_t UbseMemControllerDispatcher::MemReturnRespDispatcher(UbseMemOperationResp& resp)
{
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    // 取requestId， 发给ApiServer
    UbseIpcMessage message{};
    // 结构转换
    return apiServer->SendResponse(resp.errorCode, resp.requestId, message);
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

uint32_t UbseMemControllerDispatcher::MemShmCreateDispatcher(const UbseIpcMessage& buffer,
                                                             const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "shm create dispatcher, requestId=" << context.requestId;
    // 获取主节点以及当前节点
    std::string masterNodeId{};
    std::string localNodeId{};
    auto ret = GetInstance().GetMasterAndLocalNodeId(masterNodeId, localNodeId);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to get master and local node id, "
                       << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return UBSE_ERR_DAEMON_UNREACHABLE;
    }

    // buffer 转结构
    UbseMemShareBorrowReqSimpoPtr reqSimpoPtr{};
    ret = GetInstance().BufferToShmBorrowReq(buffer, reqSimpoPtr, localNodeId, context, false);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to convert buffer, " << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return ret;
    }

    if (IsHighSafety()) {
        auto req = reqSimpoPtr->GetUbseMemShareBorrowReq();
        if (const auto res =
                UbseMemSignVerifier::Sign("share", req.trustRingData.reqSignedData, req.trustRingData.trustRingId);
            res != UBSE_OK) {
            UBSE_LOG_ERROR << "Sign for request failed, " << FormatRetCode(res);
            return res;
        }
        reqSimpoPtr->SetUbseMemShareBorrowReq(req);
    }
    ret = SendToMasterIfNotMaster(masterNodeId, reqSimpoPtr, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW),
                                  static_cast<uint16_t>(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW));

    if (ret != UBSE_OK) {
        if (reqSimpoPtr != nullptr) {
            auto req = reqSimpoPtr->GetUbseMemShareBorrowReq();
            BorrowFailedAdvice(
                {MemFault::BORROW_REQ_SEND_FAILED, req.name, MemType::SHM, req.size, "", "", req.requestNodeId});
        }
        UBSE_LOG_ERROR << "failed to send request, " << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return ret;
    }
    UBSE_LOG_INFO << "shm create dispatcher send success, requestId=" << context.requestId;
    return UBSE_OK;
}

uint32_t UbseMemControllerDispatcher::MemShmCreateDispatcherWithAffinity(const UbseIpcMessage& buffer,
                                                                         const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "shm create with affinity dispatcher, requestId=" << context.requestId;
    // 获取主节点以及当前节点
    std::string masterNodeId{};
    std::string localNodeId{};
    auto ret = GetInstance().GetMasterAndLocalNodeId(masterNodeId, localNodeId);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to get master and local node id, "
                       << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return UBSE_ERR_DAEMON_UNREACHABLE;
    }

    // buffer 转结构
    UbseMemShareBorrowReqSimpoPtr reqSimpoPtr{};
    ret = GetInstance().BufferToShmBorrowReq(buffer, reqSimpoPtr, localNodeId, context, true);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to convert buffer, " << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return ret;
    }

    // 开启指定CPU平面进行创建
    auto req = reqSimpoPtr->GetUbseMemShareBorrowReq();
    req.withAffinity.enableCreateWithAffinity = true;
    req.withAffinity.createReqNodeId = localNodeId;
    if (IsHighSafety()) {
        if (const auto res =
                UbseMemSignVerifier::Sign("share", req.trustRingData.reqSignedData, req.trustRingData.trustRingId);
            res != UBSE_OK) {
            UBSE_LOG_ERROR << "Sign for request failed, " << FormatRetCode(res);
            return res;
        }
    }
    reqSimpoPtr->SetUbseMemShareBorrowReq(req);
    ret = SendToMasterIfNotMaster(masterNodeId, reqSimpoPtr, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW),
                                  static_cast<uint16_t>(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW));
    if (ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::BORROW_REQ_SEND_FAILED, req.name, MemType::SHM, 0, "", "", req.requestNodeId});
        UBSE_LOG_ERROR << "failed to send request, " << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return ret;
    }
    UBSE_LOG_INFO << "shm create with affinity dispatcher send success, requestId=" << context.requestId;
    return UBSE_OK;
}

uint32_t UbseMemControllerDispatcher::MemShmCreateDispatcherWithLender(const UbseIpcMessage& buffer,
                                                                       const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "shm create with lender dispatcher, requestId=" << context.requestId;
    // 获取主节点以及当前节点
    std::string masterNodeId{};
    std::string localNodeId{};
    auto ret = GetInstance().GetMasterAndLocalNodeId(masterNodeId, localNodeId);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to get master and local node id, "
                       << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return UBSE_ERR_DAEMON_UNREACHABLE;
    }

    // buffer 转结构
    UbseMemShareBorrowReq req{};
    uint64_t flag;
    ret = UbseMemShmCreateWithLenderReqUnpack(buffer, req, flag);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "UbseMemShmCreateWithLenderReqUnpack unpack failed, " << FormatRetCode(ret);
        return ret;
    }
    fillShmBorrowReqFlag(req, flag);
    req.requestNodeId = localNodeId;
    SetBaseReqInfo(req, context);

    UbseMemShareBorrowReqSimpoPtr reqSimpoPtr = new (std::nothrow) UbseMemShareBorrowReqSimpo();
    if (reqSimpoPtr == nullptr) {
        UBSE_LOG_ERROR << "reqSimpoPtr is nullptr";
        return UBSE_ERROR_NULLPTR;
    }
    reqSimpoPtr->SetUbseMemShareBorrowReq(req);
    if (IsHighSafety()) {
        if (const auto res =
                UbseMemSignVerifier::Sign("share", req.trustRingData.reqSignedData, req.trustRingData.trustRingId);
            res != UBSE_OK) {
            UBSE_LOG_ERROR << "Sign for request failed, " << FormatRetCode(res);
            return res;
        }
        reqSimpoPtr->SetUbseMemShareBorrowReq(req);
    }
    ret = SendToMasterIfNotMaster(masterNodeId, reqSimpoPtr, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW),
                                  static_cast<uint16_t>(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW));
    if (ret != UBSE_OK) {
        if (reqSimpoPtr != nullptr) {
            BorrowFailedAdvice(
                {MemFault::BORROW_REQ_SEND_FAILED, req.name, MemType::SHM, req.size, "", "", req.requestNodeId});
        }
        UBSE_LOG_ERROR << "failed to send request, " << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return ret;
    }
    UBSE_LOG_INFO << "shm create with lender dispatcher send success, requestId=" << context.requestId;
    return UBSE_OK;
}

uint32_t UbseMemControllerDispatcher::MemShmAttachDispatcher(const UbseIpcMessage& buffer,
                                                             const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "shm attach dispatcher, requestId=" << context.requestId;
    UbseMemControllerDispatcher dispatcher = UbseMemControllerDispatcher::GetInstance();

    // 获取主节点以及当前节点
    std::string masterNodeId{};
    std::string localNodeId{};
    auto ret = dispatcher.GetMasterAndLocalNodeId(masterNodeId, localNodeId);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to get master and local node id, "
                       << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return UBSE_ERR_DAEMON_UNREACHABLE;
    }
    // buffer 转结构
    UbseMemShareAttachReqSimpoPtr reqSimpoPtr{};
    ret = dispatcher.BufferToShmAttachReq(buffer, reqSimpoPtr, localNodeId, context);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to convert buffer, " << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return ret;
    }

    ret = SendToMasterIfNotMaster(masterNodeId, reqSimpoPtr, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW),
                                  static_cast<uint16_t>(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_ATTACH));
    if (ret != UBSE_OK) {
        if (reqSimpoPtr != nullptr) {
            auto req = reqSimpoPtr->GetUbseMemShareAttachReq();
            BorrowFailedAdvice(
                {MemFault::BORROW_REQ_SEND_FAILED, req.name, MemType::SHM, req.size, "", "", req.requestNodeId});
        }
        UBSE_LOG_ERROR << "failed to send request, " << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return ret;
    }
    UBSE_LOG_INFO << "shm attach dispatcher send success, requestId=" << context.requestId;
    return UBSE_OK;
}

uint32_t UbseMemControllerDispatcher::MemShmMemFaultGet(const UbseIpcMessage& buffer, const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "shm mem status get dispatcher, requestId=" << context.requestId;

    const auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    UbseIpcMessage message{};
    // buffer 转结构
    std::string name{};
    auto ret = GetInstance().BufferToShmStatusGetReq(buffer, name);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to convert buffer, " << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return apiServer->SendResponse(ret, context.requestId, message);
    }
    // 同步查询
    def::UbseMemShmMemStatusDesc shmStatusDesc{};
    ret = UbseMemShmStatusGet(name, shmStatusDesc);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to get shm mem status, " << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return apiServer->SendResponse(ret, context.requestId, message);
    }
    // 包装响应
    ret = UbseMemShmMemFaultGetResponsePack(shmStatusDesc, message);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to pack res, " << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return apiServer->SendResponse(ret, context.requestId, message);
    }
    ret = apiServer->SendResponse(ret, context.requestId, message);
    delete[] message.buffer;
    message.buffer = nullptr;
    return ret;
}

uint32_t UbseMemControllerDispatcher::MemShmGetDispatcher(const UbseIpcMessage& buffer,
                                                          const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "shm get dispatcher, requestId=" << context.requestId;
    const auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    UbseIpcMessage message{};
    // buffer 转结构
    std::string name{};
    auto ret = GetInstance().BufferToShmGetReq(buffer, name);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to convert buffer, " << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return apiServer->SendResponse(ret, context.requestId, message);
    }
    // 同步查询
    auto udsInfo = GenUdsInfo(context);
    def::UbseMemShmDesc shmDesc{};
    UBSE_LOG_INFO << "start to get shm, name=" << name << ", requestId=" << context.requestId;
    ret = UbseMemShmGet(name, shmDesc, &udsInfo);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to get shm, " << FormatRetCode(ret) << ", name=" << name
                       << ", requestId=" << context.requestId;
        return apiServer->SendResponse(ret, context.requestId, message);
    }
    // 包装响应
    ret = UbseMemShmGetResponsePack(shmDesc, message);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to pack res, " << FormatRetCode(ret) << ", name=" << name
                       << ", requestId=" << context.requestId;
    }
    ret = apiServer->SendResponse(ret, context.requestId, message);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to send response, requestId=" << context.requestId;
    }
    delete[] message.buffer;
    message.buffer = nullptr;
    return ret;
}

uint32_t UbseMemControllerDispatcher::MemShmListDispatcher(const UbseIpcMessage& buffer,
                                                           const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "shm list dispatcher, requestId=" << context.requestId;
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    UbseIpcMessage message{};
    // 获取主节点以及当前节点
    std::string masterNodeId{};
    std::string localNodeId{};
    auto ret = GetInstance().GetMasterAndLocalNodeId(masterNodeId, localNodeId);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to get master and local node id, "
                       << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return apiServer->SendResponse(ret, context.requestId, message);
    }
    // 同步查询
    def::UbseMemDebtQueryRequest debtQueryRequest{};
    debtQueryRequest.udsInfo = GenUdsInfo(context);
    std::vector<def::UbseMemShmDesc> shmDescs{};
    ret = UbseMemShmList(debtQueryRequest, shmDescs);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "shm list get failed. " << FormatRetCode(ret);
        return apiServer->SendResponse(ret, context.requestId, message);
    }
    ret = UbseMemShmListResponsePack(shmDescs, message);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "pack list response failed. " << FormatRetCode(ret);
        return ret;
    }
    UBSE_LOG_INFO << "shm list dispatcher end, requestId=" << context.requestId;
    ret = apiServer->SendResponse(ret, context.requestId, message);
    delete[] message.buffer;
    message.buffer = nullptr;
    return ret;
}

uint32_t UbseMemControllerDispatcher::MemShmListWithPrefixDispatcher(const UbseIpcMessage& buffer,
                                                                     const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "shm list dispatcher, requestId=" << context.requestId;
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    UbseIpcMessage message{};
    // 获取主节点以及当前节点
    std::string masterNodeId{};
    std::string localNodeId{};
    auto ret = GetInstance().GetMasterAndLocalNodeId(masterNodeId, localNodeId);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to get master and local node id, "
                       << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return ret;
    }
    // buffer 转结构
    def::UbseMemDebtQueryRequest debtQueryRequest{};
    ret = BufferToShmGetReq(buffer, debtQueryRequest.name);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to convert buffer, " << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return apiServer->SendResponse(ret, context.requestId, message);
    }
    // 同步查询
    debtQueryRequest.udsInfo = GenUdsInfo(context);
    std::vector<def::UbseMemShmDesc> shmDescs{};
    ret = UbseMemShmList(debtQueryRequest, shmDescs);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "shm list get failed. " << FormatRetCode(ret);
        return ret;
    }
    ret = UbseMemShmListResponsePack(shmDescs, message);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "pack list response failed. " << FormatRetCode(ret);
        return ret;
    }
    UBSE_LOG_INFO << "shm list dispatcher end, requestId=" << context.requestId;
    ret = apiServer->SendResponse(ret, context.requestId, message);
    delete[] message.buffer;
    message.buffer = nullptr;
    return ret;
}

uint32_t UbseMemControllerDispatcher::UbseMemShmGetMemIdByImportDispatch(const UbseIpcMessage& buffer,
                                                                         const UbseRequestContext& context)
{
    return UbseMemGetMemIdByImportDispatch(buffer, context, static_cast<uint32_t>(UbseMemBorrowType::SHM_BORROW));
}

uint32_t UbseMemControllerDispatcher::MemShmDetachDispatcher(const UbseIpcMessage& buffer,
                                                             const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "shm detach dispatcher, requestId=" << context.requestId << ", uid=" << context.clientInfo.uid
                  << ", gid=" << context.clientInfo.gid;
    UbseMemControllerDispatcher dispatcher = GetInstance();
    UbseRoleInfo currentRoleInfo{};
    if (auto ret = UbseGetCurrentNodeInfo(currentRoleInfo); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get current node info, " << FormatRetCode(ret);
        return ret;
    }
    UbseMemShareDetachReqSimpoPtr reqSimpoPtr{};
    auto ret = dispatcher.BufferToShmDetachReq(buffer, reqSimpoPtr, currentRoleInfo.nodeId, context);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to convert buffer, ret: " << FormatRetCode(ret) + "; requestId: "
                       << context.requestId;
        return UBSE_ERROR;
    }
    auto& ubseContext = ubse::context::UbseContext::GetInstance();
    auto electionModule = ubseContext.GetModule<ubse::election::UbseElectionModule>();
    if (electionModule == nullptr) {
        UBSE_LOG_ERROR << "[ELECTION] Getting the election module failed.";
        return UBSE_ERROR_NULLPTR;
    }
    Node master;
    ret = electionModule->GetLocalMasterNode(master);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "GetLocalMasterNode failed, " << FormatRetCode(ret);
        return ret;
    }
    ret = SendToMasterIfNotMaster(master.id, reqSimpoPtr, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW),
                                  static_cast<uint16_t>(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_DETACH));

    if (ret != UBSE_OK) {
        if (reqSimpoPtr != nullptr) {
            auto req = reqSimpoPtr->GetUbseMemShareDetachReq();
            BorrowFailedAdvice(
                {MemFault::RETURN_REQ_SEND_FAILED, req.name, MemType::SHM, 0, "", "", req.requestNodeId});
        }
        UBSE_LOG_ERROR << "failed to send request, " << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return UBSE_ERROR;
    }
    return UBSE_OK;
}
uint32_t UbseMemControllerDispatcher::MemShmReturnDispatcher(const UbseIpcMessage& buffer,
                                                             const UbseRequestContext& context)
{
    // 获取主节点以及当前节点
    UBSE_LOG_INFO << "shm delete dispatcher, requestId=" << context.requestId << ", uid=" << context.clientInfo.uid
                  << ", gid=" << context.clientInfo.gid;
    std::string masterNodeId;
    std::string localNodeId;
    if (auto ret = GetInstance().GetMasterAndLocalNodeId(masterNodeId, localNodeId); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to get master and local node id, "
                       << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return ret;
    }
    // buffer 转结构
    UbseMemReturnReqSimpoPtr reqSimpoPtr{};
    auto ret = GetInstance().BufferToShmReturnReq(buffer, reqSimpoPtr, localNodeId, context);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to convert buffer, " << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return ret;
    }
    UBSE_LOG_INFO << "return request name=" << reqSimpoPtr.Get()->GetUbseMemReturnReq().name;
    ret = SendToMasterIfNotMaster(masterNodeId, reqSimpoPtr, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP),
                                  static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_SHARE_RETURN));

    if (ret != UBSE_OK) {
        if (reqSimpoPtr != nullptr) {
            auto req = reqSimpoPtr.Get()->GetUbseMemReturnReq();
            BorrowFailedAdvice(
                {MemFault::RETURN_REQ_SEND_FAILED, req.name, MemType::SHM, 0, "", "", req.requestNodeId});
        }
        UBSE_LOG_ERROR << "failed to send request, " << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return ret;
    }
    return UBSE_OK;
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
