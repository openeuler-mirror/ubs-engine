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

#ifndef UBSE_IPC_SERVER_H
#define UBSE_IPC_SERVER_H

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "ubse_api_server.h"
#include "ubse_map_util.h"
#include "ubse_uds_server.h"

namespace ubse::ipc {
using api::server::SendResponse;
using api::server::UbseClientInfo;
using api::server::UbseIpcHandler;
using api::server::UbseIpcMessage;
using api::server::UbseRequestContext;

using UbseIpcHandlerMap = ubse::utils::PairMap<uint16_t, uint16_t, UbseIpcHandler>;

class UbseIpcServer {
public:
    explicit UbseIpcServer(const UbseUDSConfig& config);

    ~UbseIpcServer();

    /* *
     * @brief 启动IPC服务器
     */
    uint32_t Start();

    /* *
     * @brief 停止IPC服务器
     */
    void Stop();

    /* *
     * @brief 注册请求处理器

     * @param moduleCode 模块代码
     * @param opCode 操作代码
     * @param handler 请求处理函数
     */
    uint32_t RegisterHandler(uint16_t moduleCode, uint16_t opCode, UbseIpcHandler handler);

    /* *
     * @brief 发送响应
     * @param statusCode 状态码
     * @param response 响应消息
     * @return
     */
    uint32_t SendResponse(uint32_t statusCode, uint64_t requestId, UbseIpcMessage& response);

    /**
     * 服务端发送异步消息；
     * @param requestMessage [in] 请求
     * @param clientInfo [in] 身份信息
     * @param ctx [in] 请求上下文
     * @param handler [in] 异步回调
     * @param reqList [out] 服务端请求列表
     * @return
     */
    uint32_t AsyncSendLongLink(UbseRequestMessage requestMessage, const UbseClientInfo& clientInfo, void* ctx,
                               UbseAsyncResponseHandler handler, std::vector<uint64_t>& reqList);

private:
    // 请求级审计上下文: 传输层受理(权限校验之前)即暂存, 请求以任何状态码收口时落审计
    // 去重权归daemon: 不采信客户端任何"已审计"声明; handler返回值不代表最终结果
    // (异步接口或handler内部直接回错误响应时handlerRet仍可能为UBSE_OK)
    // cmd: 调用方为CLI(ubsectl)时为内核视角(/proc)的命令行, 其余为空; 一个来源只落一条记录,
    // CLI命令不再自行上报执行记录, 由本记录统一承载
    struct IpcAuditContext {
        uint16_t moduleCode;
        uint16_t opCode;
        uint64_t requestId;
        uint32_t uid;
        int32_t pid;
        uint32_t bodyLen;
        std::string cmd;
        std::chrono::steady_clock::time_point acceptedAt;
    };
    // CLI来源聚合: 同一CLI进程(同pid)连续的IPC调用(含分页查询)合并为一条[ubsectl]记录, 一条命令一条记录;
    // 该进程空闲超过AUDIT_CLI_IDLE_MS由扫描线程落盘, 服务停止时全部落盘
    struct CliAuditAggregate {
        IpcAuditContext first; // 首个调用: api/module/opCode/requestId/bodyLen按单条记录格式输出
        std::map<std::string, uint32_t> calls; // 接口名 -> 调用次数
        uint32_t failedCalls{0};
        int firstErrCode{0};
        std::chrono::steady_clock::time_point lastFinishedAt;
    };
    void StashAuditContext(const UbseRequestHeader& header, const UbseRequestContext& context);
    void AuditResponse(uint64_t requestId, uint32_t statusCode);
    void WriteAuditRecord(const IpcAuditContext& auditContext, uint32_t statusCode) const;
    static std::string IpcAuditFields(const IpcAuditContext& auditContext);
    void AggregateCliRecord(const IpcAuditContext& auditContext, uint32_t statusCode);
    void WriteCliAggregate(const CliAuditAggregate& aggregate) const;
    // CLI聚合落盘: flushAll为true时全部落盘(服务停止), 否则仅落盘空闲超过AUDIT_CLI_IDLE_MS的聚合
    void FlushCliAggregates(bool flushAll);
    void AuditRejectedRequest(const UbseRequestHeader& header, const UbseClientInfo& clientInfo,
                              uint32_t statusCode) const;
    // 超时收口: 已受理但长期未收口的请求(handler卡死等)按处理超时落审计后清理; 同时落盘空闲的CLI聚合
    void CloseTimedOutAuditContexts();
    // 停止兜底: 服务停止时已受理但未收口的请求(排队中/执行中未回包)按statusCode收口, 保证已受理请求均有审计
    void ClosePendingAuditContexts(uint32_t statusCode);
    // 独立低频线程周期执行超时收口(框架timer库加入本目标会改变UT的静态库链接顺序, 故不依赖)
    void AuditTimeoutSweepLoop();
    void StopAuditTimeoutSweep();
    std::mutex auditMutex_{};
    std::unordered_map<uint64_t, IpcAuditContext> auditContextMap_{};
    std::map<int32_t, CliAuditAggregate> cliAggregates_{}; // pid -> 聚合, 受auditMutex_保护
    std::mutex sweepMutex_{};
    std::condition_variable sweepCv_{};
    bool sweepStop_{false};
    std::thread sweepThread_;

    std::unique_ptr<UbseUDSServer> server_;
    std::mutex handlersMutex_{};
    UbseIpcHandlerMap apiInterfaceMap_{};
    void HandleRequest(const UbseRequestMessage& request, const UbseRequestContext& context);
};
} // namespace ubse::ipc
#endif // UBSE_IPC_SERVER_H
