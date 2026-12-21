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

#include "test_scheduler_request.h"

#include "ubse_mem_scheduler_node_manager.h"
#include "ubse_mem_scheduler_request.h"
#include "adapter_plugins/mmi/ubse_mmi_def.h"

namespace ubse::mem::scheduler::ut {

using namespace ubse::mem::scheduler;
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::common::def;

constexpr uint64_t KB = 1024ULL;
constexpr uint64_t MB = KB * 1024;

namespace {
UbseResult RegisterNode(SchedulerNodeManager& nodeMgr, const std::string& nodeId, uint32_t blockSize)
{
    nodeController::UbseNodeInfo node{};
    node.nodeId = nodeId;
    node.hostName = "host-" + nodeId;
    node.blockSize = blockSize;
    node.clusterState = nodeController::UbseNodeClusterState::UBSE_NODE_WORKING;
    return nodeMgr.UpdateNodeInfo(node);
}
} // namespace

// ==================== BuildFromFdBorrow ====================

TEST_F(TestSchedulerRequest, BuildFromFdBorrowMapsFields)
{
    UbseMemFdBorrowReq req{};
    req.name = "r1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 128 * MB;
    req.candidateNodeList = {"3"};

    auto result = SchedulerRequest::BuildFromFdBorrow(req);

    EXPECT_EQ(result.name_, "r1");
    EXPECT_EQ(result.requestNodeId_, "1");
    EXPECT_EQ(result.importNodeId_, "2");
    EXPECT_EQ(result.requestSize_, 128 * MB);
    EXPECT_EQ(result.provideNodes_, (std::vector<NodeId>{"3"}));
    EXPECT_EQ(result.requestMode_, RequestMode::BORROW);
}

TEST_F(TestSchedulerRequest, BuildFromFdBorrowFilterChain)
{
    UbseMemFdBorrowReq req{};
    req.name = "r1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 128 * MB;

    auto result = SchedulerRequest::BuildFromFdBorrow(req);

    EXPECT_TRUE(result.filterNames_.size() >= 12);
    EXPECT_EQ(result.filterNames_[0], "ConfigConsistencyFilter");
    EXPECT_EQ(result.filterNames_[1], "RoleConflictFilter");
    EXPECT_EQ(result.filterNames_[2], "LenderRoleFilter");
}

TEST_F(TestSchedulerRequest, BuildFromFdBorrowWithCandidate)
{
    UbseMemFdBorrowReq req{};
    req.name = "r1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 128 * MB;
    req.candidateNodeList = {"2", "3"};

    auto result = SchedulerRequest::BuildFromFdBorrow(req);

    EXPECT_NE(std::find(result.filterNames_.begin(), result.filterNames_.end(), "RequestedProvidersFilter"),
              result.filterNames_.end());
}

TEST_F(TestSchedulerRequest, BuildFromFdBorrowEmptyCandidateNoRequestedProvidersFilter)
{
    UbseMemFdBorrowReq req{};
    req.name = "r1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 128 * MB;

    auto result = SchedulerRequest::BuildFromFdBorrow(req);

    EXPECT_EQ(std::find(result.filterNames_.begin(), result.filterNames_.end(), "RequestedProvidersFilter"),
              result.filterNames_.end());
}

TEST_F(TestSchedulerRequest, BuildFromFdBorrowWithLenderLocs)
{
    UbseMemFdBorrowReq req{};
    req.name = "r1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 128 * MB;
    req.lenderLocs = {{"3", 0}};
    req.lenderSizes = {128 * MB};

    auto result = SchedulerRequest::BuildFromFdBorrow(req);

    EXPECT_NE(std::find(result.filterNames_.begin(), result.filterNames_.end(), "SpecifiedLenderFilter"),
              result.filterNames_.end());
    auto lenderInfos = result.GetParamOpt<std::vector<UbseMemLenderInfo>>("lenderInfos");
    ASSERT_TRUE(lenderInfos.has_value());
    ASSERT_EQ(lenderInfos->size(), 1);
    EXPECT_EQ((*lenderInfos)[0].nodeId, "3");
}

// ==================== BuildFromNumaBorrow ====================

TEST_F(TestSchedulerRequest, BuildFromNumaBorrowWithLinkInfoAndLenderLocsKeepsBothFilters)
{
    UbseMemNumaBorrowReq req{};
    req.name = "n1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 256 * MB;
    req.linkInfo = {"3", 1, 7}; // 指定借出节点Port，同时指定numa
    req.lenderLocs = {{"3", 0}};
    req.lenderSizes = {256 * MB};

    auto result = SchedulerRequest::BuildFromNumaBorrow(req);

    EXPECT_NE(std::find(result.filterNames_.begin(), result.filterNames_.end(), "SpecifiedLinkFilter"),
              result.filterNames_.end());
    EXPECT_NE(std::find(result.filterNames_.begin(), result.filterNames_.end(), "SpecifiedLenderFilter"),
              result.filterNames_.end());
    auto lenderInfos = result.GetParamOpt<std::vector<UbseMemLenderInfo>>("lenderInfos");
    ASSERT_TRUE(lenderInfos.has_value());
    ASSERT_EQ(lenderInfos->size(), 1);
    EXPECT_EQ((*lenderInfos)[0].nodeId, "3");
    EXPECT_EQ((*lenderInfos)[0].numaId, 0u);
}

TEST_F(TestSchedulerRequest, BuildFromNumaBorrowMapsFields)
{
    UbseMemNumaBorrowReq req{};
    req.name = "n1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 256 * MB;
    req.srcSocket = 36;
    req.highWatermark = 80;

    auto result = SchedulerRequest::BuildFromNumaBorrow(req);

    EXPECT_EQ(result.name_, "n1");
    EXPECT_EQ(result.requestSize_, 256 * MB);
    EXPECT_EQ(result.GetParamOpt<size_t>("highWatermark"), 80u);
    EXPECT_EQ(result.GetParamOpt<int>("affinitySocketId"), 36);
}

TEST_F(TestSchedulerRequest, BuildFromNumaBorrowAddsSocketAffinityFilter)
{
    UbseMemNumaBorrowReq req{};
    req.name = "n1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 256 * MB;
    req.srcSocket = 36;

    auto result = SchedulerRequest::BuildFromNumaBorrow(req);

    EXPECT_NE(std::find(result.filterNames_.begin(), result.filterNames_.end(), "SocketAffinityFilter"),
              result.filterNames_.end());
}

TEST_F(TestSchedulerRequest, BuildFromNumaBorrowNoSrcSocket)
{
    UbseMemNumaBorrowReq req{};
    req.name = "n1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 256 * MB;
    req.srcSocket = -1;

    auto result = SchedulerRequest::BuildFromNumaBorrow(req);

    EXPECT_EQ(std::find(result.filterNames_.begin(), result.filterNames_.end(), "SocketAffinityFilter"),
              result.filterNames_.end());
}

TEST_F(TestSchedulerRequest, BuildFromNumaBorrowSamePlanePreferMarksParams)
{
    UbseMemNumaBorrowReq req{};
    req.name = "n1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 256 * MB;
    req.srcSocket = 36;
    req.samePlanePrefer = true;

    auto result = SchedulerRequest::BuildFromNumaBorrow(req);

    // 同平面优先: 保留 affinitySocketId, 加评分标记, 不加严格过滤
    EXPECT_EQ(result.GetParamOpt<int>("affinitySocketId"), 36);
    EXPECT_TRUE(result.GetParamOpt<bool>("samePlanePrefer").has_value());
    EXPECT_EQ(std::find(result.filterNames_.begin(), result.filterNames_.end(), "SocketAffinityFilter"),
              result.filterNames_.end());
}

TEST_F(TestSchedulerRequest, SetupFromNodeConfMountsSocketAffinityScore)
{
    SchedulerNodeManager nodeMgr; // 默认 free-priority
    SchedulerRequest req;
    req.requestMode_ = RequestMode::BORROW;
    req.params_["affinitySocketId"] = 36;
    req.params_["samePlanePrefer"] = true;

    auto result = SchedulerRequest::SetupFromNodeConf(std::move(req), &nodeMgr);

    EXPECT_NE(std::find(result.scoreNames_.begin(), result.scoreNames_.end(), "SocketAffinityScore"),
              result.scoreNames_.end());
    EXPECT_DOUBLE_EQ(result.weights_.wAffinity, 0.1);
    EXPECT_DOUBLE_EQ(result.weights_.wBalance, ScoreWeights::ForBorrow().wBalance - 0.1);
}

TEST_F(TestSchedulerRequest, SetupFromNodeConfNoAffinityKeepsWeights)
{
    SchedulerNodeManager nodeMgr;
    SchedulerRequest req;
    req.requestMode_ = RequestMode::BORROW;

    auto result = SchedulerRequest::SetupFromNodeConf(std::move(req), &nodeMgr);

    EXPECT_EQ(std::find(result.scoreNames_.begin(), result.scoreNames_.end(), "SocketAffinityScore"),
              result.scoreNames_.end());
    EXPECT_DOUBLE_EQ(result.weights_.wAffinity, 0.0);
    EXPECT_DOUBLE_EQ(result.weights_.wBalance, ScoreWeights::ForBorrow().wBalance);
}

TEST_F(TestSchedulerRequest, BuildFromFdBorrowAlignsRequestSizeToBlock)
{
    SchedulerNodeManager nodeMgr;
    ASSERT_EQ(RegisterNode(nodeMgr, "1", 128), UBSE_OK);

    UbseMemFdBorrowReq req{};
    req.name = "r1";
    req.requestNodeId = "1";
    req.importNodeId = "1";
    req.size = 128 * MB + 1; // 非块对齐: 按 128MB 向上取整为 256MB

    auto result = SchedulerRequest::BuildFromFdBorrow(req, &nodeMgr);

    EXPECT_EQ(result.requestSize_, 256 * MB);
}

TEST_F(TestSchedulerRequest, BuildFromShareBorrowAlignsRequestSizeViaRequestNode)
{
    SchedulerNodeManager nodeMgr;
    ASSERT_EQ(RegisterNode(nodeMgr, "1", 128), UBSE_OK);

    UbseMemShareBorrowReq req{};
    req.name = "s1";
    req.requestNodeId = "1"; // SHARE 请求无 importNodeId, 回退使用 requestNodeId
    req.size = 128 * MB + 1;

    auto result = SchedulerRequest::BuildFromShareBorrow(req, &nodeMgr);

    EXPECT_EQ(result.requestSize_, 256 * MB);
}

TEST_F(TestSchedulerRequest, BuildFromAddrBorrowKeepsRawSize)
{
    UbseMemAddrBorrowReq req{};
    req.name = "a1";
    req.requestNodeId = "1";
    req.importNodeId = "1";
    req.exportAddrList.push_back({.addr = 0, .size = 128 * MB + 1});

    auto result = SchedulerRequest::BuildFromAddrBorrow(req);

    // ADDR 借用为精确大小, 不做 blockSize 对齐
    EXPECT_EQ(result.requestSize_, 128 * MB + 1);
}

TEST_F(TestSchedulerRequest, BuildFromFdBorrowKeepsRawSizeWhenNodeMissing)
{
    UbseMemFdBorrowReq req{};
    req.name = "r1";
    req.requestNodeId = "1";
    req.importNodeId = "1";
    req.size = 128 * MB + 1;

    // info 为空时无法获取 blockSize, 保留原始值
    auto result = SchedulerRequest::BuildFromFdBorrow(req, nullptr);

    EXPECT_EQ(result.requestSize_, 128 * MB + 1);
}

TEST_F(TestSchedulerRequest, BuildFromFdBorrowKeepsRawSizeWhenBlockSizeZero)
{
    SchedulerNodeManager nodeMgr;
    ASSERT_EQ(RegisterNode(nodeMgr, "1", 0), UBSE_OK);

    UbseMemFdBorrowReq req{};
    req.name = "r1";
    req.requestNodeId = "1";
    req.importNodeId = "1";
    req.size = 128 * MB + 1;

    auto result = SchedulerRequest::BuildFromFdBorrow(req, &nodeMgr);

    EXPECT_EQ(result.requestSize_, 128 * MB + 1);
}

// ==================== BuildFromShareBorrow ====================

TEST_F(TestSchedulerRequest, BuildFromShareBorrowMapsFields)
{
    UbseMemShareBorrowReq req{};
    req.name = "s1";
    req.requestNodeId = "1";
    req.size = 256 * MB;
    req.providerList = {"2", "3"};

    auto result = SchedulerRequest::BuildFromShareBorrow(req);

    EXPECT_EQ(result.name_, "s1");
    EXPECT_EQ(result.requestSize_, 256 * MB);
    EXPECT_EQ(result.provideNodes_, (std::vector<NodeId>{"2", "3"}));
    EXPECT_EQ(result.requestMode_, RequestMode::SHARE);
}

TEST_F(TestSchedulerRequest, BuildFromShareBorrowWithAffinity)
{
    UbseMemShareBorrowReq req{};
    req.name = "s1";
    req.requestNodeId = "1";
    req.size = 256 * MB;
    req.withAffinity.enableCreateWithAffinity = true;
    req.withAffinity.affinitySocketId = 36;

    auto result = SchedulerRequest::BuildFromShareBorrow(req);

    EXPECT_NE(std::find(result.filterNames_.begin(), result.filterNames_.end(), "SocketAffinityFilter"),
              result.filterNames_.end());
    EXPECT_EQ(result.GetParamOpt<int>("affinitySocketId"), 36);
}

// ==================== GetParamOpt ====================

TEST_F(TestSchedulerRequest, GetParamOptFound)
{
    SchedulerRequest req;
    req.SetParam("key", 42);
    auto val = req.GetParamOpt<int>("key");
    ASSERT_TRUE(val.has_value());
    EXPECT_EQ(val.value(), 42);
}

TEST_F(TestSchedulerRequest, GetParamOptNotFound)
{
    SchedulerRequest req;
    auto val = req.GetParamOpt<int>("nonexist");
    EXPECT_FALSE(val.has_value());
}

TEST_F(TestSchedulerRequest, GetParamOptTypeMismatch)
{
    SchedulerRequest req;
    req.SetParam("key", std::string("hello"));
    auto val = req.GetParamOpt<int>("key");
    EXPECT_FALSE(val.has_value());
}

} // namespace ubse::mem::scheduler::ut
