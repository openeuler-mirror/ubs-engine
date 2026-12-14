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

#include "test_ubse_mem_cabinet_ledger_agg.h"

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include <mockcpp/mockcpp.hpp>

#include "ubse_context.h"
#include "ubse_election_def.h"
#include "ubse_error.h"
#include "ubse_mem_cabinet_ledger_agg.h"
#include "ubse_mem_cabinet_ledger_util.h"
#include "ubse_mem_controller_msg.h"
#include "ubse_node_controller.h"
#include "ubse_node_controller_util.h"
#include "ubse_serial_util.h"
#include "message/ubse_mem_cabinet_ledger_serial.h"

namespace ubse::mem_controller::ut {
// mmi::UbseNodeInfo 与 nodeController::UbseNodeInfo 同名，且 mmi 名称经 mem::controller 传递可见，故全限定
using ubse::adapter_plugins::mmi::NodeMemDebtInfo;
using ubse::adapter_plugins::mmi::UbseMemDebtNumaInfo;
using ubse::adapter_plugins::mmi::UbseMemFdBorrowImportObj;
using namespace ubse::context;
using namespace ubse::election;
using namespace ubse::mem::controller;
using namespace ubse::mem::serial;
using namespace ubse::nodeController;
using namespace ubse::serial;

namespace {
constexpr uint32_t REQUESTER_GROUP = 1;
constexpr uint32_t SELF_GROUP = 2;
// 单飞用例的跨线程同步：第一笔采集阻塞在桩内，第二笔请求应立即回 BUSY
std::atomic<int> g_collectEntered{0};
std::atomic<bool> g_releaseCollect{false};

// 柜成员视图：请求柜 A（group 1）与本柜 B（group 2）
std::vector<std::string> StubMembers(uint32_t groupId)
{
    if (groupId == REQUESTER_GROUP) {
        return {"nodeA1", "nodeA2"};
    }
    if (groupId == SELF_GROUP) {
        return {"nodeB1", "nodeB2", "nodeB3"};
    }
    return {};
}

// 请求柜成员未知：任何柜号都返回空
std::vector<std::string> StubMembersRequesterEmpty(uint32_t)
{
    return {};
}

// 本柜成员未知：仅本柜返回空
std::vector<std::string> StubMembersSelfEmpty(uint32_t groupId)
{
    return (groupId == SELF_GROUP) ? std::vector<std::string>{} : std::vector<std::string>{"nodeA1"};
}

// 单成员视图：本柜仅 nodeB1
std::vector<std::string> StubMembersSingle(uint32_t groupId)
{
    if (groupId == REQUESTER_GROUP) {
        return {"nodeA1"};
    }
    if (groupId == SELF_GROUP) {
        return {"nodeB1"};
    }
    return {};
}

// 中心视图：nodeB2 缺席、nodeB3 确认故障、其余正常
ubse::nodeController::UbseNodeInfo StubNodeView(UbseNodeController*, const std::string& nodeId)
{
    ubse::nodeController::UbseNodeInfo info{};
    info.nodeId = (nodeId == "nodeB2") ? "" : nodeId;
    info.clusterState = (nodeId == "nodeB3") ? ubse::nodeController::UbseNodeClusterState::UBSE_NODE_FAULT :
                                               ubse::nodeController::UbseNodeClusterState::UBSE_NODE_WORKING;
    return info;
}

ubse::nodeController::UbseNodeInfo StubNodeViewNormal(UbseNodeController*, const std::string& nodeId)
{
    ubse::nodeController::UbseNodeInfo info{};
    info.nodeId = nodeId;
    info.clusterState = ubse::nodeController::UbseNodeClusterState::UBSE_NODE_WORKING;
    return info;
}

ubse::nodeController::UbseNodeInfo StubCurNode(UbseNodeController*)
{
    ubse::nodeController::UbseNodeInfo info{};
    info.nodeId = "masterB";
    info.groupId = SELF_GROUP;
    return info;
}

// 采集 nodeB1：两条 FD 导入记录，对端分别在/不在请求柜，验证 KEEP_IN_SET 过滤
UbseResult StubCollectLedge(const std::string& nodeId, NodeMemDebtInfo& info)
{
    ++g_collectEntered;
    if (nodeId != "nodeB1") {
        return UBSE_ERROR;
    }
    UbseMemFdBorrowImportObj keep{};
    UbseMemDebtNumaInfo peerIn{};
    peerIn.nodeId = "nodeA1"; // 对端在请求柜 A -> 保留
    keep.algoResult.importNumaInfos.push_back(peerIn);
    info.fdImportObjMap.emplace("res-keep", keep);
    UbseMemFdBorrowImportObj drop{};
    UbseMemDebtNumaInfo peerOut{};
    peerOut.nodeId = "nodeC9"; // 对端不在请求柜 -> 被过滤
    drop.algoResult.importNumaInfos.push_back(peerOut);
    info.fdImportObjMap.emplace("res-drop", drop);
    return UBSE_OK;
}

// 单飞用例：第一笔请求阻塞在采集桩内直到放行；有界等待兜底，任何异常路径都不会永久挂起
UbseResult StubCollectLedgeBlock(const std::string&, NodeMemDebtInfo&)
{
    ++g_collectEntered;
    for (int waited = 0; waited < 6000 && !g_releaseCollect.load(); ++waited) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return UBSE_OK;
}

// 请求方柜主与选举拓扑不一致：仅观察，不应拦截
UbseResult StubTopologyMismatch(HaTopologyInfo& topology)
{
    GroupTopology group{};
    group.groupId = std::to_string(REQUESTER_GROUP);
    group.groupMasterId = "masterOther";
    topology.groups.push_back(group);
    return UBSE_OK;
}

void MockServingMaster()
{
    MOCKER(ubse::nodeController::IsCabinetMaster).stubs().will(returnValue(true));
    MOCKER(ubse::nodeController::IsPdMaster).stubs().will(returnValue(false));
    MOCKER(&UbseNodeController::GetCurrentNodeId).stubs().will(returnValue(std::string("masterB")));
}

void BuildAggReq(const std::string& requesterMaster, uint32_t requesterGroup, std::vector<uint8_t>& storage)
{
    UbseCabinetLedgerQueryReq request{};
    request.requesterMasterNodeId = requesterMaster;
    request.requesterGroupId = requesterGroup;
    UbseSerialization out;
    UbseCabinetLedgerQueryReqSerialization(out, request);
    const auto* data = out.GetBuffer(false);
    storage.assign(data, data + out.GetLength());
}

bool ParseAggResp(const UbseByteBuffer& resp, UbseCabinetLedgerQueryResp& result)
{
    if (resp.data == nullptr || resp.len == 0) {
        return false;
    }
    UbseDeSerialization in(resp.data, static_cast<uint32_t>(resp.len));
    return UbseCabinetLedgerQueryRespDeserialization(in, result);
}

void FreeRespBuffer(UbseByteBuffer& resp)
{
    if (resp.freeFunc != nullptr && resp.data != nullptr) {
        resp.freeFunc(resp.data);
    }
    resp = {nullptr, 0, nullptr};
}
} // namespace

void TestUbseMemCabinetLedgerAgg::SetUp()
{
    Test::SetUp();
    g_globalStop.store(false);
    g_collectEntered.store(0);
    g_releaseCollect.store(false);
}

void TestUbseMemCabinetLedgerAgg::TearDown()
{
    g_globalStop.store(false);
    GlobalMockObject::verify();
    Test::TearDown();
}

// 空请求：不进入采集，整体失败
TEST_F(TestUbseMemCabinetLedgerAgg, EmptyRequest_ReturnError)
{
    MOCKER(&UbseNodeController::GetCurrentNodeId).stubs().will(returnValue(std::string("masterB")));
    UbseByteBuffer req{nullptr, 0, nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    ASSERT_EQ(CabinetLedgerQueryHandler(req, resp), UBSE_OK);
    UbseCabinetLedgerQueryResp result{};
    ASSERT_TRUE(ParseAggResp(resp, result));
    EXPECT_NE(result.ret, UBSE_OK);
    EXPECT_TRUE(result.items.empty());
    FreeRespBuffer(resp);
}

// 非法报文：反序列化失败，整体失败
TEST_F(TestUbseMemCabinetLedgerAgg, DeserializeFail_ReturnError)
{
    MOCKER(&UbseNodeController::GetCurrentNodeId).stubs().will(returnValue(std::string("masterB")));
    std::vector<uint8_t> garbage{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    UbseByteBuffer req{garbage.data(), static_cast<common_len>(garbage.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    ASSERT_EQ(CabinetLedgerQueryHandler(req, resp), UBSE_OK);
    UbseCabinetLedgerQueryResp result{};
    ASSERT_TRUE(ParseAggResp(resp, result));
    EXPECT_NE(result.ret, UBSE_OK);
    FreeRespBuffer(resp);
}

// 非柜主不应答
TEST_F(TestUbseMemCabinetLedgerAgg, NotCabinetMaster_ReturnError)
{
    MOCKER(ubse::nodeController::IsCabinetMaster).stubs().will(returnValue(false));
    MOCKER(ubse::nodeController::IsPdMaster).stubs().will(returnValue(false));
    MOCKER(&UbseNodeController::GetCurrentNodeId).stubs().will(returnValue(std::string("masterB")));
    std::vector<uint8_t> reqData;
    BuildAggReq("masterA", REQUESTER_GROUP, reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    ASSERT_EQ(CabinetLedgerQueryHandler(req, resp), UBSE_OK);
    UbseCabinetLedgerQueryResp result{};
    ASSERT_TRUE(ParseAggResp(resp, result));
    EXPECT_NE(result.ret, UBSE_OK);
    FreeRespBuffer(resp);
}

// 请求柜成员未知：禁止按空集合过滤回"全空账本"，整体失败交请求方整柜遮蔽
TEST_F(TestUbseMemCabinetLedgerAgg, RequesterMembersUnknown_ReturnError)
{
    MockServingMaster();
    MOCKER(&UbseNodeController::GetCurNode).stubs().will(invoke(StubCurNode));
    MOCKER(GetCabinetMemberNodeIds).stubs().will(invoke(StubMembersRequesterEmpty));
    std::vector<uint8_t> reqData;
    BuildAggReq("masterA", REQUESTER_GROUP, reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    ASSERT_EQ(CabinetLedgerQueryHandler(req, resp), UBSE_OK);
    UbseCabinetLedgerQueryResp result{};
    ASSERT_TRUE(ParseAggResp(resp, result));
    EXPECT_NE(result.ret, UBSE_OK);
    FreeRespBuffer(resp);
}

// 请求柜号为默认值 0（拓扑未就绪/倒换期）：禁止按错误柜投影，整体失败
TEST_F(TestUbseMemCabinetLedgerAgg, RequesterGroupZero_ReturnError)
{
    MockServingMaster();
    MOCKER(&UbseNodeController::GetCurNode).stubs().will(invoke(StubCurNode));
    MOCKER(GetCabinetMemberNodeIds).stubs().will(invoke(StubMembers));
    std::vector<uint8_t> reqData;
    BuildAggReq("masterA", 0, reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    ASSERT_EQ(CabinetLedgerQueryHandler(req, resp), UBSE_OK);
    UbseCabinetLedgerQueryResp result{};
    ASSERT_TRUE(ParseAggResp(resp, result));
    EXPECT_NE(result.ret, UBSE_OK);
    FreeRespBuffer(resp);
}

// 请求柜号等于本柜：跨柜查询不应自指，整体失败
TEST_F(TestUbseMemCabinetLedgerAgg, RequesterGroupEqualsSelf_ReturnError)
{
    MockServingMaster();
    MOCKER(&UbseNodeController::GetCurNode).stubs().will(invoke(StubCurNode));
    MOCKER(GetCabinetMemberNodeIds).stubs().will(invoke(StubMembers));
    std::vector<uint8_t> reqData;
    BuildAggReq("masterA", SELF_GROUP, reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    ASSERT_EQ(CabinetLedgerQueryHandler(req, resp), UBSE_OK);
    UbseCabinetLedgerQueryResp result{};
    ASSERT_TRUE(ParseAggResp(resp, result));
    EXPECT_NE(result.ret, UBSE_OK);
    FreeRespBuffer(resp);
}

// 本柜成员未知：无法产出条目，整体失败
TEST_F(TestUbseMemCabinetLedgerAgg, SelfMembersUnknown_ReturnError)
{
    MockServingMaster();
    MOCKER(&UbseNodeController::GetCurNode).stubs().will(invoke(StubCurNode));
    MOCKER(GetCabinetMemberNodeIds).stubs().will(invoke(StubMembersSelfEmpty));
    std::vector<uint8_t> reqData;
    BuildAggReq("masterA", REQUESTER_GROUP, reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    ASSERT_EQ(CabinetLedgerQueryHandler(req, resp), UBSE_OK);
    UbseCabinetLedgerQueryResp result{};
    ASSERT_TRUE(ParseAggResp(resp, result));
    EXPECT_NE(result.ret, UBSE_OK);
    FreeRespBuffer(resp);
}

// 三态混合：缺视图 SKIPPED、确认故障不采集、成功项按请求柜过滤；拓扑不一致仅观察不拦截
TEST_F(TestUbseMemCabinetLedgerAgg, MixedThreeStatusAndFilter)
{
    MockServingMaster();
    MOCKER(&UbseNodeController::GetCurNode).stubs().will(invoke(StubCurNode));
    MOCKER(GetClosHaTopology).stubs().will(invoke(StubTopologyMismatch));
    MOCKER(GetCabinetMemberNodeIds).stubs().will(invoke(StubMembers));
    MOCKER(&UbseNodeController::GetNodeById).stubs().will(invoke(StubNodeView));
    MOCKER(CollectLedge).stubs().will(invoke(StubCollectLedge));
    std::vector<uint8_t> reqData;
    BuildAggReq("masterA", REQUESTER_GROUP, reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    ASSERT_EQ(CabinetLedgerQueryHandler(req, resp), UBSE_OK);
    UbseCabinetLedgerQueryResp result{};
    ASSERT_TRUE(ParseAggResp(resp, result));
    EXPECT_EQ(result.ret, UBSE_OK);
    EXPECT_EQ(result.cabinetMasterNodeId, "masterB");
    ASSERT_EQ(result.items.size(), 3);
    EXPECT_EQ(result.items[0].nodeId, "nodeB1");
    EXPECT_EQ(result.items[0].status, UbseCollectStatus::SUCCESS);
    // 对端不在请求柜的记录被过滤，仅保留对端在请求柜的一条
    EXPECT_EQ(result.items[0].debtInfo.fdImportObjMap.size(), 1);
    EXPECT_NE(result.items[0].debtInfo.fdImportObjMap.find("res-keep"), result.items[0].debtInfo.fdImportObjMap.end());
    EXPECT_EQ(result.items[1].nodeId, "nodeB2");
    EXPECT_EQ(result.items[1].status, UbseCollectStatus::SKIPPED);
    EXPECT_EQ(result.items[2].nodeId, "nodeB3");
    EXPECT_EQ(result.items[2].status, UbseCollectStatus::CONFIRMED_FAULT);
    FreeRespBuffer(resp);
}

// 采集失败：SKIPPED 而非 CONFIRMED_FAULT，不算整体失败
TEST_F(TestUbseMemCabinetLedgerAgg, CollectLedgeFail_ItemSkipped)
{
    MockServingMaster();
    MOCKER(&UbseNodeController::GetCurNode).stubs().will(invoke(StubCurNode));
    MOCKER(GetCabinetMemberNodeIds).stubs().will(invoke(StubMembersSingle));
    MOCKER(&UbseNodeController::GetNodeById).stubs().will(invoke(StubNodeViewNormal));
    MOCKER(CollectLedge).stubs().will(returnValue(UBSE_ERROR));
    std::vector<uint8_t> reqData;
    BuildAggReq("masterA", REQUESTER_GROUP, reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    ASSERT_EQ(CabinetLedgerQueryHandler(req, resp), UBSE_OK);
    UbseCabinetLedgerQueryResp result{};
    ASSERT_TRUE(ParseAggResp(resp, result));
    EXPECT_EQ(result.ret, UBSE_OK);
    ASSERT_EQ(result.items.size(), 1);
    EXPECT_EQ(result.items[0].nodeId, "nodeB1");
    EXPECT_EQ(result.items[0].status, UbseCollectStatus::SKIPPED);
    FreeRespBuffer(resp);
}

// 全局停机：逐成员检查点生效，整体失败
TEST_F(TestUbseMemCabinetLedgerAgg, GlobalStop_ReturnError)
{
    MockServingMaster();
    MOCKER(&UbseNodeController::GetCurNode).stubs().will(invoke(StubCurNode));
    MOCKER(GetCabinetMemberNodeIds).stubs().will(invoke(StubMembersSingle));
    MOCKER(&UbseNodeController::GetNodeById).stubs().will(invoke(StubNodeViewNormal));
    g_globalStop.store(true);
    std::vector<uint8_t> reqData;
    BuildAggReq("masterA", REQUESTER_GROUP, reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    ASSERT_EQ(CabinetLedgerQueryHandler(req, resp), UBSE_OK);
    UbseCabinetLedgerQueryResp result{};
    ASSERT_TRUE(ParseAggResp(resp, result));
    EXPECT_NE(result.ret, UBSE_OK);
    FreeRespBuffer(resp);
}

// 单飞：同一时刻仅服务一条聚合查询，占用中立即回 BUSY，不排队不阻塞
TEST_F(TestUbseMemCabinetLedgerAgg, SingleFlight_SecondQueryReturnBusy)
{
    MockServingMaster();
    MOCKER(&UbseNodeController::GetCurNode).stubs().will(invoke(StubCurNode));
    MOCKER(GetCabinetMemberNodeIds).stubs().will(invoke(StubMembersSingle));
    MOCKER(&UbseNodeController::GetNodeById).stubs().will(invoke(StubNodeViewNormal));
    MOCKER(CollectLedge).stubs().will(invoke(StubCollectLedgeBlock));
    std::vector<uint8_t> reqData;
    BuildAggReq("masterA", REQUESTER_GROUP, reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer respA{nullptr, 0, nullptr};
    g_collectEntered.store(0);
    g_releaseCollect.store(false);
    std::thread first([&]() { CabinetLedgerQueryHandler(req, respA); });
    // 自旋等待第一笔真正进入采集（单飞占用中）；ASSERT 失败会提前返回，先放行再断言防止线程悬挂
    int spin = 0;
    while (g_collectEntered.load() == 0 && spin < 5000) {
        ++spin;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_GE(g_collectEntered.load(), 1);
    UbseByteBuffer respB{nullptr, 0, nullptr};
    EXPECT_EQ(CabinetLedgerQueryHandler(req, respB), UBSE_OK);
    UbseCabinetLedgerQueryResp busy{};
    const bool busyParsed = ParseAggResp(respB, busy);
    EXPECT_EQ(busyParsed, true);
    g_releaseCollect.store(true);
    first.join();
    UbseCabinetLedgerQueryResp normal{};
    const bool firstParsed = ParseAggResp(respA, normal);
    EXPECT_EQ(firstParsed, true);
    if (busyParsed) {
        EXPECT_EQ(busy.ret, UBSE_MEMCONTROLLER_ERROR_CABINET_BUSY);
    }
    if (firstParsed) {
        EXPECT_EQ(normal.ret, UBSE_OK);
        EXPECT_EQ(normal.items.size(), 1);
    }
    FreeRespBuffer(respA);
    FreeRespBuffer(respB);
}
} // namespace ubse::mem_controller::ut
