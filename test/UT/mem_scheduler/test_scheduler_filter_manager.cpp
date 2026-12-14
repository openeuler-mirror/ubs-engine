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

#include "test_scheduler_filter_manager.h"

#include <mockcpp/mockcpp.hpp>

#include "ubse_mem_scheduler_account_manager.h"
#include "ubse_mem_scheduler_filter_manager.h"
#include "ubse_mem_scheduler_node_manager.h"
#include "scheduler_filter/ubse_mem_scheduler_local_port_down_filter.h"
#include "scheduler_filter/ubse_mem_scheduler_socket_affinity_filter.h"

namespace ubse::mem::scheduler::ut {

using namespace ubse::common::def;

void TestSchedulerFilterManager::SetUp()
{
    Test::SetUp();
}

void TestSchedulerFilterManager::TearDown()
{
    GlobalMockObject::verify();
    Test::TearDown();
}

TEST_F(TestSchedulerFilterManager, InitRegistersAllFilters)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    SchedulerFilterManager mgr(&nodeMgr, &accMgr);

    mgr.Init(SubHealthMode::DISABLED);

    EXPECT_NE(mgr.FindFilterByName("ConfigConsistencyFilter"), nullptr);
    EXPECT_NE(mgr.FindFilterByName("RoleConflictFilter"), nullptr);
    EXPECT_NE(mgr.FindFilterByName("LenderRoleFilter"), nullptr);
    EXPECT_NE(mgr.FindFilterByName("SocketAffinityFilter"), nullptr);
    EXPECT_NE(mgr.FindFilterByName("GroupFilter"), nullptr);
    EXPECT_NE(mgr.FindFilterByName("ProviderFilter"), nullptr);
    EXPECT_NE(mgr.FindFilterByName("NodeStateFilter"), nullptr);
    EXPECT_NE(mgr.FindFilterByName("RequestedProvidersFilter"), nullptr);
    EXPECT_NE(mgr.FindFilterByName("LendCountFilter"), nullptr);
    EXPECT_NE(mgr.FindFilterByName("SpecifiedLenderFilter"), nullptr);
    EXPECT_NE(mgr.FindFilterByName("TopoReachabilityFilter"), nullptr);
    EXPECT_NE(mgr.FindFilterByName("MaxLentSizeFilter"), nullptr);
    EXPECT_NE(mgr.FindFilterByName("RadiusBorrowFilter"), nullptr);
    EXPECT_NE(mgr.FindFilterByName("RadiusLenderFilter"), nullptr);
    EXPECT_NE(mgr.FindFilterByName("RegionFilter"), nullptr);
    EXPECT_NE(mgr.FindFilterByName("FreeMemoryFilter"), nullptr);
}

TEST_F(TestSchedulerFilterManager, RegisterFilterAddsToMap)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    SchedulerFilterManager mgr(&nodeMgr, &accMgr);

    EXPECT_EQ(mgr.FindFilterByName("NonExistent"), nullptr);
}

TEST_F(TestSchedulerFilterManager, FilterNodesWithEmptyListPassthrough)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    SchedulerFilterManager mgr(&nodeMgr, &accMgr);
    mgr.Init(SubHealthMode::DISABLED);

    std::vector<NodeInfo> nodes;
    SchedulerRequest req;
    auto result = mgr.FilterNodes(nodes, req);

    EXPECT_EQ(result, UBSE_OK);
}

TEST_F(TestSchedulerFilterManager, FilterByNamesSkipsUnknownFilter)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    SchedulerFilterManager mgr(&nodeMgr, &accMgr);
    mgr.Init(SubHealthMode::DISABLED);

    std::vector<NodeInfo> nodes;
    SchedulerRequest req;
    req.filterNames_ = {"NonExistentFilter"};

    auto result = mgr.FilterByNames(nodes, req.filterNames_, req);
    EXPECT_EQ(result, UBSE_OK);
}

TEST_F(TestSchedulerFilterManager, FilterNodesEmptyNameListKeepsNodes)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    SchedulerFilterManager mgr(&nodeMgr, &accMgr);
    mgr.Init(SubHealthMode::DISABLED);

    NodeInfo node;
    node.nodeId = "1";
    std::vector<NodeInfo> nodes = {node};
    SchedulerRequest req;

    auto result = mgr.FilterNodes(nodes, req);
    EXPECT_EQ(result, UBSE_OK);
    ASSERT_EQ(nodes.size(), 1u);
    EXPECT_EQ(nodes[0].nodeId, "1");
}

TEST_F(TestSchedulerFilterManager, FilterByNamesExecutesFiltersSequentially)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    SchedulerFilterManager mgr(&nodeMgr, &accMgr);
    mgr.Init(SubHealthMode::DISABLED);

    NodeInfo n1;
    n1.nodeId = "1";
    NodeInfo n2;
    n2.nodeId = "2";
    std::vector<NodeInfo> nodes = {n1, n2};

    SchedulerRequest req;
    req.filterNames_ = {"NodeStateFilter", "LenderRoleFilter"};

    auto result = mgr.FilterByNames(nodes, req.filterNames_, req);
    EXPECT_EQ(result, UBSE_OK);
}

// EXCLUDE 模式 → SubHealthFilter 被注册
TEST_F(TestSchedulerFilterManager, InitExcludeModeRegistersSubHealthFilter)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    SchedulerFilterManager mgr(&nodeMgr, &accMgr);

    mgr.Init(SubHealthMode::EXCLUDE);

    EXPECT_NE(mgr.FindFilterByName("SubHealthFilter"), nullptr);
}

// DISABLED / WEIGHT 模式 → SubHealthFilter 不注册
TEST_F(TestSchedulerFilterManager, InitNonExcludeModeDoesNotRegisterSubHealthFilter)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    SchedulerFilterManager mgr(&nodeMgr, &accMgr);

    mgr.Init(SubHealthMode::DISABLED);
    EXPECT_EQ(mgr.FindFilterByName("SubHealthFilter"), nullptr);

    SchedulerFilterManager mgr2(&nodeMgr, &accMgr);
    mgr2.Init(SubHealthMode::WEIGHT);
    EXPECT_EQ(mgr2.FindFilterByName("SubHealthFilter"), nullptr);
}

namespace {
void AddSocket(nodeController::UbseNodeInfo& info, uint32_t index, uint32_t socketId, nodeController::PortStatus status)
{
    nodeController::UbseNumaLocation numaLoc{info.nodeId, index};
    nodeController::UbseNumaInfo numa{};
    numa.location = numaLoc;
    numa.socketId = socketId;
    numa.size = 4096;
    numa.freeSize = 2048;
    info.numaInfos[numaLoc] = numa;

    nodeController::UbseCpuLocation cpuLoc{info.nodeId, index};
    nodeController::UbseCpuInfo cpu{};
    cpu.socketId = socketId;
    cpu.chipId = std::to_string(index);
    nodeController::UbsePortInfo port{};
    port.portId = std::to_string(index + 1);
    port.portStatus = status;
    port.remoteSlotId = "-";
    port.remoteChipId = "-";
    cpu.portInfos[port.portId] = port;
    info.cpuInfos[cpuLoc] = cpu;
}

nodeController::UbseNodeInfo MakeClosSwitchNodeInfo(const std::string& nodeId, uint32_t socketId,
                                                    nodeController::PortStatus portStatus)
{
    nodeController::UbseNodeInfo info{};
    info.nodeId = nodeId;
    info.hostName = "host-" + nodeId;
    info.allocator = nodeController::UbseAllocator::BUDDY_HIGHMEM;
    info.blockSize = 128;
    info.isLender = true;
    info.clusterState = nodeController::UbseNodeClusterState::UBSE_NODE_WORKING;
    AddSocket(info, 0, socketId, portStatus);
    return info;
}

void RegisterClosNodes(SchedulerNodeManager& nodeMgr, const std::vector<nodeController::UbseNodeInfo>& nodeInfos)
{
    std::unordered_map<NodeId, nodeController::UbseNodeInfo> nodeMap;
    for (const auto& info : nodeInfos) {
        ASSERT_EQ(nodeMgr.UpdateNodeInfo(info), UBSE_OK);
        nodeMap[info.nodeId] = info;
    }
    ASSERT_EQ(nodeMgr.UpdateAllLinkInfo(nodeMap), UBSE_OK);
}

void BuildClosTopology(SchedulerNodeManager& nodeMgr, nodeController::PortStatus status)
{
    auto borrower = MakeClosSwitchNodeInfo("1", 0, status);
    if (status == nodeController::PortStatus::DOWN) {
        // An up port on another socket must not satisfy affinity for socket 0.
        AddSocket(borrower, 1, 1, nodeController::PortStatus::UP);
    }
    auto remote = MakeClosSwitchNodeInfo("2", 1, nodeController::PortStatus::UP);
    ASSERT_NO_FATAL_FAILURE(RegisterClosNodes(nodeMgr, {borrower, remote}));
}

NodeInfo MakeCandidateNodeWithSockets(const std::string& nodeId, const std::vector<SocketId>& socketIds)
{
    NodeInfo candidate{};
    candidate.nodeId = nodeId;
    for (SocketId socketId : socketIds) {
        SocketInfo socket{};
        socket.socketId = socketId;
        socket.numaInfos.push_back(socketId);
        candidate.socketInfos.push_back(socket);
    }
    return candidate;
}

NodeInfo MakeCandidateNode(const std::string& nodeId, SocketId socketId)
{
    return MakeCandidateNodeWithSockets(nodeId, {socketId});
}
} // namespace

TEST_F(TestSchedulerFilterManager, SocketAffinityFilterClosKeepsRemoteCandidatesWhenBorrowerHasUpPort)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    ASSERT_NO_FATAL_FAILURE(BuildClosTopology(nodeMgr, nodeController::PortStatus::UP));
    ASSERT_NE(nodeMgr.GetSocketInfo("1", 0), nullptr);
    EXPECT_FALSE(nodeMgr.GetSocketInfo("1", 0)->GetPorts().empty());
    EXPECT_TRUE(nodeMgr.GetReachablePeers("1", 0).empty());

    std::vector<NodeInfo> nodes = {MakeCandidateNode("2", 1)};
    SchedulerRequest req;
    req.requestNodeId_ = "99";
    req.importNodeId_ = "1";
    req.SetParam("affinitySocketId", 0);
    req.SetParam("isClosType", true);

    SocketAffinityFilter filter;
    EXPECT_EQ(filter.FilterNodes(nodes, nodeMgr, accMgr, req), UBSE_OK);
    ASSERT_EQ(nodes.size(), 1u);
    EXPECT_EQ(nodes[0].nodeId, "2");
    ASSERT_EQ(nodes[0].socketInfos.size(), 1u);
    EXPECT_EQ(nodes[0].socketInfos[0].socketId, 1u);
    EXPECT_TRUE(filter.GetRejectedNodes().empty());

    // Also verify Share-style request (importNodeId_ empty -> falls back to requestNodeId_).
    SchedulerRequest shareReq;
    shareReq.requestNodeId_ = "1";
    shareReq.SetParam("affinitySocketId", 0);
    shareReq.SetParam("isClosType", true);
    EXPECT_EQ(filter.FilterNodes(nodes, nodeMgr, accMgr, shareReq), UBSE_OK);
    ASSERT_EQ(nodes.size(), 1u);
    EXPECT_EQ(nodes[0].nodeId, "2");
}

TEST_F(TestSchedulerFilterManager, SocketAffinityFilterClosClearsNodesWhenBorrowerAffinityPortsAllDown)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    ASSERT_NO_FATAL_FAILURE(BuildClosTopology(nodeMgr, nodeController::PortStatus::DOWN));
    ASSERT_NE(nodeMgr.GetSocketInfo("1", 0), nullptr);
    EXPECT_TRUE(nodeMgr.GetSocketInfo("1", 0)->GetPorts().empty());
    ASSERT_NE(nodeMgr.GetSocketInfo("1", 1), nullptr);
    EXPECT_FALSE(nodeMgr.GetSocketInfo("1", 1)->GetPorts().empty());

    std::vector<NodeInfo> nodes = {MakeCandidateNode("2", 1)};
    SchedulerRequest req;
    req.importNodeId_ = "1";
    req.SetParam("affinitySocketId", 0);
    req.SetParam("isClosType", true);

    SocketAffinityFilter filter;
    EXPECT_EQ(filter.FilterNodes(nodes, nodeMgr, accMgr, req), UBSE_OK);
    EXPECT_TRUE(nodes.empty());
    ASSERT_EQ(filter.GetRejectedNodes().size(), 1u);
    EXPECT_EQ(filter.GetRejectedNodes()[0].nodeId, "1");
}

TEST_F(TestSchedulerFilterManager, SocketAffinityFilterClosShareFiltersLocalToAffinityAndKeepsRemote)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    auto local = MakeClosSwitchNodeInfo("1", 0, nodeController::PortStatus::UP);
    AddSocket(local, 1, 1, nodeController::PortStatus::UP);
    auto remote = MakeClosSwitchNodeInfo("2", 1, nodeController::PortStatus::UP);
    ASSERT_NO_FATAL_FAILURE(RegisterClosNodes(nodeMgr, {local, remote}));

    std::vector<NodeInfo> nodes = {MakeCandidateNodeWithSockets("1", {0, 1}), MakeCandidateNode("2", 1)};
    SchedulerRequest req;
    req.requestMode_ = RequestMode::SHARE;
    req.requestNodeId_ = "1";
    req.SetParam("affinitySocketId", 0);
    req.SetParam("isClosType", true);

    SocketAffinityFilter filter;
    EXPECT_EQ(filter.FilterNodes(nodes, nodeMgr, accMgr, req), UBSE_OK);
    ASSERT_EQ(nodes.size(), 2u);
    EXPECT_EQ(nodes[0].nodeId, "1");
    ASSERT_EQ(nodes[0].socketInfos.size(), 1u);
    EXPECT_EQ(nodes[0].socketInfos[0].socketId, 0u);
    EXPECT_EQ(nodes[1].nodeId, "2");
    ASSERT_EQ(nodes[1].socketInfos.size(), 1u);
    EXPECT_EQ(nodes[1].socketInfos[0].socketId, 1u);
    ASSERT_EQ(filter.GetRejectedNodes().size(), 1u);
    EXPECT_EQ(filter.GetRejectedNodes()[0].nodeId, "1");
}

TEST_F(TestSchedulerFilterManager, SocketAffinityFilterClosShareRemovesLocalWithoutAffinitySocketAndKeepsRemote)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    auto local = MakeClosSwitchNodeInfo("1", 0, nodeController::PortStatus::UP);
    AddSocket(local, 1, 1, nodeController::PortStatus::UP);
    auto remote = MakeClosSwitchNodeInfo("2", 1, nodeController::PortStatus::UP);
    ASSERT_NO_FATAL_FAILURE(RegisterClosNodes(nodeMgr, {local, remote}));

    std::vector<NodeInfo> nodes = {MakeCandidateNode("1", 1), MakeCandidateNode("2", 1)};
    SchedulerRequest req;
    req.requestMode_ = RequestMode::SHARE;
    req.requestNodeId_ = "1";
    req.SetParam("affinitySocketId", 0);
    req.SetParam("isClosType", true);

    SocketAffinityFilter filter;
    EXPECT_EQ(filter.FilterNodes(nodes, nodeMgr, accMgr, req), UBSE_OK);
    ASSERT_EQ(nodes.size(), 1u);
    EXPECT_EQ(nodes[0].nodeId, "2");
    ASSERT_EQ(nodes[0].socketInfos.size(), 1u);
    EXPECT_EQ(nodes[0].socketInfos[0].socketId, 1u);
    ASSERT_EQ(filter.GetRejectedNodes().size(), 1u);
    EXPECT_EQ(filter.GetRejectedNodes()[0].nodeId, "1");
}

TEST_F(TestSchedulerFilterManager, LocalPortDownFilterClosBorrowAllBorrowerPortsDownClearsCandidates)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    auto borrower = MakeClosSwitchNodeInfo("1", 0, nodeController::PortStatus::DOWN);
    AddSocket(borrower, 1, 1, nodeController::PortStatus::DOWN);
    auto lender = MakeClosSwitchNodeInfo("2", 0, nodeController::PortStatus::UP);
    ASSERT_NO_FATAL_FAILURE(RegisterClosNodes(nodeMgr, {borrower, lender}));

    std::vector<NodeInfo> nodes = {MakeCandidateNode("2", 0)};
    SchedulerRequest req;
    req.requestMode_ = RequestMode::BORROW;
    req.requestNodeId_ = "1";
    req.importNodeId_ = "1";

    LocalPortDownFilter filter;
    EXPECT_EQ(filter.FilterNodes(nodes, nodeMgr, accMgr, req), UBSE_OK);
    EXPECT_TRUE(nodes.empty());
    ASSERT_EQ(filter.GetRejectedNodes().size(), 1u);
    EXPECT_EQ(filter.GetRejectedNodes()[0].nodeId, "1");
}

TEST_F(TestSchedulerFilterManager, LocalPortDownFilterClosBorrowCrossSocketAllowsOtherUpSocket)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    auto borrower = MakeClosSwitchNodeInfo("1", 0, nodeController::PortStatus::DOWN);
    AddSocket(borrower, 1, 1, nodeController::PortStatus::UP);
    auto lender = MakeClosSwitchNodeInfo("2", 0, nodeController::PortStatus::UP);
    ASSERT_NO_FATAL_FAILURE(RegisterClosNodes(nodeMgr, {borrower, lender}));

    std::vector<NodeInfo> nodes = {MakeCandidateNode("2", 0)};
    SchedulerRequest req;
    req.requestMode_ = RequestMode::BORROW;
    req.requestNodeId_ = "1";
    req.importNodeId_ = "1";
    req.importSocketId_ = 0;

    LocalPortDownFilter filter;
    EXPECT_EQ(filter.FilterNodes(nodes, nodeMgr, accMgr, req), UBSE_OK);
    ASSERT_EQ(nodes.size(), 1u);
    EXPECT_EQ(nodes[0].nodeId, "2");
    ASSERT_EQ(nodes[0].socketInfos.size(), 1u);
    EXPECT_EQ(nodes[0].socketInfos[0].socketId, 0u);
    EXPECT_TRUE(filter.GetRejectedNodes().empty());
}

TEST_F(TestSchedulerFilterManager, LocalPortDownFilterClosBorrowValidatesImportNodeNotRequestNode)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    auto reqNodeUp = MakeClosSwitchNodeInfo("99", 0, nodeController::PortStatus::UP);
    auto importNodeDown = MakeClosSwitchNodeInfo("1", 0, nodeController::PortStatus::DOWN);
    auto lender = MakeClosSwitchNodeInfo("2", 0, nodeController::PortStatus::UP);
    ASSERT_NO_FATAL_FAILURE(RegisterClosNodes(nodeMgr, {reqNodeUp, importNodeDown, lender}));

    std::vector<NodeInfo> nodes = {MakeCandidateNode("2", 0)};
    SchedulerRequest req;
    req.requestMode_ = RequestMode::BORROW;
    req.requestNodeId_ = "99";
    req.importNodeId_ = "1";

    LocalPortDownFilter rejectFilter;
    EXPECT_EQ(rejectFilter.FilterNodes(nodes, nodeMgr, accMgr, req), UBSE_OK);
    EXPECT_TRUE(nodes.empty());
    ASSERT_EQ(rejectFilter.GetRejectedNodes().size(), 1u);
    EXPECT_EQ(rejectFilter.GetRejectedNodes()[0].nodeId, "1");

    // Flip states: requestNodeId_ DOWN while importNodeId_ UP -> remote lender must be kept.
    auto reqNodeDown = MakeClosSwitchNodeInfo("99", 0, nodeController::PortStatus::DOWN);
    auto importNodeUp = MakeClosSwitchNodeInfo("1", 0, nodeController::PortStatus::UP);
    ASSERT_NO_FATAL_FAILURE(RegisterClosNodes(nodeMgr, {reqNodeDown, importNodeUp, lender}));

    nodes = {MakeCandidateNode("2", 0)};
    LocalPortDownFilter keepFilter;
    EXPECT_EQ(keepFilter.FilterNodes(nodes, nodeMgr, accMgr, req), UBSE_OK);
    ASSERT_EQ(nodes.size(), 1u);
    EXPECT_EQ(nodes[0].nodeId, "2");
    EXPECT_TRUE(keepFilter.GetRejectedNodes().empty());
}

TEST_F(TestSchedulerFilterManager, LocalPortDownFilterClosBorrowUnregisteredImportNodeReturnsInval)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    auto lender = MakeClosSwitchNodeInfo("2", 0, nodeController::PortStatus::UP);
    ASSERT_NO_FATAL_FAILURE(RegisterClosNodes(nodeMgr, {lender}));

    std::vector<NodeInfo> nodes = {MakeCandidateNode("2", 0)};
    SchedulerRequest req;
    req.requestMode_ = RequestMode::BORROW;
    req.importNodeId_ = "missing";

    LocalPortDownFilter filter;
    EXPECT_EQ(filter.FilterNodes(nodes, nodeMgr, accMgr, req), UBSE_SCHEDULER_ERROR_INVAL);
}

TEST_F(TestSchedulerFilterManager, LocalPortDownFilterShareEmptyImportNodeIdUnaffected)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    auto lender = MakeClosSwitchNodeInfo("2", 0, nodeController::PortStatus::UP);
    ASSERT_NO_FATAL_FAILURE(RegisterClosNodes(nodeMgr, {lender}));

    std::vector<NodeInfo> nodes = {MakeCandidateNode("2", 0)};
    SchedulerRequest req;
    req.requestMode_ = RequestMode::SHARE;
    req.requestNodeId_ = "1";
    req.importNodeId_.clear();

    LocalPortDownFilter filter;
    EXPECT_EQ(filter.FilterNodes(nodes, nodeMgr, accMgr, req), UBSE_OK);
    ASSERT_EQ(nodes.size(), 1u);
    EXPECT_EQ(nodes[0].nodeId, "2");
    EXPECT_TRUE(filter.GetRejectedNodes().empty());
}

TEST_F(TestSchedulerFilterManager, LocalPortDownFilterClosBorrowRemovesOnlyDownLenderSocket)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    auto borrower = MakeClosSwitchNodeInfo("1", 0, nodeController::PortStatus::UP);
    auto lender = MakeClosSwitchNodeInfo("2", 0, nodeController::PortStatus::DOWN);
    AddSocket(lender, 1, 1, nodeController::PortStatus::UP);
    ASSERT_NO_FATAL_FAILURE(RegisterClosNodes(nodeMgr, {borrower, lender}));

    std::vector<NodeInfo> nodes = {MakeCandidateNodeWithSockets("2", {0, 1})};
    SchedulerRequest req;
    req.requestMode_ = RequestMode::BORROW;
    req.requestNodeId_ = "1";
    req.importNodeId_ = "1";

    LocalPortDownFilter filter;
    EXPECT_EQ(filter.FilterNodes(nodes, nodeMgr, accMgr, req), UBSE_OK);
    ASSERT_EQ(nodes.size(), 1u);
    EXPECT_EQ(nodes[0].nodeId, "2");
    ASSERT_EQ(nodes[0].socketInfos.size(), 1u);
    EXPECT_EQ(nodes[0].socketInfos[0].socketId, 1u);
    ASSERT_EQ(filter.GetRejectedNodes().size(), 1u);
    EXPECT_EQ(filter.GetRejectedNodes()[0].nodeId, "2");
}

} // namespace ubse::mem::scheduler::ut
