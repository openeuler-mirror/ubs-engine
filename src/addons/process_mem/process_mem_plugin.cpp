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
#include "process_mem_plugin.h"

#include <cstring>

#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_mem_scheduler_ext.h"
#include "process_mem_pid_bridge.h"
#include "process_mem_pid_decision.h"

UBSE_DEFINE_THIS_MODULE("process_mem");

namespace process_mem::decision {
namespace {

// 压力评分权重: 高于同平面权重(0.1), 用于把借出方压力量抬到平衡评分之上;
// 固定常量不新增配置项, 调权需改代码重编
constexpr double PRESSURE_SCORE_WEIGHT = 0.3;

// 本插件 moduleCode: 采集载荷与决策侧读取共用同一键
uint16_t g_moduleCode = 0;

// 阈值按 NUMA MemTotal 占节点总内存比例切分, 与本地被动归还判定口径一致
uint64_t CalcNumaThresholdBytes(uint64_t thresholdBytes, const UbseSchedExtLenderNumaInput& numa)
{
    if (numa.nodeTotalKb == 0) {
        return 0;
    }
    __uint128_t share = static_cast<__uint128_t>(thresholdBytes) * numa.numaTotalKb / numa.nodeTotalKb;
    return static_cast<uint64_t>(share);
}

// 空闲量低于本 NUMA 压力阈值时, 缺口即需要预留、不得再借出的字节数
uint64_t CalcNumaReserveGap(const UbseSchedExtLenderNumaInput& numa)
{
    uint64_t threshold = ProcessMemPidDecision::GetInstance().GetPressingThresholdBytes();
    uint64_t needReserve = CalcNumaThresholdBytes(threshold, numa);
    uint64_t numaFreeBytes = numa.numaFreeKb > UINT64_MAX / 1024 ? UINT64_MAX : numa.numaFreeKb * 1024;
    return numaFreeBytes < needReserve ? needReserve - numaFreeBytes : 0;
}

// 采集侧: 压力缺口编码为不透明载荷随节点信息上报, ubse 只透传, 决策侧按 moduleCode 读回
uint32_t ProcessMemNumaPayload(void* ctx, const UbseSchedExtLenderNumaInput* numa, char* buf, size_t bufLen)
{
    (void)ctx;
    if (numa == nullptr || buf == nullptr || bufLen < sizeof(uint64_t)) {
        return 0;
    }
    uint64_t gap = CalcNumaReserveGap(*numa);
    if (gap == 0) {
        return 0;
    }
    std::memcpy(buf, &gap, sizeof(gap));
    return static_cast<uint32_t>(sizeof(gap));
}

// 决策侧: 从 NUMA 视图的插件指标中读回本插件采集的压力缺口
uint64_t GetNumaReserveGap(const UbseSchedExtNumaView& numa)
{
    for (size_t i = 0; i < numa.metricCount; ++i) {
        const auto& metric = numa.metrics[i];
        if (metric.moduleCode != g_moduleCode || metric.payload == nullptr || metric.payloadLen != sizeof(uint64_t)) {
            continue;
        }
        uint64_t gap = 0;
        std::memcpy(&gap, metric.payload, sizeof(gap));
        return gap;
    }
    return 0;
}

// cost = 预留缺口 / (总缺口 + 空闲), 越接近压力线的 socket 代价越高。
// 口径说明: 分子 reserve 由采集侧 numaFreeKb(节点 MemFree)折算, 分母 free 是可借出池
// memFree(buddy/hugepage 换算), 两者在 hugepage 部署下不同源, 公式是启发式近似而非精确容量判定
int ProcessMemPressureScore(void* ctx, const UbseSchedExtRequestView* request, const UbseSchedExtSocketView* socket,
                            double* cost, char* reason, size_t reasonLen)
{
    (void)ctx;
    (void)request;
    (void)reason;
    (void)reasonLen;
    if (socket == nullptr || cost == nullptr || socket->numas == nullptr || socket->numaCount == 0) {
        return UBSE_SCHED_EXT_OK;
    }
    uint64_t reserve = 0;
    uint64_t free = 0;
    for (size_t i = 0; i < socket->numaCount; ++i) {
        reserve += GetNumaReserveGap(socket->numas[i]);
        free += socket->numas[i].memFree;
    }
    *cost = reserve == 0 ? 0.0 : static_cast<double>(reserve) / static_cast<double>(reserve + free);
    return UBSE_SCHED_EXT_OK;
}

// 单 NUMA 压力代价: 缺口 / (缺口 + 本 NUMA 空闲), 越高越先被排后, 影响 socket 内 NUMA 选择顺序。
// 口径说明: 分子 gap 按节点 MemFree 采集(numaFreeKb)折算, 分母 numa->memFree 是可借出池,
// 与 gap 不同源, 公式是"缺口/(缺口+空闲)"的启发式近似而非精确容量判定
int ProcessMemNumaScore(void* ctx, const UbseSchedExtRequestView* request, const UbseSchedExtSocketView* socket,
                        const UbseSchedExtNumaView* numa, double* cost, char* reason, size_t reasonLen)
{
    (void)ctx;
    (void)request;
    (void)socket;
    (void)reason;
    (void)reasonLen;
    if (numa == nullptr || cost == nullptr) {
        return UBSE_SCHED_EXT_OK;
    }
    uint64_t gap = GetNumaReserveGap(*numa);
    *cost = gap == 0 ? 0.0 : static_cast<double>(gap) / static_cast<double>(gap + numa->memFree);
    return UBSE_SCHED_EXT_OK;
}

void RegisterSchedExtCallbacks(uint16_t modCode)
{
    g_moduleCode = modCode;
    auto ret = UbseSchedExtRegisterNumaPayload(modCode, ProcessMemNumaPayload, nullptr);
    if (ret != UBSE_SCHED_EXT_OK) {
        UBSE_LOG_WARN << "[process_mem] register numa payload provider failed, ret=" << ret;
    }
    ret = UbseSchedExtRegisterScore(modCode, kProcessMemPressureScoreName, PRESSURE_SCORE_WEIGHT,
                                    ProcessMemPressureScore, nullptr);
    if (ret != UBSE_SCHED_EXT_OK) {
        UBSE_LOG_WARN << "[process_mem] register pressure score failed, ret=" << ret;
    }
    ret = UbseSchedExtRegisterNumaScore(modCode, kProcessMemNumaScoreName, PRESSURE_SCORE_WEIGHT, ProcessMemNumaScore,
                                        nullptr);
    if (ret != UBSE_SCHED_EXT_OK) {
        UBSE_LOG_WARN << "[process_mem] register numa pressure score failed, ret=" << ret;
    }
}

} // namespace
} // namespace process_mem::decision

uint32_t UbsePluginInit(uint16_t modCode)
{
    auto ret = process_mem::pid::bridge::ProcessMemPidBridge::Init();
    if (ret != UBSE_OK) {
        return ret;
    }
    process_mem::decision::RegisterSchedExtCallbacks(modCode);
    return UBSE_OK;
}

void UbsePluginDeInit()
{
    process_mem::pid::bridge::ProcessMemPidBridge::UnInit();
    return;
}
