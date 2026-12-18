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
#include <deque>
#include <functional>
#include <mockcpp/mockcpp.hpp>
#include <set>
#include "ubse_com_base.h"
#include "ubse_com_module.h"
#include "ubse_com_op_code.h"
#include "ubse_context.h"
#include "ubse_election.h"
#include "ubse_error.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_controller_helper.h"
#include "ubse_mem_rpc_processor.h"
#include "ubse_mem_util.h"
#include "ubse_mmi_interface.h"
#include "ubse_node_controller.h"
#include "ubse_node_mgr.h"
#include "ubse_smbios.h"
#include "ubse_thread_pool.h"
#include "message/ubse_mem_operation_resp_forward_simpo.h"
#include "message/ubse_mem_operation_resp_simpo.h"

namespace ubse::mem::controller {
void SendParamSwitcher(const adapter_plugins::mmi::MemOperationType& type, com::SendParam& sendParam);
} // namespace ubse::mem::controller

namespace ubse::mem_controller::ut {
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::com;
using namespace ubse::context;
using namespace ubse::mem::controller;
using namespace ubse::mem::controller::message;
using namespace ubse::common::def;
using namespace ubse::election;
using namespace ubse::task_executor;

namespace {
std::string gRpcSendRemoteId;
uint16_t gRpcSendModuleCode = 0;
uint16_t gRpcSendOpCode = 0;
uint32_t gRpcSendCallCount = 0;
std::string gMockCascadeMaster;
UbseResult gMockCascadeMasterRet = UBSE_OK;
std::string gMockCascadeRespData = SYNC_SUCCESS;
std::deque<std::string> gMockCascadeRespQueue;
std::deque<UbseResult> gMockAgentSendRetQueue;
std::function<void()> gCapturedExecutorTask;
uint32_t gExecutorExecuteCallCount = 0;

uint32_t MockGetCurrentNodeInfoGlobalMaster(UbseRoleInfo& info)
{
    info = UbseRoleInfo("node1", ELECTION_ROLE_MASTER);
    return UBSE_OK;
}

uint32_t MockGetCurrentNodeInfoCascadeMaster(UbseRoleInfo& info)
{
    info = UbseRoleInfo("node7", ELECTION_ROLE_MASTER);
    return UBSE_OK;
}

uint32_t MockGetCurrentNodeInfoInitialize(UbseRoleInfo& info)
{
    info = UbseRoleInfo("node7", ELECTION_ROLE_INITIALIZE);
    return UBSE_OK;
}

ubse::nodeMgr::UbseNodeStaticInfo MockGetUbseNodeByIdWithGroups(const std::string& nodeId)
{
    ubse::nodeMgr::UbseNodeStaticInfo info;
    if (nodeId == "node1" || nodeId == "node2") {
        info.nodeId = nodeId;
        info.groupId = 1;
    } else if (nodeId == "node7" || nodeId == "node8") {
        info.nodeId = nodeId;
        info.groupId = 2;
    }
    return info;
}

ubse::nodeMgr::UbseNodeStaticInfo MockGetUbseNodeByIdZeroGroup(const std::string& nodeId)
{
    ubse::nodeMgr::UbseNodeStaticInfo info;
    info.nodeId = nodeId;
    info.groupId = 0;
    return info;
}

UbseResult MockGetCascadeMaster(const std::string& agentNodeId, std::string& masterNodeId)
{
    (void)agentNodeId;
    masterNodeId = gMockCascadeMaster;
    return gMockCascadeMasterRet;
}

// 捕获全局主→级联主的转发发送（新opcode）
// 注意：mockcpp 对成员函数 mock 使用 invoke 自由函数时，Invocation 参数下标含 this 指针（偏移1），
// 自由函数首参必须为 this 指针，后续参数才与成员函数参数对齐
UbseResult MockRpcSendToCascade(UbseComModule*, const SendParam& sendParam, UbseMemOperationRespForwardSimpoPtr&,
                                UbseBaseMessagePtr& resp, const bool)
{
    ++gRpcSendCallCount;
    gRpcSendRemoteId = sendParam.GetRemoteId();
    gRpcSendModuleCode = sendParam.GetModuleCode();
    gRpcSendOpCode = sendParam.GetOpCode();
    if (resp != nullptr) {
        std::string payload = gMockCascadeRespData;
        if (!gMockCascadeRespQueue.empty()) {
            payload = gMockCascadeRespQueue.front();
            gMockCascadeRespQueue.pop_front();
        }
        if (!payload.empty()) {
            UbseMemCallbackMessage wireResp(payload);
            if (wireResp.Serialize() == UBSE_OK &&
                resp->SetInputRawData(wireResp.SerializedData(), wireResp.SerializedDataSize()) == UBSE_OK) {
                (void)resp->Deserialize();
            }
        }
    }
    return UBSE_OK;
}

// 捕获直发agent的发送（原opcode）；首参为 this 指针（成员函数 mock 的 invoke 对齐要求）
UbseResult MockRpcSendToAgent(UbseComModule*, const SendParam& sendParam, UbseMemOperationRespSimpoPtr&,
                              UbseBaseMessagePtr&, const bool)
{
    ++gRpcSendCallCount;
    gRpcSendRemoteId = sendParam.GetRemoteId();
    gRpcSendModuleCode = sendParam.GetModuleCode();
    gRpcSendOpCode = sendParam.GetOpCode();
    if (!gMockAgentSendRetQueue.empty()) {
        UbseResult ret = gMockAgentSendRetQueue.front();
        gMockAgentSendRetQueue.pop_front();
        return ret;
    }
    return UBSE_OK;
}

void StubComModule()
{
    const auto getModuleFunc = &UbseContext::GetModule<ubse::com::UbseComModule>;
    MOCKER(getModuleFunc).stubs().will(returnValue(std::make_shared<ubse::com::UbseComModule>()));
}

void StubRpcSends(decltype(&MockRpcSendToAgent) agentFn, decltype(&MockRpcSendToCascade) forwardFn)
{
    StubComModule();
    if (agentFn) {
        const auto send = &UbseComModule::RpcSend<UbseMemOperationRespSimpoPtr, UbseBaseMessagePtr>;
        MOCKER(send).stubs().will(invoke(agentFn));
    }
    if (forwardFn) {
        const auto send = &UbseComModule::RpcSend<UbseMemOperationRespForwardSimpoPtr, UbseBaseMessagePtr>;
        MOCKER(send).stubs().will(invoke(forwardFn));
    }
}

bool MockExecutorCaptureTask(UbseTaskExecutor*, const std::function<void()>& task)
{
    ++gExecutorExecuteCallCount;
    gCapturedExecutorTask = task;
    return true;
}

void ResetCapture()
{
    gRpcSendRemoteId.clear();
    gRpcSendModuleCode = 0;
    gRpcSendOpCode = 0;
    gRpcSendCallCount = 0;
    gMockCascadeMaster.clear();
    gMockCascadeMasterRet = UBSE_OK;
    gMockCascadeRespData = SYNC_SUCCESS;
    gMockCascadeRespQueue.clear();
    gMockAgentSendRetQueue.clear();
    gCapturedExecutorTask = nullptr;
    gExecutorExecuteCallCount = 0;
}

void MockHierarchicalClosEnv()
{
    MOCKER(&adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(true));
    MOCKER(&nodeController::UbseNodeController::IsHierarchical).stubs().will(returnValue(true));
}

UbseBaseMessagePtr MakeForwardRequest(uint32_t opCode, const char* requestNodeId = "node8")
{
    UbseMemOperationRespForwardSimpoPtr simpo = new (std::nothrow) UbseMemOperationRespForwardSimpo();
    if (simpo == nullptr) {
        return nullptr;
    }
    simpo->SetForwardOpCode(opCode);
    UbseMemOperationResp resp;
    resp.name = "test";
    resp.requestId = 8U;
    resp.requestNodeId = requestNodeId;
    simpo->SetUbseMemOperationResp(resp);
    return UbseBaseMessage::Convert<UbseMemOperationRespForwardSimpo>(simpo);
}
} // namespace

void TestUbseMemOperationRespForward::SetUp()
{
    Test::SetUp();
    ResetCapture();
}

void TestUbseMemOperationRespForward::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

// ==================== BuildOperationRespWhenFail 级联转发分流 ====================
TEST_F(TestUbseMemOperationRespForward, BuildRespWhenFail_RoutingMatrix)
{
    auto groups = [] {
        MockHierarchicalClosEnv();
        MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoGlobalMaster));
        MOCKER_CPP(ubse::nodeMgr::GetUbseNodeById).stubs().will(invoke(MockGetUbseNodeByIdWithGroups));
    };
    auto direct = [] {
        MOCKER_CPP(UbseGetCascadeMasterNodeIdByAgentNodeId).expects(never());
        StubRpcSends(MockRpcSendToAgent, nullptr);
    };
    auto forward = [] {
        gMockCascadeMaster = "node7";
        gMockCascadeMasterRet = UBSE_OK;
        MOCKER_CPP(UbseGetCascadeMasterNodeIdByAgentNodeId).expects(once()).will(invoke(MockGetCascadeMaster));
        StubRpcSends(nullptr, MockRpcSendToCascade);
    };
    enum class Route
    {
        None,
        Direct,
        Cascade
    };
    struct Row {
        const char* tag;
        bool success;
        uint32_t id;
        const char* node;
        UbseResult expected;
        const char* remote;
        Route route;
        std::function<void()> setup;
    };
    const Row rows[] = {
        {"CrossGroup", false, 8U, "node8", UBSE_OK, "node7", Route::Cascade,
         [&] {
             groups();
             forward();
         }},
        {"SameGroup", false, 2U, "node2", UBSE_OK, "node2", Route::Direct,
         [&] {
             groups();
             direct();
         }},
        {"ZeroGroupId", false, 8U, "node8", UBSE_OK, "node7", Route::Cascade,
         [&] {
             MockHierarchicalClosEnv();
             MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoGlobalMaster));
             MOCKER_CPP(ubse::nodeMgr::GetUbseNodeById).stubs().will(invoke(MockGetUbseNodeByIdZeroGroup));
             forward();
         }},
        {"UnknownTopology", false, 8U, "node8", UBSE_ERROR, nullptr, Route::None,
         [&] {
             groups();
             gMockCascadeMasterRet = UBSE_ERROR; // 全局拓扑未收集到该节点
             MOCKER_CPP(UbseGetCascadeMasterNodeIdByAgentNodeId).expects(once()).will(invoke(MockGetCascadeMaster));
             StubRpcSends(MockRpcSendToAgent, nullptr);
         }},
        {"EmptyNode", false, 8U, "", UBSE_ERROR, nullptr, Route::None,
         [&] {
             MockHierarchicalClosEnv();
             MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoGlobalMaster));
             MOCKER_CPP(UbseGetCascadeMasterNodeIdByAgentNodeId).expects(never());
             StubRpcSends(MockRpcSendToAgent, MockRpcSendToCascade);
         }},
        {"UnknownNode", false, 8U, "unknown-node", UBSE_ERROR, nullptr, Route::None,
         [&] {
             MockHierarchicalClosEnv();
             MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoGlobalMaster));
             MOCKER_CPP(ubse::nodeMgr::GetUbseNodeById).stubs().will(returnValue(ubse::nodeMgr::UbseNodeStaticInfo{}));
             MOCKER_CPP(UbseGetCascadeMasterNodeIdByAgentNodeId).expects(never());
             StubRpcSends(MockRpcSendToAgent, MockRpcSendToCascade);
         }},
        {"CurrentNode", false, 8U, "node1", UBSE_OK, "node1", Route::Direct,
         [&] {
             MockHierarchicalClosEnv();
             MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoGlobalMaster));
             direct();
         }},
        {"NonClos", false, 8U, "node8", UBSE_OK, "node8", Route::Direct,
         [&] {
             MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoGlobalMaster));
             MOCKER(&adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(false));
             direct();
         }},
        {"SingleLayer", true, 8U, "node8", UBSE_OK, "node8", Route::Direct,
         [&] {
             MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoGlobalMaster));
             MOCKER(&adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(true));
             MOCKER(&nodeController::UbseNodeController::IsHierarchical).stubs().will(returnValue(false));
             direct();
         }},
    };
    for (const auto& row : rows) {
        GlobalMockObject::verify();
        SCOPED_TRACE(row.tag);
        ResetCapture();
        row.setup();
        UbseMemOperationResp resp;
        resp.requestId = row.id;
        if (row.success) {
            resp.name = "test";
            resp.requestNodeId = row.node;
            auto ret = BuildOperationRespWhenSuccess(resp, UBSE_OK);
            EXPECT_EQ(ret, row.expected);
        } else {
            auto ret = BuildOperationRespWhenFail(resp, "test", row.node, "borrow fail", 100);
            EXPECT_EQ(ret, row.expected);
        }
        if (row.route == Route::None) {
            EXPECT_EQ(gRpcSendCallCount, 0U);
            continue;
        }
        EXPECT_EQ(gRpcSendCallCount, 1U);
        EXPECT_EQ(gRpcSendRemoteId, row.remote);
        using Op = UbseMemRespCtrlOpCode;
        if (row.route == Route::Cascade) {
            EXPECT_EQ(gRpcSendModuleCode, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP));
            EXPECT_EQ(gRpcSendOpCode, static_cast<uint16_t>(Op::UBSE_MEM_BORROW_RESULT_NOTIFY_TO_CASCADE));
        } else {
            EXPECT_EQ(gRpcSendOpCode, static_cast<uint16_t>(Op::UBSE_MEM_BORROW_RESULT_NOTIFY));
        }
    }
}

TEST_F(TestUbseMemOperationRespForward, BuildRespWhenFail_CascadeRepliesSyncFailedReturnsError)
{
    MockHierarchicalClosEnv();
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoGlobalMaster));
    MOCKER_CPP(ubse::nodeMgr::GetUbseNodeById).stubs().will(invoke(MockGetUbseNodeByIdWithGroups));
    gMockCascadeMaster = "node7";
    gMockCascadeMasterRet = UBSE_OK;
    gMockCascadeRespData = SYNC_FAILED;
    MOCKER_CPP(UbseGetCascadeMasterNodeIdByAgentNodeId).stubs().will(invoke(MockGetCascadeMaster));
    StubRpcSends(nullptr, MockRpcSendToCascade);

    UbseMemOperationResp resp;
    resp.requestId = 8U;
    auto ret = BuildOperationRespWhenFail(resp, "test", "node8", "borrow fail", 100);
    EXPECT_EQ(ret, UBSE_ERROR);
    EXPECT_EQ(gRpcSendCallCount, static_cast<uint32_t>(ubse::mem::strategy::RPC_RETRY_TIMES));
}

TEST_F(TestUbseMemOperationRespForward, BuildRespWhenSuccess_RetriesAfterSyncFailedAndSucceeds)
{
    MockHierarchicalClosEnv();
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoGlobalMaster));
    MOCKER_CPP(ubse::nodeMgr::GetUbseNodeById).stubs().will(invoke(MockGetUbseNodeByIdWithGroups));
    gMockCascadeMaster = "node7";
    gMockCascadeMasterRet = UBSE_OK;
    gMockCascadeRespQueue = {SYNC_FAILED, SYNC_SUCCESS};
    MOCKER_CPP(UbseGetCascadeMasterNodeIdByAgentNodeId).stubs().will(invoke(MockGetCascadeMaster));
    StubRpcSends(nullptr, MockRpcSendToCascade);

    UbseMemOperationResp resp;
    resp.name = "test";
    resp.requestId = 8U;
    resp.requestNodeId = "node8";
    auto ret = BuildOperationRespWhenSuccess(resp, UBSE_OK);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(gRpcSendCallCount, 2U);
}

// ==================== 级联主转发handler ====================
TEST_F(TestUbseMemOperationRespForward, CascadeForwardHandler_ForwardsOriginalOpCodeToAgent)
{
    auto req = MakeForwardRequest(static_cast<uint32_t>(UbseMemRespCtrlOpCode::UBSE_MEM_BORROW_RESULT_NOTIFY));
    ASSERT_NE(req, nullptr);

    MOCKER_CPP(UbseGetCurrentNodeInfo).expects(once()).will(invoke(MockGetCurrentNodeInfoCascadeMaster));
    auto executor = UbseTaskExecutor::Create("ubseMemController", 1, 1000);
    ASSERT_NE(executor, nullptr);
    MOCKER_CPP(&ubse::mem::util::GetExecutor).expects(once()).will(returnValue(executor));
    bool (UbseTaskExecutor::*execFunc)(const std::function<void()>&) = &UbseTaskExecutor::Execute;
    MOCKER(execFunc).expects(once()).will(invoke(MockExecutorCaptureTask));

    StubRpcSends(MockRpcSendToAgent, nullptr);

    UbseMemCallbackMessagePtr rspMsg = new (std::nothrow) UbseMemCallbackMessage();
    ASSERT_NE(rspMsg, nullptr);
    UbseBaseMessagePtr rsp = UbseBaseMessage::Convert<UbseMemCallbackMessage>(rspMsg);

    UbseMemBorrowResultNotifyForwardMessageHandler handler;
    EXPECT_EQ(handler.GetModuleCode(), static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP));
    EXPECT_EQ(handler.GetOpCode(),
              static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_BORROW_RESULT_NOTIFY_TO_CASCADE));
    EXPECT_TRUE(handler.NeedReply());

    auto ret = handler.Handle(req, rsp, nullptr);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(rspMsg->data, SYNC_SUCCESS);
    // 异步解耦：Handle 仅完成校验与入队，不阻塞 ComExecutor 发起下游 RpcSend
    EXPECT_EQ(gExecutorExecuteCallCount, 1U);
    EXPECT_EQ(gRpcSendCallCount, 0U);
    ASSERT_TRUE(static_cast<bool>(gCapturedExecutorTask));

    gCapturedExecutorTask();
    // 级联主异步以原opcode直发发起agent（本节点是该agent的本地主，不会被HA校验拒收）
    EXPECT_EQ(gRpcSendCallCount, 1U);
    EXPECT_EQ(gRpcSendRemoteId, "node8");
    EXPECT_EQ(gRpcSendModuleCode, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP));
    EXPECT_EQ(gRpcSendOpCode, static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_BORROW_RESULT_NOTIFY));
}

TEST_F(TestUbseMemOperationRespForward, CascadeForwardHandler_InvalidInputs)
{
    auto executor = UbseTaskExecutor::Create("ubseMemController", 1, 1000);
    ASSERT_NE(executor, nullptr);
    struct Row {
        const char* tag;
        const char* node;
        std::function<void()> setup;
    };
    const Row rows[] = {
        {"empty node", "",
         [] {
             MOCKER_CPP(&ubse::mem::util::GetExecutor).expects(never());
         }},
        {"non-master role", "node8",
         [] {
             MOCKER_CPP(UbseGetCurrentNodeInfo).expects(once()).will(invoke(MockGetCurrentNodeInfoInitialize));
             MOCKER_CPP(&ubse::mem::util::GetExecutor).expects(never());
         }},
        {"role query failed", "node8",
         [] {
             MOCKER_CPP(UbseGetCurrentNodeInfo).expects(once()).will(returnValue(static_cast<uint32_t>(UBSE_ERROR)));
             MOCKER_CPP(&ubse::mem::util::GetExecutor).expects(never());
         }},
        {"full queue", "node8",
         [&] {
             MOCKER_CPP(UbseGetCurrentNodeInfo).expects(once()).will(invoke(MockGetCurrentNodeInfoCascadeMaster));
             MOCKER_CPP(&ubse::mem::util::GetExecutor).expects(once()).will(returnValue(executor));
             bool (UbseTaskExecutor::*execFunc)(const std::function<void()>&) = &UbseTaskExecutor::Execute;
             MOCKER(execFunc).expects(once()).will(returnValue(false));
         }},
    };
    for (const auto& row : rows) {
        GlobalMockObject::verify();
        SCOPED_TRACE(row.tag);
        ResetCapture();
        row.setup();
        auto req =
            MakeForwardRequest(static_cast<uint32_t>(UbseMemRespCtrlOpCode::UBSE_MEM_BORROW_RESULT_NOTIFY), row.node);
        ASSERT_NE(req, nullptr);
        UbseMemCallbackMessagePtr rspMsg = new (std::nothrow) UbseMemCallbackMessage();
        ASSERT_NE(rspMsg, nullptr);
        UbseBaseMessagePtr rsp = UbseBaseMessage::Convert<UbseMemCallbackMessage>(rspMsg);

        UbseMemBorrowResultNotifyForwardMessageHandler handler;
        EXPECT_EQ(handler.Handle(req, rsp, nullptr), UBSE_ERROR);
        EXPECT_EQ(rspMsg->data, SYNC_FAILED);
    }
}

TEST_F(TestUbseMemOperationRespForward, CascadeForwardHandler_DisallowedOpCodeRejected)
{
    EXPECT_FALSE(IsAllowedBorrowResultNotifyForwardOpCode(
        static_cast<uint32_t>(UbseMemRespCtrlOpCode::UBSE_MEM_BORROW_RESULT_NOTIFY_TO_CASCADE)));
    EXPECT_FALSE(IsAllowedBorrowResultNotifyForwardOpCode(0xFFFFU));

    MOCKER_CPP(&ubse::mem::util::GetExecutor).expects(never());
    const auto getModuleFunc = &UbseContext::GetModule<ubse::com::UbseComModule>;
    MOCKER(getModuleFunc).expects(never());

    UbseMemBorrowResultNotifyForwardMessageHandler handler;
    UbseMemOperationResp resp;
    resp.name = "test";
    resp.requestId = 8U;
    resp.requestNodeId = "node8";
    const uint32_t disallowedOpCodes[] = {
        static_cast<uint32_t>(UbseMemRespCtrlOpCode::UBSE_MEM_BORROW_RESULT_NOTIFY_TO_CASCADE),
        0xFFFFU,
    };
    for (uint32_t opCode : disallowedOpCodes) {
        auto req = MakeForwardRequest(opCode);
        ASSERT_NE(req, nullptr);
        UbseMemCallbackMessagePtr rspMsg = new (std::nothrow) UbseMemCallbackMessage();
        ASSERT_NE(rspMsg, nullptr);
        UbseBaseMessagePtr rsp = UbseBaseMessage::Convert<UbseMemCallbackMessage>(rspMsg);

        EXPECT_EQ(handler.Handle(req, rsp, nullptr), UBSE_ERROR);
        EXPECT_EQ(rspMsg->data, SYNC_FAILED);
        EXPECT_EQ(CascadeMasterForwardBorrowResultNotifyToAgent(opCode, resp), UBSE_ERROR);
    }
}

TEST_F(TestUbseMemOperationRespForward, CascadeForwardHandler_ForwardFailed)
{
    auto req = MakeForwardRequest(static_cast<uint32_t>(UbseMemRespCtrlOpCode::UBSE_MEM_BORROW_RESULT_NOTIFY));
    ASSERT_NE(req, nullptr);

    MOCKER_CPP(UbseGetCurrentNodeInfo).expects(once()).will(invoke(MockGetCurrentNodeInfoCascadeMaster));
    auto executor = UbseTaskExecutor::Create("ubseMemController", 1, 1000);
    ASSERT_NE(executor, nullptr);
    MOCKER_CPP(&ubse::mem::util::GetExecutor).expects(once()).will(returnValue(executor));
    bool (UbseTaskExecutor::*execFunc)(const std::function<void()>&) = &UbseTaskExecutor::Execute;
    MOCKER(execFunc).expects(once()).will(invoke(MockExecutorCaptureTask));

    gMockAgentSendRetQueue.assign(ubse::mem::strategy::RPC_RETRY_TIMES, UBSE_ERROR);
    StubRpcSends(MockRpcSendToAgent, nullptr);

    UbseMemCallbackMessagePtr rspMsg = new (std::nothrow) UbseMemCallbackMessage();
    ASSERT_NE(rspMsg, nullptr);
    UbseBaseMessagePtr rsp = UbseBaseMessage::Convert<UbseMemCallbackMessage>(rspMsg);

    UbseMemBorrowResultNotifyForwardMessageHandler handler;
    auto ret = handler.Handle(req, rsp, nullptr);
    // 入队即受理成功，不把第 2 跳失败放大回外层同步重试
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(rspMsg->data, SYNC_SUCCESS);
    EXPECT_EQ(gRpcSendCallCount, 0U);
    ASSERT_TRUE(static_cast<bool>(gCapturedExecutorTask));

    gCapturedExecutorTask();
    EXPECT_EQ(gRpcSendCallCount, static_cast<uint32_t>(ubse::mem::strategy::RPC_RETRY_TIMES));
}

TEST_F(TestUbseMemOperationRespForward, ForwardBorrowResultNotifyToAgent_RetriesAndSucceeds)
{
    gMockAgentSendRetQueue = {UBSE_ERROR, UBSE_OK};
    StubRpcSends(MockRpcSendToAgent, nullptr);

    UbseMemOperationResp resp;
    resp.name = "test_retry";
    resp.requestId = 11U;
    resp.requestNodeId = "node8";
    auto ret = CascadeMasterForwardBorrowResultNotifyToAgent(
        static_cast<uint32_t>(UbseMemRespCtrlOpCode::UBSE_MEM_COMMON_RETURN_RESP), resp);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(gRpcSendCallCount, 2U);
    EXPECT_EQ(gRpcSendRemoteId, "node8");
    EXPECT_EQ(gRpcSendOpCode, static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_COMMON_RETURN_RESP));
}

TEST_F(TestUbseMemOperationRespForward, SendParamSwitcherOpCodesAllAllowedByForwardWhitelist)
{
    const MemOperationType allTypes[] = {
        MemOperationType::FD_BORROW,     MemOperationType::NUMA_BORROW,   MemOperationType::ADDR_BORROW,
        MemOperationType::SHARED_BORROW, MemOperationType::SHARED_ATTACH, MemOperationType::SHARED_DETACH,
        MemOperationType::FD_RETURN,     MemOperationType::NUMA_RETURN,   MemOperationType::ADDR_RETURN,
        MemOperationType::SHARED_RETURN, MemOperationType::COMMON_RETURN,
    };
    std::set<uint16_t> producedOpCodes;
    for (MemOperationType opType : allTypes) {
        SendParam sendParam("node8", static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP), 0);
        SendParamSwitcher(opType, sendParam);
        EXPECT_TRUE(IsAllowedBorrowResultNotifyForwardOpCode(sendParam.GetOpCode()))
            << "Disallowed opcode produced for MemOperationType=" << static_cast<int>(opType)
            << ", opCode=" << sendParam.GetOpCode();
        producedOpCodes.insert(sendParam.GetOpCode());
    }
    EXPECT_EQ(producedOpCodes.size(), 7U);

    SendParam defaultParam("node8", static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP), 0);
    SendParamSwitcher(static_cast<MemOperationType>(999), defaultParam);
    EXPECT_EQ(defaultParam.GetOpCode(), static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_BORROW_RESULT_NOTIFY));
    EXPECT_TRUE(IsAllowedBorrowResultNotifyForwardOpCode(defaultParam.GetOpCode()));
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
