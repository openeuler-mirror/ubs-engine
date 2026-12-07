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

#include "test_ubse_node_discovery_static_mode.h"

#include "ubse_node_mgr.h"
#include "src/adapter_plugins/mti/ubse_lcne_module.h"
#include "src/framework/node_mgr/static_mode/ubse_node_discovery_static_mode.cpp"

namespace ubse::nodeMgr {
using namespace ubse::mti;

void TestUbseNodeDiscoveryStaticMode::SetUp()
{
    Test::SetUp();
}

void TestUbseNodeDiscoveryStaticMode::TearDown()
{
    nodeMgr::UbseNodeStaticInfoMgr::GetInstance().nodes_.clear();
    Test::TearDown();
    GlobalMockObject::verify();
}

UbseResult MockUbseGetDevTopology(UbseLcneModule* this_, UbseDevTopology& devTopology)
{
    UbseDevName downDev("1", "1");
    UbseDeviceInfo emptyDeviceInfo{};
    UbseDevPortName downDevPortName("1", "1", "1", "1");
    UbseMtiCpuTopoPortInfo downCpuTopoPortInfo{};
    downCpuTopoPortInfo.portStatus = UbseMtiCpuTopoPortStatus::DOWN;
    devTopology[downDev] = {emptyDeviceInfo, {{downDevPortName, downCpuTopoPortInfo}}};

    UbseDevName invaildDev("str", "1");
    UbseDevPortName invaildName("2", "2", "2", "2");
    UbseMtiCpuTopoPortInfo invaildCpuTopoPortInfo{};
    invaildCpuTopoPortInfo.portStatus = UbseMtiCpuTopoPortStatus::UP;
    devTopology[invaildDev] = {emptyDeviceInfo, {{invaildName, invaildCpuTopoPortInfo}}};

    UbseDevName invaildRemoteDev("3", "3");
    UbseDevPortName invaildRemoteName("3", "3", "3", "3");
    UbseMtiCpuTopoPortInfo invaildRemoteCpuTopoPortInfo{};
    invaildRemoteCpuTopoPortInfo.portStatus = UbseMtiCpuTopoPortStatus::UP;
    invaildRemoteCpuTopoPortInfo.remoteSlotId = "str";
    devTopology[invaildRemoteDev] = {emptyDeviceInfo, {{invaildRemoteName, invaildRemoteCpuTopoPortInfo}}};

    UbseDevName dev("4", "4");
    UbseDevPortName devPortName("4", "4", "4", "4");
    UbseMtiCpuTopoPortInfo mtiCpuTopoPortInfo{};
    mtiCpuTopoPortInfo.portStatus = UbseMtiCpuTopoPortStatus::UP;
    mtiCpuTopoPortInfo.portId = "4";
    mtiCpuTopoPortInfo.remoteSlotId = "5";
    mtiCpuTopoPortInfo.remoteChipId = "5";
    mtiCpuTopoPortInfo.remotePortId = "5";
    devTopology[dev] = {emptyDeviceInfo, {{devPortName, mtiCpuTopoPortInfo}}};
    return UBSE_OK;
}

TEST_F(TestUbseNodeDiscoveryStaticMode, GetCurPhysicalLinkInfo)
{
    MOCKER(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
    std::shared_ptr<UbseLcneModule> nullModule = nullptr;
    std::shared_ptr<UbseLcneModule> module = std::make_shared<UbseLcneModule>();
    MOCKER(&UbseContext::GetModule<UbseLcneModule>).stubs().will(returnValue(nullModule)).then(returnValue(module));
    std::vector<PhysicalLink> allLinkInfo{};
    EXPECT_EQ(UBSE_ERROR_MODULE_LOAD_FAILED, GetCurPhysicalLinkInfo(allLinkInfo));

    MOCKER(&UbseLcneModule::UbseGetDevTopology)
        .stubs()
        .will(returnValue(UBSE_ERROR))
        .then(invoke(MockUbseGetDevTopology));

    EXPECT_EQ(UBSE_ERROR, GetCurPhysicalLinkInfo(allLinkInfo));

    EXPECT_EQ(UBSE_OK, GetCurPhysicalLinkInfo(allLinkInfo));
    EXPECT_EQ(1, allLinkInfo.size());
    EXPECT_EQ(4, allLinkInfo[0].slotId);
    EXPECT_EQ(4, allLinkInfo[0].chipId);
    EXPECT_EQ(4, allLinkInfo[0].portId);
    EXPECT_EQ(5, allLinkInfo[0].peerSlotId);
    EXPECT_EQ(5, allLinkInfo[0].peerChipId);
    EXPECT_EQ(5, allLinkInfo[0].peerPortId);
}

UbseResult MockUbseGetAllNodeInfos(UbseLcneModule* this_, std::vector<UbseMtiNodeInfo>& ubseNodeInfos)
{
    ubseNodeInfos.push_back({"1", "4245:4944:0000:0000:0000:0000:0100:0001"});
    ubseNodeInfos.push_back({"2", "4245:4944:0000:0000:0000:0000:0100:0002"});
    ubseNodeInfos.push_back({"3", "4245:4944:0000:0000:0000:0000:0100:0003"});
    return UBSE_OK;
}

TEST_F(TestUbseNodeDiscoveryStaticMode, GenerateClosClusterStaticInfo)
{
    UbseNodeStaticInfo curNode{};
    curNode.nodeId = "1";
    curNode.bonding0Eid = "4245:4944:0000:0000:0000:0000:0100:0001";
    UbseMtiEidGroup eidGroup{};
    eidGroup.primaryEid = "4245:4944:0000:0000:0000:0000:0100:0011";
    curNode.feEidList["1"] = eidGroup;
    nodeMgr::UbseNodeStaticInfoMgr::GetInstance().SetCurrentNode(curNode);
    MOCKER(&UbseNodeDiscoveryStaticMode::GenerateClosStaticInfo)
        .stubs()
        .will(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    // ssu 场景与 CLOS 通算共用同一推算入口，仅 port eid 生成开关不同
    EXPECT_EQ(UBSE_ERROR, UbseNodeDiscoveryStaticMode::GetInstance().GenerateClosClusterStaticInfo(false));
    EXPECT_EQ(UBSE_OK, UbseNodeDiscoveryStaticMode::GetInstance().GenerateClosClusterStaticInfo(true));
}

TEST_F(TestUbseNodeDiscoveryStaticMode, GenerateClosStaticInfo)
{
    UbseNodeStaticInfo curNode{};
    curNode.nodeId = "1";
    curNode.bonding0Eid = "4245:4944:0000:0000:0000:0000:0100:0001";
    UbseMtiEidGroup eidGroup{};
    eidGroup.entityId = "2";
    eidGroup.primaryEid = "4245:4944:0000:0000:0000:0000:0100:0011";
    eidGroup.portEids["3"] = "4245:4944:0000:0000:0000:0000:0100:0111";
    curNode.feEidList["1"] = eidGroup;

    UbseNodeDiscoveryStaticMode::GetInstance().podCapability_ = 2;
    UbseNodeStaticInfo info{};
    EXPECT_EQ(UBSE_OK, UbseNodeDiscoveryStaticMode::GetInstance().GenerateClosStaticInfo(curNode, 11, info, true));
    EXPECT_EQ("4245:4944:0000:0000:0000:0000:0c00:0000", info.bonding0Eid);
    EXPECT_EQ("4245:4944:0000:0000:0000:0000:1105:8011", info.feEidList["1"].primaryEid);
    EXPECT_EQ("4245:4944:0000:0000:0000:0000:1105:8111", info.feEidList["1"].portEids["3"]);
    EXPECT_EQ("2", info.feEidList["1"].entityId);

    // ssu 场景（generatePortEid=false）仅推算 primary eid，port eid 不生成
    UbseNodeStaticInfo ssuInfo{};
    EXPECT_EQ(UBSE_OK, UbseNodeDiscoveryStaticMode::GetInstance().GenerateClosStaticInfo(curNode, 11, ssuInfo, false));
    EXPECT_EQ("4245:4944:0000:0000:0000:0000:1105:8011", ssuInfo.feEidList["1"].primaryEid);
    EXPECT_TRUE(ssuInfo.feEidList["1"].portEids.empty());
}

// ==================== ssu 场景推算测试（与 CLOS 共用推算入口，仅少 port eid） ====================

// 本节点 fe eid 为空时无法推算集群信息
TEST_F(TestUbseNodeDiscoveryStaticMode, GenerateSsuClusterStaticInfo_FeEidEmpty)
{
    UbseNodeStaticInfo curNode{};
    curNode.nodeId = "1";
    nodeMgr::UbseNodeStaticInfoMgr::GetInstance().SetCurrentNode(curNode);
    EXPECT_EQ(UBSE_ERROR, UbseNodeDiscoveryStaticMode::GetInstance().GenerateClosClusterStaticInfo(false));
}

// 由本节点 eid 推算集群其余节点（与 CLOS 同节点数：仿真 8/真机 72，仅 primary eid、
// bonding0Eid 按 nodeId 生成，groupId 按 podCapability_ 划分逻辑机柜）
TEST_F(TestUbseNodeDiscoveryStaticMode, GenerateSsuClusterStaticInfo_Success)
{
    const uint32_t podCapability = 2;
    UbseNodeDiscoveryStaticMode::GetInstance().podCapability_ = podCapability;
    UbseNodeStaticInfo curNode{};
    curNode.nodeId = "1";
    curNode.superPodId = 0;
    // nodeId=1 按公式 0 / podCapability + 1 落在 1 号机柜
    curNode.groupId = 1;
    UbseMtiEidGroup eidGroup{};
    eidGroup.entityId = "2";
    eidGroup.primaryEid = "4245:4944:0000:0000:0000:0000:0100:0011";
    eidGroup.portEids["3"] = "4245:4944:0000:0000:0000:0000:0100:0111";
    curNode.feEidList["1"] = eidGroup;
    auto& mgr = nodeMgr::UbseNodeStaticInfoMgr::GetInstance();
    mgr.SetCurrentNode(curNode);
    // ssu 场景节点数与 CLOS 通算一致，仿真环境为 8 节点
    MOCKER(&UbseSmbios::IsQemuVm).stubs().will(returnValue(true));

    EXPECT_EQ(UBSE_OK, UbseNodeDiscoveryStaticMode::GetInstance().GenerateClosClusterStaticInfo(false));

    // currentNode + 7 个推算节点，共 8 个，按机柜容量 2 分布在 4 个逻辑机柜
    size_t totalNodeCnt = 0;
    for (const auto& [groupId, nodes] : mgr.nodes_) {
        totalNodeCnt += nodes.size();
        EXPECT_EQ(2U, nodes.size());
    }
    EXPECT_EQ(UBSE_CLOS_SIM_MAX_NODE_NUM, totalNodeCnt);
    for (uint32_t nodeId = 2; nodeId <= UBSE_CLOS_SIM_MAX_NODE_NUM; nodeId++) {
        auto info = mgr.GetUbseNodeById(std::to_string(nodeId));
        EXPECT_EQ(std::to_string(nodeId), info.nodeId);
        EXPECT_EQ(curNode.superPodId, info.superPodId);
        EXPECT_EQ(static_cast<uint16_t>((nodeId - 1) / podCapability + 1), info.groupId);
        EXPECT_EQ(utils::GenerateUrmaDevEid(0, nodeId, 0, 0), info.bonding0Eid);
        // ssu 场景仅推算 primary eid，port eid 不生成
        ASSERT_EQ(1U, info.feEidList.count("1"));
        EXPECT_EQ("2", info.feEidList["1"].entityId);
        EXPECT_TRUE(info.feEidList["1"].portEids.empty());
        std::string expectedPrimary;
        EXPECT_EQ(UBSE_OK, utils::OverwriteEid(nodeId - 1, eidGroup.primaryEid, expectedPrimary));
        EXPECT_EQ(expectedPrimary, info.feEidList["1"].primaryEid);
    }
}

// OverwriteEid 失败时推算失败
TEST_F(TestUbseNodeDiscoveryStaticMode, GenerateSsuClusterStaticInfo_OverwriteEidFailed)
{
    UbseNodeDiscoveryStaticMode::GetInstance().podCapability_ = 2;
    UbseNodeStaticInfo curNode{};
    curNode.nodeId = "1";
    UbseMtiEidGroup eidGroup{};
    eidGroup.entityId = "2";
    eidGroup.primaryEid = "4245:4944:0000:0000:0000:0000:0100:0011";
    curNode.feEidList["1"] = eidGroup;
    nodeMgr::UbseNodeStaticInfoMgr::GetInstance().SetCurrentNode(curNode);

    MOCKER(utils::OverwriteEid).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(UBSE_ERROR, UbseNodeDiscoveryStaticMode::GetInstance().GenerateClosClusterStaticInfo(false));
}

} // namespace ubse::nodeMgr