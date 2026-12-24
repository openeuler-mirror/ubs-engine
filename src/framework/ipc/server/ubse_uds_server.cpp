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

#include "ubse_uds_server.h"

#include <sys/socket.h>

#include <cstring>
#include <string>

#include <securec.h>
#include <sys/epoll.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "ubse_context.h"
#include "ubse_election.h"
#include "ubse_error.h"
#include "ubse_ipc_common.h"
#include "ubse_ipc_message.h"
#include "ubse_ipc_socket.h"
#include "ubse_ipc_utils.h"
#include "ubse_logger.h"
#include "ubse_os_util.h"
#include "ubse_request_id_util.h"
#include "ubse_security_module.h"
#include "ubse_thread_pool_module.h"

#include "ubse_conf_module.h"

UBSE_DEFINE_THIS_MODULE("ubse");

namespace ubse::ipc {
using namespace ubse::log;
using namespace ubse::context;
using namespace ubse::security;

const uint32_t DEFAULT_SEND_TIMEOUT = 5000; // Default data sending timeout in ms
const uint32_t SEND_RETRY_TIMES = 5;
const uint32_t SEND_RETRY_DURATION = 1;
const uint32_t SESSION_CLOSE_WAITING_TIME = 30; // session等待会话自行关闭时间, 超时未关闭服务端主动关闭 单位s,
constexpr size_t ERR_MSG_BUF_SIZE = 256;

static std::string SafeStrError(int errnum)
{
    char errBuf[ERR_MSG_BUF_SIZE] = {0};
    if (strerror_r(errnum, errBuf, sizeof(errBuf)) != 0) {
        return "unknown error";
    }
    return std::string(errBuf);
}

// 添加事件到epoll
bool UbseUDSServer::AddEpollEvent(int epoll_fd, int fd, uint32_t events)
{
    struct epoll_event ev = {};
    ev.events = events;
    ev.data.fd = fd;

    if (epoll_ctl(epoll_fd, EPOLL_CTL_ADD, fd, &ev) == -1) {
        int err = errno;
        UBSE_LOG_ERROR << "Failed to add efd epoll=" << SafeStrError(err);
        return false;
    }
    return true;
}

// 修改epoll事件
bool UbseUDSServer::ModifyEpollEvent(int epoll_fd, int fd, uint32_t events)
{
    struct epoll_event ev = {};
    ev.events = events;
    ev.data.fd = fd;

    if (epoll_ctl(epoll_fd, EPOLL_CTL_MOD, fd, &ev) == -1) {
        int err = errno;
        UBSE_LOG_ERROR << "Failed to mod epoll_ctl=" << SafeStrError(err);
        return false;
    }
    return true;
}

// 从epoll移除事件
void UbseUDSServer::RemoveEpollEvent(int epoll_fd, int fd)
{
    if (epoll_ctl(epoll_fd, EPOLL_CTL_DEL, fd, nullptr) == -1) {
        int err = errno;
        if (err != EBADF) { // 过滤已关闭文件描述符的预期错误
            UBSE_LOG_ERROR << "Failed to remove efd epoll=" << SafeStrError(err);
        }
    }
}

UbseUDSServer::UbseUDSServer(UbseUDSConfig config) : config_(std::move(config)) {}

uint32_t UbseUDSServer::Start()
{
    // 创建线程池
    auto& context = UbseContext::GetInstance();
    auto threadModule = context.GetModule<ubse::task_executor::UbseTaskExecutorModule>();
    if (threadModule == nullptr) {
        UBSE_LOG_ERROR << "UbseUDSServer create, threadModule is nullptr";
        return UBSE_IPC_ERROR_SOCKET_LISTEN_FAILED;
    }
    auto ret = threadModule->Create("IpcExecutor", config_.threadPoolSize, config_.threadPoolQueueSize);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to create IpcExecutor.";
        return UBSE_IPC_ERROR_SOCKET_LISTEN_FAILED;
    }
    // 创建并配置服务器socket
    if (ret = CreateServerSocket(); ret != UBSE_OK) {
        return ret;
    }

    // 创建epoll实例
    epollFd_ = epoll_create1(0);
    if (epollFd_ == -1) {
        UBSE_LOG_ERROR << "Failed to create epoll";
        close(serverFd_);
        serverFd_ = -1;
        return UBSE_IPC_ERROR_SOCKET_LISTEN_FAILED;
    }

    // 添加服务器socket到epoll
    if (!AddEpollEvent(epollFd_, serverFd_, EPOLLIN | EPOLLET)) {
        close(serverFd_);
        serverFd_ = -1;
        close(epollFd_);
        epollFd_ = -1;
        return UBSE_IPC_ERROR_SOCKET_LISTEN_FAILED;
    }

    running_ = true;
    try {
        eventLoopThread_ = std::thread(&UbseUDSServer::EventLoopThread, this);
    } catch (const std::system_error& e) {
        UBSE_LOG_ERROR << "Thread creation failed=" << e.what();
        close(serverFd_);
        serverFd_ = -1;
        close(epollFd_);
        epollFd_ = -1;
        return UBSE_IPC_ERROR_SOCKET_LISTEN_FAILED;
    }
    return UBSE_OK;
}

void UbseUDSServer::Stop()
{
    if (!running_) {
        return;
    }

    running_ = false;

    // 等待事件循环线程结束
    if (eventLoopThread_.joinable()) {
        eventLoopThread_.join();
    }

    // 关闭连接
    shutdown(serverFd_, SHUT_RDWR);

    // 关闭所有客户端连接
    {
        std::lock_guard<std::mutex> lock(sessionsMutex_);
        for (auto& [fd, session] : sessions_) {
            RemoveEpollEvent(epollFd_, fd);
            close(fd);
        }
        sessions_.clear();
    }

    // 关闭epoll和服务器socket
    if (epollFd_ != -1) {
        close(epollFd_);
        epollFd_ = -1;
    }

    if (serverFd_ != -1) {
        close(serverFd_);
        serverFd_ = -1;
    }

    // 删除套接字文件
    unlink(config_.socketPath.c_str());

    asyncCallbackMutex_.lock();
    asyncCallback_.clear();
    asyncCallbackMutex_.unlock();
}

uint32_t UbseUDSServer::BindSocket() const
{
    // 创建目录
    size_t lastSlash = config_.socketPath.find_last_of('/');
    if (lastSlash != std::string::npos) {
        std::string dirPath = config_.socketPath.substr(0, lastSlash);
        mode_t permission = 0750;
        auto canonicalPath = realpath(dirPath.c_str(), nullptr);
        if (canonicalPath == nullptr) {
            CapabilityGuard dirCapGuard({CAP_DAC_OVERRIDE});
            if (!dirCapGuard.IsEnabled()) {
                UBSE_LOG_ERROR << "Add CAP_DAC_OVERRIDE failed, dirPath=" << dirPath;
                return UBSE_IPC_ERROR_SOCKET_LISTEN_FAILED;
            }
            auto result = mkdir(dirPath.c_str(), permission);
            if (result != 0) {
                UBSE_LOG_ERROR << "Failed to create directory=" << dirPath;
                return UBSE_IPC_ERROR_SOCKET_LISTEN_FAILED;
            }
            UBSE_LOG_INFO << "Success to create directory=" << dirPath;
        } else {
            free(canonicalPath);
            canonicalPath = nullptr;
        }
    }

    struct sockaddr_un addr = {};
    auto ret = memset_s(&addr, sizeof(addr), 0, sizeof(addr));
    if (ret != EOK) {
        UBSE_LOG_ERROR << "memset_s failed=" << ret;
        return UBSE_IPC_ERROR_SOCKET_LISTEN_FAILED;
    }

    addr.sun_family = AF_UNIX;
    const std::string& socketPath = config_.socketPath;

    if (socketPath.size() >= sizeof(addr.sun_path)) {
        UBSE_LOG_ERROR << "Socket path too long=" << socketPath;
        return UBSE_IPC_ERROR_SOCKET_LISTEN_FAILED;
    }

    ret = strncpy_s(addr.sun_path, sizeof(addr.sun_path), socketPath.c_str(), socketPath.size());
    if (ret != EOK) {
        UBSE_LOG_ERROR << "strncpy_s failed=" << ret;
        return UBSE_IPC_ERROR_SOCKET_LISTEN_FAILED;
    }

    unlink(socketPath.c_str());

    if (bind(serverFd_, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == -1) {
        int err = errno;
        UBSE_LOG_ERROR << "Failed to bind socket=" << SafeStrError(err);
        return UBSE_IPC_ERROR_SOCKET_LISTEN_FAILED;
    }

    return UBSE_OK;
}

// 创建并配置服务器socket
uint32_t UbseUDSServer::CreateServerSocket()
{
    serverFd_ = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (serverFd_ == -1) {
        int err = errno;
        UBSE_LOG_ERROR << "Failed to create socket=" << SafeStrError(err);
        return UBSE_IPC_ERROR_SOCKET_LISTEN_FAILED;
    }

    if (uint32_t ret = BindSocket(); ret != UBSE_OK) {
        close(serverFd_);
        serverFd_ = -1;
        return ret;
    }

    CapabilityGuard socketCapGuard({CAP_FOWNER});
    if (!socketCapGuard.IsEnabled()) {
        UBSE_LOG_ERROR << "Add capabilities failed.";
        close(serverFd_);
        serverFd_ = -1;
        return UBSE_IPC_ERROR_SOCKET_LISTEN_FAILED;
    }
    if (chmod(config_.socketPath.c_str(), config_.socketPermissions) == -1) {
        int err = errno;
        UBSE_LOG_ERROR << "chmod failed=" << SafeStrError(err);
        close(serverFd_);
        return UBSE_IPC_ERROR_SOCKET_LISTEN_FAILED;
    }
    socketCapGuard.Disable();

    if (listen(serverFd_, config_.maxPersistentConnections + config_.maxTransientConnections) == -1) {
        int err = errno;
        UBSE_LOG_ERROR << "Failed to listen=" << SafeStrError(err);
        close(serverFd_);
        serverFd_ = -1;
        return UBSE_IPC_ERROR_SOCKET_LISTEN_FAILED;
    }

    return UBSE_OK;
}

void UbseUDSServer::EventLoopThread()
{
    const int MAX_EVENTS = 64;
    struct epoll_event events[MAX_EVENTS];

    while (running_) {
        int numEvents = epoll_wait(epollFd_, events, MAX_EVENTS, 100); // 100ms超时
        if (numEvents == -1) {
            if (errno == EINTR) {
                continue;
            }
            UBSE_LOG_ERROR << "epoll_wait failed.";
            break;
        }

        for (int i = 0; i < numEvents; ++i) {
            int fd = events[i].data.fd;

            if (fd == serverFd_) {
                // 新连接
                HandleNewConnection();
            } else {
                // 客户端事件
                HandleClientEvent(fd, events[i].events);
            }
        }
    }
}

bool UbseUDSServer::GetClientCredentials(int socketFd, UbseClientInfo& info)
{
    struct ucred cred = {};
    socklen_t len = sizeof(cred);

    if (getsockopt(socketFd, SOL_SOCKET, SO_PEERCRED, &cred, &len) == -1) {
        return false;
    }

    info.type = AF_UNIX;
    info.uid = cred.uid;
    info.gid = cred.gid;
    info.pid = cred.pid;
    return true;
}

void UbseUDSServer::CheckAndCloseTimeoutSessions()
{
    auto now = std::chrono::steady_clock::now();
    auto timeoutThreshold = std::chrono::seconds(SESSION_CLOSE_WAITING_TIME); // 30秒超时
    // 加锁
    std::lock_guard<std::mutex> lock(sessionsMutex_);
    // 遍历
    for (auto it = preClosingSessions_.begin(); it != preClosingSessions_.end();) {
        auto& session = it->second;
        // 检查是否超时
        if (now - session.closingStartTime > timeoutThreshold) {
            UBSE_LOG_INFO << "Force closing session (fd=" << session.fd << ") due to timeout in CLOSING state.";
            // 从epoll移除
            RemoveEpollEvent(epollFd_, session.fd);
            // 关闭socket
            close(session.fd);
            // 移除会话
            it = preClosingSessions_.erase(it); // 正确更新迭代器
            continue;                           // 迭代器已更新，继续下一个
        }
        ++it; // 只有当未删除元素时，才递增迭代器
    }
}

void UbseUDSServer::HandleNewConnection()
{
    while (true) { // 边缘触发需要处理所有等待的连接
        struct sockaddr_un client_addr = {};
        socklen_t client_len = sizeof(client_addr);
        int clientFd = accept4(serverFd_, reinterpret_cast<struct sockaddr*>(&client_addr), &client_len, SOCK_NONBLOCK);
        if (clientFd == -1) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                // 所有连接都已处理
                break;
            }
            if (errno == EBADF || errno == ENOTSOCK || errno == EINVAL) {
                UBSE_LOG_ERROR << "Permanent error detected, stopping accept loop.";
                break;
            }
            UBSE_LOG_ERROR << "accept4 failed";
            continue;
        }
        // 添加session
        if (!AddPendingSession(clientFd)) {
            close(clientFd);
            continue;
        }
        // 添加到epoll
        if (!AddEpollEvent(epollFd_, clientFd, EPOLLIN | EPOLLET | EPOLLRDHUP)) {
            UBSE_LOG_WARN << "Reject connection: add efd epoll failed.";
            // 移除session
            RemoveSession(clientFd);
            // 关闭socket
            close(clientFd);
            continue;
        }
    }
}

void UbseUDSServer::HandleClientEvent(int fd, uint32_t events)
{
    // 检查错误或挂起事件
    if (events & (EPOLLERR | EPOLLHUP | EPOLLRDHUP)) {
        CloseSession(fd);
        clientMapMutex_.lock();
        for (auto& iter : clientMap_) {
            if (iter.second.find(fd) != iter.second.end()) {
                iter.second.erase(fd);
            }
        }
        clientMapMutex_.unlock();
        return;
    }

    // 处理读事件
    if (events & EPOLLIN) {
        HandleRead(fd);
    }

    // 处理写事件
    if (events & EPOLLOUT) {
        HandleWrite(fd);
    }
}

void UbseUDSServer::HandlePersistentSession(const UbseRequestHeader& header, int fd, uint64_t requestId)
{
    UBSE_LOG_INFO << "register persistent link, fd=" << fd;
    UbseResponseMessage response{{UBSE_OK, 0}, nullptr};
    // 更新session
    if (!UpgradeSession(fd, true)) {
        UBSE_LOG_ERROR << "Failed to upgrade session";
        response.header.statusCode = UBSE_ERR_IPC_CONNECTION_FAILED;
    } else {
        clientMapMutex_.lock();
        clientMap_[{header.moduleCode, header.opCode}].insert(fd);
        clientMapMutex_.unlock();
    }
    // 回复消息
    auto ret = SendResponse(requestId, response);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "send rsp failed, " << FormatRetCode(ret);
    }
    return;
}

void UbseUDSServer::RecordClientRequestId(uint64_t requestId, uint64_t clientRequestId)
{
    std::lock_guard<std::mutex> lock(clientReqIdMutex_);
    clientReqId_[requestId] = clientRequestId;
}

void UbseUDSServer::RemoveClientRequestId(uint64_t requestId)
{
    std::lock_guard<std::mutex> lock(clientReqIdMutex_);
    clientReqId_.erase(requestId);
}

bool UbseUDSServer::CheckRequestPermission(const UbseClientInfo& clientInfo, const UbseRequestHeader& header,
                                           uint64_t requestId)
{
    uint32_t ret = UBSE_OK;
    if (!UbseContext::GetInstance().IsAllModulesReady()) {
        UBSE_LOG_ERROR << "Daemon is not ready";
        ret = UBSE_ERR_DAEMON_UNREACHABLE;
    }

    std::string userName{};
    if (ret == UBSE_OK && ubse::utils::UbseOsUtil::GetUserNameById(clientInfo.uid, userName) != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get username for UID: " << clientInfo.uid;
        ret = UBSE_ERR_PERMISSION_DENIED;
    }

    if (ret == UBSE_OK && !api::server::UbseApiServerAuthManager::GetInstance().CheckPermission(
                              userName, header.moduleCode, header.opCode)) {
        UBSE_LOG_ERROR << "User " << userName << " does not have interface permissions";
        ret = UBSE_ERR_PERMISSION_DENIED;
    }

    if (ret == UBSE_OK) {
        return true;
    }
    UBSE_LOG_ERROR << "Request permission check failed, moduleCode=" << header.moduleCode
                   << ", opCode=" << header.opCode << ", uid=" << clientInfo.uid << ", ret=" << FormatRetCode(ret);
    UbseResponseMessage response{{ret, 0}, nullptr};
    auto sendRet = SendResponse(requestId, response);
    if (sendRet != UBSE_OK) {
        UBSE_LOG_ERROR << "send rsp failed, " << FormatRetCode(sendRet);
    }
    return false;
}

void UbseUDSServer::SubmitRequestTask(int fd, const UbseRequestHeader& header, std::vector<uint8_t>&& bodyData,
                                      const UbseRequestContext& context)
{
    auto taskExecutorModule = UbseContext::GetInstance().GetModule<ubse::task_executor::UbseTaskExecutorModule>();
    if (taskExecutorModule == nullptr) {
        UBSE_LOG_ERROR << "Failed to get taskExecutorModule";
        UbseResponseMessage response{{UBSE_ERR_DAEMON_UNREACHABLE, 0}, nullptr};
        auto ret = SendResponse(context.requestId, response);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "send rsp failed, " << FormatRetCode(ret);
        }
        return;
    }
    auto taskExecutor = taskExecutorModule->Get("IpcExecutor");
    if (taskExecutor == nullptr) {
        UBSE_LOG_ERROR << "Failed to get taskExecutorModule";
        UbseResponseMessage response{{UBSE_ERR_DAEMON_UNREACHABLE, 0}, nullptr};
        auto ret = SendResponse(context.requestId, response);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "send rsp failed, " << FormatRetCode(ret);
        }
        return;
    }
    if (!taskExecutor->Execute([this, fd, header, data = std::move(bodyData), context]() {
            this->HandleRequest(fd, header, data, context);
        })) {
        UBSE_LOG_ERROR << "Failed to submit task to thread pool.";
        // 请求未能进入处理流程且无法回包: 显式通知上层按失败收口, 保证该请求仍留下审计记录
        NotifyRequestFinished(context.requestId, UBSE_ERR_DAEMON_UNREACHABLE);
        RemoveClientRequestId(context.requestId);
        CloseSession(fd);
    }
}

void UbseUDSServer::NotifyRequestFinished(uint64_t requestId, uint32_t statusCode)
{
    if (requestObserver_.onFinished) {
        requestObserver_.onFinished(requestId, statusCode);
    }
}

void UbseUDSServer::RegisterRequestObserver(UbseRequestObserver observer)
{
    requestObserver_ = std::move(observer);
}

void UbseUDSServer::ProcessRequest(int fd, const UbseRequestHeader& header, std::vector<uint8_t>&& bodyData)
{
    UBSE_LOG_DEBUG << "process request, module=" << header.moduleCode << ", opCode=" << header.opCode;
    UbseClientInfo clientInfo{};
    {
        std::lock_guard<std::mutex> lock(sessionsMutex_);
        auto it = sessions_.find(fd);
        if (it == sessions_.end()) {
            return;
        }
        clientInfo = it->second.clientInfo;
    }
    // 生成请求ID
    auto requestId = GenerateAndRegisterRequestId(fd);
    if (requestId == 0) {
        UBSE_LOG_ERROR << "Failed to generate request ID.";
        if (requestObserver_.onRejected) {
            requestObserver_.onRejected(header, clientInfo, UBSE_ERR_DAEMON_UNREACHABLE);
        }
        CloseSession(fd);
        return;
    }
    // 记录请求的clientId，通过长连接回复客户端消息时，客户端映射对应的请求
    RecordClientRequestId(requestId, header.clientRequestId);
    // 创建请求上下文, 并在权限校验之前通知上层受理: 被拒绝的请求同样要留下审计记录
    UbseRequestContext context{clientInfo, requestId,
                               static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                         std::chrono::steady_clock::now().time_since_epoch())
                                                         .count()),
                               header.moduleCode, header.opCode};
    if (requestObserver_.onAccepted) {
        requestObserver_.onAccepted(header, context);
    }
    // 权限校验
    if (!CheckRequestPermission(clientInfo, header, requestId)) {
        return;
    }
    bool isPersistent = (header.moduleCode == UBSE_LONG_LINK_REGISTER);
    // 长连接注册请求
    if (isPersistent) {
        return HandlePersistentSession(header, fd, requestId);
    }
    // 更新session
    if (!UpgradeSession(fd, false)) {
        UBSE_LOG_ERROR << "Failed to upgrade session.";
        UbseResponseMessage response{{UBSE_ERR_IPC_CONNECTION_FAILED, 0}, nullptr};
        auto ret = SendResponse(requestId, response);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "send rsp failed, " << FormatRetCode(ret);
        }
        return;
    }

    bool sessionAlive = false;
    {
        std::lock_guard<std::mutex> lock(sessionsMutex_);
        auto it = sessions_.find(fd);
        if (it != sessions_.end()) {
            it->second.state = SessionState::PROCESSING;
            sessionAlive = true;
        }
    }
    if (!sessionAlive) {
        {
            std::lock_guard<std::mutex> lock(requestMapMutex_);
            requestIdToFd_.erase(requestId);
        }
        RemoveClientRequestId(requestId);
        // 连接已断无法回包: 显式通知上层按失败收口
        NotifyRequestFinished(requestId, UBSE_ERR_IPC_CONNECTION_FAILED);
        return;
    }

    // 提交任务到线程池
    SubmitRequestTask(fd, header, std::move(bodyData), context);
}

void UbseUDSServer::HandleRequest(int fd)
{
    UBSE_LOG_DEBUG << "receive fd" << fd << " request.";
    std::vector<uint8_t> readBuffer(sizeof(UbseRequestHeader));
    if (RecvMsg(fd, readBuffer.data(), sizeof(UbseRequestHeader), DEFAULT_SERVER_RECEIVE_TIMEOUT) != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to receive message header.";
        // 客户端关闭连接
        CloseSession(fd);
        return;
    }
    // 反序列化请求头
    UbseRequestHeader header{};
    auto ret = memcpy_s(&header, sizeof(UbseRequestHeader), readBuffer.data(), sizeof(UbseRequestHeader));
    if (ret != EOK) {
        UBSE_LOG_ERROR << "memcpy_s failed, " << FormatRetCode(ret);
        CloseSession(fd);
        return;
    }
    // 检查最大消息大小
    if (header.bodyLen > UBSE_MESSAGE_SIZE) { // 10MB
        UBSE_LOG_ERROR << "Request body size " << header.bodyLen << " exceeds maximum allowed size.";
        // 请求头已解析但报文非法, 未生成requestId: 通知上层直接落一条拒绝审计
        if (requestObserver_.onRejected) {
            UbseClientInfo clientInfo{};
            (void)GetClientInfoByFd(fd, clientInfo);
            requestObserver_.onRejected(header, clientInfo, UBSE_ERROR_INVAL);
        }
        CloseSession(fd);
        return;
    }

    // 读取消息体
    readBuffer.clear();
    readBuffer.resize(header.bodyLen);
    size_t expectedSize = header.bodyLen;

    if (expectedSize > 0) {
        if (RecvMsg(fd, readBuffer.data(), expectedSize, DEFAULT_SERVER_RECEIVE_TIMEOUT) != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to receive message body.";
            // 客户端关闭连接
            CloseSession(fd);
            return;
        }
    }
    ProcessRequest(fd, header, std::move(readBuffer));
}

void UbseUDSServer::ProcessAsyncCallback(uint64_t reqId, const UbseResponseMessage& response)
{
    std::lock_guard<std::mutex> lock(asyncCallbackMutex_);
    auto iter = asyncCallback_.find(reqId);
    if (iter != asyncCallback_.end()) {
        UbseAsyncResponseHandler handler = iter->second.handler;
        if (handler) {
            UBSE_LOG_INFO << "notify reqId=" << reqId << ", resp.";
            handler(iter->second.ctx, response);
        }
        asyncCallback_.erase(iter);
    }
}

void UbseUDSServer::HandleRead(int fd)
{
    {
        std::lock_guard<std::mutex> lock(sessionsMutex_);
        auto it = sessions_.find(fd);
        if (it == sessions_.end()) {
            return;
        }
        auto& session = it->second;
        if (session.state != SessionState::CONNECT && session.state != SessionState::READING) {
            UBSE_LOG_WARN << "Invalid session state=" << static_cast<uint32_t>(session.state);
            return;
        }
        session.state = SessionState::READING;
    }

    bool isResp;
    if (RecvMsg(fd, &isResp, sizeof(bool), DEFAULT_SERVER_RECEIVE_TIMEOUT) != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to receive msg flag";
        CloseSession(fd);
        return;
    }

    if (!isResp) {
        return HandleRequest(fd);
    }

    ReceiveResponse(fd);
}
void UbseUDSServer::ReceiveResponse(int fd)
{
    UBSE_LOG_DEBUG << "receive fd" << fd << " response.";
    UbseResponseHeader header{};
    if (RecvMsg(fd, &header, sizeof(header), DEFAULT_SERVER_RECEIVE_TIMEOUT) != UBSE_OK) {
        UBSE_LOG_ERROR << "receive resp head failed";
        return;
    }
    UbseResponseMessage response{};
    response.header = header;
    if (header.bodyLen > 0) {
        // 检查最大消息大小
        if (header.bodyLen > UBSE_MESSAGE_SIZE) { // 10MB
            UBSE_LOG_ERROR << "Response body size " << header.bodyLen << " exceeds maximum allowed size";
            return;
        }

        response.body = new (std::nothrow) uint8_t[header.bodyLen];
        if (response.body == nullptr) {
            UBSE_LOG_ERROR << "allocate memory failed";
            return;
        }
        response.freeFunc = [](void* p) {
            delete[] static_cast<uint8_t*>(p);
        };
        if (RecvMsg(fd, response.body, header.bodyLen, DEFAULT_SERVER_RECEIVE_TIMEOUT) != UBSE_OK) {
            delete[] response.body;
            response.body = nullptr;
            UBSE_LOG_ERROR << "receive resp body failed";
            return;
        }
    } else {
        response.body = nullptr;
    }
    // 处理异步回调
    ProcessAsyncCallback(header.clientRequestId, response);
    // 回调处理完成后统一释放消息体，避免body内存泄漏
    if (response.freeFunc != nullptr && response.body != nullptr) {
        response.freeFunc(response.body);
        response.body = nullptr;
    }
}

void UbseUDSServer::HandleWrite(int fd)
{
    std::vector<uint8_t> sendBuffer;
    {
        std::lock_guard<std::mutex> lock(sessionsMutex_);
        auto it = sessions_.find(fd);
        if (it == sessions_.end()) {
            return;
        }
        auto& session = it->second;
        if (session.state != SessionState::READY_TO_WRITE && session.state != SessionState::WRITING) {
            return;
        }
        sendBuffer = std::move(session.writeBuffer);
    }

    if (!sendBuffer.empty() &&
        SendMsg(fd, sendBuffer.data(), sendBuffer.size(), DEFAULT_SERVER_SEND_TIMEOUT) != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to send message";
        CloseSession(fd);
        return;
    }

    bool isShortLink = false;
    bool hasPendingWrite = false;
    {
        std::lock_guard<std::mutex> lock(sessionsMutex_);
        auto it = sessions_.find(fd);
        if (it == sessions_.end()) {
            return;
        }
        auto& session = it->second;
        isShortLink = (session.connType != SessionType::PERSISTENT);
        if (isShortLink) {
            // 记录开始预关闭的时间点
            session.closingStartTime = std::chrono::steady_clock::now();
        } else if (!session.writeBuffer.empty()) {
            hasPendingWrite = true;
        } else {
            session.state = SessionState::CONNECT;
        }
    }
    if (isShortLink) {
        // 短链接预关闭链接
        UBSE_LOG_DEBUG << "Short link " << fd << " pre-closed";
        // 移除session（内部自行加锁，将session移入预关闭队列）
        RemoveSession(fd, true);
        // 强制关闭超时未关闭session
        CheckAndCloseTimeoutSessions();
    } else if (!hasPendingWrite) {
        // 修改epoll事件为只读
        ModifyEpollEvent(epollFd_, fd, EPOLLIN | EPOLLET | EPOLLRDHUP);
    }
}

void UbseUDSServer::HandleRequest(int fd, const UbseRequestHeader& header, const std::vector<uint8_t>& buffer,
                                  const UbseRequestContext& context)
{
    // 调用请求处理器
    UbseRequestMessage request{header, const_cast<uint8_t*>(buffer.data())};
    UbseResponseMessage response{};
    if (requestHandler_) {
        try {
            requestHandler_(request, context);
        } catch (const std::exception& e) {
            // 捕获异常并记录日志
            UBSE_LOG_WARN << "Exception caught=" << e.what() << ", request_id=" << context.requestId;
            response = {{UBSE_ERR_DAEMON_UNREACHABLE, 0}, nullptr};
            auto ret = SendResponse(context.requestId, response);
            if (ret != UBSE_OK) {
                UBSE_LOG_ERROR << "Send response failed";
            }
        }
    } else {
        UBSE_LOG_WARN << "The request handler does not exist";
        response = {{UBSE_ERR_DAEMON_UNREACHABLE, 0}, nullptr};
        auto ret = SendResponse(context.requestId, response);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Send response failed";
        }
    }
}

void UbseUDSServer::CloseSession(int fd)
{
    // 从epoll移除
    RemoveEpollEvent(epollFd_, fd);

    // 移除session
    RemoveSession(fd);

    // 关闭socket
    close(fd);
}

void UbseUDSServer::RegisterHandler(UbseRequestHandler handler)
{
    requestHandler_ = std::move(handler);
}

uint32_t UbseUDSServer::SendResponse(uint64_t requestId, const UbseResponseMessage& response)
{
    auto finalResponse = response;
    // 获取请求ID，同时清理映射，避免clientReqId_无界增长导致内存耗尽
    {
        std::lock_guard<std::mutex> lock(clientReqIdMutex_); // 构造时自动加锁
        auto it = clientReqId_.find(requestId);
        if (it != clientReqId_.end()) {
            finalResponse.header.clientRequestId = it->second;
            clientReqId_.erase(it);
        }
    }

    // 检查响应大小
    if (finalResponse.header.bodyLen > UBSE_MESSAGE_SIZE) {
        UBSE_LOG_WARN << "Response size " << finalResponse.header.bodyLen << " exceeds limit.";
        finalResponse = {{UBSE_ERROR_INVAL, 0}, nullptr};
    }

    // 所有响应(含权限拒绝/内部错误/超限改写)的统一收口点: 先按最终状态码通知上层落审计, 再实际发送;
    // 无论连接是否仍在, daemon已对该请求作出决定, 审计不依赖客户端是否收到响应
    NotifyRequestFinished(requestId, finalResponse.header.statusCode);

    int targetFd = -1;

    // 查找请求对应的文件描述符
    {
        std::lock_guard<std::mutex> lock(requestMapMutex_);
        auto it = requestIdToFd_.find(requestId);
        if (it == requestIdToFd_.end()) {
            UBSE_LOG_WARN << "Request ID " << requestId << " not found, response discarded";
            return UBSE_ERR_IPC_CONNECTION_FAILED;
        }
        targetFd = it->second;
        requestIdToFd_.erase(it); // 清理映射
    }

    int fdToClose = -1;
    {
        std::lock_guard<std::mutex> lock(sessionsMutex_);
        auto it = sessions_.find(targetFd);
        if (it == sessions_.end()) {
            UBSE_LOG_WARN << "Connection for request " << requestId << " already closed";
            return UBSE_ERR_IPC_CONNECTION_FAILED;
        }

        auto& session = it->second;
        auto ret = SerializeResponseMessage(finalResponse, session.writeBuffer);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Serialization failed, " << FormatRetCode(ret);
            fdToClose = targetFd;
        } else {
            session.state = SessionState::READY_TO_WRITE;
            // 注册写事件
            if (!ModifyEpollEvent(epollFd_, targetFd, EPOLLIN | EPOLLOUT | EPOLLET | EPOLLRDHUP)) {
                fdToClose = targetFd;
            }
        }
    }
    if (fdToClose != -1) {
        CloseSession(fdToClose);
        return UBSE_ERR_IPC_CONNECTION_FAILED;
    }
    return UBSE_OK;
}

uint8_t UbseUDSServer::GetSlotId(ubse::election::UbseRoleInfo& roleInfo) const
{
    uint8_t slotId = 0;
    SceneType sceneType = GetSceneType();
    if (sceneType == SceneType::AI) {
        return slotId;
    }
    auto ret = ubse::election::UbseGetCurrentNodeInfo(roleInfo);
    if (ret != UBSE_OK) {
        return slotId;
    }
    try {
        uint64_t nodeId = std::stoul(roleInfo.nodeId);
        if (nodeId <= std::numeric_limits<uint8_t>::max()) {
            slotId = static_cast<uint8_t>(nodeId);
        }
    } catch (const std::exception& e) {
        UBSE_LOG_ERROR << "Failed to parse nodeId, " << e.what();
        slotId = 0; // 设置为默认值
    }
    return slotId;
}

// 生成并注册请求ID
uint64_t UbseUDSServer::GenerateAndRegisterRequestId(int fd)
{
    ubse::election::UbseRoleInfo roleInfo{};
    uint8_t slotId = GetSlotId(roleInfo);
    const int maxRetries = 3;
    int retryCount = 0;
    uint64_t requestId{};
    std::lock_guard<std::mutex> lock(requestMapMutex_);
    do {
        requestId = requestIdUtil_.GenerateRequestId(slotId);
        // 检查是否已存在
        if (requestIdToFd_.find(requestId) == requestIdToFd_.end()) {
            // 不存在，可以插入
            requestIdToFd_[requestId] = fd;
            break; // 跳出循环
        }
        retryCount++;
        // 重试次数过多，返回0表示生成失败
        if (retryCount >= maxRetries) {
            UBSE_LOG_ERROR << "Failed to generate unique requestId after " << maxRetries << " attempts";
            return 0;
        }
    } while (true);
    return requestId;
}

uint32_t UbseUDSServer::SendReq(int fd, UbseRequestMessage requestMessage, void* ctx, UbseAsyncResponseHandler handler)
{
    std::vector<uint8_t> buffer;
    requestMessage.header.clientRequestId = RandomId();
    auto sendRet = SerializeRequestMessage(requestMessage, buffer);
    if (sendRet != UBSE_OK) {
        UBSE_LOG_ERROR << "req moduleCode=" << requestMessage.header.moduleCode
                       << ", opCode=" << requestMessage.header.opCode << "serialize req msg failed, "
                       << FormatRetCode(sendRet);
        return sendRet;
    }
    RegisterLongLinkAsyncCallback(requestMessage.header.clientRequestId, {handler, ctx});
    UBSE_LOG_INFO << "start to req moduleCode=" << requestMessage.header.moduleCode
                  << ", opCode=" << requestMessage.header.opCode << "fd=" << fd;
    for (size_t i = 0; i < SEND_RETRY_TIMES; i++) {
        sendRet = SendMsg(fd, buffer.data(), buffer.size(), DEFAULT_SEND_TIMEOUT);
        if (sendRet == UBSE_OK) {
            break;
        }
        if (errno == EPIPE || errno == ECONNRESET) {
            UBSE_LOG_ERROR << "req moduleCode=" << requestMessage.header.moduleCode
                           << ", opCode=" << requestMessage.header.opCode << "fd=" << fd
                           << " send failed, socket already close";
            clientMapMutex_.lock();
            auto iter = clientMap_.find({requestMessage.header.moduleCode, requestMessage.header.opCode});
            if (iter != clientMap_.end()) {
                iter->second.erase(fd);
            }
            clientMapMutex_.unlock();
            break;
        }
        UBSE_LOG_ERROR << "req moduleCode=" << requestMessage.header.moduleCode
                       << ", opCode=" << requestMessage.header.opCode << "fd=" << fd << " send failed, "
                       << FormatRetCode(sendRet) << ", will retry.";
        sleep(SEND_RETRY_DURATION);
    }
    if (sendRet != UBSE_OK) {
        UBSE_LOG_ERROR << "req moduleCode=" << requestMessage.header.moduleCode
                       << ", opCode=" << requestMessage.header.opCode << "fd=" << fd << " send failed, "
                       << FormatRetCode(sendRet);
    } else {
        UBSE_LOG_DEBUG << "req moduleCode=" << requestMessage.header.moduleCode
                       << ", opCode=" << requestMessage.header.opCode << "fd=" << fd << " send success.";
    }
    return sendRet;
}

uint32_t UbseUDSServer::AsyncSendLongLink(UbseRequestMessage requestMessage, const UbseClientInfo& clientInfo,
                                          void* ctx, UbseAsyncResponseHandler handler, std::vector<uint64_t>& reqList)
{
    UBSE_LOG_DEBUG << "req moduleCode=" << requestMessage.header.moduleCode
                   << ", opCode=" << requestMessage.header.opCode;
    if (requestMessage.header.bodyLen > UBSE_MESSAGE_SIZE) {
        UBSE_LOG_ERROR << "req moduleCode=" << requestMessage.header.moduleCode
                       << ", opCode=" << requestMessage.header.opCode << "msg body to large";
        return UBSE_ERROR_INVAL;
    }
    uint32_t ret = UBSE_OK;
    clientMapMutex_.lock();
    std::unordered_set fds = clientMap_[{requestMessage.header.moduleCode, requestMessage.header.opCode}];
    clientMapMutex_.unlock();
    for (auto fd : fds) {
        UbseClientInfo peerClientInfo{};
        if (!GetClientInfoByFd(fd, peerClientInfo)) {
            UBSE_LOG_WARN << "GetClientInfoByFd failed for fd=" << fd << ", skip sending.";
            continue;
        }
        auto sendRet = SendReq(fd, requestMessage, ctx, handler);
        if (sendRet != UBSE_OK) {
            UBSE_LOG_ERROR << "req moduleCode=" << requestMessage.header.moduleCode
                           << ", opCode=" << requestMessage.header.opCode << "fd=" << fd << " send failed, "
                           << FormatRetCode(sendRet);
            ret |= sendRet;
        } else {
            reqList.push_back(requestMessage.header.clientRequestId);
        }
    }
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "req moduleCode=" << requestMessage.header.moduleCode
                       << ", opCode=" << requestMessage.header.opCode << " send failed, " << FormatRetCode(ret);
    }
    return ret;
}

void UbseUDSServer::RegisterLongLinkAsyncCallback(uint64_t reqId, UbseAsyncCallBack callBack)
{
    std::lock_guard<std::mutex> lock(asyncCallbackMutex_);
    asyncCallback_[reqId] = std::move(callBack);
}

bool UbseUDSServer::AddPendingSession(int fd)
{
    // 获取客户端凭证
    UbseClientInfo clientInfo{};
    if (!GetClientCredentials(fd, clientInfo)) {
        UBSE_LOG_ERROR << "Reject connection: getsockopt(SO_PEERCRED) failed.";
        return false;
    }
    // 创建新会话
    std::lock_guard<std::mutex> lock(sessionsMutex_);
    if (totalPending_ + globalPersistent_ + globalTransient_ >=
        config_.maxPersistentConnections + config_.maxTransientConnections) {
        UBSE_LOG_ERROR << "Reject connection: too many sessions.";
        return false;
    }
    sessions_[fd] = ClientSession{.fd = fd,
                                  .clientInfo = clientInfo,
                                  .connType = SessionType::PENDING,
                                  .state = SessionState::CONNECT,
                                  .readBuffer = std::vector<uint8_t>(sizeof(UbseRequestHeader)), // 准备读取头部
                                  .writeBuffer = {}};
    totalPending_++;
    UBSE_LOG_DEBUG << "New connection: fd=" << fd << ", uid=" << clientInfo.uid;
    return true;
}

bool UbseUDSServer::UpgradeSession(int fd, bool isPersistent)
{
    std::lock_guard<std::mutex> lock(sessionsMutex_);
    auto it = sessions_.find(fd);
    if (it == sessions_.end()) {
        return false;
    }

    auto& session = it->second;
    const SessionType targetType = isPersistent ? SessionType::PERSISTENT : SessionType::TRANSIENT;
    if (session.connType == targetType) {
        return true;
    }
    if (session.connType != SessionType::PENDING) {
        UBSE_LOG_ERROR << "Invalid session upgrade: fd=" << fd << ", currentType=" << static_cast<int>(session.connType)
                       << ", targetType=" << static_cast<int>(targetType);
        return false;
    }

    uid_t uid = session.clientInfo.uid;

    if (isPersistent) {
        if (globalPersistent_ >= config_.maxPersistentConnections ||
            userStats_[uid].persistentCount >= config_.maxPersistentConnectionsPerUser) {
            UBSE_LOG_ERROR << "Upgrade to persistent failed: limit reached"
                           << ", fd=" << fd << ", uid=" << uid;
            return false;
        }
        globalPersistent_++;
        userStats_[uid].persistentCount++;
        session.connType = SessionType::PERSISTENT;
    } else {
        if (globalTransient_ >= config_.maxTransientConnections ||
            userStats_[uid].transientCount >= config_.maxTransientConnectionsPerUser) {
            UBSE_LOG_ERROR << "Upgrade to transient failed: limit reached"
                           << ", fd=" << fd << ", uid=" << uid;
            return false;
        }
        globalTransient_++;
        userStats_[uid].transientCount++;
        session.connType = SessionType::TRANSIENT;
    }

    totalPending_--;
    UBSE_LOG_DEBUG << "Session upgraded: fd=" << fd << ", uid=" << uid
                   << ", connType=" << static_cast<int>(session.connType);
    return true;
}

void UbseUDSServer::RemoveSession(int fd, bool isPreClosing)
{
    std::lock_guard<std::mutex> lock(sessionsMutex_);
    // 从预关闭队列中清除
    auto it = preClosingSessions_.find(fd);
    if (it != preClosingSessions_.end()) {
        preClosingSessions_.erase(it);
    }
    it = sessions_.find(fd);
    if (it == sessions_.end()) {
        return;
    }

    auto& session = it->second;
    session.state = SessionState::CLOSING;
    if (session.connType == SessionType::PENDING) {
        totalPending_--;
        UBSE_LOG_DEBUG << "Pending connection closed, fd=" << fd;
    } else if (session.connType == SessionType::PERSISTENT) {
        globalPersistent_--;
        userStats_[session.clientInfo.uid].persistentCount--;
        UBSE_LOG_DEBUG << "Persistent connection closed, fd=" << fd;
    } else {
        globalTransient_--;
        userStats_[session.clientInfo.uid].transientCount--;
        UBSE_LOG_DEBUG << "Transient connection closed, fd=" << fd;
    }

    // 清理 map
    if (userStats_[session.clientInfo.uid].persistentCount == 0 &&
        userStats_[session.clientInfo.uid].transientCount == 0) {
        userStats_.erase(session.clientInfo.uid);
    }
    if (isPreClosing) {
        preClosingSessions_[fd] = std::move(it->second);
    }
    sessions_.erase(it);
    UBSE_LOG_DEBUG << "Total active connections=" << sessions_.size() << ", pending connections=" << totalPending_
                   << ", persistent connections=" << globalPersistent_
                   << ", transient connections=" << globalTransient_;
}

bool UbseUDSServer::GetClientInfoByFd(int fd, UbseClientInfo& clientInfo)
{
    std::lock_guard<std::mutex> lock(sessionsMutex_);
    auto it = sessions_.find(fd);
    if (it == sessions_.end()) {
        return false;
    }
    clientInfo = it->second.clientInfo;
    return true;
}

} // namespace ubse::ipc
