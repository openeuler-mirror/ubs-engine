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

#include <gtest/gtest.h>

#include <securec.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "ubse_error.h"
#include "ubse_ipc_common.h"
#include "src/framework/ipc/client/ubse_sdk_audit_queue.h"

namespace ubse::ut::ipc {
using ubse::ipc::SdkAuditQueue;

namespace {
constexpr auto WAIT_TIMEOUT = std::chrono::seconds(5);

// 假发送器状态: 记录每次发送的线程与接口名, 可控制"进入后阻塞"与"返回失败", 以固定后台线程时序
struct FakeSenderState {
    std::mutex mtx;
    std::condition_variable cv;
    std::vector<std::string> sentNames;
    std::vector<std::thread::id> sentThreads;
    uint32_t entered = 0;      // 进入发送函数的次数(含阻塞中与失败)
    bool blockEntered = false; // 进入后阻塞直至release, 用于固定"后台线程正忙"
    bool release = false;
    bool fail = false;
};

FakeSenderState g_state;

uint32_t FakeSend(const ubse_audit_report_t& report)
{
    std::unique_lock<std::mutex> lock(g_state.mtx);
    ++g_state.entered;
    if (g_state.blockEntered) {
        g_state.cv.wait(lock, []() { return g_state.release; });
    }
    g_state.sentNames.emplace_back(report.interfaceName);
    g_state.sentThreads.push_back(std::this_thread::get_id());
    return g_state.fail ? static_cast<uint32_t>(UBSE_ERR_IPC_CONNECTION_FAILED) : static_cast<uint32_t>(UBSE_OK);
}

void ResetState()
{
    std::lock_guard<std::mutex> lock(g_state.mtx);
    g_state.sentNames.clear();
    g_state.sentThreads.clear();
    g_state.entered = 0;
    g_state.blockEntered = false;
    g_state.release = false;
    g_state.fail = false;
}

uint32_t EnteredCount()
{
    std::lock_guard<std::mutex> lock(g_state.mtx);
    return g_state.entered;
}

size_t SentCount()
{
    std::lock_guard<std::mutex> lock(g_state.mtx);
    return g_state.sentNames.size();
}

// 轮询等待谓词成立, 超时返回false: 由断言报告失败而非用例挂死
template <typename Pred>
bool WaitUntil(Pred pred)
{
    auto deadline = std::chrono::steady_clock::now() + WAIT_TIMEOUT;
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return pred();
}

void ReleaseSender()
{
    {
        std::lock_guard<std::mutex> lock(g_state.mtx);
        g_state.release = true;
    }
    g_state.cv.notify_all();
}

ubse_audit_report_t MakeReport(const std::string& name)
{
    ubse_audit_report_t report{};
    (void)strncpy_s(report.interfaceName, sizeof(report.interfaceName), name.c_str(), name.length());
    return report;
}
} // namespace

// Stop返回前队列必须排空: 已入队报文全部按FIFO送达, 且发送均发生在同一后台线程
TEST(TestUbseSdkAuditQueue, StopDrainsQueuedReportsInOrder)
{
    ResetState();
    SdkAuditQueue queue(FakeSend, 8);
    for (int i = 0; i < 5; ++i) {
        queue.Enqueue(MakeReport("r" + std::to_string(i)));
    }
    queue.Stop();
    EXPECT_EQ(queue.DroppedCount(), 0u);
    std::lock_guard<std::mutex> lock(g_state.mtx);
    ASSERT_EQ(g_state.sentNames.size(), 5u);
    for (size_t i = 0; i < g_state.sentNames.size(); ++i) {
        EXPECT_EQ(g_state.sentNames[i], "r" + std::to_string(i));
    }
    ASSERT_EQ(g_state.sentThreads.size(), 5u);
    EXPECT_NE(g_state.sentThreads[0], std::this_thread::get_id()); // 发送不在入队线程
    for (const auto& threadId : g_state.sentThreads) {
        EXPECT_EQ(threadId, g_state.sentThreads[0]); // 单后台线程串行发送
    }
}

// 队列有界: 后台线程阻塞期间超出上限的报文被丢弃并计数, 不阻塞入队方
TEST(TestUbseSdkAuditQueue, QueueFullDropsAndCounts)
{
    ResetState();
    {
        std::lock_guard<std::mutex> lock(g_state.mtx);
        g_state.blockEntered = true;
    }
    SdkAuditQueue queue(FakeSend, 4);
    queue.Enqueue(MakeReport("inflight"));
    // 等后台线程取走首条并阻塞在发送函数: 此刻1条在途, 队列为空
    ASSERT_TRUE(WaitUntil([]() { return EnteredCount() == 1; }));
    for (int i = 0; i < 4; ++i) {
        queue.Enqueue(MakeReport("q" + std::to_string(i)));
        EXPECT_EQ(queue.DroppedCount(), 0u);
    }
    for (int i = 0; i < 3; ++i) {
        queue.Enqueue(MakeReport("overflow" + std::to_string(i)));
    }
    EXPECT_EQ(queue.DroppedCount(), 3u);
    ReleaseSender();
    queue.Stop();
    EXPECT_EQ(SentCount(), 5u); // 1条在途 + 4条排队
    EXPECT_EQ(queue.DroppedCount(), 3u);
}

// 停止阶段发送失败: 余下报文直接丢弃计数, 不再逐条发送, 保证Stop有界返回
TEST(TestUbseSdkAuditQueue, SendFailureWhileStoppingDropsRemaining)
{
    ResetState();
    {
        std::lock_guard<std::mutex> lock(g_state.mtx);
        g_state.blockEntered = true;
        g_state.fail = true;
    }
    SdkAuditQueue queue(FakeSend, 4096);
    queue.Enqueue(MakeReport("inflight"));
    ASSERT_TRUE(WaitUntil([]() { return EnteredCount() == 1; }));
    // 另起线程执行Stop: 置停止标志后阻塞等待后台线程退出
    std::thread stopper([&queue]() { queue.Stop(); });
    // 以入队探测停止标志已生效: 停止后入队即丢弃
    size_t probes = 0;
    while (queue.DroppedCount() == 0) {
        queue.Enqueue(MakeReport("probe"));
        ++probes;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ReleaseSender();
    stopper.join();
    // 仅在途的1条进入发送(失败); 其余探测报文(已入队的probes-1条与被丢弃的1条)全部计入丢弃
    EXPECT_EQ(EnteredCount(), 1u);
    EXPECT_EQ(queue.DroppedCount(), static_cast<uint64_t>(probes));
}

// Stop后可再次入队并重新拉起后台线程(finalize后initialize重新拉起runtime的场景)
TEST(TestUbseSdkAuditQueue, EnqueueAfterStopRestartsWorker)
{
    ResetState();
    SdkAuditQueue queue(FakeSend, 8);
    queue.Enqueue(MakeReport("before-stop"));
    queue.Stop();
    EXPECT_EQ(SentCount(), 1u);
    queue.Enqueue(MakeReport("after-stop"));
    EXPECT_TRUE(WaitUntil([]() { return SentCount() == 2; }));
    queue.Stop();
    EXPECT_EQ(SentCount(), 2u);
    EXPECT_EQ(queue.DroppedCount(), 0u);
}

// fork防御: 子进程复位线程标记后可重新拉起后台线程, Stop不得误join父进程遗留的线程句柄
TEST(TestUbseSdkAuditQueue, ForkChildResetsWorkerAndRestarts)
{
    ResetState();
    SdkAuditQueue queue(FakeSend, 8);
    queue.Enqueue(MakeReport("parent"));
    ASSERT_TRUE(WaitUntil([]() { return SentCount() == 1; }));
    queue.LockForFork(); // 模拟atfork prepare
    pid_t pid = fork();
    if (pid < 0) {
        queue.UnlockAfterForkInParent();
        FAIL() << "fork failed";
    }
    if (pid == 0) {
        // 子进程: 模拟atfork child处理。结果仅经_exit退出码回传, 不在子进程中断言
        queue.ResetAfterForkInChild();
        queue.Enqueue(MakeReport("child"));
        queue.Stop();
        _exit(SentCount() == 2 ? 0 : 1);
    }
    queue.UnlockAfterForkInParent();
    int status = 0;
    ASSERT_EQ(waitpid(pid, &status, 0), pid);
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 0);
    queue.Stop();
}
} // namespace ubse::ut::ipc
