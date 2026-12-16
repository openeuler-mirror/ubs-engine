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

#include <limits.h>
#include <unistd.h>
#include <fstream>
#include <vector>

#include "ubse_conf_module.h"
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_ipc_common.h"
#include "ubse_logger.h"
#include "ubse_logger_audit.h"
#include "ubse_uds_client.h"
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

// 请求级审计: 去重权与开关权都在daemon, 客户端不能以任何方式声明"我已审计"来跳过分发层记录。
// 请求在传输层受理(权限校验之前)即暂存上下文, 之后无论以何种状态码收口(业务响应/权限拒绝/
// 执行器不可用/处理异常/连接断开)都落一条审计; 成败以最终响应状态码为准, handler返回值不代表最终结果
// (异步接口或handler内部直接回错误响应时handlerRet仍可能为UBSE_OK)
// 在途请求数由任务执行器的队列容量封顶, 每条已受理请求都保证走到收口点, 暂存表随请求收口自清理, 无需另设上限
// 唯一例外是handler卡死永不回包: 由定时扫描按处理超时收口(CLI超时被杀即属此类), 正常请求不产生额外记录
// CLI来源(对端进程为ubsectl)的请求不逐条落盘, 而是按进程聚合为一条[ubsectl]记录: 一条命令(含分页查询的多次调用)一条记录
constexpr int AUDIT_TIMEOUT_SWEEP_INTERVAL_MS = 2 * 1000; // 扫描周期(超时收口与CLI聚合落盘共用), 决定CLI记录的最长延迟
// 受理后超过该时长未收口视为处理超时: 覆盖SDK默认业务总超时并留60秒余量(与客户端排空上限同源, 避免SDK默认超时调整后两处不一致),
// 否则仍在正常处理的长请求(如关闭了CLI定时器的内存命令)会被误记为超时且丢失真实结果
constexpr int AUDIT_CONTEXT_TIMEOUT_S = static_cast<int>(DEFAULT_TOTAL_TIMEOUT / 1000) + 60;
constexpr int AUDIT_CLI_IDLE_MS = 1000; // CLI进程最后一次调用后空闲超过该时长, 聚合落盘
// CLI聚合自首次受理起的最长时长: 正常ubsectl进程寿命不超过30s(SIGALRM), 记录不会被拆分;
// 持续调用的客户端(间隔始终小于空闲阈值)最多压这么久即落盘, 不会一直压着不落审计
constexpr int AUDIT_CLI_MAX_WINDOW_MS = 30 * 1000;
constexpr size_t AUDIT_CMD_MAX_LEN = 512; // 命令行进入审计的最大长度

// 读/proc/<pid>/下的小文件原文; 失败返回空
static std::string ReadProcFile(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        return {};
    }
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

// 判断对端进程是否为CLI(ubsectl)。优先按可执行文件真实路径识别; 对端进程不可读时退化为comm
// (内核按可执行文件名生成, 进程可通过prctl改名, 但识别结果只影响记录标签与聚合方式, 不影响是否记录, 伪造无收益)
static bool IsCliProcess(const std::string& procDir)
{
    std::string name;
    char exeBuf[PATH_MAX] = {0};
    auto exeLen = readlink((procDir + "/exe").c_str(), exeBuf, sizeof(exeBuf) - 1);
    if (exeLen > 0) {
        exeBuf[exeLen] = '\0';
        const char* exeName = strrchr(exeBuf, '/');
        name = (exeName == nullptr) ? exeBuf : exeName + 1;
    } else {
        name = ReadProcFile(procDir + "/comm");
        while (!name.empty() && (name.back() == '\n' || name.back() == '\r')) {
            name.pop_back();
        }
    }
    return name == UBSE_AUDIT_REPORTER_CLI;
}

// 以内核视角(/proc)读取对端进程的命令行, 仅调用方为CLI(ubsectl)时返回, 其余(含进程已退出、vsock对端)返回空
// 命令行按daemon侧口径清洗, 不采信客户端自报
static std::string ReadPeerCommandLine(pid_t pid)
{
    if (pid <= 0) {
        return {};
    }
    const std::string procDir = "/proc/" + std::to_string(pid);
    if (!IsCliProcess(procDir)) {
        return {};
    }
    std::string raw = ReadProcFile(procDir + "/cmdline");
    std::string cmdLine;
    for (char c : raw) {
        if (cmdLine.size() >= AUDIT_CMD_MAX_LEN) {
            break;
        }
        // cmdline以'\0'分隔参数; 其余控制字符替换为空格, 方括号替换为圆括号,
        // 防止命令行中的字符破坏审计记录的行结构或拼出形如][result=success]的伪造字段
        auto ch = static_cast<unsigned char>(c);
        if (ch < 0x20 || ch == 0x7F) {
            cmdLine.push_back(' ');
        } else if (c == '[') {
            cmdLine.push_back('(');
        } else if (c == ']') {
            cmdLine.push_back(')');
        } else {
            cmdLine.push_back(c);
        }
    }
    if (!cmdLine.empty() && cmdLine.back() == ' ') {
        cmdLine.pop_back();
    }
    return cmdLine;
}

void UbseIpcServer::StashAuditContext(const UbseRequestHeader& header, const UbseRequestContext& context)
{
    if (header.moduleCode == UBSE_AUDIT) {
        // 客户端入口层(CLI)的审计上报本身不产生请求级审计, 否则会递归放大
        return;
    }
    std::string cmd = ReadPeerCommandLine(context.clientInfo.pid);
    std::lock_guard<std::mutex> lock(auditMutex_);
    auditContextMap_[context.requestId] =
        IpcAuditContext{header.moduleCode,      header.opCode,  context.requestId, context.clientInfo.uid,
                        context.clientInfo.pid, header.bodyLen, std::move(cmd),    std::chrono::steady_clock::now()};
}

// 按实际响应状态码落一条请求级审计: 同步回包、异步回包、拒绝路径、框架回错误响应均汇聚到此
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
    }
    if (!auditContext.cmd.empty()) {
        AggregateCliRecord(auditContext, statusCode);
        return;
    }
    WriteAuditRecord(auditContext, statusCode);
}

// 请求级字段: daemon可信字段在前, 客户端相关内容(cmd)置后, 防止内容中拼出伪造的可信字段
std::string UbseIpcServer::IpcAuditFields(const IpcAuditContext& auditContext)
{
    std::ostringstream oss;
    oss << "api=" << UbseIpcApiName(auditContext.moduleCode, auditContext.opCode)
        << ", module=" << auditContext.moduleCode << ", opCode=" << auditContext.opCode
        << ", requestId=" << auditContext.requestId << ", uid=" << auditContext.uid << ", pid=" << auditContext.pid
        << ", bodyLen=" << auditContext.bodyLen;
    return oss.str();
}

// 审计写入在锁外执行, 避免审计IO持锁阻塞请求分发; 非CLI来源逐条记为[IpcRequest]
void UbseIpcServer::WriteAuditRecord(const IpcAuditContext& auditContext, uint32_t statusCode) const
{
    UBSE_AUDIT_OPERATE_RESULT("IpcRequest", UBSE_RESULT_OK(statusCode), static_cast<int>(statusCode))
        << IpcAuditFields(auditContext);
}

// CLI来源不逐条落盘: 同一进程的连续调用(含分页查询)合并为一个聚合, 等待空闲落盘
void UbseIpcServer::AggregateCliRecord(const IpcAuditContext& auditContext, uint32_t statusCode)
{
    std::lock_guard<std::mutex> lock(auditMutex_);
    auto& aggregate = cliAggregates_[auditContext.pid];
    if (aggregate.calls.empty()) {
        aggregate.first = auditContext;
    }
    ++aggregate.calls[UbseIpcApiName(auditContext.moduleCode, auditContext.opCode)];
    if (!UBSE_RESULT_OK(statusCode)) {
        ++aggregate.failedCalls;
        if (aggregate.firstErrCode == 0) {
            aggregate.firstErrCode = static_cast<int>(statusCode);
        }
    }
    aggregate.lastFinishedAt = std::chrono::steady_clock::now();
}

// 写出CLI聚合记录: 单次调用与逐条记录格式完全一致, 多次调用追加calls汇总(接口名:次数)
void UbseIpcServer::WriteCliAggregate(const CliAuditAggregate& aggregate) const
{
    size_t total = 0;
    std::string callsField;
    for (const auto& [api, count] : aggregate.calls) {
        total += count;
        callsField += api + ":" + std::to_string(count) + ";";
    }
    if (total > 1) {
        callsField.pop_back(); // 去掉末尾分隔符
    } else {
        callsField.clear();
    }
    UBSE_AUDIT_OPERATE_RESULT(UBSE_AUDIT_REPORTER_CLI, aggregate.failedCalls == 0, aggregate.firstErrCode)
        << IpcAuditFields(aggregate.first) << (callsField.empty() ? "" : ", calls=") << callsField
        << ", cmd=" << aggregate.first.cmd;
}

void UbseIpcServer::FlushCliAggregates(bool flushAll)
{
    std::vector<CliAuditAggregate> ready;
    auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(auditMutex_);
        for (auto it = cliAggregates_.begin(); it != cliAggregates_.end();) {
            if (flushAll || now - it->second.lastFinishedAt >= std::chrono::milliseconds(AUDIT_CLI_IDLE_MS) ||
                now - it->second.first.acceptedAt >= std::chrono::milliseconds(AUDIT_CLI_MAX_WINDOW_MS)) {
                ready.emplace_back(std::move(it->second));
                it = cliAggregates_.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (const auto& aggregate : ready) {
        WriteCliAggregate(aggregate);
    }
}

// 已受理超过AUDIT_CONTEXT_TIMEOUT_S仍未收口的请求按处理超时落审计并清理; 之后若真实响应到达, 暂存已不存在, 不会重复记录
// 同时落盘空闲的CLI聚合, 保证一条命令一条记录且延迟有界
void UbseIpcServer::CloseTimedOutAuditContexts()
{
    std::vector<IpcAuditContext> timedOut;
    auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(auditMutex_);
        for (auto it = auditContextMap_.begin(); it != auditContextMap_.end();) {
            if (now - it->second.acceptedAt >= std::chrono::seconds(AUDIT_CONTEXT_TIMEOUT_S)) {
                timedOut.emplace_back(std::move(it->second));
                it = auditContextMap_.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (auto& auditContext : timedOut) {
        if (!auditContext.cmd.empty()) {
            AggregateCliRecord(auditContext, UBSE_ERR_TIMEOUT);
        } else {
            WriteAuditRecord(auditContext, UBSE_ERR_TIMEOUT);
        }
    }
    FlushCliAggregates(false);
}

// 请求头已解析但无法建立请求上下文的拒绝(如报文超限): 不经暂存, 直接落一条审计
void UbseIpcServer::AuditRejectedRequest(const UbseRequestHeader& header, const UbseClientInfo& clientInfo,
                                         uint32_t statusCode) const
{
    UBSE_AUDIT_OPERATE_RESULT("IpcRequest", false, static_cast<int>(statusCode))
        << "api=" << UbseIpcApiName(header.moduleCode, header.opCode) << ", module=" << header.moduleCode
        << ", opCode=" << header.opCode << ", requestId=0, uid=" << clientInfo.uid << ", pid=" << clientInfo.pid
        << ", bodyLen=" << header.bodyLen;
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
    // 审计钩子挂在传输层: 受理即暂存, 收口即落账, 覆盖所有不会进入业务handler的拒绝/异常路径
    UbseRequestObserver observer;
    observer.onAccepted = [this](const UbseRequestHeader& header, const UbseRequestContext& context) {
        StashAuditContext(header, context);
    };
    observer.onFinished = [this](uint64_t requestId, uint32_t statusCode) {
        AuditResponse(requestId, statusCode);
    };
    observer.onRejected = [this](const UbseRequestHeader& header, const UbseClientInfo& clientInfo,
                                 uint32_t statusCode) {
        AuditRejectedRequest(header, clientInfo, statusCode);
    };
    server_->RegisterRequestObserver(std::move(observer));
}

// 停止兜底: 服务停止时仍排队或执行中未回包的请求不会再有响应, 按statusCode收口落审计后清理;
// CLI来源进入聚合, 由随后的FlushCliAggregates(true)一并写出
void UbseIpcServer::ClosePendingAuditContexts(uint32_t statusCode)
{
    std::vector<IpcAuditContext> pending;
    {
        std::lock_guard<std::mutex> lock(auditMutex_);
        for (auto& [id, auditContext] : auditContextMap_) {
            pending.emplace_back(std::move(auditContext));
        }
        auditContextMap_.clear();
    }
    for (auto& auditContext : pending) {
        if (!auditContext.cmd.empty()) {
            AggregateCliRecord(auditContext, statusCode);
        } else {
            WriteAuditRecord(auditContext, statusCode);
        }
    }
}

// 析构兜底停止扫描线程, 避免未显式Stop时线程引用已析构成员; 在途请求与未落盘的CLI聚合在此写出
UbseIpcServer::~UbseIpcServer()
{
    StopAuditTimeoutSweep();
    ClosePendingAuditContexts(UBSE_ERR_DAEMON_UNREACHABLE);
    FlushCliAggregates(true);
}

uint32_t UbseIpcServer::Start()
{
    auto ret = server_->Start();
    if (ret != UBSE_OK) {
        return ret;
    }
    // 超时扫描在服务启动后运行, 与请求分发线程并发
    sweepThread_ = std::thread(&UbseIpcServer::AuditTimeoutSweepLoop, this);
    return UBSE_OK;
}

void UbseIpcServer::Stop()
{
    StopAuditTimeoutSweep();
    server_->Stop();
    // 服务停止后仍排队/执行中未回包的请求不会再有响应, 按daemon不可达收口, 避免审计静默丢失
    ClosePendingAuditContexts(UBSE_ERR_DAEMON_UNREACHABLE);
    // 服务停止后未落盘的CLI聚合全部写出, 避免丢记录; 置于server停止之后, 覆盖停止过程中才完成的请求
    FlushCliAggregates(true);
}

void UbseIpcServer::AuditTimeoutSweepLoop()
{
    std::unique_lock<std::mutex> lock(sweepMutex_);
    while (!sweepStop_) {
        // 可被Stop唤醒; 超时收口在锁外执行, 不阻塞Stop
        if (sweepCv_.wait_for(lock, std::chrono::milliseconds(AUDIT_TIMEOUT_SWEEP_INTERVAL_MS)) ==
            std::cv_status::timeout) {
            lock.unlock();
            CloseTimedOutAuditContexts();
            lock.lock();
        }
    }
}

void UbseIpcServer::StopAuditTimeoutSweep()
{
    {
        std::lock_guard<std::mutex> lock(sweepMutex_);
        sweepStop_ = true;
    }
    sweepCv_.notify_all();
    if (sweepThread_.joinable()) {
        sweepThread_.join();
    }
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
    // 请求级审计上下文已在传输层受理时暂存, 以下所有出口统一经SendResponse收口落审计
    auto finishWithError = [this, &request, &context](uint32_t statusCode) {
        UBSE_LOG_ERROR << "Reject API request, moduleCode=" << request.header.moduleCode
                       << ", opCode=" << request.header.opCode << ", request_id=" << context.requestId
                       << ", statusCode=" << statusCode;
        UbseResponseMessage responseMessage{{statusCode, 0}, nullptr};
        auto ret = server_->SendResponse(context.requestId, responseMessage);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "The API interface Send response failed= " << request.header.moduleCode
                           << ", opCode=" << request.header.opCode << ", request_id= " << context.requestId;
        }
    };
    const auto key = std::make_pair(request.header.moduleCode, request.header.opCode);
    UbseIpcHandler handler{};
    // 获取handler
    {
        std::lock_guard<std::mutex> lock(handlersMutex_);
        auto it = apiInterfaceMap_.find(key);
        if (it == apiInterfaceMap_.end()) {
            finishWithError(UBSE_ERR_DAEMON_UNREACHABLE);
            return;
        }
        handler = it->second;
    }

    // 调用handler
    if (request.header.bodyLen > 0 && !request.body) {
        UBSE_LOG_ERROR << "Request header body len is nullptr, but request.header.bodyLen > 0";
        finishWithError(UBSE_ERR_INVALID_ARG);
        return;
    }
    UbseIpcMessage requestBuffer{request.body, request.header.bodyLen};
    auto handlerRet = handler(requestBuffer, context);
    UBSE_LOG_INFO << "Complete handling API request, moduleCode= " << request.header.moduleCode
                  << ", opCode= " << request.header.opCode << ", handlerRet= " << handlerRet
                  << ", request_id= " << context.requestId;
    // handler执行失败, 返回错误信息
    if (handlerRet != UBSE_OK) {
        finishWithError(handlerRet);
    }
}

uint32_t UbseIpcServer::SendResponse(uint32_t statusCode, uint64_t requestId, UbseIpcMessage& response)
{
    UbseResponseMessage responseMessage{{statusCode, response.length}, response.buffer};
    // 请求级审计由传输层SendResponse统一收口, 覆盖handler内部直接回错误响应与异步回包的场景
    return server_->SendResponse(requestId, responseMessage);
}

uint32_t UbseIpcServer::AsyncSendLongLink(UbseRequestMessage requestMessage, const UbseClientInfo& clientInfo,
                                          void* ctx, UbseAsyncResponseHandler handler, std::vector<uint64_t>& reqList)
{
    return server_->AsyncSendLongLink(requestMessage, clientInfo, ctx, handler, reqList);
}
} // namespace ubse::ipc
