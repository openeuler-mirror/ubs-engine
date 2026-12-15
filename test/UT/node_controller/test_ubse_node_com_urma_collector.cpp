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

#include "test_ubse_node_com_urma_collector.h"
#include <atomic>
#include <chrono>
#include <future>
#include <thread>
#include "ubse_error.h"
#include "ubse_mti_eid_interface.h"
#include "ubse_mti_interface.h"
#include "ubse_node_mgr.h"
#include "ubse_smbios.h"
namespace ubse::node_controller::ut {
using namespace ubse::adapter_plugins::mti;
using namespace ubse::adapter_plugins::smbios;
using namespace ubse::urma;
using namespace ubse::utils;
using namespace ubse::nodeMgr;

namespace {
std::promise<void>* gMtiEnteredPromise = nullptr;
std::shared_future<void>* gMtiReleaseFuture = nullptr;

std::map<UbseMtiIouInfo, UbseMtiEidGroup> BuildSocketComEids(size_t ubpuCount)
{
    std::map<UbseMtiIouInfo, UbseMtiEidGroup> eids;
    for (size_t i = 0; i < ubpuCount; ++i) {
        const std::string idx = std::to_string(i);
        eids[UbseMtiIouInfo("1", idx, "0")] =
            UbseMtiEidGroup{"entity" + idx, "primary" + idx, {{"port" + idx, "peid" + idx}}};
    }
    return eids;
}

std::map<UbseMtiIouInfo, UbseMtiEidGroup> BuildTwoSocketComEids()
{
    return BuildSocketComEids(2U);
}

UbseResult MockOneUbpuGetMtiComEid(UbseMtiInterface*, std::map<UbseMtiIouInfo, UbseMtiEidGroup>& comUrmaInfoMap)
{
    comUrmaInfoMap = BuildSocketComEids(1U);
    return UBSE_OK;
}

UbseResult MockFourUbpuGetMtiComEid(UbseMtiInterface*, std::map<UbseMtiIouInfo, UbseMtiEidGroup>& comUrmaInfoMap)
{
    comUrmaInfoMap = BuildSocketComEids(4U);
    return UBSE_OK;
}

UbseResult MockEmptyGetMtiComEid(UbseMtiInterface*, std::map<UbseMtiIouInfo, UbseMtiEidGroup>& comUrmaInfoMap)
{
    comUrmaInfoMap.clear();
    return UBSE_OK;
}

UbseResult MockBlockingGetMtiComEid(UbseMtiInterface*, std::map<UbseMtiIouInfo, UbseMtiEidGroup>& comUrmaInfoMap)
{
    if (gMtiEnteredPromise != nullptr) {
        gMtiEnteredPromise->set_value();
    }
    if (gMtiReleaseFuture != nullptr) {
        gMtiReleaseFuture->wait();
    }
    comUrmaInfoMap = BuildTwoSocketComEids();
    return UBSE_OK;
}

UbseResult MockFastGetMtiComEid(UbseMtiInterface*, std::map<UbseMtiIouInfo, UbseMtiEidGroup>& comUrmaInfoMap)
{
    comUrmaInfoMap = BuildTwoSocketComEids();
    return UBSE_OK;
}

UbseResult MockOverwriteEidSimple(uint32_t serverIdx, const std::string& baseEid, std::string& result)
{
    result = baseEid + "_s" + std::to_string(serverIdx);
    return UBSE_OK;
}

template <size_t Count>
UbseResult MockGetMtiComEidWithErrorIo(UbseMtiInterface*, std::map<UbseMtiIouInfo, UbseMtiEidGroup>& comUrmaInfoMap)
{
    comUrmaInfoMap = BuildSocketComEids(Count);
    return UBSE_ERROR_IO;
}
} // namespace

void TestUbseNodeComUrmaCollector::SetUp()
{
    Test::SetUp();
}

void TestUbseNodeComUrmaCollector::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestUbseNodeComUrmaCollector, GetAllHostPlanningBondings)
{
    // 构造两个节点的静态信息：node "1" 有 2 个 FE，node "2" 有 1 个 FE
    std::vector<UbseNodeStaticInfo> clusterNodes;
    UbseNodeStaticInfo node1{};
    node1.nodeId = "1";
    node1.bonding0Eid = "devEid1";
    node1.feEidList["1"] = UbseMtiEidGroup{"entityId1", "primaryEid1", {{"port1", "eid1"}}};
    node1.feEidList["2"] = UbseMtiEidGroup{"entityId2", "primaryEid2", {{"port2", "eid2"}}};
    UbseNodeStaticInfo node2{};
    node2.nodeId = "2";
    node2.bonding0Eid = "devEid2";
    node2.feEidList["3"] = UbseMtiEidGroup{"entityId3", "primaryEid3", {{"port3", "eid3"}}};
    clusterNodes = {node1, node2};

    MOCKER_CPP(ubse::nodeMgr::GetAllNodes).stubs().will(returnValue(clusterNodes));

    UbseNodeComUrmaCollector collector;
    std::vector<UbseUrmaUvsNodeInfo> hostUrmaInfos;
    auto ret = collector.GetAllHostPlanningBondings(hostUrmaInfos);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(hostUrmaInfos.size(), 2U);

    // 校验 node "1"：urmaDevEid 与 feList 数量
    EXPECT_EQ(hostUrmaInfos[0].nodeId, "1");
    EXPECT_EQ(hostUrmaInfos[0].devList.size(), 1U);
    EXPECT_EQ(hostUrmaInfos[0].devList[0].urmaDevEid, "devEid1");
    EXPECT_EQ(hostUrmaInfos[0].devList[0].feList.size(), 2U);
    EXPECT_EQ(hostUrmaInfos[0].devList[0].feList[0].ubpuId, "1");
    EXPECT_EQ(hostUrmaInfos[0].devList[0].feList[0].entityId, "entityId1");
    EXPECT_EQ(hostUrmaInfos[0].devList[0].feList[0].primaryEid, "primaryEid1");
    EXPECT_EQ(hostUrmaInfos[0].devList[0].feList[0].portEid["port1"], "eid1");
    EXPECT_EQ(hostUrmaInfos[0].devList[0].feList[1].ubpuId, "2");
    EXPECT_EQ(hostUrmaInfos[0].devList[0].feList[1].entityId, "entityId2");
    EXPECT_EQ(hostUrmaInfos[0].devList[0].feList[1].primaryEid, "primaryEid2");
    EXPECT_EQ(hostUrmaInfos[0].devList[0].feList[1].portEid["port2"], "eid2");

    // 校验 node "2"：urmaDevEid 与 feList 数量
    EXPECT_EQ(hostUrmaInfos[1].nodeId, "2");
    EXPECT_EQ(hostUrmaInfos[1].devList.size(), 1U);
    EXPECT_EQ(hostUrmaInfos[1].devList[0].urmaDevEid, "devEid2");
    EXPECT_EQ(hostUrmaInfos[1].devList[0].feList.size(), 1U);
    EXPECT_EQ(hostUrmaInfos[1].devList[0].feList[0].ubpuId, "3");
    EXPECT_EQ(hostUrmaInfos[1].devList[0].feList[0].entityId, "entityId3");
    EXPECT_EQ(hostUrmaInfos[1].devList[0].feList[0].primaryEid, "primaryEid3");
    EXPECT_EQ(hostUrmaInfos[1].devList[0].feList[0].portEid["port3"], "eid3");
}

// SetComUrma 内部经 GetAllHostPlanningBondings 调 ubse::nodeMgr::GetAllNodes，
// 需打桩返回非空节点，否则空集群在进入目标分支前提前返回 UBSE_ERROR
static void MockClusterNodesForSetComUrma()
{
    std::vector<UbseNodeStaticInfo> clusterNodes;
    UbseNodeStaticInfo node{};
    node.nodeId = "1";
    node.bonding0Eid = "devEid1";
    node.feEidList["1"] = UbseMtiEidGroup{"entityId1", "primaryEid1", {{"port1", "eid1"}}};
    clusterNodes = {node};
    MOCKER_CPP(ubse::nodeMgr::GetAllNodes).stubs().will(returnValue(clusterNodes));
}

TEST_F(TestUbseNodeComUrmaCollector, SetComUrmaInfo)
{
    UbseNodeComUrmaCollector collector;
    std::vector<PhysicalLink> physicalLinks;
    std::string curNodeId = "1";
    UbseUrmaUvsFe srcFe1{"1", "entityId1", "primaryEid1", {{"port1", "eid1"}}};
    UbseUrmaUvsFe srcFe2{"2", "entityId2", "primaryEid2", {{"port2", "eid2"}}};
    collector.comUrmaInfos[curNodeId].feList = {srcFe1, srcFe2};
    collector.comUrmaInfos[curNodeId].urmaDevEid = utils::GenerateUrmaDevEid(0, 1, 0, 0);
    MockClusterNodesForSetComUrma();
    UbseNodeInfo nodeInfo{};
    nodeInfo.nodeId = curNodeId;
    MOCKER_CPP(&UbseNodeController::GetCurNode).stubs().will(returnValue(nodeInfo));
    MOCKER_CPP(&UbseNodeController::IsHostBondingRegistered).stubs().will(returnValue(true));
    MOCKER_CPP(&UbsePushTopoAndBondingToUvs).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseActiveBonding).stubs().will(returnValue(UBSE_OK));
    auto ret = collector.SetComUrma(physicalLinks, true);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseNodeComUrmaCollector, SetComUrmaInfo_CurNodeEmpty)
{
    UbseNodeComUrmaCollector collector;
    std::vector<PhysicalLink> physicalLinks;
    std::string curNodeId = "1";
    collector.comUrmaInfos[curNodeId].urmaDevEid = utils::GenerateUrmaDevEid(0, 1, 0, 0);
    UbseNodeInfo nodeInfo{};
    MOCKER_CPP(&UbseNodeController::GetCurNode).stubs().will(returnValue(nodeInfo));
    auto ret = collector.SetComUrma(physicalLinks, true);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseNodeComUrmaCollector, SetComUrmaInfo_HostBondingNotRegist)
{
    UbseNodeComUrmaCollector collector;
    std::vector<PhysicalLink> physicalLinks;
    std::string curNodeId = "1";
    collector.comUrmaInfos[curNodeId].urmaDevEid = utils::GenerateUrmaDevEid(0, 1, 0, 0);
    MockClusterNodesForSetComUrma();
    UbseNodeInfo nodeInfo{};
    nodeInfo.nodeId = curNodeId;
    MOCKER_CPP(&UbseNodeController::GetCurNode).stubs().will(returnValue(nodeInfo));
    MOCKER_CPP(&UbseNodeController::IsHostBondingRegistered).stubs().will(returnValue(false));
    auto ret = collector.SetComUrma(physicalLinks, true);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseNodeComUrmaCollector, SetComUrmaInfo_PushTopoFailed)
{
    UbseNodeComUrmaCollector collector;
    std::vector<PhysicalLink> physicalLinks;
    std::string curNodeId = "1";
    collector.comUrmaInfos[curNodeId].urmaDevEid = utils::GenerateUrmaDevEid(0, 1, 0, 0);
    MockClusterNodesForSetComUrma();
    UbseNodeInfo nodeInfo{};
    nodeInfo.nodeId = curNodeId;
    MOCKER_CPP(&UbseNodeController::GetCurNode).stubs().will(returnValue(nodeInfo));
    MOCKER_CPP(&UbseNodeController::IsHostBondingRegistered).stubs().will(returnValue(true));
    MOCKER_CPP(&UbsePushTopoAndBondingToUvs).stubs().will(returnValue(UBSE_ERROR));
    auto ret = collector.SetComUrma(physicalLinks, true);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseNodeComUrmaCollector, FillComUrmaInfoClos_Failed)
{
    adapter_plugins::mti::UbseMtiNodeInfo nodeInfo{"1", "eid1"};
    adapter_plugins::mti::UbseMtiInterface& mtiInterface = adapter_plugins::mti::UbseMtiInterface::GetInstance();
    MOCKER_CPP_VIRTUAL(mtiInterface, &adapter_plugins::mti::UbseMtiInterface::GetLocalNodeInfo)
        .stubs()
        .with(outBound(nodeInfo))
        .will(returnValue(UBSE_OK));
    MOCKER_CPP_VIRTUAL(mtiInterface, &adapter_plugins::mti::UbseMtiInterface::GetMtiComEid)
        .stubs()
        .will(returnValue(UBSE_ERROR));

    UbseNodeComUrmaCollector collector;
    auto ret = collector.FillComUrmaInfoClos();
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseNodeComUrmaCollector, FillComUrmaInfoClos_FailedRollback)
{
    // 刷新失败时必须回滚，保留旧的规划信息，避免瞬态失败毁掉可用数据
    adapter_plugins::mti::UbseMtiInterface& mtiInterface = adapter_plugins::mti::UbseMtiInterface::GetInstance();
    MOCKER_CPP_VIRTUAL(mtiInterface, &adapter_plugins::mti::UbseMtiInterface::GetLocalNodeInfo)
        .stubs()
        .will(returnValue(UBSE_ERROR));

    UbseNodeComUrmaCollector collector;
    UbseUrmaUvsFe srcFe{"1", "entityId1", "primaryEid1", {{"port1", "eid1"}}};
    collector.comUrmaInfos["1"].urmaDevEid = utils::GenerateUrmaDevEid(0, 1, 0, 0);
    collector.comUrmaInfos["1"].feList = {srcFe};

    auto ret = collector.FillComUrmaInfoClos();
    EXPECT_EQ(ret, UBSE_ERROR);
    EXPECT_EQ(collector.comUrmaInfos.size(), 1U);
    EXPECT_EQ(collector.comUrmaInfos["1"].urmaDevEid, utils::GenerateUrmaDevEid(0, 1, 0, 0));
    EXPECT_EQ(collector.comUrmaInfos["1"].feList.size(), 1U);
}

TEST_F(TestUbseNodeComUrmaCollector, ProcessClusterNode)
{
    UbseNodeComUrmaCollector collector;
    std::string curNodeId = "1";
    UbseUrmaUvsFe srcFe1{"1", "entityId1", "primaryEid1", {{"port1", "eid1"}}};
    UbseUrmaUvsFe srcFe2{"2", "entityId2", "primaryEid2", {{"port2", "eid2"}}};
    UbseNodeComUrmaCollector::ComUrmaInfoMap targetInfos;
    targetInfos[curNodeId].feList = {srcFe1, srcFe2};
    targetInfos[curNodeId].urmaDevEid = utils::GenerateUrmaDevEid(0, 1, 0, 0);
    uint32_t serverIdx = 0;

    // 测试当前节点跳过处理场景
    auto ret = collector.ProcessClusterNode(targetInfos, curNodeId, serverIdx);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_TRUE(collector.comUrmaInfos.empty());

    // 测试ProcessFeDevice失败场景
    MOCKER_CPP(&OverwriteEid).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
    serverIdx = 1; // targetNodeId = 2 (1+1)
    ret = collector.ProcessClusterNode(targetInfos, curNodeId, serverIdx);
    EXPECT_EQ(ret, UBSE_ERROR);
    EXPECT_EQ(targetInfos.count("2"), 0U);
    EXPECT_TRUE(collector.comUrmaInfos.empty());

    // 测试正常处理流程
    serverIdx = 1;
    ret = collector.ProcessClusterNode(targetInfos, curNodeId, serverIdx);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(targetInfos.size(), 2U);
    EXPECT_EQ(targetInfos["2"].urmaDevEid, utils::GenerateUrmaDevEid(0, 2, 0, 0));
    EXPECT_EQ(targetInfos["2"].feList.size(), 2U);
    EXPECT_TRUE(collector.comUrmaInfos.empty());
}

TEST_F(TestUbseNodeComUrmaCollector, GetPlanningHostBondingByNodeId)
{
    UbseNodeComUrmaCollector collector;
    std::string curNodeId = "1";
    std::vector<UbseUrmaUvsNodeInfo> hostUrmaInfos;
    UbseUrmaUvsFe srcFe1{"1", "entityId1", "primaryEid1", {{"port1", "eid1"}}};
    UbseUrmaUvsFe srcFe2{"2", "entityId2", "primaryEid2", {{"port2", "eid2"}}};
    collector.comUrmaInfos[curNodeId].feList = {srcFe1, srcFe2};
    collector.comUrmaInfos[curNodeId].urmaDevEid = utils::GenerateUrmaDevEid(0, 2, 0, 0);

    auto ret = collector.GetPlanningHostBondingByNodeId(curNodeId, hostUrmaInfos);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(hostUrmaInfos.size(), 1);
    EXPECT_EQ(hostUrmaInfos[0].nodeId, "1");
    EXPECT_EQ(hostUrmaInfos[0].devList.size(), 1);
    EXPECT_EQ(hostUrmaInfos[0].devList[0].urmaDevEid, utils::GenerateUrmaDevEid(0, 2, 0, 0));
    EXPECT_EQ(hostUrmaInfos[0].devList[0].feList.size(), 2);
    EXPECT_EQ(hostUrmaInfos[0].devList[0].feList[0].primaryEid, "primaryEid1");
    EXPECT_EQ(hostUrmaInfos[0].devList[0].feList[0].entityId, "entityId1");
    EXPECT_EQ(hostUrmaInfos[0].devList[0].feList[0].portEid["port1"], "eid1");
    EXPECT_EQ(hostUrmaInfos[0].devList[0].feList[1].primaryEid, "primaryEid2");
    EXPECT_EQ(hostUrmaInfos[0].devList[0].feList[1].entityId, "entityId2");
    EXPECT_EQ(hostUrmaInfos[0].devList[0].feList[1].portEid["port2"], "eid2");

    ret = collector.GetPlanningHostBondingByNodeId("2", hostUrmaInfos);
    EXPECT_EQ(ret, UBSE_ERROR);
    EXPECT_EQ(hostUrmaInfos.size(), 0);
}

TEST_F(TestUbseNodeComUrmaCollector, GetCurNodeIouList)
{
    UbseNodeComUrmaCollector collector;
    std::vector<UbseMtiIouInfo> iouList;
    adapter_plugins::mti::UbseMtiInterface& mtiInterface = adapter_plugins::mti::UbseMtiInterface::GetInstance();
    MOCKER_CPP_VIRTUAL(mtiInterface, &adapter_plugins::mti::UbseMtiInterface::GetCurNodeTopo)
        .stubs()
        .will(returnValue(UBSE_OK));

    auto ret = collector.GetCurNodeIouList(iouList);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseNodeComUrmaCollector, GetCurNodeIouList_Failed)
{
    UbseNodeComUrmaCollector collector;
    std::vector<UbseMtiIouInfo> iouList;
    adapter_plugins::mti::UbseMtiInterface& mtiInterface = adapter_plugins::mti::UbseMtiInterface::GetInstance();
    MOCKER_CPP_VIRTUAL(mtiInterface, &adapter_plugins::mti::UbseMtiInterface::GetCurNodeTopo)
        .stubs()
        .will(returnValue(UBSE_ERROR));

    auto ret = collector.GetCurNodeIouList(iouList);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseNodeComUrmaCollector, ComUrmaFailurePreservesCache)
{
    struct Row {
        const char* tag;
        void (*run)();
    };
    const Row rows[] = {
        {"missing node",
         [] {
             UbseNodeComUrmaCollector collector;
             std::vector<PhysicalLink> physicalLinks;
             MockClusterNodesForSetComUrma();
             UbseNodeInfo nodeInfo{};
             nodeInfo.nodeId = "1";
             MOCKER_CPP(&UbseNodeController::GetCurNode).stubs().will(returnValue(nodeInfo));
             MOCKER_CPP(&UbseNodeController::IsHostBondingRegistered).stubs().will(returnValue(true));
             MOCKER_CPP(&UbsePushTopoAndBondingToUvs).stubs().will(returnValue(UBSE_OK));
             MOCKER_CPP(&UbseActiveBonding).expects(never()).will(returnValue(UBSE_OK));

             auto ret = collector.SetComUrma(physicalLinks, true);
             EXPECT_EQ(ret, UBSE_ERROR);
             EXPECT_TRUE(collector.comUrmaInfos.empty());
         }},
        {"empty bonding EID",
         [] {
             UbseNodeComUrmaCollector collector;
             UbseUrmaUvsFe cachedFe{"0", "entity0", "primary0", {{"port0", "peid0"}}};
             collector.comUrmaInfos["1"].urmaDevEid = "";
             collector.comUrmaInfos["1"].feList = {cachedFe};
             std::vector<PhysicalLink> physicalLinks;
             MockClusterNodesForSetComUrma();
             UbseNodeInfo nodeInfo{};
             nodeInfo.nodeId = "1";
             MOCKER_CPP(&UbseNodeController::GetCurNode).stubs().will(returnValue(nodeInfo));
             MOCKER_CPP(&UbseNodeController::IsHostBondingRegistered).stubs().will(returnValue(true));
             MOCKER_CPP(&UbsePushTopoAndBondingToUvs).stubs().will(returnValue(UBSE_OK));
             MOCKER_CPP(&UbseActiveBonding).expects(never()).will(returnValue(UBSE_OK));

             auto ret = collector.SetComUrma(physicalLinks, true);
             EXPECT_EQ(ret, UBSE_ERROR);
             ASSERT_EQ(collector.comUrmaInfos.size(), 1U);
             EXPECT_TRUE(collector.comUrmaInfos["1"].urmaDevEid.empty());
             ASSERT_EQ(collector.comUrmaInfos["1"].feList.size(), 1U);
             EXPECT_EQ(collector.comUrmaInfos["1"].feList[0].primaryEid, "primary0");
         }},
        {"cluster failure",
         [] {
             auto& mtiInterface = adapter_plugins::mti::UbseMtiInterface::GetInstance();
             MOCKER_CPP_VIRTUAL(mtiInterface, &adapter_plugins::mti::UbseMtiInterface::GetClusterNodeInfoList)
                 .stubs()
                 .will(returnValue(UBSE_ERROR));

             UbseNodeComUrmaCollector collector;
             UbseUrmaUvsFe srcFe{"1", "entityId1", "primaryEid1", {{"port1", "eid1"}}};
             collector.comUrmaInfos["1"].urmaDevEid = "old_eid_1";
             collector.comUrmaInfos["1"].feList = {srcFe};

             auto ret = collector.FillComUrmaInfo();
             EXPECT_EQ(ret, UBSE_ERROR);
             ASSERT_EQ(collector.comUrmaInfos.size(), 1U);
             EXPECT_EQ(collector.comUrmaInfos["1"].urmaDevEid, "old_eid_1");
             EXPECT_EQ(collector.comUrmaInfos["1"].feList.size(), 1U);
         }},
        {"empty EID map",
         [] {
             UbseMtiNodeInfo localNode{"1", "dev_eid_1"};
             auto& mtiInterface = UbseMtiInterface::GetInstance();
             MOCKER_CPP_VIRTUAL(mtiInterface, &UbseMtiInterface::GetLocalNodeInfo)
                 .stubs()
                 .with(outBound(localNode))
                 .will(returnValue(UBSE_OK));
             MOCKER_CPP_VIRTUAL(mtiInterface, &UbseMtiInterface::GetMtiComEid)
                 .stubs()
                 .will(invoke(MockEmptyGetMtiComEid));

             // Empty collector stays empty on empty EID map
             UbseNodeComUrmaCollector emptyCollector;
             EXPECT_FALSE(emptyCollector.HasComUrmaInfo());
             EXPECT_EQ(emptyCollector.FillComUrmaInfoClos(), UBSE_ERROR);
             EXPECT_FALSE(emptyCollector.HasComUrmaInfo());

             // Populated collector preserves previous cache on empty EID map
             UbseNodeComUrmaCollector populatedCollector;
             UbseUrmaUvsFe cachedFe{"0", "cachedEntity", "cachedPrimary", {{"port0", "cachedPort"}}};
             populatedCollector.comUrmaInfos["1"].urmaDevEid = "cached_dev_eid";
             populatedCollector.comUrmaInfos["1"].feList = {cachedFe};
             EXPECT_TRUE(populatedCollector.HasComUrmaInfo());

             EXPECT_EQ(populatedCollector.FillComUrmaInfoClos(), UBSE_ERROR);
             EXPECT_TRUE(populatedCollector.HasComUrmaInfo());
             ASSERT_EQ(populatedCollector.comUrmaInfos.size(), 1U);
             EXPECT_EQ(populatedCollector.comUrmaInfos["1"].urmaDevEid, "cached_dev_eid");
             ASSERT_EQ(populatedCollector.comUrmaInfos["1"].feList.size(), 1U);
             EXPECT_EQ(populatedCollector.comUrmaInfos["1"].feList[0].primaryEid, "cachedPrimary");
         }},
    };
    for (const auto& row : rows) {
        GlobalMockObject::verify();
        SCOPED_TRACE(row.tag);
        row.run();
    }
}

namespace {
void SeedOldSnapshot(UbseNodeComUrmaCollector& collector)
{
    UbseUrmaUvsFe oldFe{"0", "oldEntity", "oldPrimary", {{"port0", "oldPortEid"}}};
    collector.comUrmaInfos["1"].urmaDevEid = "old_eid_1";
    collector.comUrmaInfos["1"].feList = {oldFe};
    collector.comUrmaInfos["2"].urmaDevEid = "old_eid_2";
    collector.comUrmaInfos["2"].feList = {oldFe};
}

void AssertOldSnapshotPreserved(const UbseNodeComUrmaCollector& collector)
{
    ASSERT_EQ(collector.comUrmaInfos.size(), 2U);
    EXPECT_EQ(collector.comUrmaInfos.at("1").urmaDevEid, "old_eid_1");
    ASSERT_EQ(collector.comUrmaInfos.at("1").feList.size(), 1U);
    EXPECT_EQ(collector.comUrmaInfos.at("1").feList[0].primaryEid, "oldPrimary");
    EXPECT_EQ(collector.comUrmaInfos.at("2").urmaDevEid, "old_eid_2");
    ASSERT_EQ(collector.comUrmaInfos.at("2").feList.size(), 1U);
    EXPECT_EQ(collector.comUrmaInfos.at("2").feList[0].primaryEid, "oldPrimary");
}

void StubRefresh(const std::string& eid, decltype(&MockFastGetMtiComEid) getEid)
{
    UbseMtiNodeInfo localNode{"1", eid};
    auto& mtiInterface = UbseMtiInterface::GetInstance();
    MOCKER_CPP_VIRTUAL(mtiInterface, &UbseMtiInterface::GetLocalNodeInfo)
        .stubs()
        .with(outBound(localNode))
        .will(returnValue(UBSE_OK));
    MOCKER_CPP_VIRTUAL(mtiInterface, &UbseMtiInterface::GetMtiComEid).stubs().will(invoke(getEid));
    MOCKER_CPP(&UbseSmbios::IsQemuVm).stubs().will(returnValue(true));
    MOCKER_CPP(&OverwriteEid).stubs().will(invoke(MockOverwriteEidSimple));
}

struct WriterGuard {
    std::promise<void>& release;
    std::thread& worker;
    void ReleaseAndJoin()
    {
        if (worker.joinable()) {
            release.set_value();
            worker.join();
            gMtiEnteredPromise = nullptr;
            gMtiReleaseFuture = nullptr;
        }
    }
    ~WriterGuard()
    {
        ReleaseAndJoin();
    }
};
} // namespace

TEST_F(TestUbseNodeComUrmaCollector, FillComUrmaInfoClos_ReaderSeesOldSnapshotWhileRefreshInFlight)
{
    UbseNodeComUrmaCollector collector;
    SeedOldSnapshot(collector);
    StubRefresh("new_eid_1", MockBlockingGetMtiComEid);

    std::promise<void> enteredPromise;
    auto enteredFuture = enteredPromise.get_future();
    std::promise<void> releasePromise;
    std::shared_future<void> releaseFuture = releasePromise.get_future().share();
    gMtiEnteredPromise = &enteredPromise;
    gMtiReleaseFuture = &releaseFuture;

    UbseResult writerRet = UBSE_ERROR;
    std::thread writer([&]() { writerRet = collector.FillComUrmaInfoClos(); });
    WriterGuard writerGuard{releasePromise, writer};

    // 等待写线程进入 MTI 查询阶段：带超时防止永久挂起，且读侧仍可读到完整旧快照（无空表窗口）
    ASSERT_EQ(enteredFuture.wait_for(std::chrono::seconds(5)), std::future_status::ready);
    std::vector<UbseUrmaUvsNodeInfo> infos;
    auto expectSnapshot = [&](const std::string& node, const std::string& eid, bool refreshed) {
        EXPECT_EQ(collector.GetPlanningHostBondingByNodeId(node, infos), UBSE_OK);
        ASSERT_EQ(infos.size(), 1U);
        EXPECT_EQ(infos[0].devList[0].urmaDevEid, eid);
        if (refreshed) {
            EXPECT_EQ(infos[0].devList[0].feList.size(), 2U);
        }
    };
    ASSERT_NO_FATAL_FAILURE(expectSnapshot("1", "old_eid_1", false));
    ASSERT_NO_FATAL_FAILURE(expectSnapshot("2", "old_eid_2", false));
    writerGuard.ReleaseAndJoin();
    EXPECT_EQ(writerRet, UBSE_OK);
    ASSERT_NO_FATAL_FAILURE(expectSnapshot("1", "new_eid_1", true));
    ASSERT_NO_FATAL_FAILURE(expectSnapshot("2", utils::GenerateUrmaDevEid(0, 2, 0, 0), true));
}

TEST_F(TestUbseNodeComUrmaCollector, FillComUrmaInfoClos_ConcurrentReadersDuringRepeatedRefreshes)
{
    StubRefresh("eid_node_1", MockFastGetMtiComEid);

    UbseNodeComUrmaCollector collector;
    ASSERT_EQ(collector.FillComUrmaInfoClos(), UBSE_OK);

    std::atomic<bool> stop{false};
    std::atomic<int> readyReaders{0};
    std::atomic<uint64_t> readFailures{0};
    std::atomic<uint64_t> readSuccesses{0};
    constexpr int readerThreads = 4;
    std::vector<std::thread> readers;
    readers.reserve(readerThreads);
    struct ReadersGuard {
        std::atomic<bool>& stopFlag;
        std::vector<std::thread>& threads;
        void StopAndJoin()
        {
            stopFlag.store(true, std::memory_order_relaxed);
            for (auto& reader : threads) {
                if (reader.joinable()) {
                    reader.join();
                }
            }
        }
        ~ReadersGuard()
        {
            StopAndJoin();
        }
    } readersGuard{stop, readers};

    for (int t = 0; t < readerThreads; ++t) {
        readers.emplace_back([&, t]() {
            const std::string targetNode = std::to_string((t % 8) + 1);
            std::vector<UbseUrmaUvsNodeInfo> infos;
            readyReaders.fetch_add(1, std::memory_order_release);
            while (!stop.load(std::memory_order_relaxed)) {
                auto ret = collector.GetPlanningHostBondingByNodeId(targetNode, infos);
                if (ret != UBSE_OK || infos.size() != 1U || infos[0].devList.size() != 1U ||
                    infos[0].devList[0].feList.size() != 2U) {
                    readFailures.fetch_add(1, std::memory_order_relaxed);
                } else {
                    readSuccesses.fetch_add(1, std::memory_order_relaxed);
                }
                std::this_thread::yield();
            }
        });
    }

    const auto startDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (readyReaders.load(std::memory_order_acquire) < readerThreads &&
           std::chrono::steady_clock::now() < startDeadline) {
        std::this_thread::yield();
    }
    ASSERT_EQ(readyReaders.load(std::memory_order_acquire), readerThreads);

    constexpr int refreshRounds = 50;
    for (int i = 0; i < refreshRounds; ++i) {
        EXPECT_EQ(collector.FillComUrmaInfoClos(), UBSE_OK);
    }
    const auto readDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (readSuccesses.load(std::memory_order_relaxed) == 0U && std::chrono::steady_clock::now() < readDeadline) {
        std::this_thread::yield();
    }
    readersGuard.StopAndJoin();
    EXPECT_EQ(readFailures.load(), 0U);
    EXPECT_GT(readSuccesses.load(), 0U);
}

TEST_F(TestUbseNodeComUrmaCollector, FillComUrmaInfoClos_SetComUrmaByUbpuCount)
{
    struct CountCase {
        size_t count;
        UbseResult (*getEids)(UbseMtiInterface*, std::map<UbseMtiIouInfo, UbseMtiEidGroup>&);
    };
    const CountCase cases[] = {
        {0U, MockEmptyGetMtiComEid},
        {1U, MockOneUbpuGetMtiComEid},
        {2U, MockFastGetMtiComEid},
        {4U, MockFourUbpuGetMtiComEid},
    };
    for (const auto& testCase : cases) {
        GlobalMockObject::verify();
        SCOPED_TRACE(testCase.count);
        UbseMtiNodeInfo localNode{"1", "dev_eid_1"};
        auto& mtiInterface = UbseMtiInterface::GetInstance();
        MOCKER_CPP_VIRTUAL(mtiInterface, &UbseMtiInterface::GetLocalNodeInfo)
            .stubs()
            .with(outBound(localNode))
            .will(returnValue(UBSE_OK));
        MOCKER_CPP_VIRTUAL(mtiInterface, &UbseMtiInterface::GetMtiComEid).stubs().will(invoke(testCase.getEids));
        MOCKER_CPP(&UbseSmbios::IsQemuVm).stubs().will(returnValue(true));

        if (testCase.count != 2U) {
            MOCKER_CPP(&OverwriteEid).expects(never()).will(invoke(MockOverwriteEidSimple));

            UbseNodeComUrmaCollector emptyCollector;
            EXPECT_FALSE(emptyCollector.HasComUrmaInfo());
            EXPECT_EQ(emptyCollector.FillComUrmaInfoClos(), UBSE_ERROR);
            EXPECT_FALSE(emptyCollector.HasComUrmaInfo());
            EXPECT_TRUE(emptyCollector.comUrmaInfos.empty());

            UbseNodeComUrmaCollector populatedCollector;
            SeedOldSnapshot(populatedCollector);
            EXPECT_TRUE(populatedCollector.HasComUrmaInfo());
            EXPECT_EQ(populatedCollector.FillComUrmaInfoClos(), UBSE_ERROR);
            EXPECT_TRUE(populatedCollector.HasComUrmaInfo());
            AssertOldSnapshotPreserved(populatedCollector);
            continue;
        }

        MOCKER_CPP(&OverwriteEid).stubs().will(invoke(MockOverwriteEidSimple));
        UbseNodeComUrmaCollector collector;
        EXPECT_FALSE(collector.HasComUrmaInfo());
        EXPECT_EQ(collector.FillComUrmaInfoClos(), UBSE_OK);
        EXPECT_TRUE(collector.HasComUrmaInfo());
        ASSERT_EQ(collector.comUrmaInfos.size(), ubse::common::def::UBSE_CLOS_SIM_MAX_NODE_NUM);
        ASSERT_EQ(collector.comUrmaInfos["1"].feList.size(), 2U);
        EXPECT_EQ(collector.comUrmaInfos["1"].feList[0].primaryEid, "primary0");
        EXPECT_EQ(collector.comUrmaInfos["1"].feList[1].primaryEid, "primary1");
        ASSERT_EQ(collector.comUrmaInfos["2"].feList.size(), 2U);
        EXPECT_EQ(collector.comUrmaInfos["2"].feList[0].primaryEid, "primary0_s1");
        EXPECT_EQ(collector.comUrmaInfos["2"].feList[1].primaryEid, "primary1_s1");

        std::vector<UbseNodeStaticInfo> clusterNodes;
        UbseNodeStaticInfo staticNode{};
        staticNode.nodeId = "1";
        staticNode.bonding0Eid = "dev_eid_1";
        for (size_t i = 0; i < 2U; ++i) {
            const std::string idx = std::to_string(i);
            staticNode.feEidList[idx] =
                UbseMtiEidGroup{"entity" + idx, "primary" + idx, {{"port" + idx, "peid" + idx}}};
        }
        clusterNodes.push_back(staticNode);
        MOCKER_CPP(ubse::nodeMgr::GetAllNodes).stubs().will(returnValue(clusterNodes));

        UbseNodeInfo curNode{};
        curNode.nodeId = "1";
        MOCKER_CPP(&UbseNodeController::GetCurNode).stubs().will(returnValue(curNode));
        MOCKER_CPP(&UbseNodeController::IsHostBondingRegistered).stubs().will(returnValue(true));
        MOCKER_CPP(&UbsePushTopoAndBondingToUvs).stubs().will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseActiveBonding).stubs().will(returnValue(UBSE_OK));

        std::vector<PhysicalLink> physicalLinks;
        EXPECT_EQ(collector.SetComUrma(physicalLinks, true), UBSE_OK);
    }
}

TEST_F(TestUbseNodeComUrmaCollector, FillComUrmaInfoClos_MtiErrorTakesPrecedenceOverInvalidCount)
{
    struct ErrorCase {
        size_t count;
        UbseResult (*getEids)(UbseMtiInterface*, std::map<UbseMtiIouInfo, UbseMtiEidGroup>&);
    };
    const ErrorCase cases[] = {
        {0U, MockGetMtiComEidWithErrorIo<0U>},
        {1U, MockGetMtiComEidWithErrorIo<1U>},
        {4U, MockGetMtiComEidWithErrorIo<4U>},
    };
    for (const auto& testCase : cases) {
        GlobalMockObject::verify();
        SCOPED_TRACE(testCase.count);
        UbseMtiNodeInfo localNode{"1", "dev_eid_1"};
        auto& mtiInterface = UbseMtiInterface::GetInstance();
        MOCKER_CPP_VIRTUAL(mtiInterface, &UbseMtiInterface::GetLocalNodeInfo)
            .stubs()
            .with(outBound(localNode))
            .will(returnValue(UBSE_OK));
        MOCKER_CPP_VIRTUAL(mtiInterface, &UbseMtiInterface::GetMtiComEid).stubs().will(invoke(testCase.getEids));
        MOCKER_CPP(&OverwriteEid).expects(never()).will(invoke(MockOverwriteEidSimple));

        UbseNodeComUrmaCollector collector;
        SeedOldSnapshot(collector);
        EXPECT_EQ(collector.FillComUrmaInfoClos(), UBSE_ERROR_IO);
        AssertOldSnapshotPreserved(collector);
    }
}

TEST_F(TestUbseNodeComUrmaCollector, SetComUrmaInfo_ActivationFailurePropagates)
{
    UbseNodeComUrmaCollector collector;
    collector.comUrmaInfos["1"].urmaDevEid = "eid_node_1";
    std::vector<PhysicalLink> physicalLinks;
    MockClusterNodesForSetComUrma();
    UbseNodeInfo nodeInfo{};
    nodeInfo.nodeId = "1";
    MOCKER_CPP(&UbseNodeController::GetCurNode).stubs().will(returnValue(nodeInfo));
    MOCKER_CPP(&UbseNodeController::IsHostBondingRegistered).stubs().will(returnValue(true));
    MOCKER_CPP(&UbsePushTopoAndBondingToUvs).expects(once()).will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseActiveBonding).expects(once()).will(returnValue(UBSE_ERROR_INVAL));

    EXPECT_EQ(collector.SetComUrma(physicalLinks, true), UBSE_ERROR_INVAL);
}

TEST_F(TestUbseNodeComUrmaCollector, RefreshMtiComEid_ForwardsToMtiInterface)
{
    auto& mtiInterface = UbseMtiInterface::GetInstance();
    EXPECT_EQ(mtiInterface.UbseMtiInterface::RefreshMtiComEid(), UBSE_ERR_NOT_SUPPORTED);

    MOCKER_CPP_VIRTUAL(mtiInterface, &UbseMtiInterface::RefreshMtiComEid)
        .expects(exactly(3))
        .will(returnValue(UBSE_OK))
        .then(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_ERR_NOT_SUPPORTED));

    UbseNodeComUrmaCollector collector;
    EXPECT_EQ(collector.RefreshMtiComEid(), UBSE_OK);
    EXPECT_EQ(collector.RefreshMtiComEid(), UBSE_ERROR);
    EXPECT_EQ(collector.RefreshMtiComEid(), UBSE_ERR_NOT_SUPPORTED);
}
} // namespace ubse::node_controller::ut