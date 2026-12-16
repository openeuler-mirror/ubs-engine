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

#include "ubse_ipc_server.h"

#include <algorithm>

#include "ubse_conf_module.h"
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_ipc_common.h"
#include "ubse_logger.h"
#include "ubse_logger_audit.h"
#include "ubse_os_util.h"
#include "ubse_vsock_server.h"

namespace ubse::ipc {
UBSE_DEFINE_THIS_MODULE("ubse");

static bool IsVsockEnabled()
{
    auto ubseConfModule = ubse::context::UbseContext::GetInstance().GetModule<ubse::config::UbseConfModule>();
    if (ubseConfModule == nullptr) {
        return false;
    }
    uint32_t cid = 0;
    uint32_t port = 0;
    auto retCid = ubseConfModule->GetConf<uint32_t>("ubse.proxy", "proxy.server.cid", cid);
    auto retPort = ubseConfModule->GetConf<uint32_t>("ubse.proxy", "proxy.server.port", port);
    return (retCid == UBSE_OK && retPort == UBSE_OK && cid > 0 && port > 0);
}

// 审计标记由客户端在clientRequestId中自行置位，只有可信调用方(root或ubse服务账号)才采信；
// 其他进程即使置位也逐条记录，避免任意本地进程静默关闭审计
static bool IsTrustedAuditClient(uid_t uid)
{
    static const uid_t ubseServiceUid = []() {
        uid_t serviceUid = 0;
        if (ubse::utils::UbseOsUtil::GetUidByName("ubse", serviceUid) != UBSE_OK) {
            return static_cast<uid_t>(-1);
        }
        return serviceUid;
    }();
    return uid == 0 || uid == ubseServiceUid;
}

// 分发层暂存的请求级审计上下文上限: 防止始终不回包的请求无限累积
constexpr size_t MAX_STASHED_AUDIT_CONTEXTS = 4096;

// 请求级审计上下文: 分发时暂存, 响应实际发出时按响应状态码落审计
// handler返回值不代表最终结果(异步接口或handler内部直接回错误响应时handlerRet仍可能为UBSE_OK),
// 因此成败以响应statusCode为准; CLI/SDK入口层已审计的可信请求不暂存, 避免重复记录
void UbseIpcServer::StashAuditContext(const UbseRequestMessage& request, const UbseRequestContext& context)
{
    if (request.header.moduleCode == UBSE_AUDIT) {
        // 审计上报接口自身不产生审计日志，否则会递归放大
        return;
    }
    if ((request.header.clientRequestId & UBSE_IPC_CLIENT_AUDITED_FLAG) != 0 &&
        IsTrustedAuditClient(context.clientInfo.uid)) {
        // 可信客户端入口层(CLI命令/SDK接口)已记录审计，分发层不再重复记录
        return;
    }
    std::lock_guard<std::mutex> lock(auditMutex_);
    if (auditContextOrder_.size() >= MAX_STASHED_AUDIT_CONTEXTS) {
        auditContextMap_.erase(auditContextOrder_.front());
        auditContextOrder_.pop_front();
    }
    auditContextOrder_.push_back(context.requestId);
    auditContextMap_[context.requestId] = IpcAuditContext{request.header.moduleCode, request.header.opCode,
                                                          context.requestId,         context.clientInfo.uid,
                                                          context.clientInfo.pid,    request.header.bodyLen};
}

// 按实际响应状态码落一条请求级审计: 同步回包、异步回包、handler失败框架回错误响应均汇聚到此
void UbseIpcServer::AuditResponse(uint64_t requestId, uint32_t statusCode)
{
    IpcAuditContext auditContext{};
    {
        std::lock_guard<std::mutex> lock(auditMutex_);
        auto it = auditContextMap_.find(requestId);
        if (it == auditContextMap_.end()) {
            return;
        }
        auditContext = it->second;
        auditContextMap_.erase(it);
        auditContextOrder_.erase(std::remove(auditContextOrder_.begin(), auditContextOrder_.end(), requestId),
                                 auditContextOrder_.end());
    }
    UBSE_AUDIT_OPERATE_RESULT("IpcRequest", UBSE_RESULT_OK(statusCode), static_cast<int>(statusCode))
        << "api=" << UbseIpcApiName(auditContext.moduleCode, auditContext.opCode)
        << ", module=" << auditContext.moduleCode << ", opCode=" << auditContext.opCode
        << ", requestId=" << auditContext.requestId << ", uid=" << auditContext.uid << ", pid=" << auditContext.pid
        << ", bodyLen=" << auditContext.bodyLen;
}

UbseIpcServer::UbseIpcServer(const UbseUDSConfig& config)
{
    if (IsVsockEnabled()) {
        server_ = std::make_unique<UbseVsockServer>(config);
    } else {
        server_ = std::make_unique<UbseUDSServer>(config);
    }
    server_->RegisterHandler([this](const UbseRequestMessage& req, const UbseRequestContext& context) {
        return this->HandleRequest(req, context);
    });
}

uint32_t UbseIpcServer::Start()
{
    return server_->Start();
}

void UbseIpcServer::Stop()
{
    server_->Stop();
}

uint32_t UbseIpcServer::RegisterHandler(uint16_t moduleCode, uint16_t opCode, UbseIpcHandler handler)
{
    std::lock_guard<std::mutex> lock(handlersMutex_);
    if (apiInterfaceMap_.find(std::make_pair(moduleCode, opCode)) != apiInterfaceMap_.end()) {
        UBSE_LOG_ERROR << "The API interface already registered, moduleCode=" << moduleCode << ", opCode=" << opCode;
        return UBSE_ERR_DAEMON_UNREACHABLE;
    }
    apiInterfaceMap_[{moduleCode, opCode}] = std::move(handler);
    return UBSE_OK;
}

void UbseIpcServer::HandleRequest(const UbseRequestMessage& request, const UbseRequestContext& context)
{
    UBSE_LOG_INFO << "Start handling API request, moduleCode = " << request.header.moduleCode
                  << ", opCode = " << request.header.opCode << ", request_id= " << context.requestId
                  << ", uid=" << context.clientInfo.uid << ", pid=" << context.clientInfo.pid
                  << ", requestLen=" << request.header.bodyLen;
    const auto key = std::make_pair(request.header.moduleCode, request.header.opCode);
    UbseIpcHandler handler{};
    // 获取handler
    {
        std::lock_guard<std::mutex> lock(handlersMutex_);
        auto it = apiInterfaceMap_.find(key);
        if (it == apiInterfaceMap_.end()) {
            UBSE_LOG_ERROR << "The API interface does not exist, moduleCode= " << request.header.moduleCode
                           << ", opCode:= " << request.header.opCode << ", request_id= " << context.requestId;
            StashAuditContext(request, context);
            AuditResponse(context.requestId, UBSE_ERR_DAEMON_UNREACHABLE);
            UbseResponseMessage responseMessage{{UBSE_ERR_DAEMON_UNREACHABLE, 0}, nullptr};
            auto ret = server_->SendResponse(context.requestId, responseMessage);
            if (ret != UBSE_OK) {
                UBSE_LOG_ERROR << "The API interface Send response failed= " << request.header.moduleCode
                               << ", opCode= "
                               << ", request_id= " << context.requestId;
            }
            return;
        }
        handler = it->second;
    }

    // 调用handler
    if (request.header.bodyLen < 0) {
        UBSE_LOG_ERROR << "Request header body len is invalid, len=" << request.header.bodyLen;
        StashAuditContext(request, context);
        AuditResponse(context.requestId, UBSE_ERR_INVALID_ARG);
        return;
    }
    if (request.header.bodyLen > 0 && !request.body) {
        UBSE_LOG_ERROR << "Request header body len is nullptr, but request.header.bodyLen > 0";
        StashAuditContext(request, context);
        AuditResponse(context.requestId, UBSE_ERR_INVALID_ARG);
        return;
    }
    // 暂存审计上下文: 成败以响应实际状态码为准, 待SendResponse回包时落审计
    StashAuditContext(request, context);
    UbseIpcMessage requestBuffer{request.body, request.header.bodyLen};
    auto handlerRet = handler(requestBuffer, context);
    UBSE_LOG_INFO << "Complete handling API request, moduleCode= " << request.header.moduleCode
                  << ", opCode= " << request.header.opCode << ", handlerRet= " << handlerRet
                  << ", request_id= " << context.requestId;
    // handler执行失败, 返回错误信息
    if (handlerRet != UBSE_OK) {
        AuditResponse(context.requestId, handlerRet);
        UbseResponseMessage responseMessage{{handlerRet, 0}, nullptr};
        auto ret = server_->SendResponse(context.requestId, responseMessage);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "The API interface Send response failed= " << request.header.moduleCode
                           << ", opCode= " << request.header.opCode << ", request_id= " << context.requestId;
        }
    }
}

uint32_t UbseIpcServer::SendResponse(uint32_t statusCode, uint64_t requestId, UbseIpcMessage& response)
{
    // 按实际响应状态码落请求级审计: 覆盖handler内部直接回错误响应与异步回包的场景
    AuditResponse(requestId, statusCode);
    UbseResponseMessage responseMessage{{statusCode, response.length}, response.buffer};
    return server_->SendResponse(requestId, responseMessage);
}

uint32_t UbseIpcServer::AsyncSendLongLink(UbseRequestMessage requestMessage, const UbseClientInfo& clientInfo,
                                          void* ctx, UbseAsyncResponseHandler handler, std::vector<uint64_t>& reqList)
{
    return server_->AsyncSendLongLink(requestMessage, clientInfo, ctx, handler, reqList);
}
} // namespace ubse::ipc
