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

#include "test_escape_algorithm_helper.h"

#include <string>

#include <mockcpp/mockcpp.hpp>

#include "escape_algorithm_helper.h"
#include "vm_configuration.h"
#include "vm_error.h"

namespace ubse::ut::vm {
using namespace ::vm;

static int FakeAlgorithmInitSuccess(const StrategyConfig&, void(int, const char*))
{
    return 0;
}

static int FakeAlgorithmInitFail(const StrategyConfig&, void(int, const char*))
{
    return -1;
}

void TestEscapeAlgorithmHelper::SetUp()
{
    Test::SetUp();
}

void TestEscapeAlgorithmHelper::TearDown()
{
    GlobalMockObject::verify();
    Test::TearDown();
}

TEST_F(TestEscapeAlgorithmHelper, GetInstance_ReturnsSameInstance)
{
    auto& instance1 = EscapeAlgorithmHelper::GetInstance();
    auto& instance2 = EscapeAlgorithmHelper::GetInstance();
    EXPECT_EQ(&instance1, &instance2);
}

TEST_F(TestEscapeAlgorithmHelper, GetStrategyConf_FillAllFields)
{
    MOCKER_CPP(&VmConfiguration::GetBorrowWatermark, std::string(VmConfiguration::*)())
        .stubs()
        .will(returnValue(std::string("80")));
    MOCKER_CPP(&VmConfiguration::GetLowWatermark, std::string(VmConfiguration::*)())
        .stubs()
        .will(returnValue(std::string("20")));
    MOCKER_CPP(&VmConfiguration::GetHighWatermark, std::string(VmConfiguration::*)())
        .stubs()
        .will(returnValue(std::string("90")));
    MOCKER_CPP(&VmConfiguration::GetMaxMemBorrow, float (VmConfiguration::*)() const).stubs().will(returnValue(1.5f));
    MOCKER_CPP(&VmConfiguration::GetMaxMemPerBorrowBytes, uint64_t(VmConfiguration::*)() const)
        .stubs()
        .will(returnValue(static_cast<uint64_t>(1024)));
    MOCKER_CPP(&VmConfiguration::GetMinMemPerBorrowBytes, uint64_t(VmConfiguration::*)() const)
        .stubs()
        .will(returnValue(static_cast<uint64_t>(64)));
    MOCKER_CPP(&VmConfiguration::GetMaxPerTotalMemBorrowBytes, uint64_t(VmConfiguration::*)() const)
        .stubs()
        .will(returnValue(static_cast<uint64_t>(2048)));
    MOCKER_CPP(&VmConfiguration::GetOomEventBorrowBytes, uint64_t(VmConfiguration::*)() const)
        .stubs()
        .will(returnValue(static_cast<uint64_t>(128)));

    StrategyConfig strategyConf;
    EscapeAlgorithmHelper::GetStrategyConf(strategyConf);
    EXPECT_EQ(strategyConf.borrowWatermark, "80");
    EXPECT_EQ(strategyConf.lowWatermark, "20");
    EXPECT_EQ(strategyConf.highWatermark, "90");
    EXPECT_FLOAT_EQ(strategyConf.maxMemBorrow, 1.5f);
    EXPECT_EQ(strategyConf.maxMemPerBorrowBytes, static_cast<uint64_t>(1024));
    EXPECT_EQ(strategyConf.minMemPerBorrowBytes, static_cast<uint64_t>(64));
    EXPECT_EQ(strategyConf.maxPerTotalMemBorrowBytes, static_cast<uint64_t>(2048));
    EXPECT_EQ(strategyConf.oomEventBorrowBytes, static_cast<uint64_t>(128));
}

TEST_F(TestEscapeAlgorithmHelper, Init_ModuleInitFail)
{
    MOCKER(EscapeAlgorithmModule::Init).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(EscapeAlgorithmHelper::Init(), VM_ERROR);
}

TEST_F(TestEscapeAlgorithmHelper, Init_GetInitFuncNull)
{
    MOCKER(EscapeAlgorithmModule::Init).stubs().will(returnValue(VM_OK));
    MOCKER(EscapeAlgorithmModule::GetEscapeAlgorithmInit)
        .stubs()
        .will(returnValue(static_cast<EscapeAlgorithmInitFunc>(nullptr)));
    EXPECT_EQ(EscapeAlgorithmHelper::Init(), VM_ERROR);
}

TEST_F(TestEscapeAlgorithmHelper, Init_AlgorithmInitFail)
{
    MOCKER(EscapeAlgorithmModule::Init).stubs().will(returnValue(VM_OK));
    MOCKER(EscapeAlgorithmModule::GetEscapeAlgorithmInit)
        .stubs()
        .will(returnValue(static_cast<EscapeAlgorithmInitFunc>(&FakeAlgorithmInitFail)));
    MOCKER(EscapeAlgorithmHelper::GetStrategyConf).stubs();
    EXPECT_EQ(EscapeAlgorithmHelper::Init(), VM_ERROR);
}

TEST_F(TestEscapeAlgorithmHelper, Init_Success)
{
    MOCKER(EscapeAlgorithmModule::Init).stubs().will(returnValue(VM_OK));
    MOCKER(EscapeAlgorithmModule::GetEscapeAlgorithmInit)
        .stubs()
        .will(returnValue(static_cast<EscapeAlgorithmInitFunc>(&FakeAlgorithmInitSuccess)));
    MOCKER(EscapeAlgorithmHelper::GetStrategyConf).stubs();
    EXPECT_EQ(EscapeAlgorithmHelper::Init(), VM_OK);
}

TEST_F(TestEscapeAlgorithmHelper, EscapeAlgorithmHandleClose_InvokeClose)
{
    MOCKER(EscapeAlgorithmModule::CloseStrategyHandle).expects(once());
    EscapeAlgorithmHelper::EscapeAlgorithmHandleClose();
}
} // namespace ubse::ut::vm
