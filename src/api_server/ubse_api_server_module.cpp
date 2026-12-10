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

#include "ubse_api_server_module.h"

#include <securec.h>
#include <string>

#include "ubse_api_server.h"
#include "ubse_api_server_auth_manager.h"
#include "ubse_conf_module.h"
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_ipc_common.h"
#include "ubse_logger.h"
#include "ubse_logger_audit.h"
#include "ubse_pointer_process.h"
#include "ubse_uds_server.h"

namespace api::server {
using namespace ubse::ipc;
using namespace ubse::config;
using namespace ubse::log;
using namespace ubse::common::def;

BASE_DYNAMIC_CREATE(UbseApiServerModule, UbseConfModule);
UBSE_DEFINE_THIS_MODULE("ubse");

const uint16_t UDS_PERM = 0660;             // uds最小权限
const uint16_t THREAD_POOL_SIZE = 8;        // 线程池size
const uint16_t THREAD_POOL_QUEUE_SIZE = 16; // 线程池队列size

namespace {
// 过滤审计上报文本中的控制字符(含换行)，避免调用方在内容中伪造审计记录行
void SanitizeAuditText(char* text, size_t size)
{
    if (text == nullptr || size == 0) {
        return;
    }
    text[size - 1] = '\0';
    for (size_t i = 0; text[i] != '\0'; ++i) {
        auto ch = static_cast<unsigned char>(text[i]);
        if (ch < 0x20 || ch == 0x7f) {
            text[i] = ' ';
        }
    }
}

// 客户端入口层审计上报处理：一条CLI命令/一次SDK调用对应一条上报，由daemon统一写入系统审计日志
uint32_t HandleAuditReport(const UbseIpcMessage& message, const UbseRequestContext& context)
{
    if (message.buffer == nullptr || message.length < sizeof(ubse_audit_report_t)) {
        UBSE_LOG_ERROR << "Invalid audit report, bodyLen=" << message.length;
        return UBSE_ERR_INVALID_ARG;
    }
    ubse_audit_report_t report{};
    if (memcpy_s(&report, sizeof(report), message.buffer, sizeof(report)) != EOK) {
        UBSE_LOG_ERROR << "Copy audit report body failed";
        return UBSE_ERR_INVALID_ARG;
    }
    SanitizeAuditText(report.interfaceName, sizeof(report.interfaceName));
    SanitizeAuditText(report.content, sizeof(report.content));
    if (report.interfaceName[0] == '\0') {
        UBSE_LOG_ERROR << "Audit report interface name is empty, request_id=" << context.requestId;
        return UBSE_ERR_INVALID_ARG;
    }
    UBSE_AUDIT_OPERATE_RESULT(std::string(report.interfaceName), report.success != 0, static_cast<int>(report.errCode))
        << report.content << ", clientUid=" << context.clientInfo.uid << ", clientPid=" << context.clientInfo.pid
        << ", requestId=" << context.requestId;
    // 成功路径框架不会自动回响应, 需handler自行应答, 否则客户端要等待超时
    UbseIpcMessage responseMessage{nullptr, 0};
    auto ret = SendResponse(UBSE_OK, context.requestId, responseMessage);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Send audit report response failed, request_id=" << context.requestId;
    }
    return UBSE_OK;
}
} // namespace

UbseResult UbseApiServerModule::Initialize()
{
    return UBSE_OK;
}
void UbseApiServerModule::UnInitialize() {}
UbseResult UbseApiServerModule::Start()
{
    // 初始化权限配置
    auto ret = UbseApiServerAuthManager::GetInstance().LoadAuthConfig();
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Load auth config failed";
        return ret;
    }

    // 创建uds服务
    UbseUDSConfig udsConfig{UBSE_UDS_SOCKET_PATH, UDS_PERM, THREAD_POOL_SIZE, THREAD_POOL_QUEUE_SIZE};

    ipcServer_ = SafeMakeUnique<UbseIpcServer>(udsConfig);
    if (ipcServer_ == nullptr) {
        UBSE_LOG_ERROR << "Create ipc server failed";
        return UBSE_ERROR_NULLPTR;
    }

    // 注册所有预加载的处理程序
    for (const auto& reg : pendingHandlers_) {
        ret = ipcServer_->RegisterHandler(reg.moduleCode, reg.opCode, reg.handler);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to register pre-registered handler: "
                           << "Module: " << reg.moduleCode << ", OP: " << reg.opCode;
        }
    }
    pendingHandlers_.clear(); // 清空预注册队列

    // 注册客户端入口层审计上报接口，上报内容由daemon统一写入系统审计日志
    // 与预注册handler保持一致：注册失败只记录错误，不阻断服务启动
    ret = RegisterIpcHandler(UBSE_AUDIT, UBSE_AUDIT_REPORT, HandleAuditReport, "ubse");
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Register audit report handler failed," << FormatRetCode(ret);
    }

    // 启动服务器
    ret = ipcServer_->Start();
    if (ret != UBSE_OK) {
        ipcServer_->Stop();
        UBSE_LOG_ERROR << "Start ipc service failed," << FormatRetCode(ret);
        return ret;
    }
    return UBSE_OK;
}
void UbseApiServerModule::Stop()
{
    if (ipcServer_ != nullptr) {
        ipcServer_->Stop();
    }
}

UbseResult UbseApiServerModule::RegisterIpcHandler(uint16_t moduleCode, uint16_t opCode, UbseIpcHandler handler,
                                                   const std::string& object)
{
    // 注册object
    UbseApiServerAuthManager::GetInstance().AddObjectMapping(moduleCode, opCode, object);
    if (ipcServer_ != nullptr) {
        return ipcServer_->RegisterHandler(moduleCode, opCode, handler);
    }
    pendingHandlers_.push_back({moduleCode, opCode, handler});
    return UBSE_OK;
}

uint32_t UbseApiServerModule::SendResponse(uint32_t statusCode, uint64_t requestId, UbseIpcMessage& response)
{
    if (ipcServer_ == nullptr) {
        UBSE_LOG_ERROR << "Ipc service not start";
        return UBSE_ERROR_NULLPTR;
    }
    UBSE_LOG_INFO << "Send response, request_id=" << requestId << ", status_code=" << statusCode;
    return ipcServer_->SendResponse(statusCode, requestId, response);
}

uint32_t UbseApiServerModule::AsyncSendLongLink(UbseRequestMessage requestMessage, const UbseClientInfo& clientInfo,
                                                void* ctx, UbseAsyncResponseHandler handler,
                                                std::vector<uint64_t>& reqList) const
{
    if (ipcServer_ == nullptr) {
        UBSE_LOG_ERROR << "Ipc service not start";
        return UBSE_ERROR_NULLPTR;
    }
    UBSE_LOG_INFO << "Async Send, moduleCode=" << requestMessage.header.moduleCode
                  << ", opCode=" << requestMessage.header.opCode;
    return ipcServer_->AsyncSendLongLink(requestMessage, clientInfo, ctx, handler, reqList);
}
} // namespace api::server
