/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2024-2025. All rights reserved.
 */

#include "test_ubse_node_controller_agent.h"

#include <future>
#include <thread>

#include "adapter_plugins/mti/ubse_mti_interface.h"
#include "ubse_node_controller_agent.cpp"

namespace ubse::node_controller::ut {
namespace {
std::promise<void>* g_agentFillEnteredPromise = nullptr;
std::atomic<bool> g_agentFillSignaled{false};

UbseResult MockFillComUrmaSignalAndFail(UbseNodeComUrmaCollector*)
{
    if (g_agentFillEnteredPromise != nullptr && !g_agentFillSignaled.exchange(true)) {
        g_agentFillEnteredPromise->set_value();
    }
    return UBSE_ERROR;
}
} // namespace

void TestUbseNodeControllerAgent::SetUp()
{
    g_globalStop.store(false);
    g_agentFillEnteredPromise = nullptr;
    g_agentFillSignaled.store(false);
    Test::SetUp();
}

void TestUbseNodeControllerAgent::TearDown()
{
    g_globalStop.store(false);
    g_agentFillEnteredPromise = nullptr;
    g_agentFillSignaled.store(false);
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestUbseNodeControllerAgent, RegAgentMsgHandler)
{
    MOCKER(UbseRegRpcService).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));

    EXPECT_EQ(RegAgentMsgHandler(), UBSE_ERROR);
    EXPECT_EQ(RegAgentMsgHandler(), UBSE_OK);
}

Ref<UbseTaskExecutor> MockAgentCreateNullTaskPtr(const std::string& name, uint16_t threadNum, uint32_t queueCapacity)
{
    return nullptr;
}

// Initialize 会注册捕获 this 的全局选举 handler（CHANGE_TO_STANDBY/CHANGE_TO_AGENT），
// 而 agent 是栈对象，用例结束即销毁；若不解除注册，后续任何用例触发 SwitchRole 时，
// RoleChangeNotifyAsync 的分离线程会调用悬挂 handler（ClearMirror），
// 破坏主线程栈，表现为随机的 stack smashing / double free。必须在 agent 析构前解除注册。
static void DetachNodeAgentElectionHandlers()
{
    UbseElectionChangeDeAttachHandler(UbseElectionHandlerBuilder()
                                          .SetType(UbseElectionEventType::CHANGE_TO_STANDBY)
                                          .SetName(UBSE_NODE_STANDBY_PULL_HANDLER)
                                          .Build());
    UbseElectionChangeDeAttachHandler(UbseElectionHandlerBuilder()
                                          .SetType(UbseElectionEventType::CHANGE_TO_AGENT)
                                          .SetName(UBSE_NODE_AGENT_CLEAR_MIRROR_HANDLER)
                                          .Build());
}

TEST_F(TestUbseNodeControllerAgent, Initialize_Fail)
{
    UbseNodeControllerAgent agent{};

    MOCKER(&UbseTaskExecutor::Create).stubs().will(invoke(MockAgentCreateNullTaskPtr));

    EXPECT_EQ(agent.Initialize(), UBSE_ERROR_NULLPTR);
    // 第2次 Initialize 已注册全局 handler 后才失败，需解除注册
    DetachNodeAgentElectionHandlers();
}

TEST_F(TestUbseNodeControllerAgent, Initialize)
{
    UbseNodeControllerAgent agent{};

    EXPECT_EQ(agent.Initialize(), UBSE_OK);
    DetachNodeAgentElectionHandlers();
}

TEST_F(TestUbseNodeControllerAgent, CollectBaseInfo)
{
    MOCKER(CollectNodeBaseInfo).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));

    UbseNodeInfo info{};
    EXPECT_NO_THROW(CollectBaseInfo(info));
}

TEST_F(TestUbseNodeControllerAgent, CollectTopology)
{
    MOCKER(CollectNodeTopology).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));

    UbseNodeInfo info{};
    EXPECT_NO_THROW(CollectTopology(info));
}

UbseResult MockCollectNodeTopology(UbseNodeInfo& ubseNodeInfo)
{
    ubseNodeInfo.nodeId = "node1";
    ubseNodeInfo.slotId = 1;
    return UBSE_OK;
}

TEST_F(TestUbseNodeControllerAgent, UbseNodeInfoCollect)
{
    MOCKER_CPP(CollectNodeBaseInfo).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
    MOCKER_CPP(CollectNodeTopology).stubs().will(returnValue(UBSE_ERROR)).then(invoke(MockCollectNodeTopology));

    UbseNodeInfo defaultNodeInfo{nodeId: "node0"};
    MOCKER(&UbseNodeController::GetCurNode).stubs().will(returnValue(defaultNodeInfo));
    MOCKER(&UbseNodeController::UpdateNodeInfo).stubs().will(returnValue(UBSE_OK));
    MOCKER(&UbseNodeController::UpdateDevDirConnectInfo).stubs().will(ignoreReturnValue());
    EXPECT_EQ(UbseNodeInfoCollect().nodeId, "node0");
    EXPECT_EQ(UbseNodeInfoCollect().nodeId, "node0");
    EXPECT_EQ(UbseNodeInfoCollect().nodeId, "node1");
}

uint32_t MockUbseGetMasterInfo(UbseRoleInfo& roleInfo)
{
    roleInfo.nodeId = "node1";
    return UBSE_OK;
}

TEST_F(TestUbseNodeControllerAgent, UbseNodeInfoLcneNotifyHandler)
{
    UbseNodeInfo info{nodeId: "node0"};
    MOCKER(UbseNodeInfoCollect).stubs().will(returnValue(info));
    MOCKER(&UbseNodeController::UpdateNodeInfo).stubs().will(returnValue(UBSE_OK));
    MOCKER(&UbseNodeController::UpdateDevDirConnectInfo).stubs().will(ignoreReturnValue());

    MOCKER(UbseGetMasterInfo).stubs().will(returnValue(UBSE_ERROR)).then(invoke(MockUbseGetMasterInfo));
    MOCKER(LcneChangeReportNodeInfo).stubs().will(returnValue(UBSE_OK));

    UbseNodeControllerAgent agent{};
    std::string id = "id";
    std::string msg = "msg";
    EXPECT_EQ(agent.UbseNodeInfoLcneNotifyHandler(id, msg), UBSE_ERROR);
    EXPECT_EQ(agent.UbseNodeInfoLcneNotifyHandler(id, msg), UBSE_OK);
}

TEST_F(TestUbseNodeControllerAgent, UnInitialize)
{
    UbseNodeControllerAgent agent{};
    EXPECT_NO_THROW(agent.UnInitialize());
}

TEST_F(TestUbseNodeControllerAgent, Stop)
{
    UbseNodeControllerAgent agent{};
    agent.taskExecutor_ = new (std::nothrow) UbseTaskExecutor("name", 1, 1);
    MOCKER(UbseTimerHandlerUnregister).stubs().will(ignoreReturnValue());
    MOCKER(UbseUnSubEvent).stubs().will(returnValue(UBSE_OK));
    EXPECT_NO_THROW(agent.Stop());
}

TEST_F(TestUbseNodeControllerAgent, UbseNodeInfoReport)
{
    GTEST_SKIP();
    UbseNodeInfo info{};
    MOCKER(UbseNodeInfoCollect).stubs().will(returnValue(info));

    MOCKER(UbseGetMasterInfo).stubs().will(returnValue(UBSE_ERROR)).then(invoke(MockUbseGetMasterInfo));
    EXPECT_EQ(UbseNodeInfoReport(), UBSE_ERROR);
    UbseNodeController::GetInstance().currentNodeId = "node1";
    EXPECT_EQ(UbseNodeInfoReport(), UBSE_OK);
    UbseNodeController::GetInstance().currentNodeId = "node0";
    MOCKER(UbseNodeReportNodeInfo).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(UbseNodeInfoReport(), UBSE_OK);
}

TEST_F(TestUbseNodeControllerAgent, UbseNodeInfoReportTimerHandler)
{
    UbseNodeControllerAgent agent{};
    agent.taskExecutor_ = new (std::nothrow) UbseTaskExecutor("name", 1, 1);
    bool (UbseTaskExecutor::*func)(const std::function<void()>& task) = &UbseTaskExecutor::Execute;
    MOCKER(func).stubs().will(returnValue(true));
    EXPECT_EQ(agent.UbseNodeInfoReportTimerHandler(), UBSE_OK);
}

TEST_F(TestUbseNodeControllerAgent, Start)
{
    UbseNodeControllerAgent agent{};
    agent.taskExecutor_ = new (std::nothrow) UbseTaskExecutor("name", 1, 1);
    MOCKER(RegAgentMsgHandler).stubs().will(returnValue(UBSE_OK));
    bool (UbseTaskExecutor::*func)(const std::function<void()>& task) = &UbseTaskExecutor::Execute;
    MOCKER(func).stubs().will(returnValue(true));
    EXPECT_EQ(agent.Start(), UBSE_OK);
}

TEST_F(TestUbseNodeControllerAgent, StartExec)
{
    UbseNodeControllerAgent agent{};
    MOCKER_CPP(&UbseNodeComUrmaCollector::FillComUrmaInfo).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseNodeComUrmaCollector::FillComUrmaInfoClos).stubs().will(returnValue(UBSE_OK));
    MOCKER(CollectBaseInfo).stubs().will(ignoreReturnValue());
    MOCKER(CollectTopology).stubs().will(ignoreReturnValue());
    MOCKER(&UbseNodeController::UpdateNodeInfo).stubs().will(returnValue(UBSE_OK));
    MOCKER(&UbseNodeController::UpdateNodeInfoLocalState).stubs().will(ignoreReturnValue());
    MOCKER(&UbseNodeController::UpdateDevDirConnectInfo).stubs().will(ignoreReturnValue());
    MOCKER(UbseTimerHandlerRegister).stubs().will(returnValue(UBSE_OK));
    MOCKER(SetUrmaUvs).stubs().will(returnValue(UBSE_OK));
    MOCKER(UbseSubEvent).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
    EXPECT_NO_THROW(agent.StartExec());
}

static UbseResult MockSerializeUbseNode_Success(const UbseNodeInfo& info, uint8_t*& data, size_t& size)
{
    static uint8_t mockData[10];
    data = mockData;
    size = 10;
    return UBSE_OK;
}

static UbseResult MockSerializeUbseNode_Fail(const UbseNodeInfo& info, uint8_t*& data, size_t& size)
{
    return UBSE_ERROR;
}

TEST_F(TestUbseNodeControllerAgent, SafeSerializeUbseNode_Success)
{
    UbseNodeInfo info{};
    UbseByteBuffer buffer{};

    MOCKER(SerializeUbseNode).stubs().will(invoke(MockSerializeUbseNode_Success));

    auto ret = SafeSerializeUbseNode(info, buffer);

    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_NE(buffer.data, nullptr);
    EXPECT_EQ(buffer.len, 10);
    EXPECT_NE(buffer.freeFunc, nullptr);
}

TEST_F(TestUbseNodeControllerAgent, SafeSerializeUbseNode_Fail)
{
    UbseNodeInfo info{};
    UbseByteBuffer buffer{};

    MOCKER(SerializeUbseNode).stubs().will(invoke(MockSerializeUbseNode_Fail));

    auto ret = SafeSerializeUbseNode(info, buffer);

    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseNodeControllerAgent, UbseNodeReportNodeInfo_SerializeFail)
{
    std::string nodeId = "test-node";
    UbseNodeInfo info{};

    MOCKER(SerializeUbseNode).stubs().will(returnValue(UBSE_ERROR));

    auto ret = UbseNodeReportNodeInfo(nodeId, info);

    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseNodeControllerAgent, UbseNodeReportNodeInfo_RpcSendFail)
{
    std::string nodeId = "test-node";
    UbseNodeInfo info{};

    MOCKER(SerializeUbseNode).stubs().will(returnValue(UBSE_OK));
    MOCKER(UbseRpcSend).stubs().will(returnValue(UBSE_ERROR));

    auto ret = UbseNodeReportNodeInfo(nodeId, info);

    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseNodeControllerAgent, LcneChangeReportNodeInfo_SerializeFail)
{
    std::string nodeId = "test-node";
    UbseNodeInfo info{};

    MOCKER(SerializeUbseNode).stubs().will(returnValue(UBSE_ERROR));

    auto ret = LcneChangeReportNodeInfo(nodeId, info);

    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseNodeControllerAgent, LcneChangeReportNodeInfo_RpcSendFail)
{
    std::string nodeId = "test-node";
    UbseNodeInfo info{};

    MOCKER(SerializeUbseNode).stubs().will(returnValue(UBSE_OK));
    MOCKER(UbseRpcSend).stubs().will(returnValue(UBSE_ERROR));

    auto ret = LcneChangeReportNodeInfo(nodeId, info);

    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseNodeControllerAgent, CollectNodeInfoHandler_Success)
{
    UbseByteBuffer req{nullptr, 0, nullptr};
    UbseByteBuffer resp{};

    MOCKER(SerializeUbseNode).stubs().will(returnValue(UBSE_OK));

    auto ret = CollectNodeInfoHandler(req, resp);

    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_NE(resp.freeFunc, nullptr);
}

TEST_F(TestUbseNodeControllerAgent, CollectNodeInfoHandler_SerializeFail)
{
    UbseByteBuffer req{nullptr, 0, nullptr};
    UbseByteBuffer resp{};

    MOCKER(SerializeUbseNode).stubs().will(returnValue(UBSE_ERROR));

    auto ret = CollectNodeInfoHandler(req, resp);

    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseNodeControllerAgent, GetAllNodeInfoFromRemoteRespHandler_Success)
{
    std::string nodeId = "test-node";
    std::vector<UbseNodeInfo> infos{};
    UbseResult getRet = UBSE_OK;
    uint8_t buffer[10] = {0};
    UbseByteBuffer respData{buffer, 10, nullptr};
    uint32_t resCode = UBSE_OK;

    MOCKER(DeSerializeUbseNodeList).stubs().will(returnValue(UBSE_OK));

    GetAllNodeInfoFromRemoteRespHandler(nodeId, respData, resCode, infos, getRet);

    EXPECT_EQ(getRet, UBSE_OK);
}

TEST_F(TestUbseNodeControllerAgent, GetAllNodeInfoFromRemoteRespHandler_Fail)
{
    std::string nodeId = "test-node";
    std::vector<UbseNodeInfo> infos{};
    UbseResult getRet = UBSE_OK;
    uint8_t buffer[10] = {0};
    UbseByteBuffer respData{buffer, 10, nullptr};
    uint32_t resCode = UBSE_ERROR;

    GetAllNodeInfoFromRemoteRespHandler(nodeId, respData, resCode, infos, getRet);

    EXPECT_EQ(getRet, UBSE_ERROR);
}

TEST_F(TestUbseNodeControllerAgent, GetAllNodeInfoFromRemote_SerializeFail)
{
    std::string nodeId = "test-node";
    std::vector<UbseNodeInfo> infos{};

    MOCKER(SerializeUbseNodeList).stubs().will(returnValue(UBSE_ERROR));

    auto ret = GetAllNodeInfoFromRemote(nodeId, infos);

    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseNodeControllerAgent, GetAllNodeInfoFromRemote_RpcSendFail)
{
    std::string nodeId = "test-node";
    std::vector<UbseNodeInfo> infos{};

    MOCKER(SerializeUbseNodeList).stubs().will(returnValue(UBSE_OK));
    MOCKER(UbseRpcSend).stubs().will(returnValue(UBSE_ERROR));

    auto ret = GetAllNodeInfoFromRemote(nodeId, infos);

    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseNodeControllerAgent, HandleGetDirConnectInfoCallback_Success)
{
    std::string nodeId = "test-node";
    std::map<std::string, PhysicalLink> devDirConnectInfoRemote{};
    UbseResult getRet = UBSE_OK;
    bool callbackCalled = false;
    std::mutex mtx;
    std::condition_variable cv;

    uint8_t buffer[10] = {0};
    UbseByteBuffer respData{buffer, 10, nullptr};
    uint32_t resCode = UBSE_OK;

    MOCKER(DeSerializeDevDirConnectInfo).stubs().will(returnValue(UBSE_OK));

    HandleGetDirConnectInfoCallback(nodeId, respData, resCode, devDirConnectInfoRemote, getRet, callbackCalled, mtx,
                                    cv);

    EXPECT_EQ(getRet, UBSE_OK);
    EXPECT_TRUE(callbackCalled);
}

TEST_F(TestUbseNodeControllerAgent, UbseGetDirConnectInfoFromRemote_AllocFail)
{
    std::string nodeId = "test-node";
    std::map<std::string, PhysicalLink> devDirConnectInfoRemote{};

    MOCKER(operator new[]).stubs().will(returnValue(static_cast<void*>(nullptr)));

    auto ret = UbseGetDirConnectInfoFromRemote(nodeId, devDirConnectInfoRemote);

    EXPECT_EQ(ret, UBSE_ERROR_NULLPTR);
}

TEST_F(TestUbseNodeControllerAgent, UbseGetDirConnectInfoFromRemote_RpcSendFail)
{
    std::string nodeId = "test-node";
    std::map<std::string, PhysicalLink> devDirConnectInfoRemote{};

    MOCKER(UbseRpcSend).stubs().will(returnValue(UBSE_ERROR));

    auto ret = UbseGetDirConnectInfoFromRemote(nodeId, devDirConnectInfoRemote);

    EXPECT_EQ(ret, UBSE_ERROR);
}

namespace {
void ExpectStartReady(bool urma)
{
    GlobalMockObject::verify();
    MOCKER_CPP(ubse::nodeMgr::IsUrma).stubs().will(returnValue(urma));
    MOCKER_CPP(ubse::config::UbseIsUrmaSupported).stubs().will(returnValue(false));
    MOCKER(CollectBaseInfo).expects(once()).will(ignoreReturnValue());
    MOCKER(CollectTopology).expects(once()).will(ignoreReturnValue());
    MOCKER(&UbseNodeController::SetCurrentNodeId).stubs().will(ignoreReturnValue());
    MOCKER(&UbseNodeController::UpdateNodeInfo).stubs().will(returnValue(UBSE_OK));
    MOCKER(&UbseNodeController::UpdateDevDirConnectInfo).stubs().will(ignoreReturnValue());
    MOCKER(&UbseNodeController::UpdateNodeInfoLocalState)
        .expects(once())
        .with(eq(UbseNodeLocalState::UBSE_NODE_READY))
        .will(ignoreReturnValue());
    MOCKER(UbseTimerHandlerRegister).stubs().will(returnValue(UBSE_OK));
    MOCKER(UbseSubEvent).stubs().will(returnValue(UBSE_OK));
}
} // namespace

TEST_F(TestUbseNodeControllerAgent, StartExec_SkipsComUrmaWhenDisabled)
{
    UbseNodeControllerAgent agent{};
    ExpectStartReady(false);
    MOCKER_CPP(&UbseNodeComUrmaCollector::FillComUrmaInfo).expects(never()).will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseNodeComUrmaCollector::FillComUrmaInfoClos).expects(never()).will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseNodeComUrmaCollector::RefreshMtiComEid).expects(never()).will(returnValue(UBSE_OK));

    EXPECT_NO_THROW(agent.StartExec());
}

TEST_F(TestUbseNodeControllerAgent, StartExec_BreaksImmediatelyOnModuleLoadFailed)
{
    UbseNodeControllerAgent agent{};
    ExpectStartReady(true);
    MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
    MOCKER_CPP(&UbseNodeComUrmaCollector::FillComUrmaInfo)
        .expects(once())
        .will(returnValue(UBSE_ERROR_MODULE_LOAD_FAILED));
    MOCKER_CPP(&UbseNodeComUrmaCollector::RefreshMtiComEid).expects(never()).will(returnValue(UBSE_OK));
    MOCKER_CPP(ubse::context::WaitRetryOrStop).expects(never()).will(returnValue(false));

    const auto start = std::chrono::steady_clock::now();
    EXPECT_NO_THROW(agent.StartExec());
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
    EXPECT_LT(elapsed.count(), 500);
}

static void RunStartExecAndStop(bool clos, std::function<void(UbseNodeControllerAgent&)> stop)
{
    UbseNodeControllerAgent agent{};
    std::promise<void> enteredPromise;
    auto enteredFuture = enteredPromise.get_future();
    g_agentFillEnteredPromise = &enteredPromise;
    g_agentFillSignaled.store(false);

    MOCKER_CPP(ubse::nodeMgr::IsUrma).stubs().will(returnValue(true));
    MOCKER_CPP(ubse::config::UbseIsUrmaSupported).stubs().will(returnValue(false));
    MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(clos));
    if (clos) {
        MOCKER_CPP(&UbseNodeComUrmaCollector::FillComUrmaInfoClos).stubs().will(invoke(MockFillComUrmaSignalAndFail));
    } else {
        MOCKER_CPP(&UbseNodeComUrmaCollector::FillComUrmaInfo).stubs().will(invoke(MockFillComUrmaSignalAndFail));
    }
    MOCKER_CPP(&UbseNodeComUrmaCollector::RefreshMtiComEid).stubs().will(returnValue(UBSE_OK));
    MOCKER(CollectBaseInfo).expects(never()).will(ignoreReturnValue());
    MOCKER(CollectTopology).expects(never()).will(ignoreReturnValue());
    MOCKER(&UbseNodeController::UpdateNodeInfoLocalState).expects(never()).will(ignoreReturnValue());
    if (!clos) {
        MOCKER(UbseTimerHandlerUnregister).stubs().will(ignoreReturnValue());
        MOCKER(UbseUnSubEvent).stubs().will(returnValue(UBSE_OK));
    }

    std::thread worker([&agent]() { agent.StartExec(); });
    struct AgentStopGuard {
        UbseNodeControllerAgent& target;
        std::thread& t;
        std::function<void(UbseNodeControllerAgent&)>& notify;
        ~AgentStopGuard()
        {
            if (t.joinable()) {
                notify(target);
                t.join();
            }
        }
    } guard{agent, worker, stop};

    ASSERT_EQ(enteredFuture.wait_for(std::chrono::seconds(5)), std::future_status::ready);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));

    const auto stopBegin = std::chrono::steady_clock::now();
    stop(agent);
    worker.join();
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - stopBegin);
    EXPECT_LT(elapsed.count(), 500);
}

TEST_F(TestUbseNodeControllerAgent, StartExec_AgentStopWakesRetryPromptlyAndSkipsReady)
{
    RunStartExecAndStop(false, [](UbseNodeControllerAgent& agent) { agent.Stop(); });
}

TEST_F(TestUbseNodeControllerAgent, StartExec_GlobalStopWakesRetryPromptlyAndSkipsReady)
{
    RunStartExecAndStop(true, [](UbseNodeControllerAgent&) { RequestStopAndNotify(g_globalStop); });
}

TEST_F(TestUbseNodeControllerAgent, StartExec_PersistentComUrmaFailureRetriesBoundedAndReachesReady)
{
    UbseNodeControllerAgent agent{};
    ExpectStartReady(true);
    MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
    MOCKER_CPP(&UbseNodeComUrmaCollector::FillComUrmaInfoClos).expects(exactly(3)).will(returnValue(UBSE_ERROR));
    MOCKER_CPP(&UbseNodeComUrmaCollector::RefreshMtiComEid).expects(exactly(2)).will(returnValue(UBSE_OK));
    MOCKER_CPP(ubse::context::WaitRetryOrStop).expects(exactly(2)).will(returnValue(false));

    EXPECT_NO_THROW(agent.StartExec());
}

TEST_F(TestUbseNodeControllerAgent, StartExec_RefreshFailureRetriesBoundedAndReachesReady)
{
    {
        SCOPED_TRACE("bounded refresh failure retries");
        UbseNodeControllerAgent agent{};
        ExpectStartReady(true);
        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
        MOCKER_CPP(&UbseNodeComUrmaCollector::FillComUrmaInfoClos).expects(once()).will(returnValue(UBSE_ERROR));
        MOCKER_CPP(&UbseNodeComUrmaCollector::RefreshMtiComEid).expects(exactly(2)).will(returnValue(UBSE_ERROR));
        MOCKER_CPP(ubse::context::WaitRetryOrStop).expects(exactly(2)).will(returnValue(false));

        EXPECT_NO_THROW(agent.StartExec());
    }
    {
        SCOPED_TRACE("refresh module load failed exits retry loop immediately");
        UbseNodeControllerAgent agent{};
        ExpectStartReady(true);
        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
        MOCKER_CPP(&UbseNodeComUrmaCollector::FillComUrmaInfoClos).expects(once()).will(returnValue(UBSE_ERROR));
        MOCKER_CPP(&UbseNodeComUrmaCollector::RefreshMtiComEid)
            .expects(once())
            .will(returnValue(UBSE_ERROR_MODULE_LOAD_FAILED));
        MOCKER_CPP(ubse::context::WaitRetryOrStop).expects(once()).will(returnValue(false));

        EXPECT_NO_THROW(agent.StartExec());
    }
}

static void ExpectUrmaRefresh(bool clos)
{
    MOCKER_CPP(&UbseNodeComUrmaCollector::RefreshMtiComEid).expects(once()).will(returnValue(UBSE_OK));
    if (clos) {
        MOCKER_CPP(&UbseNodeComUrmaCollector::FillComUrmaInfoClos).expects(once()).will(returnValue(UBSE_OK));
    } else {
        MOCKER_CPP(&UbseNodeComUrmaCollector::FillComUrmaInfo).expects(once()).will(returnValue(UBSE_OK));
    }
}

TEST_F(TestUbseNodeControllerAgent, SetUrmaUvs_ClosRefreshesAndPreservesCacheOnFailure)
{
    // CLOS success path: RefreshMtiComEid -> FillComUrmaInfoClos -> SetComUrma
    {
        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
        ExpectUrmaRefresh(true);
        MOCKER_CPP(&UbseNodeComUrmaCollector::SetComUrma).expects(once()).will(returnValue(UBSE_OK));
        EXPECT_EQ(SetUrmaUvs(), UBSE_OK);
        GlobalMockObject::verify();
    }

    // CLOS failure paths: preserve previous comUrmaInfos cache and skip SetComUrma
    auto& collector = UbseNodeComUrmaCollector::GetInstance();
    const auto savedInfos = collector.comUrmaInfos;
    struct CacheRestoreGuard {
        UbseNodeComUrmaCollector& target;
        UbseNodeComUrmaCollector::ComUrmaInfoMap saved;
        ~CacheRestoreGuard()
        {
            target.comUrmaInfos = saved;
        }
    } restoreGuard{collector, savedInfos};

    collector.comUrmaInfos.clear();
    collector.comUrmaInfos["1"].urmaDevEid = "cached_clos_eid";
    collector.comUrmaInfos["1"].feList = {UbseUrmaUvsFe{"0", "e0", "p0", {{"port0", "peid0"}}}};

    auto& mtiInterface = adapter_plugins::mti::UbseMtiInterface::GetInstance();
    {
        SCOPED_TRACE("clos fill failure");
        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
        MOCKER_CPP_VIRTUAL(mtiInterface, &adapter_plugins::mti::UbseMtiInterface::RefreshMtiComEid)
            .expects(once())
            .will(returnValue(UBSE_OK));
        MOCKER_CPP_VIRTUAL(mtiInterface, &adapter_plugins::mti::UbseMtiInterface::GetLocalNodeInfo)
            .expects(once())
            .will(returnValue(UBSE_ERROR));
        MOCKER_CPP(&UbseNodeComUrmaCollector::SetComUrma).expects(never()).will(returnValue(UBSE_OK));

        EXPECT_EQ(SetUrmaUvs(), UBSE_ERROR);
        ASSERT_EQ(collector.comUrmaInfos.size(), 1U);
        EXPECT_EQ(collector.comUrmaInfos["1"].urmaDevEid, "cached_clos_eid");
        GlobalMockObject::verify();
    }
    {
        SCOPED_TRACE("clos refresh failure");
        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
        MOCKER_CPP_VIRTUAL(mtiInterface, &adapter_plugins::mti::UbseMtiInterface::RefreshMtiComEid)
            .expects(once())
            .will(returnValue(UBSE_ERROR_INVAL));
        MOCKER_CPP_VIRTUAL(mtiInterface, &adapter_plugins::mti::UbseMtiInterface::GetLocalNodeInfo)
            .expects(never())
            .will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseNodeComUrmaCollector::FillComUrmaInfoClos).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseNodeComUrmaCollector::SetComUrma).expects(never()).will(returnValue(UBSE_OK));

        EXPECT_EQ(SetUrmaUvs(), UBSE_ERROR_INVAL);
        ASSERT_EQ(collector.comUrmaInfos.size(), 1U);
        EXPECT_EQ(collector.comUrmaInfos["1"].urmaDevEid, "cached_clos_eid");
    }
}

TEST_F(TestUbseNodeControllerAgent, SetUrmaUvs_NonClosRefreshesOnlyWhenCacheEmpty)
{
    std::map<std::string, PhysicalLink> emptyLinks;

    // Non-CLOS with empty cache: refreshes MTI EID and fills cache before SetComUrma
    {
        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
        MOCKER_CPP(&UbseNodeComUrmaCollector::HasComUrmaInfo).expects(once()).will(returnValue(false));
        ExpectUrmaRefresh(false);
        MOCKER_CPP(&UbseNodeController::UbseGetDirConnectInfo).expects(once()).will(returnValue(emptyLinks));
        MOCKER_CPP(&UbseNodeComUrmaCollector::SetComUrma).expects(once()).will(returnValue(UBSE_OK));
        EXPECT_EQ(SetUrmaUvs(), UBSE_OK);
        GlobalMockObject::verify();
    }

    // Non-CLOS with populated cache: skips refresh and fill, proceeds directly to SetComUrma
    {
        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
        MOCKER_CPP(&UbseNodeComUrmaCollector::HasComUrmaInfo).expects(once()).will(returnValue(true));
        MOCKER_CPP(&UbseNodeComUrmaCollector::RefreshMtiComEid).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseNodeComUrmaCollector::FillComUrmaInfo).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseNodeController::UbseGetDirConnectInfo).expects(once()).will(returnValue(emptyLinks));
        MOCKER_CPP(&UbseNodeComUrmaCollector::SetComUrma).expects(once()).will(returnValue(UBSE_OK));
        EXPECT_EQ(SetUrmaUvs(), UBSE_OK);
    }
}

TEST_F(TestUbseNodeControllerAgent, SetUrmaUvs_NonClosRefreshFailureSkipsPush)
{
    std::map<std::string, PhysicalLink> emptyLinks;
    MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
    MOCKER_CPP(&UbseNodeComUrmaCollector::HasComUrmaInfo).expects(once()).will(returnValue(false));
    MOCKER_CPP(&UbseNodeComUrmaCollector::RefreshMtiComEid).expects(once()).will(returnValue(UBSE_ERROR_IO));
    MOCKER_CPP(&UbseNodeComUrmaCollector::FillComUrmaInfo).expects(never()).will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseNodeController::UbseGetDirConnectInfo).expects(never()).will(returnValue(emptyLinks));
    MOCKER_CPP(&UbseNodeComUrmaCollector::SetComUrma).expects(never()).will(returnValue(UBSE_OK));

    EXPECT_EQ(SetUrmaUvs(), UBSE_ERROR_IO);
}
} // namespace ubse::node_controller::ut
