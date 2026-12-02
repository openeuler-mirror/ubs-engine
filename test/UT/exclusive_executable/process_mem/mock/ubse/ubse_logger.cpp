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

#include "ubse_logger.h"

#include <map>
#include <mutex>
#include <thread>
#include <vector>
namespace ubse::log {
namespace {
std::mutex gLogMutex;
std::vector<std::string> gLogs;
// 仅保留最近日志, 防长跑用例无界增长; 需断言日志的用例先 MockClearLogs 再触发
constexpr size_t MAX_CAPTURED_LOGS = 100000;

// 真实 UbseLoggerEntry 的析构在头文件内 = default, mock 无法按临时对象析构切分日志;
// 改为全局表按线程保存"拼装中的一条": 本线程下一条日志构造时上一条落盘, 查询/清理时把所有线程的
// 在途日志先落盘。不用 thread_local: 工作线程退出后其缓冲永不落盘会漏采, 残留的缓冲还会串到后续用例
std::map<std::thread::id, std::string> gPendingLogs;

// 调用方需持有 gLogMutex
void PushLogLocked(const std::string& log)
{
    if (!log.empty() && gLogs.size() < MAX_CAPTURED_LOGS) {
        gLogs.push_back(log);
    }
}

// 调用方需持有 gLogMutex
void FlushPendingLogsLocked()
{
    for (const auto& [threadId, log] : gPendingLogs) {
        PushLogLocked(log);
    }
    gPendingLogs.clear();
}

void AppendPendingLog(const std::string& data)
{
    std::lock_guard<std::mutex> lock(gLogMutex);
    gPendingLogs[std::this_thread::get_id()] += data;
}
} // namespace

void MockClearLogs()
{
    std::lock_guard<std::mutex> lock(gLogMutex);
    FlushPendingLogsLocked();
    gLogs.clear();
}

std::vector<std::string> MockGetLogs()
{
    std::lock_guard<std::mutex> lock(gLogMutex);
    FlushPendingLogsLocked();
    return gLogs;
}

bool MockHasLogContaining(const std::string& substr)
{
    std::lock_guard<std::mutex> lock(gLogMutex);
    FlushPendingLogsLocked();
    for (const auto& log : gLogs) {
        if (log.find(substr) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool UbseIsLog(UbseLogLevel level)
{
    return true;
}

bool UbseLog::operator==(UbseLoggerEntry& loggerEntry)
{
    return false;
}

UbseLoggerEntry::UbseLoggerEntry(const char* gModuleName, UbseLogLevel level, const char* file, const char* func,
                                 uint32_t line)
{
    // 一条日志语句开始: 本线程上一条已拼装完整的日志先落盘, 再开始新的一条
    std::lock_guard<std::mutex> lock(gLogMutex);
    auto& pending = gPendingLogs[std::this_thread::get_id()];
    PushLogLocked(pending);
    pending.clear();
}

UbseLoggerEntry& UbseLoggerEntry::operator<<(const std::string& data)
{
    AppendPendingLog(data);
    return *this;
}

UbseLoggerEntry& UbseLoggerEntry::operator<<(uint64_t data)
{
    AppendPendingLog(std::to_string(data));
    return *this;
}

UbseLoggerEntry& UbseLoggerEntry::operator<<(double data)
{
    AppendPendingLog(std::to_string(data));
    return *this;
}

UbseLoggerEntry& UbseLoggerEntry::operator<<(int64_t data)
{
    AppendPendingLog(std::to_string(data));
    return *this;
}

UbseLoggerEntry& UbseLoggerEntry::operator<<(uint32_t data)
{
    AppendPendingLog(std::to_string(data));
    return *this;
}

UbseLoggerEntry& UbseLoggerEntry::operator<<(int32_t data)
{
    AppendPendingLog(std::to_string(data));
    return *this;
}

UbseLoggerEntry& UbseLoggerEntry::operator<<(char data)
{
    AppendPendingLog(std::string(1, data));
    return *this;
}

UbseLoggerEntry& UbseLoggerEntry::operator<<(const char* data)
{
    AppendPendingLog(data);
    return *this;
}

std::string FormatRetCode(uint32_t retCode)
{
    return std::to_string(retCode);
}
} // namespace ubse::log
