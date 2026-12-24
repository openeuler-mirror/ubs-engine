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

#include "test_ubse_mem_share_forward.h"

#include <deque>
#include <memory>
#include <string>

#include "ubse_com_module.h"
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_controller_helper.h"
#include "ubse_mem_rpc_processor.h"
#include "message/ubse_mem_return_req_simpo.h"
#include "message/ubse_mem_share_borrow_importobj_simpo.h"
#include "message/ubse_mem_share_delete_import_ledger_req_simpo.h"

namespace ubse::mem::controller::ut {
using namespace ubse::mem::controller;
using namespace ubse::com;
using namespace ubse::context;
using namespace ubse::message;
using namespace ubse::mem::controller::message;

static uint32_t gRpcSendCalls = 0;
static std::deque<std::string> gMockRespDataQueue;

template <typename ReqPtr>
static UbseResult MockRpcSendWithCallbackData(UbseComModule*, const SendParam&, ReqPtr&, UbseBaseMessagePtr& rsp,
                                              const bool)
{
    ++gRpcSendCalls;
    auto callbackRsp = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (callbackRsp != nullptr) {
        if (!gMockRespDataQueue.empty()) {
            callbackRsp->data = gMockRespDataQueue.front();
            gMockRespDataQueue.pop_front();
        } else {
            callbackRsp->data = SYNC_SUCCESS;
        }
    }
    return UBSE_OK;
}

void TestShareForward::SetUp()
{
    gRpcSendCalls = 0;
    gMockRespDataQueue.clear();
    Test::SetUp();
}

void TestShareForward::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

static UbseResult MockGlobalMasterNodeId(std::string& nodeId)
{
    nodeId = "global-master";
    return UBSE_OK;
}

static UbseResult MockCascadeMasterNodeId(const std::string&, std::string& nodeId)
{
    nodeId = "cascade-master";
    return UBSE_OK;
}

TEST_F(TestShareForward, ForwardImportObjToCascade_ResolveFailed_ReturnsError)
{
    MOCKER(&UbseGetCascadeMasterNodeIdByAgentNodeId).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(ForwardImportObjToCascade(UbseMemShareBorrowImportObj{}), UBSE_ERROR);
}

TEST_F(TestShareForward, ForwardImportObjToCascade_RpcSendSuccess_ReturnsOk)
{
    MOCKER(&UbseGetCascadeMasterNodeIdByAgentNodeId).stubs().will(invoke(MockCascadeMasterNodeId));
    auto comModule = std::make_shared<UbseComModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(comModule));
    const auto rpcFunc = &UbseComModule::RpcSend<UbseMemShareBorrowImportobjSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(rpcFunc).stubs().will(invoke(MockRpcSendWithCallbackData<UbseMemShareBorrowImportobjSimpoPtr>));

    EXPECT_EQ(ForwardImportObjToCascade(UbseMemShareBorrowImportObj{}), UBSE_OK);
}

TEST_F(TestShareForward, ForwardReturnReqToGlobal_ResolveFailed_ReturnsError)
{
    MOCKER(&UbseGetGlobalMasterNodeId).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(ForwardReturnReqToGlobal(UbseMemReturnReq{}), UBSE_ERROR);
}

TEST_F(TestShareForward, ForwardReturnReqToGlobal_RpcSendSuccess_ReturnsOk)
{
    MOCKER(&UbseGetGlobalMasterNodeId).stubs().will(invoke(MockGlobalMasterNodeId));
    auto comModule = std::make_shared<UbseComModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(comModule));
    const auto rpcFunc = &UbseComModule::RpcSend<UbseMemReturnReqSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(rpcFunc).stubs().will(invoke(MockRpcSendWithCallbackData<UbseMemReturnReqSimpoPtr>));

    EXPECT_EQ(ForwardReturnReqToGlobal(UbseMemReturnReq{}), UBSE_OK);
}

// SF-01: ForwardDeleteImportLedgerToCascade returns error when comModule is null
TEST_F(TestShareForward, ForwardDeleteImportLedgerToCascade_NullComModule_ReturnsError)
{
    std::shared_ptr<UbseComModule> nullModule;
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(nullModule));

    auto ret = ForwardDeleteImportLedgerToCascade("fault-node-1", "cascade-node-1");
    EXPECT_NE(ret, UBSE_OK);
}

// SF-02: ForwardDeleteImportLedgerToCascade succeeds when comModule and RpcSend work
TEST_F(TestShareForward, ForwardDeleteImportLedgerToCascade_RpcSendSuccess_ReturnsOk)
{
    auto comModule = std::make_shared<UbseComModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(comModule));

    const auto rpcFunc = &UbseComModule::RpcSend<UbseMemShareDeleteImportLedgerReqSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(rpcFunc).stubs().will(invoke(MockRpcSendWithCallbackData<UbseMemShareDeleteImportLedgerReqSimpoPtr>));

    auto ret = ForwardDeleteImportLedgerToCascade("fault-node-2", "cascade-node-2");
    EXPECT_EQ(ret, UBSE_OK);
}

// SF-03: ForwardDeleteImportLedgerToCascade returns error when all RpcSend retries fail
TEST_F(TestShareForward, ForwardDeleteImportLedgerToCascade_RpcSendAlwaysFails_ReturnsError)
{
    auto comModule = std::make_shared<UbseComModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(comModule));

    const auto rpcFunc = &UbseComModule::RpcSend<UbseMemShareDeleteImportLedgerReqSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(rpcFunc).stubs().will(returnValue(UBSE_ERROR));

    auto ret = ForwardDeleteImportLedgerToCascade("fault-node-3", "cascade-node-3");
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestShareForward, SendWithRetry_RetriesOnSyncFailedOrEmptyCallbackData)
{
    auto comModule = std::make_shared<UbseComModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(comModule));
    const auto rpcFunc = &UbseComModule::RpcSend<UbseMemShareDeleteImportLedgerReqSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(rpcFunc).stubs().will(invoke(MockRpcSendWithCallbackData<UbseMemShareDeleteImportLedgerReqSimpoPtr>));

    gMockRespDataQueue = {SYNC_FAILED, "", SYNC_SUCCESS};
    EXPECT_EQ(ForwardDeleteImportLedgerToCascade("fault-node-4", "cascade-node-4"), UBSE_OK);
    EXPECT_EQ(gRpcSendCalls, 3U);

    gRpcSendCalls = 0;
    gMockRespDataQueue = {SYNC_FAILED, "", SYNC_FAILED, "", SYNC_FAILED};
    EXPECT_EQ(ForwardDeleteImportLedgerToCascade("fault-node-5", "cascade-node-5"), UBSE_ERROR);
    EXPECT_EQ(gRpcSendCalls, SEND_RETRY_TIMES);
}

} // namespace ubse::mem::controller::ut
