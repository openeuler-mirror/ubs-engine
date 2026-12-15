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

#include <atomic>
#include <chrono>
#include <csignal>
#include <iostream>
#include <thread>

#include "ubse_common_def.h"
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_logger_audit.h"
#include "ubse_timer.h"

namespace ubse {
using namespace ubse::context;
using namespace ubse::log;

UbseContext& g_ubseContext = UbseContext::GetInstance();

static_assert(std::atomic<bool>::is_always_lock_free);
static_assert(std::atomic<int>::is_always_lock_free);
static std::atomic<int> g_stopSignal{0};

void SignalHandler(int signum)
{
    if (signum == SIGPIPE) {
        return;
    }
    // 信号处理函数只写无锁原子变量，日志和等待线程的唤醒由主线程处理。
    g_stopSignal.store(signum);
    g_globalStop.store(true);
}
} // namespace ubse

using namespace ubse;

int main(int argc, char* argv[])
{
    InitializeAuditFunctions();
    // 注册exit信号,实现优雅退出
    if (signal(SIGINT, SignalHandler) == SIG_ERR) {
        std::cerr << "signal=SIGINT error=register_failed" << std::endl;
        return static_cast<int>(UBSE_ERR_OPERATION_FAILED);
    }
    if (signal(SIGTERM, SignalHandler) == SIG_ERR) {
        std::cerr << "signal=SIGTERM error=register_failed" << std::endl;
        return static_cast<int>(UBSE_ERR_OPERATION_FAILED);
    }
    if (signal(SIGPIPE, SignalHandler) == SIG_ERR) {
        std::cerr << "signal=SIGPIPE error=register_failed" << std::endl;
        return static_cast<int>(UBSE_ERR_OPERATION_FAILED);
    }

    // 启动上下文
    UbseResult ret = g_ubseContext.Run(argc, argv);
    const bool startupFailed = ret != UBSE_OK && !g_globalStop.load();
    if (startupFailed) {
        std::cerr << "UbseContext::Run failed" << std::endl;
    } else if (!g_globalStop.load()) {
        std::cout << "ubse service started successfully." << std::endl;
        while (!g_globalStop.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100)); // 100ms
        }
    }
    if (const int signum = g_stopSignal.load(); signum != 0) {
        std::cout << "Received stop signal=" << signum << std::endl;
    }
    // 停止上下文
    g_ubseContext.Stop();
    // 回收timer框架异步拆除线程(模块Stop内的注销可能已触发handlers清空拆除)
    ubse::timer::UbseTimerFrameworkFinalize();
    AuditDestroy();
    if (startupFailed) {
        std::cerr << "ubse service failed to start." << std::endl;
        return static_cast<int>(ret);
    }
    return 0;
}
