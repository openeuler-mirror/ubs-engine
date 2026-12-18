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

#include "test_ubse_mem_controller_ledger.h"

#include <mockcpp/ProcStub.h>
#include <ubse_node.h>
#include <map>
#include <unordered_map>

#include <mockcpp/mockcpp.hpp>

#include "ubse_conf.h"
#include "ubse_conf_module.h"
#include "ubse_context.h"
#include "ubse_election_module.h"
#include "ubse_error.h"
#include "ubse_lcne_module.h"
#include "ubse_mem_agent_task_manager.h"
#include "ubse_mem_controller_ledger.h"
#include "ubse_mem_controller_msg.h"
#include "ubse_mem_debt_info.h"
#include "ubse_mem_decoder_utils.h"
#include "ubse_mem_util.h"
#include "adapter_plugins/mti/ubse_mti_interface.h"
#include "debt/ubse_mem_debt_ledger.h"
#include "ubse_mem_controller_ledger.cpp"

// 用于mock的全局变量
std::map<std::string, ubse::nodeController::PhysicalLink> g_mockLinkInfos;

// mock UbseGetDirConnectInfo函数 - 正常情况
std::map<std::string, ubse::nodeController::PhysicalLink> MockUbseGetDirConnectInfo_Normal()
{
    std::map<std::string, ubse::nodeController::PhysicalLink> linkInfos;
    ubse::nodeController::PhysicalLink link1;
    link1.slotId = 1;
    link1.chipId = 0;
    link1.portId = 1;
    link1.interfaceName = "eth0";
    linkInfos["link1"] = link1;

    ubse::nodeController::PhysicalLink link2;
    link2.slotId = 2;
    link2.chipId = 1;
    link2.portId = 2;
    link2.interfaceName = "eth1";
    linkInfos["link2"] = link2;

    return linkInfos;
}

namespace ubse::mem_controller::ut {
using namespace ubse::mem::controller;
using namespace ubse::mem::controller::debt;
using namespace ubse::mem::def;
using namespace nodeController;
using namespace ubse::mem::util;
using namespace ubse::context;
using namespace ubse::config;
using namespace ubse::election;

template <typename T>
void PutDebtObj(const std::string& nodeId, const std::string& key, const T& obj)
{
    UbseMemDebtLedger::GetInstance().GetDebtMap<T>().PutResource(nodeId, key, std::make_shared<T>(obj));
}

template <typename T>
std::shared_ptr<const T> GetDebtObj(const std::string& nodeId, const std::string& key)
{
    return UbseMemDebtLedger::GetInstance().GetDebtMap<T>().GetResource(nodeId, key);
}

void TestUbseMemControllerLedger::SetUp()
{
    Test::SetUp();
    NodeMemDebtInfo debt1{{{"name", UbseMemFdBorrowImportObj{}}},    {{"name", UbseMemFdBorrowExportObj{}}},
                          {{"name", UbseMemNumaBorrowImportObj{}}},  {{"name", UbseMemNumaBorrowExportObj{}}},
                          {{"name", UbseMemShareBorrowImportObj{}}}, {{"name", UbseMemShareBorrowExportObj{}}},
                          {{"name", UbseMemAddrBorrowImportObj{}}},  {{"name", UbseMemAddrBorrowExportObj{}}}};
    mockDebtMap["1"] = debt1;
}
void TestUbseMemControllerLedger::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestUbseMemControllerLedger, HandleClean)
{
    GTEST_SKIP();
    MOCKER(&CleanShmTimer).stubs().will(returnValue(true));
    const std::vector<UbseMemShareBorrowExportObj> originalToClean;
    EXPECT_NO_THROW(HandleClean(originalToClean));
}

TEST_F(TestUbseMemControllerLedger, GetLedgerByNodeId)
{
    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    const NodeMemDebtInfo masterDebtInfo;
    const UbseRoleInfo nodeInfo1{"node1", "master", 0};
    const std::string targetNodeId;

    MOCKER(&GetCurNodeId).stubs().will(returnValue(std::string{"node1"}));
    MOCKER(&CollectLedge).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
    EXPECT_NO_THROW(GetLedgerByNodeId(allDebtInfoMap, masterDebtInfo, nodeInfo1.nodeId, targetNodeId));
    const UbseRoleInfo nodeInfo2{"node2", "master", 0};
    EXPECT_NO_THROW(GetLedgerByNodeId(allDebtInfoMap, masterDebtInfo, nodeInfo2.nodeId, targetNodeId));
}

TEST_F(TestUbseMemControllerLedger, MasterDiffAddrExportHandler)
{
    const std::string nodeId = "node1";
    std::vector<UbseMemAddrBorrowExportObj> objs;
    UbseMemAddrBorrowExportObj obj;
    objs.push_back(obj);
    EXPECT_EQ(MasterDiffAddrExportHandler(nodeId, objs), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, MasterDiffAddrImportHandler)
{
    const std::string nodeId = "node1";
    std::vector<UbseMemAddrBorrowImportObj> objs;
    UbseMemAddrBorrowImportObj obj;
    objs.push_back(obj);
    EXPECT_EQ(MasterDiffAddrImportHandler(nodeId, objs), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, MasterDiffShareExportHandler)
{
    const std::string nodeId = "node1";
    std::vector<UbseMemShareBorrowExportObj> objs;
    UbseMemShareBorrowExportObj obj;
    objs.push_back(obj);
    EXPECT_EQ(MasterDiffShareExportHandler(nodeId, objs), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, MasterDiffShareImportHandler)
{
    const std::string nodeId = "node1";
    std::vector<UbseMemShareBorrowImportObj> objs;
    UbseMemShareBorrowImportObj obj;
    objs.push_back(obj);
    EXPECT_EQ(MasterDiffShareImportHandler(nodeId, objs), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, HandleLocalFdImport)
{
    UbseMemFdBorrowExportObj obj;
    obj.req.name = "test1";
    const std::string importNodeId = "node1";
    NodeMemDebtInfoMap nodeMemDebtInfoMap;
    NodeMemDebtInfo debtInfo;
    UbseMemFdBorrowImportObj importObj{};
    importObj.req.name = "test1";
    importObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
    debtInfo.fdImportObjMap[obj.req.name] = importObj;

    EXPECT_NO_THROW(HandleLocalFdImport(obj, importNodeId, nodeMemDebtInfoMap));
    nodeMemDebtInfoMap[importNodeId] = debtInfo;
    EXPECT_NO_THROW(HandleLocalFdImport(obj, importNodeId, nodeMemDebtInfoMap));
}

TEST_F(TestUbseMemControllerLedger, HandleRemoteFdImport)
{
    UbseMemFdBorrowExportObj obj;
    obj.req.name = "test1";
    NodeMemDebtInfoMap nodeMemDebtInfoMap;

    std::string exportId;
    std::string importNodeId = "node1";
    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    ubse::nodeController::UbseNodeInfo nodeInfoFault;
    nodeInfoFault.nodeId = "node1";
    nodeInfoFault.clusterState = UbseNodeClusterState::UBSE_NODE_FAULT;
    ubse::nodeController::UbseNodeInfo nodeInfoWorking;
    nodeInfoWorking.nodeId = "node1";
    nodeInfoWorking.clusterState = UbseNodeClusterState::UBSE_NODE_WORKING;
    MOCKER(&UbseNodeController::GetNodeById)
        .stubs()
        .will(returnValue(nodeInfoFault))
        .then(returnValue(nodeInfoWorking));

    EXPECT_NO_THROW(HandleRemoteFdImport(obj, exportId, importNodeId, nodeMemDebtInfoMap, allDebtInfoMap));

    UbseMemFdBorrowImportObj fdInfo;
    fdInfo.req.name = "test1";
    fdInfo.status.state = UbseMemState::UBSE_MEM_IMPORT_DESTROYED;
    MOCKER(&QueryFdImportObj)
        .stubs()
        .with(any(), any(), outBound(fdInfo), any())
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    EXPECT_NO_THROW(HandleRemoteFdImport(obj, exportId, importNodeId, nodeMemDebtInfoMap, allDebtInfoMap));
    EXPECT_NO_THROW(HandleRemoteFdImport(obj, exportId, importNodeId, nodeMemDebtInfoMap, allDebtInfoMap));
}

TEST_F(TestUbseMemControllerLedger, HandleRemoteFdImportEmpty)
{
    UbseMemFdBorrowExportObj obj;
    obj.req.name = "test1";
    NodeMemDebtInfoMap nodeMemDebtInfoMap;

    std::string exportId;
    std::string importNodeId = "node1";
    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    ubse::nodeController::UbseNodeInfo nodeInfo;
    MOCKER(&UbseNodeController::GetNodeById).stubs().will(returnValue(nodeInfo));
    UbseMemFdBorrowImportObj fdInfo;
    MOCKER(&QueryFdImportObj).stubs().with(any(), any(), outBound(fdInfo), any()).will(returnValue(UBSE_OK));
    EXPECT_NO_THROW(HandleRemoteFdImport(obj, exportId, importNodeId, nodeMemDebtInfoMap, allDebtInfoMap));
}

TEST_F(TestUbseMemControllerLedger, HandleLocalNumaImport)
{
    UbseMemNumaBorrowExportObj obj;
    obj.req.name = "test1";
    const std::string importNodeId = "node1";
    NodeMemDebtInfoMap nodeMemDebtInfoMap;
    NodeMemDebtInfo debtInfo;
    UbseMemNumaBorrowImportObj importObj{};
    importObj.req.name = "test1";
    importObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
    debtInfo.numaImportObjMap[obj.req.name] = importObj;

    EXPECT_NO_THROW(HandleLocalNumaImport(obj, importNodeId, nodeMemDebtInfoMap));
    nodeMemDebtInfoMap[importNodeId] = debtInfo;
    EXPECT_NO_THROW(HandleLocalNumaImport(obj, importNodeId, nodeMemDebtInfoMap));
}

TEST_F(TestUbseMemControllerLedger, HandleRemoteNumaImport)
{
    UbseMemNumaBorrowExportObj obj;
    obj.req.name = "test1";
    NodeMemDebtInfoMap nodeMemDebtInfoMap;

    std::string exportId;
    std::string importNodeId = "node1";
    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    ubse::nodeController::UbseNodeInfo nodeInfoFault;
    nodeInfoFault.nodeId = "node1";
    nodeInfoFault.clusterState = UbseNodeClusterState::UBSE_NODE_FAULT;
    ubse::nodeController::UbseNodeInfo nodeInfoWorking;
    nodeInfoWorking.nodeId = "node1";
    nodeInfoWorking.clusterState = UbseNodeClusterState::UBSE_NODE_WORKING;
    MOCKER(&UbseNodeController::GetNodeById)
        .stubs()
        .will(returnValue(nodeInfoFault))
        .then(returnValue(nodeInfoWorking));

    EXPECT_NO_THROW(HandleRemoteNumaImport(obj, exportId, importNodeId, nodeMemDebtInfoMap, allDebtInfoMap));

    UbseMemNumaBorrowImportObj numaInfo;
    numaInfo.req.name = "test1";
    numaInfo.status.state = UbseMemState::UBSE_MEM_IMPORT_DESTROYED;
    MOCKER(&QueryNumaImportObj)
        .stubs()
        .with(any(), any(), outBound(numaInfo), any())
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    EXPECT_NO_THROW(HandleRemoteNumaImport(obj, exportId, importNodeId, nodeMemDebtInfoMap, allDebtInfoMap));
    EXPECT_NO_THROW(HandleRemoteNumaImport(obj, exportId, importNodeId, nodeMemDebtInfoMap, allDebtInfoMap));
}

TEST_F(TestUbseMemControllerLedger, HandleRemoteNumaImportEmpty)
{
    UbseMemNumaBorrowExportObj obj;
    obj.req.name = "test1";
    NodeMemDebtInfoMap nodeMemDebtInfoMap;

    std::string exportId;
    std::string importNodeId = "node1";
    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    ubse::nodeController::UbseNodeInfo nodeInfo;
    MOCKER(&UbseNodeController::GetNodeById).stubs().will(returnValue(nodeInfo));
    UbseMemNumaBorrowImportObj numaInfo;
    MOCKER(&QueryNumaImportObj).stubs().with(any(), any(), outBound(numaInfo), any()).will(returnValue(UBSE_OK));
    EXPECT_NO_THROW(HandleRemoteNumaImport(obj, exportId, importNodeId, nodeMemDebtInfoMap, allDebtInfoMap));
}

TEST_F(TestUbseMemControllerLedger, HandleLocalAddrImport)
{
    UbseMemAddrBorrowExportObj obj;
    obj.req.name = "test1";
    const std::string importNodeId = "node1";
    NodeMemDebtInfoMap nodeMemDebtInfoMap;
    NodeMemDebtInfo debtInfo;
    UbseMemAddrBorrowImportObj importObj{};
    importObj.req.name = "test1";
    importObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
    debtInfo.addrImportObjMap[obj.req.name] = importObj;

    EXPECT_NO_THROW(HandleLocalAddrImport(obj, importNodeId, nodeMemDebtInfoMap));
    nodeMemDebtInfoMap[importNodeId] = debtInfo;
    EXPECT_NO_THROW(HandleLocalAddrImport(obj, importNodeId, nodeMemDebtInfoMap));
}

TEST_F(TestUbseMemControllerLedger, HandleRemoteAddrImport)
{
    UbseMemAddrBorrowExportObj obj;
    obj.req.name = "test1";
    NodeMemDebtInfoMap nodeMemDebtInfoMap;

    std::string exportId;
    std::string importNodeId = "node1";
    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    ubse::nodeController::UbseNodeInfo nodeInfoFault;
    nodeInfoFault.nodeId = "node1";
    nodeInfoFault.clusterState = UbseNodeClusterState::UBSE_NODE_FAULT;
    ubse::nodeController::UbseNodeInfo nodeInfoWorking;
    nodeInfoWorking.nodeId = "node1";
    nodeInfoWorking.clusterState = UbseNodeClusterState::UBSE_NODE_WORKING;
    MOCKER(&UbseNodeController::GetNodeById)
        .stubs()
        .will(returnValue(nodeInfoFault))
        .then(returnValue(nodeInfoWorking));

    EXPECT_NO_THROW(HandleRemoteAddrImport(obj, exportId, importNodeId, nodeMemDebtInfoMap, allDebtInfoMap));

    UbseMemAddrBorrowImportObj addrInfo;
    addrInfo.req.name = "test1";
    addrInfo.status.state = UbseMemState::UBSE_MEM_IMPORT_DESTROYED;
    MOCKER(&QueryAddrImportObj)
        .stubs()
        .with(any(), any(), outBound(addrInfo), any())
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    EXPECT_NO_THROW(HandleRemoteAddrImport(obj, exportId, importNodeId, nodeMemDebtInfoMap, allDebtInfoMap));
    EXPECT_NO_THROW(HandleRemoteAddrImport(obj, exportId, importNodeId, nodeMemDebtInfoMap, allDebtInfoMap));
}

TEST_F(TestUbseMemControllerLedger, HandleRemoteAddrImportEmpty)
{
    UbseMemAddrBorrowExportObj obj;
    obj.req.name = "test1";
    NodeMemDebtInfoMap nodeMemDebtInfoMap;

    std::string exportId;
    std::string importNodeId = "node1";
    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    ubse::nodeController::UbseNodeInfo nodeInfo;
    MOCKER(&UbseNodeController::GetNodeById).stubs().will(returnValue(nodeInfo));
    UbseMemAddrBorrowImportObj addrInfo;
    MOCKER(&QueryAddrImportObj).stubs().with(any(), any(), outBound(addrInfo), any()).will(returnValue(UBSE_OK));
    EXPECT_NO_THROW(HandleRemoteAddrImport(obj, exportId, importNodeId, nodeMemDebtInfoMap, allDebtInfoMap));
}

TEST_F(TestUbseMemControllerLedger, HandleAgentDiffFdExportWithRemoteImportNode)
{
    UbseMemFdBorrowExportObj obj;
    const std::string nodeId;
    const std::string remoteImportNodeId;
    const std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    ubse::nodeController::UbseNodeInfo nodeInfo;
    nodeInfo.nodeId = "node1";
    nodeInfo.clusterState = UbseNodeClusterState::UBSE_NODE_FAULT;
    MOCKER(&UbseNodeController::GetNodeById).stubs().will(returnValue(nodeInfo));
    EXPECT_NO_THROW(HandleAgentDiffFdExportWithRemoteImportNode(obj, nodeId, remoteImportNodeId, allDebtInfoMap));
    nodeInfo.clusterState = UbseNodeClusterState::UBSE_NODE_WORKING;
    MOCKER(&UbseNodeController::GetNodeById).reset();
    MOCKER(&UbseNodeController::GetNodeById).stubs().will(returnValue(nodeInfo));

    UbseMemFdBorrowImportObj importObj{};
    MOCKER_CPP(&QueryFdImportObj)
        .stubs()
        .with(any(), any(), outBound(importObj))
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    EXPECT_NO_THROW(HandleAgentDiffFdExportWithRemoteImportNode(obj, nodeId, remoteImportNodeId, allDebtInfoMap));
    EXPECT_NO_THROW(HandleAgentDiffFdExportWithRemoteImportNode(obj, nodeId, remoteImportNodeId, allDebtInfoMap));

    MOCKER_CPP(&QueryFdImportObj).reset();
    importObj.req.name = "test1";
    importObj.status.state = UbseMemState::UBSE_MEM_IMPORT_DESTROYED;
    MOCKER_CPP(&QueryFdImportObj).stubs().with(any(), any(), outBound(importObj)).will(returnValue(UBSE_OK));
    EXPECT_NO_THROW(HandleAgentDiffFdExportWithRemoteImportNode(obj, nodeId, remoteImportNodeId, allDebtInfoMap));
}

TEST_F(TestUbseMemControllerLedger, HandleAgentDiffNumaExportWithRemoteImportNode)
{
    UbseMemNumaBorrowExportObj obj;
    const std::string nodeId;
    const std::string remoteImportNodeId;
    const std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    ubse::nodeController::UbseNodeInfo nodeInfo;
    nodeInfo.nodeId = "node1";
    nodeInfo.clusterState = UbseNodeClusterState::UBSE_NODE_FAULT;
    MOCKER(&UbseNodeController::GetNodeById).stubs().will(returnValue(nodeInfo));
    EXPECT_NO_THROW(HandleAgentDiffNumaExportWithRemoteImportNode(obj, nodeId, remoteImportNodeId, allDebtInfoMap));
    nodeInfo.clusterState = UbseNodeClusterState::UBSE_NODE_WORKING;
    MOCKER(&UbseNodeController::GetNodeById).reset();
    MOCKER(&UbseNodeController::GetNodeById).stubs().will(returnValue(nodeInfo));

    UbseMemNumaBorrowImportObj importObj{};
    MOCKER_CPP(&QueryNumaImportObj)
        .stubs()
        .with(any(), any(), outBound(importObj))
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    EXPECT_NO_THROW(HandleAgentDiffNumaExportWithRemoteImportNode(obj, nodeId, remoteImportNodeId, allDebtInfoMap));
    EXPECT_NO_THROW(HandleAgentDiffNumaExportWithRemoteImportNode(obj, nodeId, remoteImportNodeId, allDebtInfoMap));

    MOCKER_CPP(&QueryNumaImportObj).reset();
    importObj.req.name = "test1";
    importObj.status.state = UbseMemState::UBSE_MEM_IMPORT_DESTROYED;
    MOCKER_CPP(&QueryNumaImportObj).stubs().with(any(), any(), outBound(importObj)).will(returnValue(UBSE_OK));
    EXPECT_NO_THROW(HandleAgentDiffNumaExportWithRemoteImportNode(obj, nodeId, remoteImportNodeId, allDebtInfoMap));
}

TEST_F(TestUbseMemControllerLedger, MasterHasRunningOrSuccessfulAddrImport)
{
    NodeMemDebtInfoMap nodeMemDebtInfoMap;
    const std::string importNodeId = "node1";
    const std::string name = "test1";
    EXPECT_FALSE(MasterHasRunningOrSuccessfulAddrImport(nodeMemDebtInfoMap, importNodeId, name));
    NodeMemDebtInfo debtInfo;
    UbseMemAddrBorrowImportObj importObj;
    debtInfo.addrImportObjMap[name] = importObj;
    nodeMemDebtInfoMap[importNodeId] = debtInfo;
    EXPECT_FALSE(MasterHasRunningOrSuccessfulAddrImport(nodeMemDebtInfoMap, importNodeId, name));
    nodeMemDebtInfoMap[importNodeId].addrImportObjMap[name].status.state = UbseMemState::UBSE_MEM_IMPORT_RUNNING;
    EXPECT_TRUE(MasterHasRunningOrSuccessfulAddrImport(nodeMemDebtInfoMap, importNodeId, name));
    nodeMemDebtInfoMap[importNodeId].addrImportObjMap[name].status.state = UBSE_MEM_IMPORT_SUCCESS;
    EXPECT_TRUE(MasterHasRunningOrSuccessfulAddrImport(nodeMemDebtInfoMap, importNodeId, name));
    nodeMemDebtInfoMap[importNodeId].addrImportObjMap[name].status.state = UBSE_MEM_IMPORT_DESTROYED;
    EXPECT_FALSE(MasterHasRunningOrSuccessfulAddrImport(nodeMemDebtInfoMap, importNodeId, name));
}

TEST_F(TestUbseMemControllerLedger, HandleAgentDiffAddrExportWithRemoteImportNode)
{
    UbseMemAddrBorrowExportObj obj;
    const std::string nodeId;
    const std::string remoteImportNodeId;
    const std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    ubse::nodeController::UbseNodeInfo nodeInfo;
    nodeInfo.nodeId = "node1";
    nodeInfo.clusterState = UbseNodeClusterState::UBSE_NODE_FAULT;
    MOCKER(&UbseNodeController::GetNodeById).stubs().will(returnValue(nodeInfo));
    EXPECT_NO_THROW(HandleAgentDiffAddrExportWithRemoteImportNode(obj, nodeId, remoteImportNodeId, allDebtInfoMap));
    nodeInfo.clusterState = UbseNodeClusterState::UBSE_NODE_WORKING;
    MOCKER(&UbseNodeController::GetNodeById).reset();
    MOCKER(&UbseNodeController::GetNodeById).stubs().will(returnValue(nodeInfo));

    UbseMemAddrBorrowImportObj importObj{};
    MOCKER_CPP(&QueryAddrImportObj)
        .stubs()
        .with(any(), any(), outBound(importObj))
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    EXPECT_NO_THROW(HandleAgentDiffAddrExportWithRemoteImportNode(obj, nodeId, remoteImportNodeId, allDebtInfoMap));
    EXPECT_NO_THROW(HandleAgentDiffAddrExportWithRemoteImportNode(obj, nodeId, remoteImportNodeId, allDebtInfoMap));

    MOCKER_CPP(&QueryAddrImportObj).reset();
    importObj.req.name = "test1";
    importObj.status.state = UbseMemState::UBSE_MEM_IMPORT_DESTROYED;
    MOCKER_CPP(&QueryAddrImportObj).stubs().with(any(), any(), outBound(importObj)).will(returnValue(UBSE_OK));
    EXPECT_NO_THROW(HandleAgentDiffAddrExportWithRemoteImportNode(obj, nodeId, remoteImportNodeId, allDebtInfoMap));
}

TEST_F(TestUbseMemControllerLedger, AgentDiffAddrExportHandler)
{
    const std::string nodeId;
    UbseMemAddrBorrowExportObj obj;
    obj.req.importNodeId = "node1";
    std::vector<UbseMemAddrBorrowExportObj> objs;
    objs.push_back(obj);
    EXPECT_EQ(AgentDiffAddrExportHandler(nodeId, objs, mockDebtMap), UBSE_OK);
    std::string importNodeId = "node1";
    MOCKER_CPP(&GetCurNodeId).stubs().will(returnValue(importNodeId));
    EXPECT_EQ(AgentDiffAddrExportHandler(nodeId, objs, mockDebtMap), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, AgentDiffAddrImportHandler)
{
    const std::string nodeId;
    UbseMemAddrBorrowImportObj obj;
    std::vector<UbseMemAddrBorrowImportObj> objs;
    objs.push_back(obj);
    EXPECT_EQ(AgentDiffAddrImportHandler(nodeId, objs), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, AgentDiffShareExportHandler)
{
    const std::string nodeId;
    UbseMemShareBorrowExportObj obj;
    ubse::adapter_plugins::mmi::UbseNodeInfo nodeInfo{0, "node1", "node1", UbseNodeStatus::UBSE_NODE_STATUS_NORMAL};
    obj.req.shmRegion.nodelist.push_back(nodeInfo);
    std::vector<UbseMemShareBorrowExportObj> objs;
    objs.push_back(obj);
    EXPECT_EQ(AgentDiffShareExportHandler(nodeId, objs), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, AgentDiffShareImportHandler)
{
    const std::string nodeId;
    UbseMemShareBorrowImportObj obj;
    ubse::adapter_plugins::mmi::UbseNodeInfo nodeInfo{0, "node1", "node1", UbseNodeStatus::UBSE_NODE_STATUS_NORMAL};
    obj.req.shmRegion.nodelist.push_back(nodeInfo);
    std::vector<UbseMemShareBorrowImportObj> objs;
    objs.push_back(obj);
    EXPECT_EQ(AgentDiffShareImportHandler(nodeId, objs), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, IsProcessExport)
{
    UbseMemState state = UBSE_MEM_EXPORT_RUNNING;
    EXPECT_TRUE(IsProcessExport(state));
}

TEST_F(TestUbseMemControllerLedger, IsFdImportRunningObjExcess)
{
    const std::string nodeId = "node1";
    UbseMemFdBorrowImportObj obj;
    obj.req.name = "test1";
    obj.status.state = UBSE_MEM_EXPORT_DESTROYING;
    EXPECT_TRUE(IsFdImportRunningObjExcess(nodeId, obj));
    obj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    EXPECT_TRUE(IsFdImportRunningObjExcess(nodeId, obj));
    UbseMemDebtNumaInfo numaInfo{"node1", 36, 0};
    obj.algoResult.exportNumaInfos.push_back(numaInfo);
    EXPECT_TRUE(IsFdImportRunningObjExcess(nodeId, obj));
    UbseMemFdBorrowExportObj fdBorrowExportObj;
    fdBorrowExportObj.status.state = UBSE_MEM_EXPORT_DESTROYING;
    fdBorrowExportObj.req.name = "test1";
    std::string key = obj.req.name + "_" + nodeId;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowExportObj>().PutResource("node1", key,
                                                                                        fdBorrowExportObj);
    EXPECT_TRUE(IsFdImportRunningObjExcess(nodeId, obj));
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    fdBorrowExportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowExportObj>().PutResource("node1", key,
                                                                                        fdBorrowExportObj);
    EXPECT_FALSE(IsFdImportRunningObjExcess(nodeId, obj));
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
}

TEST_F(TestUbseMemControllerLedger, IsNumaImportRunningObjExcess)
{
    const std::string nodeId = "node1";
    UbseMemNumaBorrowImportObj obj;
    obj.status.state = UBSE_MEM_EXPORT_DESTROYING;
    EXPECT_TRUE(IsNumaImportRunningObjExcess(nodeId, obj));
    obj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    EXPECT_TRUE(IsNumaImportRunningObjExcess(nodeId, obj));
    UbseMemDebtNumaInfo numaInfo{"node1", 36, 0};
    obj.algoResult.exportNumaInfos.push_back(numaInfo);
    EXPECT_TRUE(IsNumaImportRunningObjExcess(nodeId, obj));
    UbseMemNumaBorrowExportObj numaBorrowExportObj;
    numaBorrowExportObj.status.state = UBSE_MEM_EXPORT_DESTROYING;
    numaBorrowExportObj.req.name = "test1";
    std::string key = obj.req.name + "_" + nodeId;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowExportObj>().PutResource("node1", key,
                                                                                          numaBorrowExportObj);
    EXPECT_TRUE(IsNumaImportRunningObjExcess(nodeId, obj));
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    numaBorrowExportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowExportObj>().PutResource("node1", key,
                                                                                          numaBorrowExportObj);
    EXPECT_FALSE(IsNumaImportRunningObjExcess(nodeId, obj));
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
}

TEST_F(TestUbseMemControllerLedger, IsAddrImportRunningObjExcess)
{
    const std::string nodeId = "node1";
    UbseMemAddrBorrowImportObj obj;
    obj.status.state = UBSE_MEM_EXPORT_DESTROYING;
    EXPECT_TRUE(IsAddrImportRunningObjExcess(nodeId, obj));
    obj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    EXPECT_TRUE(IsAddrImportRunningObjExcess(nodeId, obj));
    UbseMemDebtNumaInfo numaInfo{"node1", 36, 0};
    obj.algoResult.exportNumaInfos.push_back(numaInfo);
    EXPECT_TRUE(IsAddrImportRunningObjExcess(nodeId, obj));
    UbseMemAddrBorrowExportObj numaBorrowExportObj;
    numaBorrowExportObj.status.state = UBSE_MEM_EXPORT_DESTROYING;
    numaBorrowExportObj.req.name = "test1";
    std::string key = obj.req.name + "_" + nodeId;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().PutResource("node1", key,
                                                                                          numaBorrowExportObj);
    EXPECT_TRUE(IsAddrImportRunningObjExcess(nodeId, obj));
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    numaBorrowExportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().PutResource("node1", key,
                                                                                          numaBorrowExportObj);
    EXPECT_FALSE(IsAddrImportRunningObjExcess(nodeId, obj));
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
}

TEST_F(TestUbseMemControllerLedger, MasterRunningFdExportHandler)
{
    std::string nodeId = "node1";
    std::vector<UbseMemFdBorrowExportObj> masterRunningObjs;
    UbseMemFdBorrowExportObj fdBorrowExportObj;
    fdBorrowExportObj.req.name = "test1";
    fdBorrowExportObj.req.importNodeId = "node1";
    masterRunningObjs.push_back(fdBorrowExportObj);
    EXPECT_EQ(MasterRunningFdExportHandler(nodeId, masterRunningObjs), UBSE_OK);

    fdBorrowExportObj.status.state = UBSE_MEM_EXPORT_DESTROYING;
    fdBorrowExportObj.req.name = "test1";
    std::string key = fdBorrowExportObj.req.name + "_" + nodeId;
    PutDebtObj(nodeId, key, fdBorrowExportObj);
    EXPECT_EQ(MasterRunningFdExportHandler(nodeId, masterRunningObjs), UBSE_OK);
    masterRunningObjs[0].status.state = UBSE_MEM_EXPORT_DESTROYING;
    UbseMemFdBorrowExportObj agentObj;
    MOCKER(&QueryFdExport)
        .stubs()
        .with(any(), outBound(agentObj))
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    EXPECT_EQ(MasterRunningFdExportHandler(nodeId, masterRunningObjs), UBSE_OK);
    EXPECT_EQ(MasterRunningFdExportHandler(nodeId, masterRunningObjs), UBSE_OK);
    MOCKER(&QueryFdExport).reset();
    agentObj.req.name = "test1";
    MOCKER(&QueryFdExport).stubs().with(any(), outBound(agentObj)).will(returnValue(UBSE_OK));
    EXPECT_EQ(MasterRunningFdExportHandler(nodeId, masterRunningObjs), UBSE_OK);
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
}

TEST_F(TestUbseMemControllerLedger, MasterRunningFdImportHandler)
{
    const std::string nodeId = "node1";
    std::vector<UbseMemFdBorrowImportObj> masterRunningObjs;
    UbseMemFdBorrowImportObj fdBorrowImportObj;
    fdBorrowImportObj.req.name = "test1";
    fdBorrowImportObj.req.importNodeId = "node1";
    masterRunningObjs.push_back(fdBorrowImportObj);
    EXPECT_EQ(MasterRunningFdImportHandler(nodeId, masterRunningObjs), UBSE_OK);

    fdBorrowImportObj.status.state = UBSE_MEM_EXPORT_RUNNING;
    fdBorrowImportObj.req.name = "test1";
    PutDebtObj(nodeId, fdBorrowImportObj.req.name, fdBorrowImportObj);
    EXPECT_EQ(MasterRunningFdImportHandler(nodeId, masterRunningObjs), UBSE_OK);

    masterRunningObjs[0].status.state = UBSE_MEM_EXPORT_RUNNING;
    MOCKER(&IsFdImportRunningObjExcess).stubs().will(returnValue(true));
    EXPECT_EQ(MasterRunningFdImportHandler(nodeId, masterRunningObjs), UBSE_OK);

    masterRunningObjs[0].status.state = UBSE_MEM_EXPORT_SUCCESS;
    UbseMemFdBorrowImportObj agentObj{};
    MOCKER(&QueryFdImport)
        .stubs()
        .with(any(), outBound(agentObj))
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    fdBorrowImportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    PutDebtObj(nodeId, fdBorrowImportObj.req.name, fdBorrowImportObj);
    EXPECT_EQ(MasterRunningFdImportHandler(nodeId, masterRunningObjs), UBSE_OK);
    EXPECT_EQ(MasterRunningFdImportHandler(nodeId, masterRunningObjs), UBSE_OK);
    MOCKER(&QueryFdImport).reset();
    agentObj.req.name = "test1";
    PutDebtObj(nodeId, fdBorrowImportObj.req.name, fdBorrowImportObj);
    MOCKER(&QueryFdImport).stubs().with(any(), outBound(agentObj)).will(returnValue(UBSE_OK));
    EXPECT_EQ(MasterRunningFdImportHandler(nodeId, masterRunningObjs), UBSE_OK);
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
}

TEST_F(TestUbseMemControllerLedger, MasterRunningNumaExportHandler)
{
    std::string nodeId = "node1";
    std::vector<UbseMemNumaBorrowExportObj> masterRunningObjs;
    UbseMemNumaBorrowExportObj numaBorrowExportObj;
    numaBorrowExportObj.req.name = "test1";
    numaBorrowExportObj.req.importNodeId = "node1";
    masterRunningObjs.push_back(numaBorrowExportObj);
    EXPECT_EQ(MasterRunningNumaExportHandler(nodeId, masterRunningObjs), UBSE_OK);

    numaBorrowExportObj.status.state = UBSE_MEM_EXPORT_DESTROYING;
    numaBorrowExportObj.req.name = "test1";
    std::string key = numaBorrowExportObj.req.name + "_" + nodeId;
    PutDebtObj(nodeId, key, numaBorrowExportObj);
    EXPECT_EQ(MasterRunningNumaExportHandler(nodeId, masterRunningObjs), UBSE_OK);
    masterRunningObjs[0].status.state = UBSE_MEM_EXPORT_DESTROYING;
    UbseMemNumaBorrowExportObj agentObj;
    MOCKER(&QueryNumaExport)
        .stubs()
        .with(any(), outBound(agentObj))
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    EXPECT_EQ(MasterRunningNumaExportHandler(nodeId, masterRunningObjs), UBSE_OK);
    EXPECT_EQ(MasterRunningNumaExportHandler(nodeId, masterRunningObjs), UBSE_OK);
    MOCKER(&QueryNumaExport).reset();
    agentObj.req.name = "test1";
    MOCKER(&QueryNumaExport).stubs().with(any(), outBound(agentObj)).will(returnValue(UBSE_OK));
    EXPECT_EQ(MasterRunningNumaExportHandler(nodeId, masterRunningObjs), UBSE_OK);
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
}

TEST_F(TestUbseMemControllerLedger, MasterRunningNumaImportHandler)
{
    const std::string nodeId = "node1";
    std::vector<UbseMemNumaBorrowImportObj> masterRunningObjs;
    UbseMemNumaBorrowImportObj numaBorrowImportObj;
    numaBorrowImportObj.req.name = "test1";
    numaBorrowImportObj.req.importNodeId = "node1";
    masterRunningObjs.push_back(numaBorrowImportObj);
    EXPECT_EQ(MasterRunningNumaImportHandler(nodeId, masterRunningObjs), UBSE_OK);

    numaBorrowImportObj.status.state = UBSE_MEM_EXPORT_RUNNING;
    numaBorrowImportObj.req.name = "test1";
    PutDebtObj(nodeId, numaBorrowImportObj.req.name, numaBorrowImportObj);
    EXPECT_EQ(MasterRunningNumaImportHandler(nodeId, masterRunningObjs), UBSE_OK);

    masterRunningObjs[0].status.state = UBSE_MEM_EXPORT_RUNNING;
    MOCKER(&IsNumaImportRunningObjExcess).stubs().will(returnValue(true));
    EXPECT_EQ(MasterRunningNumaImportHandler(nodeId, masterRunningObjs), UBSE_OK);

    masterRunningObjs[0].status.state = UBSE_MEM_EXPORT_SUCCESS;
    UbseMemNumaBorrowImportObj agentObj{};
    MOCKER(&QueryNumaImport)
        .stubs()
        .with(any(), outBound(agentObj))
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    numaBorrowImportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    PutDebtObj(nodeId, numaBorrowImportObj.req.name, numaBorrowImportObj);
    EXPECT_EQ(MasterRunningNumaImportHandler(nodeId, masterRunningObjs), UBSE_OK);
    EXPECT_EQ(MasterRunningNumaImportHandler(nodeId, masterRunningObjs), UBSE_OK);
    MOCKER(&QueryNumaImport).reset();
    agentObj.req.name = "test1";
    PutDebtObj(nodeId, numaBorrowImportObj.req.name, numaBorrowImportObj);
    MOCKER(&QueryNumaImport).stubs().with(any(), outBound(agentObj)).will(returnValue(UBSE_OK));
    EXPECT_EQ(MasterRunningNumaImportHandler(nodeId, masterRunningObjs), UBSE_OK);
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
}

TEST_F(TestUbseMemControllerLedger, MasterRunningAddrExportHandler)
{
    std::string nodeId = "node1";
    std::vector<UbseMemAddrBorrowExportObj> masterRunningObjs;
    UbseMemAddrBorrowExportObj addrBorrowExportObj;
    addrBorrowExportObj.req.name = "test1";
    addrBorrowExportObj.req.importNodeId = "node1";
    masterRunningObjs.push_back(addrBorrowExportObj);
    EXPECT_EQ(MasterRunningAddrExportHandler(nodeId, masterRunningObjs), UBSE_OK);

    addrBorrowExportObj.status.state = UBSE_MEM_EXPORT_DESTROYING;
    addrBorrowExportObj.req.name = "test1";
    std::string key = addrBorrowExportObj.req.name + "_" + nodeId;
    PutDebtObj(nodeId, key, addrBorrowExportObj);
    EXPECT_EQ(MasterRunningAddrExportHandler(nodeId, masterRunningObjs), UBSE_OK);
    masterRunningObjs[0].status.state = UBSE_MEM_EXPORT_DESTROYING;
    UbseMemAddrBorrowExportObj agentObj;
    MOCKER(&QueryAddrExport)
        .stubs()
        .with(any(), outBound(agentObj))
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    EXPECT_EQ(MasterRunningAddrExportHandler(nodeId, masterRunningObjs), UBSE_OK);
    EXPECT_EQ(MasterRunningAddrExportHandler(nodeId, masterRunningObjs), UBSE_OK);
    MOCKER(&QueryAddrExport).reset();
    agentObj.req.name = "test1";
    MOCKER(&QueryAddrExport).stubs().with(any(), outBound(agentObj)).will(returnValue(UBSE_OK));
    EXPECT_EQ(MasterRunningAddrExportHandler(nodeId, masterRunningObjs), UBSE_OK);
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
}

TEST_F(TestUbseMemControllerLedger, MasterRunningAddrImportHandler)
{
    const std::string nodeId = "node1";
    std::vector<UbseMemAddrBorrowImportObj> masterRunningObjs;
    UbseMemAddrBorrowImportObj addrBorrowImportObj;
    addrBorrowImportObj.req.name = "test1";
    addrBorrowImportObj.req.importNodeId = "node1";
    masterRunningObjs.push_back(addrBorrowImportObj);
    EXPECT_EQ(MasterRunningAddrImportHandler(nodeId, masterRunningObjs), UBSE_OK);

    addrBorrowImportObj.status.state = UBSE_MEM_EXPORT_RUNNING;
    addrBorrowImportObj.req.name = "test1";
    PutDebtObj(nodeId, addrBorrowImportObj.req.name, addrBorrowImportObj);
    EXPECT_EQ(MasterRunningAddrImportHandler(nodeId, masterRunningObjs), UBSE_OK);

    masterRunningObjs[0].status.state = UBSE_MEM_EXPORT_RUNNING;
    MOCKER(&IsNumaImportRunningObjExcess).stubs().will(returnValue(true));
    EXPECT_EQ(MasterRunningAddrImportHandler(nodeId, masterRunningObjs), UBSE_OK);

    masterRunningObjs[0].status.state = UBSE_MEM_EXPORT_SUCCESS;
    UbseMemAddrBorrowImportObj agentObj{};
    MOCKER(&QueryAddrImport)
        .stubs()
        .with(any(), outBound(agentObj))
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    addrBorrowImportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    PutDebtObj(nodeId, addrBorrowImportObj.req.name, addrBorrowImportObj);
    EXPECT_EQ(MasterRunningAddrImportHandler(nodeId, masterRunningObjs), UBSE_OK);
    EXPECT_EQ(MasterRunningAddrImportHandler(nodeId, masterRunningObjs), UBSE_OK);
    MOCKER(&QueryAddrImport).reset();
    agentObj.req.name = "test1";
    PutDebtObj(nodeId, addrBorrowImportObj.req.name, addrBorrowImportObj);
    MOCKER(&QueryAddrImport).stubs().with(any(), outBound(agentObj)).will(returnValue(UBSE_OK));
    EXPECT_EQ(MasterRunningAddrImportHandler(nodeId, masterRunningObjs), UBSE_OK);
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
}

TEST_F(TestUbseMemControllerLedger, MasterRunningShareExportHandler)
{
    std::string nodeId = "node1";
    std::vector<UbseMemShareBorrowExportObj> masterRunningObjs;
    UbseMemShareBorrowExportObj shmBorrowExportObj;
    shmBorrowExportObj.req.name = "test1";
    masterRunningObjs.push_back(shmBorrowExportObj);
    EXPECT_EQ(MasterRunningShareExportHandler(nodeId, masterRunningObjs), UBSE_OK);

    shmBorrowExportObj.status.state = UBSE_MEM_EXPORT_DESTROYING;
    shmBorrowExportObj.req.name = "test1";
    std::string key = shmBorrowExportObj.req.name;
    PutDebtObj(nodeId, key, shmBorrowExportObj);
    EXPECT_EQ(MasterRunningShareExportHandler(nodeId, masterRunningObjs), UBSE_OK);
    masterRunningObjs[0].status.state = UBSE_MEM_EXPORT_DESTROYING;
    UbseMemShareBorrowExportObj agentObj;
    MOCKER(&QueryShareExport)
        .stubs()
        .with(any(), outBound(agentObj))
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    EXPECT_EQ(MasterRunningShareExportHandler(nodeId, masterRunningObjs), UBSE_OK);
    EXPECT_EQ(MasterRunningShareExportHandler(nodeId, masterRunningObjs), UBSE_OK);
    MOCKER(&QueryShareExport).reset();
    agentObj.req.name = "test1";
    MOCKER(&QueryShareExport).stubs().with(any(), outBound(agentObj)).will(returnValue(UBSE_OK));
    EXPECT_EQ(MasterRunningShareExportHandler(nodeId, masterRunningObjs), UBSE_OK);
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
}

TEST_F(TestUbseMemControllerLedger, ExportReconciliationUsesOrdinaryStateHandling)
{
    const std::string name = "retiring_shm";
    const std::string source = "1";
    const std::string target = "2";
    UbseMemShareBorrowExportObj retiring{};
    retiring.req.name = name;
    retiring.status.state = UBSE_MEM_EXPORT_DESTROYING;
    retiring.status.expectState = UBSE_MEM_EXPORT_DESTROYED;
    UbseMemDebtNumaInfo numa{};
    numa.nodeId = source;
    retiring.algoResult.exportNumaInfos = {numa};
    UbseMemObmmInfo block{};
    block.memId = 1001;
    retiring.status.exportObmmInfo = {block};
    PutDebtObj(source, name, retiring);
    auto active = retiring;
    active.algoResult.exportNumaInfos.front().nodeId = target;
    active.status.state = UBSE_MEM_EXPORT_SUCCESS;
    active.status.expectState = UBSE_MEM_EXPORT_SUCCESS;
    PutDebtObj(target, name, active);
    MOCKER(&DeleteShareExport).expects(never());

    for (const auto state : {UBSE_MEM_EXPORT_SUCCESS, UBSE_MEM_EXPORT_DESTROYING}) {
        auto agent = retiring;
        agent.status.state = state;
        MOCKER(&QueryShareExport).stubs().with(any(), outBound(agent)).will(returnValue(UBSE_OK));
        EXPECT_EQ(UBSE_OK, MasterRunningShareExportHandler(source, {retiring}));
        EXPECT_EQ(UBSE_MEM_EXPORT_SUCCESS, GetDebtObj<UbseMemShareBorrowExportObj>(source, name)->status.state);
        const auto indexed =
            UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowExportObj>().GetExportResourceByResId(name);
        ASSERT_NE(nullptr, indexed);
        EXPECT_EQ(source, indexed->algoResult.exportNumaInfos.front().nodeId);
        MOCKER(&QueryShareExport).reset();
    }
    auto replaced = retiring;
    ++replaced.status.exportObmmInfo.front().memId;
    MOCKER(&QueryShareExport).stubs().with(any(), outBound(replaced)).will(returnValue(UBSE_OK));
    EXPECT_EQ(UBSE_OK, MasterRunningShareExportHandler(source, {retiring})); // 不删除身份不匹配的设备。
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
}

TEST_F(TestUbseMemControllerLedger, MasterRunningShareImportHandler)
{
    const std::string nodeId = "node1";
    std::vector<UbseMemShareBorrowImportObj> masterRunningObjs;
    UbseMemShareBorrowImportObj shmBorrowImportObj;
    shmBorrowImportObj.req.name = "test1";
    masterRunningObjs.push_back(shmBorrowImportObj);
    EXPECT_EQ(MasterRunningShareImportHandler(nodeId, masterRunningObjs), UBSE_OK);

    shmBorrowImportObj.status.state = UBSE_MEM_EXPORT_RUNNING;
    shmBorrowImportObj.req.name = "test1";
    PutDebtObj(nodeId, shmBorrowImportObj.req.name, shmBorrowImportObj);
    EXPECT_EQ(MasterRunningShareImportHandler(nodeId, masterRunningObjs), UBSE_OK);

    masterRunningObjs[0].status.state = UBSE_MEM_EXPORT_SUCCESS;
    UbseMemShareBorrowImportObj agentObj{};
    MOCKER(&QueryShareImport)
        .stubs()
        .with(any(), outBound(agentObj))
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    shmBorrowImportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    PutDebtObj(nodeId, shmBorrowImportObj.req.name, shmBorrowImportObj);
    EXPECT_EQ(MasterRunningShareImportHandler(nodeId, masterRunningObjs), UBSE_OK);
    EXPECT_EQ(MasterRunningShareImportHandler(nodeId, masterRunningObjs), UBSE_OK);
    MOCKER(&QueryShareImport).reset();
    agentObj.req.name = "test1";
    PutDebtObj(nodeId, shmBorrowImportObj.req.name, shmBorrowImportObj);
    MOCKER(&QueryShareImport).stubs().with(any(), outBound(agentObj)).will(returnValue(UBSE_OK));
    EXPECT_EQ(MasterRunningShareImportHandler(nodeId, masterRunningObjs), UBSE_OK);
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
}

TEST_F(TestUbseMemControllerLedger, ExecuteShareMemoryClean)
{
    std::vector<UbseMemShareBorrowExportObj> toClean;
    EXPECT_NO_THROW(ExecuteShareMemoryClean(toClean));
    UbseMemShareBorrowExportObj shareBorrowExportObj;
    shareBorrowExportObj.req.name = "test";
    shareBorrowExportObj.algoResult.exportNumaInfos.emplace_back();
    shareBorrowExportObj.algoResult.exportNumaInfos.back().nodeId = "1";
    toClean.push_back(shareBorrowExportObj);
    EXPECT_NO_THROW(ExecuteShareMemoryClean(toClean));
}

TEST_F(TestUbseMemControllerLedger, GetExponentialBackOffSleepTime)
{
    uint32_t count = 1;
    EXPECT_EQ(GetExponentialBackOffSleepTime(count), BASE_SLEEP_TIME * (1 + count));
}

TEST_F(TestUbseMemControllerLedger, LedgerHandler)
{
    GTEST_SKIP();
    nodeController::UbseNodeInfo node;
    node.clusterState = UbseNodeClusterState::UBSE_NODE_INIT;
    EXPECT_EQ(LedgerHandler(node), UBSE_OK);

    node.nodeId = "1";
    node.clusterState = UbseNodeClusterState::UBSE_NODE_SMOOTHING;

    MOCKER(CheckNodeIsMaster).stubs().will(returnValue(true));

    std::string node1Id = "1";
    std::string node2ID = "2";
    MOCKER_CPP(&GetCurNodeId).stubs().will(returnValue(node1Id)).then(returnValue(node2ID));
    MOCKER_CPP(&FdBorrowLedger).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
    MOCKER_CPP(&NumaBorrowLedger).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
    EXPECT_EQ(LedgerHandler(node), UBSE_ERROR);
    MOCKER_CPP(&CollectLedge).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseNodeGetLinkUpNodes).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(LedgerHandler(node), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, MigrationRecoveryWaitsForConfiguredNodeCount)
{
    auto& state = UbseInitLedgerState::GetInstance();
    state.ResetMigrationRecovery(true);
    MOCKER(&CheckNodeIsMaster).stubs().will(returnValue(true));
    using ubse::mti::UbseLcneModule;
    auto lcne = std::make_shared<UbseLcneModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseLcneModule>).stubs().will(returnValue(lcne));
    const std::vector<std::string> ips{"192.0.2.1", "192.0.2.2", "192.0.2.3", "192.0.2.4", "192.0.2.4"};
    MOCKER_CPP(&UbseLcneModule::GetClusterIpList).stubs().will(returnValue(ips));
    std::unordered_map<std::string, nodeController::UbseNodeInfo> nodeMap;
    for (const auto& [nodeId, ip] : std::map<std::string, std::string>{
             {"1", "192.0.2.1"}, {"2", "192.0.2.2"}, {"3", "192.0.2.3"}, {"4", "192.0.2.4"}}) {
        nodeController::UbseNodeInfo info;
        info.nodeId = nodeId;
        info.comIp = ip;
        nodeMap.emplace(nodeId, info);
    }
    MOCKER_CPP(&UbseNodeController::GetAllNodes).stubs().will(returnValue(nodeMap));
    MOCKER(&UbseNodeController::GetStaticNodeInfo).expects(never());
    MOCKER(&UbseNodeGetLinkUpNodes).expects(never());
    MOCKER(&GetExecutor).expects(never());

    nodeController::UbseNodeInfo node;
    node.clusterState = UbseNodeClusterState::UBSE_NODE_WORKING;
    // 本地export先到，远端export/import随后到；静态名单中的旧主仍未完成对账。
    for (const auto& nodeId : {"2", "3", "4"}) {
        node.nodeId = nodeId;
        EXPECT_EQ(UBSE_OK, LedgerHandler(node));
    }
    MOCKER(&GetExecutor).reset();
    MOCKER(&GetExecutor).expects(once()).will(returnValue(UbseTaskExecutorPtr{}));
    node.nodeId = "1";
    EXPECT_EQ(UBSE_OK, LedgerHandler(node));
    state.ResetMigrationRecovery(false);
}

TEST_F(TestUbseMemControllerLedger, MigrationRecoveryKeepsCompletedLedgerUntilInit)
{
    auto& state = UbseInitLedgerState::GetInstance();
    state.ResetMigrationRecovery(true);
    nodeController::UbseNodeInfo node;
    node.nodeId = "1";
    state.SetInitLedgerDone(node.nodeId, true);
    for (const auto status : {UbseNodeClusterState::UBSE_NODE_UNKNOWN, UbseNodeClusterState::UBSE_NODE_FAULT,
                              UbseNodeClusterState::UBSE_NODE_PRE_BMC}) {
        node.clusterState = status;
        EXPECT_EQ(UBSE_OK, LedgerHandler(node));
        EXPECT_TRUE(state.IsInitLedgerDone(node.nodeId));
    }
    EXPECT_EQ(MigrationRecoveryAction::REBUILD_MIGRATION_TASKS, state.TryStartMigrationRecovery(1));
    node.clusterState = UbseNodeClusterState::UBSE_NODE_INIT;
    EXPECT_EQ(UBSE_OK, LedgerHandler(node));
    EXPECT_FALSE(state.IsInitLedgerDone(node.nodeId));
    state.ResetMigrationRecovery(false);
}

TEST_F(TestUbseMemControllerLedger, MigrationRecoverySkipsWithoutShmSupport)
{
    auto& state = UbseInitLedgerState::GetInstance();
    MOCKER(&CheckNodeIsMaster).stubs().will(returnValue(true));
    MOCKER(&config::UbseIsMemShareSupported).stubs().will(returnValue(false));
    MOCKER(&UbseNodeController::GetStaticNodeInfo).expects(never());
    using ubse::mti::UbseLcneModule;
    auto lcne = std::make_shared<UbseLcneModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseLcneModule>).stubs().will(returnValue(lcne));
    MOCKER_CPP(&UbseLcneModule::GetClusterIpList).stubs().will(returnValue(std::vector<std::string>{}));
    MOCKER(&GetExecutor).expects(never());
    nodeController::UbseNodeInfo node;
    node.nodeId = "2";
    node.clusterState = UbseNodeClusterState::UBSE_NODE_WORKING;
    state.ResetMigrationRecovery(true);
    // 未启用共享内存时无需恢复扫描，直接标记恢复完成，不阻塞迁移API的对账判定。
    EXPECT_EQ(UBSE_OK, LedgerHandler(node));
    EXPECT_TRUE(state.IsMigrationRecoveryCompleted());
    state.ResetMigrationRecovery(false);
}

TEST_F(TestUbseMemControllerLedger, MigrationRecoveryWaitsForValidClusterIpList)
{
    auto& state = UbseInitLedgerState::GetInstance();
    state.ResetMigrationRecovery(true);
    MOCKER(&CheckNodeIsMaster).stubs().will(returnValue(true));
    using ubse::mti::UbseLcneModule;
    auto lcne = std::make_shared<UbseLcneModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseLcneModule>).stubs().will(returnValue(lcne));
    MOCKER_CPP(&UbseLcneModule::GetClusterIpList).stubs().will(returnValue(std::vector<std::string>{}));
    MOCKER_CPP(&UbseNodeController::GetAllNodes)
        .stubs()
        .will(returnValue(std::unordered_map<std::string, nodeController::UbseNodeInfo>{}));
    MOCKER(&config::UbseIsMemShareSupported).stubs().will(returnValue(true));
    MOCKER(&GetExecutor).expects(never());

    nodeController::UbseNodeInfo node;
    node.nodeId = "2";
    node.clusterState = UbseNodeClusterState::UBSE_NODE_WORKING;
    EXPECT_EQ(UBSE_OK, LedgerHandler(node)); // 支持共享内存，空集群列表无效。
    EXPECT_FALSE(state.IsMigrationRecoveryCompleted());
    EXPECT_EQ(MigrationRecoveryAction::REBUILD_MIGRATION_TASKS, state.TryStartMigrationRecovery(1));
    state.ResetMigrationRecovery(false);
}

TEST_F(TestUbseMemControllerLedger, MigrationRecoveryWaitsUntilExpectedCountReached)
{
    auto& state = UbseInitLedgerState::GetInstance();
    state.ResetMigrationRecovery(true);
    MOCKER(&CheckNodeIsMaster).stubs().will(returnValue(true));
    using ubse::mti::UbseLcneModule;
    auto lcne = std::make_shared<UbseLcneModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseLcneModule>).stubs().will(returnValue(lcne));
    // 集群期望 3 个节点，仅 2 个节点完成对账：按数量判定未达标，不启动恢复扫描。
    const std::vector<std::string> ips{"192.0.2.1", "192.0.2.2", "192.0.2.3"};
    MOCKER_CPP(&UbseLcneModule::GetClusterIpList).stubs().will(returnValue(ips));
    MOCKER(&GetExecutor).expects(never());

    nodeController::UbseNodeInfo node;
    node.clusterState = UbseNodeClusterState::UBSE_NODE_WORKING;
    for (const auto& nodeId : {"2", "3"}) {
        node.nodeId = nodeId;
        EXPECT_EQ(UBSE_OK, LedgerHandler(node));
    }
    state.ResetMigrationRecovery(false);
}

TEST_F(TestUbseMemControllerLedger, FdBorrowLedger)
{
    std::string nodeId = "1";
    NodeMemDebtInfo masterDebtInfo{};
    NodeMemDebtInfo agentDebtInfo{};
    MOCKER_CPP(&MasterDiffFdExportHandler).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
    MOCKER_CPP(&MasterDiffFdImportHandler).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&BothFdExportHandler).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&AgentDiffFdExportHandler).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&AgentDiffFdImportHandler).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(FdBorrowLedger(nodeId, masterDebtInfo, agentDebtInfo, mockDebtMap), UBSE_ERROR);
    EXPECT_EQ(FdBorrowLedger(nodeId, masterDebtInfo, agentDebtInfo, mockDebtMap), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, NumaBorrowLedger)
{
    std::string nodeId = "1";
    NodeMemDebtInfo masterDebtInfo{};
    NodeMemDebtInfo agentDebtInfo{};
    MOCKER_CPP(&MasterDiffNumaExportHandler).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
    MOCKER_CPP(&MasterDiffNumaImportHandler).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&BothNumaExportHandler).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&AgentDiffNumaExportHandler).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&AgentDiffNumaImportHandler).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(NumaBorrowLedger(nodeId, masterDebtInfo, agentDebtInfo, mockDebtMap), UBSE_ERROR);
    EXPECT_EQ(NumaBorrowLedger(nodeId, masterDebtInfo, agentDebtInfo, mockDebtMap), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, MasterDiffFdExportHandler)
{
    std::string nodeId = "1";
    std::vector<UbseMemFdBorrowExportObj> objs{};
    UbseMemFdBorrowExportObj obj1{};
    obj1.status.state = UBSE_MEM_EXPORT_DESTROYED;
    objs.emplace_back(obj1);
    UbseMemFdBorrowExportObj obj2{};
    obj2.status.state = UBSE_MEM_STATE_INIT;
    objs.emplace_back(obj2);
    MOCKER_CPP(&AddFdExport).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(MasterDiffFdExportHandler(nodeId, objs), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, MasterDiffFdImportHandler)
{
    std::string nodeId = "1";
    std::vector<UbseMemFdBorrowImportObj> objs{};
    UbseMemFdBorrowImportObj obj1{};
    obj1.status.state = UBSE_MEM_IMPORT_DESTROYED;
    objs.emplace_back(obj1);
    UbseMemFdBorrowImportObj obj2{};
    obj2.status.state = UBSE_MEM_STATE_INIT;
    objs.emplace_back(obj2);
    MOCKER_CPP(&AddFdImport).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(MasterDiffFdImportHandler(nodeId, objs), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, MasterDiffNumaExportHandler)
{
    std::string nodeId = "1";
    std::vector<UbseMemNumaBorrowExportObj> objs{};
    UbseMemNumaBorrowExportObj obj1{};
    obj1.status.state = UBSE_MEM_EXPORT_DESTROYED;
    objs.emplace_back(obj1);
    UbseMemNumaBorrowExportObj obj2{};
    obj2.status.state = UBSE_MEM_STATE_INIT;
    objs.emplace_back(obj2);
    MOCKER_CPP(&AddNumaExport).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(MasterDiffNumaExportHandler(nodeId, objs), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, MasterDiffNumaImportHandler)
{
    std::string nodeId = "1";
    std::vector<UbseMemNumaBorrowImportObj> objs{};
    UbseMemNumaBorrowImportObj obj1{};
    obj1.status.state = UBSE_MEM_IMPORT_DESTROYED;
    objs.emplace_back(obj1);
    UbseMemNumaBorrowImportObj obj2{};
    obj2.status.state = UBSE_MEM_STATE_INIT;
    objs.emplace_back(obj2);
    MOCKER_CPP(&AddNumaImport).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(MasterDiffNumaImportHandler(nodeId, objs), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, BothFdExportHandler)
{
    std::string nodeId = "1";
    std::vector<UbseMemFdBorrowExportObj> objs{};
    UbseMemFdBorrowExportObj obj1{};
    obj1.status.state = UBSE_MEM_EXPORT_DESTROYED;
    objs.emplace_back(obj1);
    UbseMemFdBorrowExportObj obj2{};
    obj2.status.state = UBSE_MEM_STATE_INIT;
    objs.emplace_back(obj2);
    MOCKER_CPP(&DeleteFdExport).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(BothFdExportHandler(nodeId, objs, mockDebtMap), UBSE_OK);

    objs[0].algoResult.importNumaInfos.emplace_back(UbseMemDebtNumaInfo{});
    objs[0].status.state = UBSE_MEM_STATE_INIT;
    objs[1].algoResult.importNumaInfos.emplace_back(UbseMemDebtNumaInfo{});
    UbseMemFdBorrowImportObj importObj{};
    importObj.req.name = "BothFdExportHandler";
    importObj.status.state = UBSE_MEM_IMPORT_DESTROYED;
    MOCKER_CPP(&QueryFdImportObj)
        .stubs()
        .with(any(), any(), outBound(importObj))
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    EXPECT_EQ(BothFdExportHandler(nodeId, objs, mockDebtMap), UBSE_OK);

    objs.erase(objs.begin() + 1);
    MOCKER_CPP(&QueryFdImportObj).reset();
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj.req.name = "";
    MOCKER_CPP(&QueryFdImportObj).stubs().with(any(), any(), outBound(importObj)).will(returnValue(UBSE_OK));
    MOCKER_CPP(&MasterHasRunningOrSuccessfulFdImport).stubs().will(returnValue(false));
    EXPECT_EQ(BothFdExportHandler(nodeId, objs, mockDebtMap), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, BothNumaExportHandler)
{
    std::string nodeId = "1";
    std::vector<UbseMemNumaBorrowExportObj> objs{};
    UbseMemNumaBorrowExportObj obj1{};
    obj1.status.state = UBSE_MEM_EXPORT_DESTROYED;
    objs.emplace_back(obj1);
    UbseMemNumaBorrowExportObj obj2{};
    obj2.status.state = UBSE_MEM_STATE_INIT;
    objs.emplace_back(obj2);
    MOCKER_CPP(&DeleteNumaExport).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(BothNumaExportHandler(nodeId, objs, mockDebtMap), UBSE_OK);

    objs[0].algoResult.importNumaInfos.emplace_back(UbseMemDebtNumaInfo{});
    objs[0].status.state = UBSE_MEM_STATE_INIT;
    objs[1].algoResult.importNumaInfos.emplace_back(UbseMemDebtNumaInfo{});
    UbseMemNumaBorrowImportObj importObj{};
    importObj.req.name = "BothNumaExportHandler";
    importObj.status.state = UBSE_MEM_IMPORT_DESTROYED;
    MOCKER_CPP(&QueryNumaImportObj)
        .stubs()
        .with(any(), any(), outBound(importObj))
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    EXPECT_EQ(BothNumaExportHandler(nodeId, objs, mockDebtMap), UBSE_OK);

    objs.erase(objs.begin() + 1);
    MOCKER_CPP(&QueryNumaImportObj).reset();
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj.req.name = "";
    MOCKER_CPP(&QueryNumaImportObj).stubs().with(any(), any(), outBound(importObj)).will(returnValue(UBSE_OK));
    MOCKER_CPP(&MasterHasRunningOrSuccessfulNumaImport).stubs().will(returnValue(false));
    EXPECT_EQ(BothNumaExportHandler(nodeId, objs, mockDebtMap), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, MasterHasRunningOrSuccessfulFdImport)
{
    NodeMemDebtInfoMap nodeMemDebtInfoMap{};
    std::string importNodeId = "import";
    std::string name = "name";
    UbseMemFdImportObjMap ubseMemFdImportObjMap{};
    nodeMemDebtInfoMap[importNodeId].fdImportObjMap[name] = UbseMemFdBorrowImportObj{};
    nodeMemDebtInfoMap[importNodeId].fdImportObjMap[name].status.state = UBSE_MEM_IMPORT_RUNNING;
    EXPECT_EQ(MasterHasRunningOrSuccessfulFdImport(nodeMemDebtInfoMap, importNodeId, name), true);

    nodeMemDebtInfoMap[importNodeId].fdImportObjMap[name].status.state = UBSE_MEM_IMPORT_SUCCESS;
    EXPECT_TRUE(MasterHasRunningOrSuccessfulFdImport(nodeMemDebtInfoMap, importNodeId, name));

    nodeMemDebtInfoMap[importNodeId].fdImportObjMap[name].status.state = UBSE_MEM_IMPORT_DESTROYED;
    EXPECT_FALSE(MasterHasRunningOrSuccessfulFdImport(nodeMemDebtInfoMap, importNodeId, name));

    nodeMemDebtInfoMap.clear();
    EXPECT_EQ(MasterHasRunningOrSuccessfulFdImport(nodeMemDebtInfoMap, importNodeId, name), false);
}

TEST_F(TestUbseMemControllerLedger, MasterHasRunningOrSuccessfulNumaImport)
{
    NodeMemDebtInfoMap nodeMemDebtInfoMap{};
    std::string importNodeId = "import";
    std::string name = "name";
    UbseMemNumaImportObjMap ubseMemFNumaImportObjMap{};
    nodeMemDebtInfoMap[importNodeId].numaImportObjMap[name] = UbseMemNumaBorrowImportObj{};
    nodeMemDebtInfoMap[importNodeId].numaImportObjMap[name].status.state = UBSE_MEM_IMPORT_RUNNING;
    EXPECT_EQ(MasterHasRunningOrSuccessfulNumaImport(nodeMemDebtInfoMap, importNodeId, name), true);

    nodeMemDebtInfoMap[importNodeId].numaImportObjMap[name].status.state = UBSE_MEM_IMPORT_SUCCESS;
    EXPECT_TRUE(MasterHasRunningOrSuccessfulNumaImport(nodeMemDebtInfoMap, importNodeId, name));

    nodeMemDebtInfoMap[importNodeId].numaImportObjMap[name].status.state = UBSE_MEM_IMPORT_DESTROYED;
    EXPECT_FALSE(MasterHasRunningOrSuccessfulNumaImport(nodeMemDebtInfoMap, importNodeId, name));

    nodeMemDebtInfoMap.clear();
    EXPECT_EQ(MasterHasRunningOrSuccessfulNumaImport(nodeMemDebtInfoMap, importNodeId, name), false);
}

TEST_F(TestUbseMemControllerLedger, AgentDiffFdExportHandler)
{
    std::string nodeId = "1";
    std::vector<UbseMemFdBorrowExportObj> objs{};
    UbseMemFdBorrowExportObj obj1{};
    obj1.status.state = UBSE_MEM_EXPORT_DESTROYED;
    objs.emplace_back(obj1);
    UbseMemFdBorrowExportObj obj2{};
    obj2.status.state = UBSE_MEM_STATE_INIT;
    objs.emplace_back(obj2);
    MOCKER_CPP(&DeleteFdExport).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&AddFdExport).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(AgentDiffFdExportHandler(nodeId, objs, mockDebtMap), UBSE_OK);

    objs[0].algoResult.importNumaInfos.emplace_back(UbseMemDebtNumaInfo{});
    objs[0].status.state = UBSE_MEM_STATE_INIT;
    objs[1].algoResult.importNumaInfos.emplace_back(UbseMemDebtNumaInfo{});
    UbseMemFdBorrowImportObj importObj{};
    importObj.req.name = "BothFdExportHandler";
    importObj.status.state = UBSE_MEM_IMPORT_DESTROYED;
    MOCKER_CPP(&QueryFdImportObj)
        .stubs()
        .with(any(), any(), outBound(importObj))
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    EXPECT_EQ(AgentDiffFdExportHandler(nodeId, objs, mockDebtMap), UBSE_OK);

    objs.erase(objs.begin() + 1);
    MOCKER_CPP(&QueryFdImportObj).reset();
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj.req.name = "";
    MOCKER_CPP(&QueryFdImportObj).stubs().with(any(), any(), outBound(importObj)).will(returnValue(UBSE_OK));
    MOCKER_CPP(&MasterHasRunningOrSuccessfulFdImport).stubs().will(returnValue(false));
    EXPECT_EQ(AgentDiffFdExportHandler(nodeId, objs, mockDebtMap), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, AgentDiffNumaExportHandler)
{
    std::string nodeId = "1";
    std::vector<UbseMemNumaBorrowExportObj> objs{};
    UbseMemNumaBorrowExportObj obj1{};
    obj1.status.state = UBSE_MEM_EXPORT_DESTROYED;
    objs.emplace_back(obj1);
    UbseMemNumaBorrowExportObj obj2{};
    obj2.status.state = UBSE_MEM_STATE_INIT;
    objs.emplace_back(obj2);
    MOCKER_CPP(&DeleteNumaExport).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&AddNumaExport).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(AgentDiffNumaExportHandler(nodeId, objs, mockDebtMap), UBSE_OK);

    objs[0].algoResult.importNumaInfos.emplace_back(UbseMemDebtNumaInfo{});
    objs[0].status.state = UBSE_MEM_STATE_INIT;
    objs[1].algoResult.importNumaInfos.emplace_back(UbseMemDebtNumaInfo{});
    UbseMemNumaBorrowImportObj importObj{};
    importObj.req.name = "BothNumaExportHandler";
    importObj.status.state = UBSE_MEM_IMPORT_DESTROYED;
    MOCKER_CPP(&QueryNumaImportObj)
        .stubs()
        .with(any(), any(), outBound(importObj))
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    EXPECT_EQ(AgentDiffNumaExportHandler(nodeId, objs, mockDebtMap), UBSE_OK);

    objs.erase(objs.begin() + 1);
    MOCKER_CPP(&QueryNumaImportObj).reset();
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj.req.name = "";
    MOCKER_CPP(&QueryNumaImportObj).stubs().with(any(), any(), outBound(importObj)).will(returnValue(UBSE_OK));
    MOCKER_CPP(&MasterHasRunningOrSuccessfulNumaImport).stubs().will(returnValue(false));
    EXPECT_EQ(AgentDiffNumaExportHandler(nodeId, objs, mockDebtMap), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, AgentDiffFdImportHandler)
{
    std::string nodeId = "1";
    std::vector<UbseMemFdBorrowImportObj> objs{};
    UbseMemFdBorrowImportObj obj1{};
    obj1.status.state = UBSE_MEM_IMPORT_DESTROYED;
    objs.emplace_back(obj1);
    UbseMemFdBorrowImportObj obj2{};
    obj2.status.state = UBSE_MEM_STATE_INIT;
    objs.emplace_back(obj2);
    MOCKER_CPP(&AddFdImport).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(AgentDiffFdImportHandler(nodeId, objs), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, AgentDiffNumaImportHandler)
{
    std::string nodeId = "1";
    std::vector<UbseMemNumaBorrowImportObj> objs{};
    UbseMemNumaBorrowImportObj obj1{};
    obj1.status.state = UBSE_MEM_IMPORT_DESTROYED;
    objs.emplace_back(obj1);
    UbseMemNumaBorrowImportObj obj2{};
    obj2.status.state = UBSE_MEM_STATE_INIT;
    objs.emplace_back(obj2);
    MOCKER_CPP(&AddNumaExport).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(AgentDiffNumaImportHandler(nodeId, objs), UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, MasterNotifySmapNumaStatus)
{
    std::string nodeId = "1";

    // 准备mock数据
    g_mockLinkInfos.clear();
    nodeController::PhysicalLink link1;
    link1.slotId = 1;
    link1.chipId = 0;
    link1.portId = 1;
    link1.interfaceName = "eth0";
    g_mockLinkInfos["link1"] = link1;

    nodeController::PhysicalLink link2;
    link2.slotId = 2;
    link2.chipId = 1;
    link2.portId = 2;
    link2.interfaceName = "eth1";
    g_mockLinkInfos["link2"] = link2;

    MOCKER_CPP(&UbseContext::GetModule<UbseElectionModule>)
        .stubs()
        .will(returnValue(std::make_shared<UbseElectionModule>()));
    MOCKER_CPP(&UbseElectionModule::IsLeader).stubs().will(returnValue(true));
    auto connectInfoBak = UbseNodeController::GetInstance().devDirConnectInfo;

    UbseNodeController::GetInstance().devDirConnectInfo["test"] = link1;

    // 直接设置devDirConnectInfo成员变量，避免mockcpp的比较问题
    auto& nodeController = UbseNodeController::GetInstance();
    nodeController.devDirConnectInfo.clear();
    nodeController.devDirConnectInfo["link1"] = link1;
    nodeController.devDirConnectInfo["link2"] = link2;

    MOCKER_CPP(NotifyRemoteNumaStatus).stubs().with(eq(nodeId), any()).will(returnValue(UBSE_OK));

    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    MasterNotifyRemoteNumaStatus(nodeId, allDebtInfoMap);

    SUCCEED();
}

TEST_F(TestUbseMemControllerLedger, MasterNotifySmapNumaStatus_EmptyNumaStatus)
{
    std::string nodeId = "1";

    auto& nodeController = UbseNodeController::GetInstance();
    nodeController.devDirConnectInfo.clear();

    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    MasterNotifyRemoteNumaStatus(nodeId, allDebtInfoMap);

    SUCCEED();
}

TEST_F(TestUbseMemControllerLedger, MasterNotifySmapNumaStatus_InvalidRemoteNuma)
{
    std::string nodeId = "1";

    nodeController::PhysicalLink link1;
    link1.slotId = 1;
    link1.chipId = 0;
    link1.portId = 1;
    link1.interfaceName = "eth0";

    auto& nodeController = UbseNodeController::GetInstance();
    nodeController.devDirConnectInfo.clear();
    nodeController.devDirConnectInfo["link1"] = link1;

    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;

    NodeMemDebtInfo targetNodeDebt;
    UbseMemNumaBorrowImportObj importObj;
    importObj.algoResult.importNumaInfos.push_back({});
    importObj.algoResult.importNumaInfos[0].chipId = 0;
    importObj.algoResult.importNumaInfos[0].portId = 1;
    importObj.algoResult.exportNumaInfos.push_back({});
    importObj.algoResult.exportNumaInfos[0].nodeId = "2";
    importObj.status.importResults.push_back({});
    importObj.status.importResults[0].numaId = 10;
    targetNodeDebt.numaImportObjMap["res1"] = importObj;
    allDebtInfoMap[nodeId] = targetNodeDebt;

    MasterNotifyRemoteNumaStatus(nodeId, allDebtInfoMap);

    SUCCEED();
}

TEST_F(TestUbseMemControllerLedger, MasterNotifySmapNumaStatus_MultipleNuma)
{
    std::string nodeId = "1";

    nodeController::PhysicalLink link1;
    link1.slotId = 1;
    link1.chipId = 0;
    link1.portId = 1;
    link1.interfaceName = "eth0";

    nodeController::PhysicalLink link2;
    link2.slotId = 1;
    link2.chipId = 1;
    link2.portId = 2;
    link2.interfaceName = "eth1";

    auto& nodeController = UbseNodeController::GetInstance();
    nodeController.devDirConnectInfo.clear();
    nodeController.devDirConnectInfo["link1"] = link1;
    nodeController.devDirConnectInfo["link2"] = link2;

    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;

    NodeMemDebtInfo targetNodeDebt;

    UbseMemNumaBorrowImportObj importObj1;
    importObj1.algoResult.importNumaInfos.push_back({});
    importObj1.algoResult.importNumaInfos[0].chipId = 0;
    importObj1.algoResult.importNumaInfos[0].portId = 1;
    importObj1.algoResult.importNumaInfos[0].numaId = 10;
    importObj1.algoResult.exportNumaInfos.push_back({});
    importObj1.algoResult.exportNumaInfos[0].nodeId = "2";
    importObj1.status.importResults.push_back({});
    importObj1.status.importResults[0].numaId = 10;
    targetNodeDebt.numaImportObjMap["res1"] = importObj1;

    UbseMemNumaBorrowImportObj importObj2;
    importObj2.algoResult.importNumaInfos.push_back({});
    importObj2.algoResult.importNumaInfos[0].chipId = 1;
    importObj2.algoResult.importNumaInfos[0].portId = 2;
    importObj2.algoResult.importNumaInfos[0].numaId = 20;
    importObj2.algoResult.exportNumaInfos.push_back({});
    importObj2.algoResult.exportNumaInfos[0].nodeId = "3";
    importObj2.status.importResults.push_back({});
    importObj2.status.importResults[0].numaId = 20;
    targetNodeDebt.numaImportObjMap["res2"] = importObj2;

    allDebtInfoMap[nodeId] = targetNodeDebt;

    NodeMemDebtInfo exportNodeDebt1;
    UbseMemNumaBorrowExportObj exportObj1;
    exportNodeDebt1.numaExportObjMap["res1"] = exportObj1;
    allDebtInfoMap["2"] = exportNodeDebt1;

    NodeMemDebtInfo exportNodeDebt2;
    UbseMemNumaBorrowExportObj exportObj2;
    exportNodeDebt2.numaExportObjMap["res2"] = exportObj2;
    allDebtInfoMap["3"] = exportNodeDebt2;

    MOCKER_CPP(NotifyRemoteNumaStatus).stubs().with(eq(nodeId), any()).will(returnValue(UBSE_OK));

    MasterNotifyRemoteNumaStatus(nodeId, allDebtInfoMap);

    SUCCEED();
}

TEST_F(TestUbseMemControllerLedger, MasterNotifySmapNumaStatus_PartialLinkDown)
{
    std::string nodeId = "1";

    nodeController::PhysicalLink link1;
    link1.slotId = 1;
    link1.chipId = 0;
    link1.portId = 1;
    link1.interfaceName = "eth0";

    nodeController::PhysicalLink link2;
    link2.slotId = 1;
    link2.chipId = 1;
    link2.portId = 2;
    link2.interfaceName = "";

    auto& nodeController = UbseNodeController::GetInstance();
    nodeController.devDirConnectInfo.clear();
    nodeController.devDirConnectInfo["link1"] = link1;
    nodeController.devDirConnectInfo["link2"] = link2;

    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;

    NodeMemDebtInfo targetNodeDebt;

    UbseMemNumaBorrowImportObj importObj1;
    importObj1.algoResult.importNumaInfos.push_back({});
    importObj1.algoResult.importNumaInfos[0].chipId = 0;
    importObj1.algoResult.importNumaInfos[0].portId = 1;
    importObj1.algoResult.importNumaInfos[0].numaId = 10;
    importObj1.algoResult.exportNumaInfos.push_back({});
    importObj1.algoResult.exportNumaInfos[0].nodeId = "2";
    importObj1.status.importResults.push_back({});
    importObj1.status.importResults[0].numaId = 10;
    targetNodeDebt.numaImportObjMap["res1"] = importObj1;

    UbseMemNumaBorrowImportObj importObj2;
    importObj2.algoResult.importNumaInfos.push_back({});
    importObj2.algoResult.importNumaInfos[0].chipId = 1;
    importObj2.algoResult.importNumaInfos[0].portId = 2;
    importObj2.algoResult.importNumaInfos[0].numaId = 20;
    importObj2.algoResult.exportNumaInfos.push_back({});
    importObj2.algoResult.exportNumaInfos[0].nodeId = "3";
    importObj2.status.importResults.push_back({});
    importObj2.status.importResults[0].numaId = 20;
    targetNodeDebt.numaImportObjMap["res2"] = importObj2;

    allDebtInfoMap[nodeId] = targetNodeDebt;

    NodeMemDebtInfo exportNodeDebt1;
    UbseMemNumaBorrowExportObj exportObj1;
    exportNodeDebt1.numaExportObjMap["res1"] = exportObj1;
    allDebtInfoMap["2"] = exportNodeDebt1;

    NodeMemDebtInfo exportNodeDebt2;
    UbseMemNumaBorrowExportObj exportObj2;
    exportNodeDebt2.numaExportObjMap["res2"] = exportObj2;
    allDebtInfoMap["3"] = exportNodeDebt2;

    MOCKER_CPP(NotifyRemoteNumaStatus).stubs().with(eq(nodeId), any()).will(returnValue(UBSE_OK));

    MasterNotifyRemoteNumaStatus(nodeId, allDebtInfoMap);

    SUCCEED();
}

TEST_F(TestUbseMemControllerLedger, GetDebtTypeName_AllTypes)
{
    EXPECT_EQ(GetDebtTypeName(UbseMemBorrowType::FD_BORROW), "fd");
    EXPECT_EQ(GetDebtTypeName(UbseMemBorrowType::NUMA_BORROW), "numa");
    EXPECT_EQ(GetDebtTypeName(UbseMemBorrowType::SHM_BORROW), "share");
    EXPECT_EQ(GetDebtTypeName(static_cast<UbseMemBorrowType>(99)), "unknown");
}

TEST_F(TestUbseMemControllerLedger, IsSingleImportDebt_ShareType_Found)
{
    std::unordered_map<std::string, UbseMemShareBorrowExportObj> exportObjMap;
    exportObjMap["testName"] = UbseMemShareBorrowExportObj{};

    UbseMemShareBorrowImportObj importObj{};
    std::string name = "testName";
    std::string nodeId = "1";
    EXPECT_FALSE(IsSingleImportDebt(importObj, exportObjMap, name, nodeId));
}

TEST_F(TestUbseMemControllerLedger, IsSingleImportDebt_ShareType_NotFound)
{
    std::unordered_map<std::string, UbseMemShareBorrowExportObj> exportObjMap;
    UbseMemShareBorrowImportObj importObj{};
    std::string name = "testName";
    std::string nodeId = "1";
    EXPECT_TRUE(IsSingleImportDebt(importObj, exportObjMap, name, nodeId));
}

TEST_F(TestUbseMemControllerLedger, IsSingleImportDebt_FdType_Found)
{
    std::unordered_map<std::string, UbseMemFdBorrowExportObj> exportObjMap;
    exportObjMap["testName_1"] = UbseMemFdBorrowExportObj{};

    UbseMemFdBorrowImportObj importObj{};
    std::string name = "testName";
    std::string nodeId = "1";
    EXPECT_FALSE(IsSingleImportDebt(importObj, exportObjMap, name, nodeId));
}

TEST_F(TestUbseMemControllerLedger, IsSingleImportDebt_NumaType_NotFound)
{
    std::unordered_map<std::string, UbseMemNumaBorrowExportObj> exportObjMap;
    UbseMemNumaBorrowImportObj importObj{};
    std::string name = "testName";
    std::string nodeId = "1";
    EXPECT_TRUE(IsSingleImportDebt(importObj, exportObjMap, name, nodeId));
}

TEST_F(TestUbseMemControllerLedger, CollectSingleImportHandleInfo_ShareType)
{
    UbseMemShareBorrowImportObj importObj{};
    importObj.req.name = "shareTest";
    importObj.req.udsInfo.uid = 1000;
    importObj.req.udsInfo.gid = 1000;
    importObj.req.udsInfo.pid = 1;
    importObj.status.importResults.emplace_back(UbseMemImportResult{.memId = 100});
    importObj.status.importResults.emplace_back(UbseMemImportResult{.memId = 200});

    ubse::mem::def::ShareHandleInfoVec shareVec;
    ubse::mem::def::NumaHandleInfoVec numaVec;
    ubse::mem::def::FdHandleInfoVec fdVec;
    ubse::mem::def::DebtHandleInfos handles{shareVec, numaVec, fdVec};
    std::string name = "shareTest";
    CollectSingleImportHandleInfo(importObj, name, handles, UbseMemBorrowType::SHM_BORROW);

    ASSERT_EQ(handles.shareVec.size(), 1);
    EXPECT_EQ(handles.shareVec[0].name, "shareTest");
    EXPECT_EQ(handles.shareVec[0].memIds.size(), 2);
    EXPECT_TRUE(handles.shareVec[0].memIds.count(100) > 0);
    EXPECT_TRUE(handles.shareVec[0].memIds.count(200) > 0);
}

TEST_F(TestUbseMemControllerLedger, CollectSingleImportHandleInfo_NumaType)
{
    UbseMemNumaBorrowImportObj importObj{};
    importObj.req.name = "numaTest";
    importObj.req.udsInfo.uid = 1000;
    importObj.req.udsInfo.gid = 1000;
    importObj.req.udsInfo.pid = 1;
    importObj.status.importResults.emplace_back(UbseMemImportResult{.memId = 100, .numaId = 5});
    importObj.status.importResults.emplace_back(UbseMemImportResult{.memId = 200, .numaId = 10});

    ubse::mem::def::ShareHandleInfoVec shareVec;
    ubse::mem::def::NumaHandleInfoVec numaVec;
    ubse::mem::def::FdHandleInfoVec fdVec;
    ubse::mem::def::DebtHandleInfos handles{shareVec, numaVec, fdVec};
    std::string name = "numaTest";
    CollectSingleImportHandleInfo(importObj, name, handles, UbseMemBorrowType::NUMA_BORROW);

    ASSERT_EQ(handles.numaVec.size(), 1);
    EXPECT_EQ(handles.numaVec[0].name, "numaTest");
    EXPECT_EQ(handles.numaVec[0].numaIds.size(), 2);
    EXPECT_TRUE(handles.numaVec[0].numaIds.count(5) > 0);
    EXPECT_TRUE(handles.numaVec[0].numaIds.count(10) > 0);
}

TEST_F(TestUbseMemControllerLedger, CollectSingleImportHandleInfo_FdType)
{
    UbseMemFdBorrowImportObj importObj{};
    importObj.req.name = "fdTest";
    importObj.req.udsInfo.uid = 1000;
    importObj.req.udsInfo.gid = 1000;
    importObj.req.udsInfo.pid = 1;
    importObj.status.importResults.emplace_back(UbseMemImportResult{.memId = 300});

    ubse::mem::def::ShareHandleInfoVec shareVec;
    ubse::mem::def::NumaHandleInfoVec numaVec;
    ubse::mem::def::FdHandleInfoVec fdVec;
    ubse::mem::def::DebtHandleInfos handles{shareVec, numaVec, fdVec};
    std::string name = "fdTest";
    CollectSingleImportHandleInfo(importObj, name, handles, UbseMemBorrowType::FD_BORROW);

    ASSERT_EQ(handles.fdVec.size(), 1);
    EXPECT_EQ(handles.fdVec[0].name, "fdTest");
    EXPECT_EQ(handles.fdVec[0].memIds.size(), 1);
    EXPECT_TRUE(handles.fdVec[0].memIds.count(300) > 0);
}

TEST_F(TestUbseMemControllerLedger, ProcessSingleImportDebtWithType_FdType_SingleDebtFound)
{
    NodeMemDebtInfo debtInfo;

    UbseMemFdBorrowImportObj importObj{};
    importObj.req.name = "fdTest";
    importObj.req.importNodeId = "2";
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj.status.importResults.emplace_back(UbseMemImportResult{.memId = 100});
    UbseMemDebtNumaInfo numaInfo{"1", 36, 0};
    importObj.algoResult.exportNumaInfos.push_back(numaInfo);
    debtInfo.fdImportObjMap["fdTest"] = importObj;

    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    allDebtInfoMap["2"] = debtInfo;

    NodeMemDebtInfo exportDebtInfo;
    UbseMemFdBorrowExportObj exportObj{};
    exportObj.req.name = "fdTest";
    exportDebtInfo.fdExportObjMap["fdTest_2"] = exportObj;
    allDebtInfoMap["1"] = exportDebtInfo;

    DebtProcessContext ctx{allDebtInfoMap, "1", "2"};
    ubse::mem::def::ShareHandleInfoVec sV;
    ubse::mem::def::NumaHandleInfoVec nV;
    ubse::mem::def::FdHandleInfoVec fV;
    ubse::mem::def::DebtHandleInfos handles{sV, nV, fV};

    ProcessSingleImportDebtWithType(
        debtInfo.fdImportObjMap, ctx,
        [](const auto& exportDebtInfo) -> const auto& { return exportDebtInfo.fdExportObjMap; },
        UbseMemBorrowType::FD_BORROW, handles);

    EXPECT_TRUE(handles.fdVec.empty());
}

TEST_F(TestUbseMemControllerLedger, ProcessSingleImportDebtWithType_FdType_NoExportObj_SingleDebt)
{
    NodeMemDebtInfo debtInfo;

    UbseMemFdBorrowImportObj importObj{};
    importObj.req.name = "fdTest";
    importObj.req.importNodeId = "2";
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj.status.importResults.emplace_back(UbseMemImportResult{.memId = 100});
    UbseMemDebtNumaInfo numaInfo{"1", 36, 0};
    importObj.algoResult.exportNumaInfos.push_back(numaInfo);
    debtInfo.fdImportObjMap["fdTest"] = importObj;

    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    allDebtInfoMap["2"] = debtInfo;

    NodeMemDebtInfo exportDebtInfo;
    allDebtInfoMap["1"] = exportDebtInfo;

    DebtProcessContext ctx{allDebtInfoMap, "1", "2"};
    ubse::mem::def::ShareHandleInfoVec sV2;
    ubse::mem::def::NumaHandleInfoVec nV2;
    ubse::mem::def::FdHandleInfoVec fV2;
    ubse::mem::def::DebtHandleInfos handles2{sV2, nV2, fV2};

    ProcessSingleImportDebtWithType(
        debtInfo.fdImportObjMap, ctx,
        [](const auto& exportDebtInfo) -> const auto& { return exportDebtInfo.fdExportObjMap; },
        UbseMemBorrowType::FD_BORROW, handles2);

    ASSERT_EQ(handles2.fdVec.size(), 1);
    EXPECT_EQ(handles2.fdVec[0].name, "fdTest");
}

TEST_F(TestUbseMemControllerLedger, ProcessSingleImportDebtWithType_ShareType_SingleDebt)
{
    NodeMemDebtInfo debtInfo;

    UbseMemShareBorrowImportObj importObj{};
    importObj.req.name = "shareTest";
    importObj.importNodeId = "2";
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj.status.importResults.emplace_back(UbseMemImportResult{.memId = 100});
    UbseMemDebtNumaInfo numaInfo{"1", 36, 0};
    importObj.algoResult.exportNumaInfos.push_back(numaInfo);
    debtInfo.shareImportObjMap["shareTest"] = importObj;

    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    allDebtInfoMap["2"] = debtInfo;

    NodeMemDebtInfo exportDebtInfo;
    allDebtInfoMap["1"] = exportDebtInfo;

    DebtProcessContext ctx{allDebtInfoMap, "1", "2"};
    ubse::mem::def::ShareHandleInfoVec sV3;
    ubse::mem::def::NumaHandleInfoVec nV3;
    ubse::mem::def::FdHandleInfoVec fV3;
    ubse::mem::def::DebtHandleInfos handles3{sV3, nV3, fV3};

    ProcessSingleImportDebtWithType(
        debtInfo.shareImportObjMap, ctx,
        [](const auto& exportDebtInfo) -> const auto& { return exportDebtInfo.shareExportObjMap; },
        UbseMemBorrowType::SHM_BORROW, handles3);

    ASSERT_EQ(handles3.shareVec.size(), 1);
    EXPECT_EQ(handles3.shareVec[0].name, "shareTest");
}

TEST_F(TestUbseMemControllerLedger, ProcessSingleImportDebtWithType_EmptyExportNumaInfos)
{
    NodeMemDebtInfo debtInfo;

    UbseMemFdBorrowImportObj importObj{};
    importObj.req.name = "fdTest";
    importObj.req.importNodeId = "2";
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj.algoResult.exportNumaInfos.clear();
    debtInfo.fdImportObjMap["fdTest"] = importObj;

    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    allDebtInfoMap["2"] = debtInfo;

    DebtProcessContext ctx{allDebtInfoMap, "1", "2"};
    ubse::mem::def::ShareHandleInfoVec sV4;
    ubse::mem::def::NumaHandleInfoVec nV4;
    ubse::mem::def::FdHandleInfoVec fV4;
    ubse::mem::def::DebtHandleInfos handles4{sV4, nV4, fV4};

    ProcessSingleImportDebtWithType(
        debtInfo.fdImportObjMap, ctx,
        [](const auto& exportDebtInfo) -> const auto& { return exportDebtInfo.fdExportObjMap; },
        UbseMemBorrowType::FD_BORROW, handles4);

    EXPECT_TRUE(handles4.fdVec.empty());
}

TEST_F(TestUbseMemControllerLedger, ProcessSingleImportDebtWithType_ExportNodeMismatch)
{
    NodeMemDebtInfo debtInfo;

    UbseMemFdBorrowImportObj importObj{};
    importObj.req.name = "fdTest";
    importObj.req.importNodeId = "2";
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemDebtNumaInfo numaInfo{"3", 36, 0};
    importObj.algoResult.exportNumaInfos.push_back(numaInfo);
    debtInfo.fdImportObjMap["fdTest"] = importObj;

    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    allDebtInfoMap["2"] = debtInfo;

    DebtProcessContext ctx{allDebtInfoMap, "1", "2"};
    ubse::mem::def::ShareHandleInfoVec sV5;
    ubse::mem::def::NumaHandleInfoVec nV5;
    ubse::mem::def::FdHandleInfoVec fV5;
    ubse::mem::def::DebtHandleInfos handles5{sV5, nV5, fV5};

    ProcessSingleImportDebtWithType(
        debtInfo.fdImportObjMap, ctx,
        [](const auto& exportDebtInfo) -> const auto& { return exportDebtInfo.fdExportObjMap; },
        UbseMemBorrowType::FD_BORROW, handles5);

    EXPECT_TRUE(handles5.fdVec.empty());
}

TEST_F(TestUbseMemControllerLedger, ProcessSingleImportDebtWithType_ExportNodeNotFound)
{
    NodeMemDebtInfo debtInfo;

    UbseMemFdBorrowImportObj importObj{};
    importObj.req.name = "fdTest";
    importObj.req.importNodeId = "2";
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemDebtNumaInfo numaInfo{"99", 36, 0};
    importObj.algoResult.exportNumaInfos.push_back(numaInfo);
    debtInfo.fdImportObjMap["fdTest"] = importObj;

    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    allDebtInfoMap["2"] = debtInfo;

    DebtProcessContext ctx{allDebtInfoMap, "1", "2"};
    ubse::mem::def::ShareHandleInfoVec sV6;
    ubse::mem::def::NumaHandleInfoVec nV6;
    ubse::mem::def::FdHandleInfoVec fV6;
    ubse::mem::def::DebtHandleInfos handles6{sV6, nV6, fV6};

    ProcessSingleImportDebtWithType(
        debtInfo.fdImportObjMap, ctx,
        [](const auto& exportDebtInfo) -> const auto& { return exportDebtInfo.fdExportObjMap; },
        UbseMemBorrowType::FD_BORROW, handles6);

    EXPECT_TRUE(handles6.fdVec.empty());
}

TEST_F(TestUbseMemControllerLedger, MasterHandleSingleImportDebtWithExportNode_WithSingleDebt)
{
    NodeMemDebtInfo debtInfo;

    UbseMemFdBorrowImportObj importObj{};
    importObj.req.name = "fdTest";
    importObj.req.importNodeId = "2";
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj.status.importResults.emplace_back(UbseMemImportResult{.memId = 100});
    UbseMemDebtNumaInfo numaInfo{"1", 36, 0};
    importObj.algoResult.exportNumaInfos.push_back(numaInfo);
    debtInfo.fdImportObjMap["fdTest"] = importObj;

    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    allDebtInfoMap["2"] = debtInfo;

    MOCKER(UbseMemFaultManager::ReportSingleImportDebt).stubs().will(returnValue(UBSE_OK));

    auto ret = MasterHandleSingleImportDebtWithExportNode(allDebtInfoMap, "1");
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, MasterHandleSingleImportDebtWithExportNode_EmptyMap)
{
    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    auto ret = MasterHandleSingleImportDebtWithExportNode(allDebtInfoMap, "1");
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerLedger, MasterHandleSingleImportDebtWithExportNode_NoSingleDebt)
{
    NodeMemDebtInfo debtInfo;

    UbseMemFdBorrowImportObj importObj{};
    importObj.req.name = "fdTest";
    importObj.req.importNodeId = "2";
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemDebtNumaInfo numaInfo{"1", 36, 0};
    importObj.algoResult.exportNumaInfos.push_back(numaInfo);
    debtInfo.fdImportObjMap["fdTest"] = importObj;

    NodeMemDebtInfo exportDebtInfo;
    UbseMemFdBorrowExportObj exportObj{};
    exportObj.req.name = "fdTest";
    exportDebtInfo.fdExportObjMap["fdTest_2"] = exportObj;

    std::unordered_map<std::string, NodeMemDebtInfo> allDebtInfoMap;
    allDebtInfoMap["2"] = debtInfo;
    allDebtInfoMap["1"] = exportDebtInfo;

    auto ret = MasterHandleSingleImportDebtWithExportNode(allDebtInfoMap, "1");
    EXPECT_EQ(ret, UBSE_OK);
}

namespace {
const std::string MERGE_TEST_NODE = "1";
const std::string MERGE_TEST_OBJ = "merge_case";
const std::string MERGE_TEST_OBJ_REMOVED = "merge_case_removed";

using adapter_plugins::mti::mami::UbseDecoderState;
using adapter_plugins::mti::mami::UbseMamiMemImportResult;

UbseMamiMemImportResult MakeDecoder(uint32_t marId, uint64_t handle, UbseDecoderState state)
{
    UbseMamiMemImportResult dec{};
    dec.marId = marId;
    dec.handle = handle;
    dec.state = state;
    return dec;
}

// 模拟硬件无效化成功（将全部decoder置为targetState），且在无效化期间RPC路径并发将mar2置为PERMANENT_INVALID
UbseResult MockInvalidateThenConcurrentWrite(uint32_t, adapter_plugins::mmi::UbseMemImportStatus& status, uint8_t,
                                             UbseDecoderState targetState)
{
    for (auto& dec : status.decoderResult) {
        dec.state = targetState;
    }
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowImportObj>().UpdateResource(
        MERGE_TEST_NODE, MERGE_TEST_OBJ, [](auto& latest) {
            for (auto& dec : latest.status.decoderResult) {
                if (dec.marId == 2) {
                    dec.state = UbseDecoderState::DECODER_PERMANENT_INVALID;
                }
            }
            return true;
        });
    return UBSE_OK;
}

// 模拟硬件无效化成功（将全部decoder置为targetState），不注入任何并发写
UbseResult MockInvalidateAllDecoders(uint32_t, adapter_plugins::mmi::UbseMemImportStatus& status, uint8_t,
                                     UbseDecoderState targetState)
{
    for (auto& dec : status.decoderResult) {
        dec.state = targetState;
    }
    return UBSE_OK;
}

// 模拟硬件无效化成功，且对象在无效化期间被并发移除
UbseResult MockInvalidateThenRemove(uint32_t, adapter_plugins::mmi::UbseMemImportStatus&, uint8_t, UbseDecoderState)
{
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowImportObj>().RemoveResource(MERGE_TEST_NODE,
                                                                                           MERGE_TEST_OBJ_REMOVED);
    return UBSE_OK;
}
} // namespace

/*
* 用例描述
* AgentInvalidateImportDebt合并写回：硬件无效化期间并发的其他状态更新不被旧快照覆盖。
* 测试步骤：
* 1.放置import对象，decoderResult含两个VALID decoder（marId=1/2）；
* 2.mock硬件无效化成功，并在无效化期间并发将mar2置为PERMANENT_INVALID；
* 3.调用AgentInvalidateImportDebtHelper执行无效化合并。
* 预期结果：
* 1.返回UBSE_OK；
* 2.mar1吸收TEMP_INVALID；mar2保持PERMANENT_INVALID未被覆盖；对象状态不变。
*/
TEST_F(TestUbseMemControllerLedger, AgentInvalidateImportDebtMergeNotOverwriteConcurrentStates)
{
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    UbseMemFdBorrowImportObj obj{};
    obj.req.name = MERGE_TEST_OBJ;
    obj.req.importNodeId = MERGE_TEST_NODE;
    obj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    obj.status.decoderResult = {MakeDecoder(1, 11, UbseDecoderState::DECODER_VALID),
                                MakeDecoder(2, 22, UbseDecoderState::DECODER_VALID)};
    PutDebtObj(MERGE_TEST_NODE, MERGE_TEST_OBJ, obj);

    // mock硬件无效化：AgentInvalidateDecoderEntry跨TU调用，通过invoke在"硬件成功"的同时注入并发写回
    MOCKER(AgentInvalidateDecoderEntry).stubs().will(invoke(MockInvalidateThenConcurrentWrite));

    const auto ret = AgentInvalidateImportDebtHelper<UbseMemFdBorrowImportObj>(MERGE_TEST_NODE, MERGE_TEST_OBJ,
                                                                               UbseDecoderState::DECODER_TEMP_INVALID);
    EXPECT_EQ(UBSE_OK, ret);

    auto ptr = GetDebtObj<UbseMemFdBorrowImportObj>(MERGE_TEST_NODE, MERGE_TEST_OBJ);
    ASSERT_TRUE(ptr != nullptr);
    EXPECT_EQ(UbseDecoderState::DECODER_TEMP_INVALID, ptr->status.decoderResult[0].state);
    // 并发写入的PERMANENT_INVALID不被旧快照整对象覆盖
    EXPECT_EQ(UbseDecoderState::DECODER_PERMANENT_INVALID, ptr->status.decoderResult[1].state);
    EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, ptr->status.state);
}

/*
* 用例描述
* AgentInvalidateImportDebt合并写回：对象已被并发销毁时跳过写回。
* 测试步骤：
* 1.放置state为DESTROYED的import对象；
* 2.mock硬件无效化成功，执行无效化合并。
* 预期结果：
* 1.返回UBSE_OK；decoder状态不被写回，保持VALID。
*/
TEST_F(TestUbseMemControllerLedger, AgentInvalidateImportDebtSkipWhenObjDestroyed)
{
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    // mock将decoder置为targetState：若DESTROYED跳过守卫被删除，mar1将被写回TEMP_INVALID，断言失败
    MOCKER(AgentInvalidateDecoderEntry).stubs().will(invoke(MockInvalidateAllDecoders));

    UbseMemFdBorrowImportObj destroyedObj{};
    destroyedObj.req.name = MERGE_TEST_OBJ;
    destroyedObj.req.importNodeId = MERGE_TEST_NODE;
    destroyedObj.status.state = UBSE_MEM_IMPORT_DESTROYED;
    destroyedObj.status.decoderResult = {MakeDecoder(1, 11, UbseDecoderState::DECODER_VALID)};
    PutDebtObj(MERGE_TEST_NODE, MERGE_TEST_OBJ, destroyedObj);
    auto ret = AgentInvalidateImportDebtHelper<UbseMemFdBorrowImportObj>(MERGE_TEST_NODE, MERGE_TEST_OBJ,
                                                                         UbseDecoderState::DECODER_TEMP_INVALID);
    EXPECT_EQ(UBSE_OK, ret);
    auto ptr = GetDebtObj<UbseMemFdBorrowImportObj>(MERGE_TEST_NODE, MERGE_TEST_OBJ);
    ASSERT_TRUE(ptr != nullptr);
    EXPECT_EQ(UbseDecoderState::DECODER_VALID, ptr->status.decoderResult[0].state);
}

/*
* 用例描述
* AgentInvalidateImportDebt合并写回：对象在硬件无效化期间被并发移除时不崩溃。
* 测试步骤：
* 1.放置state为SUCCESS的import对象；
* 2.mock硬件无效化成功且在无效化mock中并发移除该对象；
* 3.执行无效化合并。
* 预期结果：
* 1.返回UBSE_OK，不崩溃；对象保持移除状态。
*/
TEST_F(TestUbseMemControllerLedger, AgentInvalidateImportDebtOkWhenObjRemovedConcurrently)
{
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    UbseMemFdBorrowImportObj obj{};
    obj.req.name = MERGE_TEST_OBJ_REMOVED;
    obj.req.importNodeId = MERGE_TEST_NODE;
    obj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    obj.status.decoderResult = {MakeDecoder(1, 11, UbseDecoderState::DECODER_VALID)};
    PutDebtObj(MERGE_TEST_NODE, MERGE_TEST_OBJ_REMOVED, obj);
    MOCKER(AgentInvalidateDecoderEntry).stubs().will(invoke(MockInvalidateThenRemove));
    auto ret = AgentInvalidateImportDebtHelper<UbseMemFdBorrowImportObj>(MERGE_TEST_NODE, MERGE_TEST_OBJ_REMOVED,
                                                                         UbseDecoderState::DECODER_TEMP_INVALID);
    EXPECT_EQ(UBSE_OK, ret);
    EXPECT_EQ(nullptr, GetDebtObj<UbseMemFdBorrowImportObj>(MERGE_TEST_NODE, MERGE_TEST_OBJ_REMOVED));
}

} // namespace ubse::mem_controller::ut
