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

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

#include "ubse_sched_ext_registry.h"

namespace ubse::sched_ext::ut {

using namespace ubse::sched_ext;

namespace {

// 本套件专用模块码, 与 e2e 用例的 0x7001-0x7003 错开, 避免进程级单例注册互相干扰
constexpr uint16_t kRegistryTestModuleCode = 0x7F01;
constexpr uint16_t kRegistryOtherModuleCode = 0x7F02;

int StubFilter(void* /*ctx*/, const UbseSchedExtRequestView* /*request*/, const UbseSchedExtSocketView* /*socket*/,
               char* /*reason*/, size_t /*reasonLen*/)
{
    return 0;
}

int StubScore(void* /*ctx*/, const UbseSchedExtRequestView* /*request*/, const UbseSchedExtSocketView* /*socket*/,
              double* cost, char* /*reason*/, size_t /*reasonLen*/)
{
    *cost = 0.5;
    return 0;
}

int StubNumaScore(void* /*ctx*/, const UbseSchedExtRequestView* /*request*/, const UbseSchedExtSocketView* /*socket*/,
                  const UbseSchedExtNumaView* /*numa*/, double* cost, char* /*reason*/, size_t /*reasonLen*/)
{
    *cost = 0.5;
    return 0;
}

uint32_t StubPayload(void* /*ctx*/, const UbseSchedExtLenderNumaInput* /*numa*/, char* buf, size_t bufLen)
{
    if (bufLen == 0) {
        return 0;
    }
    buf[0] = 'x';
    return 1;
}

void CleanupRegistry()
{
    auto& registry = SchedExtRegistry::GetInstance();
    registry.UnregisterAll(kRegistryTestModuleCode);
    registry.UnregisterAll(kRegistryOtherModuleCode);
}

std::string MakeNameOfLength(size_t len)
{
    return std::string(len, 'a');
}

} // namespace

class SchedExtRegistryTest : public testing::Test {
protected:
    void SetUp() override
    {
        CleanupRegistry();
        // 模拟插件初始化窗口: 本套件用例默认以 kRegistryTestModuleCode 注册,
        // 需在 S1-01 的注册窗口内, 否则 Register* 一律 INVALID_ARG
        SchedExtRegistry::GetInstance().BeginModuleInit(kRegistryTestModuleCode);
    }

    void TearDown() override
    {
        SchedExtRegistry::GetInstance().EndModuleInit();
        CleanupRegistry();
    }
};

TEST_F(SchedExtRegistryTest, RegisterFilterRejectsInvalidArgs)
{
    auto& registry = SchedExtRegistry::GetInstance();
    EXPECT_EQ(registry.RegisterFilter(kRegistryTestModuleCode, "", StubFilter, nullptr), UBSE_SCHED_EXT_INVALID_ARG);
    EXPECT_EQ(registry.RegisterFilter(kRegistryTestModuleCode, MakeNameOfLength(UBSE_SCHED_EXT_NAME_MAX), StubFilter,
                                      nullptr),
              UBSE_SCHED_EXT_INVALID_ARG);
    EXPECT_EQ(registry.RegisterFilter(kRegistryTestModuleCode, "valid.filter", nullptr, nullptr),
              UBSE_SCHED_EXT_INVALID_ARG);
    // 边界: 最长合法名(63 字符)可注册
    EXPECT_EQ(registry.RegisterFilter(kRegistryTestModuleCode, MakeNameOfLength(UBSE_SCHED_EXT_NAME_MAX - 1),
                                      StubFilter, nullptr),
              UBSE_SCHED_EXT_OK);
}

TEST_F(SchedExtRegistryTest, RegisterScoreRejectsInvalidArgs)
{
    auto& registry = SchedExtRegistry::GetInstance();
    EXPECT_EQ(registry.RegisterScore(kRegistryTestModuleCode, "", 0.5, StubScore, nullptr), UBSE_SCHED_EXT_INVALID_ARG);
    EXPECT_EQ(registry.RegisterScore(kRegistryTestModuleCode, "score.invalid", 0.5, nullptr, nullptr),
              UBSE_SCHED_EXT_INVALID_ARG);
    // 非有限权重(NaN/Inf)拒绝
    EXPECT_EQ(registry.RegisterScore(kRegistryTestModuleCode, "score.nan", std::nan(""), StubScore, nullptr),
              UBSE_SCHED_EXT_INVALID_ARG);
    EXPECT_EQ(registry.RegisterScore(kRegistryTestModuleCode, "score.inf", std::numeric_limits<double>::infinity(),
                                     StubScore, nullptr),
              UBSE_SCHED_EXT_INVALID_ARG);
}

TEST_F(SchedExtRegistryTest, RegisterNumaScoreRejectsInvalidArgs)
{
    auto& registry = SchedExtRegistry::GetInstance();
    EXPECT_EQ(registry.RegisterNumaScore(kRegistryTestModuleCode, "", 0.5, StubNumaScore, nullptr),
              UBSE_SCHED_EXT_INVALID_ARG);
    EXPECT_EQ(registry.RegisterNumaScore(kRegistryTestModuleCode, "numa.invalid", std::nan(""), StubNumaScore, nullptr),
              UBSE_SCHED_EXT_INVALID_ARG);
}

TEST_F(SchedExtRegistryTest, RegisterNumaPayloadRejectsZeroModuleCode)
{
    auto& registry = SchedExtRegistry::GetInstance();
    // moduleCode 0 视为无效, 避免同名信任主体歧义
    EXPECT_EQ(registry.RegisterNumaPayload(0, StubPayload, nullptr), UBSE_SCHED_EXT_INVALID_ARG);
    EXPECT_EQ(registry.RegisterNumaPayload(kRegistryTestModuleCode, nullptr, nullptr), UBSE_SCHED_EXT_INVALID_ARG);
}

// S1-01: 窗口外注册一律拒绝, 防止插件绕过 init 窗口用伪造 moduleCode 注册, dlclose 后残留悬垂回调
TEST_F(SchedExtRegistryTest, RegisterRejectedOutsideInitWindow)
{
    auto& registry = SchedExtRegistry::GetInstance();
    // 关闭 SetUp 开启的窗口, 验证窗口外注册失败
    registry.EndModuleInit();
    EXPECT_EQ(registry.RegisterFilter(kRegistryTestModuleCode, "filter.nowindow", StubFilter, nullptr),
              UBSE_SCHED_EXT_INVALID_ARG);
    EXPECT_EQ(registry.RegisterScore(kRegistryTestModuleCode, "score.nowindow", 0.5, StubScore, nullptr),
              UBSE_SCHED_EXT_INVALID_ARG);
    EXPECT_EQ(registry.RegisterNumaScore(kRegistryTestModuleCode, "numa.nowindow", 0.5, StubNumaScore, nullptr),
              UBSE_SCHED_EXT_INVALID_ARG);
    EXPECT_EQ(registry.RegisterNumaPayload(kRegistryTestModuleCode, StubPayload, nullptr), UBSE_SCHED_EXT_INVALID_ARG);
}

// S1-01: 窗口归属某 moduleCode 时, 其它 moduleCode 注册被拒, moduleCode 不再是插件可自报的身份
TEST_F(SchedExtRegistryTest, RegisterRejectedForMismatchedModuleCode)
{
    auto& registry = SchedExtRegistry::GetInstance();
    EXPECT_EQ(registry.RegisterFilter(kRegistryOtherModuleCode, "filter.wrongcode", StubFilter, nullptr),
              UBSE_SCHED_EXT_INVALID_ARG);
    EXPECT_EQ(registry.RegisterNumaPayload(kRegistryOtherModuleCode, StubPayload, nullptr), UBSE_SCHED_EXT_INVALID_ARG);
}

TEST_F(SchedExtRegistryTest, DuplicateRegistrationReturnsNameConflict)
{
    auto& registry = SchedExtRegistry::GetInstance();
    EXPECT_EQ(registry.RegisterFilter(kRegistryTestModuleCode, "filter.dup", StubFilter, nullptr), UBSE_SCHED_EXT_OK);
    EXPECT_EQ(registry.RegisterFilter(kRegistryTestModuleCode, "filter.dup", StubFilter, nullptr),
              UBSE_SCHED_EXT_NAME_CONFLICT);
    EXPECT_EQ(registry.RegisterScore(kRegistryTestModuleCode, "score.dup", 0.5, StubScore, nullptr), UBSE_SCHED_EXT_OK);
    EXPECT_EQ(registry.RegisterScore(kRegistryTestModuleCode, "score.dup", 0.5, StubScore, nullptr),
              UBSE_SCHED_EXT_NAME_CONFLICT);
    EXPECT_EQ(registry.RegisterNumaScore(kRegistryTestModuleCode, "numa.dup", 0.5, StubNumaScore, nullptr),
              UBSE_SCHED_EXT_OK);
    EXPECT_EQ(registry.RegisterNumaScore(kRegistryTestModuleCode, "numa.dup", 0.5, StubNumaScore, nullptr),
              UBSE_SCHED_EXT_NAME_CONFLICT);
}

TEST_F(SchedExtRegistryTest, ReservedNameRejectsPluginRegistration)
{
    auto& registry = SchedExtRegistry::GetInstance();
    registry.ReserveFilterName("reserved.filter");
    registry.ReserveScoreName("reserved.score");
    registry.ReserveNumaScoreName("reserved.numa");
    EXPECT_EQ(registry.RegisterFilter(kRegistryTestModuleCode, "reserved.filter", StubFilter, nullptr),
              UBSE_SCHED_EXT_NAME_CONFLICT);
    EXPECT_EQ(registry.RegisterScore(kRegistryTestModuleCode, "reserved.score", 0.5, StubScore, nullptr),
              UBSE_SCHED_EXT_NAME_CONFLICT);
    EXPECT_EQ(registry.RegisterNumaScore(kRegistryTestModuleCode, "reserved.numa", 0.5, StubNumaScore, nullptr),
              UBSE_SCHED_EXT_NAME_CONFLICT);
}

TEST_F(SchedExtRegistryTest, UnregisterAllMakesFindReturnNull)
{
    auto& registry = SchedExtRegistry::GetInstance();
    EXPECT_EQ(registry.RegisterFilter(kRegistryTestModuleCode, "filter.off", StubFilter, nullptr), UBSE_SCHED_EXT_OK);
    EXPECT_EQ(registry.RegisterScore(kRegistryTestModuleCode, "score.off", 0.5, StubScore, nullptr), UBSE_SCHED_EXT_OK);
    EXPECT_EQ(registry.RegisterNumaScore(kRegistryTestModuleCode, "numa.off", 0.5, StubNumaScore, nullptr),
              UBSE_SCHED_EXT_OK);
    EXPECT_EQ(registry.RegisterNumaPayload(kRegistryTestModuleCode, StubPayload, nullptr), UBSE_SCHED_EXT_OK);
    EXPECT_NE(registry.FindFilter("filter.off"), nullptr);

    EXPECT_EQ(registry.UnregisterAll(kRegistryTestModuleCode), UBSE_SCHED_EXT_OK);
    EXPECT_EQ(registry.FindFilter("filter.off"), nullptr);
    EXPECT_EQ(registry.FindScore("score.off"), nullptr);
    EXPECT_EQ(registry.FindNumaScore("numa.off"), nullptr);
    UbseSchedExtLenderNumaInput input{};
    EXPECT_TRUE(registry.QueryNumaMetrics(input).empty());
}

TEST_F(SchedExtRegistryTest, UnregisterAllDeactivatesRetainedEntry)
{
    auto& registry = SchedExtRegistry::GetInstance();
    EXPECT_EQ(registry.RegisterFilter(kRegistryTestModuleCode, "filter.retain", StubFilter, nullptr),
              UBSE_SCHED_EXT_OK);
    auto retained = registry.FindFilter("filter.retain");
    ASSERT_NE(retained, nullptr);
    EXPECT_TRUE(retained->active.load());

    EXPECT_EQ(registry.UnregisterAll(kRegistryTestModuleCode), UBSE_SCHED_EXT_OK);
    // 两阶段注销: 阶段1 已把 active 置 false, 在途回调不会再执行
    EXPECT_FALSE(retained->active.load());
}

TEST_F(SchedExtRegistryTest, UnregisterAllOnlyAffectsTargetModule)
{
    auto& registry = SchedExtRegistry::GetInstance();
    EXPECT_EQ(registry.RegisterFilter(kRegistryTestModuleCode, "filter.keep", StubFilter, nullptr), UBSE_SCHED_EXT_OK);
    // 切换注册窗口到另一模块码, 注册第二个模块的回调
    registry.EndModuleInit();
    registry.BeginModuleInit(kRegistryOtherModuleCode);
    EXPECT_EQ(registry.RegisterFilter(kRegistryOtherModuleCode, "filter.gone", StubFilter, nullptr), UBSE_SCHED_EXT_OK);
    registry.EndModuleInit();
    registry.BeginModuleInit(kRegistryTestModuleCode);

    EXPECT_EQ(registry.UnregisterAll(kRegistryOtherModuleCode), UBSE_SCHED_EXT_OK);
    EXPECT_EQ(registry.FindFilter("filter.gone"), nullptr);
    EXPECT_NE(registry.FindFilter("filter.keep"), nullptr);
}

TEST_F(SchedExtRegistryTest, QueryNumaMetricsCollectsValidPayload)
{
    auto& registry = SchedExtRegistry::GetInstance();
    EXPECT_EQ(registry.RegisterNumaPayload(kRegistryTestModuleCode, StubPayload, nullptr), UBSE_SCHED_EXT_OK);
    UbseSchedExtLenderNumaInput input{};
    input.nodeId = "1";
    input.numaId = 0;
    input.numaTotalKb = 1024;
    input.nodeTotalKb = 1024;
    input.numaFreeKb = 512;

    auto metrics = registry.QueryNumaMetrics(input);
    ASSERT_EQ(metrics.size(), 1);
    EXPECT_EQ(metrics[0].moduleCode, kRegistryTestModuleCode);
    EXPECT_EQ(metrics[0].payload, "x");
}

TEST_F(SchedExtRegistryTest, QueryNumaMetricsZeroPayloadReturnsEmpty)
{
    auto& registry = SchedExtRegistry::GetInstance();
    auto zeroPayload = [](void* /*ctx*/, const UbseSchedExtLenderNumaInput* /*numa*/, char* /*buf*/, size_t /*len*/) {
        return 0u; // 返回 0 表示本 NUMA 无该指标
    };
    EXPECT_EQ(registry.RegisterNumaPayload(kRegistryTestModuleCode, zeroPayload, nullptr), UBSE_SCHED_EXT_OK);
    UbseSchedExtLenderNumaInput input{};
    EXPECT_TRUE(registry.QueryNumaMetrics(input).empty());
}

TEST_F(SchedExtRegistryTest, QueryNumaMetricsOversizePayloadReturnsEmpty)
{
    auto& registry = SchedExtRegistry::GetInstance();
    auto oversize = [](void* /*ctx*/, const UbseSchedExtLenderNumaInput* /*numa*/, char* /*buf*/, size_t /*len*/) {
        return static_cast<uint32_t>(UBSE_SCHED_EXT_METRIC_MAX_BYTES + 1); // 超过 buf 容量上限
    };
    EXPECT_EQ(registry.RegisterNumaPayload(kRegistryTestModuleCode, oversize, nullptr), UBSE_SCHED_EXT_OK);
    UbseSchedExtLenderNumaInput input{};
    EXPECT_TRUE(registry.QueryNumaMetrics(input).empty());
}

TEST_F(SchedExtRegistryTest, QueryNumaMetricsThrowingProviderReturnsEmpty)
{
    auto& registry = SchedExtRegistry::GetInstance();
    auto throwing = [](void* /*ctx*/, const UbseSchedExtLenderNumaInput* /*numa*/, char* /*buf*/,
                       size_t /*len*/) -> uint32_t {
        throw std::runtime_error("boom");
    };
    EXPECT_EQ(registry.RegisterNumaPayload(kRegistryTestModuleCode, throwing, nullptr), UBSE_SCHED_EXT_OK);
    UbseSchedExtLenderNumaInput input{};
    EXPECT_TRUE(registry.QueryNumaMetrics(input).empty());
}

TEST_F(SchedExtRegistryTest, QueryNumaMetricsCollectsMultipleProviders)
{
    auto& registry = SchedExtRegistry::GetInstance();
    auto payloadA = [](void* /*ctx*/, const UbseSchedExtLenderNumaInput* /*numa*/, char* buf, size_t bufLen) {
        if (bufLen < 1) {
            return 0u;
        }
        buf[0] = 'a';
        return 1u;
    };
    auto payloadB = [](void* /*ctx*/, const UbseSchedExtLenderNumaInput* /*numa*/, char* buf, size_t bufLen) {
        if (bufLen < 2) {
            return 0u;
        }
        buf[0] = 'b';
        buf[1] = 'c';
        return 2u;
    };
    EXPECT_EQ(registry.RegisterNumaPayload(kRegistryTestModuleCode, payloadA, nullptr), UBSE_SCHED_EXT_OK);
    registry.EndModuleInit();
    registry.BeginModuleInit(kRegistryOtherModuleCode);
    EXPECT_EQ(registry.RegisterNumaPayload(kRegistryOtherModuleCode, payloadB, nullptr), UBSE_SCHED_EXT_OK);
    registry.EndModuleInit();
    registry.BeginModuleInit(kRegistryTestModuleCode);

    UbseSchedExtLenderNumaInput input{};
    auto metrics = registry.QueryNumaMetrics(input);
    ASSERT_EQ(metrics.size(), 2);
    // 快照遍历无序容器, 按 moduleCode 校验集合而不断言顺序
    bool foundA = false;
    bool foundB = false;
    for (const auto& metric : metrics) {
        if (metric.moduleCode == kRegistryTestModuleCode) {
            EXPECT_EQ(metric.payload, "a");
            foundA = true;
        } else if (metric.moduleCode == kRegistryOtherModuleCode) {
            EXPECT_EQ(metric.payload, "bc");
            foundB = true;
        }
    }
    EXPECT_TRUE(foundA);
    EXPECT_TRUE(foundB);
}

} // namespace ubse::sched_ext::ut
