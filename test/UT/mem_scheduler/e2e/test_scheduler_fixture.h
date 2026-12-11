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
#ifndef TEST_SCHEDULER_FIXTURE_H
#define TEST_SCHEDULER_FIXTURE_H

#include <gtest/gtest.h>
#include <cstdint>

#include "ubse_sched_ext_registry.h"
#include "test_scheduler_mock_data.h"

namespace ubse::mem::scheduler::ut {

// 测试专用插件模块码: 用例注册后必须清理, 否则 SchedExtRegistry 进程级单例泄漏,
// 后续用例同名注册 NAME_CONFLICT 形成级联失败(ASSERT 中途失败也不泄漏)
inline constexpr uint16_t kExtNumaScoreModuleCode = 0x7001;
inline constexpr uint16_t kExtParamModuleCode = 0x7002;
inline constexpr uint16_t kPressureModuleCode = 0x7003;
inline constexpr uint16_t kExtFilterModuleCode = 0x7004;

// 注册窗口 RAII: SchedExtRegistry 只接受插件初始化窗口内与 moduleCode 一致的注册,
// 测试直接调注册接口需先开启与用例 moduleCode 一致的窗口(模拟插件 UbsePluginInit 环境), 析构自动关闭
class ScopedExtModuleInit {
public:
    explicit ScopedExtModuleInit(uint16_t moduleCode)
    {
        sched_ext::SchedExtRegistry::GetInstance().BeginModuleInit(moduleCode);
    }
    ~ScopedExtModuleInit()
    {
        sched_ext::SchedExtRegistry::GetInstance().EndModuleInit();
    }
};

class TestSchedulerEndToEnd : public testing::Test {
protected:
    void SetUp() override;
    void TearDown() override;

    void SetPageSize(const std::string& pageSize);
    void SetupRadiusConfig(const std::string& radiusBorrow, const std::string& radiusLender);
    void SetupLenderBalanceConfig(bool enabled);
    void SetupSchedulerMode(const std::string& modeStr, const std::string& tolerance = "", bool lenderBalance = false);
    void SetupFilterTestConfig(const std::string& providerStr, bool providerOk, const std::string& groupStr,
                               bool groupOk);
};

} // namespace ubse::mem::scheduler::ut

#endif
