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

#include <mockcpp/mockcpp.hpp>

#include "ubse_conf_module.h"
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_mem_scheduler_request.h"
#include "ubse_mem_scheduler_sub_health_mode.h"
#include "ubse_smbios.h"
#include "adapter_plugins/mmi/ubse_mmi_def.h"

namespace ubse::mem::scheduler::ut {

using namespace ubse::mem::scheduler;
using namespace ubse::adapter_plugins::mmi;

namespace {

constexpr char CONF_MEM_SECTION[] = "ubse.memory";

// 注入亚健康 + lenderBalance 配置 mock：GetModule 返回真实空模块时 fail-closed，
// 这里注入 mock 控制各配置项返回值
void SetupSubHealthConfigMock(bool enable, const std::string& strategy, bool lenderBalance)
{
    auto mockConfModule = std::make_shared<config::UbseConfModule>();
    MOCKER(&context::UbseContext::GetModule<config::UbseConfModule>).stubs().will(returnValue(mockConfModule));

    bool lb = lenderBalance;
    MOCKER_CPP(&config::UbseConfModule::GetConf<bool>)
        .stubs()
        .with(eq(std::string(CONF_MEM_SECTION)), eq(std::string("lender.balance")), outBound(lb))
        .will(returnValue(UBSE_OK));

    bool en = enable;
    MOCKER_CPP(&config::UbseConfModule::GetConf<bool>)
        .stubs()
        .with(eq(std::string(CONF_MEM_SECTION)), eq(std::string("subHealthPenaltyEnabled")), outBound(en))
        .will(returnValue(UBSE_OK));

    std::string strat = strategy;
    MOCKER_CPP(&config::UbseConfModule::GetConf<std::string>)
        .stubs()
        .with(eq(std::string(CONF_MEM_SECTION)), eq(std::string("subHealth.strategy")), outBound(strat))
        .will(returnValue(UBSE_OK));
}

// 注入空 conf 模块（GetModule 返回 nullptr）→ 所有配置读取 fail-closed
void SetupNullConfigMock()
{
    MOCKER(&context::UbseContext::GetModule<config::UbseConfModule>)
        .stubs()
        .will(returnValue(std::shared_ptr<config::UbseConfModule>()));
}

bool Contains(const std::vector<std::string>& names, const std::string& target)
{
    return std::find(names.begin(), names.end(), target) != names.end();
}

std::vector<std::string> ExpectedBorrowFilters(bool clos)
{
    if (clos) {
        return {"ConfigConsistencyFilter", "RoleConflictFilter", "LenderRoleFilter",   "ProviderFilter",
                "NodeStateFilter",         "RadiusBorrowFilter", "RadiusLenderFilter", "LendCountFilter",
                "LocalPortDownFilter",     "MaxLentSizeFilter",  "FreeMemoryFilter"};
    }
    return {"ConfigConsistencyFilter", "RoleConflictFilter",     "LenderRoleFilter",   "GroupFilter",
            "ProviderFilter",          "NodeStateFilter",        "RadiusBorrowFilter", "RadiusLenderFilter",
            "LendCountFilter",         "TopoReachabilityFilter", "MaxLentSizeFilter",  "FreeMemoryFilter"};
}

std::vector<std::string> ExpectedShareFilters(bool clos)
{
    return {"ConfigConsistencyFilter",
            "LenderRoleFilter",
            "ProviderFilter",
            "NodeStateFilter",
            "RegionFilter",
            "LendCountFilter",
            clos ? "LocalPortDownFilter" : "TopoReachabilityFilter",
            "MaxLentSizeFilter",
            "FreeMemoryFilter"};
}

} // namespace

void TestSchedulerRequest::SetUp()
{
    Test::SetUp();
}

void TestSchedulerRequest::TearDown()
{
    GlobalMockObject::verify();
    Test::TearDown();
}

constexpr uint64_t KB = 1024ULL;
constexpr uint64_t MB = KB * 1024;

// ==================== FromFdBorrowReq ====================

TEST_F(TestSchedulerRequest, FromFdBorrowReqMapsFields)
{
    UbseMemFdBorrowReq req{};
    req.name = "r1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 128 * MB;
    req.candidateNodeList = {"3"};

    auto result = SchedulerRequest::FromFdBorrowReq(req);

    EXPECT_EQ(result.name_, "r1");
    EXPECT_EQ(result.requestNodeId_, "1");
    EXPECT_EQ(result.importNodeId_, "2");
    EXPECT_EQ(result.requestSize_, 128 * MB);
    EXPECT_EQ(result.provideNodes_, (std::vector<NodeId>{"3"}));
    EXPECT_EQ(result.requestMode_, RequestMode::BORROW);
}

TEST_F(TestSchedulerRequest, FromFdBorrowReqFilterChain)
{
    UbseMemFdBorrowReq req{};
    req.name = "r1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 128 * MB;

    auto result = SchedulerRequest::FromFdBorrowReq(req);

    EXPECT_TRUE(result.filterNames_.size() >= 12);
    EXPECT_EQ(result.filterNames_[0], "ConfigConsistencyFilter");
    EXPECT_EQ(result.filterNames_[1], "RoleConflictFilter");
    EXPECT_EQ(result.filterNames_[2], "LenderRoleFilter");
}

TEST_F(TestSchedulerRequest, FromFdBorrowReqWithCandidate)
{
    UbseMemFdBorrowReq req{};
    req.name = "r1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 128 * MB;
    req.candidateNodeList = {"2", "3"};

    auto result = SchedulerRequest::FromFdBorrowReq(req);

    EXPECT_NE(std::find(result.filterNames_.begin(), result.filterNames_.end(), "RequestedProvidersFilter"),
              result.filterNames_.end());
}

TEST_F(TestSchedulerRequest, FromFdBorrowReqEmptyCandidateNoRequestedProvidersFilter)
{
    UbseMemFdBorrowReq req{};
    req.name = "r1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 128 * MB;

    auto result = SchedulerRequest::FromFdBorrowReq(req);

    EXPECT_EQ(std::find(result.filterNames_.begin(), result.filterNames_.end(), "RequestedProvidersFilter"),
              result.filterNames_.end());
}

TEST_F(TestSchedulerRequest, FromFdBorrowReqWithLenderLocs)
{
    UbseMemFdBorrowReq req{};
    req.name = "r1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 128 * MB;
    req.lenderLocs = {{"3", 0}};
    req.lenderSizes = {128 * MB};

    auto result = SchedulerRequest::FromFdBorrowReq(req);

    EXPECT_NE(std::find(result.filterNames_.begin(), result.filterNames_.end(), "SpecifiedLenderFilter"),
              result.filterNames_.end());
    auto lenderInfos = result.GetParamOpt<std::vector<UbseMemLenderInfo>>("lenderInfos");
    ASSERT_TRUE(lenderInfos.has_value());
    ASSERT_EQ(lenderInfos->size(), 1);
    EXPECT_EQ((*lenderInfos)[0].nodeId, "3");
}

TEST_F(TestSchedulerRequest, FromFdBorrowReqFiltersByTopology)
{
    for (bool clos : {true, false}) {
        for (bool withOptional : {false, true}) {
            GlobalMockObject::verify();
            SCOPED_TRACE(clos ? (withOptional ? "clos_optional" : "clos_base") :
                                (withOptional ? "non_clos_optional" : "non_clos_base"));
            MOCKER(&ubse::adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(clos));

            UbseMemFdBorrowReq req{};
            req.name = clos ? "fd_clos" : "fd_non_clos";
            req.requestNodeId = "1";
            req.importNodeId = "2";
            req.size = 128 * MB;
            auto expected = ExpectedBorrowFilters(clos);
            if (withOptional) {
                req.candidateNodeList = {"3"};
                req.lenderLocs = {{"3", 0}};
                req.lenderSizes = {128 * MB};
                expected.insert(expected.end(), {"RequestedProvidersFilter", "SpecifiedLenderFilter"});
            }

            auto result = SchedulerRequest::FromFdBorrowReq(req);

            EXPECT_EQ(result.filterNames_, expected);
            EXPECT_EQ(result.GetParamOpt<bool>("isClosType"), clos);
        }
    }
}

// ==================== FromNumaBorrowReq ====================

TEST_F(TestSchedulerRequest, FromNumaBorrowReqMapsFields)
{
    UbseMemNumaBorrowReq req{};
    req.name = "n1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 256 * MB;
    req.srcSocket = 36;
    req.highWatermark = 80;

    auto result = SchedulerRequest::FromNumaBorrowReq(req);

    EXPECT_EQ(result.name_, "n1");
    EXPECT_EQ(result.requestSize_, 256 * MB);
    EXPECT_EQ(result.GetParamOpt<size_t>("highWatermark"), 80u);
    EXPECT_EQ(result.GetParamOpt<int>("affinitySocketId"), 36);
}

TEST_F(TestSchedulerRequest, FromNumaBorrowReqAddsSocketAffinityFilter)
{
    UbseMemNumaBorrowReq req{};
    req.name = "n1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 256 * MB;
    req.srcSocket = 36;

    auto result = SchedulerRequest::FromNumaBorrowReq(req);

    EXPECT_NE(std::find(result.filterNames_.begin(), result.filterNames_.end(), "SocketAffinityFilter"),
              result.filterNames_.end());
}

TEST_F(TestSchedulerRequest, FromNumaBorrowReqNoSrcSocket)
{
    UbseMemNumaBorrowReq req{};
    req.name = "n1";
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 256 * MB;
    req.srcSocket = -1;

    auto result = SchedulerRequest::FromNumaBorrowReq(req);

    EXPECT_EQ(std::find(result.filterNames_.begin(), result.filterNames_.end(), "SocketAffinityFilter"),
              result.filterNames_.end());
}

TEST_F(TestSchedulerRequest, FromNumaBorrowReqFiltersByTopology)
{
    struct Row {
        const char* tag;
        bool withLink;
        bool withOptional;
    };
    const Row rows[] = {
        {"base", false, false},
        {"lender_and_candidate", false, true},
        {"link_and_candidate", true, true},
    };
    for (bool clos : {true, false}) {
        for (const auto& row : rows) {
            GlobalMockObject::verify();
            SCOPED_TRACE(std::string(clos ? "clos_" : "non_clos_") + row.tag);
            MOCKER(&ubse::adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(clos));

            UbseMemNumaBorrowReq req{};
            req.name = clos ? "n_clos" : "n_non_clos";
            req.requestNodeId = "1";
            req.importNodeId = "2";
            req.size = 256 * MB;
            req.srcSocket = 0;
            req.linkInfo.lenderSocketId = row.withLink ? 1 : -1;
            auto expected = ExpectedBorrowFilters(clos);
            if (row.withOptional) {
                req.lenderLocs = {{"3", 0}};
                req.lenderSizes = {256 * MB};
                req.candidateNodeList = {"3"};
                expected.emplace_back(row.withLink ? "SpecifiedLinkFilter" : "SpecifiedLenderFilter");
                expected.emplace_back("RequestedProvidersFilter");
            }
            if (!clos) {
                expected.emplace_back("SocketAffinityFilter");
            }

            auto result = SchedulerRequest::FromNumaBorrowReq(req);

            EXPECT_EQ(result.filterNames_, expected);
            EXPECT_EQ(result.importSocketId_, 0u);
            EXPECT_EQ(result.GetParamOpt<bool>("isClosType"), clos);
            if (clos) {
                EXPECT_FALSE(result.GetParamOpt<int>("affinitySocketId").has_value());
            } else {
                EXPECT_EQ(result.GetParamOpt<int>("affinitySocketId"), 0);
            }
        }
    }
}

// ==================== FromAddrBorrowReq ====================

TEST_F(TestSchedulerRequest, FromAddrBorrowReqFilterListInClosAndNonClosModes)
{
    UbseMemAddrInfo addr{};
    addr.size = 128 * MB;

    auto build = [](UbseMemAddrBorrowReq& req, bool clos) {
        GlobalMockObject::verify();
        MOCKER(&ubse::adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(clos));
        return SchedulerRequest::FromAddrBorrowReq(req);
    };
    for (bool specified : {false, true}) {
        SCOPED_TRACE(specified);
        UbseMemAddrBorrowReq req{};
        req.name = specified ? "addr_with_export" : "addr_without_export";
        req.requestNodeId = "1";
        req.importNodeId = "2";
        if (specified) {
            req.exportNodeId = "3";
        }
        req.dstSocket = specified ? 0 : -1;
        req.dstNuma = specified ? 1 : -1;
        req.exportAddrList = {addr};
        auto clos = build(req, true);
        auto nonClos = build(req, false);
        std::vector<std::string> filters{"LenderRoleFilter", "NodeStateFilter", "RoleConflictFilter"};
        if (specified) {
            filters.push_back("SpecifiedLenderFilter");
        }
        EXPECT_EQ(clos.filterNames_, filters);
        EXPECT_EQ(nonClos.filterNames_, clos.filterNames_);
        EXPECT_FALSE(Contains(clos.filterNames_, "GroupFilter"));
        EXPECT_FALSE(Contains(clos.filterNames_, "TopoReachabilityFilter"));
        EXPECT_FALSE(Contains(clos.filterNames_, "LocalPortDownFilter"));
        EXPECT_EQ(clos.GetParamOpt<bool>("isAddr"), true);
        EXPECT_EQ(nonClos.GetParamOpt<bool>("isAddr"), true);
        EXPECT_FALSE(clos.GetParamOpt<bool>("isClosType").has_value());
        EXPECT_FALSE(nonClos.GetParamOpt<bool>("isClosType").has_value());
        if (!specified) {
            EXPECT_FALSE(clos.GetParamOpt<std::vector<UbseMemLenderInfo>>("lenderInfos").has_value());
            EXPECT_FALSE(nonClos.GetParamOpt<std::vector<UbseMemLenderInfo>>("lenderInfos").has_value());
            continue;
        }
        for (const auto& result : {&clos, &nonClos}) {
            auto lenderInfos = result->GetParamOpt<std::vector<UbseMemLenderInfo>>("lenderInfos");
            ASSERT_TRUE(lenderInfos.has_value());
            ASSERT_EQ(lenderInfos->size(), 1U);
            EXPECT_EQ((*lenderInfos)[0].nodeId, "3");
            EXPECT_EQ((*lenderInfos)[0].socketId, 0U);
            EXPECT_EQ((*lenderInfos)[0].numaId, 1U);
        }
    }
}

// ==================== FromShareBorrowReq ====================

TEST_F(TestSchedulerRequest, FromShareBorrowReqMapsFields)
{
    UbseMemShareBorrowReq req{};
    req.name = "s1";
    req.requestNodeId = "1";
    req.size = 256 * MB;
    req.providerList = {"2", "3"};

    auto result = SchedulerRequest::FromShareBorrowReq(req);

    EXPECT_EQ(result.name_, "s1");
    EXPECT_EQ(result.requestSize_, 256 * MB);
    EXPECT_EQ(result.provideNodes_, (std::vector<NodeId>{"2", "3"}));
    EXPECT_EQ(result.requestMode_, RequestMode::SHARE);
}

TEST_F(TestSchedulerRequest, FromShareBorrowReqWithAffinity)
{
    UbseMemShareBorrowReq req{};
    req.name = "s1";
    req.requestNodeId = "1";
    req.size = 256 * MB;
    req.withAffinity.enableCreateWithAffinity = true;
    req.withAffinity.affinitySocketId = 36;

    auto result = SchedulerRequest::FromShareBorrowReq(req);

    EXPECT_NE(std::find(result.filterNames_.begin(), result.filterNames_.end(), "SocketAffinityFilter"),
              result.filterNames_.end());
    EXPECT_EQ(result.GetParamOpt<int>("affinitySocketId"), 36);
}

TEST_F(TestSchedulerRequest, FromShareBorrowReqFiltersByTopology)
{
    for (bool clos : {true, false}) {
        for (bool withOptional : {false, true}) {
            GlobalMockObject::verify();
            SCOPED_TRACE(clos ? (withOptional ? "clos_optional" : "clos_base") :
                                (withOptional ? "non_clos_optional" : "non_clos_base"));
            MOCKER(&ubse::adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(clos));

            UbseMemShareBorrowReq req{};
            req.name = clos ? "s_clos" : "s_non_clos";
            req.requestNodeId = "1";
            req.size = 256 * MB;
            auto expected = ExpectedShareFilters(clos);
            if (withOptional) {
                req.providerList = {"2", "3"};
                req.withAffinity.enableCreateWithAffinity = true;
                req.withAffinity.affinitySocketId = 36;
                req.lenderInfo.nodeId = "2";
                req.lenderInfo.lender_size = 256 * MB;
                expected.insert(expected.end(),
                                {"RequestedProvidersFilter", "SocketAffinityFilter", "SpecifiedLenderFilter"});
            }

            auto result = SchedulerRequest::FromShareBorrowReq(req);

            EXPECT_EQ(result.filterNames_, expected);
            EXPECT_EQ(result.GetParamOpt<bool>("isClosType"), clos);
        }
    }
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

// ==================== SubHealth 插件注入（ApplySubHealth） ====================

// DISABLED 模式（enable=false）→ 不注入任何亚健康插件
TEST_F(TestSchedulerRequest, SubHealthDisabledDoesNotInject)
{
    SetupSubHealthConfigMock(false, "weight", false);

    UbseMemFdBorrowReq req{};
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 128 * MB;

    auto result = SchedulerRequest::FromFdBorrowReq(req);

    EXPECT_FALSE(Contains(result.filterNames_, "SubHealthFilter"));
    EXPECT_FALSE(Contains(result.scoreNames_, "SubHealthScore"));
    // 权重保持默认 ForBorrow() = ForBorrow(DISABLED)
    EXPECT_NEAR(result.weights_.wSubHealth, 0.0, 1e-9);
    EXPECT_NEAR(result.weights_.wBalance, 0.53, 1e-9);
}

// EXCLUDE 模式 → 追加 SubHealthFilter，不追加 SubHealthScore
TEST_F(TestSchedulerRequest, SubHealthExcludeInjectsFilterOnly)
{
    SetupSubHealthConfigMock(true, "exclude", false);

    UbseMemFdBorrowReq req{};
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 128 * MB;

    auto result = SchedulerRequest::FromFdBorrowReq(req);

    EXPECT_TRUE(Contains(result.filterNames_, "SubHealthFilter"));
    EXPECT_FALSE(Contains(result.scoreNames_, "SubHealthScore"));
    // SubHealthFilter 位于过滤链末尾
    EXPECT_EQ(result.filterNames_.back(), "SubHealthFilter");
}

// WEIGHT 模式（非 lenderBalance）→ 追加 SubHealthScore，权重切换为 ForBorrow(WEIGHT)
TEST_F(TestSchedulerRequest, SubHealthWeightInjectsScoreAndSwitchesWeights)
{
    SetupSubHealthConfigMock(true, "weight", false);

    UbseMemFdBorrowReq req{};
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 128 * MB;

    auto result = SchedulerRequest::FromFdBorrowReq(req);

    EXPECT_FALSE(Contains(result.filterNames_, "SubHealthFilter"));
    EXPECT_TRUE(Contains(result.scoreNames_, "SubHealthScore"));
    EXPECT_NEAR(result.weights_.wSubHealth, 0.10, 1e-9);
    EXPECT_NEAR(result.weights_.wBalance, 0.43, 1e-9); // 从 0.53 扣减
}

// WEIGHT 模式 + lenderBalance → 追加 SubHealthScore，保留 ForLenderBalance 权重
TEST_F(TestSchedulerRequest, SubHealthWeightWithLenderBalanceKeepsLenderBalanceWeights)
{
    SetupSubHealthConfigMock(true, "weight", true);

    UbseMemFdBorrowReq req{};
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 128 * MB;

    auto result = SchedulerRequest::FromFdBorrowReq(req);

    EXPECT_TRUE(Contains(result.scoreNames_, "SubHealthScore"));
    EXPECT_TRUE(Contains(result.scoreNames_, "ReliabilityBalanceScore"));
    // lenderBalance 下保留 ForLenderBalance() 权重，wSubHealth=0
    EXPECT_NEAR(result.weights_.wSubHealth, 0.0, 1e-9);
}

// WEIGHT 模式对 Numa 借用同样生效
TEST_F(TestSchedulerRequest, SubHealthWeightAppliesToNumaBorrow)
{
    SetupSubHealthConfigMock(true, "weight", false);

    UbseMemNumaBorrowReq req{};
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 256 * MB;
    req.srcSocket = -1;

    auto result = SchedulerRequest::FromNumaBorrowReq(req);

    EXPECT_TRUE(Contains(result.scoreNames_, "SubHealthScore"));
    EXPECT_NEAR(result.weights_.wSubHealth, 0.10, 1e-9);
}

// WEIGHT 模式对 Addr 借用同样生效
TEST_F(TestSchedulerRequest, SubHealthWeightAppliesToAddrBorrow)
{
    SetupSubHealthConfigMock(true, "weight", false);

    UbseMemAddrBorrowReq req{};
    req.requestNodeId = "1";
    req.importNodeId = "2";
    UbseMemAddrInfo addr{};
    addr.size = 128 * MB;
    req.exportAddrList = {addr};

    auto result = SchedulerRequest::FromAddrBorrowReq(req);

    EXPECT_TRUE(Contains(result.scoreNames_, "SubHealthScore"));
    EXPECT_NEAR(result.weights_.wSubHealth, 0.10, 1e-9);
}

// 配置读取失败（GetModule 返回 nullptr）→ fail-closed，不注入插件
TEST_F(TestSchedulerRequest, SubHealthConfigReadFailsNoInjection)
{
    SetupNullConfigMock();

    UbseMemFdBorrowReq req{};
    req.requestNodeId = "1";
    req.importNodeId = "2";
    req.size = 128 * MB;

    auto result = SchedulerRequest::FromFdBorrowReq(req);

    EXPECT_FALSE(Contains(result.filterNames_, "SubHealthFilter"));
    EXPECT_FALSE(Contains(result.scoreNames_, "SubHealthScore"));
    EXPECT_NEAR(result.weights_.wSubHealth, 0.0, 1e-9);
}

} // namespace ubse::mem::scheduler::ut
