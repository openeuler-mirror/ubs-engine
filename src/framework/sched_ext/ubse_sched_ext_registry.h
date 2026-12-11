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

#ifndef UBSE_SCHED_EXT_REGISTRY_H
#define UBSE_SCHED_EXT_REGISTRY_H

#include <atomic>
#include <cstdint>
#include <memory>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ubse_mem_scheduler_ext.h"

namespace ubse::sched_ext {

// 回调条目归注册插件所有: active 仅在持有 callMutex 写锁时置 false,
// 调用方在执行回调期间持读锁, 保证 UnregisterAll 返回后不会再有在途回调。
struct ExtFilterEntry {
    uint16_t moduleCode{0};
    std::string name;
    UbseSchedExtFilterFn fn{nullptr};
    void* ctx{nullptr};
    std::shared_mutex callMutex;
    std::atomic<bool> active{true};
};

struct ExtScoreEntry {
    uint16_t moduleCode{0};
    std::string name;
    double defaultWeight{0.0};
    UbseSchedExtScoreFn fn{nullptr};
    void* ctx{nullptr};
    std::shared_mutex callMutex;
    std::atomic<bool> active{true};
};

// 按 NUMA 评分的回调条目, 与 ExtScoreEntry 同构; 名称寻址, 请求经 extraNumaScoreNames opt-in
struct ExtNumaScoreEntry {
    uint16_t moduleCode{0};
    std::string name;
    double defaultWeight{0.0};
    UbseSchedExtNumaScoreFn fn{nullptr};
    void* ctx{nullptr};
    std::shared_mutex callMutex;
    std::atomic<bool> active{true};
};

// 通用 NUMA 指标条目: 不透明字节载荷随节点信息上报, 核心不解释
struct ExtMetricEntry {
    uint16_t moduleCode{0};
    UbseSchedExtNumaPayloadFn fn{nullptr};
    void* ctx{nullptr};
    std::shared_mutex callMutex;
    std::atomic<bool> active{true};
};

struct NumaMetricValue {
    uint16_t moduleCode{0};
    std::string payload;
};

class SchedExtRegistry {
public:
    static SchedExtRegistry& GetInstance();

    // 插件注册窗口所有权: 插件管理器在调用插件 UbsePluginInit(moduleCode) 前开启、返回后关闭,
    // 窗口内只接受与入参 moduleCode 一致的注册, 插件伪造 moduleCode 即被拒, 保证 dlclose 前
    // UnregisterAll(moduleCode) 必然覆盖该插件全部回调, 不会残留指向已卸载 so 的函数指针
    static constexpr uint16_t kNoModuleInit = 0xFFFF;
    void BeginModuleInit(uint16_t moduleCode);
    void EndModuleInit();

    uint32_t RegisterFilter(uint16_t moduleCode, const std::string& name, UbseSchedExtFilterFn fn, void* ctx);
    uint32_t RegisterScore(uint16_t moduleCode, const std::string& name, double defaultWeight, UbseSchedExtScoreFn fn,
                           void* ctx);
    uint32_t RegisterNumaScore(uint16_t moduleCode, const std::string& name, double defaultWeight,
                               UbseSchedExtNumaScoreFn fn, void* ctx);
    uint32_t RegisterNumaPayload(uint16_t moduleCode, UbseSchedExtNumaPayloadFn fn, void* ctx);
    uint32_t UnregisterAll(uint16_t moduleCode);

    // 预占内置过滤器/评分器/NUMA 评分器名称: 插件注册同名回调返回 NAME_CONFLICT,
    // 避免"注册成功但被内置名遮蔽、永远不生效"的静默失效
    void ReserveFilterName(const std::string& name);
    void ReserveScoreName(const std::string& name);
    void ReserveNumaScoreName(const std::string& name);

    std::shared_ptr<ExtFilterEntry> FindFilter(const std::string& name) const;
    std::shared_ptr<ExtScoreEntry> FindScore(const std::string& name) const;
    std::shared_ptr<ExtNumaScoreEntry> FindNumaScore(const std::string& name) const;
    // 采集本 NUMA 的全部插件指标(跳过回调失败、返回 0 与超长载荷)
    std::vector<NumaMetricValue> QueryNumaMetrics(const UbseSchedExtLenderNumaInput& input) const;

private:
    SchedExtRegistry() = default;

    bool IsInOwnInitWindow(uint16_t moduleCode) const;

    std::atomic<uint16_t> initingModule_{kNoModuleInit};
    mutable std::shared_mutex mutex_;
    std::unordered_map<std::string, std::shared_ptr<ExtFilterEntry>> filters_;
    std::unordered_map<std::string, std::shared_ptr<ExtScoreEntry>> scores_;
    std::unordered_map<std::string, std::shared_ptr<ExtNumaScoreEntry>> numaScores_;
    std::unordered_map<uint16_t, std::shared_ptr<ExtMetricEntry>> metricProviders_;
    std::unordered_set<std::string> reservedFilterNames_;
    std::unordered_set<std::string> reservedScoreNames_;
    std::unordered_set<std::string> reservedNumaScoreNames_;
};

// 注册窗口 RAII: 构造时开启 moduleCode 注册窗口, 析构时关闭, 保证 initFunc 抛异常也能关窗
class ModuleInitGuard {
public:
    explicit ModuleInitGuard(uint16_t moduleCode)
    {
        SchedExtRegistry::GetInstance().BeginModuleInit(moduleCode);
    }
    ~ModuleInitGuard()
    {
        SchedExtRegistry::GetInstance().EndModuleInit();
    }
};

} // namespace ubse::sched_ext

#endif // UBSE_SCHED_EXT_REGISTRY_H
