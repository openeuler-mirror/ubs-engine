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

#include "test_ubse_com_engine.h"
#include <sys/stat.h>
#include <fstream>
#include "ubse_com_cert_peer_identity.h"
#include "ubse_com_def.h"
#include "ubse_conf.h"
#include "ubse_election.h"
#include "ubse_security_module.h"
#include "../test_ubse_com_mock.h"
#include "adapter_plugins/mti/ubse_topology_interface.h"
#include "crc/ubse_crc.h"

namespace ubse::com {
const std::string GetCurRoleStr();
void VarifyFailReply(UbseComMessageCtx& message);
} // namespace ubse::com

namespace ubse::ut::com {
using namespace ubse::com;
using namespace ubse::config;
using namespace ubse::mti;
using namespace ubse::election;

const uint16_t MODULES_SIZE = 1000; // 最大模块数
const uint16_t CONNECT_FAIL_CODE = 519;
const uint16_t ENGINE_START_CODE = 101;
const uint16_t ENGINE_CREATE_CODE = 500;
const uint16_t MOCK_PORT = 1590;

void TestUbseComEngine::SetUp()
{
    Test::SetUp();
    cert::Reset();
    // 提权入口打桩，避免用例依赖运行环境的 capability 授予情况
    MOCKER(&ubse::security::UbseSecurityModule::ModifyEffectiveCapabilities).stubs().will(returnValue(UBSE_OK));
    std::string engineName = "MockTcpServer";
    ubs_hcom_service_options options{};
    (void)ubs_hcom_service_create(UbseProtocolToHcomProtocol(UbseProtocol::TCP), engineName.c_str(), options,
                                  &mockService);
}

void TestUbseComEngine::TearDown()
{
    (void)ubs_hcom_service_destroy(mockService, "MockTcpServer");
    mockService = 0;
    cert::Reset();
    Test::TearDown();
    GlobalMockObject::verify();
}

void MockNotify(const UbseComEngineInfo&, const std::string&, ubs_hcom_channel ch, UbseLinkState)
{
    (void)ch;
    return;
}

TEST_F(TestUbseComEngine, TestGetEngineInfo)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify;
    UbseComLinkManager linkManager;
    info.SetName("ManBo");
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    EXPECT_EQ("ManBo", mockengine.GetEngineInfo().GetName());
}

TEST_F(TestUbseComEngine, TestRegUbseComMsgHandler)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    UbseComMsgHandler handle;
    handle.moduleCode = 1;
    handle.opCode = 1;
    EXPECT_EQ(UBSE_OK, mockengine.RegUbseComMsgHandler(handle));
    UbseComMsgHandler wrongHandle;
    handle.moduleCode = MODULES_SIZE + 1;
    handle.opCode = 1;
    EXPECT_EQ(UBSE_COM_ERROR_MESSAGE_INVALID_OP_CODE, mockengine.RegUbseComMsgHandler(handle));
}

TEST_F(TestUbseComEngine, TestGetRemoteNodeId)
{
    g_mockCallAnswer = "2";
    UbseComChannelConnectInfo ubseComChannelConnectInfo(false, "10.0.0.1", 8000, "2", "1");
    ubs_hcom_channel channelPtr = TEST_CHANNEL_HANDLE;
    UbseComEngineInfo ubseComEngineInfo;
    UbseComLinkManager linkManager;
    UbseComLinkStateNotify linkStateNotify = [](const UbseComEngineInfo& engineInfo, const std::string& str,
                                                ubs_hcom_channel ch, UbseLinkState state) {
    };
    UbseComEngine engine(ubseComEngineInfo, 0, linkStateNotify, linkManager);
    std::string engineName = "engine";
    std::string remoteNodeId;
    cert::RecordPeerCertNodeId(cert::BuildPeerAddress("10.0.0.1", 8000), "2");
    EXPECT_EQ(UBSE_OK, engine.GetRemoteNodeId(ubseComChannelConnectInfo, UbseChannelType::NORMAL, channelPtr,
                                              engineName, remoteNodeId));
    EXPECT_EQ("2", remoteNodeId);
}

TEST_F(TestUbseComEngine, TestCreateChannel)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    UbseComChannelConnectInfo chInfo;
    UbseChannelType chType;
    std::string remoteNodeId;
    MOCKER(&UbseComEngine::DoConnect).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(UBSE_ERROR_NULLPTR, mockengine.CreateChannel(chInfo, chType, remoteNodeId));
}

TEST_F(TestUbseComEngine, TestCreateChannelSuccess)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    UbseComChannelConnectInfo chInfo;
    UbseChannelType chType;
    ubs_hcom_channel channelPtr = TEST_CHANNEL_HANDLE;
    std::string remoteNodeId;
    MOCKER(&UbseComEngine::DoConnect).stubs().with(_, _, outBound(channelPtr)).will(returnValue(UBSE_OK));
    MOCKER(&UbseComEngine::GetRemoteNodeId).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(UBSE_OK, mockengine.CreateChannel(chInfo, chType, remoteNodeId));
    MOCKER(&UbseComEngine::AddConnectingNode).stubs().will(returnValue(true));
    EXPECT_EQ(UBSE_OK, mockengine.CreateChannel(chInfo, chType, remoteNodeId));
}

TEST_F(TestUbseComEngine, TestCreateChannelDoConnectFail)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    UbseComChannelConnectInfo chInfo;
    UbseChannelType chType;
    ubs_hcom_channel channelPtr = TEST_CHANNEL_HANDLE;
    std::string remoteNodeId;
    MOCKER(&UbseComEngine::DoConnect).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(UBSE_ERROR, mockengine.CreateChannel(chInfo, chType, remoteNodeId));
}

TEST_F(TestUbseComEngine, TestGetChannelByRemoteNodeId)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    std::string nodeId = "MockNode";
    UbseChannelType chType = UbseChannelType::NORMAL;
    UbseComChannelInfo channelInfo;
    EXPECT_EQ(UBSE_COM_ERROR_CHANNEL_NOT_FOUND, mockengine.GetChannelByRemoteNodeId(nodeId, chType, channelInfo));

    std::map<UbseChannelType, UbseComChannelInfo> channelMap;
    mockengine.linkManager_.nodeChannelMap_.insert(
        std::pair<std::string, std::map<UbseChannelType, UbseComChannelInfo>>(nodeId, channelMap));
    EXPECT_EQ(UBSE_COM_ERROR_CHANNEL_NOT_FOUND, mockengine.GetChannelByRemoteNodeId(nodeId, chType, channelInfo));

    UbseComChannelInfo ubseComChannelInfo;
    channelMap.insert(std::pair<UbseChannelType, UbseComChannelInfo>(UbseChannelType::NORMAL, ubseComChannelInfo));
    mockengine.linkManager_.nodeChannelMap_[nodeId] = channelMap;
    EXPECT_EQ(UBSE_OK, mockengine.GetChannelByRemoteNodeId(nodeId, chType, channelInfo));
}

TEST_F(TestUbseComEngine, TestGetNodeIdByIp)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    std::string ip = "127.0.0.1";
    EXPECT_EQ("", mockengine.GetNodeIdByIp(ip));

    ubs_hcom_channel channelPtr = TEST_CHANNEL_HANDLE;
    UbseComChannelConnectInfo connectInfo(false, ip, 0, "MockNode", "MockNode");
    UbseComChannelInfo channelInfo(true, UbseChannelType::NORMAL, "ManBo", channelPtr, connectInfo);
    mockengine.linkManager_.InsertChannel(channelInfo);
    EXPECT_EQ("MockNode", mockengine.GetNodeIdByIp(ip));
}

/*
 * 用例描述：
 * VerifyMsg验证消息来源
 * 测试步骤：
 * 1.角色为master，返回true
 * 2.角色为agent，GetMasterInfo失败返回true
 * 3.角色为agent，GetChannelById失败返回false
 * 4.角色为agent，remoteNodeId不等于masterNodeId返回false
 * 5.角色为agent，remoteNodeId等于masterNodeId返回true
 * 预期结果：
 * 1.返回true
 * 2.返回true
 * 3.返回false
 * 4.返回false
 * 5.返回true
 */
TEST_F(TestUbseComEngine, TestVerifyMsg)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    uint8_t* req = new uint8_t;
    UbseComMessagePtr innerMsg = req;
    UbseComMessageCtx msgCtx(innerMsg, "curNode", "destNode", UbseChannelType::NORMAL);

    std::string masterRole = "master";
    MOCKER(GetCurRoleStr).stubs().will(returnValue(masterRole));
    EXPECT_EQ(true, mockengine.VerifyMsg(msgCtx));
    GlobalMockObject::verify();

    std::string agentRole = "agent";
    MOCKER(GetCurRoleStr).stubs().will(returnValue(agentRole));
    MOCKER_CPP(ubse::election::UbseGetMasterInfo).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(false, mockengine.VerifyMsg(msgCtx));
    GlobalMockObject::verify();

    ubse::election::UbseRoleInfo masterInfo{"MasterNode", "master"};
    MOCKER(GetCurRoleStr).stubs().will(returnValue(agentRole));
    MOCKER_CPP(ubse::election::UbseGetMasterInfo).stubs().with(outBound(masterInfo)).will(returnValue(UBSE_OK));
    MOCKER(&UbseComEngine::GetChannelById).stubs().will(returnValue(UBSE_COM_ERROR_CHANNEL_NOT_FOUND));
    EXPECT_EQ(false, mockengine.VerifyMsg(msgCtx));
    GlobalMockObject::verify();

    ubs_hcom_channel channelPtr = TEST_CHANNEL_HANDLE;
    UbseComChannelConnectInfo connectInfo(false, "127.0.0.1", 0, "OtherNode", "MockNode");
    UbseComChannelInfo channelInfo(true, UbseChannelType::NORMAL, "ManBo", channelPtr, connectInfo);
    mockengine.linkManager_.channelIdMap_[1] = channelInfo;
    msgCtx.SetChannelId(1);
    MOCKER(GetCurRoleStr).stubs().will(returnValue(agentRole));
    MOCKER_CPP(ubse::election::UbseGetMasterInfo).stubs().with(outBound(masterInfo)).will(returnValue(UBSE_OK));
    EXPECT_EQ(false, mockengine.VerifyMsg(msgCtx));
    GlobalMockObject::verify();

    UbseComChannelConnectInfo connectInfo2(false, "127.0.0.1", 0, "MasterNode", "MockNode");
    UbseComChannelInfo channelInfo2(true, UbseChannelType::NORMAL, "ManBo", channelPtr, connectInfo2);
    mockengine.linkManager_.channelIdMap_[1] = channelInfo2;
    MOCKER(GetCurRoleStr).stubs().will(returnValue(agentRole));
    MOCKER_CPP(ubse::election::UbseGetMasterInfo).stubs().with(outBound(masterInfo)).will(returnValue(UBSE_OK));
    EXPECT_EQ(true, mockengine.VerifyMsg(msgCtx));
    delete (req);
}

TEST_F(TestUbseComEngine, TestGetChannelById)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    uint64_t channelId = 0;
    UbseComChannelInfo channelInfo;
    EXPECT_EQ(UBSE_COM_ERROR_CHANNEL_NOT_FOUND, mockengine.GetChannelById(channelId, channelInfo));
}

TEST_F(TestUbseComEngine, TestGetMessageHandler)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    uint16_t moduleCode = 0;
    uint16_t opCode = 0;
    mockengine.GetMessageHandler(moduleCode, opCode);
    uint16_t wmoduleCode = MODULES_SIZE + 1;
    EXPECT_EQ(std::nullopt, mockengine.GetMessageHandler(wmoduleCode, opCode));
}

TEST_F(TestUbseComEngine, TestRemoveChannel)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    std::string remoteNodeId = "ManBo";
    UbseChannelType type;
    mockengine.RemoveChannel(remoteNodeId, type);
}

TEST_F(TestUbseComEngine, TestStart)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    EXPECT_EQ(UBSE_OK, mockengine.Start());
    mockengine.Stop();
}

bool QueryEid(std::string nodeId, std::string& eid)
{
    return true;
}

TEST_F(TestUbseComEngine, TestStop)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    mockengine.RegisterQueryCb(QueryEid);
    mockengine.Stop();
}

TEST_F(TestUbseComEngine, TestSplitIp)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    std::string ipPortStr = "192.168.1.1:100";
    std::string wrongIpPortStr = "168.1.1";
    std::string ip;
    EXPECT_EQ(true, mockengine.SplitIp(ipPortStr, ip));
    EXPECT_EQ(false, mockengine.SplitIp(wrongIpPortStr, ip));
}

void keyPassFunc(char* value1, int value2)
{
    return;
}

int tlsVerifyCb(void* value1, const char* value2)
{
    return 0;
}

TEST_F(TestUbseComEngine, TestTlsFuncs)
{
    const char* name = "ManBo";
    char* value = nullptr;
    char* keyPass = nullptr;
    int keyPassLen = 0;
    ubs_hcom_tls_keypass_erase erase = keyPassFunc;
    EXPECT_EQ(true, CertCallback(name, &value));
    EXPECT_EQ(false, PrivateKeyCallback(name, &value, &keyPass, &keyPassLen, &erase));
    char* caPath = nullptr;
    char* crlPath = nullptr;
    ubs_hcom_peer_cert_verify_type type = C_VERIFY_BY_NONE;
    ubs_hcom_tls_cert_verify cb = tlsVerifyCb;
    EXPECT_EQ(true, CACallback(name, &caPath, &crlPath, &type, &cb));
    char* pass = nullptr;
    KeyPassErase(pass, keyPassLen);
}

TEST_F(TestUbseComEngine, TestInsertChannelToMap)
{
    ubs_hcom_channel channelPtr = TEST_CHANNEL_HANDLE;
    UbseComChannelConnectInfo connectInfo(false, "0.0", 0, "MockNode", "MockNode");
    UbseComChannelInfo channelInfo(true, UbseChannelType::NORMAL, "ManBo", channelPtr, connectInfo);
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    EXPECT_EQ(UBSE_OK, mockengine.InsertChannelToMap(channelInfo));
    EXPECT_EQ(UBSE_ERROR, mockengine.InsertChannelToMap(channelInfo));
}

TEST_F(TestUbseComEngine, TestRemoveChannelByChannelIdForBroken)
{
    ubs_hcom_channel channelPtr = TEST_CHANNEL_HANDLE;
    UbseComChannelConnectInfo connectInfo(false, "0.0", 0, "MockNode", "MockNode");
    UbseComChannelInfo channelInfo(true, UbseChannelType::NORMAL, "ManBo", channelPtr, connectInfo);
    UbseComLinkManager linkManager;
    EXPECT_NO_THROW(linkManager.RemoveChannelByChannelIdForBroken(1));
    linkManager.channelIdMap_[1] = channelInfo;
    EXPECT_NO_THROW(linkManager.RemoveChannelByChannelIdForBroken(1));
}

TEST_F(TestUbseComEngine, TestNewChannel)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    ubs_hcom_channel channelPtr = TEST_CHANNEL_HANDLE;
    std::string ipPort = "192.168.1.1:100";
    std::string payload = "1@Normal";
    mockengine.RegisterQueryCb(QueryEid);
    cert::RecordPeerCertNodeId(cert::NormalizePeerAddress(ipPort), "1");
    EXPECT_EQ(UBSE_OK, mockengine.NewChannel(ipPort, channelPtr, payload));
}

TEST_F(TestUbseComEngine, TestBrokenChannel)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    ubs_hcom_channel channelPtr = TEST_CHANNEL_HANDLE;
    mockengine.BrokenChannel(channelPtr);
}

TEST_F(TestUbseComEngine, TestSendRequest)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    ubs_hcom_service_context context = 0;
    EXPECT_EQ(UBSE_OK, mockengine.SendRequest(context));
}

TEST_F(TestUbseComEngine, TestOneSideDoneRequest)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    ubs_hcom_service_context context = 0;
    EXPECT_EQ(UBSE_OK, mockengine.OneSideDoneRequest(context));
}

void TestUbseComLinkManager::SetUp()
{
    Test::SetUp();
    ubs_hcom_channel channelPtr = TEST_CHANNEL_HANDLE;
    UbseComChannelConnectInfo connectInfo(false, "192.168.100.100", 0, "MockNode", "MockNode");
    UbseComChannelInfo channelInfoNormal(true, UbseChannelType::NORMAL, "ManBo", channelPtr, connectInfo);
    manager.InsertChannel(channelInfoNormal);
    manager.InsertChannel(channelInfoNormal);
}

void TestUbseComLinkManager::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestUbseComLinkManager, GetChannelByChannelId)
{
    UbseComChannelInfo channelInfo;
    EXPECT_EQ(manager.GetChannelByChannelId(1, channelInfo), UBSE_OK);
    EXPECT_EQ(manager.GetChannelByChannelId(2, channelInfo), UBSE_COM_ERROR_CHANNEL_NOT_FOUND);
}

TEST_F(TestUbseComEngine, TestRemoveChannelByChannelId)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    EXPECT_NO_THROW(linkManager.RemoveChannelByChannelId(0, &mockengine, false));

    ubs_hcom_channel channelPtr = TEST_CHANNEL_HANDLE;
    UbseComChannelConnectInfo connectInfo(false, "192.168.100.100", 0, "MockNode", "MockNode");
    UbseComChannelInfo ubseComChannelInfo(false, UbseChannelType::NORMAL, "engine", 0, connectInfo);
    linkManager.channelIdMap_.insert(std::pair<uint64_t, UbseComChannelInfo>(0, ubseComChannelInfo));
    EXPECT_NO_THROW(linkManager.RemoveChannelByChannelId(0, &mockengine, false));

    ubseComChannelInfo.channel_ = channelPtr;
    linkManager.channelIdMap_[0] = ubseComChannelInfo;
    MOCKER(&UbseComEngine::DestroyChannel).stubs();
    EXPECT_NO_THROW(linkManager.RemoveChannelByChannelId(0, &mockengine, true));
}

TEST_F(TestUbseComLinkManager, GetNodeIdByChannelId)
{
    EXPECT_EQ(manager.GetNodeIdByChannelId(1), "MockNode");
    EXPECT_EQ(manager.GetNodeIdByChannelId(0), "");
}

void TestUbseComEngineManager::SetUp()
{
    Test::SetUp();
    // 提权入口打桩，避免用例依赖运行环境的 capability 授予情况
    MOCKER(&ubse::security::UbseSecurityModule::ModifyEffectiveCapabilities).stubs().will(returnValue(UBSE_OK));
}

void TestUbseComEngineManager::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestUbseComEngineManager, TestCreateEngine)
{
    UbseComEngineInfo engineInfo;
    UbseComLinkStateNotify notify = MockNotify;
    EXPECT_EQ(manager.CreateEngine(engineInfo, MockNotify), UBSE_OK);
}

TEST_F(TestUbseComEngineManager, TestDeleteEngine)
{
    UbseComEngineInfo engineInfo;
    engineInfo.SetEngineType(UbseEngineType::SERVER);
    engineInfo.SetProtocol(UbseProtocol::TCP);
    engineInfo.SetName("ManBo");
    engineInfo.SetNodeId("MockNode");
    engineInfo.SetIpInfo(std::make_pair("0.0.0.0", MOCK_PORT));
    UbseComLinkStateNotify notify = MockNotify;
    MOCKER(&UbseComEngine::Start).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(manager.CreateEngine(engineInfo, MockNotify), UBSE_OK);
    manager.GetEngine("ManBo");
    manager.GetEngine("MOCK");
    manager.DeleteEngine("ManBo");
    manager.DeleteEngine("MOCK");
}

void TestUbseCommunication::SetUp()
{
    Test::SetUp();
}

void TestUbseCommunication::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestUbseCommunication, TestCreateUbseComEngine)
{
    UbseComEngineInfo engineInfo;
    UbseComLinkStateNotify notify = MockNotify;
    MOCKER(&UbseComEngineManager::CreateEngine).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(UbseCommunication::CreateUbseComEngine(engineInfo, MockNotify), UBSE_OK);
    MOCKER(&UbseComEngineManager::DeleteEngine).stubs().will(returnValue(UBSE_OK));
    UbseCommunication::DeleteUbseComEngine("MockEnigne");
}

TEST_F(TestUbseCommunication, TestUbseComRpcConnect)
{
    std::string engineName = "MockEngine";
    std::pair<std::string, uint16_t> emptyIpAndPort{"", MOCK_PORT};
    std::pair<std::string, uint16_t> ipAndPort{"0.0.0.0", MOCK_PORT};
    std::pair<std::string, std::string> emptyNodeIds;
    std::pair<std::string, std::string> nodeIds{"curNode", "destNode"};
    UbseChannelType chType = UbseChannelType::NORMAL;
    bool notUb = false;
    bool isUb = true;
    std::string remoteId;
    EXPECT_EQ(UbseCommunication::UbseComRpcConnect(engineName, emptyIpAndPort, emptyNodeIds, remoteId, chType, notUb),
              UBSE_ERROR_INVAL);
    EXPECT_EQ(UbseCommunication::UbseComRpcConnect(engineName, ipAndPort, emptyNodeIds, remoteId, chType, notUb),
              UBSE_ERROR_INVAL);
    EXPECT_EQ(UbseCommunication::UbseComRpcConnect(engineName, ipAndPort, nodeIds, remoteId, chType, notUb),
              UBSE_COM_ERROR_GET_ENGINE_FAIL);
    EXPECT_EQ(UbseCommunication::UbseComRpcConnect(engineName, emptyIpAndPort, emptyNodeIds, remoteId, chType, isUb),
              UBSE_ERROR_INVAL);
    EXPECT_EQ(UbseCommunication::UbseComRpcConnect(engineName, ipAndPort, emptyNodeIds, remoteId, chType, isUb),
              UBSE_ERROR_INVAL);
    EXPECT_EQ(UbseCommunication::UbseComRpcConnect(engineName, ipAndPort, nodeIds, remoteId, chType, isUb),
              UBSE_COM_ERROR_GET_ENGINE_FAIL);
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    ubs_hcom_service mockService = 0;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    MOCKER(&UbseComEngineManager::GetEngine).stubs().will(returnValue(&mockengine));
    MOCKER(&UbseComEngine::CreateChannel).stubs().will(returnValue(UBSE_OK));

    EXPECT_EQ(UbseCommunication::UbseComRpcConnect(engineName, ipAndPort, nodeIds, remoteId, chType, notUb), UBSE_OK);
    EXPECT_EQ(UbseCommunication::UbseComRpcConnect(engineName, ipAndPort, nodeIds, remoteId, chType, isUb), UBSE_OK);
}

TEST_F(TestUbseCommunication, TestRegUbseComMsgHandler)
{
    UbseComMsgHandler handle{0, 0, nullptr};
    std::string engineName;
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    ubs_hcom_service mockService = 0;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    MOCKER(&UbseComEngineManager::GetEngine).stubs().will(returnValue(&mockengine));
    EXPECT_EQ(UbseCommunication::RegUbseComMsgHandler(engineName, handle), UBSE_OK);
}

ubs_hcom_channel MockGetChannel()
{
    ubs_hcom_channel channelPtr = TEST_CHANNEL_HANDLE;
    return channelPtr;
}

TEST_F(TestUbseCommunication, TestUbseComMsgSend)
{
    std::string engineName;
    // 分配完整报文头大小并零初始化，1 字节缓冲会被 GetMessageLen 越界读
    uint8_t* req = new uint8_t[sizeof(UbseComMessageHead) + 64]();
    UbseComMessagePtr innerMsg = req;
    std::string srcId = "curNode";
    std::string dstId = "destNode";
    UbseChannelType channelType = UbseChannelType::NORMAL;
    UbseComMessageCtx message(innerMsg, srcId, dstId, channelType);
    UbseComDataDesc retData;
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    ubs_hcom_service mockService = 0;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    MOCKER(&UbseComEngineManager::GetEngine).stubs().will(returnValue(&mockengine));
    MOCKER(&UbseComEngine::GetChannelByRemoteNodeId).stubs().will(returnValue(UBSE_OK));
    MOCKER(&UbseComChannelInfo::GetChannel).stubs().will(invoke(MockGetChannel));
    EXPECT_EQ(UbseCommunication::UbseComMsgSend(engineName, message, retData), UBSE_OK);
    delete[](req);
}

TEST_F(TestUbseCommunication, TestUbseComMsgAsyncSend)
{
    std::string engineName;
    // 分配完整报文头大小并零初始化，避免后续解析越界读
    uint8_t* req = new uint8_t[sizeof(UbseComMessageHead) + 64]();
    UbseComMessagePtr innerMsg = req;
    std::string srcId = "curNode";
    std::string dstId = "destNode";
    UbseChannelType channelType = UbseChannelType::NORMAL;
    UbseComMessageCtx message(innerMsg, srcId, dstId, channelType);
    UbseComDataDesc retData;
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    ubs_hcom_service mockService = 0;
    UbseComCallback usrCb;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    MOCKER(&UbseComEngineManager::GetEngine).stubs().will(returnValue(&mockengine));
    MOCKER(&UbseComEngine::GetChannelByRemoteNodeId).stubs().will(returnValue(UBSE_OK));
    MOCKER(&UbseComChannelInfo::GetChannel).stubs().will(invoke(MockGetChannel));
    EXPECT_EQ(UbseCommunication::UbseComMsgAsyncSend(engineName, message, usrCb), UBSE_OK);
    delete[](req);
}

TEST_F(TestUbseCommunication, TestGetChannel)
{
    std::string engineName;
    uint8_t* req = new uint8_t;
    UbseComMessagePtr innerMsg = req;
    std::string srcId = "curNode";
    std::string dstId = "destNode";
    UbseChannelType channelType = UbseChannelType::NORMAL;
    UbseComMessageCtx message(innerMsg, srcId, dstId, channelType);
    UbseComMessageCtx nullmessage(nullptr, srcId, dstId, channelType);
    UbseComDataDesc retData;
    EXPECT_EQ(UbseCommunication::UbseComMsgSend(engineName, nullmessage, retData), UBSE_COM_ERROR_MESSAGE_INVALID);
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    ubs_hcom_service mockService = 0;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    MOCKER(&UbseComEngineManager::GetEngine).stubs().will(returnValue(&mockengine));
    EXPECT_EQ(UbseCommunication::UbseComMsgSend(engineName, message, retData), UBSE_COM_ERROR_CHANNEL_NOT_FOUND);
    MOCKER(&UbseComEngine::GetChannelByRemoteNodeId).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(UbseCommunication::UbseComMsgSend(engineName, message, retData), UBSE_COM_ERROR_CHANNEL_NULL);
    UbseCommunication::RemoveChannel(engineName, dstId, channelType);
    delete (req);
}

TEST_F(TestUbseCommunication, TestUbseComMsgReply)
{
    uint8_t* req = new uint8_t;
    UbseComMessagePtr innerMsg = req;
    std::string srcId = "curNode";
    std::string dstId = "destNode";
    UbseChannelType channelType = UbseChannelType::NORMAL;
    UbseComMessageCtx message(innerMsg, srcId, dstId, channelType);
    UbseComDataDesc data;
    UbseComCallback usrCb;
    UbseCommunication::UbseComMsgReply(message, data, usrCb);
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    ubs_hcom_service mockService = 0;
    UbseComEngineInfo info;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    MOCKER(&UbseComEngineManager::GetEngine).stubs().will(returnValue(&mockengine));
    UbseCommunication::UbseComMsgReply(message, data, usrCb);
    MOCKER(&UbseComEngine::GetChannelById).stubs().will(returnValue(UBSE_OK));
    UbseCommunication::UbseComMsgReply(message, data, usrCb);
}

TEST_F(TestUbseCommunication, TestNormalRequestHandle)
{
    uint8_t* req = new uint8_t;
    UbseComMessagePtr innerMsg = req;
    std::string srcId = "curNode";
    std::string dstId = "destNode";
    UbseChannelType channelType = UbseChannelType::NORMAL;
    UbseComMessageCtx message(innerMsg, srcId, dstId, channelType);
    UbseComDataDesc data;
    UbseComCallback usrCb;
    UbseCommunication::UbseComMsgReply(message, data, usrCb);
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    ubs_hcom_service mockService = 0;
    UbseComEngineInfo info;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    ubs_hcom_service_context ubsHcomServiceContext = 0;
    EXPECT_EQ(UBSE_COM_ERROR_MESSAGE_INVALID, mockengine.NormalRequestHandle(ubsHcomServiceContext));
    UbseComMessage ubseComMessage;
    // ASAN 下 mockcpp 对 SoftCrc32 打桩不可靠，真实 SoftCrc32 会以 GetMessageBodyLen()
    // 读取 body；bodyLen_ 未初始化时为垃圾值，可能触发栈溢出中止整个测试进程。
    // 显式置 0 使路径确定安全。
    UbseComMessageHead msgHead;
    msgHead.SetBodyLen(0);
    ubseComMessage.SetMessageHead(msgHead);
    MOCKER(GetMessageFromNetServiceContext).stubs().will(returnValue(&ubseComMessage));
    EXPECT_EQ(UBSE_COM_ERROR_MESSAGE_CHECK_SIZE_FAIL, mockengine.NormalRequestHandle(ubsHcomServiceContext));
    MOCKER(CheckMessageBodyLen).stubs().will(returnValue(true));
    EXPECT_EQ(UBSE_COM_ERROR_MESSAGE_CHECK_SIZE_FAIL, mockengine.NormalRequestHandle(ubsHcomServiceContext));
    uint32_t crc = 0;
    MOCKER(&UbseComMessageHead::GetCrc).stubs().will(returnValue(crc));
    MOCKER(&ubse::utils::CrcUtil::SoftCrc32).stubs().will(returnValue(crc));
    uint64_t chId = 0;
    MOCKER(GetChannelIdFromNetServiceContext).stubs().will(returnValue(chId));
    EXPECT_EQ(UBSE_COM_ERROR_MESSAGE_INVALID_OP_CODE, mockengine.NormalRequestHandle(ubsHcomServiceContext));
}

/*
 * 用例描述：
 * HandleGetLocalNodeId测试
 * 测试步骤：
 * 1.UbseGetLocalNodeInfo失败
 * 2.UbseGetLocalNodeInfo成功
 * 预期结果：
 * 1.返回ERROR消息
 * 2.返回正确的nodeId
 */
TEST_F(TestUbseComEngine, TestHandleGetLocalNodeId)
{
    GTEST_SKIP();
    UbseComEngineInfo info;
    info.SetNodeId("MockNode");
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    mockengine.RegisterQueryCb(QueryEid);

    ubs_hcom_channel channelPtr = TEST_CHANNEL_HANDLE;
    ubs_hcom_service_context context = 0;
    MOCKER_CPP(ubse::mti::UbseGetLocalNodeInfo).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_NO_THROW(mockengine.HandleGetLocalNodeId(context));

    GlobalMockObject::verify();
    UbseMtiNodeInfo localNodeInfo{"MockNode", "testEid"};
    MOCKER_CPP(ubse::mti::UbseGetLocalNodeInfo).stubs().with(outBound(localNodeInfo)).will(returnValue(UBSE_OK));
    EXPECT_NO_THROW(mockengine.HandleGetLocalNodeId(context));
}

/*
 * 用例描述：
 * HandleRemoteCall测试
 * 测试步骤：
 * 1.GetMessageFromNetServiceContext返回nullptr
 * 2.CheckMessageBodyLen失败
 * 3.CRC校验失败
 * 4.无handler
 * 预期结果：
 * 1.返回UBSE_COM_ERROR_MESSAGE_INVALID
 * 2.返回UBSE_COM_ERROR_MESSAGE_CHECK_SIZE_FAIL
 * 3.返回UBSE_COM_ERROR_MESSAGE_CHECK_SIZE_FAIL
 * 4.返回UBSE_COM_ERROR_MESSAGE_INVALID_OP_CODE
 */
TEST_F(TestUbseComEngine, TestHandleRemoteCall)
{
    UbseComEngineInfo info;
    info.SetName("MockEngine");
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    ubs_hcom_service_context context = 0;
    UbseComMessage ubseComMessage;

    {
        UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
        mockengine.RegisterQueryCb(QueryEid);
        UbseComMessage* nullMsg = nullptr;
        MOCKER(GetMessageFromNetServiceContext).stubs().will(returnValue(nullMsg));
        EXPECT_EQ(UBSE_COM_ERROR_MESSAGE_INVALID, mockengine.HandleRemoteCall(context));
    }
    GlobalMockObject::verify();

    {
        UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
        mockengine.RegisterQueryCb(QueryEid);
        MOCKER(GetMessageFromNetServiceContext).stubs().will(returnValue(&ubseComMessage));
        MOCKER(CheckMessageBodyLen).stubs().will(returnValue(false));
        EXPECT_EQ(UBSE_COM_ERROR_MESSAGE_CHECK_SIZE_FAIL, mockengine.HandleRemoteCall(context));
    }
    GlobalMockObject::verify();

    {
        UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
        mockengine.RegisterQueryCb(QueryEid);
        MOCKER(GetMessageFromNetServiceContext).stubs().will(returnValue(&ubseComMessage));
        MOCKER(CheckMessageBodyLen).stubs().will(returnValue(true));
        uint32_t crc = 0;
        uint32_t wrongCrc = 1;
        MOCKER(&UbseComMessageHead::GetCrc).stubs().will(returnValue(wrongCrc));
        MOCKER(&ubse::utils::CrcUtil::SoftCrc32).stubs().will(returnValue(crc));
        EXPECT_EQ(UBSE_COM_ERROR_MESSAGE_CHECK_SIZE_FAIL, mockengine.HandleRemoteCall(context));
    }
    GlobalMockObject::verify();

    {
        UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
        mockengine.RegisterQueryCb(QueryEid);
        MOCKER(GetMessageFromNetServiceContext).stubs().will(returnValue(&ubseComMessage));
        MOCKER(CheckMessageBodyLen).stubs().will(returnValue(true));
        uint32_t crc = 0;
        MOCKER(&UbseComMessageHead::GetCrc).stubs().will(returnValue(crc));
        MOCKER(&ubse::utils::CrcUtil::SoftCrc32).stubs().will(returnValue(crc));
        MOCKER(&UbseComMessageHead::GetModuleCode).stubs().will(returnValue((uint16_t)0));
        MOCKER(&UbseComMessageHead::GetOpCode).stubs().will(returnValue((uint16_t)0));
        uint64_t chId = 0;
        MOCKER(GetChannelIdFromNetServiceContext).stubs().will(returnValue(chId));
        EXPECT_EQ(UBSE_COM_ERROR_MESSAGE_INVALID_OP_CODE, mockengine.HandleRemoteCall(context));
    }
}

/*
 * 用例描述：
 * CreateChannel异常分支测试
 * 测试步骤：
 * 1.hcomNetService_为nullptr，返回UBSE_COM_ERROR_ENGINE_NOT_INIT
 * 2.AddConnectingNode失败，返回UBSE_ERROR
 * 预期结果：
 * 1.返回UBSE_COM_ERROR_ENGINE_NOT_INIT
 * 2.返回UBSE_ERROR
 */
TEST_F(TestUbseComEngine, TestCreateChannelEngineNotInit)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, 0, linkStateNotify, linkManager);
    UbseComChannelConnectInfo chInfo;
    UbseChannelType chType;
    std::string remoteNodeId;
    MOCKER(&UbseComEngine::AddConnectingNode).stubs().will(returnValue(true));
    EXPECT_EQ(UBSE_COM_ERROR_ENGINE_NOT_INIT, mockengine.CreateChannel(chInfo, chType, remoteNodeId));
}

TEST_F(TestUbseComEngine, TestCreateChannelAddConnectingNodeFail)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    UbseComChannelConnectInfo chInfo;
    UbseChannelType chType;
    std::string remoteNodeId;
    MOCKER(&UbseComEngine::AddConnectingNode).stubs().will(returnValue(false));
    EXPECT_EQ(UBSE_ERROR, mockengine.CreateChannel(chInfo, chType, remoteNodeId));
}

/*
 * 用例描述：
 * GetRemoteNodeId异常分支测试
 * 测试步骤：
 * 1.channelPtr为nullptr，返回UBSE_ERROR_NULLPTR
 * 2.GetRemoteNodeIdByCall失败，返回UBSE_ERROR
 * 预期结果：
 * 1.返回UBSE_ERROR_NULLPTR
 * 2.返回UBSE_ERROR
 */
TEST_F(TestUbseComEngine, TestGetRemoteNodeIdChannelPtrNull)
{
    UbseComChannelConnectInfo ubseComChannelConnectInfo;
    ubs_hcom_channel channelPtr = 0;
    UbseComEngineInfo ubseComEngineInfo;
    UbseComLinkManager linkManager;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComEngine engine(ubseComEngineInfo, 0, linkStateNotify, linkManager);
    std::string engineName = "engine";
    std::string remoteNodeId;
    EXPECT_EQ(UBSE_ERROR_NULLPTR, engine.GetRemoteNodeId(ubseComChannelConnectInfo, UbseChannelType::NORMAL, channelPtr,
                                                         engineName, remoteNodeId));
}

TEST_F(TestUbseComEngine, TestGetRemoteNodeIdByCallFail)
{
    GTEST_SKIP() << "MOCKER_CPP_VIRTUAL for virtual function Call not working correctly";
}

/*
 * 用例描述：
 * VarifyFailReply测试
 * 测试步骤：
 * 1.调用VarifyFailReply函数，验证正确回复ERR_VERIFY_FAIL消息
 * 预期结果：
 * 1.函数正常执行，调用UbseComMsgReply
 */
TEST_F(TestUbseComEngine, TestVarifyFailReply)
{
    uint8_t* req = new uint8_t;
    UbseComMessagePtr innerMsg = req;
    std::string srcId = "curNode";
    std::string dstId = "destNode";
    UbseChannelType channelType = UbseChannelType::NORMAL;
    UbseComMessageCtx message(innerMsg, srcId, dstId, channelType);
    message.SetEngineName("MockEngine");
    MOCKER(&UbseCommunication::UbseComMsgReply).stubs();
    EXPECT_NO_THROW(VarifyFailReply(message));
    GlobalMockObject::verify();
    delete (req);
}

/*
 * 用例描述：
 * CreateEngine异常分支测试
 * 测试步骤：
 * 1.ubs_hcom_service_create失败（难以mock，暂时跳过）
 * 2.engine->Start失败
 * 预期结果：
 * 1.返回UBSE_COM_ERROR_ENGINE_CREATE_FAIL
 * 2.返回Start的错误码
 */
TEST_F(TestUbseComEngineManager, TestCreateEngineServiceNull)
{
    GTEST_SKIP() << "Cannot mock ubs_hcom_service_create without breaking the real service used by SetUp";
}

TEST_F(TestUbseComEngineManager, TestCreateEngineStartFail)
{
    UbseComEngineInfo engineInfo;
    engineInfo.SetName("StartFailEngine");
    engineInfo.SetEngineType(UbseEngineType::SERVER);
    engineInfo.SetProtocol(UbseProtocol::TCP);
    engineInfo.SetNodeId("MockNode");
    engineInfo.SetIpInfo(std::make_pair("0.0.0.0", MOCK_PORT));
    UbseComLinkStateNotify notify = MockNotify;
    MOCKER(&UbseComEngine::Start).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(UBSE_ERROR, manager.CreateEngine(engineInfo, notify));
    GlobalMockObject::verify();
    manager.DeleteEngine("StartFailEngine");
}

/*
 * 用例描述：
 * UbseCommunication::GetNodeIdByIp测试
 * 测试步骤：
 * 1.engine为nullptr，返回空字符串
 * 2.engine正常，linkManager_中没有该ip，返回空字符串
 * 3.engine正常，linkManager_中有该ip，返回对应的nodeId
 * 预期结果：
 * 1.返回空字符串
 * 2.返回空字符串
 * 3.返回正确的nodeId
 */
TEST_F(TestUbseCommunication, TestGetNodeIdByIp)
{
    std::string engineName = "MockEngine";
    std::string ip = "127.0.0.1";
    EXPECT_EQ("", UbseCommunication::GetNodeIdByIp(engineName, ip));

    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    ubs_hcom_service mockService = 0;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    MOCKER(&UbseComEngineManager::GetEngine).stubs().will(returnValue(&mockengine));
    EXPECT_EQ("", UbseCommunication::GetNodeIdByIp(engineName, ip));

    ubs_hcom_channel channelPtr = TEST_CHANNEL_HANDLE;
    UbseComChannelConnectInfo connectInfo(false, ip, 0, "MockNode", "LocalNode");
    UbseComChannelInfo channelInfo(true, UbseChannelType::NORMAL, "engine", channelPtr, connectInfo);
    mockengine.linkManager_.InsertChannel(channelInfo);
    EXPECT_EQ("MockNode", UbseCommunication::GetNodeIdByIp(engineName, ip));
}

namespace {
std::string g_keyDuringConnect;

uint32_t MockTlsDisabled(const std::string& section, const std::string& key, bool& value)
{
    (void)section;
    (void)key;
    value = false;
    return UBSE_OK;
}

int CaptureKeyDuringConnect(ubs_hcom_service service, const char* url, ubs_hcom_channel* channel,
                            ubs_hcom_service_connect_options options)
{
    (void)service;
    (void)url;
    (void)options;
    g_keyDuringConnect = cert::GetHandshakePeer();
    if (channel != nullptr) {
        *channel = TEST_CHANNEL_HANDLE;
    }
    return 0;
}
} // namespace

TEST_F(TestUbseComEngine, TestCACallback_SetsKeyOnlyWhenNameNotEmpty)
{
    char* caPath = nullptr;
    char* crlPath = nullptr;
    ubs_hcom_peer_cert_verify_type type = C_VERIFY_BY_NONE;
    ubs_hcom_tls_cert_verify verifyCb = nullptr;
    EXPECT_EQ(1, CACallback("10.0.0.1:80", &caPath, &crlPath, &type, &verifyCb));
    EXPECT_EQ("10.0.0.1:80", cert::GetHandshakePeer());
    // 出向握手 hcom 传空串，不能覆盖 DoConnect 注入的 key
    EXPECT_EQ(1, CACallback("", &caPath, &crlPath, &type, &verifyCb));
    EXPECT_EQ("10.0.0.1:80", cert::GetHandshakePeer());
    EXPECT_EQ("10.0.0.1:80", cert::TakeHandshakePeer());
    EXPECT_EQ("", cert::GetHandshakePeer());
}

TEST_F(TestUbseComEngine, TestDoConnect_InjectsKey)
{
    UbseComEngineInfo info;
    UbseComLinkStateNotify linkStateNotify = MockNotify;
    UbseComLinkManager linkManager;
    UbseComEngine mockengine(info, mockService, linkStateNotify, linkManager);
    UbseComChannelConnectInfo connectInfo(false, "10.0.0.1", 8000, "2", "1");
    ubs_hcom_service_connect_options options{};
    ubs_hcom_channel channel = 0;
    g_keyDuringConnect.clear();
    MOCKER(ubs_hcom_service_connect).stubs().will(invoke(CaptureKeyDuringConnect));
    EXPECT_EQ(UBSE_OK, mockengine.DoConnect(connectInfo, options, channel));
    EXPECT_EQ("10.0.0.1:8000", g_keyDuringConnect);
    EXPECT_EQ("", cert::GetHandshakePeer());
}

namespace {
const std::string PEER_IP_PORT = "192.168.1.2:1000";
const std::string PEER_IP = "192.168.1.2";

struct NewChannelProbe {
    int calls = 0;
    std::string remoteId;

    void Attach(UbseComEngineInfo& info)
    {
        info.SetChannelCb(
            [this](const std::string& ip, const std::string& id) {
                (void)ip;
                ++calls;
                remoteId = id;
                return UBSE_OK;
            },
            nullptr);
    }
};
} // namespace

TEST_F(TestUbseComEngine, TestNewChannel_Match)
{
    UbseComEngineInfo info;
    NewChannelProbe probe;
    probe.Attach(info);
    UbseComLinkManager linkManager;
    UbseComEngine engine(info, mockService, MockNotify, linkManager);
    engine.RegisterQueryCb(QueryEid);
    cert::RecordPeerCertNodeId(cert::NormalizePeerAddress(PEER_IP_PORT), "2");
    EXPECT_EQ(UBSE_OK, engine.NewChannel(PEER_IP_PORT, TEST_CHANNEL_HANDLE, "2@Normal"));
    EXPECT_EQ(1, probe.calls);
    EXPECT_EQ("2", probe.remoteId);
}

TEST_F(TestUbseComEngine, TestNewChannel_Mismatch)
{
    UbseComEngineInfo info;
    NewChannelProbe probe;
    probe.Attach(info);
    UbseComLinkManager linkManager;
    UbseComEngine engine(info, mockService, MockNotify, linkManager);
    engine.RegisterQueryCb(QueryEid);
    cert::RecordPeerCertNodeId(cert::NormalizePeerAddress(PEER_IP_PORT), "2");
    EXPECT_EQ(UBSE_COM_ERROR_PEER_ID_MISMATCH, engine.NewChannel(PEER_IP_PORT, TEST_CHANNEL_HANDLE, "3@Normal"));
    EXPECT_EQ(0, probe.calls);
}

TEST_F(TestUbseComEngine, TestNewChannel_NoRecord)
{
    UbseComEngineInfo info;
    NewChannelProbe probe;
    probe.Attach(info);
    UbseComLinkManager linkManager;
    UbseComEngine engine(info, mockService, MockNotify, linkManager);
    engine.RegisterQueryCb(QueryEid);
    EXPECT_EQ(UBSE_COM_ERROR_PEER_ID_MISMATCH, engine.NewChannel(PEER_IP_PORT, TEST_CHANNEL_HANDLE, "2@Normal"));
    EXPECT_EQ(0, probe.calls);
}

TEST_F(TestUbseComEngine, TestNewChannel_TlsDisabled)
{
    // cert.use=false：不做身份校验（此时 hcom 不会回调证书校验，也就没有任何登记）
    MOCKER(UbseGetBool).stubs().will(invoke(MockTlsDisabled));
    cert::Reset();
    UbseComEngineInfo info;
    NewChannelProbe probe;
    probe.Attach(info);
    UbseComLinkManager linkManager;
    UbseComEngine engine(info, mockService, MockNotify, linkManager);
    engine.RegisterQueryCb(QueryEid);
    EXPECT_EQ(UBSE_OK, engine.NewChannel(PEER_IP_PORT, TEST_CHANNEL_HANDLE, "2@Normal"));
    EXPECT_EQ(1, probe.calls);
}

TEST_F(TestUbseComEngine, TestNewChannel_PayloadWithoutSep)
{
    UbseComEngineInfo info;
    NewChannelProbe probe;
    probe.Attach(info);
    UbseComLinkManager linkManager;
    UbseComEngine engine(info, mockService, MockNotify, linkManager);
    engine.RegisterQueryCb(QueryEid);
    cert::RecordPeerCertNodeId(cert::NormalizePeerAddress(PEER_IP_PORT), "2");
    EXPECT_EQ(UBSE_COM_ERROR_PEER_ID_MISMATCH, engine.NewChannel(PEER_IP_PORT, TEST_CHANNEL_HANDLE, "3"));
}

TEST_F(TestUbseComEngine, TestGetRemoteNodeId_Match)
{
    UbseComEngineInfo info;
    UbseComLinkManager linkManager;
    UbseComEngine engine(info, mockService, MockNotify, linkManager);
    UbseComChannelConnectInfo connectInfo(false, PEER_IP, 9000, "2", "1");
    std::string engineName = "engine";
    std::string remoteNodeId;
    g_mockCallAnswer = "2";
    cert::RecordPeerCertNodeId(cert::BuildPeerAddress(PEER_IP, 9000), "2");
    EXPECT_EQ(UBSE_OK, engine.GetRemoteNodeId(connectInfo, UbseChannelType::NORMAL, TEST_CHANNEL_HANDLE, engineName,
                                              remoteNodeId));
    EXPECT_EQ("2", remoteNodeId);
    EXPECT_EQ("2", connectInfo.GetRemoteNodeId());
}

TEST_F(TestUbseComEngine, TestGetRemoteNodeId_Mismatch)
{
    UbseComEngineInfo info;
    UbseComLinkManager linkManager;
    UbseComEngine engine(info, mockService, MockNotify, linkManager);
    UbseComChannelConnectInfo connectInfo(false, PEER_IP, 9000, "2", "1");
    std::string engineName = "engine";
    std::string remoteNodeId;
    g_mockCallAnswer = "3";
    cert::RecordPeerCertNodeId(cert::BuildPeerAddress(PEER_IP, 9000), "2");
    // 返回错误时出参无意义，调用方（CreateChannel）只看返回码
    EXPECT_EQ(UBSE_COM_ERROR_PEER_ID_MISMATCH, engine.GetRemoteNodeId(connectInfo, UbseChannelType::NORMAL,
                                                                      TEST_CHANNEL_HANDLE, engineName, remoteNodeId));
}

TEST_F(TestUbseComEngine, TestGetRemoteNodeId_NoRecord)
{
    UbseComEngineInfo info;
    UbseComLinkManager linkManager;
    UbseComEngine engine(info, mockService, MockNotify, linkManager);
    UbseComChannelConnectInfo connectInfo(false, PEER_IP, 9000, "2", "1");
    std::string engineName = "engine";
    std::string remoteNodeId;
    g_mockCallAnswer = "2";
    EXPECT_EQ(UBSE_COM_ERROR_PEER_ID_MISMATCH, engine.GetRemoteNodeId(connectInfo, UbseChannelType::NORMAL,
                                                                      TEST_CHANNEL_HANDLE, engineName, remoteNodeId));
}

} // namespace ubse::ut::com
