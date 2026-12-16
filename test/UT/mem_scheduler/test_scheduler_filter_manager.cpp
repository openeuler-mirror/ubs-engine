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
using nodeController::PortStatus;
using NodeSockets = std::vector<std::pair<NodeId, SocketId>>;

struct ClosSocketSpec {
    uint32_t socketId;
    uint32_t portId;
    PortStatus status = PortStatus::UP;
};

nodeController::UbseNodeInfo MakeClosNode(const std::string& nodeId, std::initializer_list<ClosSocketSpec> sockets)
{
    nodeController::UbseNodeInfo info{};
    info.nodeId = nodeId;
    info.hostName = "host-" + nodeId;
    info.allocator = nodeController::UbseAllocator::BUDDY_HIGHMEM;
    info.blockSize = 128;
    info.isLender = true;
    info.clusterState = nodeController::UbseNodeClusterState::UBSE_NODE_WORKING;
    uint32_t index = 0;
    for (const auto& spec : sockets) {
        nodeController::UbseNumaInfo numa{};
        numa.location = {nodeId, index};
        numa.socketId = spec.socketId;
        numa.size = 4096;
        numa.freeSize = 2048;
        info.numaInfos[numa.location] = numa;
        nodeController::UbseCpuInfo cpu{};
        cpu.socketId = spec.socketId;
        cpu.chipId = std::to_string(index);
        nodeController::UbsePortInfo port{};
        port.portId = std::to_string(spec.portId);
        port.portStatus = spec.status;
        port.remoteSlotId = "-";
        port.remoteChipId = "-";
        cpu.portInfos[port.portId] = port;
        info.cpuInfos[{nodeId, index++}] = cpu;
    }
    return info;
}

void RegisterClosNodes(SchedulerNodeManager& nodeMgr, std::initializer_list<nodeController::UbseNodeInfo> nodeInfos)
{
    std::unordered_map<NodeId, nodeController::UbseNodeInfo> nodeMap;
    for (const auto& info : nodeInfos) {
        ASSERT_EQ(nodeMgr.UpdateNodeInfo(info), UBSE_OK);
        nodeMap[info.nodeId] = info;
    }
    ASSERT_EQ(nodeMgr.UpdateAllLinkInfo(nodeMap), UBSE_OK);
}

NodeInfo MakeCandidate(const std::string& nodeId, std::initializer_list<SocketId> socketIds)
{
    NodeInfo candidate{nodeId, {}};
    for (SocketId socketId : socketIds) {
        candidate.socketInfos.push_back(SocketInfo{socketId, {socketId}});
    }
    return candidate;
}

NodeSockets CollectSockets(const std::vector<NodeInfo>& nodes)
{
    NodeSockets res;
    for (const auto& node : nodes) {
        for (const auto& socket : node.socketInfos) {
            res.emplace_back(node.nodeId, socket.socketId);
        }
    }
    return res;
}
} // namespace

TEST_F(TestSchedulerFilterManager, SocketAffinityFilterClosRequiresSameSocketAndCommonUpPort)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    ASSERT_NO_FATAL_FAILURE(RegisterClosNodes(
        nodeMgr,
        {MakeClosNode("1", {{0, 1}, {1, 2}}), MakeClosNode("2", {{0, 1}, {1, 1}}), MakeClosNode("3", {{0, 2}})}));

    // BORROW: self-node restricted to affinity socket; remote kept only on matching socket + common UP port.
    std::vector<NodeInfo> nodes = {MakeCandidate("1", {0, 1}), MakeCandidate("2", {0, 1}), MakeCandidate("3", {0})};
    SchedulerRequest req;
    req.requestNodeId_ = "99";
    req.importNodeId_ = "1";
    req.SetParam("affinitySocketId", 0);
    req.SetParam("isClosType", true);
    SocketAffinityFilter filter;
    EXPECT_EQ(filter.FilterNodes(nodes, nodeMgr, accMgr, req), UBSE_OK);
    EXPECT_EQ(CollectSockets(nodes), (NodeSockets{{"1", 0}, {"2", 0}}));

    // SHARE fallback: empty importNodeId_ falls back to requestNodeId_.
    nodes = {MakeCandidate("2", {0, 1}), MakeCandidate("3", {0})};
    SchedulerRequest shareReq;
    shareReq.requestMode_ = RequestMode::SHARE;
    shareReq.requestNodeId_ = "1";
    shareReq.SetParam("affinitySocketId", 0);
    shareReq.SetParam("isClosType", true);
    EXPECT_EQ(filter.FilterNodes(nodes, nodeMgr, accMgr, shareReq), UBSE_OK);
    EXPECT_EQ(CollectSockets(nodes), (NodeSockets{{"2", 0}}));

    // Borrower affinity socket DOWN clears all candidates even if another socket is UP.
    ASSERT_NO_FATAL_FAILURE(RegisterClosNodes(
        nodeMgr, {MakeClosNode("1", {{0, 1, PortStatus::DOWN}, {1, 1}}), MakeClosNode("2", {{0, 1}})}));
    nodes = {MakeCandidate("2", {0})};
    SocketAffinityFilter downFilter;
    EXPECT_EQ(downFilter.FilterNodes(nodes, nodeMgr, accMgr, req), UBSE_OK);
    EXPECT_TRUE(nodes.empty());
    ASSERT_EQ(downFilter.GetRejectedNodes().size(), 1u);
    EXPECT_EQ(downFilter.GetRejectedNodes()[0].nodeId, "1");
}

TEST_F(TestSchedulerFilterManager, LocalPortDownFilterClosBorrowRequiresSameSocketCommonUpPort)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    ASSERT_NO_FATAL_FAILURE(
        RegisterClosNodes(nodeMgr, {MakeClosNode("1", {{0, 1}, {1, 2, PortStatus::DOWN}}),
                                    MakeClosNode("2", {{0, 1}, {1, 2}, {2, 1}}), MakeClosNode("3", {{0, 9}})}));

    // Only matching socket + common UP port is kept; borrower DOWN/missing socket and disjoint UP port are rejected.
    std::vector<NodeInfo> nodes = {MakeCandidate("2", {0, 1, 2}), MakeCandidate("3", {0})};
    SchedulerRequest req;
    req.requestMode_ = RequestMode::BORROW;
    req.requestNodeId_ = "99";
    req.importNodeId_ = "1";
    LocalPortDownFilter filter;
    EXPECT_EQ(filter.FilterNodes(nodes, nodeMgr, accMgr, req), UBSE_OK);
    EXPECT_EQ(CollectSockets(nodes), (NodeSockets{{"2", 0}}));

    // All borrower ports DOWN clears all candidates.
    ASSERT_NO_FATAL_FAILURE(RegisterClosNodes(
        nodeMgr,
        {MakeClosNode("1", {{0, 1, PortStatus::DOWN}, {1, 2, PortStatus::DOWN}}), MakeClosNode("2", {{0, 1}})}));
    nodes = {MakeCandidate("2", {0})};
    LocalPortDownFilter downFilter;
    EXPECT_EQ(downFilter.FilterNodes(nodes, nodeMgr, accMgr, req), UBSE_OK);
    EXPECT_TRUE(nodes.empty());
    ASSERT_EQ(downFilter.GetRejectedNodes().size(), 1u);
    EXPECT_EQ(downFilter.GetRejectedNodes()[0].nodeId, "1");
}

TEST_F(TestSchedulerFilterManager, LocalPortDownFilterClosBorrowInvalidImportNodeAndShareMode)
{
    SchedulerNodeManager nodeMgr;
    SchedulerAccountManager accMgr;
    ASSERT_NO_FATAL_FAILURE(RegisterClosNodes(nodeMgr, {MakeClosNode("2", {{0, 1, PortStatus::DOWN}, {1, 2}})}));

    std::vector<NodeInfo> nodes = {MakeCandidate("2", {0, 1})};
    SchedulerRequest borrowReq;
    borrowReq.requestMode_ = RequestMode::BORROW;
    borrowReq.importNodeId_ = "missing";
    LocalPortDownFilter filter;
    EXPECT_EQ(filter.FilterNodes(nodes, nodeMgr, accMgr, borrowReq), UBSE_SCHEDULER_ERROR_INVAL);

    SchedulerRequest shareReq;
    shareReq.requestMode_ = RequestMode::SHARE;
    shareReq.requestNodeId_ = "1";
    EXPECT_EQ(filter.FilterNodes(nodes, nodeMgr, accMgr, shareReq), UBSE_OK);
    EXPECT_EQ(CollectSockets(nodes), (NodeSockets{{"2", 1}}));
}

} // namespace ubse::mem::scheduler::ut
