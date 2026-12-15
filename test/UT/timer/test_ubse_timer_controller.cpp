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

#include "test_ubse_timer_controller.h"

#include "ubse_common_def.h"
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_thread_pool_module.h"
#include "ubse_timer_controller.h" // 需要包含这个头文件

#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

const int INTERVAL = 1000;

namespace ubse::ut::timer {
using namespace ubse::context;
using namespace ubse::task_executor;
using namespace ubse::common::def;
using namespace ubse::timer;

void TestUbseTimerController::SetUp()
{
    Test::SetUp();
}

void TestUbseTimerController::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

// RAII guard: 确保测试退出时 g_globalStop 恢复为 false（即使 ASSERT_* 或异常导致提前退出）
class GlobalStopGuard {
public:
    ~GlobalStopGuard()
    {
        context::g_globalStop.store(false);
    }
};

// 全局Environment: 所有timer用例结束后全量收敛框架线程——回收异步拆除stopper,
// 并对handler残留场景强制收敛check线程与timer线程, 防止UT进程退出时joinable线程
// 残留到静态析构阶段触发std::terminate coredump
class TimerFrameworkFinalizeEnv : public ::testing::Environment {
public:
    void TearDown() override
    {
        // Finalize收敛会经g_ubseTimer.Stop()访问task executor模块, 此前用例stub的
        // mock对象已随用例析构, 重新stub存活实例防止悬垂访问
        auto executorModule = std::make_shared<UbseTaskExecutorModule>();
        MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));
        UbseTimerFrameworkFinalize();
    }
};
static ::testing::Environment* const g_timerFinalizeEnv =
    ::testing::AddGlobalTestEnvironment(new TimerFrameworkFinalizeEnv());

/*
 * 用例描述：
 * Start返回成功
 * 测试步骤：
 * 1.构造测试函数
 * 2.调用Start
 * 3.调用Stop
 * 预期结果：
 * 1. 返回UBSE_OK
 */
TEST(TestUbseTimerController, TestStartSucess)
{
    context::g_globalStop.store(false);
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));
    auto callback = [this]() {
        std::cout << "test" << std::endl;
        return UBSE_OK;
    };
    UbseTimerController timer;
    UbseResult ret = timer.Start(INTERVAL, callback, "TestStartSucess");
    EXPECT_EQ(ret, UBSE_OK);
    timer.Stop();
}

/*
 * 用例描述：
 * Start因计时器已启动而失败
 * 测试步骤：
 * 1.构造测试函数
 * 2.调用Start
 * 3.再次调用Start
 * 4.调用Stop
 * 预期结果：
 * 1. 返回UBSE_OK
 * 返回失败
 */
TEST(TestUbseTimerController, TestStartFailedWhenStartAgain)
{
    context::g_globalStop.store(false);
    GlobalMockObject::verify();
    auto callback = [this]() {
        std::cout << "test" << std::endl;
        return UBSE_OK;
    };
    UbseTimerController timer;
    timer.Start(INTERVAL, callback, "TestStartFailedWhenStartAgain");
    sleep(2);
    UbseResult ret = timer.Start(INTERVAL, callback, "TestStartFailedWhenStartAgain");
    EXPECT_NE(ret, UBSE_OK);
    sleep(2);
    timer.Stop();
}

/*
 * 用例描述：
 * Start因计时器创建失败而失败
 * 测试步骤：
 * 1.构造测试函数
 * 2.Mock UbseTaskExecutorModule::Create失败
 * 3.调用Start
 * 4.调用Stop
 * 预期结果：
 * 1. 返回UBSE_OK
 * 返回失败
 */
TEST(TestUbseTimerController, TestStartFailedWhenCreatTimer)
{
    context::g_globalStop.store(false);
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));
    MOCKER_CPP(&UbseTaskExecutorModule::Create).stubs().will(returnValue(UBSE_ERROR));
    auto callback = []() {
        return UBSE_OK;
    };
    UbseTimerController timer;
    UbseResult ret = timer.Start(INTERVAL, callback, "TestStartFailedWhenCreatTimer");
    EXPECT_NE(ret, UBSE_OK);
    GlobalMockObject::verify();
    timer.Stop();
}

/*
 * 用例描述：
 * Start因计时器创建失败而失败
 * 测试步骤：
 * 1.构造测试函数
 * 2.Mock UbseTaskExecutorModule::Create失败
 * 3.调用Start
 * 4.调用Stop
 * 预期结果：
 * 1. 返回UBSE_OK
 * 返回失败
 */
TEST(TestUbseTimerController, TestStartFailedWhenCreateFailed)
{
    context::g_globalStop.store(false);
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));
    MOCKER_CPP(&UbseTaskExecutorModule::Create).stubs().will(returnValue(UBSE_ERROR));
    auto callback = []() {
        return UBSE_OK;
    };
    UbseTimerController timer;
    UbseResult ret = timer.Start(INTERVAL, callback, "TestStartFailedWhenCreateFailed");
    EXPECT_NE(ret, UBSE_OK);
    GlobalMockObject::verify();
    timer.Stop();
}

// Mock函数
static uint32_t MockHandler1()
{
    return UBSE_OK;
}

static uint32_t MockHandler2()
{
    return UBSE_ERROR;
}

/*
 * 测试基本注册功能
 */
TEST(TestUbseTimerController, TestBasicHandlerRegister)
{
    context::g_globalStop.store(false);
    // 测试无效interval
    EXPECT_EQ(UBSE_ERROR, UbseTimerHandlerRegister("test1", MockHandler1, 0));
    EXPECT_EQ(UBSE_ERROR, UbseTimerHandlerRegister("test2", MockHandler1, 3601));
    // 测试空handler
    EXPECT_EQ(UBSE_ERROR_NULLPTR, UbseTimerHandlerRegister("test3", nullptr, 1));
    // 测试正常注册
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("test4", MockHandler1, 1));
    // 清理
    UbseTimerHandlerUnregister("test4");
}

/*
 * 测试全局停止时注册
 */
TEST(TestUbseTimerController, TestRegisterWhenGlobalStop)
{
    GlobalStopGuard guard;
    context::g_globalStop.store(true);
    EXPECT_EQ(UBSE_ERROR, UbseTimerHandlerRegister("test5", MockHandler1, 1));
}

/*
 * 测试注册和取消
 */

TEST(TestUbseTimerController, TestRegisterAndUnregister)
{
    context::g_globalStop.store(false);
    // 注册
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("handler1", MockHandler1, 2));
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("handler2", MockHandler2, 3));
    // 取消
    EXPECT_NO_THROW(UbseTimerHandlerUnregister("handler1"));
    EXPECT_NO_THROW(UbseTimerHandlerUnregister("handler2"));
    // 取消不存在的（不应该崩溃）
    EXPECT_NO_THROW(UbseTimerHandlerUnregister("handler3"));
}

/*
 * 测试重复注册
 */
TEST(TestUbseTimerController, TestRegisterSameName)
{
    context::g_globalStop.store(false);
    // 第一次注册
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("sameHandler", MockHandler1, 5));
    // 第二次注册
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("sameHandler", MockHandler2, 10));
    // 清理
    EXPECT_NO_THROW(UbseTimerHandlerUnregister("sameHandler"));
}

/*
 * 测试UbseTimerController构造和析构
 */
TEST(TestUbseTimerController, TestConstructorAndDestructor)
{
    {
        UbseTimerController timer;
        EXPECT_NE(&timer, nullptr);
    }
    // 析构时不应该崩溃
}

/*
 * 测试Stop多次调用
 */
TEST(TestUbseTimerController, TestStopMultipleTimes)
{
    UbseTimerController timer;
    // 多次调用Stop不应该崩溃
    timer.Stop();
    timer.Stop();
    timer.Stop();
}

/*
 * 测试Start时g_globalStop为true
 */
TEST(TestUbseTimerController, TestStartWhenGlobalStop)
{
    GlobalStopGuard guard;
    context::g_globalStop.store(true);
    auto callback = []() {
        return UBSE_OK;
    };
    UbseTimerController timer;
    UbseResult ret = timer.Start(INTERVAL, callback, "TestStartWhenGlobalStop");
    EXPECT_EQ(ret, UBSE_ERROR);
    timer.Stop();
}

/*
 * 测试UbseTimerHandlerUnregister清空所有handler后停止定时器
 */
TEST(TestUbseTimerController, TestUnregisterAllHandlersStopTimer)
{
    context::g_globalStop.store(false);
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    auto handler = []() {
        return UBSE_OK;
    };

    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("h1", handler, 1));
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("h2", handler, 2));

    // 取消所有handler后定时器应该停止
    UbseTimerHandlerUnregister("h1");
    UbseTimerHandlerUnregister("h2");
}

/*
 * 测试handler注册后定时器基本执行流程
 * 验证注册、等待触发、取消不崩溃
 */
TEST(TestUbseTimerController, TestHandlerBasicTimerExec)
{
    context::g_globalStop.store(false);
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    std::atomic<int> callCount{0};
    auto handler = [&callCount]() {
        callCount++;
        return UBSE_OK;
    };

    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("test_handler", handler, 1));

    std::this_thread::sleep_for(std::chrono::milliseconds(1500));

    UbseTimerHandlerUnregister("test_handler");
    // 用例返回前同步收敛框架: 注销触发的拆除是异步的, 池线程可能仍在执行引用本
    // 用例栈上callCount的handler, 直接返回构成悬垂写(堆损坏), 收敛后池线程已全部退出
    UbseTimerFrameworkFinalize();
}

/*
 * 测试ExecTimerHandler中handlersToExecute为空场景
 * 覆盖 ExecTimerHandler 中 handlersToExecute.empty() 分支 (line 133-135)
 */
TEST(TestUbseTimerController, TestExecTimerHandlerEmptyHandlers)
{
    context::g_globalStop.store(false);
    auto executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    std::atomic<int> execCount{0};
    auto handler = [&execCount]() {
        execCount++;
        return UBSE_OK;
    };

    // 注册interval=2的handler
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("interval2_handler_empty", handler, 2));

    std::this_thread::sleep_for(std::chrono::milliseconds(2500));

    UbseTimerHandlerUnregister("interval2_handler_empty");
    UbseTimerFrameworkFinalize();
}

/*
 * 测试ExecTimerHandler正常提交handler到线程池
 * 覆盖 ExecTimerHandler 中 for循环提交handler (line 148-151)
 */
TEST(TestUbseTimerController, TestExecTimerHandlerSubmitToPool)
{
    context::g_globalStop.store(false);
    auto executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    std::atomic<int> submitCount{0};
    auto handler = [&submitCount]() {
        submitCount++;
        return UBSE_OK;
    };

    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("submit_pool_handler", handler, 1));

    std::this_thread::sleep_for(std::chrono::milliseconds(3500));

    UbseTimerHandlerUnregister("submit_pool_handler");
    UbseTimerFrameworkFinalize();
}

/*
 * 测试CheckHandlerExecTimeout中g_globalStop为true时退出
 * 覆盖 CheckHandlerExecTimeout 中 g_globalStop 检查的分支
 */
TEST(TestUbseTimerController, TestCheckHandlerTimeoutGlobalStop)
{
    GlobalStopGuard guard;
    context::g_globalStop.store(false);
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    std::atomic<int> callCount{0};
    auto handler = [&callCount]() {
        callCount++;
        return UBSE_OK;
    };

    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("global_stop_handler", handler, 1));

    std::this_thread::sleep_for(std::chrono::milliseconds(1500));

    // 设置全局停止标志
    context::g_globalStop.store(true);

    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    context::g_globalStop.store(false);

    UbseTimerHandlerUnregister("global_stop_handler");
    UbseTimerFrameworkFinalize();
}

/*
 * 测试handler执行时抛出异常
 * 覆盖 ExecuteSingleHandler 中异常捕获分支 (line 109-111)
 */
TEST(TestUbseTimerController, TestHandlerThrowsException)
{
    context::g_globalStop.store(false);
    GlobalMockObject::verify();
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    std::promise<void> handlerExecuted;
    std::atomic<bool> promiseSet{false};
    auto throwingHandler = [&handlerExecuted, &promiseSet]() -> uint32_t {
        if (!promiseSet.exchange(true)) {
            handlerExecuted.set_value();
        }
        throw std::runtime_error("test exception");
    };

    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("throwing_handler", throwingHandler, 1));

    auto future = handlerExecuted.get_future();
    EXPECT_EQ(future.wait_for(std::chrono::seconds(6)), std::future_status::ready);

    UbseTimerHandlerUnregister("throwing_handler");
    UbseTimerFrameworkFinalize();
}

/*
 * 测试handler执行失败返回错误码
 * 覆盖 ExecuteSingleHandler 中 handler返回非UBSE_OK的分支 (line 106-108)
 */
TEST(TestUbseTimerController, TestHandlerReturnsError)
{
    context::g_globalStop.store(false);
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    std::atomic<int> callCount{0};
    auto errorHandler = [&callCount]() -> uint32_t {
        callCount++;
        return UBSE_ERROR;
    };

    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("error_handler", errorHandler, 1));

    std::this_thread::sleep_for(std::chrono::milliseconds(2500));
    EXPECT_GT(callCount.load(), 0);

    UbseTimerHandlerUnregister("error_handler");
    UbseTimerFrameworkFinalize();
}

/*
 * 测试handler执行超时场景
 * 覆盖 CheckHandlerExecTimeout 中超时检测分支 (line 79-88)
 */
TEST(TestUbseTimerController, TestHandlerExecutionTimeout)
{
    context::g_globalStop.store(false);
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    std::atomic<bool> handlerRunning{false};
    std::atomic<bool> shouldStop{false};
    auto slowHandler = [&handlerRunning, &shouldStop]() -> uint32_t {
        handlerRunning.store(true);
        while (!shouldStop.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        handlerRunning.store(false);
        return UBSE_OK;
    };

    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("slow_handler", slowHandler, 1));

    std::this_thread::sleep_for(std::chrono::milliseconds(1500));

    shouldStop.store(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    UbseTimerHandlerUnregister("slow_handler");
    UbseTimerFrameworkFinalize();
}

/*
 * 测试handler并发执行时跳过重复执行
 * 覆盖 ExecuteSingleHandler 中 handler已在运行时跳过的分支 (line 98-101)
 */
TEST(TestUbseTimerController, TestHandlerAlreadyRunningSkip)
{
    context::g_globalStop.store(false);
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    std::atomic<int> executionCount{0};
    std::atomic<bool> isExecuting{false};
    std::atomic<bool> shouldStop{false};

    auto blockingHandler = [&executionCount, &isExecuting, &shouldStop]() -> uint32_t {
        bool wasExecuting = isExecuting.exchange(true);
        if (wasExecuting) {
            return UBSE_OK;
        }
        executionCount++;
        while (!shouldStop.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        isExecuting.store(false);
        return UBSE_OK;
    };

    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("blocking_handler", blockingHandler, 1));

    std::this_thread::sleep_for(std::chrono::milliseconds(2500));

    shouldStop.store(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    UbseTimerHandlerUnregister("blocking_handler");
    UbseTimerFrameworkFinalize();
}

/*
 * 测试定时器启动失败后再次启动
 * 覆盖 Start 中 taskExecutorModule->Create 失败的场景
 */
TEST(TestUbseTimerController, TestStartAfterCreateFailed)
{
    context::g_globalStop.store(false);
    auto executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));
    MOCKER_CPP(&UbseTaskExecutorModule::Create).stubs().will(returnValue(UBSE_ERROR));

    auto callback = []() {
        return UBSE_OK;
    };

    UbseTimerController timer;
    UbseResult ret = timer.Start(INTERVAL, callback, "TestStartAfterCreateFailed");
    EXPECT_NE(ret, UBSE_OK);

    GlobalMockObject::verify();
    timer.Stop();
}

/*
 * 测试定时器停止后重新启动
 * 覆盖 Stop 后 Start 的完整生命周期
 */
TEST(TestUbseTimerController, TestRestartAfterStop)
{
    context::g_globalStop.store(false);
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    std::atomic<int> callCount{0};
    auto callback = [&callCount]() {
        callCount++;
        return UBSE_OK;
    };

    UbseTimerController timer;
    EXPECT_EQ(UBSE_OK, timer.Start(INTERVAL, callback, "TestRestartAfterStop"));

    std::this_thread::sleep_for(std::chrono::milliseconds(2500));

    timer.Stop();

    GlobalMockObject::verify();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    EXPECT_EQ(UBSE_OK, timer.Start(INTERVAL, callback, "TestRestartAfterStop2"));

    std::this_thread::sleep_for(std::chrono::milliseconds(2500));

    timer.Stop();
}

/*
 * 测试Stop时taskExecutorModule为nullptr
 * 覆盖 Stop 中 taskExecutorModule == nullptr 的分支 (line 265-270)
 */
TEST(TestUbseTimerController, TestStopWhenExecutorModuleNull)
{
    context::g_globalStop.store(false);
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    auto callback = []() {
        return UBSE_OK;
    };

    UbseTimerController timer;
    timer.Start(INTERVAL, callback, "TestStopExecutorNull");

    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    GlobalMockObject::verify();
    std::shared_ptr<UbseTaskExecutorModule> nullExecutor;
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(nullExecutor));

    EXPECT_NO_THROW(timer.Stop());
}

/*
 * 测试Start使用无效interval
 * 覆盖 Start 中 interval <= 0 的分支 (line 231-234)
 */
TEST(TestUbseTimerController, TestStartInvalidInterval)
{
    context::g_globalStop.store(false);
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    auto callback = []() {
        return UBSE_OK;
    };

    UbseTimerController timer;
    UbseResult ret = timer.Start(0, callback, "TestInvalidInterval");
    EXPECT_EQ(ret, UBSE_ERROR);

    ret = timer.Start(-100, callback, "TestNegativeInterval");
    EXPECT_EQ(ret, UBSE_ERROR);

    timer.Stop();
}

/*
 * 测试Unregister不存在的handler
 * 覆盖 UbseTimerHandlerUnregister 中 it == g_handlers.end() 的分支 (line 189-192)
 */
TEST(TestUbseTimerController, TestUnregisterNonexistentHandler)
{
    context::g_globalStop.store(false);
    EXPECT_NO_THROW(UbseTimerHandlerUnregister("nonexistent_handler"));
}

/*
 * 测试定时器运行中收到cv通知退出
 * 覆盖 run 中 cv_.wait_until waked == true 的分支 (line 283)
 */
TEST(TestUbseTimerController, TestRunWakeByNotify)
{
    context::g_globalStop.store(false);
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    auto callback = []() {
        return UBSE_OK;
    };

    UbseTimerController timer;
    timer.Start(INTERVAL, callback, "TestWakeByNotify");

    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    timer.Stop();
}

/*
 * 测试run中taskExecutorModule为nullptr时break
 * 覆盖 run 中 taskExecutorModule == nullptr 的分支 (line 287-291)
 */
TEST(TestUbseTimerController, TestRunModuleNullBreak)
{
    context::g_globalStop.store(false);
    auto executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    auto callback = []() {
        return UBSE_OK;
    };

    UbseTimerController timer;
    timer.Start(INTERVAL, callback, "TestRunModuleNull");

    std::this_thread::sleep_for(std::chrono::milliseconds(1500));

    GlobalMockObject::verify();
    std::shared_ptr<UbseTaskExecutorModule> nullModule;
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(nullModule));

    std::this_thread::sleep_for(std::chrono::milliseconds(1500));

    timer.Stop();
}

/*
 * 测试run循环中taskExecutorModule切换为nullptr时退出
 * 覆盖 run 中 taskExecutorModule == nullptr 的分支 (line 287-291)
 */
TEST(TestUbseTimerController, TestExecTimerModuleNull)
{
    context::g_globalStop.store(false);
    auto executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    std::atomic<int> handlerCount{0};
    auto handler = [&handlerCount]() {
        handlerCount++;
        return UBSE_OK;
    };

    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("exec_module_null", handler, 1));

    std::this_thread::sleep_for(std::chrono::milliseconds(1500));

    GlobalMockObject::verify();
    std::shared_ptr<UbseTaskExecutorModule> nullModule;
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(nullModule));

    std::this_thread::sleep_for(std::chrono::milliseconds(1500));

    GlobalMockObject::verify();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    UbseTimerHandlerUnregister("exec_module_null");
}

/*
 * 测试多个handler在不同interval周期执行
 * 覆盖 ExecTimerHandler 中 currentCount % val.first == 0 计算分支 (line 127)
 */
TEST(TestUbseTimerController, TestMultipleHandlersIntervalCalc)
{
    context::g_globalStop.store(false);
    auto executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    std::atomic<int> count1{0}, count2{0}, count3{0};
    auto h1 = [&count1]() {
        count1++;
        return UBSE_OK;
    };
    auto h2 = [&count2]() {
        count2++;
        return UBSE_OK;
    };
    auto h3 = [&count3]() {
        count3++;
        return UBSE_OK;
    };

    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("h1", h1, 1));
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("h2", h2, 2));
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("h3", h3, 3));

    std::this_thread::sleep_for(std::chrono::milliseconds(3500));

    UbseTimerHandlerUnregister("h1");
    UbseTimerHandlerUnregister("h2");
    UbseTimerHandlerUnregister("h3");
    UbseTimerFrameworkFinalize();
}

/*
 * 测试handler执行记录和清除
 * 覆盖 ExecuteSingleHandler 中 g_handlerExecStartRecord 操作 (line 102, 115)
 */
TEST(TestUbseTimerController, TestHandlerExecRecord)
{
    context::g_globalStop.store(false);
    auto executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    std::atomic<bool> executed{false};
    auto handler = [&executed]() {
        executed.store(true);
        return UBSE_OK;
    };

    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("record_handler", handler, 1));

    std::this_thread::sleep_for(std::chrono::milliseconds(2500));

    EXPECT_TRUE(executed.load());

    UbseTimerHandlerUnregister("record_handler");
    UbseTimerFrameworkFinalize();
}

/*
 * 测试Unregister后handler清空触发定时器停止
 * 覆盖 UbseTimerHandlerUnregister 中 g_handlers.empty() 分支 (line 193-207)
 */
TEST(TestUbseTimerController, TestUnregisterEmptyHandlers)
{
    context::g_globalStop.store(false);
    auto executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    auto handler = []() {
        return UBSE_OK;
    };

    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("single_handler", handler, 1));

    std::this_thread::sleep_for(std::chrono::milliseconds(1500));

    UbseTimerHandlerUnregister("single_handler");
}

/*
 * 测试定时器正常运行周期触发
 * 覆盖 run 中 ExecTimerHandler 调用 (line 298)
 */
TEST(TestUbseTimerController, TestTimerPeriodicTrigger)
{
    context::g_globalStop.store(false);
    auto executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    std::atomic<int> triggerCount{0};
    auto handler = [&triggerCount]() {
        triggerCount++;
        return UBSE_OK;
    };

    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("trigger_handler", handler, 1));

    std::this_thread::sleep_for(std::chrono::milliseconds(3500));

    UbseTimerHandlerUnregister("trigger_handler");
    // 先收敛再读计数: 注销后池线程可能仍在执行引用本用例栈上triggerCount的handler
    UbseTimerFrameworkFinalize();
    EXPECT_TRUE(triggerCount.load() >= 3);
}

/*
 * 测试CheckHandlerExecTimeout检查超时handler
 * 覆盖 CheckHandlerExecTimeout 中 for循环和超时检测 (line 79-88)
 */
TEST(TestUbseTimerController, TestCheckTimeoutDetection)
{
    context::g_globalStop.store(false);
    auto executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    std::atomic<bool> keepRunning{true};
    auto longHandler = [&keepRunning]() {
        while (keepRunning.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        return UBSE_OK;
    };

    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("long_handler", longHandler, 1));

    std::this_thread::sleep_for(std::chrono::milliseconds(1500));

    keepRunning.store(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    UbseTimerHandlerUnregister("long_handler");
    UbseTimerFrameworkFinalize();
}

/*
 * 测试注册handler时启动定时器
 * 覆盖 UbseTimerHandlerRegister 中启动定时器分支 (line 172-181)
 */
TEST(TestUbseTimerController, TestRegisterStartTimer)
{
    context::g_globalStop.store(false);
    auto executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    auto handler = []() {
        return UBSE_OK;
    };

    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("start_timer_handler", handler, 1));

    std::this_thread::sleep_for(std::chrono::milliseconds(1500));

    UbseTimerHandlerUnregister("start_timer_handler");
}

/*
 * 测试定时器running_状态切换
 * 覆盖 Start/Stop 中 running_ 状态变更 (line 226, 230, 261)
 */
TEST(TestUbseTimerController, TestRunningStateToggle)
{
    context::g_globalStop.store(false);
    auto executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    auto callback = []() {
        return UBSE_OK;
    };

    UbseTimerController timer;
    EXPECT_EQ(UBSE_OK, timer.Start(INTERVAL, callback, "state_toggle"));

    std::this_thread::sleep_for(std::chrono::milliseconds(1000));

    timer.Stop();

    GlobalMockObject::verify();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    EXPECT_EQ(UBSE_OK, timer.Start(INTERVAL, callback, "state_toggle2"));

    std::this_thread::sleep_for(std::chrono::milliseconds(1000));

    timer.Stop();
}

/*
 * 测试timer池线程内注销最后一个handler不死锁
 * 覆盖 S1-01 修复: 业务闭包(如RetryLedger对账成功分支)在timer池线程执行时注销自身,
 * handlers清空触发框架拆除; 旧实现在调用线程同步Stop会join池线程自身死锁,
 * 修复后拆除移交专用stopper线程, 池线程安全返回
 */
TEST(TestUbseTimerController, TestUnregisterSelfFromPoolThread)
{
    context::g_globalStop.store(false);
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    std::promise<void> unregistered;
    // 模拟业务重试闭包: 在timer池线程内注销自身(唯一handler, 注销后handlers清空触发拆除)
    auto selfUnregisterHandler = [&unregistered]() -> uint32_t {
        UbseTimerHandlerUnregister("self_unregister_handler");
        unregistered.set_value();
        return UBSE_OK;
    };
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("self_unregister_handler", selfUnregisterHandler, 1));

    // 等待池线程内注销完成(不死锁即通过), 兜底超时防UT挂死
    auto future = unregistered.get_future();
    EXPECT_EQ(future.wait_for(std::chrono::seconds(10)), std::future_status::ready);
    // 用例内收敛异步拆除, 时序确定且防止后续桩生命周期外访问
    UbseTimerFrameworkFinalize();
}

/*
 * 测试多线程并发注销不死锁不崩溃
 * 覆盖 S1-01 修复: 并发注销最后一批handler时, 仅一个线程进入拆除,
 * 消除并发join同一thread的UB
 */
TEST(TestUbseTimerController, TestConcurrentUnregisterNoDeadlock)
{
    context::g_globalStop.store(false);
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    // interval取最大值, 避免周期触发干扰并发注销窗口
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("concurrent_h1", MockHandler1, 3600));
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("concurrent_h2", MockHandler1, 3600));

    std::atomic<int> doneCount{0};
    auto unregisterTask = [&doneCount](const std::string& name) {
        UbseTimerHandlerUnregister(name);
        doneCount.fetch_add(1);
    };
    std::thread t1(unregisterTask, "concurrent_h1");
    std::thread t2(unregisterTask, "concurrent_h2");
    t1.join();
    t2.join();
    EXPECT_EQ(doneCount.load(), 2);
    UbseTimerFrameworkFinalize();
}

/*
 * 测试框架拆除后重注册(重启)与Finalize幂等
 * 覆盖 S1-01 修复: Register重启前join旧stopper(防止赋值覆盖joinable线程terminate);
 * UbseTimerFrameworkFinalize多次调用幂等
 */
TEST(TestUbseTimerController, TestRegisterRestartAfterTeardown)
{
    context::g_globalStop.store(false);
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    // 第一轮: 注册->注销(异步拆除)->同步收敛后重注册。
    // Register joins the previous stopper itself; Finalize here only makes the first round converge synchronously.
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("restart_handler", MockHandler1, 3600));
    UbseTimerHandlerUnregister("restart_handler");
    UbseTimerFrameworkFinalize();
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("restart_handler", MockHandler1, 3600));
    UbseTimerHandlerUnregister("restart_handler");

    // 第二轮: 拆除后收敛, 再重启验证完整生命周期
    UbseTimerFrameworkFinalize();
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("restart_handler2", MockHandler1, 3600));
    UbseTimerHandlerUnregister("restart_handler2");

    // Finalize幂等: 重复调用不崩溃
    UbseTimerFrameworkFinalize();
    UbseTimerFrameworkFinalize();
}

/*
 * 测试handlers残留时Finalize全量收敛线程
 * 覆盖场景: 模块退出未注销完handler(handlers非空), 框架拆除从未触发,
 * check线程随g_globalStop退出但无人join, timer线程仍在周期派发,
 * 任一joinable残留到静态析构都会std::terminate coredump;
 * UbseTimerFrameworkFinalize强制停止并回收全部线程, 且支持收敛后再重启再收敛
 */
TEST(TestUbseTimerController, TestFinalizeConvergeResidualHandlers)
{
    context::g_globalStop.store(false);
    std::shared_ptr<UbseTaskExecutorModule> executorModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executorModule));

    // 注册后不注销(模拟handler残留), 直接Finalize强制收敛
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("residual_handler", MockHandler1, 3600));
    UbseTimerFrameworkFinalize();

    // 收敛后框架可重启(Register置running并重启check/timer线程), 再次残留再收敛
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("residual_handler2", MockHandler1, 3600));
    UbseTimerFrameworkFinalize();
    // Finalize幂等: 框架已完全收敛时重复调用不崩溃
    UbseTimerFrameworkFinalize();
}

namespace {
class ScopedThreadJoin {
public:
    explicit ScopedThreadJoin(std::thread& thread) noexcept : thread_(thread) {}
    ~ScopedThreadJoin()
    {
        if (thread_.joinable()) {
            thread_.join();
        }
    }
    ScopedThreadJoin(const ScopedThreadJoin&) = delete;
    ScopedThreadJoin& operator=(const ScopedThreadJoin&) = delete;

private:
    std::thread& thread_;
};

struct ScopedTimerController {
    std::shared_ptr<UbseTaskExecutorModule> executor = std::make_shared<UbseTaskExecutorModule>();
    bool finalized = false;

    ScopedTimerController()
    {
        GlobalMockObject::verify();
        context::g_globalStop.store(false);
        MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(executor));
    }

    void Finalize()
    {
        UbseTimerFrameworkFinalize();
        finalized = true;
    }

    ~ScopedTimerController()
    {
        if (!finalized) {
            UbseTimerFrameworkFinalize();
        }
        GlobalMockObject::verify();
    }
};

struct Gate {
    std::promise<void> signal;
    std::shared_future<void> ready = signal.get_future().share();
};

void ExpectHandlerFired(const char* name)
{
    auto gate = std::make_shared<Gate>();
    auto handler = [gate, fired = std::make_shared<std::atomic<bool>>(false)]() -> uint32_t {
        if (!fired->exchange(true)) {
            gate->signal.set_value();
        }
        return UBSE_OK;
    };
    EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister(name, handler, 1));
    EXPECT_EQ(gate->ready.wait_for(std::chrono::seconds(5)), std::future_status::ready);
    UbseTimerHandlerUnregister(name);
}

template <typename Fn>
bool RunWithTimeout(Fn&& fn, std::chrono::milliseconds timeout)
{
    auto done = std::make_shared<std::promise<void>>();
    auto future = done->get_future();
    std::thread worker([task = std::forward<Fn>(fn), done]() mutable {
        {
            ScopedTimerController controller;
            task(controller);
        }
        done->set_value();
    });
    if (future.wait_for(timeout) != std::future_status::ready) {
        worker.detach();
        return false;
    }
    worker.join();
    return true;
}

std::mutex g_capturedTaskMutex;
std::function<void()>* g_capturedTaskTarget = nullptr;
std::promise<void>* g_capturedTaskPromise = nullptr;
bool g_capturedTaskReady = false;

bool MockCaptureTimerTask(UbseTaskExecutor*, const std::function<void()>& task)
{
    std::lock_guard<std::mutex> lock(g_capturedTaskMutex);
    if (g_capturedTaskTarget != nullptr && !g_capturedTaskReady) {
        *g_capturedTaskTarget = task;
        g_capturedTaskReady = true;
        if (g_capturedTaskPromise != nullptr) {
            g_capturedTaskPromise->set_value();
        }
    }
    return true;
}
} // namespace

TEST(TestUbseTimerController, TestRegisterRestartWithoutFinalize)
{
    bool completed = RunWithTimeout(
        [](ScopedTimerController&) {
            EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("restart_no_finalize_first", MockHandler1, 3600));
            UbseTimerHandlerUnregister("restart_no_finalize_first");
            ExpectHandlerFired("restart_no_finalize_second");
        },
        std::chrono::seconds(15));
    EXPECT_TRUE(completed);
}

TEST(TestUbseTimerController, TestPoolThreadRegisterDuringTeardownReturnsError)
{
    bool completed = RunWithTimeout(
        [](ScopedTimerController& controller) {
            // Case 1: pool thread unregisters the last handler, an external thread blocks in Register joining stopper,
            // and the pool thread calls UbseTimerHandlerRegister during teardown without deadlocking.
            {
                struct TeardownState {
                    Gate unregistered;
                    std::promise<uint32_t> poolRegRet;
                    std::atomic<bool> entered{false};
                    std::atomic<uint32_t> externalRegRet{UBSE_ERROR};
                };
                auto state = std::make_shared<TeardownState>();
                auto poolRegRetFuture = state->poolRegRet.get_future();

                auto selfUnregisterAndRegister = [state]() -> uint32_t {
                    if (state->entered.exchange(true)) {
                        return UBSE_OK;
                    }
                    UbseTimerHandlerUnregister("pool_teardown_handler");
                    state->unregistered.signal.set_value();
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    uint32_t ret = UbseTimerHandlerRegister("pool_followup_handler", MockHandler1, 1);
                    state->poolRegRet.set_value(ret);
                    return UBSE_OK;
                };

                EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("pool_teardown_handler", selfUnregisterAndRegister, 1));
                std::future_status poolRegStatus = std::future_status::timeout;
                {
                    std::thread externalRegThread([state]() {
                        auto status = state->unregistered.ready.wait_for(std::chrono::seconds(8));
                        if (status == std::future_status::ready) {
                            state->externalRegRet.store(
                                UbseTimerHandlerRegister("external_after_teardown", MockHandler1, 3600));
                        }
                    });
                    ScopedThreadJoin externalRegJoin(externalRegThread);
                    poolRegStatus = poolRegRetFuture.wait_for(std::chrono::seconds(8));
                    EXPECT_EQ(poolRegStatus, std::future_status::ready);
                }
                if (poolRegStatus == std::future_status::ready) {
                    EXPECT_EQ(UBSE_ERROR, poolRegRetFuture.get());
                }
                EXPECT_EQ(UBSE_OK, state->externalRegRet.load());
                UbseTimerHandlerUnregister("external_after_teardown");
                UbseTimerFrameworkFinalize();
            }

            // Case 2: UbseTimerFrameworkFinalize holds teardown mutex and waits for pool thread while pool thread
            // calls UbseTimerHandlerRegister.
            {
                struct FinalizeState {
                    Gate entered;
                    std::promise<uint32_t> poolRegRet;
                    std::atomic<bool> fired{false};
                    std::atomic<bool> finalizeStarting{false};
                };
                auto finState = std::make_shared<FinalizeState>();
                auto finPoolRegRetFuture = finState->poolRegRet.get_future();

                auto registerDuringFinalize = [finState]() -> uint32_t {
                    if (finState->fired.exchange(true)) {
                        return UBSE_OK;
                    }
                    finState->entered.signal.set_value();
                    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                    while (!finState->finalizeStarting.load(std::memory_order_acquire) &&
                           std::chrono::steady_clock::now() < deadline) {
                        std::this_thread::yield();
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                    uint32_t ret = UbseTimerHandlerRegister("pool_during_finalize", MockHandler1, 1);
                    finState->poolRegRet.set_value(ret);
                    return UBSE_OK;
                };

                EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("pool_finalize_handler", registerDuringFinalize, 1));
                EXPECT_EQ(finState->entered.ready.wait_for(std::chrono::seconds(8)), std::future_status::ready);
                finState->finalizeStarting.store(true, std::memory_order_release);
                controller.Finalize();
                const auto finPoolRegStatus = finPoolRegRetFuture.wait_for(std::chrono::seconds(5));
                EXPECT_EQ(finPoolRegStatus, std::future_status::ready);
                if (finPoolRegStatus == std::future_status::ready) {
                    EXPECT_EQ(UBSE_ERROR, finPoolRegRetFuture.get());
                }
            }
        },
        std::chrono::seconds(20));
    EXPECT_TRUE(completed);
}

TEST(TestUbseTimerController, TestConcurrentRegisterUnregisterFinalizeNoDeadlock)
{
    bool completed = RunWithTimeout(
        [](ScopedTimerController&) {
            constexpr int ITERATIONS = 25;
            Gate start;
            {
                std::thread regThreadA([ready = start.ready]() {
                    ready.wait();
                    for (int i = 0; i < ITERATIONS; ++i) {
                        EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("conc_a", MockHandler1, 3600));
                        UbseTimerHandlerUnregister("conc_a");
                    }
                });
                ScopedThreadJoin joinA(regThreadA);

                std::thread regThreadB([ready = start.ready]() {
                    ready.wait();
                    for (int i = 0; i < ITERATIONS; ++i) {
                        EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("conc_b", MockHandler1, 1));
                        std::this_thread::yield();
                        UbseTimerHandlerUnregister("conc_b");
                    }
                });
                ScopedThreadJoin joinB(regThreadB);

                std::thread finalizeThread([ready = start.ready]() {
                    ready.wait();
                    for (int i = 0; i < ITERATIONS; ++i) {
                        UbseTimerFrameworkFinalize();
                        std::this_thread::yield();
                    }
                });
                ScopedThreadJoin joinFinalize(finalizeThread);

                start.signal.set_value();
            }
        },
        std::chrono::seconds(20));
    EXPECT_TRUE(completed);
}

TEST(TestUbseTimerController, TestRapidRegisterUnregisterReregisterLoop)
{
    bool completed = RunWithTimeout(
        [](ScopedTimerController&) {
            constexpr int ROUNDS = 30;
            for (int i = 0; i < ROUNDS; ++i) {
                EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("rapid_loop_handler", MockHandler1, 1));
                UbseTimerHandlerUnregister("rapid_loop_handler");
                EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("rapid_loop_handler", MockHandler1, 3600));
                UbseTimerHandlerUnregister("rapid_loop_handler");
            }
            ExpectHandlerFired("rapid_loop_verify");
        },
        std::chrono::seconds(20));
    EXPECT_TRUE(completed);
}

TEST(TestUbseTimerController, TestDelayedTeardownAfterUnregisterAndFinalize)
{
    bool completed = RunWithTimeout(
        [](ScopedTimerController& controller) {
            const auto& executorModule = controller.executor;
            // Deterministic sequential orderings: Unregister -> Finalize and Finalize -> Unregister.
            EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("seq_unreg_then_finalize", MockHandler1, 3600));
            EXPECT_NE(executorModule->Get("UbseTimer").Get(), nullptr);
            UbseTimerHandlerUnregister("seq_unreg_then_finalize");
            UbseTimerFrameworkFinalize();
            EXPECT_EQ(executorModule->Get("UbseTimer").Get(), nullptr);

            EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("seq_finalize_then_unreg", MockHandler1, 3600));
            EXPECT_NE(executorModule->Get("UbseTimer").Get(), nullptr);
            UbseTimerFrameworkFinalize();
            UbseTimerHandlerUnregister("seq_finalize_then_unreg");
            EXPECT_EQ(executorModule->Get("UbseTimer").Get(), nullptr);

            constexpr int ROUNDS = 40;
            for (int round = 0; round < ROUNDS; ++round) {
                const uint32_t regRet = UbseTimerHandlerRegister("delayed_teardown_handler", MockHandler1, 3600);
                EXPECT_EQ(UBSE_OK, regRet);
                if (regRet != UBSE_OK) {
                    UbseTimerFrameworkFinalize();
                    break;
                }
                EXPECT_NE(executorModule->Get("UbseTimer").Get(), nullptr);
                Gate start;
                {
                    std::thread unregThread([ready = start.ready]() {
                        ready.wait();
                        UbseTimerHandlerUnregister("delayed_teardown_handler");
                    });
                    ScopedThreadJoin joinUnreg(unregThread);

                    std::thread finalizeThread([ready = start.ready, round]() {
                        ready.wait();
                        for (int s = 0; s < (round % 8); ++s) {
                            std::this_thread::yield();
                        }
                        UbseTimerFrameworkFinalize();
                    });
                    ScopedThreadJoin joinFinalize(finalizeThread);

                    start.signal.set_value();
                }
                EXPECT_EQ(executorModule->Get("UbseTimer").Get(), nullptr);
            }

            // Confirm timer framework still restarts and converges cleanly afterwards.
            ExpectHandlerFired("post_delayed_teardown");
            controller.Finalize();
            EXPECT_EQ(executorModule->Get("UbseTimer").Get(), nullptr);
        },
        std::chrono::seconds(20));
    EXPECT_TRUE(completed);
}

TEST(TestUbseTimerController, TestHandlerThreadScopeNestedRestore)
{
    bool completed = RunWithTimeout(
        [](ScopedTimerController& controller) {
            using ExecuteTaskFn = bool (UbseTaskExecutor::*)(const std::function<void()>&);
            MOCKER_CPP(static_cast<ExecuteTaskFn>(&UbseTaskExecutor::Execute))
                .stubs()
                .will(invoke(MockCaptureTimerTask));

            auto captureHandlerTask = [](const std::string& name, UbseTimerHandler handler) {
                std::function<void()> capturedTask;
                std::promise<void> capturedPromise;
                auto future = capturedPromise.get_future();
                {
                    std::lock_guard<std::mutex> lock(g_capturedTaskMutex);
                    g_capturedTaskTarget = &capturedTask;
                    g_capturedTaskPromise = &capturedPromise;
                    g_capturedTaskReady = false;
                }
                struct CaptureResetGuard {
                    ~CaptureResetGuard()
                    {
                        std::lock_guard<std::mutex> lock(g_capturedTaskMutex);
                        g_capturedTaskTarget = nullptr;
                        g_capturedTaskPromise = nullptr;
                        g_capturedTaskReady = false;
                    }
                } resetGuard;

                EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister(name, std::move(handler), 1));
                EXPECT_EQ(future.wait_for(std::chrono::seconds(5)), std::future_status::ready);
                UbseTimerFrameworkFinalize();
                return capturedTask;
            };

            std::function<void()> innerTask;
            bool innerShouldThrow = false;
            bool outerShouldThrow = false;
            int innerRunCount = 0;
            uint32_t regBeforeInner = UBSE_OK;
            uint32_t regInsideInnerNormal = UBSE_OK;
            uint32_t regAfterInnerNormal = UBSE_OK;
            uint32_t regInsideInnerThrow = UBSE_OK;
            uint32_t regAfterInnerThrow = UBSE_OK;

            auto innerHandler = [&]() -> uint32_t {
                ++innerRunCount;
                if (innerShouldThrow) {
                    regInsideInnerThrow = UbseTimerHandlerRegister("probe_inside_inner_throw", MockHandler1, 3600);
                    throw std::runtime_error("nested inner handler exception");
                }
                regInsideInnerNormal = UbseTimerHandlerRegister("probe_inside_inner_normal", MockHandler1, 3600);
                return UBSE_OK;
            };
            innerTask = captureHandlerTask("nested_inner_handler", innerHandler);
            ASSERT_TRUE(static_cast<bool>(innerTask));

            auto outerHandler = [&]() -> uint32_t {
                if (outerShouldThrow) {
                    throw std::runtime_error("outer handler exception");
                }
                regBeforeInner = UbseTimerHandlerRegister("probe_before_inner", MockHandler1, 3600);

                innerShouldThrow = false;
                innerTask();
                regAfterInnerNormal = UbseTimerHandlerRegister("probe_after_inner_normal", MockHandler1, 3600);

                innerShouldThrow = true;
                innerTask();
                regAfterInnerThrow = UbseTimerHandlerRegister("probe_after_inner_throw", MockHandler1, 3600);
                return UBSE_OK;
            };
            auto outerTask = captureHandlerTask("nested_outer_handler", outerHandler);
            ASSERT_TRUE(static_cast<bool>(outerTask));

            GlobalMockObject::verify();
            MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(controller.executor));

            outerTask();
            EXPECT_EQ(innerRunCount, 2);
            EXPECT_EQ(regBeforeInner, UBSE_ERROR);
            EXPECT_EQ(regInsideInnerNormal, UBSE_ERROR);
            EXPECT_EQ(regAfterInnerNormal, UBSE_ERROR);
            EXPECT_EQ(regInsideInnerThrow, UBSE_ERROR);
            EXPECT_EQ(regAfterInnerThrow, UBSE_ERROR);

            EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("probe_after_outer_normal", MockHandler1, 3600));
            UbseTimerHandlerUnregister("probe_after_outer_normal");
            UbseTimerFrameworkFinalize();

            outerShouldThrow = true;
            outerTask();
            EXPECT_EQ(UBSE_OK, UbseTimerHandlerRegister("probe_after_outer_throw", MockHandler1, 3600));
            UbseTimerHandlerUnregister("probe_after_outer_throw");
            controller.Finalize();
        },
        std::chrono::seconds(20));
    EXPECT_TRUE(completed);
}

} // namespace ubse::ut::timer