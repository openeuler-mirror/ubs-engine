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

#include "test_case_conf_sdk_server.h"

#include "ubse_api_server.h"
#include "mockcpp/mockcpp.hpp"

#include "case_conf_sdk_server.h"

using namespace vm;
namespace ubse::ut::vm {

void TestCaseConfSdkServer::SetUp()
{
    Test::SetUp();
}

void TestCaseConfSdkServer::TearDown()
{
    GlobalMockObject::verify();
    Test::TearDown();
}

TEST_F(TestCaseConfSdkServer, RegisterFail)
{
    auto ret = VirtCaseConfSdk::Register();
    EXPECT_NE(ret, VM_OK);
}

TEST_F(TestCaseConfSdkServer, Register)
{
    MOCKER(RegisterIpcHandler).stubs().will(returnValue(VM_OK));
    auto ret = VirtCaseConfSdk::Register();
    EXPECT_EQ(ret, VM_OK);
    GlobalMockObject::verify();
}

TEST_F(TestCaseConfSdkServer, GetCaseConfHandler_Success)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    MOCKER(VirtCaseConfSdk::GetCaseConf).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    VmResult result = VirtCaseConfSdk::GetCaseConfHandler(req, context);
    EXPECT_EQ(result, VM_OK);
    GlobalMockObject::verify();
}

TEST_F(TestCaseConfSdkServer, GetCaseConfHandler_PackFail)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    MOCKER(VirtCaseConfSdk::GetCaseConf).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    MOCKER(VirtCaseConfSdk::PackGetCaseConfRsp).stubs().will(returnValue(VM_ERROR));
    VmResult result = VirtCaseConfSdk::GetCaseConfHandler(req, context);
    EXPECT_NE(result, VM_OK);
    GlobalMockObject::verify();
}

TEST_F(TestCaseConfSdkServer, GetCaseConfHandler_SendResponseFail)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    MOCKER(VirtCaseConfSdk::GetCaseConf).stubs().will(returnValue(VM_OK));
    MOCKER(VirtCaseConfSdk::PackGetCaseConfRsp).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_ERROR));
    VmResult result = VirtCaseConfSdk::GetCaseConfHandler(req, context);
    EXPECT_EQ(result, VM_ERROR);
    GlobalMockObject::verify();
}

TEST_F(TestCaseConfSdkServer, GetCaseConfHandler_GetCaseConfFail)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    MOCKER(VirtCaseConfSdk::GetCaseConf).stubs().will(returnValue(VM_ERROR));
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    VmResult result = VirtCaseConfSdk::GetCaseConfHandler(req, context);
    EXPECT_NE(result, VM_OK);
    GlobalMockObject::verify();
}

TEST_F(TestCaseConfSdkServer, GetCaseConf_Fail)
{
    CaseConfInfo caseConfInfo;
    VmResult result = VirtCaseConfSdk::GetCaseConf(caseConfInfo);
    EXPECT_NE(result, VM_OK);
}

TEST_F(TestCaseConfSdkServer, GetCaseConf_EmptyCaseConf)
{
    CaseConfInfo caseConfInfo;
    MOCKER(CaseConf::QueryCaseAndOverCommitmentRatio).stubs().will(returnValue(VM_OK));
    VmResult result = VirtCaseConfSdk::GetCaseConf(caseConfInfo);
    EXPECT_NE(result, VM_OK);
    GlobalMockObject::verify();
}

TEST_F(TestCaseConfSdkServer, GetCaseConf_Success)
{
    CaseConfInfo caseConfInfo;
    CaseAndOvercommitmentRatio expectedCaseConf;
    expectedCaseConf.curCase = "normal";
    expectedCaseConf.overCommitmentRatio = 1.5f;
    expectedCaseConf.index = 0;
    MOCKER(CaseConf::QueryCaseAndOverCommitmentRatio).stubs().with(outBound(expectedCaseConf)).will(returnValue(VM_OK));
    VmResult result = VirtCaseConfSdk::GetCaseConf(caseConfInfo);
    EXPECT_EQ(result, VM_OK);
    GlobalMockObject::verify();
}

TEST_F(TestCaseConfSdkServer, SetCaseConfHandler)
{
    std::string reqJson = R"({
        "caseType": "overCommitment",
        "overCommitment": 1.25
    })";
    UbseIpcMessage req;
    req.buffer = new uint8_t[reqJson.size()];
    memcpy_s(req.buffer, reqJson.size(), reqJson.c_str(), reqJson.size());
    req.length = reqJson.size();
    UbseRequestContext context;
    MOCKER(VirtCaseConfSdk::SetCaseConf).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    uint32_t ret = VirtCaseConfSdk::SetCaseConfHandler(req, context);
    EXPECT_EQ(ret, VM_OK);
    delete[] req.buffer;
}

TEST_F(TestCaseConfSdkServer, SetCaseConfHandler_PackFail)
{
    std::string reqJson = R"({
        "caseType": "overCommitment",
        "overCommitment": 1.25
    })";
    UbseIpcMessage req;
    req.buffer = new uint8_t[reqJson.size()];
    memcpy_s(req.buffer, reqJson.size(), reqJson.c_str(), reqJson.size());
    req.length = reqJson.size();
    UbseRequestContext context;
    MOCKER(VirtCaseConfSdk::SetCaseConf).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    MOCKER(VirtCaseConfSdk::PackSetCaseConfRsp).stubs().will(returnValue(VM_ERROR));
    uint32_t ret = VirtCaseConfSdk::SetCaseConfHandler(req, context);
    EXPECT_EQ(ret, VM_ERROR);
    delete[] req.buffer;
}

TEST_F(TestCaseConfSdkServer, SetCaseConfHandler_SetCaseConfFail)
{
    std::string reqJson = R"({
        "caseType": "overCommitment",
        "overCommitment": 1.25
    })";
    UbseIpcMessage req;
    req.buffer = new uint8_t[reqJson.size()];
    memcpy_s(req.buffer, reqJson.size(), reqJson.c_str(), reqJson.size());
    req.length = reqJson.size();
    UbseRequestContext context;
    uint32_t ret = VirtCaseConfSdk::SetCaseConfHandler(req, context);
    EXPECT_EQ(ret, VM_ERROR);
    delete[] req.buffer;
}

TEST_F(TestCaseConfSdkServer, SetCaseConfHandler_NullBuffer)
{
    UbseIpcMessage req;
    req.buffer = nullptr;
    UbseRequestContext context;
    uint32_t ret = VirtCaseConfSdk::SetCaseConfHandler(req, context);
    EXPECT_EQ(ret, VM_ERROR_NULLPTR);
}

TEST_F(TestCaseConfSdkServer, SetCaseConf_Success)
{
    std::string reqJson = R"({
        "caseType": "overCommitment",
        "overCommitment": 1.25
    })";

    CaseConfParam caseParam;
    CaseConfResultParam caseResult;
    CaseAndOvercommitmentRatio caseConf{"overCommitment", 1.25f, 0};
    MOCKER(CaseConf::QueryCaseAndOverCommitmentRatio).stubs().with(outBound(caseConf)).will(returnValue(VM_OK));
    uint32_t ret = VirtCaseConfSdk::SetCaseConf(reqJson, caseParam, caseResult);
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestCaseConfSdkServer, SetCaseConf_CaseNotExist)
{
    std::string reqJson = R"({
        "caseType": "overCommitment",
        "overCommitment": 1.25
    })";

    CaseConfParam caseParam;
    CaseConfResultParam caseResult;
    CaseAndOvercommitmentRatio caseConf{"overCommitment", 1.25f, 0};
    MOCKER(CaseConf::QueryCaseAndOverCommitmentRatio).stubs().will(returnValue(VM_OK));
    MOCKER(SetCaseConfToDB).stubs().will(returnValue(VM_OK));
    uint32_t ret = VirtCaseConfSdk::SetCaseConf(reqJson, caseParam, caseResult);
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestCaseConfSdkServer, SetCaseConf_SetCaseConfFail)
{
    std::string reqJson = R"({
        "caseType": "overCommitment",
        "overCommitment": 1.25
    })";

    CaseConfParam caseParam;
    CaseConfResultParam caseResult;
    CaseAndOvercommitmentRatio caseConf{"overCommitment", 1.25f, 0};
    MOCKER(CaseConf::QueryCaseAndOverCommitmentRatio).stubs().will(returnValue(VM_OK));
    MOCKER(SetCaseConfToDB).stubs().will(returnValue(VM_ERROR));
    uint32_t ret = VirtCaseConfSdk::SetCaseConf(reqJson, caseParam, caseResult);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestCaseConfSdkServer, SetCaseConfCheckReq_EmptyReq)
{
    CaseConfParam caseParam;
    CaseConfResultParam caseResult;
    auto ret = VirtCaseConfSdk::SetCaseConfCheckReq("", caseParam, caseResult);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestCaseConfSdkServer, SetCaseConfCheckReq_JsonParseFail)
{
    CaseConfParam caseParam;
    CaseConfResultParam caseResult;
    auto ret = VirtCaseConfSdk::SetCaseConfCheckReq("reqBody", caseParam, caseResult);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestCaseConfSdkServer, Register_SecondHandlerFail)
{
    MOCKER(RegisterIpcHandler).stubs().will(returnValue(VM_OK)).then(returnValue(VM_ERROR));
    EXPECT_NE(VirtCaseConfSdk::Register(), VM_OK);
    GlobalMockObject::verify();
}

TEST_F(TestCaseConfSdkServer, PackGetCaseConfRsp_Success)
{
    CaseConfInfo caseConf{};
    caseConf.curCase = OVER_COMMITMENT_CASE;
    caseConf.overCommitmentRatio = "1.25";
    caseConf.migrateWaterLine = "80";
    caseConf.index = 1;
    caseConf.host_id = "node0";
    UbseIpcMessage buffer{};
    EXPECT_EQ(VirtCaseConfSdk::PackGetCaseConfRsp(caseConf, buffer), VM_OK);
    ASSERT_NE(buffer.buffer, nullptr);
    EXPECT_GT(buffer.length, 0U);
    delete[] buffer.buffer;
}

TEST_F(TestCaseConfSdkServer, PackSetCaseConfRsp_Success)
{
    CaseConfSetInfo info{OVER_COMMITMENT_CASE, 1.25f, "Set overCommitment case success.", VM_OK};
    UbseIpcMessage buffer{};
    EXPECT_EQ(VirtCaseConfSdk::PackSetCaseConfRsp(info, buffer), VM_OK);
    ASSERT_NE(buffer.buffer, nullptr);
    EXPECT_GT(buffer.length, 0U);
    delete[] buffer.buffer;
}

TEST_F(TestCaseConfSdkServer, SetCaseConfCheckReq_MemFragmentationSuccess)
{
    std::string reqJson = R"({"caseType":"memFragmentation","overCommitment":1.0})";
    CaseConfParam caseParam;
    CaseConfResultParam caseResult;
    EXPECT_EQ(VirtCaseConfSdk::SetCaseConfCheckReq(reqJson, caseParam, caseResult), VM_OK);
    EXPECT_EQ(caseResult.msg, "Set memFragmentation case success.");
}

TEST_F(TestCaseConfSdkServer, SetCaseConfCheckReq_OverCommitmentOutOfRange)
{
    std::string reqJson = R"({"caseType":"overCommitment","overCommitment":2.0})";
    CaseConfParam caseParam;
    CaseConfResultParam caseResult;
    EXPECT_NE(VirtCaseConfSdk::SetCaseConfCheckReq(reqJson, caseParam, caseResult), VM_OK);
}

TEST_F(TestCaseConfSdkServer, SetCaseConfCheckReq_MemFragmentationWrongRatio)
{
    std::string reqJson = R"({"caseType":"memFragmentation","overCommitment":1.5})";
    CaseConfParam caseParam;
    CaseConfResultParam caseResult;
    EXPECT_NE(VirtCaseConfSdk::SetCaseConfCheckReq(reqJson, caseParam, caseResult), VM_OK);
}

TEST_F(TestCaseConfSdkServer, SetCaseConfCheckReq_UnknownCase)
{
    std::string reqJson = R"({"caseType":"unknown","overCommitment":1.2})";
    CaseConfParam caseParam;
    CaseConfResultParam caseResult;
    EXPECT_NE(VirtCaseConfSdk::SetCaseConfCheckReq(reqJson, caseParam, caseResult), VM_OK);
}

TEST_F(TestCaseConfSdkServer, SetCaseConf_CheckReqFail)
{
    CaseConfParam caseParam;
    CaseConfResultParam caseResult;
    EXPECT_NE(VirtCaseConfSdk::SetCaseConf("", caseParam, caseResult), VM_OK);
}

TEST_F(TestCaseConfSdkServer, SetCaseConf_QueryFail)
{
    std::string reqJson = R"({"caseType":"overCommitment","overCommitment":1.25})";
    CaseConfParam caseParam;
    CaseConfResultParam caseResult;
    MOCKER(CaseConf::QueryCaseAndOverCommitmentRatio).stubs().will(returnValue(VM_ERROR));
    EXPECT_NE(VirtCaseConfSdk::SetCaseConf(reqJson, caseParam, caseResult), VM_OK);
    GlobalMockObject::verify();
}

TEST_F(TestCaseConfSdkServer, SetCaseConfHandler_SendResponseFail)
{
    std::string reqJson = R"({"caseType":"overCommitment","overCommitment":1.25})";
    UbseIpcMessage req;
    req.buffer = new uint8_t[reqJson.size()];
    memcpy_s(req.buffer, reqJson.size(), reqJson.c_str(), reqJson.size());
    req.length = reqJson.size();
    UbseRequestContext context;
    MOCKER(VirtCaseConfSdk::SetCaseConf).stubs().will(returnValue(VM_OK));
    MOCKER(VirtCaseConfSdk::PackSetCaseConfRsp).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtCaseConfSdk::SetCaseConfHandler(req, context), VM_ERROR);
    delete[] req.buffer;
    GlobalMockObject::verify();
}

TEST_F(TestCaseConfSdkServer, GetCaseConf_SuccessFields)
{
    CaseConfInfo caseConfInfo{};
    CaseAndOvercommitmentRatio expectedCaseConf{"overCommitment", 1.25f, 7};
    MOCKER(CaseConf::QueryCaseAndOverCommitmentRatio).stubs().with(outBound(expectedCaseConf)).will(returnValue(VM_OK));
    EXPECT_EQ(VirtCaseConfSdk::GetCaseConf(caseConfInfo), VM_OK);
    EXPECT_EQ(caseConfInfo.curCase, OVER_COMMITMENT_CASE);
    EXPECT_EQ(caseConfInfo.overCommitmentRatio, "1.250000");
    EXPECT_EQ(caseConfInfo.index, 7U);
    GlobalMockObject::verify();
}

TEST_F(TestCaseConfSdkServer, PackGetCaseConfRsp_SerializeFail)
{
    constexpr size_t OVERSIZE_FIELD_LEN = 70000; // > ONCE_LIMIT_LEN(65536)
    CaseConfInfo caseConf{};
    caseConf.curCase = std::string(OVERSIZE_FIELD_LEN, 'a');
    UbseIpcMessage buffer{};
    EXPECT_EQ(VirtCaseConfSdk::PackGetCaseConfRsp(caseConf, buffer), VM_ERROR);
    EXPECT_EQ(buffer.buffer, nullptr);
    EXPECT_EQ(buffer.length, 0U);
}

TEST_F(TestCaseConfSdkServer, PackSetCaseConfRsp_SerializeFail)
{
    constexpr size_t OVERSIZE_FIELD_LEN = 70000; // > ONCE_LIMIT_LEN(65536)
    CaseConfSetInfo info{OVER_COMMITMENT_CASE, 1.25f, std::string(OVERSIZE_FIELD_LEN, 'a'), VM_OK};
    UbseIpcMessage buffer{};
    EXPECT_EQ(VirtCaseConfSdk::PackSetCaseConfRsp(info, buffer), VM_ERROR);
    EXPECT_EQ(buffer.buffer, nullptr);
    EXPECT_EQ(buffer.length, 0U);
}

TEST_F(TestCaseConfSdkServer, SetCaseConfCheckReq_OverCommitmentAtLowerBoundary)
{
    std::string reqJson = R"({"caseType":"overCommitment","overCommitment":1.0})";
    CaseConfParam caseParam;
    CaseConfResultParam caseResult;
    EXPECT_EQ(VirtCaseConfSdk::SetCaseConfCheckReq(reqJson, caseParam, caseResult), VM_ERROR);
}

TEST_F(TestCaseConfSdkServer, SetCaseConfCheckReq_OverCommitmentAtUpperBoundary)
{
    std::string reqJson = R"({"caseType":"overCommitment","overCommitment":1.8})";
    CaseConfParam caseParam;
    CaseConfResultParam caseResult;
    EXPECT_EQ(VirtCaseConfSdk::SetCaseConfCheckReq(reqJson, caseParam, caseResult), VM_OK);
    EXPECT_EQ(caseParam.caseType, OVER_COMMITMENT_CASE);
    EXPECT_FLOAT_EQ(caseParam.overCommitmentRatio, MAX_OVER_COMMITMENT_RATIO);
    EXPECT_EQ(caseResult.msg, "Set overCommitment case success.");
}

TEST_F(TestCaseConfSdkServer, SetCaseConfCheckReq_OverCommitmentAboveUpperBoundary)
{
    std::string reqJson = R"({"caseType":"overCommitment","overCommitment":1.81})";
    CaseConfParam caseParam;
    CaseConfResultParam caseResult;
    EXPECT_EQ(VirtCaseConfSdk::SetCaseConfCheckReq(reqJson, caseParam, caseResult), VM_ERROR);
}
} // namespace ubse::ut::vm