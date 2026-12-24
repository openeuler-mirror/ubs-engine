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

#ifndef UBSE_UDS_SERVER_H
#define UBSE_UDS_SERVER_H

#include <functional>
#include <map>
#include <random>
#include <string>
#include <unordered_set>

#include "ubse_api_server.h"
#include "ubse_api_server_auth_manager.h"
#include "ubse_api_server_def.h"
#include "ubse_election.h"
#include "ubse_ipc_message.h"
#include "ubse_map_util.h"
#include "ubse_request_id_util.h"
#include "ubse_thread_pool.h"

namespace ubse::ipc {
using api::server::SendResponse;
using api::server::UbseClientInfo;
using api::server::UbseRequestContext;
struct UbseUDSConfig {
    std::string socketPath;
    uint32_t socketPermissions = 0660;
    uint16_t threadPoolSize = 8;
    uint32_t threadPoolQueueSize = 16;
    uint16_t maxTransientConnections = 16;
    uint32_t maxTransientConnectionsPerUser = 8;
    uint32_t maxPersistentConnections = 256;
    uint32_t maxPersistentConnectionsPerUser = 128;
};

// 回调返回后，服务端会立即通过 freeFunc 释放 response.body。
// handler 内不得保存 response.body 指针供回调返回后使用；如需保留数据，请在回调内深拷贝。
using UbseAsyncResponseHandler = std::function<void(void* ctx, const UbseResponseMessage&)>;

struct UbseAsyncCallBack {
    UbseAsyncResponseHandler handler;
    void* ctx;
};

using UbseRequestHandler = std::function<void(const UbseRequestMessage&, const UbseRequestContext&)>;

// 请求生命周期观察者: 让上层在传输层就能对每个请求建立审计上下文并在收口时落账,
// 覆盖权限拒绝/执行器不可用/处理异常等不会进入业务handler的路径(传输层自己不发审计, 保持职责单一)
struct UbseRequestObserver {
    // 请求已受理(requestId已生成, 尚未做权限校验): 上层据此暂存请求上下文
    std::function<void(const UbseRequestHeader&, const UbseRequestContext&)> onAccepted;
    // 请求以statusCode收口(任何响应发出前, 含拒绝/内部错误/连接已断无法回包): 每个requestId至多一次
    std::function<void(uint64_t requestId, uint32_t statusCode)> onFinished;
    // 请求头已解析但无法建立请求上下文即被拒绝(如报文超限), 无requestId
    std::function<void(const UbseRequestHeader&, const UbseClientInfo&, uint32_t statusCode)> onRejected;
};
// 长连接场景下，客户端在建立长连接后，向服务端注册监听的事件；服务端在收到对应的事件后选择fd进行通知;
using UbseIpcLongLinkClientMap = ubse::utils::PairMap<uint16_t, uint16_t, std::unordered_set<int>>;

const uint32_t DEFAULT_SERVER_SEND_TIMEOUT = 5000;    // Default data sending timeout in ms
const uint32_t DEFAULT_SERVER_RECEIVE_TIMEOUT = 5000; // Default data receiving timeout in ms

class UbseUDSServer {
public:
    explicit UbseUDSServer(UbseUDSConfig config);

    virtual ~UbseUDSServer() = default;

    virtual uint32_t Start();

    virtual void Stop();

    uint32_t SendResponse(uint64_t requestId, const UbseResponseMessage& response);

    void RegisterHandler(UbseRequestHandler handler);

    void RegisterRequestObserver(UbseRequestObserver observer);

    uint32_t AsyncSendLongLink(UbseRequestMessage requestMessage, const UbseClientInfo& clientInfo, void* ctx,
                               UbseAsyncResponseHandler handler, std::vector<uint64_t>& reqList);

protected:
    UbseUDSConfig config_;
    int serverFd_ = -1;
    int epollFd_ = -1;

    enum class SessionState
    {
        CONNECT,
        READING,
        PROCESSING,
        READY_TO_WRITE,
        WRITING,
        CLOSING
    };

    enum class SessionType
    {
        PENDING,
        TRANSIENT,
        PERSISTENT
    };

    struct ClientSession {
        int fd;
        UbseClientInfo clientInfo;
        SessionType connType;
        SessionState state;
        std::vector<uint8_t> readBuffer;
        std::vector<uint8_t> writeBuffer;
        std::chrono::steady_clock::time_point closingStartTime;
    };

    virtual uint32_t CreateServerSocket();
    virtual void HandleNewConnection();
    virtual bool GetClientCredentials(int socketFd, UbseClientInfo& info);
    virtual bool CheckRequestPermission(const UbseClientInfo& clientInfo, const UbseRequestHeader& header,
                                        uint64_t requestId);

    std::atomic<bool> running_{false};
    std::thread eventLoopThread_{};
    std::mutex sessionsMutex_;
    std::map<int, ClientSession> sessions_;
    UbseRequestHandler requestHandler_{};
    UbseRequestObserver requestObserver_{};
    std::mutex requestMapMutex_;
    std::unordered_map<uint64_t, int> requestIdToFd_{};
    std::unordered_map<uint64_t, uint64_t> clientReqId_{};
    std::mutex clientReqIdMutex_{};
    UbseIpcLongLinkClientMap clientMap_{};
    std::mutex clientMapMutex_{};
    std::unordered_map<uint64_t, UbseAsyncCallBack> asyncCallback_{};
    std::mutex asyncCallbackMutex_;
    ubse::utils::UbseRequestIdUtil requestIdUtil_{ubse::utils::UbseRequestType::SDK_REQUEST};

    struct UserCount {
        uint32_t transientCount = 0;
        uint32_t persistentCount = 0;
    };

    std::unordered_map<uid_t, UserCount> userStats_;
    uint32_t totalPending_ = 0;
    uint32_t globalTransient_ = 0;
    uint32_t globalPersistent_ = 0;
    std::map<int, ClientSession> preClosingSessions_;

    bool AddPendingSession(int fd);
    bool UpgradeSession(int fd, bool isPersistent = false);
    void RemoveSession(int fd, bool isPreClosing = false);

    static bool AddEpollEvent(int epoll_fd, int fd, uint32_t events);
    static bool ModifyEpollEvent(int epoll_fd, int fd, uint32_t events);
    static void RemoveEpollEvent(int epoll_fd, int fd);

private:
    void EventLoopThread();
    void HandleClientEvent(int fd, uint32_t events);
    void HandleRequest(int fd, const UbseRequestHeader& header, const std::vector<uint8_t>& buffer,
                       const UbseRequestContext& context);
    void CloseSession(int fd);
    void HandleRead(int fd);
    void HandleWrite(int fd);
    uint32_t BindSocket() const;
    uint64_t GenerateAndRegisterRequestId(int fd);
    void RecordClientRequestId(uint64_t requestId, uint64_t clientRequestId);
    void NotifyRequestFinished(uint64_t requestId, uint32_t statusCode);
    void RemoveClientRequestId(uint64_t requestId);
    void SubmitRequestTask(int fd, const UbseRequestHeader& header, std::vector<uint8_t>&& bodyData,
                           const UbseRequestContext& context);
    void ProcessRequest(int fd, const UbseRequestHeader& header, std::vector<uint8_t>&& bodyData);
    void RegisterLongLinkAsyncCallback(uint64_t reqId, UbseAsyncCallBack callBack);

    void HandleRequest(int fd);
    bool GetClientInfoByFd(int fd, UbseClientInfo& clientInfo);
    uint32_t SendReq(int fd, UbseRequestMessage requestMessage, void* ctx, UbseAsyncResponseHandler handler);
    void ReceiveResponse(int fd);
    void ProcessAsyncCallback(uint64_t reqId, const UbseResponseMessage& response);

    void CheckAndCloseTimeoutSessions();
    void HandlePersistentSession(const UbseRequestHeader& header, int fd, uint64_t requestId);
    uint8_t GetSlotId(ubse::election::UbseRoleInfo& roleInfo) const;
};
} // namespace ubse::ipc
#endif // UBSE_UDS_SERVER_H
