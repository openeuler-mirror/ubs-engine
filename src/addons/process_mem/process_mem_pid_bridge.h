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

#ifndef PROCESS_MEM_PID_BRIDGE_H
#define PROCESS_MEM_PID_BRIDGE_H
#include <array>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "ubse_def.h"
#include "ubse_mem_controller.h"
#include "mp_smap_module.h"
#include "process_mem_pid_manager_def.h"

namespace process_mem::pid::bridge {
// smap 进程配置查询接口 inLen 上限为 300, 查询时固定传入该大小
constexpr int kSmapQueryInLen = 300;
using MigrateOut = std::function<int(const std::vector<mempooling::smap::MigrateOutPayload>&, int)>;
using Remove = std::function<int(const uint16_t, const std::vector<pid_t>&, int)>;
using NoMigrateBack = std::function<uint32_t(const std::string&)>;
using RemoteToRemote = std::function<int(const mempooling::smap::MigrateEscapeMsg&)>;
using ProcessConfigQuery = std::function<int(int, mempooling::smap::ProcessPayload*, int, int*)>;

class ProcessMemPidBridge {
public:
    // 同 pid 的迁出/迁回/归还串行化: smap migrateOut payload 为全量预期迁出声明,
    // 借出、被动归还、再平衡、对账并发下发会互相覆盖导致账实不符
    static std::mutex& GetPidOpMutex(pid_t pid)
    {
        return pidOpMutexes_[static_cast<size_t>(pid) % kPidOpMutexNum];
    }

    static uint32_t Init();
    static uint32_t UnInit();

    static uint32_t RegisterConfigIpcHandlers();

    static uint32_t MemoryReturn(const std::string& name);

    // 类式注册归还请求 RPC 处理器(实现位于 process_mem_pid_return_rpc.cpp), Handle 经 ctx->GetDstId()
    // 取发送方节点Id供中继/目标侧校验; 拆到独立源文件以隔离 framework com 框架依赖
    static uint32_t RegisterProcessMemReturnRpc();

    // 全量下发: smap 约束同一 pid 只能有一个 payload, 多源组按 dest 汇总进同一 inner[](全部组同源
    // 才指定 srcNid, 否则 -1); 不做增量; 迁回 = 对应 dest 迁出量置 0(迁出即迁回); 空 groups 拒绝下发
    static int MigrateOutToNumas(pid_t pid, const def::MigrateOutGroups& groups, const std::string& logCtx = {});

    static uint32_t SendReturnRequestToNode(const std::string& nodeId,
                                            const std::vector<def::ReturnRequestItem>& items);

    // peerNodeId 为 RPC 框架解析的发送方节点Id(TLS场景由证书绑定), 供归还请求中继/目标侧校验
    static void ProcessMemReturnRequestHandler(const UbseByteBuffer& req, UbseByteBuffer& resp,
                                               const std::string& peerNodeId);

    inline static MigrateOut rmrsMigrateOut;
    inline static Remove rmrsRemove;
    inline static NoMigrateBack rmrsFreeWithMigrate;
    inline static RemoteToRemote rmrsRemoteToRemote;
    inline static ProcessConfigQuery rmrsProcessConfigQuery;
    inline static void* memPoolingHandle = nullptr;

private:
    static constexpr uint32_t kPidOpMutexNum = 64;
    inline static std::array<std::mutex, kPidOpMutexNum> pidOpMutexes_{};
};
} // namespace process_mem::pid::bridge
#endif
