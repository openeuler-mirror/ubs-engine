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

#include "../ubse_mem_controller_dispatcher.h"

#include <limits>
#include <string>
#include <vector>

#include "ubse_com_op_code.h"
#include "ubse_context.h"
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
#include "ubse_node_controller.h"
#include "ubse_smbios.h"
#include "ubse_str_util.h"
#include "api/ubse_mem_controller_api_common.h"
#include "message/ubse_mem_simpo_types.h"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");
using namespace ubse::log;
using namespace ubse::adapter_plugins::mmi;
using namespace message;
using namespace ::api::server;
using namespace ubse::nodeController;
using namespace ubse::com;
using namespace ubse::utils;
using namespace ubse::mem::util;

UbseResult UbseMemControllerDispatcher::RegisterNumaSdkDispatcherCreate()
{
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    auto ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                             static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_NUMA_CREATE),
                                             UbseMemNumaCreateHandler, MEM_NUMA_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of UbseMemNumaCreateHandler IPC-API failed, " << FormatRetCode(ret);
        return ret;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_NUMA_WITH_LEND_INFO),
                                        UbseMemNumaCreateWithLender, MEM_NUMA_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of UbseMemNumaCreateWithLender IPC-API failed, " << FormatRetCode(ret);
        return ret;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_NUMA_CREATE_WITH_CANDIDATE),
                                        UbseMemNumaBorrowWithCandidate, MEM_NUMA_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of UbseMemNumaBorrowWithCandidate IPC-API failed, " << FormatRetCode(ret);
        return ret;
    }
    return UBSE_OK;
}

UbseResult UbseMemControllerDispatcher::RegisterNumaSdkDispatcherDelete()
{
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    auto ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                             static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_NUMA_DELETE),
                                             UbseMemNumaDelete, MEM_NUMA_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of UbseMemNumaDelete IPC-API failed, " << FormatRetCode(ret);
        return ret;
    }
    return UBSE_OK;
}

UbseResult UbseMemControllerDispatcher::RegisterNumaSdkDispatcherQuery()
{
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<::api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    auto ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                             static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_NUMA_GET),
                                             UbseMemNumaGetDispatch, MEM_NUMA_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of UbseMemNumaGetDispatch IPC-API failed, " << FormatRetCode(ret);
        return ret;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_NUMA_LIST),
                                        UbseMemNumaListDispatch, MEM_NUMA_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of UbseMemNumaListDispatch IPC-API failed, " << FormatRetCode(ret);
        return ret;
    }
    ret = apiServer->RegisterIpcHandler(static_cast<uint16_t>(UbseModuleCode::UBSE_MEM),
                                        static_cast<uint16_t>(UbseMemOpCode::UBSE_MEM_NUMA_GET_MEM_ID_BY_IMPORT),
                                        UbseMemNumaGetMemIdByImportDispatch, MEM_NUMA_PERMISSION);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Registration of UbseMemNumaGetMemIdByImportDispatch IPC-API failed, " << FormatRetCode(ret);
        return ret;
    }
    return UBSE_OK;
}

UbseResult UbseMemControllerDispatcher::RegisterNumaSdkDispatcher()
{
    auto ret = RegisterNumaSdkDispatcherCreate();
    if (ret != UBSE_OK) {
        return ret;
    }
    ret = RegisterNumaSdkDispatcherDelete();
    if (ret != UBSE_OK) {
        return ret;
    }
    ret = RegisterNumaSdkDispatcherQuery();
    if (ret != UBSE_OK) {
        return ret;
    }
    return UBSE_OK;
}

uint32_t GetNodeInfo(const std::string& nodeId, ubse::nodeController::UbseNodeInfo& node)
{
    UBSE_LOG_INFO << "Node id=" << nodeId;
    auto nodeInfos = UbseNodeController::GetInstance().GetAllNodes();
    for (const auto& nodeInfo : nodeInfos) {
        if (nodeInfo.second.nodeId == nodeId) {
            node = nodeInfo.second;
            break;
        }
    }
    if (node.nodeId.empty()) {
        UBSE_LOG_ERROR << "Failed to find node info , node=" << nodeId;
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

uint32_t GetSrcSocketId(UbseMemNumaBorrowReq& req)
{
    if (req.linkInfo.lenderPort == INVALID_PORT_ID) {
        return UBSE_OK;
    }
    UBSE_LOG_INFO << "lenderNode=" << req.linkInfo.lenderNode << ", lenderSocketId=" << req.linkInfo.lenderSocketId
                  << ", lenderPortId=" << req.linkInfo.lenderPort;
    const auto exportNodeId = req.linkInfo.lenderNode;
    const auto exportSocketId = req.linkInfo.lenderSocketId;
    const auto exportPort = req.linkInfo.lenderPort;
    if (exportNodeId.empty() || exportSocketId < 0 || exportPort < 0) {
        UBSE_LOG_ERROR << "Invalid lender link, lenderNode=" << exportNodeId << ", socketId=" << exportSocketId
                       << ", portId=" << exportPort;
        return UBSE_ERROR;
    }
    const auto importNodeId = req.importNodeId;
    ubse::nodeController::UbseNodeInfo exportNodeInfo{};
    if (GetNodeInfo(exportNodeId, exportNodeInfo)) {
        return UBSE_ERROR;
    }
    UbseCpuLocation importLocation{};
    for (const auto& [cpuLocation, cpuInfo] : exportNodeInfo.cpuInfos) {
        if (cpuInfo.socketId == static_cast<uint32_t>(exportSocketId)) {
            UBSE_LOG_INFO << "Success to find export cpu info, export chip Id=" << cpuLocation.chipId;
            const auto it = cpuInfo.portInfos.find(std::to_string(exportPort));
            if (it == cpuInfo.portInfos.end() || it->second.portStatus == PortStatus::DOWN) {
                UBSE_LOG_ERROR << "The link is not exist. lenderSocketId=" << req.linkInfo.lenderSocketId
                               << ", lenderPortId=" << req.linkInfo.lenderPort;
                return UBSE_ERROR;
            }
            auto ret = ubse::utils::ConvertStrToUint32(it->second.remoteChipId, importLocation.chipId);
            if (ret != UBSE_OK) {
                UBSE_LOG_ERROR << "Failed to convert, remoteChipId=" << it->second.remoteChipId;
                return ret;
            }
            importLocation.nodeId = it->second.remoteSlotId;
            break;
        }
    }
    if (importLocation.nodeId != importNodeId) {
        UBSE_LOG_ERROR << "Failed to find import location.";
        return UBSE_ERROR;
    }
    ubse::nodeController::UbseNodeInfo importNodeInfo{};
    if (GetNodeInfo(importNodeId, importNodeInfo) != UBSE_OK) {
        return UBSE_ERROR;
    }
    const auto iter = importNodeInfo.cpuInfos.find(importLocation);
    if (iter == importNodeInfo.cpuInfos.end()) {
        UBSE_LOG_ERROR << "The link is not exist.";
        return UBSE_ERROR;
    }
    if (iter->second.socketId > static_cast<uint32_t>(std::numeric_limits<int>::max())) {
        UBSE_LOG_ERROR << "Invalid import socketId=" << iter->second.socketId;
        return UBSE_ERROR;
    }
    req.srcSocket = static_cast<int>(iter->second.socketId);
    return UBSE_OK;
}

uint32_t GetSrcNuma(UbseMemNumaBorrowReq& req)
{
    if (req.linkInfo.lenderPort == INVALID_PORT_ID) {
        return UBSE_OK;
    }
    auto importNodeId = req.importNodeId;
    auto srcSocket = req.srcSocket;
    auto nodeInfo = UbseNodeController::GetInstance().GetNodeById(importNodeId);
    if (nodeInfo.nodeId.empty()) {
        UBSE_LOG_ERROR << "Failed to find node info, nodeId=" << importNodeId;
        return UBSE_ERROR;
    }
    UBSE_LOG_INFO << "Src socket=" << srcSocket << ", import node id=" << importNodeId;
    for (const auto& numaInfo : nodeInfo.numaInfos) {
        if (numaInfo.second.socketId == static_cast<uint32_t>(srcSocket)) {
            req.srcNuma = numaInfo.first.numaId;
            UBSE_LOG_INFO << "Src numa=" << req.srcNuma;
            return UBSE_OK;
        }
    }
    UBSE_LOG_ERROR << "Failed to find correct numa.";
    return UBSE_ERROR;
}

uint32_t MemNumaBorrowRpc(const std::string& masterNodeId, const UbseMemNumaBorrowReq& req)
{
    UbseMemNumaBorrowReqSimpoPtr ubseRequestPtr = new (std::nothrow) UbseMemNumaBorrowReqSimpo();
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
    SendParam sendParam{masterNodeId, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW),
                        static_cast<uint16_t>(UbseMemBorrowCallbackOpCode::UBSE_MEM_NUMA_BORROW)};

    auto comModule = ubse::context::UbseContext::GetInstance().GetModule<ubse::com::UbseComModule>();
    if (comModule == nullptr) {
        UBSE_LOG_ERROR << "Getting ComModule failed.";
        return UBSE_ERROR_NULLPTR;
    }
    const auto ret = comModule->RpcSend(sendParam, ubseRequestPtr, ubseResponsePtr);
    if (ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::BORROW_REQ_SEND_FAILED, req.name, MemType::NUMA, req.size, "", req.importNodeId,
                            req.requestNodeId});
        UBSE_LOG_ERROR << "Failed to Send to numa borrow req to master, " << FormatRetCode(ret);
        return ret;
    }
    UBSE_LOG_INFO << "Success to Send to numa borrow req to master, requestId=" << req.requestId;
    return ret;
}

uint32_t UbseMemControllerDispatcher::UbseMemNumaBorrowRpc(UbseMemNumaBorrowReq& req, const UbseRequestContext& context)
{
    if (adapter_plugins::smbios::UbseSmbios::GetInstance().IsClosType()) {
        UBSE_LOG_ERROR << "NUMA borrow not supported in clos mode, requestId=" << context.requestId;
        return UBSE_ERR_NOT_SUPPORTED;
    }
    std::string masterNodeId{};
    std::string localNodeId{};
    UbseMemControllerDispatcher dispatcher = UbseMemControllerDispatcher::GetInstance();
    auto ret = dispatcher.GetMasterAndLocalNodeId(masterNodeId, localNodeId);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to get master and local node id, "
                       << FormatRetCode(ret) + ", requestId=" << context.requestId;
        BorrowFailedAdvice(
            {MemFault::BORROW_FAULT_INTERNAL, req.name, MemType::NUMA, req.size, "", localNodeId, localNodeId});
        return UBSE_ERROR;
    }
    req.importNodeId = localNodeId;
    req.requestNodeId = localNodeId;
    SetBaseReqInfo(req, context);
    ret = SetDefaultMemBorrowPrivData(req.ubseMemPrivData);
    if (ret != UBSE_OK) {
        auto fault = ret == UBSE_ERR_NOT_SUPPORTED ? MemFault::BORROW_CHIP_NOT_SUPPORTED :
                                                     MemFault::BORROW_FAULT_INTERNAL;
        BorrowFailedAdvice({fault, req.name, MemType::NUMA, req.size, "", req.importNodeId, req.requestNodeId});
        return ret;
    }
    if (GetSrcSocketId(req) != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get src socket for borrow via specifying link.";
        BorrowFailedAdvice({MemFault::BORROW_CHECK_FAILED, req.name, MemType::NUMA, req.size, "", req.importNodeId,
                            req.requestNodeId});
        return UBSE_ERR_LINK_NOT_EXIST;
    }
    if (GetSrcNuma(req) != UBSE_OK) {
        BorrowFailedAdvice({MemFault::BORROW_FAULT_INTERNAL, req.name, MemType::NUMA, req.size, "", req.importNodeId,
                            req.requestNodeId});
        return UBSE_ERR_FIND_SRC_NUMA;
    }
    if (IsHighSafety()) {
        if (const auto res =
                UbseMemSignVerifier::Sign("numa", req.trustRingData.reqSignedData, req.trustRingData.trustRingId);
            res != UBSE_OK) {
            UBSE_LOG_ERROR << "Sign for request failed, " << FormatRetCode(res);
            return res;
        }
    }

    return MemNumaBorrowRpc(masterNodeId, req);
}
UbseResult UbseMemControllerDispatcher::UbseMemNumaCreateHandler(const UbseIpcMessage& buffer,
                                                                 const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "UbseMemNumaCreate, requestId=" << context.requestId;
    // buffer 转结构
    UbseMemNumaBorrowReq req{};
    auto ret = UbseMemNumaCreateReqUnpack(buffer, req);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "UbseMemNumaBorrowReq unpack failed, " << FormatRetCode(ret);
        return ret;
    }
    return UbseMemNumaBorrowRpc(req, context);
}

UbseResult UbseMemControllerDispatcher::UbseMemNumaCreateWithLender(const UbseIpcMessage& buffer,
                                                                    const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "UbseMemNumaCreateWithLender, requestId=" << context.requestId;
    // buffer 转结构
    UbseMemNumaBorrowReq req{};
    auto ret = UbseMemNumaCreateLenderReqUnpack(buffer, req);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "UbseMemNumaBorrowReq unpack failed, " << FormatRetCode(ret);
        return ret;
    }
    return UbseMemNumaBorrowRpc(req, context);
}

uint32_t UbseMemControllerDispatcher::UbseMemNumaBorrowWithCandidate(const UbseIpcMessage& buffer,
                                                                     const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "UbseMemNumaBorrowWithCandidate, requestId=" << context.requestId;
    // buffer 转结构
    UbseMemNumaBorrowReq req{};
    auto ret = UbseMemNumaCreateWithCandidateReqUnpack(buffer, req);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "UbseMemNumaBorrowReq unpack failed, " << FormatRetCode(ret);
        return ret;
    }
    return UbseMemNumaBorrowRpc(req, context);
}

UbseResult UbseMemControllerDispatcher::UbseMemNumaDelete(const UbseIpcMessage& buffer,
                                                          const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "UbseMemNumaDelete, requestId=" << context.requestId;
    if (adapter_plugins::smbios::UbseSmbios::GetInstance().IsClosType()) {
        UBSE_LOG_ERROR << "NUMA delete not supported in clos mode, requestId=" << context.requestId;
        return UBSE_ERR_NOT_SUPPORTED;
    }
    // 获取主节点以及当前节点
    std::string masterNodeId{};
    std::string localNodeId{};
    UbseMemControllerDispatcher dispatcher = UbseMemControllerDispatcher::GetInstance();
    auto ret = dispatcher.GetMasterAndLocalNodeId(masterNodeId, localNodeId);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "failed to get master and local node id, "
                       << FormatRetCode(ret) + ", requestId=" << context.requestId;
        return UBSE_ERROR;
    }
    // buffer 转结构
    UbseMemReturnReq req{};
    UbseMemNumaDeleteUnpack(buffer, req);
    req.requestNodeId = localNodeId;
    req.importNodeId = localNodeId;
    SetBaseReqInfo(req, context);
    UbseMemReturnReqSimpoPtr ubseRequestPtr = new (std::nothrow) UbseMemReturnReqSimpo();
    if (ubseRequestPtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr";
        return UBSE_ERROR_NULLPTR;
    }
    ubseRequestPtr->SetUbseMemReturnReq(req);
    // 本机为主时，COM 在 IPC 线程同步回环到 handler，再异步路由。
    UbseBaseMessagePtr ubseResponsePtr = new (std::nothrow) UbseMemCallbackMessage();
    if (ubseResponsePtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr";
        return UBSE_ERROR_NULLPTR;
    }
    SendParam sendParam{masterNodeId, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP),
                        static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_NUMA_RETURN)};

    auto comModule = ubse::context::UbseContext::GetInstance().GetModule<ubse::com::UbseComModule>();
    if (comModule == nullptr) {
        UBSE_LOG_ERROR << "Getting ComModule failed.";
        return UBSE_ERROR_NULLPTR;
    }
    ret = comModule->RpcSend(sendParam, ubseRequestPtr, ubseResponsePtr);
    if (ret != UBSE_OK) {
        BorrowFailedAdvice({MemFault::RETURN_REQ_SEND_FAILED, req.name, MemType::NUMA, 0, "", "", req.requestNodeId});
        UBSE_LOG_ERROR << "Failed to Send to numa return req to master, " << FormatRetCode(ret);
        return ret;
    }
    UBSE_LOG_INFO << "Success to Send to numa return req to master";
    return ret;
}

UbseResult UbseMemControllerDispatcher::UbseMemNumaGetDispatch(const UbseIpcMessage& buffer,
                                                               const UbseRequestContext& context)
{
    std::string name{};
    auto ret = UbseMemNameUnpack(buffer, name);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "UbseStringUnpack, " << FormatRetCode(ret);
        return ret;
    }
    UbseUdsInfo udsInfo = GenUdsInfo(context);
    UbseIpcMessage resp{};
    ubse::mem::def::UbseMemNumaDesc memNumaDesc{};
    ret = ubse::mem::controller::UbseMemNumaGet(name, memNumaDesc, &udsInfo);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "UbseMemNumaGet, " << FormatRetCode(ret);
        return ret;
    }
    // 打包
    ret = UbseMemNumaDescPack(memNumaDesc, resp);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "UbseMemNumaDescPack, " << FormatRetCode(ret);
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

UbseResult UbseMemControllerDispatcher::UbseMemNumaListDispatch(const UbseIpcMessage& buffer,
                                                                const UbseRequestContext& context)
{
    UbseUdsInfo udsInfo = GenUdsInfo(context);
    std::vector<ubse::mem::def::UbseMemNumaDesc> cMemNumaDescList{};
    uint32_t ret = ubse::mem::controller::UbseMemNumaList(udsInfo, cMemNumaDescList);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "UbseMemNumaList, " << FormatRetCode(ret);
        return ret;
    }
    UbseIpcMessage resp{};
    // 打包
    ret = UbseMemNumaDescListPack(cMemNumaDescList, resp);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "UbseMemNumaDescListPack, " << FormatRetCode(ret);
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
    return UBSE_OK;
}

def::UbseMemNumaDesc ConvertOperationRespToNumaDesc(const UbseMemOperationResp& resp)
{
    def::UbseMemNumaDesc numaDesc{};
    numaDesc.name = resp.name;
    uint64_t size;
    auto ret = ConvertStrToUint64(resp.realSize, size);
    if (ret == UBSE_OK) {
        numaDesc.size = size;
    }
    uint32_t importSlotId;
    ret = ConvertStrToUint32(resp.requestNodeId, importSlotId);
    if (ret == UBSE_OK) {
        numaDesc.importNode.slotId = importSlotId;
    }
    numaDesc.numaId = resp.remoteNumaId;
    return numaDesc;
}

uint32_t UbseMemControllerDispatcher::UbseMemNumaGetMemIdByImportDispatch(const UbseIpcMessage& buffer,
                                                                          const UbseRequestContext& context)
{
    return UbseMemGetMemIdByImportDispatch(buffer, context, static_cast<uint32_t>(UbseMemBorrowType::NUMA_BORROW));
}

UbseResult UbseMemControllerDispatcher::UbseMemNumaBorrowRespHandler(const UbseMemOperationResp& resp)
{
    UBSE_LOG_INFO << "Numa Borrow Resp, name=" << resp.name << ", requestId=" << resp.requestId;
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<UbseApiServerModule>();
    if (apiServer == nullptr) {
        UBSE_LOG_ERROR << "Failed to get api server";
        return UBSE_ERROR_NULLPTR;
    }
    UbseIpcMessage message{nullptr, 0};
    // 取requestId, 发给ApiServer
    const auto requestId = resp.requestId;
    // 结构转换
    uint32_t status = resp.errorCode;
    if (status != UBSE_OK) {
        return apiServer->SendResponse(status, requestId, message);
    }
    auto numaDesc = def::UbseMemNumaDesc();
    auto ret = UbseMemNumaGet(resp.name, numaDesc, nullptr);
    if (ret != UBSE_OK) {
        // 获取借用信息失败, 使用UbseMemOperationResp构建返回信息
        UBSE_LOG_ERROR << "Failed to get numa desc, " << FormatRetCode(ret);
        numaDesc = ConvertOperationRespToNumaDesc(resp);
    }
    // 使用借用信息构建返回信息
    auto packRet = UbseMemNumaDescPack(numaDesc, message);
    if (packRet != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to pack UbseMemNumaDesc, " << FormatRetCode(ret);
        status = UBSE_ERROR_SERIALIZE_FAILED;
    }
    ret = apiServer->SendResponse(status, requestId, message);
    delete[] message.buffer;
    message.buffer = nullptr;
    return ret;
}

UbseResult UbseMemControllerDispatcher::UbseMemNumaReturnRespHandler(const UbseMemOperationResp& resp)
{
    UBSE_LOG_INFO << "Numa Return Resp, name=" << resp.name << ", requestId=" << resp.requestId;
    auto apiServer = ubse::context::UbseContext::GetInstance().GetModule<UbseApiServerModule>();
    if (apiServer == nullptr) {
        UBSE_LOG_ERROR << "Failed to get api server";
        return UBSE_ERROR_NULLPTR;
    }
    UbseIpcMessage message{};
    // 取requestId， 发给ApiServer
    auto requestId = resp.requestId;
    message.buffer = nullptr;
    message.length = 0;
    auto ret = apiServer->SendResponse(resp.errorCode, requestId, message);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to send response, response errorcode=" << resp.errorCode
                       << ", requestId=" << requestId;
    }
    return ret;
}

} // namespace ubse::mem::controller
