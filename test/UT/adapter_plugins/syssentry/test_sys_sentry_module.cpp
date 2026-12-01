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

#include "test_sys_sentry_module.h"
#include "ubse_timer.h"
#include "adapter_plugins/mti/ubse_mti_def.h"
#include "adapter_plugins/mti/ubse_mti_interface.h"
#include "src/adapter_plugins/mti/ubse_mti_interface_default.h"

namespace syssentry::ut {
using namespace ubse::adapter_plugins::mti;
using namespace ubse::task_executor;
auto module = std::make_shared<SysSentryModule>();

void TestSysSentryModule::SetUp()
{
    Test::SetUp();
    MOCKER(ubse::timer::UbseTimerHandlerUnregister).stubs().will(ignoreReturnValue());
    ubse::context::g_globalStop = false;
    UbseRasObserver::GetInstance().configSysSentrySuccess = false;
    UbseRasObserver::GetInstance().isSentryMsgMonitorRunning = false;
    UbseRasObserver::GetInstance().stopThread = false;
    UbseRasObserver::GetInstance().worker = std::make_unique<std::thread>();
}

void TestSysSentryModule::TearDown()
{
    Test::TearDown();
    ubse::context::g_globalStop = false;
    GlobalMockObject::verify();
}

TEST_F(TestSysSentryModule, SplitString)
{
    std::string str = "1-2-3";
    std::vector<std::string> expctedRes{"1", "2", "3"};
    auto res = SplitString(str, '-');
    ASSERT_EQ(res, expctedRes);
}

TEST_F(TestSysSentryModule, Initialize)
{
    std::shared_ptr<UbseTaskExecutorModule> taskModule;
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(taskModule));
    MOCKER_CPP(&UbseTaskExecutorModule::Create).stubs().will(returnValue(UBSE_OK));
    ASSERT_EQ(UBSE_ERROR_MODULE_LOAD_FAILED, module->Initialize());
}

TEST_F(TestSysSentryModule, UnInitialize_NullExecutor)
{
    std::shared_ptr<UbseTaskExecutorModule> nullModule = nullptr;
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(nullModule));
    EXPECT_NO_THROW(module->UnInitialize());
}

TEST_F(TestSysSentryModule, UnInitialize_Success)
{
    auto taskModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(taskModule));
    EXPECT_NO_THROW(module->UnInitialize());
}

TEST_F(TestSysSentryModule, Stop)
{
    UbseRasObserver::GetInstance().stopThread = false;
    module->Stop();
    EXPECT_TRUE(UbseRasObserver::GetInstance().stopThread);
}

TEST_F(TestSysSentryModule, GetEidsWhenLcneModuleIsNull)
{
    std::string clientEid;
    std::string serverEids;
    std::shared_ptr<ubse::mti::UbseLcneModule> nullModule = nullptr;
    MOCKER_CPP(&ubse::context::UbseContext::GetModule<ubse::mti::UbseLcneModule>).stubs().will(returnValue(nullModule));
    auto res = GetEids(clientEid, serverEids);
    ASSERT_EQ(res, UBSE_ERROR_MODULE_LOAD_FAILED);
}

TEST_F(TestSysSentryModule, GetEidsFailWhenGetLocalNodeInfoFail)
{
    std::string clientEid;
    std::string serverEids;
    auto lcneModule = std::make_shared<ubse::mti::UbseLcneModule>();
    UbseMtiInterface& mtiInterface = UbseMtiInterface::GetInstance();
    MOCKER_CPP(&ubse::context::UbseContext::GetModule<ubse::mti::UbseLcneModule>).stubs().will(returnValue(lcneModule));
    MOCKER_CPP_VIRTUAL(mtiInterface, &ubse::adapter_plugins::mti::UbseMtiInterface::GetLocalNodeInfo)
        .stubs()
        .will(returnValue(UBSE_ERROR));
    MOCKER_CPP(ubse::mti::UbseGetLocalNodeInfo).stubs().will(returnValue(UBSE_ERROR));
    auto res = GetEids(clientEid, serverEids);
    ASSERT_EQ(res, UBSE_ERROR);
}

TEST_F(TestSysSentryModule, GetEidsFailWhenDevVecSizeError)
{
    std::string clientEid;
    std::string serverEids;
    auto lcneModule = std::make_shared<ubse::mti::UbseLcneModule>();
    UbseMtiInterface& mtiInterface = UbseMtiInterface::GetInstance();
    MOCKER_CPP(&ubse::context::UbseContext::GetModule<ubse::mti::UbseLcneModule>).stubs().will(returnValue(lcneModule));
    UbseMtiNodeInfo localNodeInfo{.nodeId = "1", .eid = "192.168.1.1"};
    MOCKER_CPP_VIRTUAL(mtiInterface, &ubse::adapter_plugins::mti::UbseMtiInterface::GetLocalNodeInfo)
        .stubs()
        .with(outBound(localNodeInfo))
        .will(returnValue(UBSE_OK));
    UbseMtiIouInfo dev1{"1", "", ""};
    UbseMtiEidGroup info1{.primaryEid = "192.168.1.1"};
    lcneModule->allSocketComEid.clear();
    lcneModule->allSocketComEid[dev1] = info1;
    auto res = GetEids(clientEid, serverEids);
    ASSERT_EQ(res, UBSE_OK);
}

TEST_F(TestSysSentryModule, GetEids_LocalNodeInfoEmpty)
{
    std::string clientEid;
    std::string serverEids;
    auto lcneModule = std::make_shared<ubse::mti::UbseLcneModule>();
    MOCKER_CPP(&ubse::context::UbseContext::GetModule<ubse::mti::UbseLcneModule>).stubs().will(returnValue(lcneModule));
    UbseMtiIouInfo dev1{"1", "1", ""};
    UbseMtiEidGroup info1{.primaryEid = "eid1"};
    lcneModule->allSocketComEid.clear();
    lcneModule->allSocketComEid[dev1] = info1;
    auto res = GetEids(clientEid, serverEids);
    ASSERT_EQ(res, UBSE_OK);
}

TEST_F(TestSysSentryModule, GetEidsSuccess)
{
    std::string clientEid;
    std::string serverEids;
    auto lcneModule = std::make_shared<ubse::mti::UbseLcneModule>();
    MOCKER_CPP(&ubse::context::UbseContext::GetModule<ubse::mti::UbseLcneModule>).stubs().will(returnValue(lcneModule));
    lcneModule->ubseNodeInfo_.nodeId = "1";
    UbseMtiIouInfo dev1{"1", "1", ""};
    UbseMtiIouInfo dev2{"1", "2", ""};
    UbseMtiIouInfo dev3{"2", "1", ""};
    UbseMtiIouInfo dev4{"2", "2", ""};
    UbseMtiEidGroup info1{.primaryEid = "192.168.1.1"};
    UbseMtiEidGroup info2{.primaryEid = "192.168.1.2"};
    UbseMtiEidGroup info3{.primaryEid = "192.168.1.3"};
    UbseMtiEidGroup info4{.primaryEid = "192.168.1.4"};
    lcneModule->allSocketComEid.clear();
    lcneModule->allSocketComEid[dev1] = info1;
    lcneModule->allSocketComEid[dev2] = info2;
    lcneModule->allSocketComEid[dev3] = info3;
    lcneModule->allSocketComEid[dev4] = info4;
    MOCKER_CPP(&ubse::utils::UbseOsUtil::Exec).stubs().will(returnObjectList(UBSE_ERROR, UBSE_OK, UBSE_OK, UBSE_OK));
    auto res = GetEids(clientEid, serverEids);
    ASSERT_EQ(res, UBSE_OK);
    ASSERT_FALSE(clientEid.empty());
    ASSERT_FALSE(serverEids.empty());
}

TEST_F(TestSysSentryModule, GetEids_LocalNodeNotInTopo)
{
    std::string clientEid;
    std::string serverEids;
    auto lcneModule = std::make_shared<ubse::mti::UbseLcneModule>();
    MOCKER_CPP(&ubse::context::UbseContext::GetModule<ubse::mti::UbseLcneModule>).stubs().will(returnValue(lcneModule));
    lcneModule->ubseNodeInfo_.nodeId = "999";
    UbseMtiIouInfo dev1{"1", "1", ""};
    UbseMtiEidGroup info1{.primaryEid = "eid1"};
    lcneModule->allSocketComEid.clear();
    lcneModule->allSocketComEid[dev1] = info1;
    auto res = GetEids(clientEid, serverEids);
    ASSERT_EQ(res, UBSE_OK);
    EXPECT_TRUE(clientEid.empty());
}

TEST_F(TestSysSentryModule, GetCurNodeCna)
{
    UbseMtiInterfaceDefault mtiDefault;
    MOCKER_CPP_VIRTUAL(&mtiDefault, &UbseMtiInterfaceDefault::GetClusterCpuTopo).stubs().will(returnValue(UBSE_ERROR));
    std::vector<std::string> busNodeCnas;
    auto ret = GetCurNodeCna(busNodeCnas);
    EXPECT_EQ(ret, UBSE_ERROR);

    UbseDevName devName1_1("1-1");
    UbseDevName devName1_2("1-2");
    UbseDevName devName2_1("2-1");
    UbseDevName devName2_2("2-2");
    UbseMtiCpuTopoInfo cpuTopoInfo1_1{.nodeId = 1, .busNodeCna = 0x123, .chipId = "1", .portInfos = {}};
    UbseMtiCpuTopoInfo cpuTopoInfo1_2{.nodeId = 1, .busNodeCna = 0x456, .chipId = "2", .portInfos = {}};
    UbseMtiCpuTopoInfo cpuTopoInfo2_1{.nodeId = 2, .busNodeCna = 0x789, .chipId = "1", .portInfos = {}};
    UbseMtiCpuTopoInfo cpuTopoInfo2_2{.nodeId = 2, .busNodeCna = 0xabc, .chipId = "2", .portInfos = {}};
    UbseMtiCpuTopoInfoMap topo;
    topo[devName1_1] = cpuTopoInfo1_1;
    topo[devName1_2] = cpuTopoInfo1_2;
    topo[devName2_1] = cpuTopoInfo2_1;
    topo[devName2_2] = cpuTopoInfo2_2;
    GlobalMockObject::verify();
    MOCKER_CPP_VIRTUAL(&mtiDefault, &UbseMtiInterfaceDefault::GetClusterCpuTopo)
        .stubs()
        .with(outBound(topo))
        .will(returnValue(UBSE_OK));
    UbseMtiNodeInfo localNodeInfo{.nodeId = "1", .eid = ""};
    MOCKER_CPP_VIRTUAL(&mtiDefault, &UbseMtiInterfaceDefault::GetLocalNodeInfo)
        .stubs()
        .with(outBound(localNodeInfo))
        .will(returnValue(UBSE_ERROR));
    ret = GetCurNodeCna(busNodeCnas);
    EXPECT_EQ(ret, UBSE_ERROR);

    GlobalMockObject::verify();
    MOCKER_CPP_VIRTUAL(&mtiDefault, &UbseMtiInterfaceDefault::GetClusterCpuTopo)
        .stubs()
        .with(outBound(topo))
        .will(returnValue(UBSE_OK));
    MOCKER_CPP_VIRTUAL(&mtiDefault, &UbseMtiInterfaceDefault::GetLocalNodeInfo)
        .stubs()
        .with(outBound(localNodeInfo))
        .will(returnValue(UBSE_OK));
    ret = GetCurNodeCna(busNodeCnas);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(busNodeCnas.size(), 2);
}

TEST_F(TestSysSentryModule, GetCurNodeCna_SplitDevNameFail)
{
    auto& mtiInterface = UbseMtiInterface::GetInstance();
    UbseMtiCpuTopoInfoMap topo;
    UbseDevName badDev;
    badDev.devName = "node1";
    topo[badDev] = {.nodeId = 1, .busNodeCna = 0x123, .chipId = ""};
    MOCKER_CPP_VIRTUAL(&mtiInterface, &ubse::adapter_plugins::mti::UbseMtiInterface::GetClusterCpuTopo)
        .stubs()
        .with(outBound(topo))
        .will(returnValue(UBSE_OK));
    UbseMtiNodeInfo localNodeInfo{.nodeId = "1", .eid = ""};
    MOCKER_CPP_VIRTUAL(&mtiInterface, &ubse::adapter_plugins::mti::UbseMtiInterface::GetLocalNodeInfo)
        .stubs()
        .with(outBound(localNodeInfo))
        .will(returnValue(UBSE_OK));
    std::vector<std::string> busNodeCnas;
    auto ret = GetCurNodeCna(busNodeCnas);
    EXPECT_EQ(ret, UBSE_ERROR_AGAIN);
}

TEST_F(TestSysSentryModule, LinkStrings_EmptyResult)
{
    std::string result;
    LinkStrings(result, ";", {"a", "b", "c"});
    EXPECT_EQ(result, "a;b;c");
}

TEST_F(TestSysSentryModule, LinkStrings_SingleItem)
{
    std::string result;
    LinkStrings(result, ",", {"only"});
    EXPECT_EQ(result, "only");
}

TEST_F(TestSysSentryModule, LinkStrings_EmptyList)
{
    std::string result = "existing";
    LinkStrings(result, ";", {});
    EXPECT_EQ(result, "existing");
}

TEST_F(TestSysSentryModule, ProcessEids_DevNameSplitFail)
{
    UbseMtiIouInfo iou{"1", "1", ""};
    UbseMtiEidGroup info{.primaryEid = "eid1"};
    std::map<UbseMtiIouInfo, UbseMtiEidGroup> socketInfoMap = {{iou, info}};
    std::unordered_map<std::string, std::vector<std::string>> eids;
    std::vector<std::string> eidGroup;

    auto ret = ProcessEids(socketInfoMap, "1", eids, eidGroup);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestSysSentryModule, ProcessEids_SingleNode)
{
    UbseMtiIouInfo dev1{"1", "1", ""};
    UbseMtiIouInfo dev2{"1", "2", ""};
    UbseMtiEidGroup info1{.primaryEid = "eid_a"};
    UbseMtiEidGroup info2{.primaryEid = "eid_b"};
    std::map<UbseMtiIouInfo, UbseMtiEidGroup> socketInfoMap = {{dev1, info1}, {dev2, info2}};
    std::unordered_map<std::string, std::vector<std::string>> eids;
    std::vector<std::string> eidGroup;

    auto ret = ProcessEids(socketInfoMap, "1", eids, eidGroup);
    EXPECT_EQ(ret, UBSE_OK);
    ASSERT_EQ(eidGroup.size(), 2);
    EXPECT_EQ(eidGroup[0], "eid_a");
    EXPECT_EQ(eidGroup[1], "eid_b");
}

TEST_F(TestSysSentryModule, ProcessEids_MultiNodeWithMerge)
{
    UbseMtiIouInfo dev1_1{"1", "1", ""};
    UbseMtiIouInfo dev2_1{"2", "1", ""};
    UbseMtiEidGroup info1{.primaryEid = "eid_a"};
    UbseMtiEidGroup info2{.primaryEid = "eid_b"};
    std::map<UbseMtiIouInfo, UbseMtiEidGroup> socketInfoMap = {{dev1_1, info1}, {dev2_1, info2}};
    std::unordered_map<std::string, std::vector<std::string>> eids;
    std::vector<std::string> eidGroup;

    auto ret = ProcessEids(socketInfoMap, "1", eids, eidGroup);
    EXPECT_EQ(ret, UBSE_OK);
    ASSERT_EQ(eidGroup.size(), 1);
    EXPECT_NE(eidGroup[0].find("eid_a"), std::string::npos);
    EXPECT_NE(eidGroup[0].find("eid_b"), std::string::npos);
}

TEST_F(TestSysSentryModule, ProcessEids_DuplicateEidSkipped)
{
    UbseMtiIouInfo dev1_1{"1", "1", ""};
    UbseMtiIouInfo dev1_2{"1", "2", ""};
    UbseMtiIouInfo dev2_1{"2", "1", ""};
    UbseMtiEidGroup info1{.primaryEid = "eid_a"};
    UbseMtiEidGroup info2{.primaryEid = "eid_b"};
    UbseMtiEidGroup info3{.primaryEid = "eid_a"};
    std::map<UbseMtiIouInfo, UbseMtiEidGroup> socketInfoMap = {{dev1_1, info1}, {dev1_2, info2}, {dev2_1, info3}};
    std::unordered_map<std::string, std::vector<std::string>> eids;
    std::vector<std::string> eidGroup;

    auto ret = ProcessEids(socketInfoMap, "1", eids, eidGroup);
    EXPECT_EQ(ret, UBSE_OK);
    ASSERT_EQ(eidGroup.size(), 2);
    EXPECT_EQ(eidGroup[0], "eid_a");
    EXPECT_EQ(eidGroup[1], "eid_b");
}

TEST_F(TestSysSentryModule, ProcessEids_EmptyEidSkipped)
{
    UbseMtiIouInfo dev1_1{"1", "1", ""};
    UbseMtiIouInfo dev2_1{"2", "1", ""};
    UbseMtiEidGroup info1{.primaryEid = "eid_a"};
    UbseMtiEidGroup info2{.primaryEid = ""};
    std::map<UbseMtiIouInfo, UbseMtiEidGroup> socketInfoMap = {{dev1_1, info1}, {dev2_1, info2}};
    std::unordered_map<std::string, std::vector<std::string>> eids;
    std::vector<std::string> eidGroup;

    auto ret = ProcessEids(socketInfoMap, "1", eids, eidGroup);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestSysSentryModule, ProcessEids_NodeCountMismatch)
{
    UbseMtiIouInfo dev1_1{"1", "1", ""};
    UbseMtiIouInfo dev1_2{"1", "2", ""};
    UbseMtiIouInfo dev2_1{"2", "1", ""};
    UbseMtiEidGroup info1{.primaryEid = "eid1"};
    UbseMtiEidGroup info2{.primaryEid = "eid2"};
    UbseMtiEidGroup info3{.primaryEid = "eid3"};
    std::map<UbseMtiIouInfo, UbseMtiEidGroup> socketInfoMap = {{dev1_1, info1}, {dev1_2, info2}, {dev2_1, info3}};
    std::unordered_map<std::string, std::vector<std::string>> eids;
    std::vector<std::string> eidGroup;

    auto ret = ProcessEids(socketInfoMap, "1", eids, eidGroup);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestSysSentryModule, ProcessEids_RemoteNodeMoreEids)
{
    UbseMtiIouInfo dev1_1{"1", "1", ""};
    UbseMtiIouInfo dev2_1{"2", "1", ""};
    UbseMtiIouInfo dev2_2{"2", "2", ""};
    UbseMtiEidGroup info1{.primaryEid = "eid1"};
    UbseMtiEidGroup info2{.primaryEid = "eid2"};
    UbseMtiEidGroup info3{.primaryEid = "eid3"};
    std::map<UbseMtiIouInfo, UbseMtiEidGroup> socketInfoMap = {{dev1_1, info1}, {dev2_1, info2}, {dev2_2, info3}};
    std::unordered_map<std::string, std::vector<std::string>> eids;
    std::vector<std::string> eidGroup;

    auto ret = ProcessEids(socketInfoMap, "1", eids, eidGroup);
    EXPECT_EQ(ret, UBSE_OK);
    ASSERT_EQ(eidGroup.size(), 2);
    EXPECT_EQ(eidGroup[0], "eid1,eid2");
    EXPECT_EQ(eidGroup[1], "eid3");
}

static UbseResult StubGetEidsOk(std::string& clientEid, std::string& serverEids)
{
    clientEid = "client_eid";
    serverEids = "server_eid";
    return UBSE_OK;
}

static UbseResult StubGetEidsQuote(std::string& clientEid, std::string& serverEids)
{
    clientEid = "client\"eid";
    serverEids = "server_eid";
    return UBSE_OK;
}

static UbseResult StubGetCurNodeCnaOk(std::vector<std::string>& busNodeCnas)
{
    busNodeCnas.push_back("1");
    return UBSE_OK;
}

static UbseResult StubGetAllNodeCnasOk(std::vector<std::string>& allNodeCnas)
{
    allNodeCnas = {"1", "2"};
    return UBSE_OK;
}

TEST_F(TestSysSentryModule, SetSysSentryFaultReporter_GetEidsFails)
{
    MOCKER_CPP(GetEids).stubs().will(returnValue(UBSE_ERROR));
    auto ret = SetSysSentryFaultReporter();
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestSysSentryModule, SetSysSentryFaultReporter_EidContainsQuote)
{
    MOCKER_CPP(GetEids).stubs().will(invoke(StubGetEidsQuote));
    auto ret = SetSysSentryFaultReporter();
    EXPECT_EQ(ret, UBSE_ERROR_INVAL);
}

TEST_F(TestSysSentryModule, SetSysSentryFaultReporter_CurCnaFails)
{
    // CNA是寻址身份，获取失败时必须报错，禁止兜底写死"1"
    MOCKER_CPP(GetEids).stubs().will(invoke(StubGetEidsOk));
    MOCKER_CPP(GetCurNodeCna).stubs().will(returnValue(UBSE_ERROR_AGAIN));
    auto ret = SetSysSentryFaultReporter();
    EXPECT_EQ(ret, UBSE_RAS_ERROR_SET_SENTRY_REPORTER);
}

TEST_F(TestSysSentryModule, SetSysSentryFaultReporter_AllCnasFails)
{
    MOCKER_CPP(GetEids).stubs().will(invoke(StubGetEidsOk));
    MOCKER_CPP(GetCurNodeCna).stubs().will(invoke(StubGetCurNodeCnaOk));
    MOCKER_CPP(GetAllNodeCnas).stubs().will(returnValue(UBSE_ERROR_AGAIN));
    auto ret = SetSysSentryFaultReporter();
    EXPECT_EQ(ret, UBSE_RAS_ERROR_SET_SENTRY_REPORTER);
}

TEST_F(TestSysSentryModule, SetSysSentryFaultReporter_ExecFails)
{
    MOCKER_CPP(GetEids).stubs().will(invoke(StubGetEidsOk));
    MOCKER_CPP(GetCurNodeCna).stubs().will(invoke(StubGetCurNodeCnaOk));
    MOCKER_CPP(GetAllNodeCnas).stubs().will(invoke(StubGetAllNodeCnasOk));
    MOCKER_CPP(&ubse::utils::UbseOsUtil::Exec).stubs().will(returnValue(UBSE_ERROR));
    auto ret = SetSysSentryFaultReporter();
    EXPECT_EQ(ret, UBSE_RAS_ERROR_SET_SENTRY_REPORTER);
}

TEST_F(TestSysSentryModule, SetSysSentryFaultReporter_Success)
{
    MOCKER_CPP(GetEids).stubs().will(invoke(StubGetEidsOk));
    MOCKER_CPP(GetCurNodeCna).stubs().will(invoke(StubGetCurNodeCnaOk));
    MOCKER_CPP(GetAllNodeCnas).stubs().will(invoke(StubGetAllNodeCnasOk));
    MOCKER_CPP(&ubse::utils::UbseOsUtil::Exec).stubs().will(returnValue(UBSE_OK));
    auto ret = SetSysSentryFaultReporter();
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestSysSentryModule, GetAllNodeCnas_WhenNodesEmpty)
{
    // GetClusterIpList失败（expectNodeCount=0，不进入等待）且集群节点信息为空
    // → 返回错误，由配置重试机制兜底
    std::vector<std::string> emptyIps;
    auto& mtiInterface = UbseMtiInterface::GetInstance();
    MOCKER_CPP_VIRTUAL(&mtiInterface, &ubse::adapter_plugins::mti::UbseMtiInterface::GetClusterIpList)
        .stubs()
        .with(outBound(emptyIps))
        .will(returnValue(UBSE_ERROR));
    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> emptyNodes;
    MOCKER_CPP(&ubse::nodeController::UbseNodeController::GetAllNodes).stubs().will(returnValue(emptyNodes));
    std::vector<std::string> allNodeCnas;
    auto ret = GetAllNodeCnas(allNodeCnas);
    EXPECT_EQ(ret, UBSE_ERROR_AGAIN);
}

TEST_F(TestSysSentryModule, GetAllNodeCnas_Success)
{
    // 全集群CNA收集：节点数达到预期（首次检查即同步完成，不触发等待），同CNA去重
    std::vector<std::string> clusterIps{"10.0.0.1", "10.0.0.2"};
    auto& mtiInterface = UbseMtiInterface::GetInstance();
    MOCKER_CPP_VIRTUAL(&mtiInterface, &ubse::adapter_plugins::mti::UbseMtiInterface::GetClusterIpList)
        .stubs()
        .with(outBound(clusterIps))
        .will(returnValue(UBSE_OK));
    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodes;
    ubse::nodeController::UbseNodeInfo node1{};
    node1.nodeId = "1";
    ubse::nodeController::UbseCpuInfo cpu1{};
    cpu1.busNodeCna = 0x123;
    ubse::nodeController::UbseCpuInfo cpu2{};
    cpu2.busNodeCna = 0x123;
    node1.cpuInfos[ubse::nodeController::UbseCpuLocation{"1", 1}] = cpu1;
    node1.cpuInfos[ubse::nodeController::UbseCpuLocation{"1", 2}] = cpu2;
    ubse::nodeController::UbseNodeInfo node2{};
    node2.nodeId = "2";
    ubse::nodeController::UbseCpuInfo cpu3{};
    cpu3.busNodeCna = 0x456;
    node2.cpuInfos[ubse::nodeController::UbseCpuLocation{"2", 1}] = cpu3;
    nodes["1"] = node1;
    nodes["2"] = node2;
    MOCKER_CPP(&ubse::nodeController::UbseNodeController::GetAllNodes).stubs().will(returnValue(nodes));
    std::vector<std::string> allNodeCnas;
    auto ret = GetAllNodeCnas(allNodeCnas);
    EXPECT_EQ(ret, UBSE_OK);
    std::vector<std::string> expected{"1110", "291"}; // 0x123=291, 0x456=1110，set去重且按字典序排序
    EXPECT_EQ(allNodeCnas, expected);
}

TEST_F(TestSysSentryModule, GetAllNodeCnas_RetryThenConverge)
{
    // 集群节点信息同步滞后：首轮nodeCount不足触发等待重试，第二轮同步完成收敛
    // 注：重试耗尽仍不齐的partial降级路径全程需真实sleep约20s，不纳入UT（靠环境实测覆盖）
    std::vector<std::string> clusterIps{"10.0.0.1", "10.0.0.2"};
    auto& mtiInterface = UbseMtiInterface::GetInstance();
    MOCKER_CPP_VIRTUAL(&mtiInterface, &ubse::adapter_plugins::mti::UbseMtiInterface::GetClusterIpList)
        .stubs()
        .with(outBound(clusterIps))
        .will(returnValue(UBSE_OK));
    // 首轮仅节点1同步完成，第二轮节点2上报齐全
    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodes1;
    ubse::nodeController::UbseNodeInfo node1{};
    node1.nodeId = "1";
    ubse::nodeController::UbseCpuInfo cpu1{};
    cpu1.busNodeCna = 0x123;
    node1.cpuInfos[ubse::nodeController::UbseCpuLocation{"1", 1}] = cpu1;
    nodes1["1"] = node1;
    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodes2;
    ubse::nodeController::UbseNodeInfo node2{};
    node2.nodeId = "2";
    ubse::nodeController::UbseCpuInfo cpu2{};
    cpu2.busNodeCna = 0x456;
    node2.cpuInfos[ubse::nodeController::UbseCpuLocation{"2", 1}] = cpu2;
    nodes2["1"] = node1;
    nodes2["2"] = node2;
    MOCKER_CPP(&ubse::nodeController::UbseNodeController::GetAllNodes).stubs().will(returnObjectList(nodes1, nodes2));
    std::vector<std::string> allNodeCnas;
    auto ret = GetAllNodeCnas(allNodeCnas);
    EXPECT_EQ(ret, UBSE_OK);
    std::vector<std::string> expected{"1110", "291"};
    EXPECT_EQ(allNodeCnas, expected);
}

} // namespace syssentry::ut
