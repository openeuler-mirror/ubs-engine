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

#include "test_scheduler_fixture.h"

#include <cstdio>
#include <cstring>
#include <stdexcept>

#include "ubse_sched_ext_registry.h"

namespace ubse::mem::scheduler::ut {
namespace {

using namespace ubse::common::def;
using namespace ubse::nodeController;
using namespace ubse::adapter_plugins::mmi;
using ubse::sched_ext::SchedExtRegistry;

// 与 process_mem 插件无关的测试过滤器: 按 nodeId 剔除候选, 验证过滤器扩展路径参与调度决策
constexpr char kExtFilterName[] = "TestFilterRejectNode2";

UbseMemNumaBorrowImportObj MakeNumaObj(const std::string& name, uint64_t size, int srcSocket = 36,
                                       uint32_t highWatermark = 100)
{
    UbseMemNumaBorrowImportObj obj{};
    obj.req.name = name;
    obj.req.requestNodeId = "1";
    obj.req.importNodeId = "1";
    obj.req.size = size;
    obj.req.srcSocket = srcSocket;
    obj.req.highWatermark = highWatermark;
    obj.status.state = UBSE_MEM_SCHEDULING;
    return obj;
}

void SetupTwoNodeEnv(std::unordered_map<std::string, UbseNodeInfo>& nodeMap)
{
    nodeMap = CreateNodeMap(2);
    AddFullMeshPeers(nodeMap);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);
    SetupMockNodeMap(nodeMap);
}

// 剔除 nodeId=="2" 的全部 socket; 其余节点保留。reason 写入剔除原因供日志断言
int TestFilterRejectNode2(void* /*ctx*/, const UbseSchedExtRequestView* /*request*/,
                          const UbseSchedExtSocketView* socket, char* reason, size_t reasonLen)
{
    if (socket->nodeId != nullptr && std::strcmp(socket->nodeId, "2") == 0) {
        if (reason != nullptr && reasonLen > 0) {
            std::snprintf(reason, reasonLen, "reject node 2");
        }
        return 1;
    }
    return 0;
}

// 一律保留(过滤器扩展 opt-in 但策略放行, 不应破坏默认调度)
int TestFilterKeepAll(void* /*ctx*/, const UbseSchedExtRequestView* /*request*/,
                      const UbseSchedExtSocketView* /*socket*/, char* /*reason*/, size_t /*reasonLen*/)
{
    return 0;
}

// 回调抛异常: 适配层必须隔离, 请求返回错误而不是崩溃/死锁
int TestFilterThrows(void* /*ctx*/, const UbseSchedExtRequestView* /*request*/,
                     const UbseSchedExtSocketView* /*socket*/, char* /*reason*/, size_t /*reasonLen*/)
{
    throw std::runtime_error("filter boom");
}

} // namespace

/**
 * @brief 用例: ExtFilterRejectsAllCandidates
 *
 * 过滤器扩展 opt-in 后按 nodeId 剔除唯一出借节点, 调度应失败(NO_NODE_CAN_LEND),
 * 验证过滤器扩展路径真实参与 FilterNodes, 而不是被静默忽略。
 *
 * 前置状态: 两节点已注册, 全互联链路, ext filter 已注册(moduleCode=0x7004)
 *
 * 测试输入: UbseMemNumaBorrowImportObj{srcSocket:36, extraFilterNames:["TestFilterRejectNode2"], state:SCHEDULING}
 *
 * 预期输出: 返回值 == UBSE_SCHEDULER_ERROR_NO_NODE_CAN_LEND, 无任何出借决策
 */
TEST_F(TestSchedulerEndToEnd, ExtFilterRejectsAllCandidates)
{
    auto& registry = SchedExtRegistry::GetInstance();
    ScopedExtModuleInit initWindow(kExtFilterModuleCode);
    ASSERT_EQ(registry.RegisterFilter(kExtFilterModuleCode, kExtFilterName, TestFilterRejectNode2, nullptr),
              UBSE_SCHED_EXT_OK);

    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    SetupTwoNodeEnv(nodeMap);
    auto& impl = SchedulerImpl::GetInstance();

    auto obj = MakeNumaObj("ext-filter-reject", BYTE_128MB, 36);
    obj.req.extraFilterNames = {kExtFilterName};
    ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_SCHEDULER_ERROR_NO_NODE_CAN_LEND);
    EXPECT_TRUE(obj.algoResult.exportNumaInfos.empty());
}

/**
 * @brief 用例: ExtFilterKeepAllStillSchedules
 *
 * 过滤器扩展 opt-in 但全部放行, 调度应退化为默认行为成功出借,
 * 验证"扩展过滤器只做增量剔除、不改变放行路径"。
 *
 * 前置状态: 两节点已注册, 全互联链路, ext filter 已注册(moduleCode=0x7004)
 *
 * 测试输入: UbseMemNumaBorrowImportObj{srcSocket:36, extraFilterNames:["TestFilterKeepAll"], state:SCHEDULING}
 *
 * 预期输出:
 *   1. 返回值 == UBSE_OK
 *   2. 从节点2借出, exportNumaInfos 非空
 */
TEST_F(TestSchedulerEndToEnd, ExtFilterKeepAllStillSchedules)
{
    auto& registry = SchedExtRegistry::GetInstance();
    ScopedExtModuleInit initWindow(kExtFilterModuleCode);
    ASSERT_EQ(registry.RegisterFilter(kExtFilterModuleCode, "TestFilterKeepAll", TestFilterKeepAll, nullptr),
              UBSE_SCHED_EXT_OK);

    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    SetupTwoNodeEnv(nodeMap);
    auto& impl = SchedulerImpl::GetInstance();

    auto obj = MakeNumaObj("ext-filter-keep", BYTE_128MB, 36);
    obj.req.extraFilterNames = {"TestFilterKeepAll"};
    ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_OK);
    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "2");
}

/**
 * @brief 用例: ExtFilterExceptionIsolated
 *
 * 过滤器回调抛异常: 适配层 try/catch 隔离, 请求返回调度错误码,
 * 验证插件异常不会击穿调度线程(崩溃/死锁)。
 *
 * 前置状态: 两节点已注册, 全互联链路, ext filter 已注册(moduleCode=0x7004)
 *
 * 测试输入: UbseMemNumaBorrowImportObj{srcSocket:36, extraFilterNames:["TestFilterThrows"], state:SCHEDULING}
 *
 * 预期输出: 返回值 != UBSE_OK, 无出借决策
 */
TEST_F(TestSchedulerEndToEnd, ExtFilterExceptionIsolated)
{
    auto& registry = SchedExtRegistry::GetInstance();
    ScopedExtModuleInit initWindow(kExtFilterModuleCode);
    ASSERT_EQ(registry.RegisterFilter(kExtFilterModuleCode, "TestFilterThrows", TestFilterThrows, nullptr),
              UBSE_SCHED_EXT_OK);

    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    SetupTwoNodeEnv(nodeMap);
    auto& impl = SchedulerImpl::GetInstance();

    auto obj = MakeNumaObj("ext-filter-throw", BYTE_128MB, 36);
    obj.req.extraFilterNames = {"TestFilterThrows"};
    auto ret = impl.MemoryObjChangeHandler(obj);
    EXPECT_NE(ret, UBSE_OK);
    EXPECT_TRUE(obj.algoResult.exportNumaInfos.empty());
}

// 请求侧 opt-in 校验(M3): 未注册的过滤器名直接 fail-fast, 不静默按默认链降级
TEST_F(TestSchedulerEndToEnd, ExtFilterUnregisteredNameRejected)
{
    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    SetupTwoNodeEnv(nodeMap);
    auto& impl = SchedulerImpl::GetInstance();

    auto obj = MakeNumaObj("ext-filter-unregistered", BYTE_128MB, 36);
    obj.req.extraFilterNames = {"NotRegisteredFilterName"};
    EXPECT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_SCHEDULER_ERROR_INVAL);
    EXPECT_TRUE(obj.algoResult.exportNumaInfos.empty());
}

} // namespace ubse::mem::scheduler::ut
