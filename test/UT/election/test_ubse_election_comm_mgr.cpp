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

#include "test_ubse_election_comm_mgr.h"
#include <atomic>
#include <chrono>
#include <future>
#include <thread>
#include <unordered_map>
#include "ubse_conf_module.h"
#include "ubse_election_comm_mgr.h"
#include "ubse_election_node_mgr.h"
#include "ubse_election_utils.h"
#include "ubse_error.h"
#include "src/framework/node_mgr/ubse_node_static_info_mgr.h"
#include "ubse_election_comm_mgr.cpp"

namespace ubse::ut::election {
using namespace ubse::election;
using namespace ubse::context;
using namespace ubse::config;
using namespace ubse::election::utils;
std::string nodeId = "1";
std::string name = "UbseElection";
UbseElectionCommMgr commMgr(nodeId, name);

namespace ubse::nodeMgr {
bool operator==(const UbseNodeStaticInfo& lhs, const UbseNodeStaticInfo& rhs)
{
    return lhs.nodeId == rhs.nodeId;
}
} // namespace ubse::nodeMgr

std::vector<UbseNodeStaticInfo> MockGetAllNodes()
{
    std::vector<UbseNodeStaticInfo> allNodes = {UbseNodeStaticInfo{0, 0, "Node1", "192.168.0.1", "", {}},
                                                UbseNodeStaticInfo{0, 0, "Node2", "192.168.0.2", "", {}},
                                                UbseNodeStaticInfo{0, 0, "Node3", "192.168.0.3", "", {}}};
    return allNodes;
}

static std::atomic<std::promise<void>*> g_electionUvsEnteredPromise{nullptr};

UbseResult MockPushUvsSignalAndFail()
{
    if (auto* entered = g_electionUvsEnteredPromise.exchange(nullptr)) {
        entered->set_value();
    }
    return UBSE_ERROR;
}

void TestUbseElectionCommMgr::SetUp()
{
    g_globalStop.store(false);
    g_electionUvsEnteredPromise = nullptr;
    connectedIntraGroupNodes_ = {"1", "2", "3", "4"};
    commMgr.connectedIntraGroupNodes_ = connectedIntraGroupNodes_;
}

void TestUbseElectionCommMgr::TearDown()
{
    g_globalStop.store(false);
    g_electionUvsEnteredPromise = nullptr;
    Test::TearDown();
    GlobalMockObject::verify();
}

void TestUbseElectionCommMgr::MockEventModuleWithSubEventResults(UbseResult first, UbseResult second, UbseResult third)
{
    auto eventModule = std::make_shared<UbseEventModule>();
    MOCKER(&UbseContext::GetModule<UbseEventModule>).stubs().will(returnValue(eventModule));
    MOCKER(&UbseEventModule::UbseSubEvent)
        .stubs()
        .will(returnValue(first))
        .then(returnValue(second))
        .then(returnValue(third));
}

void TestUbseElectionCommMgr::MockAllSubEventsSuccess()
{
    MockEventModuleWithSubEventResults(UBSE_OK, UBSE_OK, UBSE_OK);
    MOCKER(&UbseElectionNodeMgr::ElectionSubNodeDiscoveryEvent).stubs().will(returnValue(UBSE_OK));
}

void TestUbseElectionCommMgr::MockGetMyselfNode(UbseResult result)
{
    MOCKER(&UbseElectionNodeMgr::GetMyselfNode).stubs().will(returnValue(result));
}

void TestUbseElectionCommMgr::MockUbseComModuleWithStartService(UbseResult startResult)
{
    auto ubseComModule = std::make_shared<UbseComModule>();
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(ubseComModule));
    MOCKER(&UbseComModule::StartComService).stubs().will(returnValue(startResult));
}

void TestUbseElectionCommMgr::MockLocalMasterNode(const Node& masterNode, UbseResult result)
{
    auto electionModule = std::make_shared<UbseElectionModule>();
    MOCKER(&UbseContext::GetModule<UbseElectionModule>).stubs().will(returnValue(electionModule));
    MOCKER(&UbseElectionModule::GetLocalMasterNode)
        .stubs()
        .with(mockcpp::outBound(masterNode))
        .will(returnValue(result));
}

TEST_F(TestUbseElectionCommMgr, ShouldReturnUBSE_OK_WhenNodeIsAlreadyConnected)
{
    std::string connectedNodeId = "2";
    MOCKER(&UbseElectionNodeMgr::GetNodeIdByIp)
        .stubs()
        .with(mockcpp::any(), mockcpp::outBound(connectedNodeId))
        .will(mockcpp::returnValue(UBSE_OK));
    uint32_t result = commMgr.Connect("192.168.0.2");
    EXPECT_EQ(result, UBSE_OK);
}

TEST_F(TestUbseElectionCommMgr, ShouldReturnUBSE_ERROR_WhenGetUbseComModuleFailed)
{
    uint32_t result = commMgr.Connect("6");
    EXPECT_EQ(result, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, ShouldReturnUBSE_OK_WhenConnectFailed)
{
    std::shared_ptr<UbseComModule> ubseComModule = std::make_shared<UbseComModule>();
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(ubseComModule));
    MOCKER(&UbseElectionNodeMgr::GetAllNode).stubs().will(returnValue(UBSE_OK));
    MOCKER(&UbseElectionNodeMgr::GetNodeInfoByID).stubs().will(returnValue(UBSE_OK));
    uint32_t result = commMgr.Connect("6");
    EXPECT_EQ(result, UBSE_OK);
}

TEST_F(TestUbseElectionCommMgr, ShouldReturnUBSE_OK_WhenConnectSuccess)
{
    std::shared_ptr<UbseComModule> ubseComModule = std::make_shared<UbseComModule>();
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(ubseComModule));
    MOCKER(&UbseElectionNodeMgr::GetAllNode).stubs().will(returnValue(UBSE_OK));
    MOCKER(&UbseElectionNodeMgr::GetNodeInfoByID).stubs().will(returnValue(UBSE_OK));
    MOCKER(&UbseComModule::ConnectWithOption).stubs().will(returnValue(UBSE_OK));
    uint32_t result = commMgr.Connect("6");
    EXPECT_EQ(result, UBSE_OK);
}

TEST_F(TestUbseElectionCommMgr, DisConnect_ShouldReturnUBSE_OK_WhenDstIdNotInConnectSuccessNodes)
{
    uint32_t result = commMgr.DisConnect("5");
    EXPECT_EQ(result, UBSE_OK);
}

TEST_F(TestUbseElectionCommMgr, DisConnect_ShouldReturnUBSE_ERROR_WhenGetUbseComModuleFailed)
{
    uint32_t result = commMgr.DisConnect("2");
    EXPECT_EQ(result, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, DisConnect_ShouldReturnUBSE_OK_WhenRemoveChannelFailed)
{
    std::shared_ptr<UbseComModule> ubseComModule = std::make_shared<UbseComModule>();
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(ubseComModule));
    MOCKER(&UbseElectionNodeMgr::GetAllNode).stubs().will(returnValue(UBSE_OK));
    uint32_t result = commMgr.DisConnect("2");
    EXPECT_EQ(result, UBSE_OK);
}

TEST_F(TestUbseElectionCommMgr, DisConnect_ShouldReturnUBSE_OK_WhenRemoveChannelSuccess)
{
    std::shared_ptr<UbseComModule> ubseComModule = std::make_shared<UbseComModule>();
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(ubseComModule));
    MOCKER(&UbseElectionNodeMgr::GetAllNode).stubs().will(returnValue(UBSE_OK));
    MOCKER(&UbseComModule::RemoveChannel).stubs().will(returnValue(UBSE_OK));
    uint32_t result = commMgr.DisConnect("2");
    EXPECT_EQ(result, UBSE_OK);
}

TEST_F(TestUbseElectionCommMgr, SendElectionPkt_ShouldReturnUbse_ERROR_WhenUbseComModuleIsNull)
{
    UbseContext::GetInstance().GetModule<UbseComModule>() = nullptr;
    uint32_t result = commMgr.SendElectionPkt("2", pkt, replyPkt);
    EXPECT_EQ(result, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, SendElectionPkt_ShouldReturnUbse_ERROR_WhenRpcSendFailed)
{
    std::shared_ptr<UbseComModule> ubseComModule = std::make_shared<UbseComModule>();
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(ubseComModule));
    uint32_t result = commMgr.SendElectionPkt("2", pkt, replyPkt);
    EXPECT_EQ(result, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, getConnectedNodes)
{
    EXPECT_EQ(commMgr.GetConnectedNodes(), connectedIntraGroupNodes_);
}

TEST_F(TestUbseElectionCommMgr, GetAllNodeFailed_ShouldReturnError_WhenGetAllNodeFailed)
{
    std::string eventId = "testEventId";
    std::string eventMessage = "testEventMessage";
    UbseResult result = commMgr.ElectionResponseHandler(eventId, eventMessage);
    EXPECT_EQ(result, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, StartEventNodeSuccess)
{
    GTEST_SKIP();
    MockAllSubEventsSuccess();
    UbseResult ret = commMgr.Start();
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseElectionCommMgr, StartEventNodeFailed_WhenSubEventFail)
{
    MOCKER(PushAndActiveStaticInfoToUvs).stubs().will(returnValue(UBSE_OK));
    MockEventModuleWithSubEventResults(UBSE_ERROR);
    UbseResult ret = commMgr.Start();
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, StartEventNodeFail)
{
    MOCKER(PushAndActiveStaticInfoToUvs).stubs().will(returnValue(UBSE_OK));
    UbseResult ret = commMgr.Start();
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, ElectionSubEvent_ShouldReturnError_WhenEventModuleIsNull)
{
    UbseContext::GetInstance().GetModule<UbseEventModule>() = nullptr;
    UbseResult ret = commMgr.ElectionSubEvent();
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, ElectionSubEvent_ShouldReturnError_WhenFirstSubEventFail)
{
    MockEventModuleWithSubEventResults(UBSE_ERROR);
    UbseResult ret = commMgr.ElectionSubEvent();
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, ElectionSubEvent_ShouldReturnError_WhenSecondSubEventFail)
{
    MockEventModuleWithSubEventResults(UBSE_OK, UBSE_ERROR);
    UbseResult ret = commMgr.ElectionSubEvent();
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, ElectionSubEvent_ShouldReturnError_WhenThirdSubEventFail)
{
    MockEventModuleWithSubEventResults(UBSE_OK, UBSE_OK, UBSE_ERROR);
    UbseResult ret = commMgr.ElectionSubEvent();
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, ElectionSubEvent_ShouldReturnOk_WhenAllSubEventSuccess)
{
    MockAllSubEventsSuccess();
    UbseResult ret = commMgr.ElectionSubEvent();
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseElectionCommMgr, Start_ShouldReturnError_WhenGetMyselfNodeFail)
{
    MOCKER(PushAndActiveStaticInfoToUvs).stubs().will(returnValue(UBSE_OK));
    MockAllSubEventsSuccess();
    MockGetMyselfNode(UBSE_ERROR);
    UbseResult ret = commMgr.Start();
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, Start_ShouldReturnErrorModuleLoadFailed_WhenUbseComModuleIsNull)
{
    MOCKER(PushAndActiveStaticInfoToUvs).stubs().will(returnValue(UBSE_OK));
    MockAllSubEventsSuccess();
    MockGetMyselfNode(UBSE_OK);
    UbseContext::GetInstance().GetModule<UbseComModule>() = nullptr;
    UbseResult ret = commMgr.Start();
    EXPECT_EQ(ret, UBSE_ERROR_MODULE_LOAD_FAILED);
}

TEST_F(TestUbseElectionCommMgr, Start_ShouldReturnError_WhenStartComServiceFail)
{
    MOCKER(PushAndActiveStaticInfoToUvs).stubs().will(returnValue(UBSE_OK));
    MockAllSubEventsSuccess();
    MockGetMyselfNode(UBSE_OK);
    MockUbseComModuleWithStartService(UBSE_ERROR);
    UbseResult ret = commMgr.Start();
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, HaVerifyMsgCb_ShouldReturnTrue_WhenGetCurrentNodeInfoFail)
{
    UbseComMessageCtx msgCtx;
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(true, HaVerifyMsgCb(msgCtx));
}

TEST_F(TestUbseElectionCommMgr, HaVerifyMsgCb_ShouldReturnTrue_WhenRoleIsNotAgentOrStandby)
{
    UbseComMessageCtx msgCtx;
    UbseRoleInfo currentNode{"Node1", "master"};
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(mockcpp::outBound(currentNode)).will(returnValue(UBSE_OK));
    EXPECT_EQ(true, HaVerifyMsgCb(msgCtx));
}

TEST_F(TestUbseElectionCommMgr, HaVerifyMsgCb_ShouldReturnTrue_WhenElectionModuleNull)
{
    UbseComMessageCtx msgCtx;
    UbseRoleInfo currentNode{"Node1", "agent"};
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(mockcpp::outBound(currentNode)).will(returnValue(UBSE_OK));
    std::shared_ptr<UbseElectionModule> nullModule = nullptr;
    MOCKER(&UbseContext::GetModule<UbseElectionModule>).stubs().will(returnValue(nullModule));
    EXPECT_EQ(true, HaVerifyMsgCb(msgCtx));
}

TEST_F(TestUbseElectionCommMgr, HaVerifyMsgCb_ShouldReturnTrue_WhenGetLocalMasterNodeFail)
{
    UbseComMessageCtx msgCtx;
    UbseRoleInfo currentNode{"Node1", "agent"};
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(mockcpp::outBound(currentNode)).will(returnValue(UBSE_OK));
    Node masterNode{"MasterNode", "192.168.0.1", 10004};
    MockLocalMasterNode(masterNode, UBSE_ERROR);
    EXPECT_EQ(true, HaVerifyMsgCb(msgCtx));
}

TEST_F(TestUbseElectionCommMgr, HaVerifyMsgCb_ShouldReturnFalse_WhenEngineNotFound)
{
    UbseComMessageCtx msgCtx;
    msgCtx.SetEngineName("NotExistEngine");
    msgCtx.SetChannelId(1);
    UbseRoleInfo currentNode{"Node1", "agent"};
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(mockcpp::outBound(currentNode)).will(returnValue(UBSE_OK));
    Node masterNode{"MasterNode", "192.168.0.1", 10004};
    MockLocalMasterNode(masterNode, UBSE_OK);
    EXPECT_EQ(false, HaVerifyMsgCb(msgCtx));
}

TEST_F(TestUbseElectionCommMgr, HaVerifyMsgCb_ShouldReturnFalse_WhenGetChannelFail)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify;
    UbseComLinkManager linkManager;
    UbseComEngine engine(info, nullptr, linkStateNotify, linkManager);
    UbseComMessageCtx msgCtx;
    msgCtx.SetEngineName("UbseMasterRpcServer");
    msgCtx.SetChannelId(1);
    UbseRoleInfo currentNode{"Node1", "agent"};
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(mockcpp::outBound(currentNode)).will(returnValue(UBSE_OK));
    Node masterNode{"MasterNode", "192.168.0.1", 10004};
    MockLocalMasterNode(masterNode, UBSE_OK);
    MOCKER(&UbseComEngineManager::GetEngine).stubs().will(returnValue(&engine));
    MOCKER(&UbseComEngine::GetChannelById).stubs().will(returnValue(UBSE_COM_ERROR_CHANNEL_NOT_FOUND));
    EXPECT_EQ(false, HaVerifyMsgCb(msgCtx));
}

TEST_F(TestUbseElectionCommMgr, HaVerifyMsgCb_ShouldReturnFalse_WhenRemoteNodeIsNotMaster)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify;
    UbseComLinkManager linkManager;
    UbseComEngine engine(info, nullptr, linkStateNotify, linkManager);
    UbseComMessageCtx msgCtx;
    msgCtx.SetEngineName("UbseMasterRpcServer");
    msgCtx.SetChannelId(1);
    UbseRoleInfo currentNode{"Node1", "agent"};
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(mockcpp::outBound(currentNode)).will(returnValue(UBSE_OK));
    Node masterNode{"MasterNode", "192.168.0.1", 10004};
    MockLocalMasterNode(masterNode, UBSE_OK);
    UbseComChannelConnectInfo connectInfo(false, "127.0.0.1", 0, "OtherNode", "MockNode");
    UbseComChannelInfo channelInfo(true, UbseChannelType::NORMAL, "UbseMasterRpcServer", nullptr, connectInfo);
    MOCKER(&UbseComEngineManager::GetEngine).stubs().will(returnValue(&engine));
    MOCKER(&UbseComEngine::GetChannelById)
        .stubs()
        .with(mockcpp::any(), mockcpp::outBound(channelInfo))
        .will(returnValue(UBSE_OK));
    EXPECT_EQ(false, HaVerifyMsgCb(msgCtx));
}

TEST_F(TestUbseElectionCommMgr, HaVerifyMsgCb_ShouldReturnTrue_WhenRemoteNodeIsMaster)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify;
    UbseComLinkManager linkManager;
    UbseComEngine engine(info, nullptr, linkStateNotify, linkManager);
    UbseComMessageCtx msgCtx;
    msgCtx.SetEngineName("UbseMasterRpcServer");
    msgCtx.SetChannelId(1);
    UbseRoleInfo currentNode{"Node1", "standby"};
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(mockcpp::outBound(currentNode)).will(returnValue(UBSE_OK));
    Node masterNode{"MasterNode", "192.168.0.1", 10004};
    MockLocalMasterNode(masterNode, UBSE_OK);
    UbseComChannelConnectInfo connectInfo(false, "127.0.0.1", 0, "MasterNode", "MockNode");
    UbseComChannelInfo channelInfo(true, UbseChannelType::NORMAL, "UbseMasterRpcServer", nullptr, connectInfo);
    MOCKER(&UbseComEngineManager::GetEngine).stubs().will(returnValue(&engine));
    MOCKER(&UbseComEngine::GetChannelById)
        .stubs()
        .with(mockcpp::any(), mockcpp::outBound(channelInfo))
        .will(returnValue(UBSE_OK));
    EXPECT_EQ(true, HaVerifyMsgCb(msgCtx));
}

TEST_F(TestUbseElectionCommMgr, ElectionFaultHandler_ShouldReturnError_WhenParseFaultEventMsgFailed)
{
    std::string eventId = "testEventId";
    std::string eventMessage = "invalidMessageWithoutUnderscore";
    UbseResult result = commMgr.ElectionFaultHandler(eventId, eventMessage);
    EXPECT_EQ(result, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, ElectionFaultHandler_ShouldReturnOk_WhenFaultTypeNot1007)
{
    std::string eventId = "testEventId";
    std::string eventMessage = "node1_1008";
    UbseResult result = commMgr.ElectionFaultHandler(eventId, eventMessage);
    EXPECT_EQ(result, UBSE_OK);
}

TEST_F(TestUbseElectionCommMgr, ElectionFaultHandler_ShouldReturnError_WhenDisConnectFailed)
{
    std::string eventId = "testEventId";
    std::string eventMessage = "2_1007";
    UbseContext::GetInstance().GetModule<UbseComModule>() = nullptr;
    UbseResult result = commMgr.ElectionFaultHandler(eventId, eventMessage);
    EXPECT_EQ(result, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, ElectionFaultHandler_ShouldReturnOk_WhenDisConnectSuccess)
{
    std::string eventId = "testEventId";
    std::string eventMessage = "2_1007";
    std::shared_ptr<UbseComModule> ubseComModule = std::make_shared<UbseComModule>();
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(ubseComModule));
    MOCKER(&UbseElectionNodeMgr::GetAllNode).stubs().will(returnValue(UBSE_OK));
    MOCKER(&UbseComModule::RemoveChannel).stubs().will(returnValue(UBSE_OK));
    UbseResult result = commMgr.ElectionFaultHandler(eventId, eventMessage);
    EXPECT_EQ(result, UBSE_OK);
}

TEST_F(TestUbseElectionCommMgr, ElectionTopoChangeHandler_ShouldReturnOk)
{
    std::string eventId = "testEventId";
    std::string eventMessage = "topoChangeMessage";
    MOCKER(&UbseElectionNodeMgr::ParseAllNodesVector).stubs();
    UbseResult result = commMgr.ElectionTopoChangeHandler(eventId, eventMessage);
    EXPECT_EQ(result, UBSE_OK);
}

TEST_F(TestUbseElectionCommMgr, NewChannelCB_ShouldReturnError_WhenGetNodeIpMapFailed)
{
    std::string remoteIp = "192.168.0.1";
    std::string remoteNodeId = "node1";
    MOCKER(&UbseElectionNodeMgr::GetNodeIpMap).stubs().will(returnValue(UBSE_ERROR));
    UbseResult result = commMgr.NewChannelCB(remoteIp, remoteNodeId);
    EXPECT_EQ(result, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, NewChannelCB_ShouldReturnError_WhenRemoteIpNotFound)
{
    std::string remoteIp = "192.168.0.99";
    std::string remoteNodeId = "node99";
    std::unordered_map<std::string, UBSE_ID_TYPE> nodeIpMap = {{"192.168.0.1", "node1"}, {"192.168.0.2", "node2"}};
    MOCKER(&UbseElectionNodeMgr::GetNodeIpMap)
        .stubs()
        .with(mockcpp::outBound(nodeIpMap))
        .will(mockcpp::returnValue(UBSE_OK));
    UbseResult result = commMgr.NewChannelCB(remoteIp, remoteNodeId);
    EXPECT_EQ(result, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, NewChannelCB_ShouldReturnOk_WhenRemoteIpFound)
{
    std::string remoteIp = "192.168.0.1";
    std::string remoteNodeId = "node1";
    std::unordered_map<std::string, UBSE_ID_TYPE> nodeIpMap = {{"192.168.0.1", "node1"}, {"192.168.0.2", "node2"}};
    MOCKER(&UbseElectionNodeMgr::GetNodeIpMap)
        .stubs()
        .with(mockcpp::outBound(nodeIpMap))
        .will(mockcpp::returnValue(UBSE_OK));
    MOCKER(&UbseElectionNodeMgr::UpdateNodeIdWithConnect).stubs().will(returnValue(UBSE_OK));
    UbseResult result = commMgr.NewChannelCB(remoteIp, remoteNodeId);
    EXPECT_EQ(result, UBSE_OK);
}

TEST_F(TestUbseElectionCommMgr, PushAndActiveStaticInfoToUvs)
{
    MOCKER(GetCurPhysicalLinkInfo).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
    EXPECT_EQ(UBSE_ERROR, PushAndActiveStaticInfoToUvs());
    EXPECT_EQ(UBSE_ERROR_NULLPTR, PushAndActiveStaticInfoToUvs());

    UbseNodeStaticInfo info1{};
    info1.nodeId = "1";
    info1.groupId = 1;
    info1.bonding0Eid = "4245:4944:0000:0000:0000:0000:0100:0001";
    UbseMtiEidGroup eidInfo{};
    eidInfo.entityId = "12";
    eidInfo.primaryEid = "4244:4944:0000:0000:0000:0000:0100:0001";
    eidInfo.portEids["10"] = "4344:4944:0000:0000:0000:0000:0100:0001";
    info1.feEidList["11"] = eidInfo;
    UbseNodeStaticInfoMgr::GetInstance().SetNodes({info1});

    MOCKER(UbsePushTopoAndBondingToUvs).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
    EXPECT_EQ(UBSE_ERROR, PushAndActiveStaticInfoToUvs());

    MOCKER(UbseActiveBonding).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
    EXPECT_EQ(UBSE_ERROR, PushAndActiveStaticInfoToUvs());
    EXPECT_EQ(UBSE_OK, PushAndActiveStaticInfoToUvs());
}

TEST_F(TestUbseElectionCommMgr, GenerateUrmaUvsNodeInfo)
{
    UbseNodeStaticInfo info1{};
    info1.nodeId = "1";
    info1.groupId = 1;
    info1.bonding0Eid = "4245:4944:0000:0000:0000:0000:0100:0001";
    UbseMtiEidGroup eidInfo{};
    eidInfo.entityId = "12";
    eidInfo.primaryEid = "4244:4944:0000:0000:0000:0000:0100:0001";
    eidInfo.portEids["10"] = "4344:4944:0000:0000:0000:0000:0100:0001";
    info1.feEidList["11"] = eidInfo;
    UbseNodeStaticInfoMgr::GetInstance().SetNodes({info1});

    std::vector<UbseUrmaUvsNodeInfo> nodes = GenerateUrmaUvsNodeInfo();

    EXPECT_EQ(1, nodes.size());
    EXPECT_EQ("1", nodes[0].nodeId);
    EXPECT_EQ("4245:4944:0000:0000:0000:0000:0100:0001", nodes[0].devList[0].urmaDevEid);
    EXPECT_EQ("11", nodes[0].devList[0].feList[0].ubpuId);
    EXPECT_EQ("12", nodes[0].devList[0].feList[0].entityId);
    EXPECT_EQ("4244:4944:0000:0000:0000:0000:0100:0001", nodes[0].devList[0].feList[0].primaryEid);
    EXPECT_EQ("4344:4944:0000:0000:0000:0000:0100:0001", nodes[0].devList[0].feList[0].portEid["10"]);
}

TEST_F(TestUbseElectionCommMgr, NodeLinkState_ShouldReturnOk_WhenNodeLinkStateOne)
{
    std::string eventId = "testEventId";
    std::string eventMessage = "nodeId:Node1,ubseLinkState:1,timeStamp:2728907847,changeChType:Heartbeat;"
                               "nodeId:Node2,ubseLinkState:1,timeStamp:2728907848,changeChType:Normal;";
    UbseNodeStaticInfo info1{};
    info1.nodeId = "1";
    info1.groupId = 1;
    info1.bonding0Eid = "4245:4944:0000:0000:0000:0000:0100:0001";
    UbseMtiEidGroup eidInfo{};
    eidInfo.entityId = "12";
    eidInfo.primaryEid = "4244:4944:0000:0000:0000:0000:0100:0001";
    eidInfo.portEids["10"] = "4344:4944:0000:0000:0000:0000:0100:0001";
    info1.feEidList["11"] = eidInfo;
    UbseNodeStaticInfoMgr::GetInstance().SetNodes({info1});
    UbseResult result = commMgr.ElectionResponseHandler(eventId, eventMessage);
    EXPECT_EQ(result, UBSE_OK);
}

TEST_F(TestUbseElectionCommMgr, ConnectMasterNode_ShouldReturnOk_WhenAlreadyConnected)
{
    commMgr.connectedInterMgmtMasters_["group2"] = "2";
    MOCKER(&UbseElectionNodeMgr::GetGroupIdByNodeId)
        .stubs()
        .with(any(), outBound(std::string("group2")))
        .will(returnValue(UBSE_OK));
    uint32_t result = commMgr.ConnectMasterNode("2", "192.168.0.2");
    EXPECT_EQ(result, UBSE_OK);
}

TEST_F(TestUbseElectionCommMgr, ConnectMasterNode_ShouldReturnError_WhenUbseComModuleNull)
{
    commMgr.connectedInterMgmtMasters_.clear();
    MOCKER(&UbseElectionNodeMgr::GetGroupIdByNodeId)
        .stubs()
        .with(any(), outBound(std::string("group2")))
        .will(returnValue(UBSE_OK));
    uint32_t result = commMgr.ConnectMasterNode("5", "192.168.0.5");
    EXPECT_EQ(result, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, ConnectMasterNode_ShouldReturnError_WhenConnectWithOptionFail)
{
    commMgr.connectedInterMgmtMasters_.clear();
    MOCKER(&UbseElectionNodeMgr::GetGroupIdByNodeId)
        .stubs()
        .with(any(), outBound(std::string("group2")))
        .will(returnValue(UBSE_OK));
    std::shared_ptr<UbseComModule> ubseComModule = std::make_shared<UbseComModule>();
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(ubseComModule));
    MOCKER(&UbseComModule::ConnectWithOption).stubs().will(returnValue(UBSE_ERROR));
    uint32_t result = commMgr.ConnectMasterNode("5", "192.168.0.5");
    EXPECT_EQ(result, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, ConnectMasterNode_ShouldReturnOk_WhenConnectWithOptionSuccess)
{
    commMgr.connectedInterMgmtMasters_.clear();
    MOCKER(&UbseElectionNodeMgr::GetGroupIdByNodeId)
        .stubs()
        .with(any(), outBound(std::string("group2")))
        .will(returnValue(UBSE_OK));
    std::shared_ptr<UbseComModule> ubseComModule = std::make_shared<UbseComModule>();
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(ubseComModule));
    MOCKER(&UbseComModule::ConnectWithOption).stubs().will(returnValue(UBSE_OK));
    uint32_t result = commMgr.ConnectMasterNode("5", "192.168.0.5");
    EXPECT_EQ(result, UBSE_OK);
}

TEST_F(TestUbseElectionCommMgr, ConnectForGroupMaster_ShouldReturnOk_WhenAlreadyConnected)
{
    commMgr.interMgmtGrpLinkMap_["group1"] = "2";
    MOCKER(&UbseElectionNodeMgr::GetGroupIdByNodeId)
        .stubs()
        .with(any(), outBound(std::string("group1")))
        .will(returnValue(UBSE_OK));
    uint32_t result = commMgr.ConnectForGroupMaster("2", "192.168.0.2");
    EXPECT_EQ(result, UBSE_OK);
}

TEST_F(TestUbseElectionCommMgr, ConnectForGroupMaster_ShouldReturnError_WhenUbseComModuleNull)
{
    commMgr.interMgmtGrpLinkMap_.clear();
    uint32_t result = commMgr.ConnectForGroupMaster("5", "192.168.0.5");
    EXPECT_EQ(result, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, ConnectForGroupMaster_ShouldReturnError_WhenConnectWithOptionFail)
{
    commMgr.interMgmtGrpLinkMap_.clear();
    std::shared_ptr<UbseComModule> ubseComModule = std::make_shared<UbseComModule>();
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(ubseComModule));
    MOCKER(&UbseComModule::ConnectWithOption).stubs().will(returnValue(UBSE_ERROR));
    uint32_t result = commMgr.ConnectForGroupMaster("5", "192.168.0.5");
    EXPECT_EQ(result, UBSE_ERROR);
}

TEST_F(TestUbseElectionCommMgr, ConnectForGroupMaster_ShouldReturnOk_WhenConnectWithOptionSuccess)
{
    commMgr.interMgmtGrpLinkMap_.clear();
    std::shared_ptr<UbseComModule> ubseComModule = std::make_shared<UbseComModule>();
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(ubseComModule));
    MOCKER(&UbseComModule::ConnectWithOption).stubs().will(returnValue(UBSE_OK));
    MOCKER(&UbseElectionNodeMgr::GetGroupIdByNodeId).stubs().will(returnValue(UBSE_OK));
    uint32_t result = commMgr.ConnectForGroupMaster("5", "192.168.0.5");
    EXPECT_EQ(result, UBSE_OK);
}

TEST_F(TestUbseElectionCommMgr, Start_WakesPromptlyOnGlobalStopDuringUvsRetry)
{
    std::promise<void> enteredPromise;
    auto enteredFuture = enteredPromise.get_future();
    g_electionUvsEnteredPromise = &enteredPromise;

    MOCKER_CPP(::ubse::nodeMgr::IsUrma).stubs().will(returnValue(true));
    MOCKER(PushAndActiveStaticInfoToUvs).stubs().will(invoke(MockPushUvsSignalAndFail));
    MOCKER(&UbseElectionCommMgr::ElectionSubEvent).expects(never()).will(returnValue(UBSE_OK));

    UbseResult ret = UBSE_OK;
    std::thread worker([&ret]() { ret = commMgr.Start(); });
    const auto entered = enteredFuture.wait_for(std::chrono::seconds(5));
    if (entered != std::future_status::ready) {
        RequestStopAndNotify(g_globalStop);
        worker.join();
    }
    ASSERT_EQ(entered, std::future_status::ready);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));

    const auto stopBegin = std::chrono::steady_clock::now();
    RequestStopAndNotify(g_globalStop);
    worker.join();
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - stopBegin);

    EXPECT_EQ(ret, UBSE_ERROR);
    EXPECT_LT(elapsed.count(), 500);
}

TEST_F(TestUbseElectionCommMgr, Start_ExitsImmediatelyWhenGlobalStopAlreadySet)
{
    RequestStopAndNotify(g_globalStop);
    MOCKER_CPP(::ubse::nodeMgr::IsUrma).stubs().will(returnValue(true));
    MOCKER(PushAndActiveStaticInfoToUvs).expects(never()).will(returnValue(UBSE_OK));
    MOCKER(&UbseElectionCommMgr::ElectionSubEvent).expects(never()).will(returnValue(UBSE_OK));

    EXPECT_EQ(commMgr.Start(), UBSE_ERROR);
}
} // namespace ubse::ut::election