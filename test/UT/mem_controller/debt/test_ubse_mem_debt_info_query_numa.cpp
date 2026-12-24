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

#include "test_ubse_mem_debt_info_query_numa.h"
#include <cstring>
#include <memory>
#include "ubse_common_def.h"
#include "ubse_election.h"
#include "ubse_error.h"
#include "ubse_mem_global_ledger_summary_store.h"
#include "ubse_node_controller.h"
#include "ubse_node_controller_query_api.h"
#include "ubse_smbios.h"
#include "debt/ubse_mem_debt_ledger.h"

namespace ubse::mem::controller::debt {
inline bool operator==(const UbseNodeMemDebtInfo&, const UbseNodeMemDebtInfo&)
{
    return true;
}
} // namespace ubse::mem::controller::debt

namespace ubse::mem::controller::debt {
void FillExportNuma(::ubse::mem::def::UbseMemNumaDesc& numaDesc,
                    std::vector<::ubse::adapter_plugins::mmi::UbseMemDebtNumaInfo> exportNumaInfos);
}

namespace ubse::mem_controller::ut {
using namespace ubse::mem::controller::debt;
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::common::def;
using namespace ubse::election;
using namespace ubse::mem::def;
using namespace ubse::mem::controller;
using namespace ubse::nodeController;

template <class Import>
struct BorrowStageOps;

template <>
struct BorrowStageOps<UbseMemFdBorrowImportObj> {
    using Export = UbseMemFdBorrowExportObj;
    static UbseMemResult Get(const std::string& name, const std::string& imp)
    {
        return GetFdStageByObj(name, imp);
    }
    static void PutExport(const std::string& node, const UbseGlobalLedgerSummaryItem& item)
    {
        UbseGlobalLedgerSummaryStore::GetInstance().PutNodeFdExportItem(node, item);
    }
    static void PutImport(const std::string& node, const UbseGlobalLedgerSummaryItem& item)
    {
        UbseGlobalLedgerSummaryStore::GetInstance().PutNodeFdImportItem(node, item);
    }
};

template <>
struct BorrowStageOps<UbseMemNumaBorrowImportObj> {
    using Export = UbseMemNumaBorrowExportObj;
    static UbseMemResult Get(const std::string& name, const std::string& imp)
    {
        return GetNumaStageByObj(name, imp);
    }
    static void PutExport(const std::string& node, const UbseGlobalLedgerSummaryItem& item)
    {
        UbseGlobalLedgerSummaryStore::GetInstance().PutNodeNumaExportItem(node, item);
    }
    static void PutImport(const std::string& node, const UbseGlobalLedgerSummaryItem& item)
    {
        UbseGlobalLedgerSummaryStore::GetInstance().PutNodeNumaImportItem(node, item);
    }
};

template <>
struct BorrowStageOps<UbseMemAddrBorrowImportObj> {
    using Export = UbseMemAddrBorrowExportObj;
    static UbseMemResult Get(const std::string& name, const std::string& imp)
    {
        return GetAddrStageByObj(name, imp);
    }
    static void PutExport(const std::string& node, const UbseGlobalLedgerSummaryItem& item)
    {
        UbseGlobalLedgerSummaryStore::GetInstance().PutNodeAddrExportItem(node, item);
    }
    static void PutImport(const std::string& node, const UbseGlobalLedgerSummaryItem& item)
    {
        UbseGlobalLedgerSummaryStore::GetInstance().PutNodeAddrImportItem(node, item);
    }
};

template <class Import>
class TestClosBorrowStage : public testing::Test {
protected:
    void SetUp() override
    {
        UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
        UbseGlobalLedgerSummaryStore::GetInstance().Clear();
    }
    void TearDown() override
    {
        GlobalMockObject::verify();
        UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
        UbseGlobalLedgerSummaryStore::GetInstance().Clear();
    }
    static void MockClosMode(bool isClos, bool isHierarchical)
    {
        MOCKER(&adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(isClos));
        MOCKER(&UbseNodeController::IsHierarchical).stubs().will(returnValue(isHierarchical));
    }
    void PutLocalPair(uint64_t size = 1024)
    {
        Import imp{};
        imp.req.name = "cross-cabinet";
        imp.req.importNodeId = "borrower";
        imp.status.state = UBSE_MEM_IMPORT_SUCCESS;
        typename BorrowStageOps<Import>::Export exp{};
        exp.req.name = "cross-cabinet";
        exp.req.importNodeId = "borrower";
        exp.status.state = UBSE_MEM_EXPORT_SUCCESS;
        if constexpr (IsAddrTypeV<Import>) {
            imp.req.exportAddrList.push_back(UbseMemAddrInfo{0, size});
            exp.req.exportAddrList.push_back(UbseMemAddrInfo{0, size});
        } else {
            imp.req.size = size;
            exp.req.size = size;
        }
        auto& ledger = UbseMemDebtLedger::GetInstance();
        ledger.GetDebtMap<Import>().PutResource("borrower", imp.req.name, imp);
        ledger.GetDebtMap<typename BorrowStageOps<Import>::Export>().PutResource(
            "lender", GenerateExportObjKey("cross-cabinet", "borrower"), exp);
    }
    void PutExportSummary(const std::string& importNodeId = "borrower", uint64_t size = 1024)
    {
        UbseGlobalLedgerSummaryItem item{};
        item.name = "cross-cabinet";
        item.importNodeId = importNodeId;
        item.state = UBSE_MEM_EXPORT_SUCCESS;
        if (size > 0) {
            UbseMemDebtNumaInfo numaInfo{};
            numaInfo.size = size;
            item.exportNumaInfos.push_back(numaInfo);
        }
        BorrowStageOps<Import>::PutExport("lender", item);
    }
    void PutImportSummary(UbseMemState state = UBSE_MEM_IMPORT_SUCCESS, uint64_t size = 1024,
                          bool withExportNumaInfos = true)
    {
        UbseGlobalLedgerSummaryItem item{};
        item.name = "cross-cabinet";
        item.importNodeId = "borrower";
        item.state = state;
        if (withExportNumaInfos) {
            UbseMemDebtNumaInfo numaInfo{};
            numaInfo.size = size;
            item.exportNumaInfos.push_back(numaInfo);
        }
        BorrowStageOps<Import>::PutImport("borrower", item);
    }
};

using BorrowStageImportTypes =
    testing::Types<UbseMemFdBorrowImportObj, UbseMemNumaBorrowImportObj, UbseMemAddrBorrowImportObj>;
TYPED_TEST_SUITE(TestClosBorrowStage, BorrowStageImportTypes);

TYPED_TEST(TestClosBorrowStage, StageMatrix)
{
    struct Row {
        const char* tag;
        bool hierarchical;
        UbseMemStage stage;
        uint64_t size;
        std::function<void()> seed;
    };
    const Row rows[] = {
        {"remote", true, UbseMemStage::UBSE_EXIST, 1024U,
         [this] {
             this->PutImportSummary();
             this->PutExportSummary();
         }},
        {"only-import", true, UbseMemStage::UBSE_ERR_ONLY_IMPORT, 1024U,
         [this] {
             this->PutImportSummary();
             this->PutExportSummary("other-borrower");
         }},
        {"running", true, UbseMemStage::UBSE_CREATING, 1024U,
         [this] {
             this->PutImportSummary(UBSE_MEM_IMPORT_RUNNING);
         }},
        {"destroying", true, UbseMemStage::UBSE_DELETING, 1024U,
         [this] {
             this->PutImportSummary(UBSE_MEM_IMPORT_DESTROYING);
         }},
        {"destroyed-with-export", true, UbseMemStage::UBSE_ERR_WAIT_UNEXPORT, 1024U,
         [this] {
             this->PutImportSummary(UBSE_MEM_IMPORT_DESTROYED);
             this->PutExportSummary();
         }},
        {"empty-numa-fallback", true, UbseMemStage::UBSE_EXIST, 2048U,
         [this] {
             this->PutImportSummary(UBSE_MEM_IMPORT_SUCCESS, 0, false);
             this->PutExportSummary("borrower", 2048);
         }},
        {"stale-local", true, UbseMemStage::UBSE_NOT_EXIST, 0U,
         [this] {
             this->PutLocalPair();
         }},
        {"single-local", false, UbseMemStage::UBSE_EXIST, 1024U,
         [this] {
             this->PutLocalPair();
         }},
        {"single-summary", false, UbseMemStage::UBSE_NOT_EXIST, 0U,
         [this] {
             this->PutImportSummary();
             this->PutExportSummary();
         }},
    };
    for (const auto& row : rows) {
        GlobalMockObject::verify();
        SCOPED_TRACE(row.tag);
        UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
        UbseGlobalLedgerSummaryStore::GetInstance().Clear();
        this->MockClosMode(true, row.hierarchical);
        row.seed();
        auto result = BorrowStageOps<TypeParam>::Get("cross-cabinet", "borrower");
        EXPECT_EQ(result.stage, row.stage);
        EXPECT_EQ(result.realSize, row.size);
    }
}

void TestUbseMemDebtInfoQueryNuma::SetUp()
{
    Test::SetUp();
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    UbseGlobalLedgerSummaryStore::GetInstance().Clear();
}

void TestUbseMemDebtInfoQueryNuma::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    UbseGlobalLedgerSummaryStore::GetInstance().Clear();
}

static uint32_t MockGetCurrentNodeInfoMaster(UbseRoleInfo& info)
{
    info = UbseRoleInfo("1", ELECTION_ROLE_MASTER);
    return UBSE_OK;
}

static uint32_t MockGetCurrentNodeInfoNotMaster(UbseRoleInfo& info)
{
    info = UbseRoleInfo("1", "agent");
    return UBSE_OK;
}

static void MockNodeGetByNodeIdInMaster(const std::string&, def::UbseNode& node)
{
    node.slotId = 10;
    node.hostName = "testHost";
    node.socketId[0] = 2;
    node.socketId[1] = 3;
}

// ==================== UbseMemNumaGet ====================

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaGet_NotMaster)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoNotMaster));
    UbseMemDebtQueryRequest req;
    ::ubse::mem::def::UbseMemNumaDesc desc{};
    EXPECT_EQ(UbseMemNumaGet(req, desc), UBSE_ERR_INTERNAL);
}

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaGet_ImportObjNotFound)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoMaster));
    UbseMemDebtQueryRequest req;
    req.name = "nonexistent";
    req.importNodeId = "importNode";
    ::ubse::mem::def::UbseMemNumaDesc desc{};
    EXPECT_EQ(UbseMemNumaGet(req, desc), UBSE_ERR_NOT_EXIST);
}

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaGet_PermissionDenied)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoMaster));

    auto importObj = std::make_shared<UbseMemNumaBorrowImportObj>();
    importObj->req.name = "test";
    importObj->req.udsInfo.username = "owner";
    importObj->status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj->req.size = 8192;

    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowImportObj>().PutResource("importNode", "test",
                                                                                          importObj);

    UbseMemDebtQueryRequest req;
    req.name = "test";
    req.importNodeId = "importNode";
    req.udsInfo.username = "other";
    req.udsInfo.uid = 100;
    ::ubse::mem::def::UbseMemNumaDesc desc{};
    EXPECT_EQ(UbseMemNumaGet(req, desc), UBSE_ERR_AUTH_FAILED);
}

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaGet_Success)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoMaster));
    MOCKER_CPP(UbseNodeGetByNodeIdInMaster).stubs().will(invoke(MockNodeGetByNodeIdInMaster));

    auto importObj = std::make_shared<UbseMemNumaBorrowImportObj>();
    importObj->req.name = "test";
    importObj->req.udsInfo.username = "ubse";
    importObj->status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj->req.size = 8192;
    importObj->req.usrInfo[0] = 1;
    UbseMemImportResult ir;
    ir.numaId = 7;
    importObj->status.importResults.push_back(ir);
    UbseMemDebtNumaInfo numaInfo;
    numaInfo.nodeId = "42";
    numaInfo.socketId = 3;
    numaInfo.numaId = 5;
    importObj->algoResult.exportNumaInfos.push_back(numaInfo);

    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowImportObj>().PutResource("importNode", "test",
                                                                                          importObj);

    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowExportObj>().PutResource(
        "exportNode", GenerateExportObjKey("test", "importNode"), std::make_shared<UbseMemNumaBorrowExportObj>());

    UbseMemDebtQueryRequest req;
    req.name = "test";
    req.importNodeId = "importNode";
    ::ubse::mem::def::UbseMemNumaDesc desc{};
    EXPECT_EQ(UbseMemNumaGet(req, desc), UBSE_OK);
    EXPECT_EQ(desc.name, "test");
    EXPECT_EQ(desc.numaId, 7);
    EXPECT_EQ(desc.importNode.slotId, 10);
    EXPECT_EQ(desc.importNode.hostName, "testHost");
    EXPECT_EQ(desc.size, 8192);
}

// ==================== Hierarchical CLOS UbseMemNumaGet / UbseMemFdGet ====================

namespace {
void StubClosQuery(bool hierarchical = true)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoMaster));
    MOCKER(&adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(true));
    MOCKER(&UbseNodeController::IsHierarchical).stubs().will(returnValue(hierarchical));
}

UbseGlobalLedgerSummaryItem QueryItem(const std::string& name, UbseMemState state, int64_t numaId = -1)
{
    UbseGlobalLedgerSummaryItem item{};
    item.name = name;
    item.importNodeId = "importNode";
    item.state = state;
    item.importNumaId = numaId;
    return item;
}

UbseMemDebtQueryRequest QueryReq(const std::string& name)
{
    UbseMemDebtQueryRequest req{};
    req.name = name;
    req.importNodeId = "importNode";
    return req;
}
} // namespace

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaGet_HierarchicalClosSummaryPaths)
{
    StubClosQuery();
    MOCKER_CPP(UbseNodeGetByNodeIdInMaster).stubs().will(invoke(MockNodeGetByNodeIdInMaster));
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();

    auto importItem = QueryItem("cross", UBSE_MEM_IMPORT_SUCCESS, 6);
    importItem.userInfo.username = "owner";
    importItem.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "42", .size = 8192});
    store.PutNodeNumaImportItem("importNode", importItem);
    store.PutNodeNumaExportItem("exportNode", QueryItem("cross", UBSE_MEM_EXPORT_SUCCESS));

    auto req = QueryReq("cross");
    req.udsInfo.username = "owner";
    ::ubse::mem::def::UbseMemNumaDesc desc{};
    EXPECT_EQ(UBSE_OK, UbseMemNumaGet(req, desc));
    EXPECT_EQ(UbseMemStage::UBSE_EXIST, desc.state);
    EXPECT_EQ("cross", desc.name);
    EXPECT_EQ(6, desc.numaId);
    EXPECT_EQ(8192U, desc.size);
    EXPECT_EQ(10U, desc.importNode.slotId);
    EXPECT_EQ("testHost", desc.exportNode.hostName);

    req.udsInfo.username = "other";
    req.udsInfo.uid = 100;
    EXPECT_EQ(UBSE_ERR_AUTH_FAILED, UbseMemNumaGet(req, desc));

    auto creatingItem = QueryItem("creating", UBSE_MEM_IMPORT_RUNNING);
    creatingItem.userInfo.username = "owner";
    store.PutNodeNumaImportItem("importNode", creatingItem);
    req = QueryReq("creating");
    req.udsInfo.username = "owner";
    desc = {};
    EXPECT_EQ(UBSE_OK, UbseMemNumaGet(req, desc));
    EXPECT_EQ(UbseMemStage::UBSE_CREATING, desc.state);

    // Miss and stale local ledger entry (ignored in hierarchical CLOS) -> UBSE_ERR_NOT_EXIST.
    req = QueryReq("nonexistent");
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, UbseMemNumaGet(req, desc));
    auto staleLocal = std::make_shared<UbseMemNumaBorrowImportObj>();
    staleLocal->req.name = "stale_numa";
    staleLocal->req.udsInfo.username = "owner";
    staleLocal->status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowImportObj>().PutResource("importNode", "stale_numa",
                                                                                          staleLocal);
    req = QueryReq("stale_numa");
    req.udsInfo.username = "owner";
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, UbseMemNumaGet(req, desc));
}

TEST_F(TestUbseMemDebtInfoQueryNuma, FdGet_HierarchicalClosSummaryPaths)
{
    StubClosQuery();
    MOCKER_CPP(UbseNodeGetByNodeIdInMaster).stubs().will(invoke(MockNodeGetByNodeIdInMaster));
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();

    auto importItem = QueryItem("cross-fd", UBSE_MEM_IMPORT_SUCCESS);
    importItem.blockSize = 128;
    importItem.memids = {11, 12};
    importItem.userInfo.username = "owner";
    importItem.exportNumaInfos.push_back(
        UbseMemDebtNumaInfo{.nodeId = "42", .size = 2ULL * 128ULL * 1024ULL * 1024ULL});
    store.PutNodeFdImportItem("importNode", importItem);
    store.PutNodeFdExportItem("exportNode", QueryItem("cross-fd", UBSE_MEM_EXPORT_SUCCESS));

    auto req = QueryReq("cross-fd");
    req.udsInfo.username = "owner";
    UbseMemFdDesc desc{};
    EXPECT_EQ(UBSE_OK, UbseMemFdGet(req, desc));
    EXPECT_EQ(UbseMemStage::UBSE_EXIST, desc.state);
    EXPECT_EQ("cross-fd", desc.name);
    EXPECT_EQ((std::vector<uint64_t>{11U, 12U}), desc.memIds);
    EXPECT_EQ(128ULL * 1024ULL * 1024ULL, desc.unitSize);
    EXPECT_EQ(2ULL * 128ULL * 1024ULL * 1024ULL, desc.totalMemSize);
    EXPECT_EQ(10U, desc.importNode.slotId);
    EXPECT_EQ("testHost", desc.exportNode.hostName);

    req.udsInfo.username = "other";
    req.udsInfo.uid = 100;
    EXPECT_EQ(UBSE_ERR_AUTH_FAILED, UbseMemFdGet(req, desc));

    // Stale local FD ledger entry is ignored in hierarchical CLOS -> UBSE_ERR_NOT_EXIST.
    auto staleLocal = std::make_shared<UbseMemFdBorrowImportObj>();
    staleLocal->req.name = "stale_fd";
    staleLocal->req.udsInfo.username = "owner";
    staleLocal->status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowImportObj>().PutResource("importNode", "stale_fd",
                                                                                        staleLocal);
    req = QueryReq("stale_fd");
    req.udsInfo.username = "owner";
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, UbseMemFdGet(req, desc));
}

TEST_F(TestUbseMemDebtInfoQueryNuma, SingleLayerClos_IgnoresSummaryStore)
{
    StubClosQuery(false);
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = QueryItem("summary-only", UBSE_MEM_IMPORT_SUCCESS, 5);
    item.userInfo.username = "ubse";
    store.PutNodeNumaImportItem("importNode", item);
    store.PutNodeFdImportItem("importNode", item);

    auto req = QueryReq("summary-only");
    req.udsInfo.username = "ubse";
    ::ubse::mem::def::UbseMemNumaDesc numaDesc{};
    UbseMemFdDesc fdDesc{};
    ::ubse::mem::controller::UbseMemNumaDesc numaWithImportDesc{};
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, UbseMemNumaGet(req, numaDesc));
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, UbseMemFdGet(req, fdDesc));
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, UbseMemNumaGetWithImportNode(req, numaWithImportDesc));
}

// ==================== FillExportNuma ====================

TEST_F(TestUbseMemDebtInfoQueryNuma, FillExportNuma_Empty)
{
    ::ubse::mem::def::UbseMemNumaDesc desc{};
    std::vector<UbseMemDebtNumaInfo> empty;
    FillExportNuma(desc, empty);
    SUCCEED();
}

TEST_F(TestUbseMemDebtInfoQueryNuma, FillExportNuma_WithData)
{
    ::ubse::mem::def::UbseMemNumaDesc desc{};
    std::vector<UbseMemDebtNumaInfo> infos;
    UbseMemDebtNumaInfo info1;
    info1.socketId = 2;
    info1.numaId = 5;
    infos.push_back(info1);
    UbseMemDebtNumaInfo info2;
    info2.socketId = 2;
    info2.numaId = 8;
    infos.push_back(info2);

    FillExportNuma(desc, infos);
    EXPECT_EQ(desc.exportNode.socketId[0], 2);
    EXPECT_EQ(desc.exportNode.numaIds[0][0], 5);
    EXPECT_EQ(desc.exportNode.numaIds[0][1], 8);
}

// ==================== UbseMemNumaList ====================

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaList_NotMaster)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoNotMaster));
    UbseMemDebtQueryRequest req;
    std::vector<::ubse::mem::def::UbseMemNumaDesc> result;
    EXPECT_EQ(UbseMemNumaList(req, result), UBSE_ERR_INTERNAL);
}

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaList_NoImportData)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoMaster));
    UbseMemDebtQueryRequest req;
    req.importNodeId = "importNode";
    std::vector<::ubse::mem::def::UbseMemNumaDesc> result;
    EXPECT_EQ(UbseMemNumaList(req, result), UBSE_OK);
    EXPECT_TRUE(result.empty());
}

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaList_PermissionFilter)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoMaster));

    auto importObj = std::make_shared<UbseMemNumaBorrowImportObj>();
    importObj->req.name = "test";
    importObj->req.udsInfo.username = "restricted";
    importObj->status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj->req.size = 4096;

    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowImportObj>().PutResource("importNode", "test",
                                                                                          importObj);

    UbseMemDebtQueryRequest req;
    req.importNodeId = "importNode";
    req.udsInfo.username = "other";
    std::vector<::ubse::mem::def::UbseMemNumaDesc> result;
    EXPECT_EQ(UbseMemNumaList(req, result), UBSE_OK);
    EXPECT_TRUE(result.empty());
}

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaList_Success)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoMaster));
    MOCKER_CPP(UbseNodeGetByNodeIdInMaster).stubs().will(invoke(MockNodeGetByNodeIdInMaster));

    auto importObj = std::make_shared<UbseMemNumaBorrowImportObj>();
    importObj->req.name = "test";
    importObj->req.udsInfo.username = "ubse";
    importObj->status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj->req.size = 4096;
    UbseMemImportResult ir;
    ir.numaId = 7;
    importObj->status.importResults.push_back(ir);
    UbseMemDebtNumaInfo numaInfo;
    numaInfo.nodeId = "42";
    numaInfo.socketId = 3;
    numaInfo.numaId = 5;
    importObj->algoResult.exportNumaInfos.push_back(numaInfo);
    importObj->req.usrInfo[0] = 1;

    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowImportObj>().PutResource("importNode", "test",
                                                                                          importObj);

    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowExportObj>().PutResource(
        "exportNode", GenerateExportObjKey("test", "importNode"), std::make_shared<UbseMemNumaBorrowExportObj>());

    UbseMemDebtQueryRequest req;
    req.importNodeId = "importNode";
    req.udsInfo.username = "ubse";
    std::vector<::ubse::mem::def::UbseMemNumaDesc> result;
    EXPECT_EQ(UbseMemNumaList(req, result), UBSE_OK);
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].name, "test");
    EXPECT_EQ(result[0].numaId, 7);
    EXPECT_EQ(result[0].exportNode.socketId[0], 3);
    EXPECT_EQ(result[0].exportNode.numaIds[0][0], 5);
}

// ==================== UbseMemNumaGetWithImportNode ====================

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaGetWithImportNode_NotMaster)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoNotMaster));
    UbseMemDebtQueryRequest req;
    ::ubse::mem::controller::UbseMemNumaDesc desc{};
    EXPECT_EQ(UbseMemNumaGetWithImportNode(req, desc), UBSE_ERR_INTERNAL);
}

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaGetWithImportNode_ImportObjNotFound)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoMaster));
    UbseMemDebtQueryRequest req;
    req.name = "nonexistent";
    req.importNodeId = "importNode";
    ::ubse::mem::controller::UbseMemNumaDesc desc{};
    EXPECT_EQ(UbseMemNumaGetWithImportNode(req, desc), UBSE_ERR_NOT_EXIST);
}

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaGetWithImportNode_ImportResultsEmpty)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoMaster));

    auto importObj = std::make_shared<UbseMemNumaBorrowImportObj>();
    importObj->req.name = "test";
    importObj->status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj->req.size = 4096;
    UbseMemDebtNumaInfo numaInfo;
    numaInfo.nodeId = "42";
    importObj->algoResult.exportNumaInfos.push_back(numaInfo);

    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowImportObj>().PutResource("importNode", "test",
                                                                                          importObj);

    UbseMemDebtQueryRequest req;
    req.name = "test";
    req.importNodeId = "importNode";
    ::ubse::mem::controller::UbseMemNumaDesc desc{};
    EXPECT_EQ(UbseMemNumaGetWithImportNode(req, desc), UBSE_ERROR);
}

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaGetWithImportNode_Success)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoMaster));
    MOCKER_CPP(UbseNodeGetByNodeIdInMaster).stubs().will(invoke(MockNodeGetByNodeIdInMaster));

    auto importObj = std::make_shared<UbseMemNumaBorrowImportObj>();
    importObj->req.name = "test";
    importObj->status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj->req.size = 8192;
    UbseMemImportResult ir;
    ir.numaId = 7;
    importObj->status.importResults.push_back(ir);
    UbseMemDebtNumaInfo exportNuma;
    exportNuma.nodeId = "42";
    exportNuma.socketId = 3;
    importObj->algoResult.exportNumaInfos.push_back(exportNuma);

    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowImportObj>().PutResource("importNode", "test",
                                                                                          importObj);

    UbseMemDebtQueryRequest req;
    req.name = "test";
    req.importNodeId = "importNode";
    ::ubse::mem::controller::UbseMemNumaDesc desc{};
    EXPECT_EQ(UbseMemNumaGetWithImportNode(req, desc), UBSE_OK);
    EXPECT_EQ(desc.name, "test");
    EXPECT_EQ(desc.numaId, 7);
    EXPECT_EQ(desc.importNode.slotId, 10);
    EXPECT_EQ(desc.importNode.hostName, "testHost");
    EXPECT_EQ(desc.exportNode.slotId, 10);
    EXPECT_EQ(desc.exportNode.hostName, "testHost");
    EXPECT_EQ(desc.size, 8192);
}

// ==================== UbseNumaExportObjGet / UbseNumaImportObjGet ====================

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaExportObjGet_NotInDebt)
{
    UbseMemNumaBorrowExportObj result = UbseNumaExportObjGet("exportNode", "nonexistent", "importNode", false);
    EXPECT_TRUE(result.req.name.empty());
}

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaExportObjGet_Success)
{
    auto exportObj = std::make_shared<UbseMemNumaBorrowExportObj>();
    exportObj->req.name = "test";
    exportObj->req.importNodeId = "importNode";
    exportObj->status.state = UBSE_MEM_EXPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowExportObj>().PutResource(
        "exportNode", GenerateExportObjKey("test", "importNode"), exportObj);

    UbseMemNumaBorrowExportObj result = UbseNumaExportObjGet("exportNode", "test", "importNode", false);
    EXPECT_EQ(result.req.name, "test");
    EXPECT_EQ(result.req.importNodeId, "importNode");
}

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaImportObjGet_NotInDebt)
{
    UbseMemNumaBorrowImportObj result = UbseNumaImportObjGet("importNode", "nonexistent", false);
    EXPECT_TRUE(result.req.name.empty());
}

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaImportObjGet_Success)
{
    auto importObj = std::make_shared<UbseMemNumaBorrowImportObj>();
    importObj->req.name = "test";
    importObj->status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowImportObj>().PutResource("importNode", "test",
                                                                                          importObj);

    UbseMemNumaBorrowImportObj result = UbseNumaImportObjGet("importNode", "test", false);
    EXPECT_EQ(result.req.name, "test");
}

// ==================== Hierarchical CLOS Summary Queries ====================

static void MockNodeByIdDistinct(const std::string& id, def::UbseNode& node)
{
    if (id == "importNode") {
        node.slotId = 11;
        node.hostName = "importHost";
        node.socketId[0] = 1;
        node.socketId[1] = 2;
    } else if (id == "42") {
        node.slotId = 42;
        node.hostName = "exportHost";
        node.socketId[0] = 3;
        node.socketId[1] = 4;
    }
}

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaGetWithImportNode_HierarchicalClosSummaryPaths)
{
    StubClosQuery();
    MOCKER_CPP(UbseNodeGetByNodeIdInMaster).stubs().will(invoke(MockNodeByIdDistinct));
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();

    auto summary = QueryItem("clos_numa_get", UBSE_MEM_IMPORT_SUCCESS, 9);
    summary.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "42", .socketId = 3, .numaId = 5, .size = 4096});
    summary.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "42", .socketId = 3, .numaId = 6, .size = 8192});
    for (uint32_t i = 0; i < ubse::mem::controller::UBSE_MAX_USR_INFO_LEN; ++i) {
        summary.usrInfo[i] = static_cast<uint8_t>(i + 1);
    }
    store.PutNodeNumaImportItem("importNode", summary);

    auto req = QueryReq("clos_numa_get");
    ::ubse::mem::controller::UbseMemNumaDesc desc{};
    EXPECT_EQ(UBSE_OK, UbseMemNumaGetWithImportNode(req, desc));
    EXPECT_EQ("clos_numa_get", desc.name);
    EXPECT_EQ(9, desc.numaId);
    EXPECT_EQ(12288U, desc.size);
    EXPECT_EQ(11U, desc.importNode.slotId);
    EXPECT_EQ("importHost", desc.importNode.hostName);
    EXPECT_EQ(42U, desc.exportNode.slotId);
    EXPECT_EQ("exportHost", desc.exportNode.hostName);
    EXPECT_EQ(0, std::memcmp(summary.usrInfo, desc.usrInfo, ubse::mem::controller::UBSE_MAX_USR_INFO_LEN));

    store.PutNodeNumaImportItem("importNode", QueryItem("bad_numa", UBSE_MEM_IMPORT_SUCCESS, -1));
    store.PutNodeNumaImportItem("importNode", QueryItem("destroyed_numa", UBSE_MEM_IMPORT_DESTROYED, 3));
    req.name = "bad_numa";
    EXPECT_EQ(UBSE_ERROR, UbseMemNumaGetWithImportNode(req, desc));
    req.name = "destroyed_numa";
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, UbseMemNumaGetWithImportNode(req, desc));

    // Stale local ledger entry is ignored in hierarchical CLOS -> UBSE_ERR_NOT_EXIST.
    auto staleLocal = std::make_shared<UbseMemNumaBorrowImportObj>();
    staleLocal->req.name = "stale_with_import";
    staleLocal->status.state = UBSE_MEM_IMPORT_SUCCESS;
    staleLocal->status.importResults.push_back(UbseMemImportResult{.numaId = 7});
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowImportObj>().PutResource(
        "importNode", "stale_with_import", staleLocal);
    req.name = "stale_with_import";
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, UbseMemNumaGetWithImportNode(req, desc));
}

namespace {
template <class PutImport, class PutExport>
void SeedListItems(const std::string& prefix, UbseGlobalLedgerSummaryItem item, UbseGlobalLedgerSummaryItem creating,
                   PutImport putImport, PutExport putExport)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    (store.*putImport)("importNode", item);
    auto exp = item;
    exp.state = UBSE_MEM_EXPORT_SUCCESS;
    (store.*putExport)("42", exp);
    (store.*putImport)("importNode", creating);

    auto destroyed = item;
    destroyed.name = prefix + "_destroyed";
    destroyed.state = UBSE_MEM_IMPORT_DESTROYED;
    (store.*putImport)("importNode", destroyed);
    item.name = prefix + "_denied";
    item.userInfo.username = "other";
    item.userInfo.uid = 2000;
    (store.*putImport)("importNode", item);
}
} // namespace

template <class Desc, class List>
static void ExpectHierarchicalList(List list)
{
    StubClosQuery();
    MOCKER_CPP(UbseNodeGetByNodeIdInMaster).stubs().will(invoke(MockNodeByIdDistinct));

    // Absent node returns UBSE_OK with empty vector.
    UbseMemDebtQueryRequest req{};
    req.importNodeId = "missingNode";
    req.udsInfo.username = "owner";
    std::vector<Desc> descs;
    EXPECT_EQ(UBSE_OK, list(req, descs));
    EXPECT_TRUE(descs.empty());

    if constexpr (std::is_same_v<Desc, UbseMemFdDesc>) {
        auto existItem = QueryItem("fd_exist", UBSE_MEM_IMPORT_SUCCESS);
        existItem.blockSize = 128;
        existItem.memids = {10, 11};
        existItem.userInfo.username = "owner";
        existItem.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "42", .size = 256ULL * 1024 * 1024});
        // Empty memids during creation: sum both export sizes.
        auto creatingItem = QueryItem("fd_creating", UBSE_MEM_IMPORT_RUNNING);
        creatingItem.blockSize = 128;
        creatingItem.userInfo.username = "owner";
        creatingItem.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "42", .size = 64ULL * 1024 * 1024});
        creatingItem.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "42", .size = 64ULL * 1024 * 1024});
        using Store = UbseGlobalLedgerSummaryStore;
        SeedListItems("fd", existItem, creatingItem, &Store::PutNodeFdImportItem, &Store::PutNodeFdExportItem);
    } else {
        auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
        auto validItem = QueryItem("numa_valid", UBSE_MEM_IMPORT_SUCCESS, 7);
        validItem.userInfo.username = "owner";
        validItem.usrInfo[0] = 0x5A;
        validItem.exportNumaInfos.push_back(
            UbseMemDebtNumaInfo{.nodeId = "42", .socketId = 3, .numaId = 5, .size = 4096});
        auto creatingItem = validItem;
        creatingItem.name = "numa_creating";
        creatingItem.state = UBSE_MEM_IMPORT_RUNNING;
        creatingItem.importNumaId = -1;
        using Store = UbseGlobalLedgerSummaryStore;
        SeedListItems("numa", validItem, creatingItem, &Store::PutNodeNumaImportItem, &Store::PutNodeNumaExportItem);

        // UBSE_EXIST with importNumaId < 0 -> rejected by FillNumaDescByImportSummary.
        UbseGlobalLedgerSummaryItem badExist = validItem;
        badExist.name = "numa_bad_exist";
        badExist.importNumaId = -1;
        store.PutNodeNumaImportItem("importNode", badExist);
        auto badExistExp = validItem;
        badExistExp.state = UBSE_MEM_EXPORT_SUCCESS;
        badExistExp.name = "numa_bad_exist";
        store.PutNodeNumaExportItem("42", badExistExp);
    }

    req.importNodeId = "importNode";
    req.udsInfo.username = "owner";
    req.udsInfo.uid = 1000;
    EXPECT_EQ(UBSE_OK, list(req, descs));
    ASSERT_EQ(2U, descs.size());
    if constexpr (std::is_same_v<Desc, UbseMemFdDesc>) {
        EXPECT_EQ("fd_creating", descs[0].name);
        EXPECT_EQ(UbseMemStage::UBSE_CREATING, descs[0].state);
        EXPECT_EQ(128ULL * 1024 * 1024, descs[0].totalMemSize);
        EXPECT_TRUE(descs[0].memIds.empty());
        EXPECT_EQ("fd_exist", descs[1].name);
        EXPECT_EQ(UbseMemStage::UBSE_EXIST, descs[1].state);
        EXPECT_EQ(256ULL * 1024 * 1024, descs[1].totalMemSize);
        EXPECT_EQ(2U, descs[1].memIds.size());
    } else {
        EXPECT_EQ("numa_creating", descs[0].name);
        EXPECT_EQ(UbseMemStage::UBSE_CREATING, descs[0].state);
        EXPECT_EQ("numa_valid", descs[1].name);
        EXPECT_EQ(UbseMemStage::UBSE_EXIST, descs[1].state);
        EXPECT_EQ(7, descs[1].numaId);
        EXPECT_EQ(4096U, descs[1].size);
        EXPECT_EQ(0x5A, descs[1].usrInfo[0]);
        EXPECT_EQ(3U, descs[1].exportNode.socketId[0]);
        EXPECT_EQ(5U, descs[1].exportNode.numaIds[0][0]);

        // Directly confirm FillNumaDescByImportSummary returns UBSE_ERROR via UbseMemNumaGet.
        ::ubse::mem::def::UbseMemNumaDesc singleDesc{};
        req.name = "numa_bad_exist";
        EXPECT_EQ(UBSE_ERROR, UbseMemNumaGet(req, singleDesc));
    }
}

TEST_F(TestUbseMemDebtInfoQueryNuma, FdList_HierarchicalClosAbsentNodeFiltersAndCreatingSize)
{
    ExpectHierarchicalList<UbseMemFdDesc>([](auto& req, auto& descs) { return UbseMemFdList(req, descs); });
}

TEST_F(TestUbseMemDebtInfoQueryNuma, NumaList_HierarchicalClosAbsentNodeFiltersAndRejectsInvalidNumaId)
{
    ExpectHierarchicalList<::ubse::mem::def::UbseMemNumaDesc>(
        [](auto& req, auto& descs) { return UbseMemNumaList(req, descs); });
}
} // namespace ubse::mem_controller::ut
