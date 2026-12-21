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

#include "test_escape_algorithm_module.h"

#include <dlfcn.h>
#include <climits>
#include <cstring>
#include <string>

#include <mockcpp/mockcpp.hpp>

#include "ubse_logger.h"
#include "escape_algorithm_module.h"
#include "vm_configuration.h"
#include "vm_error.h"

namespace ubse::ut::vm {
using namespace ::vm;

static char g_fakeHandle = 0;

static int FakeEscapeAlgorithmInit(const StrategyConfig&, void(int, const char*))
{
    return 0;
}

static int FakeEscapeAlgorithm(const StrategyConfig&, AlarmNumaInfo&, GlobalNumaInfoMap&, EscapeAction&)
{
    return 0;
}

static char* MockRealpathEcho(const char* path, char* resolved)
{
    if (path == nullptr || resolved == nullptr) {
        return nullptr;
    }
    std::strncpy(resolved, path, PATH_MAX - 1);
    resolved[PATH_MAX - 1] = '\0';
    return resolved;
}

static char* MockRealpathOutsideAllowedPrefix(const char* /* path */, char* resolved)
{
    if (resolved == nullptr) {
        return nullptr;
    }
    std::strncpy(resolved, "/tmp/libstrategy.so", PATH_MAX - 1);
    resolved[PATH_MAX - 1] = '\0';
    return resolved;
}

void TestEscapeAlgorithmModule::SetUp()
{
    Test::SetUp();
    EscapeAlgorithmModule::algorithmHandle = nullptr;
    EscapeAlgorithmModule::escapeAlgorithmInitFunc = nullptr;
    EscapeAlgorithmModule::escapeAlgorithmFunc = nullptr;
}

void TestEscapeAlgorithmModule::TearDown()
{
    GlobalMockObject::verify();
    EscapeAlgorithmModule::algorithmHandle = nullptr;
    EscapeAlgorithmModule::escapeAlgorithmInitFunc = nullptr;
    EscapeAlgorithmModule::escapeAlgorithmFunc = nullptr;
    Test::TearDown();
}

TEST_F(TestEscapeAlgorithmModule, Init_NotAbsolutePath)
{
    VmConfiguration::GetInstance().escapeAlgorithmDir = "relative/libstrategy.so";
    EXPECT_EQ(EscapeAlgorithmModule::Init(), VM_ERROR);
}

TEST_F(TestEscapeAlgorithmModule, Init_RealpathFailed)
{
    VmConfiguration::GetInstance().escapeAlgorithmDir = "/usr/lib64/not_exist_libstrategy.so";
    MOCKER(realpath).stubs().will(returnValue(static_cast<char*>(nullptr)));
    EXPECT_EQ(EscapeAlgorithmModule::Init(), VM_ERROR);
    MOCKER(realpath).reset();
}

TEST_F(TestEscapeAlgorithmModule, Init_PathOutsideAllowedPrefix)
{
    VmConfiguration::GetInstance().escapeAlgorithmDir = "/usr/lib64/libstrategy.so";
    MOCKER(realpath).stubs().will(invoke(MockRealpathOutsideAllowedPrefix));
    EXPECT_EQ(EscapeAlgorithmModule::Init(), VM_ERROR);
    MOCKER(realpath).reset();
}

TEST_F(TestEscapeAlgorithmModule, Init_DlopenFailed)
{
    VmConfiguration::GetInstance().escapeAlgorithmDir = "/usr/lib64/libstrategy.so";
    MOCKER(realpath).stubs().will(invoke(MockRealpathEcho));
    MOCKER(dlopen).stubs().will(returnValue(static_cast<void*>(nullptr)));
    EXPECT_EQ(EscapeAlgorithmModule::Init(), VM_ERROR);
    EXPECT_EQ(EscapeAlgorithmModule::algorithmHandle, nullptr);
    MOCKER(realpath).reset();
    MOCKER(dlopen).reset();
}

TEST_F(TestEscapeAlgorithmModule, Init_Success)
{
    VmConfiguration::GetInstance().escapeAlgorithmDir = "/usr/lib64/libstrategy.so";
    MOCKER(realpath).stubs().will(invoke(MockRealpathEcho));
    MOCKER(dlopen).stubs().will(returnValue(static_cast<void*>(&g_fakeHandle)));
    EXPECT_EQ(EscapeAlgorithmModule::Init(), VM_OK);
    EXPECT_EQ(EscapeAlgorithmModule::algorithmHandle, static_cast<void*>(&g_fakeHandle));
    MOCKER(realpath).reset();
    MOCKER(dlopen).reset();
}

TEST_F(TestEscapeAlgorithmModule, GetEscapeAlgorithmInit_NullThenSuccess)
{
    MOCKER(dlsym).stubs().will(returnValue(static_cast<void*>(nullptr)));
    EXPECT_EQ(EscapeAlgorithmModule::GetEscapeAlgorithmInit(), nullptr);
    MOCKER(dlsym).reset();

    MOCKER(dlsym).stubs().will(returnValue(reinterpret_cast<void*>(&FakeEscapeAlgorithmInit)));
    EXPECT_NE(EscapeAlgorithmModule::GetEscapeAlgorithmInit(), nullptr);
    MOCKER(dlsym).reset();
}

TEST_F(TestEscapeAlgorithmModule, GetEscapeAlgorithmInit_Cached)
{
    EscapeAlgorithmModule::escapeAlgorithmInitFunc = &FakeEscapeAlgorithmInit;
    EXPECT_EQ(EscapeAlgorithmModule::GetEscapeAlgorithmInit(), &FakeEscapeAlgorithmInit);
}

TEST_F(TestEscapeAlgorithmModule, GetStrategyAlgorithm_NullThenSuccess)
{
    MOCKER(dlsym).stubs().will(returnValue(static_cast<void*>(nullptr)));
    EXPECT_EQ(EscapeAlgorithmModule::GetStrategyAlgorithm(), nullptr);
    MOCKER(dlsym).reset();

    MOCKER(dlsym).stubs().will(returnValue(reinterpret_cast<void*>(&FakeEscapeAlgorithm)));
    EXPECT_NE(EscapeAlgorithmModule::GetStrategyAlgorithm(), nullptr);
    MOCKER(dlsym).reset();
}

TEST_F(TestEscapeAlgorithmModule, GetStrategyAlgorithm_Cached)
{
    EscapeAlgorithmModule::escapeAlgorithmFunc = &FakeEscapeAlgorithm;
    EXPECT_EQ(EscapeAlgorithmModule::GetStrategyAlgorithm(), &FakeEscapeAlgorithm);
}

TEST_F(TestEscapeAlgorithmModule, CloseStrategyHandle_NullHandle)
{
    EscapeAlgorithmModule::algorithmHandle = nullptr;
    EXPECT_NO_THROW(EscapeAlgorithmModule::CloseStrategyHandle());
}

TEST_F(TestEscapeAlgorithmModule, CloseStrategyHandle_DlcloseFailed)
{
    EscapeAlgorithmModule::algorithmHandle = &g_fakeHandle;
    EscapeAlgorithmModule::escapeAlgorithmInitFunc = &FakeEscapeAlgorithmInit;
    EscapeAlgorithmModule::escapeAlgorithmFunc = &FakeEscapeAlgorithm;
    MOCKER(dlclose).stubs().will(returnValue(-1));
    EXPECT_NO_THROW(EscapeAlgorithmModule::CloseStrategyHandle());
    EXPECT_EQ(EscapeAlgorithmModule::algorithmHandle, static_cast<void*>(&g_fakeHandle));
    MOCKER(dlclose).reset();
}

TEST_F(TestEscapeAlgorithmModule, CloseStrategyHandle_Success)
{
    EscapeAlgorithmModule::algorithmHandle = &g_fakeHandle;
    EscapeAlgorithmModule::escapeAlgorithmInitFunc = &FakeEscapeAlgorithmInit;
    EscapeAlgorithmModule::escapeAlgorithmFunc = &FakeEscapeAlgorithm;
    MOCKER(dlclose).stubs().will(returnValue(0));
    EscapeAlgorithmModule::CloseStrategyHandle();
    EXPECT_EQ(EscapeAlgorithmModule::algorithmHandle, nullptr);
    EXPECT_EQ(EscapeAlgorithmModule::escapeAlgorithmInitFunc, nullptr);
    EXPECT_EQ(EscapeAlgorithmModule::escapeAlgorithmFunc, nullptr);
    MOCKER(dlclose).reset();
}

TEST_F(TestEscapeAlgorithmModule, VmEscapeLog_AllLevels)
{
    EXPECT_NO_THROW(
        EscapeAlgorithmModule::VmEscapeLog(static_cast<uint32_t>(ubse::log::UbseLogLevel::DEBUG), "debug log"));
    EXPECT_NO_THROW(
        EscapeAlgorithmModule::VmEscapeLog(static_cast<uint32_t>(ubse::log::UbseLogLevel::INFO), "info log"));
    EXPECT_NO_THROW(
        EscapeAlgorithmModule::VmEscapeLog(static_cast<uint32_t>(ubse::log::UbseLogLevel::WARN), "warn log"));
    EXPECT_NO_THROW(
        EscapeAlgorithmModule::VmEscapeLog(static_cast<uint32_t>(ubse::log::UbseLogLevel::ERROR), "error log"));
    EXPECT_NO_THROW(EscapeAlgorithmModule::VmEscapeLog(999U, "unknown level log"));
    EXPECT_NO_THROW(EscapeAlgorithmModule::VmEscapeLog(static_cast<uint32_t>(ubse::log::UbseLogLevel::INFO), nullptr));
}
} // namespace ubse::ut::vm
