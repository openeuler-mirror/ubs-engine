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

#include "test_ubse_mem_operation_resp_forward.h"
#include <mockcpp/mockcpp.hpp>
#include "ubse_com_base.h"
#include "ubse_com_module.h"
#include "ubse_com_op_code.h"
#include "ubse_context.h"
#include "ubse_election.h"
#include "ubse_error.h"
#include "ubse_mem_constants.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_controller_helper.h"
#include "ubse_mem_rpc_processor.h"
#include "ubse_node_controller.h"
#include "ubse_node_mgr.h"
#include "ubse_request_id_util.h"
#include "ubse_smbios.h"
#include "message/ubse_mem_operation_resp_simpo.h"

namespace ubse::mem_controller::ut {
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::com;
using namespace ubse::context;
using namespace ubse::mem::controller;
using namespace ubse::mem::controller::message;
using namespace ubse::common::def;
using namespace ubse::election;

namespace {
using Op = UbseMemRespCtrlOpCode;
UbseMemOperationResp gSentResp;
uint16_t gRpcSendOpCode = 0;
int gRpcSendCallCount = 0;
int gFailuresBeforeSuccess = 0;

uint32_t MockGetCurrentNodeInfoGlobalMaster(UbseRoleInfo& info)
{
    info = UbseRoleInfo("node1", ELECTION_ROLE_MASTER);
    return UBSE_OK;
}

UbseResult MockRpcSendToAgent(UbseComModule*, const SendParam& sendParam, UbseMemOperationRespSimpoPtr& req,
                              UbseBaseMessagePtr&, const bool)
{
    gSentResp = req->GetUbseMemOperationResp();
    EXPECT_EQ(sendParam.GetRemoteId(), gSentResp.requestNodeId);
    EXPECT_EQ(sendParam.GetModuleCode(), static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP));
    gRpcSendOpCode = sendParam.GetOpCode();
    ++gRpcSendCallCount;
    return gRpcSendCallCount <= gFailuresBeforeSuccess ? UBSE_ERROR : UBSE_OK;
}

void StubDirectSend(int failuresBeforeSuccess = 0)
{
    gRpcSendCallCount = 0;
    gFailuresBeforeSuccess = failuresBeforeSuccess;
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoGlobalMaster));
    MOCKER_CPP(ubse::nodeMgr::GetUbseNodeById).expects(never());
    MOCKER_CPP(UbseGetCascadeMasterNodeIdByAgentNodeId).expects(never());
    const auto getModule = &UbseContext::GetModule<UbseComModule>;
    MOCKER(getModule).stubs().will(returnValue(std::make_shared<UbseComModule>()));
    const auto send = &UbseComModule::RpcSend<UbseMemOperationRespSimpoPtr, UbseBaseMessagePtr>;
    MOCKER(send).stubs().will(invoke(MockRpcSendToAgent));
}
} // namespace

void TestUbseMemOperationRespForward::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestUbseMemOperationRespForward, CrossGroupFailureSentDirectlyToRequestAgent)
{
    StubDirectSend();
    MOCKER(&adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(true));
    MOCKER(&nodeController::UbseNodeController::IsHierarchical).stubs().will(returnValue(true));
    UbseMemOperationResp resp;
    resp.requestId = 8U;
    EXPECT_EQ(BuildOperationRespWhenFail(resp, "test", "node8", "borrow fail", 100, MemOperationType::FD_BORROW),
              UBSE_OK);
    ASSERT_EQ(gRpcSendCallCount, 1);
    EXPECT_EQ(gSentResp.requestNodeId, "node8");
    EXPECT_EQ(gSentResp.requestId, resp.requestId);
    EXPECT_EQ(gSentResp.errorCode, 100U);
    EXPECT_EQ(gSentResp.errMsg, "borrow fail");
    EXPECT_EQ(gRpcSendOpCode, static_cast<uint16_t>(Op::UBSE_MEM_BORROW_RESULT_NOTIFY));
}

TEST_F(TestUbseMemOperationRespForward, SuccessWithoutTopologyRetriesDirectly)
{
    StubDirectSend(1);
    UbseMemOperationResp resp;
    resp.requestId = 11U;
    resp.requestNodeId = "unknown-node";
    EXPECT_EQ(BuildOperationRespWhenSuccess(resp, UBSE_OK, MemOperationType::COMMON_RETURN), UBSE_OK);
    ASSERT_EQ(gRpcSendCallCount, 2);
    EXPECT_EQ(gSentResp.requestNodeId, "unknown-node");
    EXPECT_EQ(gSentResp.errorCode, UBSE_OK);
    EXPECT_EQ(gRpcSendOpCode, static_cast<uint16_t>(Op::UBSE_MEM_BORROW_RESULT_NOTIFY));
}

TEST_F(TestUbseMemOperationRespForward, SdkReturnFailureStopsAfterRetryLimit)
{
    StubDirectSend(ubse::mem::strategy::RPC_RETRY_TIMES);
    UbseMemOperationResp resp;
    resp.requestId = ubse::utils::UbseRequestIdUtil(ubse::utils::UbseRequestType::SDK_REQUEST).GenerateRequestId(8);
    EXPECT_EQ(BuildOperationRespWhenFail(resp, "test", "node8", "return fail", 100, MemOperationType::COMMON_RETURN),
              UBSE_ERROR);
    ASSERT_EQ(gRpcSendCallCount, ubse::mem::strategy::RPC_RETRY_TIMES);
    EXPECT_EQ(gSentResp.requestNodeId, "node8");
    EXPECT_EQ(gRpcSendOpCode, static_cast<uint16_t>(Op::UBSE_MEM_COMMON_RETURN_RESP));
}

TEST_F(TestUbseMemOperationRespForward, SdkSuccessUsesOperationSpecificOpCode)
{
    StubDirectSend();
    struct Row {
        MemOperationType type;
        Op expected;
    };
    const Row rows[] = {
        {MemOperationType::FD_BORROW, Op::UBSE_MEM_FD_BORROW_RESP},
        {MemOperationType::NUMA_BORROW, Op::UBSE_MEM_NUMA_BORROW_RESP},
        {MemOperationType::SHARED_BORROW, Op::UBSE_MEM_SHARE_BORROW_RESP},
        {MemOperationType::SHARED_ATTACH, Op::UBSE_MEM_SHARE_ATTACH_RESP},
        {MemOperationType::SHARED_DETACH, Op::UBSE_MEM_SHARE_DETACH_RESP},
        {MemOperationType::FD_RETURN, Op::UBSE_MEM_COMMON_RETURN_RESP},
        {MemOperationType::NUMA_RETURN, Op::UBSE_MEM_COMMON_RETURN_RESP},
        {MemOperationType::SHARED_RETURN, Op::UBSE_MEM_COMMON_RETURN_RESP},
        {MemOperationType::COMMON_RETURN, Op::UBSE_MEM_COMMON_RETURN_RESP},
        {MemOperationType::ADDR_BORROW, Op::UBSE_MEM_BORROW_RESULT_NOTIFY},
        {MemOperationType::ADDR_RETURN, Op::UBSE_MEM_BORROW_RESULT_NOTIFY},
        {static_cast<MemOperationType>(999), Op::UBSE_MEM_BORROW_RESULT_NOTIFY},
    };
    ubse::utils::UbseRequestIdUtil ids(ubse::utils::UbseRequestType::SDK_REQUEST);
    for (const auto& row : rows) {
        SCOPED_TRACE(static_cast<int>(row.type));
        UbseMemOperationResp resp;
        resp.requestId = ids.GenerateRequestId(8);
        resp.requestNodeId = "node8";
        gRpcSendCallCount = 0;
        EXPECT_EQ(BuildOperationRespWhenSuccess(resp, UBSE_OK, row.type), UBSE_OK);
        ASSERT_EQ(gRpcSendCallCount, 1);
        EXPECT_EQ(gSentResp.requestNodeId, "node8");
        EXPECT_EQ(gRpcSendOpCode, static_cast<uint16_t>(row.expected));
    }
}

TEST_F(TestUbseMemOperationRespForward, CallbackMessage_DeserializeClearsPreviousData)
{
    UbseMemCallbackMessage decoded;
    UbseMemCallbackMessage first(SYNC_FAILED);
    ASSERT_EQ(first.Serialize(), UBSE_OK);
    ASSERT_EQ(decoded.SetInputRawData(first.SerializedData(), first.SerializedDataSize()), UBSE_OK);
    ASSERT_EQ(decoded.Deserialize(), UBSE_OK);
    EXPECT_EQ(decoded.data, SYNC_FAILED);

    UbseMemCallbackMessage second(SYNC_SUCCESS);
    ASSERT_EQ(second.Serialize(), UBSE_OK);
    ASSERT_EQ(decoded.SetInputRawData(second.SerializedData(), second.SerializedDataSize()), UBSE_OK);
    ASSERT_EQ(decoded.Deserialize(), UBSE_OK);
    EXPECT_EQ(decoded.data, SYNC_SUCCESS);
}
} // namespace ubse::mem_controller::ut
