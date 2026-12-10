/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2024-2024. All rights reserved.
 */

#include "test_vm_http_util.h"
#include <mempooling/mempooling_module.h>
#include <securec.h>
#include <cstring>
#include <stdexcept>
#include "mockcpp/mockcpp.hpp"
#include "response_info_message.h"
#include "vm_error.h"
#include "vm_http_util.h"

using namespace vm;

namespace ubse::ut::vm {
static const int PID = 123;
static const std::string NODE = "Node0";
static const int SCANTIME_WARTER = 200;
static const int SCANTIME_HAM = 5;

void TestVmHttpUtil::SetUp()
{
    Test::SetUp();
}

void TestVmHttpUtil::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

uint32_t UBSRMRSSmapAddProcessTrackingFuncMockSuccess(const std::vector<pid_t>& pidVec,
                                                      const std::vector<uint32_t>& scanTimeVec, int scanType,
                                                      const std::optional<std::vector<uint32_t>>&)
{
    return VM_OK;
}
uint32_t UBSRMRSSmapAddProcessTrackingFuncMockError(const std::vector<pid_t>& pidVec,
                                                    const std::vector<uint32_t>& scanTimeVec, int scanType,
                                                    const std::optional<std::vector<uint32_t>>&)
{
    return VM_ERROR;
}
::vm::mempooling::UBSRMRSSmapAddProcessTrackingFunc UBSRMRSSmapAddProcessTrackingFuncError()
{
    return UBSRMRSSmapAddProcessTrackingFuncMockError;
}
::vm::mempooling::UBSRMRSSmapAddProcessTrackingFunc UBSRMRSSmapAddProcessTrackingFuncSuccess()
{
    return UBSRMRSSmapAddProcessTrackingFuncMockSuccess;
}
TEST_F(TestVmHttpUtil, AddProcessTracking)
{
    MOCKER(&mempooling::MempoolingModule::UBSRMRSSmapAddProcessTracking)
        .stubs()
        .will(invoke(UBSRMRSSmapAddProcessTrackingFuncSuccess));
    VmResult result = HttpUtil::AddProcessTracking(PID, SCANTIME_HAM, 1);
    EXPECT_EQ(result, VM_OK);
    GlobalMockObject::verify();

    MOCKER(&mempooling::MempoolingModule::UBSRMRSSmapAddProcessTracking)
        .stubs()
        .will(invoke(UBSRMRSSmapAddProcessTrackingFuncError));
    result = HttpUtil::AddProcessTracking(PID, SCANTIME_WARTER, 0);
    EXPECT_EQ(result, VM_ERROR);
    GlobalMockObject::verify();
}
uint32_t UBSRMRSSmapRemoveProcessTrackingFuncMockSuccess(const std::vector<pid_t>& pidVec, int flags = 0)
{
    return VM_OK;
}
uint32_t UBSRMRSSmapRemoveProcessTrackingFuncMockError(const std::vector<pid_t>& pidVec, int flags = 0)
{
    return VM_ERROR;
}
::vm::mempooling::UBSRMRSSmapRemoveProcessTrackingFunc UBSRMRSSmapRemoveProcessTrackingFuncError()
{
    return UBSRMRSSmapRemoveProcessTrackingFuncMockError;
}
::vm::mempooling::UBSRMRSSmapRemoveProcessTrackingFunc UBSRMRSSmapRemoveProcessTrackingFuncSuccess()
{
    return UBSRMRSSmapRemoveProcessTrackingFuncMockSuccess;
}
TEST_F(TestVmHttpUtil, RemoveProcessTracking)
{
    MOCKER(&mempooling::MempoolingModule::UBSRMRSSmapRemoveProcessTracking)
        .stubs()
        .will(invoke(UBSRMRSSmapRemoveProcessTrackingFuncSuccess));
    VmResult result = HttpUtil::RemoveProcessTracking(PID);
    EXPECT_EQ(result, VM_OK);
    GlobalMockObject::verify();

    MOCKER(&mempooling::MempoolingModule::UBSRMRSSmapRemoveProcessTracking)
        .stubs()
        .will(invoke(UBSRMRSSmapRemoveProcessTrackingFuncError));
    result = HttpUtil::RemoveProcessTracking(PID);
    EXPECT_EQ(result, VM_ERROR);
    GlobalMockObject::verify();
}

uint32_t UBSRMRSSmapEnableProcessMigrateFuncMockSuccess(const std::vector<pid_t>& pidVec, int enable, int flags = 0)
{
    return VM_OK;
}

uint32_t UBSRMRSSmapEnableProcessMigrateFuncMockError(const std::vector<pid_t>& pidVec, int enable, int flags = 0)
{
    return VM_ERROR;
}

::vm::mempooling::UBSRMRSSmapEnableProcessMigrateFunc UBSRMRSSmapEnableProcessMigrateFuncError()
{
    return UBSRMRSSmapEnableProcessMigrateFuncMockError;
}

::vm::mempooling::UBSRMRSSmapEnableProcessMigrateFunc UBSRMRSSmapEnableProcessMigrateFuncSuccess()
{
    return UBSRMRSSmapEnableProcessMigrateFuncMockSuccess;
}

TEST_F(TestVmHttpUtil, EnableProcessMigrate)
{
    MOCKER(&mempooling::MempoolingModule::UBSRMRSSmapEnableProcessMigrate)
        .stubs()
        .will(invoke(UBSRMRSSmapEnableProcessMigrateFuncSuccess));
    VmResult result = HttpUtil::EnableProcessMigrate(PID, false);
    EXPECT_EQ(result, VM_OK);
    GlobalMockObject::verify();
    MOCKER(&mempooling::MempoolingModule::UBSRMRSSmapEnableProcessMigrate)
        .stubs()
        .will(invoke(UBSRMRSSmapEnableProcessMigrateFuncError));
    result = HttpUtil::EnableProcessMigrate(PID, true);
    EXPECT_EQ(result, VM_ERROR);
    GlobalMockObject::verify();
}

// ===== AddProcessTracking: function pointer null / exception branches =====
::vm::mempooling::UBSRMRSSmapAddProcessTrackingFunc UBSRMRSSmapAddProcessTrackingFuncNull()
{
    return nullptr;
}

uint32_t UBSRMRSSmapAddProcessTrackingFuncMockThrow(const std::vector<pid_t>&, const std::vector<uint32_t>&, int,
                                                    const std::optional<std::vector<uint32_t>>&)
{
    throw std::runtime_error("mock add process tracking throw");
}

::vm::mempooling::UBSRMRSSmapAddProcessTrackingFunc UBSRMRSSmapAddProcessTrackingFuncThrow()
{
    return UBSRMRSSmapAddProcessTrackingFuncMockThrow;
}

TEST_F(TestVmHttpUtil, AddProcessTrackingNullFunc)
{
    MOCKER(&mempooling::MempoolingModule::UBSRMRSSmapAddProcessTracking)
        .stubs()
        .will(invoke(UBSRMRSSmapAddProcessTrackingFuncNull));
    VmResult result = HttpUtil::AddProcessTracking(PID, SCANTIME_HAM, 1);
    EXPECT_EQ(result, VM_ERROR);
    GlobalMockObject::verify();
}

TEST_F(TestVmHttpUtil, AddProcessTrackingThrowException)
{
    MOCKER(&mempooling::MempoolingModule::UBSRMRSSmapAddProcessTracking)
        .stubs()
        .will(invoke(UBSRMRSSmapAddProcessTrackingFuncThrow));
    VmResult result = HttpUtil::AddProcessTracking(PID, SCANTIME_HAM, 1);
    EXPECT_EQ(result, VM_ERROR);
    GlobalMockObject::verify();
}

// ===== RemoveProcessTracking: function pointer null / exception branches =====
::vm::mempooling::UBSRMRSSmapRemoveProcessTrackingFunc UBSRMRSSmapRemoveProcessTrackingFuncNull()
{
    return nullptr;
}

uint32_t UBSRMRSSmapRemoveProcessTrackingFuncMockThrow(const std::vector<pid_t>&, int)
{
    throw std::runtime_error("mock remove process tracking throw");
}

::vm::mempooling::UBSRMRSSmapRemoveProcessTrackingFunc UBSRMRSSmapRemoveProcessTrackingFuncThrow()
{
    return UBSRMRSSmapRemoveProcessTrackingFuncMockThrow;
}

TEST_F(TestVmHttpUtil, RemoveProcessTrackingNullFunc)
{
    MOCKER(&mempooling::MempoolingModule::UBSRMRSSmapRemoveProcessTracking)
        .stubs()
        .will(invoke(UBSRMRSSmapRemoveProcessTrackingFuncNull));
    VmResult result = HttpUtil::RemoveProcessTracking(PID);
    EXPECT_EQ(result, VM_ERROR);
    GlobalMockObject::verify();
}

TEST_F(TestVmHttpUtil, RemoveProcessTrackingThrowException)
{
    MOCKER(&mempooling::MempoolingModule::UBSRMRSSmapRemoveProcessTracking)
        .stubs()
        .will(invoke(UBSRMRSSmapRemoveProcessTrackingFuncThrow));
    VmResult result = HttpUtil::RemoveProcessTracking(PID);
    EXPECT_EQ(result, VM_ERROR);
    GlobalMockObject::verify();
}

// ===== EnableProcessMigrate: function pointer null / exception branches =====
::vm::mempooling::UBSRMRSSmapEnableProcessMigrateFunc UBSRMRSSmapEnableProcessMigrateFuncNull()
{
    return nullptr;
}

uint32_t UBSRMRSSmapEnableProcessMigrateFuncMockThrow(const std::vector<pid_t>&, int, int)
{
    throw std::runtime_error("mock enable process migrate throw");
}

::vm::mempooling::UBSRMRSSmapEnableProcessMigrateFunc UBSRMRSSmapEnableProcessMigrateFuncThrow()
{
    return UBSRMRSSmapEnableProcessMigrateFuncMockThrow;
}

TEST_F(TestVmHttpUtil, EnableProcessMigrateNullFunc)
{
    MOCKER(&mempooling::MempoolingModule::UBSRMRSSmapEnableProcessMigrate)
        .stubs()
        .will(invoke(UBSRMRSSmapEnableProcessMigrateFuncNull));
    VmResult result = HttpUtil::EnableProcessMigrate(PID, true);
    EXPECT_EQ(result, VM_ERROR);
    GlobalMockObject::verify();
}

TEST_F(TestVmHttpUtil, EnableProcessMigrateThrowException)
{
    MOCKER(&mempooling::MempoolingModule::UBSRMRSSmapEnableProcessMigrate)
        .stubs()
        .will(invoke(UBSRMRSSmapEnableProcessMigrateFuncThrow));
    VmResult result = HttpUtil::EnableProcessMigrate(PID, true);
    EXPECT_EQ(result, VM_ERROR);
    GlobalMockObject::verify();
}

// ===== ToUbseByteBuffer: success / memcpy failure branches =====
TEST_F(TestVmHttpUtil, ToUbseByteBufferSuccess)
{
    const std::string body = "hello";
    UbseByteBuffer resp{};
    VmResult result = HttpUtil::ToUbseByteBuffer(body, resp);
    EXPECT_EQ(result, VM_OK);
    EXPECT_EQ(resp.len, body.size());
    ASSERT_NE(resp.data, nullptr);
    EXPECT_EQ(memcmp(resp.data, body.data(), body.size()), 0);
    ASSERT_TRUE(static_cast<bool>(resp.freeFunc));
    resp.freeFunc(resp.data);
    resp.data = nullptr;
}

TEST_F(TestVmHttpUtil, ToUbseByteBufferMemcpyFail)
{
    MOCKER(memcpy_s).stubs().will(returnValue(1));
    const std::string body = "hello";
    UbseByteBuffer resp{};
    VmResult result = HttpUtil::ToUbseByteBuffer(body, resp);
    EXPECT_NE(result, VM_OK);
    EXPECT_EQ(result, 1);
    EXPECT_EQ(resp.data, nullptr);
    MOCKER(memcpy_s).reset();
}

// ===== SetResp: success / serialize failure / memcpy failure branches =====
TEST_F(TestVmHttpUtil, SetRespSuccess)
{
    UbseByteBuffer resp{};
    VmResult result = HttpUtil::SetResp(resp, VM_OK, "ok");
    EXPECT_EQ(result, VM_OK);
    EXPECT_GT(resp.len, 0u);
    ASSERT_NE(resp.data, nullptr);
    ASSERT_TRUE(static_cast<bool>(resp.freeFunc));
    resp.freeFunc(resp.data);
    resp.data = nullptr;
}

TEST_F(TestVmHttpUtil, SetRespSerializeFail)
{
    const std::string oversizedMsg(70000, 'x');
    UbseByteBuffer resp{};
    VmResult result = HttpUtil::SetResp(resp, VM_OK, oversizedMsg);
    EXPECT_EQ(result, VM_ERROR);
    EXPECT_EQ(resp.data, nullptr);
}

TEST_F(TestVmHttpUtil, SetRespMemcpyFail)
{
    MOCKER(memcpy_s).stubs().will(returnValue(1));
    UbseByteBuffer resp{};
    VmResult result = HttpUtil::SetResp(resp, VM_OK, "ok");
    EXPECT_EQ(result, VM_ERROR);
    EXPECT_EQ(resp.data, nullptr);
    MOCKER(memcpy_s).reset();
}

} // namespace ubse::ut::vm
