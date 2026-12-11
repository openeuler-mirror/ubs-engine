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

#include "test_case_conf.h"
#include <stdexcept>
#include <thread>
#include "ubse_com.h"
#include "ubse_storage.h"
#include "case_conf.h"
#include "mempooling_module.h"
#include "mockcpp/mockcpp.hpp"
#include "rack_vm_plugin.h"
#include "router.h"
#include "securec.h"
#include "vm_configuration.h"
#include "vm_json_util.h"
#include "vm_string_util.h"

using namespace vm;
using namespace vm::mempooling;
using namespace ubse::com;
using namespace ubse::storage;
namespace ubse::ut::vm {

namespace {
struct ExitFlagGuard {
    explicit ExitFlagGuard(bool value)
    {
        VmConfiguration::exitFlag.store(value);
    }
    ~ExitFlagGuard()
    {
        VmConfiguration::exitFlag.store(false);
    }
};
} // namespace

void TestCaseConf::SetUp()
{
    Test::SetUp();
}

void TestCaseConf::TearDown()
{
    GlobalMockObject::verify();
    Test::TearDown();
}

VmResult MockQueryCaseAndOverCommitmentRatio(CaseAndOvercommitmentRatio& caseConf)
{
    caseConf.curCase = OVER_COMMITMENT_CASE;
    caseConf.overCommitmentRatio = MAX_OVER_COMMITMENT_RATIO;
    return VM_OK;
}

TEST_F(TestCaseConf, InitTest)
{
    MOCKER(CaseConf::QueryCaseAndOverCommitmentRatio).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(CaseConf::GetInstance().Init(), VM_OK);
    MOCKER(CaseConf::QueryCaseAndOverCommitmentRatio).reset();
    MOCKER(CaseConf::QueryCaseAndOverCommitmentRatio).stubs().will(invoke(MockQueryCaseAndOverCommitmentRatio));
    MOCKER(memcpy_s).stubs().will(returnValue(1));
    EXPECT_EQ(CaseConf::GetInstance().Init(), VM_ERROR);
    MOCKER(memcpy_s).reset();
    EXPECT_EQ(CaseConf::GetInstance().Init(), VM_OK);
}

TEST_F(TestCaseConf, QueryCaseAndOverCommitmentRatioTest)
{
    CaseAndOvercommitmentRatio caseConf{};
    MOCKER(UbseStorageQueryData).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(CaseConf::GetInstance().QueryCaseAndOverCommitmentRatio(caseConf), VM_ERROR);
    MOCKER(UbseStorageQueryData).reset();
    MOCKER(UbseStorageQueryData).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(CaseConf::GetInstance().QueryCaseAndOverCommitmentRatio(caseConf), VM_OK);
}

TEST_F(TestCaseConf, UbseStorageDealDataTest)
{
    std::string str = "caseType:overCommitment;overCommitment:1.25";
    auto data = reinterpret_cast<uint8_t*>(str.data());
    const UbseByteBuffer buff = {.data = data, .len = str.length()};
    CaseAndOvercommitmentRatio caseAndOvercommitmentRatio{};
    CaseConf::GetInstance().UbseStorageDealData("", "", buff, nullptr);
    CaseConf::GetInstance().UbseStorageDealData("", "", buff, &caseAndOvercommitmentRatio);
}

void MockUbsePluginDeInit()
{
    return;
}

VmResult MockQueryCaseAndOverCommitmentRatio2(CaseAndOvercommitmentRatio& caseConf)
{
    caseConf.curCase = MEM_FRAGMENTATION_CASE;
    caseConf.overCommitmentRatio = MEM_FRAGMENTATION_RATIO;
    return VM_OK;
}

uint32_t UBSRMRSSetRunModeSuccess(const int& runMode)
{
    return VM_OK;
}

uint32_t UBSRMRSSetRunModeFail(const int& runMode)
{
    return VM_ERROR;
}

UBSRMRSSetRunModeFunc MockUBSRMRSSetRunModeSuccess()
{
    return UBSRMRSSetRunModeSuccess;
}

UBSRMRSSetRunModeFunc MockUBSRMRSSetRunModeFail()
{
    return UBSRMRSSetRunModeFail;
}

TEST_F(TestCaseConf, RunQueryCaseConfTestRunSetRunModeWithNullptr)
{
    MOCKER(MempoolingModule::UBSRMRSSetRunMode).stubs().will(returnValue(UBSRMRSSetRunModeFunc(nullptr)));
    auto ret = CaseConf::SetMemPoolingRunMode(OVER_COMMITMENT_CASE);
    EXPECT_EQ(ret, false);
}

TEST_F(TestCaseConf, RunQueryCaseConfTestRunSetRunMode)
{
    MOCKER(MempoolingModule::UBSRMRSSetRunMode).stubs().will(invoke(MockUBSRMRSSetRunModeSuccess));
    auto ret = CaseConf::SetMemPoolingRunMode(OVER_COMMITMENT_CASE);
    EXPECT_EQ(ret, true);
    ret = CaseConf::SetMemPoolingRunMode(MEM_FRAGMENTATION_CASE);
    EXPECT_EQ(ret, true);
    MOCKER(MempoolingModule::UBSRMRSSetRunMode).reset();

    MOCKER(MempoolingModule::UBSRMRSSetRunMode).stubs().will(invoke(MockUBSRMRSSetRunModeFail));
    ret = CaseConf::SetMemPoolingRunMode(OVER_COMMITMENT_CASE);
    EXPECT_EQ(ret, false);
    MOCKER(MempoolingModule::UBSRMRSSetRunMode).reset();
    GlobalMockObject::verify();
}

TEST_F(TestCaseConf, CaseConfResultParamToJsonTest)
{
    CaseConfResultParam caseResult = {.ret = 1, .msg = "success", .data = "success"};
    MOCKER(VMJsonUtil::VMConvertMap2JsonStr).stubs().will(returnValue(false));
    EXPECT_EQ(caseResult.ToJson(), "");
    MOCKER(VMJsonUtil::VMConvertMap2JsonStr).reset();
    MOCKER(VMJsonUtil::VMConvertMap2JsonStr).stubs().will(returnValue(true));
    EXPECT_EQ(caseResult.ToJson(), "");
    GlobalMockObject::verify();
}

TEST_F(TestCaseConf, CaseConfParamFromJsonTest)
{
    CaseConfParam caseParam{};
    std::string overCommitmentStr = R"({"caseType": "overCommitment", "overCommitment": 1.25})";
    CaseConfResultParam caseResult = {.ret = 1, .msg = "success", .data = "success"};
    MOCKER(VMJsonUtil::VMConvertJsonStr2Map).stubs().will(returnValue(false));
    EXPECT_EQ(caseParam.FromJson(overCommitmentStr), false);
    MOCKER(VMJsonUtil::VMConvertJsonStr2Map).reset();
    MOCKER(VmStringUtil::SafeStof).stubs().will(throws(std::invalid_argument("Invalid argument: ff")));
    EXPECT_EQ(caseParam.FromJson(overCommitmentStr), false);
    MOCKER(VmStringUtil::SafeStof).reset();
    EXPECT_EQ(caseParam.FromJson(overCommitmentStr), true);
    GlobalMockObject::verify();
}

TEST_F(TestCaseConf, CaseAndOvercommitmentRatioDeserialTest)
{
    std::string caseConf = "aaa";
    CaseAndOvercommitmentRatio caseAndOvercommitmentRatio{};
    auto ret = CaseConf::GetInstance().CaseAndOvercommitmentRatioDeserial(caseConf, caseAndOvercommitmentRatio);
    EXPECT_EQ(ret, VM_ERROR);
    caseConf = "caseType:overCommitment;overCommitment:1.250000";
    ret = CaseConf::GetInstance().CaseAndOvercommitmentRatioDeserial(caseConf, caseAndOvercommitmentRatio);
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestCaseConf, CaseConfInit_EmptyCaseConf)
{
    auto ret = CaseConf::GetInstance().Init();
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestCaseConf, CaseConfInit)
{
    CaseAndOvercommitmentRatio caseConf{"memFragmentation", 1.25, 0};
    MOCKER(CaseConf::QueryCaseAndOverCommitmentRatio).stubs().with(outBound(caseConf)).will(returnValue(VM_OK));
    auto ret = CaseConf::GetInstance().Init();
    EXPECT_EQ(ret, VM_OK);
    GlobalMockObject::verify();
}

UBSRMRSSetRunModeFunc MockerRunMode()
{
    return [](const int&) {
        return VM_OK;
    };
}

UBSRMRSSetWaterMarkFunc MockerSetWaterMarkFunc()
{
    return [](const WaterMark&) {
        return VM_OK;
    };
}

UBSRMRSSetWaterMarkFunc MockerSetWaterMarkFail()
{
    return [](const WaterMark&) {
        return VM_ERROR;
    };
}

TEST(CaseConfTest, SetMemPoolingWaterMarkWithNullptr)
{
    MOCKER(MempoolingModule::UBSRMRSSetWaterMark).stubs().will(returnValue(UBSRMRSSetWaterMarkFunc(nullptr)));
    auto ret = CaseConf::SetMemPoolingWaterMark();
    EXPECT_EQ(ret, false);
    GlobalMockObject::verify();
}

TEST(CaseConfTest, SetMemPoolingWaterMark)
{
    MOCKER(MempoolingModule::UBSRMRSSetWaterMark).stubs().will(invoke(MockerSetWaterMarkFunc));
    MOCKER(&VmConfiguration::GetBorrowWatermark).stubs().will(returnValue(std::string("80")));
    MOCKER(&VmConfiguration::GetLowWatermark).stubs().will(returnValue(std::string("20")));
    auto ret = CaseConf::SetMemPoolingWaterMark();
    EXPECT_EQ(ret, true);
    MOCKER(MempoolingModule::UBSRMRSSetWaterMark).reset();
    MOCKER(MempoolingModule::UBSRMRSSetWaterMark).stubs().will(invoke(MockerSetWaterMarkFail));
    ret = CaseConf::SetMemPoolingWaterMark();
    EXPECT_EQ(ret, false);

    MOCKER(&VmConfiguration::GetBorrowWatermark).reset();
    MOCKER(&VmConfiguration::GetBorrowWatermark).stubs().will(returnValue(std::string("abc")));
    ret = CaseConf::SetMemPoolingWaterMark();
    EXPECT_EQ(ret, false);
    GlobalMockObject::verify();
}

TEST(CaseConfTest, SetCaseConfToDB)
{
    CaseConfParam param{.caseType = "overCommitment", .overCommitmentRatio = 1.25};
    MOCKER(UbseStoragePutData).stubs().will(returnValue(0));
    auto ret = SetCaseConfToDB(param);
    EXPECT_EQ(ret, VM_OK);
    GlobalMockObject::verify();
}

VmResult MockQueryOverCommitmentCase(CaseAndOvercommitmentRatio& caseConf)
{
    caseConf.curCase = OVER_COMMITMENT_CASE;
    caseConf.overCommitmentRatio = 1.25f;
    return VM_OK;
}

VmResult MockQueryUnknownCase(CaseAndOvercommitmentRatio& caseConf)
{
    caseConf.curCase = "unknownCase";
    caseConf.overCommitmentRatio = 1.25f;
    return VM_OK;
}

uint32_t ThrowUBSRMRSSetRunMode(const int& /* runMode */)
{
    throw std::runtime_error("rmrs is not ready");
}

UBSRMRSSetRunModeFunc MockUBSRMRSSetRunModeThrow()
{
    return ThrowUBSRMRSSetRunMode;
}

TEST_F(TestCaseConf, Init_OverCommitmentCase)
{
    MOCKER(CaseConf::QueryCaseAndOverCommitmentRatio).stubs().will(invoke(MockQueryOverCommitmentCase));
    EXPECT_EQ(CaseConf::GetInstance().Init(), VM_OK);
    GlobalMockObject::verify();
}

TEST_F(TestCaseConf, Init_UnknownCaseDoesNotCache)
{
    MOCKER(CaseConf::QueryCaseAndOverCommitmentRatio).stubs().will(invoke(MockQueryUnknownCase));
    EXPECT_EQ(CaseConf::GetInstance().Init(), VM_OK);
    GlobalMockObject::verify();
}

TEST_F(TestCaseConf, CaseAndOvercommitmentRatioDeserial_MissingFieldsOrOutOfRange)
{
    CaseAndOvercommitmentRatio caseConf{};
    EXPECT_EQ(CaseConf::GetInstance().CaseAndOvercommitmentRatioDeserial("caseType:overCommitment", caseConf),
              VM_ERROR);
    EXPECT_EQ(CaseConf::GetInstance().CaseAndOvercommitmentRatioDeserial("overCommitment:1.25", caseConf), VM_ERROR);
    EXPECT_EQ(CaseConf::GetInstance().CaseAndOvercommitmentRatioDeserial("caseType:overCommitment;overCommitment:2.50",
                                                                         caseConf),
              VM_ERROR);
    EXPECT_EQ(CaseConf::GetInstance().CaseAndOvercommitmentRatioDeserial("caseType:overCommitment;overCommitment:0.50",
                                                                         caseConf),
              VM_ERROR);
}

TEST_F(TestCaseConf, SetMemPoolingRunMode_Exception)
{
    MOCKER(MempoolingModule::UBSRMRSSetRunMode).stubs().will(invoke(MockUBSRMRSSetRunModeThrow));
    EXPECT_FALSE(CaseConf::SetMemPoolingRunMode(OVER_COMMITMENT_CASE));
    GlobalMockObject::verify();
}

TEST_F(TestCaseConf, RunQueryCaseConf_ExitFlagSet)
{
    ExitFlagGuard guard(true);
    EXPECT_NO_THROW(CaseConf::RunQueryCaseConf());
}

TEST_F(TestCaseConf, SetMemPoolingParams_ExitFlagSet)
{
    ExitFlagGuard guard(true);
    EXPECT_NO_THROW(CaseConf::SetMemPoolingParams(OVER_COMMITMENT_CASE));
}

TEST_F(TestCaseConf, CaseRegisterRun_ThenStop)
{
    ExitFlagGuard guard(true);
    CaseConf::CaseRegisterRun();
    CaseConf::Stop();
    EXPECT_FALSE(CaseConf::queryThread.joinable());
}

TEST_F(TestCaseConf, SetCaseConfToDB_MemcpyFail)
{
    CaseConfParam param{.caseType = "overCommitment", .overCommitmentRatio = 1.25};
    MOCKER(memcpy_s).stubs().will(returnValue(1));
    EXPECT_EQ(SetCaseConfToDB(param), VM_ERROR);
    GlobalMockObject::verify();
}

TEST_F(TestCaseConf, SetCaseConfToDB_PutDataFail)
{
    CaseConfParam param{.caseType = "overCommitment", .overCommitmentRatio = 1.25};
    MOCKER(UbseStoragePutData).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(SetCaseConfToDB(param), VM_ERROR);
    GlobalMockObject::verify();
}

TEST_F(TestCaseConf, CaseConfResultParamToJson_Success)
{
    CaseConfResultParam caseResult = {.ret = 0, .msg = "success", .data = "data"};
    auto json = caseResult.ToJson();
    EXPECT_FALSE(json.empty());
    EXPECT_NE(json.find("success"), std::string::npos);
}

TEST_F(TestCaseConf, UbseStorageDealData_WhenBufferDataIsNull)
{
    CaseAndOvercommitmentRatio caseConf{};
    UbseByteBuffer buff{};
    buff.data = nullptr;
    buff.len = 0;
    CaseConf::GetInstance().UbseStorageDealData(CASE_CONF_KEY_PREFIX, CASE_CONF_KEY, buff, &caseConf);
    EXPECT_TRUE(caseConf.curCase.empty());
    EXPECT_FLOAT_EQ(caseConf.overCommitmentRatio, 0.0f);
}

TEST_F(TestCaseConf, CaseAndOvercommitmentRatioDeserial_InvalidRatioString)
{
    CaseAndOvercommitmentRatio caseConf{};
    EXPECT_EQ(CaseConf::GetInstance().CaseAndOvercommitmentRatioDeserial(
                  "caseType:overCommitment;overCommitment:not_a_number", caseConf),
              VM_ERROR);
}

TEST_F(TestCaseConf, CaseAndOvercommitmentRatioDeserial_BoundaryRatios)
{
    CaseAndOvercommitmentRatio memFrag{};
    EXPECT_EQ(CaseConf::GetInstance().CaseAndOvercommitmentRatioDeserial("caseType:memFragmentation;overCommitment:1.0",
                                                                         memFrag),
              VM_OK);
    EXPECT_EQ(memFrag.curCase, MEM_FRAGMENTATION_CASE);
    EXPECT_FLOAT_EQ(memFrag.overCommitmentRatio, MEM_FRAGMENTATION_RATIO);

    CaseAndOvercommitmentRatio overCommit{};
    EXPECT_EQ(CaseConf::GetInstance().CaseAndOvercommitmentRatioDeserial("caseType:overCommitment;overCommitment:1.8",
                                                                         overCommit),
              VM_OK);
    EXPECT_EQ(overCommit.curCase, OVER_COMMITMENT_CASE);
    EXPECT_FLOAT_EQ(overCommit.overCommitmentRatio, MAX_OVER_COMMITMENT_RATIO);
}

TEST_F(TestCaseConf, CaseRegisterRun_JoinsExistingThread)
{
    ExitFlagGuard guard(true);
    CaseConf::CaseRegisterRun();
    CaseConf::CaseRegisterRun();
    CaseConf::Stop();
    EXPECT_FALSE(CaseConf::queryThread.joinable());
    EXPECT_NO_THROW(CaseConf::Stop());
}

TEST_F(TestCaseConf, RunQueryCaseConf_OverCommitmentCaseInjectsParams)
{
    VmConfiguration::exitFlag.store(false);
    VmConfiguration::GetInstance().SetMaxMemBorrow(0.0f);
    MOCKER(CaseConf::QueryCaseAndOverCommitmentRatio).stubs().will(invoke(MockQueryOverCommitmentCase));
    MOCKER(CaseConf::SetMemPoolingParams).stubs().will(ignoreReturnValue());
    MOCKER(StrategyInit).expects(once()).will(returnValue(VM_OK));
    CaseConf::RunQueryCaseConf();
    EXPECT_FLOAT_EQ(VmConfiguration::GetInstance().GetMaxMemBorrow(), 0.25f);
    VmConfiguration::GetInstance().SetMaxMemBorrow(0.0f);
    GlobalMockObject::verify();
}

TEST_F(TestCaseConf, RunQueryCaseConf_StrategyInitFailDeInits)
{
    VmConfiguration::exitFlag.store(false);
    VmConfiguration::GetInstance().SetMaxMemBorrow(0.0f);
    MOCKER(CaseConf::QueryCaseAndOverCommitmentRatio).stubs().will(invoke(MockQueryOverCommitmentCase));
    MOCKER(CaseConf::SetMemPoolingParams).stubs().will(ignoreReturnValue());
    MOCKER(StrategyInit).expects(once()).will(returnValue(VM_ERROR));
    MOCKER(UbsePluginDeInit).expects(once());
    CaseConf::RunQueryCaseConf();
    EXPECT_FLOAT_EQ(VmConfiguration::GetInstance().GetMaxMemBorrow(), 0.25f);
    VmConfiguration::GetInstance().SetMaxMemBorrow(0.0f);
    GlobalMockObject::verify();
}

TEST_F(TestCaseConf, RunQueryCaseConf_MemFragmentationCaseRegisters)
{
    VmConfiguration::exitFlag.store(false);
    MOCKER(CaseConf::QueryCaseAndOverCommitmentRatio).stubs().will(invoke(MockQueryCaseAndOverCommitmentRatio2));
    MOCKER(CaseConf::SetMemPoolingParams).stubs().will(ignoreReturnValue());
    MOCKER(MemFragRegister).expects(once()).will(returnValue(VM_OK));
    CaseConf::RunQueryCaseConf();
    GlobalMockObject::verify();
}

TEST_F(TestCaseConf, RunQueryCaseConf_MemFragRegisterFailDeInits)
{
    VmConfiguration::exitFlag.store(false);
    MOCKER(CaseConf::QueryCaseAndOverCommitmentRatio).stubs().will(invoke(MockQueryCaseAndOverCommitmentRatio2));
    MOCKER(CaseConf::SetMemPoolingParams).stubs().will(ignoreReturnValue());
    MOCKER(MemFragRegister).expects(once()).will(returnValue(VM_ERROR));
    MOCKER(UbsePluginDeInit).expects(once());
    CaseConf::RunQueryCaseConf();
    GlobalMockObject::verify();
}
} // namespace ubse::ut::vm