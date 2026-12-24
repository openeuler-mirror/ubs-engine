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

#include "test_ubse_mem_controller_api_agent.h"

#include <mockcpp/mockcpp.hpp>

#include "ubse_api_server_module.h"
#include "ubse_com_base.h"
#include "ubse_com_op_code.h"
#include "ubse_conf.h"
#include "ubse_conf_module.h"
#include "ubse_context.h"
#include "ubse_election.h"
#include "ubse_election_module.h"
#include "ubse_error.h"
#include "ubse_mem_advice.h"
#include "ubse_mem_controller_api_agent.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_controller_handler.h"
#include "ubse_mem_controller_helper.h"
#include "ubse_mem_controller_numa_api.h"
#include "ubse_mem_sign_verifier.h"
#include "ubse_mem_util.h"
#include "ubse_node_controller.h"
#include "ubse_serial_util.h"
#include "ubse_smbios.h"
#include "ubse_str_util.h"
#include "ubse_thread_pool_module.h"
#include "framework/misc/ubse_future_mgr.h"
#include "message/test_ubse_mem_share_detach_req_simpo.h"
#include "message/ubse_mem_return_req_simpo.h"
#include "message/ubse_mem_share_attach_req_simpo.h"
#include "message/ubse_mem_share_borrow_req_simpo.h"
#include "message/ubse_mem_simpo_types.h"
#include "request_id.h"

namespace ubse::mem::controller::agent {
UbseResult FillLinkInfo(const std::vector<std::string>& link, UbseMemNumaBorrowReq& numaBorrowReq);
UbseResult CheckRemoteExist(const ubse::nodeController::UbsePortInfo& portInfo, std::vector<std::string> secondLink,
                            std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodeInfos);
UbseResult CheckLinkExist(std::vector<std::string> firstLink, std::vector<std::string> secondLink);
void RegSpecifyLinkInfoCreateHandler();
void DealBorrowWaitTimeOut(const std::string& name, const std::string& requestNodeId, const std::string& importNodeId,
                           const MemOperationType& type);
void SwitchReturnType(ubse::com::SendParam& sendParam, const MemOperationType& type);
bool IsSocketExist(const uint32_t& socketId, const ubse::nodeController::UbseNodeInfo& nodeInfo,
                   nodeController::UbseCpuLocation& location);
} // namespace ubse::mem::controller::agent

namespace ubse::mem::controller {
bool IsHighSafety();
}

namespace ubse::mem_controller::ut {
using namespace context;
using namespace ubse::mem::controller;
using namespace ubse::mem::controller::agent;
using namespace ubse::serial;
using namespace ubse::election;
using namespace ubse::nodeController;
using namespace ubse::config;
using namespace ubse::misc::future;

using ::api::server::UbseApiServerModule;
using ubse::com::SendParam;
using ubse::com::UbseComModule;

namespace {
void StubResponseTimeout()
{
    using RespFuture = std::future<UbseMemOperationResp>;
    auto waitFor = &RespFuture::wait_for<std::chrono::seconds::rep, std::chrono::seconds::period>;
    MOCKER(waitFor).stubs().will(returnValue(std::future_status::timeout));
}

bool RunRecoveryTask(task_executor::UbseTaskExecutor*, const std::function<void()>& task)
{
    task();
    return true;
}

void StubGlobalMaster(const std::string& id, UbseResult firstResult = UBSE_ERROR)
{
    if (id.empty()) {
        MOCKER_CPP(&election::UbseGetMasterInfo).stubs().will(returnValue(firstResult));
        return;
    }
    election::UbseRoleInfo master{};
    master.nodeId = id;
    MOCKER_CPP(&election::UbseGetMasterInfo)
        .stubs()
        .with(outBound(master))
        .will(returnValue(firstResult))
        .then(returnValue(UBSE_OK));
}

void StubLocalMaster(const std::string& id, UbseResult firstResult = UBSE_ERROR)
{
    UbseResult (UbseElectionModule::*getMaster)(election::Node&) = &UbseElectionModule::GetLocalMasterNode;
    if (id.empty()) {
        MOCKER(getMaster).stubs().will(returnValue(firstResult));
        return;
    }
    election::Node master{};
    master.id = id;
    MOCKER(getMaster).stubs().with(outBound(master)).will(returnValue(firstResult)).then(returnValue(UBSE_OK));
}
} // namespace

void TestUbseMemControllerApiAgent::SetUp()
{
    Test::SetUp();
    GlobalMockObject::reset();
}
void TestUbseMemControllerApiAgent::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestUbseMemControllerApiAgent, Init_ConfModuleNull)
{
    std::shared_ptr<UbseConfModule> nullConfModule = nullptr;
    MOCKER_CPP(&UbseContext::GetModule<UbseConfModule>).stubs().will(returnValue(nullConfModule));
    EXPECT_EQ(ubse::mem::controller::agent::Init(), UBSE_ERROR_NULLPTR);
}

TEST_F(TestUbseMemControllerApiAgent, Init_ExecutorModuleNull)
{
    std::shared_ptr<UbseConfModule> configModule = std::make_shared<UbseConfModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseConfModule>).stubs().will(returnValue(configModule));
    MOCKER_CPP(&UbseConfModule::GetULongConf).stubs().will(returnValue(UBSE_OK));
    std::shared_ptr<task_executor::UbseTaskExecutorModule> nullModule = nullptr;
    MOCKER_CPP(&UbseContext::GetModule<task_executor::UbseTaskExecutorModule>).stubs().will(returnValue(nullModule));
    EXPECT_EQ(ubse::mem::controller::agent::Init(), UBSE_ERROR_NULLPTR);
}

TEST_F(TestUbseMemControllerApiAgent, Init_RegHandlerFailed)
{
    std::shared_ptr<UbseConfModule> configModule = std::make_shared<UbseConfModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseConfModule>).stubs().will(returnValue(configModule));
    MOCKER_CPP(&UbseConfModule::GetULongConf).stubs().will(returnValue(UBSE_OK));
    std::shared_ptr<task_executor::UbseTaskExecutorModule> module =
        std::make_shared<task_executor::UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<task_executor::UbseTaskExecutorModule>).stubs().will(returnValue(module));
    std::shared_ptr<UbseApiServerModule> apiModule = std::make_shared<UbseApiServerModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseApiServerModule>).stubs().will(returnValue(apiModule));
    MOCKER_CPP(&UbseApiServerModule::RegisterIpcHandler).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&mem::controller::agent::UbseMemOperationRespHandler::RegUbseMemOperationRespHandlerToServer)
        .stubs()
        .will(returnValue(UBSE_ERROR));
    EXPECT_EQ(ubse::mem::controller::agent::Init(), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, Init_Success)
{
    std::shared_ptr<UbseConfModule> configModule = std::make_shared<UbseConfModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseConfModule>).stubs().will(returnValue(configModule));
    MOCKER_CPP(&UbseConfModule::GetULongConf).stubs().will(returnValue(UBSE_OK));
    std::shared_ptr<task_executor::UbseTaskExecutorModule> module =
        std::make_shared<task_executor::UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<task_executor::UbseTaskExecutorModule>).stubs().will(returnValue(module));
    MOCKER_CPP(&task_executor::UbseTaskExecutorModule::Create).stubs().will(returnValue(UBSE_OK));
    std::shared_ptr<UbseApiServerModule> apiModule = std::make_shared<UbseApiServerModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseApiServerModule>).stubs().will(returnValue(apiModule));
    MOCKER_CPP(&UbseApiServerModule::RegisterIpcHandler).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&mem::controller::agent::UbseMemOperationRespHandler::RegUbseMemOperationRespHandlerToServer)
        .stubs()
        .will(returnValue(UBSE_OK));
    EXPECT_EQ(ubse::mem::controller::agent::Init(), UBSE_OK);
}

TEST_F(TestUbseMemControllerApiAgent, UbseMemNumaBorrow)
{
    UbseRoleInfo currentNode;
    currentNode.nodeRole = election::ELECTION_ROLE_MASTER;
    MOCKER_CPP(&UbseGetCurrentNodeInfo).stubs().with(outBound(currentNode)).will(returnValue(UBSE_OK));
    StubGlobalMaster("1");
    UbseMemNumaBorrowReq req{};
    UbseMemOperationResp resp{};
    MOCKER_CPP(WaitInitLedgerSuccess).stubs().will(returnValue(UBSE_OK));
    EXPECT_NE(mem::controller::UbseMemNumaBorrow(req, resp), UBSE_ERROR);

    std::shared_ptr<UbseComModule> nullModule = nullptr;
    std::shared_ptr<UbseComModule> module = std::make_shared<UbseComModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(nullModule)).then(returnValue(module));
    EXPECT_EQ(mem::controller::UbseMemNumaBorrow(req, resp), UBSE_ERROR_NULLPTR);

    const auto sendFunc =
        &UbseComModule::RpcSend<mem::controller::message::UbseMemNumaBorrowReqSimpoPtr, UbseBaseMessagePtr>;
    MOCKER(sendFunc).stubs().will(returnValue(UBSE_OK));
    StubResponseTimeout();
    bool (task_executor::UbseTaskExecutor::*func)(const std::function<void()>& task) =
        &task_executor::UbseTaskExecutor::Execute;
    MOCKER(func).stubs().will(returnValue(true));
    EXPECT_EQ(mem::controller::UbseMemNumaBorrow(req, resp), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, UbseMemReturn)
{
    MOCKER_CPP(ubse::mem::controller::UbseCheckWithoutGlobalMasterNodeId).stubs().will(returnValue(true));
    StubGlobalMaster("1");
    UbseMemReturnReq req{};
    UbseMemOperationResp resp{};
    EXPECT_EQ(UbseMemReturn(req, MemOperationType::NUMA_RETURN, resp), UBSE_ERROR);

    std::shared_ptr<UbseComModule> nullModule = nullptr;
    std::shared_ptr<UbseComModule> module = std::make_shared<UbseComModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(nullModule)).then(returnValue(module));
    EXPECT_EQ(UbseMemReturn(req, MemOperationType::NUMA_RETURN, resp), UBSE_ERROR_NULLPTR);

    const auto sendFunc =
        &UbseComModule::RpcSend<mem::controller::message::UbseMemReturnReqSimpoPtr, UbseBaseMessagePtr>;
    Ref<ubse::task_executor::UbseTaskExecutor> taskExecutorPtr =
        new ubse::task_executor::UbseTaskExecutor("task", 0, 0);
    MOCKER_CPP(&ubse::mem::util::GetExecutor).stubs().will(returnValue(taskExecutorPtr));
    MOCKER(sendFunc).stubs().will(returnValue(UBSE_OK));
    StubResponseTimeout();
    bool (task_executor::UbseTaskExecutor::*func)(const std::function<void()>& task) =
        &task_executor::UbseTaskExecutor::Execute;
    MOCKER(func).stubs().will(returnValue(true));
    EXPECT_EQ(UbseMemReturn(req, MemOperationType::NUMA_RETURN, resp), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, UbseMemReturn_InvalidType)
{
    UbseMemReturnReq req{};
    req.name = "test_name";
    req.requestNodeId = "node1";

    for (auto type : {MemOperationType::FD_BORROW, MemOperationType::COMMON_RETURN}) {
        UbseMemOperationResp resp{};
        EXPECT_EQ(UbseMemReturn(req, type, resp), UBSE_ERR_INVALID_ARG);
        EXPECT_EQ(resp.name, req.name);
        EXPECT_EQ(resp.requestNodeId, req.requestNodeId);
        EXPECT_EQ(resp.errorCode, UBSE_ERR_INVALID_ARG);
        EXPECT_EQ(resp.errMsg, "Invalid memory return type.");
    }
}

TEST_F(TestUbseMemControllerApiAgent, DeleteMemoryHandler)
{
    UbseIpcMessage request{};
    UbseRequestContext context{};
    UbseSerialization serialization;
    serialization << "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx";
    request.buffer = serialization.GetBuffer();
    request.length = serialization.GetLength();
    EXPECT_EQ(DeleteMemoryHandler(request, context), UBSE_ERROR);

    UbseSerialization serialization1;
    serialization1 << "test"
                   << "xx";
    request.buffer = serialization1.GetBuffer();
    request.length = serialization1.GetLength();
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "1";
    MOCKER(&UbseGetCurrentNodeInfo).stubs().with(outBound(currentNodeInfo)).will(returnValue(UBSE_ERROR));
    EXPECT_EQ(DeleteMemoryHandler(request, context), UBSE_ERROR_NULLPTR);

    MOCKER(&UbseGetCurrentNodeInfo).reset();
    MOCKER(&UbseGetCurrentNodeInfo).stubs().with(outBound(currentNodeInfo)).will(returnValue(UBSE_OK));
    MOCKER(UbseMemReturn).stubs().will(returnValue(UBSE_OK));
    std::shared_ptr<UbseApiServerModule> module = std::make_shared<UbseApiServerModule>();
    MOCKER(&UbseContext::GetModule<UbseApiServerModule>).stubs().will(returnValue(module));
    MOCKER(&UbseApiServerModule::SendResponse).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(DeleteMemoryHandler(request, context), UBSE_OK);
}

TEST_F(TestUbseMemControllerApiAgent, UbseMemNumaBorrow1)
{
    MOCKER(&election::UbseGetCurrentNodeInfo).stubs().will(returnValue(UBSE_OK));
    StubGlobalMaster("1");
    UbseMemNumaBorrowReq req{};
    UbseMemOperationResp resp{};
    EXPECT_EQ(UbseMemNumaBorrow(req, resp), UBSE_ERROR);

    std::shared_ptr<UbseComModule> nullModule = nullptr;
    std::shared_ptr<UbseComModule> module = std::make_shared<UbseComModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(nullModule)).then(returnValue(module));
    EXPECT_EQ(UbseMemNumaBorrow(req, resp), UBSE_ERROR_NULLPTR);

    const auto sendFunc =
        &UbseComModule::RpcSend<mem::controller::message::UbseMemNumaBorrowReqSimpoPtr, UbseBaseMessagePtr>;
    MOCKER(sendFunc).stubs().will(returnValue(UBSE_OK));
    StubResponseTimeout();
    bool (task_executor::UbseTaskExecutor::*func)(const std::function<void()>& task) =
        &task_executor::UbseTaskExecutor::Execute;
    MOCKER(func).stubs().will(returnValue(true));
    EXPECT_EQ(UbseMemNumaBorrow(req, resp), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, UbseMemReturn1)
{
    MOCKER_CPP(ubse::mem::controller::UbseCheckWithoutGlobalMasterNodeId).stubs().will(returnValue(true));
    MOCKER(&election::UbseGetCurrentNodeInfo).stubs().will(returnValue(UBSE_OK));
    StubGlobalMaster("1");
    UbseMemReturnReq req{};
    UbseMemOperationResp resp{};
    EXPECT_EQ(UbseMemReturn(req, MemOperationType::NUMA_RETURN, resp), UBSE_ERROR);

    std::shared_ptr<UbseComModule> nullModule = nullptr;
    std::shared_ptr<UbseComModule> module = std::make_shared<UbseComModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(nullModule)).then(returnValue(module));
    EXPECT_EQ(UbseMemReturn(req, MemOperationType::NUMA_RETURN, resp), UBSE_ERROR_NULLPTR);

    const auto sendFunc =
        &UbseComModule::RpcSend<mem::controller::message::UbseMemReturnReqSimpoPtr, UbseBaseMessagePtr>;
    MOCKER(sendFunc).stubs().will(returnValue(UBSE_OK));
    Ref<ubse::task_executor::UbseTaskExecutor> taskExecutorPtr =
        new ubse::task_executor::UbseTaskExecutor("task", 0, 0);
    MOCKER_CPP(&ubse::mem::util::GetExecutor).stubs().will(returnValue(taskExecutorPtr));
    StubResponseTimeout();
    bool (task_executor::UbseTaskExecutor::*func)(const std::function<void()>& task) =
        &task_executor::UbseTaskExecutor::Execute;
    MOCKER(func).stubs().will(returnValue(true));
    EXPECT_EQ(UbseMemReturn(req, MemOperationType::NUMA_RETURN, resp), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, UbseMemAddrBorrow)
{
    MOCKER(&election::UbseGetCurrentNodeInfo).stubs().will(returnValue(UBSE_OK));
    StubGlobalMaster("1");

    UbseMemAddrBorrowReq req{};
    UbseMemOperationResp resp{};
    EXPECT_EQ(UbseMemAddrBorrow(req, resp), UBSE_ERROR);

    std::shared_ptr<UbseComModule> nullModule = nullptr;
    std::shared_ptr<UbseComModule> module = std::make_shared<UbseComModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(nullModule)).then(returnValue(module));
    EXPECT_EQ(UbseMemAddrBorrow(req, resp), UBSE_ERROR_NULLPTR);

    const auto sendFunc =
        &UbseComModule::RpcSend<mem::controller::message::UbseMemAddrBorrowReqSimpoPtr, UbseBaseMessagePtr>;
    MOCKER(sendFunc).stubs().will(returnValue(UBSE_OK));
    StubResponseTimeout();
    bool (task_executor::UbseTaskExecutor::*func)(const std::function<void()>& task) =
        &task_executor::UbseTaskExecutor::Execute;
    MOCKER(func).stubs().will(returnValue(true));
    EXPECT_EQ(UbseMemAddrBorrow(req, resp), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, UbseMemAddrBorrow1)
{
    MOCKER(&election::UbseGetCurrentNodeInfo).stubs().will(returnValue(UBSE_OK));
    StubGlobalMaster("1");

    UbseMemAddrBorrowReq req{};
    req.ubseMemPrivData.wrDelayComp = 1;
    UbseMemOperationResp resp{};
    EXPECT_EQ(ubse::mem::controller::agent::UbseMemAddrBorrow(req, resp), UBSE_ERROR);

    std::shared_ptr<UbseComModule> nullModule = nullptr;
    std::shared_ptr<UbseComModule> module = std::make_shared<UbseComModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(nullModule)).then(returnValue(module));
    EXPECT_EQ(ubse::mem::controller::agent::UbseMemAddrBorrow(req, resp), UBSE_ERROR_NULLPTR);

    const auto sendFunc =
        &UbseComModule::RpcSend<mem::controller::message::UbseMemAddrBorrowReqSimpoPtr, UbseBaseMessagePtr>;
    MOCKER(sendFunc).stubs().will(returnValue(UBSE_OK));
    StubResponseTimeout();
    bool (task_executor::UbseTaskExecutor::*func)(const std::function<void()>& task) =
        &task_executor::UbseTaskExecutor::Execute;
    MOCKER(func).stubs().will(returnValue(true));
    EXPECT_EQ(ubse::mem::controller::agent::UbseMemAddrBorrow(req, resp), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, UbseMemShareBorrow)
{
    StubGlobalMaster("1");
    UbseMemShareBorrowReq req{};
    UbseMemOperationResp resp{};
    EXPECT_EQ(ubse::mem::controller::agent::UbseMemShareBorrow(req, resp), UBSE_ERROR);
    std::shared_ptr<UbseComModule> nullModule = nullptr;
    std::shared_ptr<UbseComModule> module = std::make_shared<UbseComModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(nullModule)).then(returnValue(module));
    EXPECT_EQ(ubse::mem::controller::agent::UbseMemShareBorrow(req, resp), UBSE_ERROR_NULLPTR);

    const auto sendFunc =
        &UbseComModule::RpcSend<mem::controller::message::UbseMemShareBorrowReqSimpoPtr, UbseBaseMessagePtr>;
    MOCKER(sendFunc).stubs().will(returnValue(UBSE_OK));
    StubResponseTimeout();
    bool (task_executor::UbseTaskExecutor::*func)(const std::function<void()>& task) =
        &task_executor::UbseTaskExecutor::Execute;
    MOCKER(func).stubs().will(returnValue(true));
    EXPECT_EQ(ubse::mem::controller::agent::UbseMemShareBorrow(req, resp), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, UbseMemShareAttach)
{
    StubGlobalMaster("1");
    UbseMemShareAttachReq req{};
    UbseMemOperationResp resp{};
    EXPECT_EQ(ubse::mem::controller::agent::UbseMemShareAttach(req, resp), UBSE_ERROR);
    std::shared_ptr<UbseComModule> nullModule = nullptr;
    std::shared_ptr<UbseComModule> module = std::make_shared<UbseComModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(nullModule)).then(returnValue(module));
    EXPECT_EQ(ubse::mem::controller::agent::UbseMemShareAttach(req, resp), UBSE_ERROR_NULLPTR);

    const auto sendFunc =
        &UbseComModule::RpcSend<mem::controller::message::UbseMemShareAttachReqSimpoPtr, UbseBaseMessagePtr>;
    MOCKER(sendFunc).stubs().will(returnValue(UBSE_OK));
    StubResponseTimeout();
    bool (task_executor::UbseTaskExecutor::*func)(const std::function<void()>& task) =
        &task_executor::UbseTaskExecutor::Execute;
    MOCKER(func).stubs().will(returnValue(true));
    EXPECT_EQ(ubse::mem::controller::agent::UbseMemShareAttach(req, resp), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, UbseMemShareDetach)
{
    auto electionModule = std::make_shared<ubse::election::UbseElectionModule>();
    MOCKER_CPP(&UbseContext::GetModule<ubse::election::UbseElectionModule>).stubs().will(returnValue(electionModule));

    StubLocalMaster("1");

    UbseMemShareDetachReq req{};
    UbseMemOperationResp resp{};
    EXPECT_EQ(ubse::mem::controller::agent::UbseMemShareDetach(req, resp), UBSE_ERROR);
    std::shared_ptr<UbseComModule> nullModule = nullptr;
    std::shared_ptr<UbseComModule> module = std::make_shared<UbseComModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(nullModule)).then(returnValue(module));
    EXPECT_EQ(ubse::mem::controller::agent::UbseMemShareDetach(req, resp), UBSE_ERROR_NULLPTR);

    const auto sendFunc =
        &UbseComModule::RpcSend<mem::controller::message::UbseMemShareDetachReqSimpoPtr, UbseBaseMessagePtr>;
    // 三次原始请求均已发送，只有最后一次成功投递补偿任务，重试 RPC 失败。
    MOCKER(sendFunc)
        .expects(exactly(4))
        .will(returnValue(UBSE_OK))
        .then(returnValue(UBSE_OK))
        .then(returnValue(UBSE_OK))
        .then(returnValue(UBSE_ERROR));
    StubResponseTimeout();
    auto executor = task_executor::UbseTaskExecutor::Create("ubseMemController", 1, 1);
    ASSERT_NE(executor, nullptr);
    task_executor::UbseTaskExecutorPtr noExecutor;
    MOCKER_CPP(&ubse::mem::util::GetExecutor).stubs().will(returnValue(noExecutor)).then(returnValue(executor));
    bool (task_executor::UbseTaskExecutor::*func)(const std::function<void()>& task) =
        &task_executor::UbseTaskExecutor::Execute;
    MOCKER(func).expects(exactly(2)).will(returnValue(false)).then(invoke(RunRecoveryTask));
    for (int i = 0; i < 3; ++i) {
        resp = {};
        EXPECT_EQ(ubse::mem::controller::agent::UbseMemShareDetach(req, resp), UBSE_ERROR);
        EXPECT_EQ(resp.errorCode, UBSE_ERR_TIMEOUT);
    }
}

TEST_F(TestUbseMemControllerApiAgent, FillLinkInfo_Success)
{
    std::vector<std::string> link = {"1", "2", "3"};
    UbseMemNumaBorrowReq numaBorrowReq{};
    auto ret = FillLinkInfo(link, numaBorrowReq);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(numaBorrowReq.linkInfo.lenderNode, "1");
    EXPECT_EQ(numaBorrowReq.linkInfo.lenderSocketId, 2);
    EXPECT_EQ(numaBorrowReq.linkInfo.lenderPort, 3);
}

TEST_F(TestUbseMemControllerApiAgent, FillLinkInfo_InvalidSocketId)
{
    std::vector<std::string> link = {"1", "invalid", "3"};
    UbseMemNumaBorrowReq numaBorrowReq{};
    auto ret = FillLinkInfo(link, numaBorrowReq);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerApiAgent, FillLinkInfo_InvalidPort)
{
    std::vector<std::string> link = {"1", "2", "invalid"};
    UbseMemNumaBorrowReq numaBorrowReq{};
    auto ret = FillLinkInfo(link, numaBorrowReq);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerApiAgent, IsSocketExist_Found)
{
    uint32_t socketId = 36;
    ubse::nodeController::UbseNodeInfo nodeInfo{};
    UbseCpuLocation location{.nodeId = "1", .chipId = 1};
    UbseCpuInfo cpuInfo;
    cpuInfo.socketId = socketId;
    nodeInfo.cpuInfos[location] = cpuInfo;
    UbseCpuLocation resultLocation{};
    EXPECT_TRUE(IsSocketExist(socketId, nodeInfo, resultLocation));
    EXPECT_EQ(resultLocation.nodeId, "1");
    EXPECT_EQ(resultLocation.chipId, 1);
}

TEST_F(TestUbseMemControllerApiAgent, IsSocketExist_NotFound)
{
    uint32_t socketId = 99;
    ubse::nodeController::UbseNodeInfo nodeInfo{};
    UbseCpuLocation location{.nodeId = "1", .chipId = 1};
    UbseCpuInfo cpuInfo;
    cpuInfo.socketId = 36;
    nodeInfo.cpuInfos[location] = cpuInfo;
    UbseCpuLocation resultLocation{};
    EXPECT_FALSE(IsSocketExist(socketId, nodeInfo, resultLocation));
}

TEST_F(TestUbseMemControllerApiAgent, CheckRemoteExist_Success)
{
    UbsePortInfo portInfo;
    portInfo.remoteChipId = "1";
    portInfo.remoteSlotId = "1";
    std::vector<std::string> secondLink = {"1", "36", "1"};

    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodeInfos;
    ubse::nodeController::UbseNodeInfo remoteNode;
    remoteNode.nodeId = "2";
    remoteNode.slotId = 1;
    UbseCpuLocation remoteLocation{.nodeId = "1", .chipId = 1};
    UbseCpuInfo remoteCpuInfo;
    remoteCpuInfo.socketId = 36;
    remoteNode.cpuInfos[remoteLocation] = remoteCpuInfo;
    nodeInfos["2"] = remoteNode;

    auto ret = CheckRemoteExist(portInfo, secondLink, nodeInfos);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerApiAgent, CheckRemoteExist_InvalidChipId)
{
    UbsePortInfo portInfo;
    portInfo.remoteChipId = "invalid";
    portInfo.remoteSlotId = "1";
    std::vector<std::string> secondLink = {"1", "36", "1"};

    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodeInfos;
    auto ret = CheckRemoteExist(portInfo, secondLink, nodeInfos);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, CheckRemoteExist_WrongSecondLinkSize)
{
    UbsePortInfo portInfo;
    portInfo.remoteChipId = "1";
    portInfo.remoteSlotId = "1";
    std::vector<std::string> secondLink = {"1", "36"};

    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodeInfos;
    ubse::nodeController::UbseNodeInfo remoteNode;
    remoteNode.nodeId = "2";
    remoteNode.slotId = 1;
    UbseCpuLocation remoteLocation{.nodeId = "1", .chipId = 1};
    UbseCpuInfo remoteCpuInfo;
    remoteCpuInfo.socketId = 36;
    remoteNode.cpuInfos[remoteLocation] = remoteCpuInfo;
    nodeInfos["2"] = remoteNode;

    auto ret = CheckRemoteExist(portInfo, secondLink, nodeInfos);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, CheckRemoteExist_SocketMismatch)
{
    UbsePortInfo portInfo;
    portInfo.remoteChipId = "1";
    portInfo.remoteSlotId = "1";
    std::vector<std::string> secondLink = {"1", "99", "1"};

    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodeInfos;
    ubse::nodeController::UbseNodeInfo remoteNode;
    remoteNode.nodeId = "2";
    remoteNode.slotId = 1;
    UbseCpuLocation remoteLocation{.nodeId = "1", .chipId = 1};
    UbseCpuInfo remoteCpuInfo;
    remoteCpuInfo.socketId = 36;
    remoteNode.cpuInfos[remoteLocation] = remoteCpuInfo;
    nodeInfos["2"] = remoteNode;

    auto ret = CheckRemoteExist(portInfo, secondLink, nodeInfos);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, CheckLinkExist_NodeNotFound)
{
    std::vector<std::string> firstLink = {"99", "36", "0"};
    std::vector<std::string> secondLink = {"2", "36", "1"};

    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodeInfos;
    MOCKER(&UbseNodeController::GetAllNodes).stubs().will(returnValue(nodeInfos));
    auto ret = CheckLinkExist(firstLink, secondLink);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, CheckLinkExist_SocketNotFound)
{
    std::vector<std::string> firstLink = {"1", "99", "0"};
    std::vector<std::string> secondLink = {"2", "36", "1"};

    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodeInfos;
    ubse::nodeController::UbseNodeInfo node1;
    node1.nodeId = "node1";
    node1.slotId = 1;
    UbseCpuLocation location1{.nodeId = "node1", .chipId = 1};
    UbseCpuInfo cpuInfo1;
    cpuInfo1.socketId = 36;
    node1.cpuInfos[location1] = cpuInfo1;
    nodeInfos["node1"] = node1;

    MOCKER(&UbseNodeController::GetAllNodes).stubs().will(returnValue(nodeInfos));
    auto ret = CheckLinkExist(firstLink, secondLink);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, CheckLinkExist_PortNotFound)
{
    std::vector<std::string> firstLink = {"1", "36", "99"};
    std::vector<std::string> secondLink = {"2", "36", "1"};

    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodeInfos;
    ubse::nodeController::UbseNodeInfo node1;
    node1.nodeId = "node1";
    node1.slotId = 1;
    UbseCpuLocation location1{.nodeId = "node1", .chipId = 1};
    UbseCpuInfo cpuInfo1;
    cpuInfo1.socketId = 36;
    node1.cpuInfos[location1] = cpuInfo1;
    nodeInfos["node1"] = node1;

    MOCKER(&UbseNodeController::GetAllNodes).stubs().will(returnValue(nodeInfos));
    auto ret = CheckLinkExist(firstLink, secondLink);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, CheckLinkExist_PortDown)
{
    std::vector<std::string> firstLink = {"1", "36", "0"};
    std::vector<std::string> secondLink = {"2", "36", "1"};

    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodeInfos;
    ubse::nodeController::UbseNodeInfo node1;
    node1.nodeId = "node1";
    node1.slotId = 1;
    UbseCpuLocation location1{.nodeId = "node1", .chipId = 1};
    UbseCpuInfo cpuInfo1;
    cpuInfo1.socketId = 36;
    UbsePortInfo portInfo1;
    portInfo1.portId = "0";
    portInfo1.portStatus = PortStatus::DOWN;
    cpuInfo1.portInfos["0"] = portInfo1;
    node1.cpuInfos[location1] = cpuInfo1;
    nodeInfos["node1"] = node1;

    MOCKER(&UbseNodeController::GetAllNodes).stubs().will(returnValue(nodeInfos));
    auto ret = CheckLinkExist(firstLink, secondLink);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, DealLinkInfo_InvalidFormat)
{
    std::string linkInfo = "invalid";
    UbseMemNumaBorrowReq numaBorrowReq{};
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "1";
    std::string errorMsg;
    auto ret = DealLinkInfo(linkInfo, numaBorrowReq, currentNodeInfo, errorMsg);
    EXPECT_EQ(ret, UBSE_ERROR);
    EXPECT_NE(errorMsg.find("Invalid"), std::string::npos);
}

TEST_F(TestUbseMemControllerApiAgent, DealLinkInfo_WrongSplitSize)
{
    std::string linkInfo = "0/0/1-1/0";
    UbseMemNumaBorrowReq numaBorrowReq{};
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "1";
    std::string errorMsg;
    auto ret = DealLinkInfo(linkInfo, numaBorrowReq, currentNodeInfo, errorMsg);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, DealLinkInfo_LinkNotExist)
{
    std::string linkInfo = "0/0/1-1/0/1";
    UbseMemNumaBorrowReq numaBorrowReq{};
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "1";
    std::string errorMsg;

    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodeInfos;
    MOCKER(&UbseNodeController::GetAllNodes).stubs().will(returnValue(nodeInfos));
    MOCKER(CheckLinkExist).stubs().will(returnValue(UBSE_ERROR));

    auto ret = DealLinkInfo(linkInfo, numaBorrowReq, currentNodeInfo, errorMsg);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, DealLinkInfo_NodeNotMatched)
{
    std::string linkInfo = "0/36/0-1/36/1";
    UbseMemNumaBorrowReq numaBorrowReq{};
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "99";
    std::string errorMsg;

    MOCKER(&UbseNodeController::GetAllNodes).reset();
    MOCKER(CheckLinkExist).reset();
    MOCKER(CheckLinkExist).stubs().will(returnValue(UBSE_OK));

    auto ret = DealLinkInfo(linkInfo, numaBorrowReq, currentNodeInfo, errorMsg);
    EXPECT_EQ(ret, UBSE_ERROR);
    EXPECT_NE(errorMsg.find("not matched"), std::string::npos);
}

TEST_F(TestUbseMemControllerApiAgent, FillSrcNuma_Success)
{
    UbseMemNumaBorrowReq numaBorrowReq{};
    numaBorrowReq.srcSocket = 36;
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "1";

    ubse::nodeController::UbseNodeInfo nodeInfo;
    nodeInfo.nodeId = "1";
    ubse::nodeController::UbseNumaLocation numaLocation{.numaId = 0};
    ubse::nodeController::UbseNumaInfo numaInfo;
    numaInfo.socketId = 36;
    nodeInfo.numaInfos[numaLocation] = numaInfo;

    MOCKER(&UbseNodeController::GetNodeById).stubs().will(returnValue(nodeInfo));
    auto ret = FillSrcNuma(numaBorrowReq, currentNodeInfo);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(numaBorrowReq.srcNuma, 0);
}

TEST_F(TestUbseMemControllerApiAgent, FillSrcNuma_NodeNotFound)
{
    UbseMemNumaBorrowReq numaBorrowReq{};
    numaBorrowReq.srcSocket = 36;
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "1";

    ubse::nodeController::UbseNodeInfo nodeInfo;
    nodeInfo.nodeId = "";

    MOCKER(&UbseNodeController::GetNodeById).stubs().will(returnValue(nodeInfo));
    auto ret = FillSrcNuma(numaBorrowReq, currentNodeInfo);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, FillSrcNuma_NumaNotFound)
{
    UbseMemNumaBorrowReq numaBorrowReq{};
    numaBorrowReq.srcSocket = 99;
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "1";

    ubse::nodeController::UbseNodeInfo nodeInfo;
    nodeInfo.nodeId = "1";
    ubse::nodeController::UbseNumaLocation numaLocation{.numaId = 0};
    ubse::nodeController::UbseNumaInfo numaInfo;
    numaInfo.socketId = 36;
    nodeInfo.numaInfos[numaLocation] = numaInfo;

    MOCKER(&UbseNodeController::GetNodeById).stubs().will(returnValue(nodeInfo));
    auto ret = FillSrcNuma(numaBorrowReq, currentNodeInfo);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, RegSpecifyLinkInfoCreateHandler_ModuleNull)
{
    std::shared_ptr<UbseApiServerModule> nullModule = nullptr;
    MOCKER(&UbseContext::GetModule<UbseApiServerModule>).stubs().will(returnValue(nullModule));
    EXPECT_NO_THROW(RegSpecifyLinkInfoCreateHandler());
}

TEST_F(TestUbseMemControllerApiAgent, RegSpecifyLinkInfoCreateHandler_RegisterFail)
{
    std::shared_ptr<UbseApiServerModule> apiModule = std::make_shared<UbseApiServerModule>();
    MOCKER(&UbseContext::GetModule<UbseApiServerModule>).reset();
    MOCKER(&UbseContext::GetModule<UbseApiServerModule>).stubs().will(returnValue(apiModule));
    MOCKER(&UbseApiServerModule::RegisterIpcHandler).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_NO_THROW(RegSpecifyLinkInfoCreateHandler());
}

TEST_F(TestUbseMemControllerApiAgent, RegSpecifyLinkInfoCreateHandler_Success)
{
    std::shared_ptr<UbseApiServerModule> apiModule = std::make_shared<UbseApiServerModule>();
    MOCKER(&UbseContext::GetModule<UbseApiServerModule>).reset();
    MOCKER(&UbseContext::GetModule<UbseApiServerModule>).stubs().will(returnValue(apiModule));
    MOCKER(&UbseApiServerModule::RegisterIpcHandler).reset();
    MOCKER(&UbseApiServerModule::RegisterIpcHandler).stubs().will(returnValue(UBSE_OK));
    EXPECT_NO_THROW(RegSpecifyLinkInfoCreateHandler());
}

TEST_F(TestUbseMemControllerApiAgent, GetWaitTimeout_ReturnsValue)
{
    std::chrono::seconds timeout(60);
    EXPECT_NO_THROW(GetWaitTimeout());
}

TEST_F(TestUbseMemControllerApiAgent, SwitchReturnType_FdReturn)
{
    SendParam sendParam("1", 1, 1);
    SwitchReturnType(sendParam, MemOperationType::FD_RETURN);
    EXPECT_EQ(sendParam.GetOpCode(), static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_FD_RETURN));
}

TEST_F(TestUbseMemControllerApiAgent, SwitchReturnType_NumaReturn)
{
    SendParam sendParam("1", 1, 1);
    SwitchReturnType(sendParam, MemOperationType::NUMA_RETURN);
    EXPECT_EQ(sendParam.GetOpCode(), static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_NUMA_RETURN));
}

TEST_F(TestUbseMemControllerApiAgent, SwitchReturnType_SharedReturn)
{
    SendParam sendParam("1", 1, 1);
    SwitchReturnType(sendParam, MemOperationType::SHARED_RETURN);
    EXPECT_EQ(sendParam.GetOpCode(), static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_SHARE_RETURN));
}

TEST_F(TestUbseMemControllerApiAgent, SwitchReturnType_AddrReturn)
{
    SendParam sendParam("1", 1, 1);
    SwitchReturnType(sendParam, MemOperationType::ADDR_RETURN);
    EXPECT_EQ(sendParam.GetOpCode(), static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_ADDR_RETURN));
}

TEST_F(TestUbseMemControllerApiAgent, SwitchReturnType_Default)
{
    SendParam sendParam("1", 1, 1);
    SwitchReturnType(sendParam, static_cast<MemOperationType>(99));
    EXPECT_EQ(sendParam.GetOpCode(), static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_NUMA_RETURN));
}

TEST_F(TestUbseMemControllerApiAgent, UbseMemFdBorrow_SignFail)
{
    UbseMemFdBorrowReq req{};
    req.name = "test_name";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 1024;
    UbseMemOperationResp resp{};

    MOCKER(mem::controller::IsHighSafety).stubs().will(returnValue(true));
    MOCKER(&mem::controller::UbseMemSignVerifier::Sign).stubs().will(returnValue(UBSE_ERROR));

    auto ret = UbseMemFdBorrow(req, resp);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerApiAgent, UbseMemFdBorrow_FutureMgrNull)
{
    UbseMemFdBorrowReq req{};
    req.name = "test_name";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 1024;
    UbseMemOperationResp resp{};

    MOCKER(mem::controller::IsHighSafety).reset();
    MOCKER(mem::controller::IsHighSafety).stubs().will(returnValue(false));
    std::shared_ptr<UbseFutureMgr> nullFutureMgr = nullptr;
    MOCKER(&UbseFutureMgr::CreateInstance).stubs().will(returnValue(nullFutureMgr));

    auto ret = UbseMemFdBorrow(req, resp);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, DeleteMemoryHandlerSuccess)
{
    // 准备测试数据
    UbseIpcMessage request{};
    UbseRequestContext context{};
    context.requestId = 12345;

    // 构造有效的请求数据
    UbseSerialization serialization;
    serialization << "valid_name"
                  << "NUMA_RETURN";
    request.buffer = serialization.GetBuffer();
    request.length = serialization.GetLength();

    // 模拟依赖项
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "1";
    MOCKER(&UbseGetCurrentNodeInfo).stubs().with(outBound(currentNodeInfo)).will(returnValue(UBSE_OK));

    // 模拟内存返回成功
    UbseMemOperationResp mockResp{};
    mockResp.errorCode = UBSE_OK;
    mockResp.errMsg = "Success";
    MOCKER(UbseMemReturn).stubs().will(returnValue(UBSE_OK));

    // 模拟API模块
    std::shared_ptr<UbseApiServerModule> apiModule = std::make_shared<UbseApiServerModule>();
    MOCKER(&UbseContext::GetModule<UbseApiServerModule>).stubs().will(returnValue(apiModule));
    MOCKER(&UbseApiServerModule::SendResponse).stubs().will(returnValue(UBSE_OK));

    // 执行测试
    EXPECT_EQ(DeleteMemoryHandler(request, context), UBSE_OK);
}

TEST_F(TestUbseMemControllerApiAgent, DeleteMemoryHandlerDeserializationFail)
{
    // 准备测试数据
    UbseIpcMessage request{};
    UbseRequestContext context{};

    // 构造无效的请求数据
    request.buffer = nullptr;
    request.length = 0;

    // 执行测试
    EXPECT_EQ(DeleteMemoryHandler(request, context), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, DeleteMemoryHandlerGetCurrentNodeFail)
{
    // 准备测试数据
    UbseIpcMessage request{};
    UbseRequestContext context{};

    // 构造有效的请求数据
    UbseSerialization serialization;
    serialization << "valid_name"
                  << "NUMA_RETURN";
    request.buffer = serialization.GetBuffer();
    request.length = serialization.GetLength();

    // 模拟获取当前节点信息失败
    MOCKER(&UbseGetCurrentNodeInfo).stubs().will(returnValue(UBSE_ERROR));

    // 执行测试
    EXPECT_EQ(DeleteMemoryHandler(request, context), UBSE_ERROR_NULLPTR);
}

TEST_F(TestUbseMemControllerApiAgent, DeleteMemoryHandlerMemoryReturnFail)
{
    UbseIpcMessage request{};
    UbseRequestContext context{};
    UbseSerialization serialization;
    serialization << "valid_name"
                  << "NUMA_RETURN";
    request.buffer = serialization.GetBuffer();
    request.length = serialization.GetLength();
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "1";
    MOCKER(&UbseGetCurrentNodeInfo).stubs().with(outBound(currentNodeInfo)).will(returnValue(UBSE_OK));
    MOCKER(UbseMemReturn).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(DeleteMemoryHandler(request, context), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, DealLinkInfo_WrongSize)
{
    std::string linkInfo = "0/0/1";
    ubse::mem::controller::agent::UbseMemNumaBorrowReq numaBorrowReq;
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "1";
    std::string errorMsg;
    EXPECT_EQ(DealLinkInfo(linkInfo, numaBorrowReq, currentNodeInfo, errorMsg), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, DealLinkInfo_InvalidFirstLink)
{
    std::string linkInfo = "0-0-1-1/0/1";
    ubse::mem::controller::agent::UbseMemNumaBorrowReq numaBorrowReq;
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "1";
    std::string errorMsg;
    EXPECT_EQ(DealLinkInfo(linkInfo, numaBorrowReq, currentNodeInfo, errorMsg), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, DealLinkInfo_InvalidSecondLink)
{
    std::string linkInfo = "0/0/1-1-0-1";
    ubse::mem::controller::agent::UbseMemNumaBorrowReq numaBorrowReq;
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "1";
    std::string errorMsg;
    EXPECT_EQ(DealLinkInfo(linkInfo, numaBorrowReq, currentNodeInfo, errorMsg), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, DealLinkInfo_NodeMismatch)
{
    std::string linkInfo = "0/0/1-1/0/1";
    ubse::mem::controller::agent::UbseMemNumaBorrowReq numaBorrowReq;
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "999";
    std::string errorMsg;

    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodeInfos;
    ubse::nodeController::UbseNodeInfo nodeInfo;
    nodeInfo.nodeId = "node0";
    nodeInfo.slotId = 0;
    nodeInfos["node0"] = nodeInfo;
    MOCKER(&UbseNodeController::GetAllNodes).stubs().will(returnValue(nodeInfos));

    EXPECT_EQ(DealLinkInfo(linkInfo, numaBorrowReq, currentNodeInfo, errorMsg), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, GetWaitTimeout_Test)
{
    std::chrono::seconds timeout = GetWaitTimeout();
    EXPECT_GT(timeout.count(), 0);
}

TEST_F(TestUbseMemControllerApiAgent, FillLinkInfo_ConvertSocketIdFail)
{
    std::vector<std::string> link = {"node1", "abc", "1"};
    ubse::mem::controller::agent::UbseMemNumaBorrowReq numaBorrowReq;
    auto ret = ubse::mem::controller::agent::FillLinkInfo(link, numaBorrowReq);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerApiAgent, FillLinkInfo_ConvertPortFail)
{
    std::vector<std::string> link = {"node1", "0", "abc"};
    ubse::mem::controller::agent::UbseMemNumaBorrowReq numaBorrowReq;
    auto ret = ubse::mem::controller::agent::FillLinkInfo(link, numaBorrowReq);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerApiAgent, CheckRemoteExist_ConvertFail)
{
    ubse::nodeController::UbsePortInfo portInfo;
    portInfo.remoteChipId = "abc";
    std::vector<std::string> secondLink = {"1", "0", "1"};
    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodeInfos;
    auto ret = ubse::mem::controller::agent::CheckRemoteExist(portInfo, secondLink, nodeInfos);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerApiAgent, CheckRemoteExist_NodeNotFound)
{
    ubse::nodeController::UbsePortInfo portInfo;
    portInfo.remoteChipId = "0";
    portInfo.remoteSlotId = "999";
    std::vector<std::string> secondLink = {"1", "0", "1"};
    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodeInfos;
    ubse::nodeController::UbseNodeInfo nodeInfo;
    nodeInfo.slotId = 0;
    nodeInfos["node0"] = nodeInfo;
    auto ret = ubse::mem::controller::agent::CheckRemoteExist(portInfo, secondLink, nodeInfos);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerApiAgent, CheckRemoteExist_CpuInfoNotFound)
{
    ubse::nodeController::UbsePortInfo portInfo;
    portInfo.remoteChipId = "0";
    portInfo.remoteSlotId = "0";
    std::vector<std::string> secondLink = {"1", "0", "1"};
    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodeInfos;
    ubse::nodeController::UbseNodeInfo nodeInfo;
    nodeInfo.slotId = 0;
    nodeInfo.nodeId = "node0";
    nodeInfos["node0"] = nodeInfo;
    auto ret = ubse::mem::controller::agent::CheckRemoteExist(portInfo, secondLink, nodeInfos);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerApiAgent, CheckRemoteExist_SecondLinkWrongSize)
{
    ubse::nodeController::UbsePortInfo portInfo;
    portInfo.remoteChipId = "0";
    portInfo.remoteSlotId = "0";
    std::vector<std::string> secondLink = {"1", "0"};
    ubse::nodeController::UbseCpuLocation cpuLoc;
    cpuLoc.nodeId = "0";
    cpuLoc.chipId = 0;
    ubse::nodeController::UbseCpuInfo cpuInfo;
    cpuInfo.socketId = 0;
    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodeInfos;
    ubse::nodeController::UbseNodeInfo nodeInfo;
    nodeInfo.slotId = 0;
    nodeInfo.nodeId = "node0";
    nodeInfo.cpuInfos[cpuLoc] = cpuInfo;
    nodeInfos["node0"] = nodeInfo;
    auto ret = ubse::mem::controller::agent::CheckRemoteExist(portInfo, secondLink, nodeInfos);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerApiAgent, CheckLinkExist_InvalidSocketStr)
{
    ubse::nodeController::UbseNodeInfo nodeInfo;
    nodeInfo.nodeId = "node0";
    nodeInfo.slotId = 0;
    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodeInfos;
    nodeInfos["node0"] = nodeInfo;
    MOCKER(&UbseNodeController::GetAllNodes).stubs().will(returnValue(nodeInfos));
    std::vector<std::string> firstLink = {"0", "abc", "1"};
    std::vector<std::string> secondLink = {"1", "0", "1"};
    auto ret = ubse::mem::controller::agent::CheckLinkExist(firstLink, secondLink);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerApiAgent, CheckLinkExist_RemotePortMismatch)
{
    ubse::nodeController::UbseNodeInfo nodeInfo;
    nodeInfo.nodeId = "node0";
    nodeInfo.slotId = 0;
    ubse::nodeController::UbseCpuLocation cpuLoc;
    cpuLoc.nodeId = "node0";
    cpuLoc.chipId = 0;
    ubse::nodeController::UbseCpuInfo cpuInfo;
    cpuInfo.socketId = 0;
    ubse::nodeController::UbsePortInfo portInfo;
    portInfo.portStatus = ubse::nodeController::PortStatus::UP;
    portInfo.remotePortId = "0";
    portInfo.remoteSlotId = "0";
    cpuInfo.portInfos["1"] = portInfo;
    nodeInfo.cpuInfos[cpuLoc] = cpuInfo;
    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodeInfos;
    nodeInfos["node0"] = nodeInfo;
    MOCKER(&UbseNodeController::GetAllNodes).stubs().will(returnValue(nodeInfos));
    std::vector<std::string> firstLink = {"0", "0", "1"};
    std::vector<std::string> secondLink = {"1", "0", "999"};
    auto ret = ubse::mem::controller::agent::CheckLinkExist(firstLink, secondLink);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerApiAgent, DealLinkInfo_FirstLinkMatch)
{
    std::string linkInfo = "0/0/1-1/0/1";
    ubse::mem::controller::agent::UbseMemNumaBorrowReq numaBorrowReq;
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "0";
    std::string errorMsg;
    MOCKER_CPP(&ubse::mem::controller::agent::CheckLinkExist).stubs().will(returnValue(UBSE_OK));
    auto ret = DealLinkInfo(linkInfo, numaBorrowReq, currentNodeInfo, errorMsg);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(numaBorrowReq.srcSocket, 0);
    EXPECT_EQ(numaBorrowReq.linkInfo.lenderNode, "1");
}

TEST_F(TestUbseMemControllerApiAgent, DealLinkInfo_SecondLinkMatch)
{
    std::string linkInfo = "0/0/1-1/0/1";
    ubse::mem::controller::agent::UbseMemNumaBorrowReq numaBorrowReq;
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "1";
    std::string errorMsg;
    MOCKER_CPP(&ubse::mem::controller::agent::CheckLinkExist).stubs().will(returnValue(UBSE_OK));
    auto ret = DealLinkInfo(linkInfo, numaBorrowReq, currentNodeInfo, errorMsg);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(numaBorrowReq.srcSocket, 0);
    EXPECT_EQ(numaBorrowReq.linkInfo.lenderNode, "0");
}

TEST_F(TestUbseMemControllerApiAgent, DealLinkInfo_ClosSkipsDirectTopologyCheck)
{
    const std::string linkInfo = "0/36/5-1/36/5";
    UbseMemNumaBorrowReq numaBorrowReq;
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "0";
    std::string errorMsg;
    MOCKER_CPP(&ubse::adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(true));
    MOCKER_CPP(&ubse::mem::controller::agent::CheckLinkExist).stubs().will(returnValue(UBSE_ERROR));

    auto ret = DealLinkInfo(linkInfo, numaBorrowReq, currentNodeInfo, errorMsg);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(numaBorrowReq.srcSocket, 36);
    EXPECT_EQ(numaBorrowReq.linkInfo.lenderNode, "1");
    EXPECT_EQ(numaBorrowReq.linkInfo.lenderSocketId, 36);
    EXPECT_EQ(numaBorrowReq.linkInfo.lenderPort, 5);
}

TEST_F(TestUbseMemControllerApiAgent, DealLinkInfo_ClosRejectsMismatchedPorts)
{
    UbseMemNumaBorrowReq numaBorrowReq;
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "0";
    std::string errorMsg;
    MOCKER_CPP(&ubse::adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(true));
    MOCKER_CPP(&ubse::mem::controller::agent::CheckLinkExist).stubs().will(returnValue(UBSE_ERROR));

    EXPECT_EQ(DealLinkInfo("0/36/2-1/36/5", numaBorrowReq, currentNodeInfo, errorMsg), UBSE_ERROR);
    EXPECT_EQ(errorMsg, "CLOS linkInfo requires matching non-negative port IDs on both endpoints.");

    EXPECT_EQ(DealLinkInfo("0/36/5-/36/5", numaBorrowReq, currentNodeInfo, errorMsg), UBSE_ERROR);
    EXPECT_EQ(errorMsg, "CLOS linkInfo requires a non-empty remote nodeId and non-negative socket IDs.");

    MOCKER_CPP(ubse::utils::ConvertStrToInt).stubs().will(invoke(+[](const std::string& str, int& out) -> UbseResult {
        out = (str == "neg") ? -1 : std::stoi(str);
        return UBSE_OK;
    }));
    EXPECT_EQ(DealLinkInfo("0/neg/5-1/36/5", numaBorrowReq, currentNodeInfo, errorMsg), UBSE_ERROR);
    EXPECT_EQ(errorMsg, "CLOS linkInfo requires a non-empty remote nodeId and non-negative socket IDs.");
    EXPECT_EQ(DealLinkInfo("0/36/5-1/neg/5", numaBorrowReq, currentNodeInfo, errorMsg), UBSE_ERROR);
    EXPECT_EQ(errorMsg, "CLOS linkInfo requires a non-empty remote nodeId and non-negative socket IDs.");
}

TEST_F(TestUbseMemControllerApiAgent, DealLinkInfo_ConvertSrcSocketFail)
{
    std::string linkInfo = "0/abc/1-1/0/1";
    ubse::mem::controller::agent::UbseMemNumaBorrowReq numaBorrowReq;
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "0";
    std::string errorMsg;
    MOCKER_CPP(&ubse::mem::controller::agent::CheckLinkExist).stubs().will(returnValue(UBSE_OK));
    auto ret = DealLinkInfo(linkInfo, numaBorrowReq, currentNodeInfo, errorMsg);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerApiAgent, DealLinkInfo_NodeMismatchAfterCheck)
{
    std::string linkInfo = "0/0/1-1/0/1";
    ubse::mem::controller::agent::UbseMemNumaBorrowReq numaBorrowReq;
    UbseRoleInfo currentNodeInfo;
    currentNodeInfo.nodeId = "999";
    std::string errorMsg;
    MOCKER_CPP(&ubse::mem::controller::agent::CheckLinkExist).stubs().will(returnValue(UBSE_OK));
    auto ret = DealLinkInfo(linkInfo, numaBorrowReq, currentNodeInfo, errorMsg);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerApiAgent, DealBorrowWaitTimeOut_ExecutorNull)
{
    ubse::task_executor::UbseTaskExecutorPtr nullExecutor;
    MOCKER_CPP(&ubse::mem::util::GetExecutor).stubs().will(returnValue(nullExecutor));
    EXPECT_NO_FATAL_FAILURE(
        ubse::mem::controller::agent::DealBorrowWaitTimeOut("test", "node1", "node2", MemOperationType::FD_RETURN));
}

TEST_F(TestUbseMemControllerApiAgent, DealBorrowWaitTimeOut_Success)
{
    ubse::task_executor::UbseTaskExecutorPtr executor =
        new ubse::task_executor::UbseTaskExecutor("ubseMemController", 1, 1);
    MOCKER_CPP(&ubse::mem::util::GetExecutor).stubs().will(returnValue(executor));
    MOCKER(UbseMemReturn).stubs().will(returnValue(UBSE_OK));
    bool (task_executor::UbseTaskExecutor::*func)(const std::function<void()>& task) =
        &task_executor::UbseTaskExecutor::Execute;
    MOCKER(func).stubs().will(returnValue(true));
    EXPECT_NO_FATAL_FAILURE(
        ubse::mem::controller::agent::DealBorrowWaitTimeOut("test", "node1", "node2", MemOperationType::FD_RETURN));
}

TEST_F(TestUbseMemControllerApiAgent, UbseMemFdBorrow_GetMasterFail)
{
    GlobalMockObject::reset();
    UbseMemFdBorrowReq req{};
    UbseMemOperationResp resp{};
    StubGlobalMaster("", UBSE_ERROR);
    MOCKER_CPP(&ubse::mem::controller::IsHighSafety).stubs().will(returnValue(false));
    EXPECT_EQ(ubse::mem::controller::agent::UbseMemFdBorrow(req, resp), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, UbseMemFdBorrow_ComModuleNull)
{
    GlobalMockObject::reset();
    UbseMemFdBorrowReq req{};
    UbseMemOperationResp resp{};
    StubGlobalMaster("1", UBSE_OK);
    std::shared_ptr<UbseComModule> nullModule = nullptr;
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(nullModule));
    MOCKER_CPP(&ubse::mem::controller::IsHighSafety).stubs().will(returnValue(false));
    EXPECT_EQ(ubse::mem::controller::agent::UbseMemFdBorrow(req, resp), UBSE_ERROR_NULLPTR);
}

TEST_F(TestUbseMemControllerApiAgent, UbseMemFdBorrow_SignFailed)
{
    UbseMemFdBorrowReq req{};
    UbseMemOperationResp resp{};
    MOCKER_CPP(&ubse::mem::controller::IsHighSafety).stubs().will(returnValue(true));
    MOCKER_CPP(&ubse::mem::controller::UbseMemSignVerifier::Sign).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(ubse::mem::controller::agent::UbseMemFdBorrow(req, resp), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerApiAgent, AgentRoutesShareDetachToLocalMaster)
{
    auto electionModule = std::make_shared<UbseElectionModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseElectionModule>).stubs().will(returnValue(electionModule));
    auto comModule = std::make_shared<UbseComModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(comModule));
    MOCKER_CPP(&election::UbseGetMasterInfo).expects(never());

    election::Node localMaster{};
    localMaster.id = "cascade-master-detach";
    MOCKER(&UbseElectionModule::GetLocalMasterNode)
        .expects(once())
        .with(outBound(localMaster))
        .will(returnValue(UBSE_OK));

    using DetachReqSimpoPtr = mem::controller::message::UbseMemShareDetachReqSimpoPtr;
    const auto sendFunc = &UbseComModule::RpcSend<DetachReqSimpoPtr, UbseBaseMessagePtr>;
    MOCKER(sendFunc).expects(once()).will(
        invoke(+[](UbseComModule*, const SendParam& sendParam, DetachReqSimpoPtr& request, UbseBaseMessagePtr&,
                   const bool) -> UbseResult {
            EXPECT_EQ("cascade-master-detach", sendParam.GetRemoteId());
            EXPECT_EQ(static_cast<uint16_t>(com::UbseModuleCode::UBSE_MEM_BORROW), sendParam.GetModuleCode());
            EXPECT_EQ(static_cast<uint16_t>(com::UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_DETACH),
                      sendParam.GetOpCode());
            EXPECT_NE(request, nullptr);
            if (request != nullptr) {
                const auto sentReq = request->GetUbseMemShareDetachReq();
                UbseMemOperationResp okResp{};
                okResp.name = sentReq.name;
                okResp.requestNodeId = sentReq.requestNodeId;
                okResp.errorCode = UBSE_OK;
                UbseFutureMgr::SetResult(GetRequestIdNew(sentReq.name, sentReq.requestNodeId), okResp);
            }
            return UBSE_OK;
        }));

    UbseMemShareDetachReq req{};
    req.name = "share-detach-local-master";
    req.requestNodeId = "agent-detach-1";
    UbseMemOperationResp resp{};
    EXPECT_EQ(UBSE_OK, agent::UbseMemShareDetach(req, resp));
}

TEST_F(TestUbseMemControllerApiAgent, AgentLocalMasterFailureModesForShareDetach)
{
    enum class FailMode
    {
        NULL_ELECTION,
        LOOKUP_ERROR,
        EMPTY_MASTER_ID
    };
    for (auto mode : {FailMode::NULL_ELECTION, FailMode::LOOKUP_ERROR, FailMode::EMPTY_MASTER_ID}) {
        GlobalMockObject::verify();
        SCOPED_TRACE(static_cast<int>(mode));
        MOCKER_CPP(BorrowFailedAdvice).stubs();
        MOCKER_CPP(&election::UbseGetMasterInfo).expects(never());
        MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).expects(never());
        std::shared_ptr<UbseElectionModule> module;
        uint32_t expected = UBSE_ERROR_NULLPTR;
        if (mode != FailMode::NULL_ELECTION) {
            module = std::make_shared<UbseElectionModule>();
            if (mode == FailMode::LOOKUP_ERROR) {
                MOCKER(&UbseElectionModule::GetLocalMasterNode).expects(once()).will(returnValue(UBSE_ERROR));
                expected = UBSE_ERROR;
            } else {
                election::Node master{};
                MOCKER(&UbseElectionModule::GetLocalMasterNode)
                    .expects(once())
                    .with(outBound(master))
                    .will(returnValue(UBSE_OK));
                expected = UBSE_ERR_NODE_NOT_EXIST;
            }
        }
        MOCKER_CPP(&UbseContext::GetModule<UbseElectionModule>).stubs().will(returnValue(module));
        UbseMemShareDetachReq req{};
        req.name = "share-detach-fail-" + std::to_string(static_cast<int>(mode));
        req.requestNodeId = "agent-1";
        UbseMemOperationResp resp{};
        EXPECT_EQ(expected, agent::UbseMemShareDetach(req, resp));
        EXPECT_EQ(UBSE_ERR_TIMEOUT, resp.errorCode);
    }
}

} // namespace ubse::mem_controller::ut
