/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * ubs-engine is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 * http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#ifndef UBSE_HTTP_SERVER_H
#define UBSE_HTTP_SERVER_H
#include <chrono>
#include <deque>
#include <mutex>
#include <unordered_map>
#include "ubse_common_def.h"
#include "ubse_http_common.h"
#include "ubse_secure_buffer.h"
#include "httplib.h"
#include "src/include/cert/ubse_cert_def.h"
namespace ubse::http {
using httplib::Request;
using httplib::Response;
using httplib::Server;
using ubse::common::def::UbseResult;

class UbseHttpServer {
public:
    struct Config {
        std::string name;
        std::string listenAddr;
        uint32_t port{0};
        bool useUds{false};
        std::string udsPath;
        bool useSsl{false};
        cert::UbseCertPaths certPaths; // 证书相关文件路径，由调用方初始化时填写

        // 端口限流配置（0 表示不限流）
        uint32_t rateLimitRps{0}; // 每秒允许的最大请求数

        // 请求等待队列上限（mqr）（0 表示不限制）
        // 作为 httplib::ThreadPool 的等待队列上限（mqr）传入：当所有 worker 忙且队列长度
        // 达到此值时，httplib 调用 shutdown(SHUT_RDWR)+close(fd) 关闭新 accept 的连接（发送
        // FIN；客户端看到 "Empty reply from server"/http_code=000），不进入应用层响应。
        // 仅对北向 TCP 入口生效；UDS 内部通信不受限（始终为 0 = 不限制）。
        uint32_t maxQueuedRequests{0};
    };

    UbseHttpServer(const Config& config);
    ~UbseHttpServer();

    bool Start();

    void Stop();

    void HandleRequest(const httplib::Request& req, httplib::Response& res);

    void RegisterRoute(const std::string& path, const std::string& method, UbseHttpHandlerFunc handler);

    const Config& GetConfig() const
    {
        return config_;
    }

    void GetTcpServerPort(uint32_t& port)
    {
        port = config_.port;
    }

private:
    Config config_;
    std::mutex routesMutex_;
    std::atomic<bool> running_;
    std::unique_ptr<httplib::Server> server_;
    std::thread serverThread_;
    std::unordered_map<std::string, UbseHttpHandlerFunc> routes_;
    utils::SecureBuffer password;

    // 限流相关
    std::mutex rateLimitMutex_;
    std::unordered_map<std::string, std::deque<std::chrono::steady_clock::time_point>> rateLimitWindows_;
    // 上次全表扫描时间点，用于时间门控触发惰性回收，避免不再访问的 IP 条目无界累积
    std::chrono::steady_clock::time_point lastRateLimitSweep_;
    // 上次限流告警时间点，用于告警节流，避免持续攻击时逐请求打日志放大磁盘 I/O
    std::chrono::steady_clock::time_point lastRateLimitWarnTime_;
    static constexpr std::chrono::seconds RATE_LIMIT_SWEEP_INTERVAL{5};
    static constexpr size_t RATE_LIMIT_MAX_IPS = 10000;
    bool IsRateLimited(const httplib::Request& req);

    void TcpRun();

    void UdsRun();

    std::unique_ptr<httplib::SSLServer> CreateSslServer();

    UbseResult ValidateHttpRequest(const httplib::Request& req, UbseHttpRequest& request);

    void BuildResponse(httplib::Response& res, const UbseHttpResponse& response);

    std::string GenerateQueryString(const std::multimap<std::string, std::string>& queryParams);

    static std::string GetParentDirectory(const std::string& path);
};

} // namespace ubse::http

#endif // UBSE_HTTP_SERVER_H