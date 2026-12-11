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

#include "ubse_sched_ext_registry.h"

#include <array>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

#include "ubse_logger.h"

namespace ubse::sched_ext {

UBSE_DEFINE_THIS_MODULE("ubse_sched_ext");

SchedExtRegistry& SchedExtRegistry::GetInstance()
{
    static SchedExtRegistry instance;
    return instance;
}

void SchedExtRegistry::BeginModuleInit(uint16_t moduleCode)
{
    // 插件加载是单线程串行路径, 直接覆盖即可; 窗口关闭前不会并发开启第二个窗口
    initingModule_.store(moduleCode, std::memory_order_release);
}

void SchedExtRegistry::EndModuleInit()
{
    initingModule_.store(kNoModuleInit, std::memory_order_release);
}

bool SchedExtRegistry::IsInOwnInitWindow(uint16_t moduleCode) const
{
    const uint16_t owner = initingModule_.load(std::memory_order_acquire);
    if (owner != moduleCode) {
        UBSE_LOG_WARN << "[sched_ext] register rejected, moduleCode=" << moduleCode
                      << " is not the module currently being initialized(owner=" << owner << ")";
        return false;
    }
    return true;
}

uint32_t SchedExtRegistry::RegisterFilter(uint16_t moduleCode, const std::string& name, UbseSchedExtFilterFn fn,
                                          void* ctx)
{
    if (name.empty() || name.size() >= UBSE_SCHED_EXT_NAME_MAX || fn == nullptr || !IsInOwnInitWindow(moduleCode)) {
        return UBSE_SCHED_EXT_INVALID_ARG;
    }
    std::unique_lock<std::shared_mutex> lock(mutex_);
    if (reservedFilterNames_.find(name) != reservedFilterNames_.end()) {
        UBSE_LOG_ERROR << "[sched_ext] filter name reserved by builtin, rejected, name=" << name
                       << ", moduleCode=" << moduleCode;
        return UBSE_SCHED_EXT_NAME_CONFLICT;
    }
    if (filters_.find(name) != filters_.end()) {
        UBSE_LOG_WARN << "[sched_ext] filter name conflict, name=" << name << ", moduleCode=" << moduleCode;
        return UBSE_SCHED_EXT_NAME_CONFLICT;
    }
    auto entry = std::make_shared<ExtFilterEntry>();
    entry->moduleCode = moduleCode;
    entry->name = name;
    entry->fn = fn;
    entry->ctx = ctx;
    filters_[name] = entry;
    UBSE_LOG_INFO << "[sched_ext] filter registered, name=" << name << ", moduleCode=" << moduleCode;
    return UBSE_SCHED_EXT_OK;
}

uint32_t SchedExtRegistry::RegisterScore(uint16_t moduleCode, const std::string& name, double defaultWeight,
                                         UbseSchedExtScoreFn fn, void* ctx)
{
    if (name.empty() || name.size() >= UBSE_SCHED_EXT_NAME_MAX || fn == nullptr || !std::isfinite(defaultWeight) ||
        !IsInOwnInitWindow(moduleCode)) {
        return UBSE_SCHED_EXT_INVALID_ARG;
    }
    std::unique_lock<std::shared_mutex> lock(mutex_);
    if (reservedScoreNames_.find(name) != reservedScoreNames_.end()) {
        UBSE_LOG_ERROR << "[sched_ext] score name reserved by builtin, rejected, name=" << name
                       << ", moduleCode=" << moduleCode;
        return UBSE_SCHED_EXT_NAME_CONFLICT;
    }
    if (scores_.find(name) != scores_.end()) {
        UBSE_LOG_WARN << "[sched_ext] score name conflict, name=" << name << ", moduleCode=" << moduleCode;
        return UBSE_SCHED_EXT_NAME_CONFLICT;
    }
    auto entry = std::make_shared<ExtScoreEntry>();
    entry->moduleCode = moduleCode;
    entry->name = name;
    entry->defaultWeight = defaultWeight;
    entry->fn = fn;
    entry->ctx = ctx;
    scores_[name] = entry;
    UBSE_LOG_INFO << "[sched_ext] score registered, name=" << name << ", moduleCode=" << moduleCode
                  << ", defaultWeight=" << defaultWeight;
    return UBSE_SCHED_EXT_OK;
}

uint32_t SchedExtRegistry::RegisterNumaScore(uint16_t moduleCode, const std::string& name, double defaultWeight,
                                             UbseSchedExtNumaScoreFn fn, void* ctx)
{
    if (name.empty() || name.size() >= UBSE_SCHED_EXT_NAME_MAX || fn == nullptr || !std::isfinite(defaultWeight) ||
        !IsInOwnInitWindow(moduleCode)) {
        return UBSE_SCHED_EXT_INVALID_ARG;
    }
    std::unique_lock<std::shared_mutex> lock(mutex_);
    if (reservedNumaScoreNames_.find(name) != reservedNumaScoreNames_.end()) {
        UBSE_LOG_ERROR << "[sched_ext] numa score name reserved by builtin, rejected, name=" << name
                       << ", moduleCode=" << moduleCode;
        return UBSE_SCHED_EXT_NAME_CONFLICT;
    }
    if (numaScores_.find(name) != numaScores_.end()) {
        UBSE_LOG_WARN << "[sched_ext] numa score name conflict, name=" << name << ", moduleCode=" << moduleCode;
        return UBSE_SCHED_EXT_NAME_CONFLICT;
    }
    auto entry = std::make_shared<ExtNumaScoreEntry>();
    entry->moduleCode = moduleCode;
    entry->name = name;
    entry->defaultWeight = defaultWeight;
    entry->fn = fn;
    entry->ctx = ctx;
    numaScores_[name] = entry;
    UBSE_LOG_INFO << "[sched_ext] numa score registered, name=" << name << ", moduleCode=" << moduleCode
                  << ", defaultWeight=" << defaultWeight;
    return UBSE_SCHED_EXT_OK;
}

uint32_t SchedExtRegistry::RegisterNumaPayload(uint16_t moduleCode, UbseSchedExtNumaPayloadFn fn, void* ctx)
{
    if (moduleCode == 0 || fn == nullptr || !IsInOwnInitWindow(moduleCode)) {
        return UBSE_SCHED_EXT_INVALID_ARG;
    }
    std::unique_lock<std::shared_mutex> lock(mutex_);
    // 同一模块重复注册覆盖旧回调(进程重启/热加载场景)
    auto entry = std::make_shared<ExtMetricEntry>();
    entry->moduleCode = moduleCode;
    entry->fn = fn;
    entry->ctx = ctx;
    metricProviders_[moduleCode] = entry;
    UBSE_LOG_INFO << "[sched_ext] numa payload provider registered, moduleCode=" << moduleCode;
    return UBSE_SCHED_EXT_OK;
}

void SchedExtRegistry::ReserveFilterName(const std::string& name)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    reservedFilterNames_.insert(name);
}

void SchedExtRegistry::ReserveScoreName(const std::string& name)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    reservedScoreNames_.insert(name);
}

void SchedExtRegistry::ReserveNumaScoreName(const std::string& name)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    reservedNumaScoreNames_.insert(name);
}

uint32_t SchedExtRegistry::UnregisterAll(uint16_t moduleCode)
{
    // 两阶段注销:
    // 阶段1: 仅在全局锁内把目标条目 active 置 false 并从 map 移除(shared_ptr 保活, 无在途引用悬垂),
    //         立即释放全局锁, 避免注销期间注册表整体停摆与锁序反转;
    // 阶段2: 再逐个取 callMutex 写锁等在途回调退出, 保持"函数返回后无在途回调"语义。
    std::vector<std::shared_ptr<ExtFilterEntry>> retiredFilters;
    std::vector<std::shared_ptr<ExtScoreEntry>> retiredScores;
    std::vector<std::shared_ptr<ExtNumaScoreEntry>> retiredNumaScores;
    std::vector<std::shared_ptr<ExtMetricEntry>> retiredMetrics;
    {
        std::unique_lock<std::shared_mutex> lock(mutex_);
        for (auto it = filters_.begin(); it != filters_.end();) {
            if (it->second->moduleCode != moduleCode) {
                ++it;
                continue;
            }
            it->second->active.store(false);
            retiredFilters.push_back(it->second);
            it = filters_.erase(it);
        }
        for (auto it = scores_.begin(); it != scores_.end();) {
            if (it->second->moduleCode != moduleCode) {
                ++it;
                continue;
            }
            it->second->active.store(false);
            retiredScores.push_back(it->second);
            it = scores_.erase(it);
        }
        for (auto it = numaScores_.begin(); it != numaScores_.end();) {
            if (it->second->moduleCode != moduleCode) {
                ++it;
                continue;
            }
            it->second->active.store(false);
            retiredNumaScores.push_back(it->second);
            it = numaScores_.erase(it);
        }
        if (auto it = metricProviders_.find(moduleCode); it != metricProviders_.end()) {
            it->second->active.store(false);
            retiredMetrics.push_back(it->second);
            metricProviders_.erase(it);
        }
    }
    // 阶段2: 等在途回调退出(空写锁体)
    for (const auto& entry : retiredFilters) {
        std::unique_lock<std::shared_mutex> callLock(entry->callMutex);
    }
    for (const auto& entry : retiredScores) {
        std::unique_lock<std::shared_mutex> callLock(entry->callMutex);
    }
    for (const auto& entry : retiredNumaScores) {
        std::unique_lock<std::shared_mutex> callLock(entry->callMutex);
    }
    for (const auto& entry : retiredMetrics) {
        std::unique_lock<std::shared_mutex> callLock(entry->callMutex);
    }
    if (!retiredFilters.empty() || !retiredScores.empty() || !retiredNumaScores.empty() || !retiredMetrics.empty()) {
        UBSE_LOG_INFO << "[sched_ext] unregister all done, moduleCode=" << moduleCode
                      << ", filters=" << retiredFilters.size() << ", scores=" << retiredScores.size()
                      << ", numaScores=" << retiredNumaScores.size() << ", metrics=" << retiredMetrics.size();
    }
    return UBSE_SCHED_EXT_OK;
}

std::shared_ptr<ExtFilterEntry> SchedExtRegistry::FindFilter(const std::string& name) const
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    auto it = filters_.find(name);
    return (it != filters_.end()) ? it->second : nullptr;
}

std::shared_ptr<ExtScoreEntry> SchedExtRegistry::FindScore(const std::string& name) const
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    auto it = scores_.find(name);
    return (it != scores_.end()) ? it->second : nullptr;
}

std::shared_ptr<ExtNumaScoreEntry> SchedExtRegistry::FindNumaScore(const std::string& name) const
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    auto it = numaScores_.find(name);
    return (it != numaScores_.end()) ? it->second : nullptr;
}

std::vector<NumaMetricValue> SchedExtRegistry::QueryNumaMetrics(const UbseSchedExtLenderNumaInput& input) const
{
    std::vector<NumaMetricValue> metrics;
    // 先在锁内快照提供者(shared_ptr 保活), 释放全局锁后再执行插件回调, 避免慢回调阻塞注册/注销
    std::vector<std::shared_ptr<ExtMetricEntry>> snapshot;
    {
        std::shared_lock<std::shared_mutex> lock(mutex_);
        snapshot.reserve(metricProviders_.size());
        for (const auto& [moduleCode, entry] : metricProviders_) {
            snapshot.push_back(entry);
        }
    }
    metrics.reserve(snapshot.size());
    for (const auto& entry : snapshot) {
        std::shared_lock<std::shared_mutex> callLock(entry->callMutex);
        if (!entry->active) {
            continue;
        }
        try {
            std::array<char, UBSE_SCHED_EXT_METRIC_MAX_BYTES> buf{};
            uint32_t len = entry->fn(entry->ctx, &input, buf.data(), buf.size());
            if (len == 0) {
                continue;
            }
            if (len > buf.size()) {
                UBSE_LOG_WARN << "[sched_ext] numa payload too large, moduleCode=" << entry->moduleCode
                              << ", len=" << len;
                continue;
            }
            metrics.push_back({entry->moduleCode, std::string(buf.data(), len)});
        } catch (...) {
            UBSE_LOG_WARN << "[sched_ext] numa payload provider exception, moduleCode=" << entry->moduleCode
                          << ", nodeId=" << (input.nodeId != nullptr ? input.nodeId : "")
                          << ", numaId=" << input.numaId;
        }
    }
    return metrics;
}

} // namespace ubse::sched_ext

using ubse::sched_ext::SchedExtRegistry;

extern "C" uint32_t UbseSchedExtRegisterFilter(uint16_t moduleCode, const char* name, UbseSchedExtFilterFn fn,
                                               void* ctx)
{
    if (name == nullptr || std::strlen(name) == 0 || std::strlen(name) >= UBSE_SCHED_EXT_NAME_MAX) {
        return UBSE_SCHED_EXT_INVALID_ARG;
    }
    return SchedExtRegistry::GetInstance().RegisterFilter(moduleCode, name, fn, ctx);
}

extern "C" uint32_t UbseSchedExtRegisterScore(uint16_t moduleCode, const char* name, double defaultWeight,
                                              UbseSchedExtScoreFn fn, void* ctx)
{
    if (name == nullptr || std::strlen(name) == 0 || std::strlen(name) >= UBSE_SCHED_EXT_NAME_MAX) {
        return UBSE_SCHED_EXT_INVALID_ARG;
    }
    return SchedExtRegistry::GetInstance().RegisterScore(moduleCode, name, defaultWeight, fn, ctx);
}

extern "C" uint32_t UbseSchedExtRegisterNumaScore(uint16_t moduleCode, const char* name, double defaultWeight,
                                                  UbseSchedExtNumaScoreFn fn, void* ctx)
{
    if (name == nullptr || std::strlen(name) == 0 || std::strlen(name) >= UBSE_SCHED_EXT_NAME_MAX) {
        return UBSE_SCHED_EXT_INVALID_ARG;
    }
    return SchedExtRegistry::GetInstance().RegisterNumaScore(moduleCode, name, defaultWeight, fn, ctx);
}

extern "C" uint32_t UbseSchedExtRegisterNumaPayload(uint16_t moduleCode, UbseSchedExtNumaPayloadFn fn, void* ctx)
{
    return SchedExtRegistry::GetInstance().RegisterNumaPayload(moduleCode, fn, ctx);
}

extern "C" uint32_t UbseSchedExtUnregisterAll(uint16_t moduleCode)
{
    return SchedExtRegistry::GetInstance().UnregisterAll(moduleCode);
}
