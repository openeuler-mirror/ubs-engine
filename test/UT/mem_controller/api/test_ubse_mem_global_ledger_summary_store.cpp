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

#include "test_ubse_mem_global_ledger_summary_store.h"

#include <chrono>

#include "ubse_error.h"
#include "ubse_mem_advice.h"
#include "ubse_mem_global_ledger_summary.h"
#include "ubse_mem_global_ledger_summary_store.h"
#include "ubse_mmi_def.h"

namespace ubse::mem::controller::ut {
using namespace ubse::mem::controller;
using namespace ubse::adapter_plugins::mmi;

// ==================== Helper Functions ====================

UbseGlobalLedgerSummaryItem CreateTestItem(const std::string& name, UbseMemState state)
{
    UbseGlobalLedgerSummaryItem item;
    item.name = name;
    item.state = state;
    item.blockSize = 128;
    return item;
}

// ==================== SetUp / TearDown ====================

void TestGlobalLedgerSummaryStore::SetUp()
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    store.Clear();
    Test::SetUp();
}

void TestGlobalLedgerSummaryStore::TearDown()
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    store.Clear();
    Test::TearDown();
    GlobalMockObject::verify();
}

// ==================== LS-01 ====================

TEST_F(TestGlobalLedgerSummaryStore, PutNodeExportItem_StoresCorrectly)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = CreateTestItem("test_export", UBSE_MEM_EXPORT_SUCCESS);
    store.PutNodeExportItem("1", item);

    EXPECT_TRUE(store.ContainsBorrowName("test_export"));
}

// ==================== LS-02 ====================

TEST_F(TestGlobalLedgerSummaryStore, PutNodeImportItem_StoresCorrectly)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = CreateTestItem("test_import", UBSE_MEM_IMPORT_SUCCESS);
    store.PutNodeImportItem("1", item);

    EXPECT_TRUE(store.ContainsAttachName("1", "test_import"));
}

// ==================== LS-03 ====================

TEST_F(TestGlobalLedgerSummaryStore, UpdateNodeExportItem_UpdatesState)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = CreateTestItem("export_update", UBSE_MEM_EXPORT_RUNNING);
    store.PutNodeExportItem("1", item);

    bool updated = store.UpdateNodeExportItem("1", "export_update", UBSE_MEM_EXPORT_SUCCESS);
    EXPECT_TRUE(updated);

    UbseMemShareBorrowExportObj out;
    auto ret = store.GetExportItem("export_update", out);
    EXPECT_EQ(UBSE_OK, ret);
    EXPECT_EQ(UBSE_MEM_EXPORT_SUCCESS, out.status.state);
}

// ==================== LS-04 ====================

TEST_F(TestGlobalLedgerSummaryStore, UpdateNodeImportItem_UpdatesState)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = CreateTestItem("import_update", UBSE_MEM_IMPORT_RUNNING);
    store.PutNodeImportItem("1", item);

    bool updated = store.UpdateNodeImportItem("1", "import_update", UBSE_MEM_IMPORT_SUCCESS);
    EXPECT_TRUE(updated);

    UbseMemShareBorrowImportObj out;
    auto ret = store.GetImportItem("import_update", "1", out);
    EXPECT_EQ(UBSE_OK, ret);
    EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, out.status.state);
}

// ==================== LS-05 ====================

TEST_F(TestGlobalLedgerSummaryStore, UpdateNodeExportItemMemIds_StoresBoth)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = CreateTestItem("export_memids", UBSE_MEM_EXPORT_SUCCESS);
    store.PutNodeExportItem("1", item);

    std::vector<uint16_t> memIds = {10, 20};
    std::vector<UbMemFaultType> faultTypes = {UB_MEM_HEALTHY, UB_MEM_HEALTHY};
    bool updated = store.UpdateNodeExportItemMemIds("1", "export_memids", memIds, faultTypes);
    EXPECT_TRUE(updated);

    UbseMemShareBorrowExportObj out;
    auto ret = store.GetExportItem("export_memids", out);
    EXPECT_EQ(UBSE_OK, ret);
    EXPECT_EQ(static_cast<size_t>(2), out.status.exportObmmInfo.size());
    EXPECT_EQ(static_cast<uint64_t>(10), out.status.exportObmmInfo[0].memId);
    EXPECT_EQ(UB_MEM_HEALTHY, out.status.exportObmmInfo[0].memIdStatus);
    EXPECT_EQ(static_cast<uint64_t>(20), out.status.exportObmmInfo[1].memId);
    EXPECT_EQ(UB_MEM_HEALTHY, out.status.exportObmmInfo[1].memIdStatus);
}

// ==================== LS-06 ====================

TEST_F(TestGlobalLedgerSummaryStore, UpdateNodeImportItemMemIds_StoresMemIds)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = CreateTestItem("import_memids", UBSE_MEM_IMPORT_SUCCESS);
    store.PutNodeImportItem("1", item);

    std::vector<uint16_t> memIds = {5, 15, 25};
    std::vector<UbMemFaultType> faultTypes = {UB_MEM_HEALTHY, UB_MEM_HEALTHY, UB_MEM_HEALTHY};
    bool updated = store.UpdateNodeImportItemMemIds("1", "import_memids", memIds, faultTypes);
    EXPECT_TRUE(updated);

    UbseMemShareBorrowImportObj out;
    auto ret = store.GetImportItem("import_memids", "1", out);
    EXPECT_EQ(UBSE_OK, ret);
    EXPECT_EQ(static_cast<size_t>(3), out.status.importResults.size());
    EXPECT_EQ(static_cast<uint64_t>(5), out.status.importResults[0].memId);
    EXPECT_EQ(static_cast<uint64_t>(15), out.status.importResults[1].memId);
    EXPECT_EQ(static_cast<uint64_t>(25), out.status.importResults[2].memId);
}

// ==================== LS-07 ====================

TEST_F(TestGlobalLedgerSummaryStore, RemoveNodeExportItem_DeletesEntry)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = CreateTestItem("remove_export", UBSE_MEM_EXPORT_SUCCESS);
    store.PutNodeExportItem("1", item);
    EXPECT_TRUE(store.ContainsBorrowName("remove_export"));

    store.RemoveNodeExportItem("1", "remove_export");
    EXPECT_FALSE(store.ContainsBorrowName("remove_export"));
}

// ==================== LS-08 ====================

TEST_F(TestGlobalLedgerSummaryStore, RemoveNodeImportItem_DeletesEntry)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = CreateTestItem("remove_import", UBSE_MEM_IMPORT_SUCCESS);
    store.PutNodeImportItem("1", item);
    EXPECT_TRUE(store.ContainsAttachName("1", "remove_import"));

    store.RemoveNodeImportItem("1", "remove_import");
    EXPECT_FALSE(store.ContainsAttachName("1", "remove_import"));
}

// ==================== LS-09 ====================

TEST_F(TestGlobalLedgerSummaryStore, ContainsBorrowName_Exists_True)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = CreateTestItem("borrow_exists", UBSE_MEM_EXPORT_SUCCESS);
    store.PutNodeExportItem("1", item);

    EXPECT_TRUE(store.ContainsBorrowName("borrow_exists"));
}

// ==================== LS-10 ====================

TEST_F(TestGlobalLedgerSummaryStore, ContainsBorrowName_NotExists_False)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    EXPECT_FALSE(store.ContainsBorrowName("nonexistent_borrow"));
}

// ==================== LS-11 ====================

TEST_F(TestGlobalLedgerSummaryStore, ContainsAttachName_Exists_True)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = CreateTestItem("attach_exists", UBSE_MEM_IMPORT_SUCCESS);
    store.PutNodeImportItem("1", item);

    EXPECT_TRUE(store.ContainsAttachName("1", "attach_exists"));
}

// ==================== LS-12 ====================

TEST_F(TestGlobalLedgerSummaryStore, ContainsAttachName_WrongNodeId_False)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = CreateTestItem("attach_wrong_node", UBSE_MEM_IMPORT_SUCCESS);
    store.PutNodeImportItem("1", item);

    EXPECT_FALSE(store.ContainsAttachName("2", "attach_wrong_node"));
}

// ==================== LS-13 ====================

TEST_F(TestGlobalLedgerSummaryStore, GetAllImportItems_FiltersByName)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto itemA1 = CreateTestItem("a", UBSE_MEM_IMPORT_SUCCESS);
    auto itemA2 = CreateTestItem("a", UBSE_MEM_IMPORT_SUCCESS);
    auto itemB = CreateTestItem("b", UBSE_MEM_IMPORT_SUCCESS);
    store.PutNodeImportItem("1", itemA1);
    store.PutNodeImportItem("2", itemA2);
    store.PutNodeImportItem("3", itemB);

    std::vector<std::pair<std::string, UbseGlobalLedgerSummaryItem>> importObjs;
    store.GetAllImportItems(importObjs, "a");
    EXPECT_EQ(static_cast<size_t>(2), importObjs.size());
}

// ==================== LS-14 ====================

TEST_F(TestGlobalLedgerSummaryStore, GetAllNodeSummaries_MultipleNodes)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item1 = CreateTestItem("multi_node_1", UBSE_MEM_EXPORT_SUCCESS);
    auto item2 = CreateTestItem("multi_node_2", UBSE_MEM_EXPORT_SUCCESS);
    store.PutNodeExportItem("1", item1);
    store.PutNodeExportItem("2", item2);

    UbseGlobalNodeLedgerSummaryTable summaries;
    auto ret = store.GetAllNodeSummaries(summaries);
    EXPECT_EQ(UBSE_OK, ret);
    EXPECT_EQ(static_cast<size_t>(2), summaries.size());
}

// ==================== LS-15 ====================

TEST_F(TestGlobalLedgerSummaryStore, ContainsNodeSummary_Exists_True)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = CreateTestItem("node_exists", UBSE_MEM_EXPORT_SUCCESS);
    store.PutNodeExportItem("1", item);

    EXPECT_TRUE(store.ContainsNodeSummary("1"));
}

// ==================== LS-16 ====================

TEST_F(TestGlobalLedgerSummaryStore, RemoveNodeSummary_RemovesAll)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item1 = CreateTestItem("remove_node_a", UBSE_MEM_EXPORT_SUCCESS);
    auto item2 = CreateTestItem("remove_node_b", UBSE_MEM_EXPORT_SUCCESS);
    store.PutNodeExportItem("1", item1);
    store.PutNodeExportItem("1", item2);
    EXPECT_TRUE(store.ContainsNodeSummary("1"));

    store.RemoveNodeSummary("1");
    EXPECT_FALSE(store.ContainsNodeSummary("1"));
    EXPECT_FALSE(store.ContainsBorrowName("remove_node_a"));
    EXPECT_FALSE(store.ContainsBorrowName("remove_node_b"));
}

// ==================== LS-17 ====================

TEST_F(TestGlobalLedgerSummaryStore, GetExportItem_ReturnsFullItem)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    UbseGlobalLedgerSummaryItem item;
    item.name = "full_export";
    item.blockSize = 256;
    item.state = UBSE_MEM_EXPORT_SUCCESS;

    UbseMemDebtNumaInfo numaInfo;
    numaInfo.nodeId = "numa0";
    numaInfo.size = 4096;
    item.exportNumaInfos.push_back(numaInfo);

    item.memids = {42, 43};
    item.faultTypes = {UB_MEM_HEALTHY, UB_MEM_HEALTHY};
    item.nodelist = {"nodeA", "nodeB"};

    store.PutNodeExportItem("1", item);

    UbseMemShareBorrowExportObj out;
    auto ret = store.GetExportItem("full_export", out);
    EXPECT_EQ(UBSE_OK, ret);
    EXPECT_EQ("full_export", out.req.name);
    EXPECT_EQ(static_cast<uint32_t>(256), out.algoResult.blockSize);
    EXPECT_EQ(static_cast<size_t>(1), out.algoResult.exportNumaInfos.size());
    EXPECT_EQ("numa0", out.algoResult.exportNumaInfos[0].nodeId);
    EXPECT_EQ(static_cast<uint64_t>(4096), out.algoResult.exportNumaInfos[0].size);
    EXPECT_EQ(UBSE_MEM_EXPORT_SUCCESS, out.status.state);
    EXPECT_EQ(static_cast<size_t>(2), out.status.exportObmmInfo.size());
    EXPECT_EQ(static_cast<uint64_t>(42), out.status.exportObmmInfo[0].memId);
    EXPECT_EQ(UB_MEM_HEALTHY, out.status.exportObmmInfo[0].memIdStatus);
    EXPECT_EQ(static_cast<uint64_t>(43), out.status.exportObmmInfo[1].memId);
    EXPECT_EQ(UB_MEM_HEALTHY, out.status.exportObmmInfo[1].memIdStatus);
    EXPECT_EQ(static_cast<size_t>(2), out.req.shmRegion.nodelist.size());
    EXPECT_EQ("nodeA", out.req.shmRegion.nodelist[0].nodeId);
    EXPECT_EQ("nodeB", out.req.shmRegion.nodelist[1].nodeId);
    EXPECT_EQ(static_cast<size_t>(2), out.req.shmRegion.nodeNum);
    EXPECT_EQ(static_cast<uint64_t>(4096), out.req.size);
}

// ==================== LS-18 ====================

TEST_F(TestGlobalLedgerSummaryStore, GetImportItem_ReturnsFullItem)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    UbseGlobalLedgerSummaryItem item;
    item.name = "full_import";
    item.blockSize = 512;
    item.state = UBSE_MEM_IMPORT_SUCCESS;
    item.memids = {7, 8, 9};
    item.nodelist = {"nodeX"};

    UbseMemDebtNumaInfo numaInfo;
    numaInfo.nodeId = "numa1";
    numaInfo.size = 8192;
    item.exportNumaInfos.push_back(numaInfo);

    store.PutNodeImportItem("1", item);

    UbseMemShareBorrowImportObj out;
    auto ret = store.GetImportItem("full_import", "1", out);
    EXPECT_EQ(UBSE_OK, ret);
    EXPECT_EQ("full_import", out.req.name);
    EXPECT_EQ(static_cast<uint32_t>(512), out.algoResult.blockSize);
    EXPECT_EQ(static_cast<size_t>(1), out.algoResult.exportNumaInfos.size());
    EXPECT_EQ("numa1", out.algoResult.exportNumaInfos[0].nodeId);
    EXPECT_EQ(static_cast<uint64_t>(8192), out.algoResult.exportNumaInfos[0].size);
    EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, out.status.state);
    EXPECT_EQ("1", out.importNodeId);
    EXPECT_EQ(static_cast<uint64_t>(8192), out.req.size);
    EXPECT_EQ(static_cast<size_t>(3), out.status.importResults.size());
    EXPECT_EQ(static_cast<uint64_t>(7), out.status.importResults[0].memId);
    EXPECT_EQ(static_cast<uint64_t>(8), out.status.importResults[1].memId);
    EXPECT_EQ(static_cast<uint64_t>(9), out.status.importResults[2].memId);
    EXPECT_EQ(static_cast<size_t>(1), out.req.shmRegion.nodelist.size());
    EXPECT_EQ("nodeX", out.req.shmRegion.nodelist[0].nodeId);
}

// ==================== LS-19 ====================

TEST_F(TestGlobalLedgerSummaryStore, Clear_ClearsAllData)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto exportItem = CreateTestItem("clear_export", UBSE_MEM_EXPORT_SUCCESS);
    auto importItem = CreateTestItem("clear_import", UBSE_MEM_IMPORT_SUCCESS);
    store.PutNodeExportItem("1", exportItem);
    store.PutNodeImportItem("1", importItem);
    store.PutNodeImportItem("2", importItem);

    EXPECT_TRUE(store.ContainsBorrowName("clear_export"));
    EXPECT_TRUE(store.ContainsAttachName("1", "clear_import"));

    store.Clear();

    EXPECT_FALSE(store.ContainsBorrowName("clear_export"));
    EXPECT_FALSE(store.ContainsAttachName("1", "clear_import"));
    EXPECT_FALSE(store.ContainsAttachName("2", "clear_import"));
}

// ==================== LS-20 ====================

TEST_F(TestGlobalLedgerSummaryStore, PutNodeSummary_StoresSummary)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();

    UbseGlobalNodeLedgerSummary summary;
    summary.nodeId = "10";

    UbseGlobalLedgerSummaryItem exportItem;
    exportItem.name = "summary_export";
    exportItem.state = UBSE_MEM_EXPORT_SUCCESS;
    summary.shmSummary.exportItems["summary_export"] = exportItem;

    UbseGlobalLedgerSummaryItem importItem;
    importItem.name = "summary_import";
    importItem.state = UBSE_MEM_IMPORT_SUCCESS;
    summary.shmSummary.importItems["summary_import"] = importItem;

    auto ret = store.PutNodeSummary(summary);
    EXPECT_EQ(UBSE_OK, ret);

    UbseGlobalNodeLedgerSummary out;
    ret = store.GetNodeSummary("10", out);
    EXPECT_EQ(UBSE_OK, ret);
    EXPECT_EQ("10", out.nodeId);
    EXPECT_EQ(static_cast<size_t>(1), out.shmSummary.exportItems.size());
    EXPECT_EQ("summary_export", out.shmSummary.exportItems["summary_export"].name);
    EXPECT_EQ(static_cast<size_t>(1), out.shmSummary.importItems.size());
    EXPECT_EQ("summary_import", out.shmSummary.importItems["summary_import"].name);
}

namespace {
UbseGlobalLedgerSummaryItem Item(const std::string& name, const std::string& importNode, UbseMemState state,
                                 uint64_t reqId = 0)
{
    auto item = CreateTestItem(name, state);
    item.importNodeId = importNode;
    item.requestId = reqId;
    return item;
}
} // namespace

TEST_F(TestGlobalLedgerSummaryStore, NumaAndAddrSummaryAccessors)
{
    using Store = UbseGlobalLedgerSummaryStore;
    auto& store = Store::GetInstance();
    auto checkType = [&](int expectedNuma, auto putExp, auto putImp, auto getExp, auto getImp, auto updExp, auto updImp,
                         auto remExp, auto remImp) {
        store.Clear();
        auto exp = Item("exp", "2", UBSE_MEM_EXPORT_RUNNING);
        exp.blockSize = 256;
        exp.requestNodeId = "pending";
        auto imp = Item("imp", "2", UBSE_MEM_IMPORT_RUNNING);
        imp.requestNodeId = "pending";
        (store.*putExp)("1", exp);
        (store.*putImp)("2", imp);

        UbseGlobalLedgerSummaryItem out{};
        EXPECT_EQ(UBSE_OK, (store.*getExp)("exp", "2", out));
        EXPECT_EQ(256U, out.blockSize);
        EXPECT_EQ(UBSE_ERR_NOT_EXIST, (store.*getExp)("exp", "3", out));
        EXPECT_EQ(UBSE_ERR_NOT_EXIST, (store.*getImp)("imp", "3", out));

        // Non-SUCCESS update preserves requestNodeId; SUCCESS update clears it.
        EXPECT_TRUE((store.*updExp)("1", "exp", "2", UBSE_MEM_EXPORT_DESTROYING));
        EXPECT_TRUE(updImp("imp", UBSE_MEM_IMPORT_DESTROYING));
        ASSERT_EQ(UBSE_OK, (store.*getExp)("exp", "2", out));
        EXPECT_EQ("pending", out.requestNodeId);
        ASSERT_EQ(UBSE_OK, (store.*getImp)("imp", "2", out));
        EXPECT_EQ("pending", out.requestNodeId);

        EXPECT_TRUE((store.*updExp)("1", "exp", "2", UBSE_MEM_EXPORT_SUCCESS));
        EXPECT_TRUE(updImp("imp", UBSE_MEM_IMPORT_SUCCESS));
        EXPECT_FALSE((store.*updExp)("1", "absent", "2", UBSE_MEM_EXPORT_SUCCESS));
        EXPECT_FALSE(updImp("absent", UBSE_MEM_IMPORT_SUCCESS));
        ASSERT_EQ(UBSE_OK, (store.*getExp)("exp", "2", out));
        EXPECT_EQ(UBSE_MEM_EXPORT_SUCCESS, out.state);
        EXPECT_TRUE(out.requestNodeId.empty());
        ASSERT_EQ(UBSE_OK, (store.*getImp)("imp", "2", out));
        EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, out.state);
        EXPECT_TRUE(out.requestNodeId.empty());
        if (expectedNuma >= 0) {
            EXPECT_EQ(expectedNuma, out.importNumaId);
        }

        (store.*remExp)("1", "exp", "2");
        (store.*remImp)("2", "imp", "2");
        EXPECT_EQ(UBSE_ERR_NOT_EXIST, (store.*getExp)("exp", "2", out));
        EXPECT_EQ(UBSE_ERR_NOT_EXIST, (store.*getImp)("imp", "2", out));
    };

    checkType(
        4, &Store::PutNodeNumaExportItem, &Store::PutNodeNumaImportItem, &Store::GetNumaExportItem,
        &Store::GetNumaImportItem, &Store::UpdateNodeNumaExportItem,
        [&](const std::string& n, UbseMemState s) { return store.UpdateNodeNumaImportItem("2", n, "2", s, 4); },
        &Store::RemoveNodeNumaExportItem, &Store::RemoveNodeNumaImportItem);
    checkType(
        -1, &Store::PutNodeAddrExportItem, &Store::PutNodeAddrImportItem, &Store::GetAddrExportItem,
        &Store::GetAddrImportItem, &Store::UpdateNodeAddrExportItem,
        [&](const std::string& n, UbseMemState s) { return store.UpdateNodeAddrImportItem("2", n, "2", s); },
        &Store::RemoveNodeAddrExportItem, &Store::RemoveNodeAddrImportItem);
}

TEST_F(TestGlobalLedgerSummaryStore, UpdateClosTransition_AtomicUpdateSnapshotPreservesNumaAndRejectsInvalid)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto seed = [](const char* name, UbseMemState state, uint64_t reqId, const char* reqNode, int64_t numa = -1) {
        auto item = Item(name, "2", state, reqId);
        item.requestNodeId = reqNode;
        item.importNumaId = numa;
        return item;
    };
    const auto numaImp = seed("numa_trans", UBSE_MEM_IMPORT_SUCCESS, 100, "orig-numa", 5);
    store.PutNodeNumaImportItem("2", numaImp);
    store.PutNodeFdExportItem("1", seed("fd_trans", UBSE_MEM_EXPORT_SUCCESS, 110, "orig-fd"));
    store.PutNodeAddrImportItem("2", seed("addr_trans", UBSE_MEM_IMPORT_SUCCESS, 120, "orig-addr", 8));
    store.PutNodeExportItem("1", seed("shm_trans", UBSE_MEM_EXPORT_SUCCESS, 130, ""));

    // Atomic NUMA transition captures snapshot, preserves importNumaId, fences stale report, and restores cleanly.
    ClosTransitionSnapshot prev{};
    ASSERT_TRUE(store.UpdateClosTransition(MemType::NUMA, false, "2", "numa_trans", "2", UBSE_MEM_IMPORT_DESTROYING,
                                           500, "ret-numa", &prev));
    EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, prev.state);
    EXPECT_EQ(100U, prev.requestId);
    EXPECT_EQ("orig-numa", prev.requestNodeId);

    UbseGlobalNodeLedgerSummary stale{};
    stale.nodeId = "2";
    stale.numaSummary.importItems[GenerateNumaSummaryKey("numa_trans", "2")] = numaImp;
    EXPECT_EQ(UBSE_OK, store.PutNodeSummary(stale));
    UbseGlobalLedgerSummaryItem out{};
    ASSERT_EQ(UBSE_OK, store.GetNumaImportItem("numa_trans", "2", out));
    EXPECT_EQ(UBSE_MEM_IMPORT_DESTROYING, out.state);
    EXPECT_EQ(5, out.importNumaId);

    ASSERT_TRUE(store.UpdateClosTransition(MemType::NUMA, false, "2", "numa_trans", "2", prev.state, prev.requestId,
                                           prev.requestNodeId));
    ASSERT_EQ(UBSE_OK, store.GetNumaImportItem("numa_trans", "2", out));
    EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, out.state);
    EXPECT_EQ("orig-numa", out.requestNodeId);
    EXPECT_EQ(5, out.importNumaId);

    // FD export & ADDR import transitions succeed and preserve importNumaId.
    ASSERT_TRUE(store.UpdateClosTransition(MemType::FD, true, "1", "fd_trans", "2", UBSE_MEM_EXPORT_DESTROYING, 510,
                                           "ret-fd", &prev));
    ASSERT_EQ(UBSE_OK, store.GetFdExportItem("fd_trans", "2", out));
    EXPECT_EQ("ret-fd", out.requestNodeId);
    ASSERT_TRUE(store.UpdateClosTransition(MemType::ADDR, false, "2", "addr_trans", "2", UBSE_MEM_IMPORT_DESTROYING,
                                           520, "ret-addr", &prev));
    ASSERT_EQ(UBSE_OK, store.GetAddrImportItem("addr_trans", "2", out));
    EXPECT_EQ(8, out.importNumaId);

    // Rejects MemType::SHM and absent entries without clobbering sentinel.
    ClosTransitionSnapshot sentinel{UBSE_MEM_EXPORT_RUNNING, 777, "keep"};
    EXPECT_FALSE(store.UpdateClosTransition(MemType::SHM, true, "1", "shm_trans", "", UBSE_MEM_EXPORT_DESTROYING, 600,
                                            "ret-shm", &sentinel));
    EXPECT_FALSE(store.UpdateClosTransition(MemType::SHM, false, "1", "shm_trans", "1", UBSE_MEM_IMPORT_DESTROYING, 601,
                                            "ret-shm", &sentinel));
    EXPECT_FALSE(store.UpdateClosTransition(MemType::FD, true, "1", "missing", "2", UBSE_MEM_EXPORT_DESTROYING, 602,
                                            "ret-miss", &sentinel));
    EXPECT_FALSE(store.UpdateClosTransition(MemType::NUMA, false, "99", "numa_trans", "99", UBSE_MEM_IMPORT_DESTROYING,
                                            603, "ret-miss", &sentinel));
    EXPECT_EQ(777U, sentinel.requestId);
    EXPECT_EQ("keep", sentinel.requestNodeId);
}

TEST_F(TestGlobalLedgerSummaryStore, UpdateNodeClosSuccess_AtomicallyUpdatesAllSixTypesAndClearsRequestNodeId)
{
    using Store = UbseGlobalLedgerSummaryStore;
    using Ids = std::vector<uint16_t>;
    auto& store = Store::GetInstance();
    UbseGlobalNodeLedgerSummary staleReport{};
    staleReport.nodeId = "2";
    auto check = [&](const char* name, bool isImp, int numa, const Ids& ids, auto putFn, auto updFn, auto getFn,
                     UbseGlobalLedgerSummaryMap* staleMap = nullptr) {
        SCOPED_TRACE(name);
        auto item = Item(name, "2", isImp ? UBSE_MEM_IMPORT_RUNNING : UBSE_MEM_EXPORT_RUNNING);
        item.requestNodeId = "pending-req";
        (store.*putFn)(isImp ? "2" : "1", item);
        if (staleMap != nullptr) {
            (*staleMap)[GenerateFdSummaryKey(name, "2")] = item;
        }
        EXPECT_TRUE(updFn(name, numa, ids));
        UbseGlobalLedgerSummaryItem out{};
        ASSERT_EQ(UBSE_OK, (store.*getFn)(name, "2", out));
        EXPECT_EQ(isImp ? UBSE_MEM_IMPORT_SUCCESS : UBSE_MEM_EXPORT_SUCCESS, out.state);
        if (numa >= 0) {
            EXPECT_EQ(numa, out.importNumaId);
        }
        EXPECT_EQ(ids, out.memids);
        EXPECT_TRUE(out.requestNodeId.empty());
        EXPECT_FALSE(updFn("absent", 1, {1}));
    };

    check(
        "fd_succ", false, -1, {10, 11}, &Store::PutNodeFdExportItem,
        [&](const char* n, int, const Ids& ids) { return store.UpdateNodeFdExportSuccess("1", n, "2", ids); },
        &Store::GetFdExportItem);
    check(
        "fd_succ", true, -1, {12, 13}, &Store::PutNodeFdImportItem,
        [&](const char* n, int, const Ids& ids) { return store.UpdateNodeFdImportSuccess("2", n, "2", ids); },
        &Store::GetFdImportItem, &staleReport.fdSummary.importItems);
    check(
        "numa_succ", false, -1, {20}, &Store::PutNodeNumaExportItem,
        [&](const char* n, int, const Ids& ids) { return store.UpdateNodeNumaExportSuccess("1", n, "2", ids); },
        &Store::GetNumaExportItem);
    check(
        "numa_succ", true, 7, {22, 23}, &Store::PutNodeNumaImportItem,
        [&](const char* n, int numa, const Ids& ids) {
            return store.UpdateNodeNumaImportSuccess("2", n, "2", numa, ids);
        },
        &Store::GetNumaImportItem, &staleReport.numaSummary.importItems);
    check(
        "addr_succ", false, -1, {30}, &Store::PutNodeAddrExportItem,
        [&](const char* n, int, const Ids& ids) { return store.UpdateNodeAddrExportSuccess("1", n, "2", ids); },
        &Store::GetAddrExportItem);
    check(
        "addr_succ", true, 9, {32, 33}, &Store::PutNodeAddrImportItem,
        [&](const char* n, int numa, const Ids& ids) {
            return store.UpdateNodeAddrImportSuccess("2", n, "2", numa, ids);
        },
        &Store::GetAddrImportItem, &staleReport.addrSummary.importItems);

    // Negative importNumaId in UpdateClosSuccess preserves existing valid importNumaId.
    UbseGlobalLedgerSummaryItem out{};
    EXPECT_TRUE(store.UpdateNodeNumaImportSuccess("2", "numa_succ", "2", -1, {24}));
    ASSERT_EQ(UBSE_OK, store.GetNumaImportItem("numa_succ", "2", out));
    EXPECT_EQ(7, out.importNumaId);
    EXPECT_TRUE(store.UpdateNodeAddrImportSuccess("2", "addr_succ", "2", -1, {34}));
    ASSERT_EQ(UBSE_OK, store.GetAddrImportItem("addr_succ", "2", out));
    EXPECT_EQ(9, out.importNumaId);
    EXPECT_EQ((Ids{34}), out.memids);

    // Live authority protects updated entry against stale report.
    EXPECT_EQ(UBSE_OK, store.PutNodeSummary(staleReport));
    ASSERT_EQ(UBSE_OK, store.GetAddrImportItem("addr_succ", "2", out));
    EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, out.state);
    EXPECT_EQ(9, out.importNumaId);
}

TEST_F(TestGlobalLedgerSummaryStore, PutNodeSummary_PreservesGlobalFdMutations)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto exportItem = CreateTestItem("fd_export", UBSE_MEM_EXPORT_RUNNING);
    auto importItem = CreateTestItem("fd_import", UBSE_MEM_IMPORT_RUNNING);
    exportItem.importNodeId = "10";
    importItem.importNodeId = "10";
    store.PutNodeFdExportItem("10", exportItem);
    store.PutNodeFdImportItem("10", importItem);

    UbseGlobalNodeLedgerSummary staleReport;
    staleReport.nodeId = "10";
    staleReport.fdSummary.exportItems[GenerateFdSummaryKey(exportItem.name, "10")] =
        CreateTestItem(exportItem.name, UBSE_MEM_EXPORT_SUCCESS);
    EXPECT_EQ(UBSE_OK, store.PutNodeSummary(staleReport));

    UbseGlobalLedgerSummaryItem actual;
    EXPECT_EQ(UBSE_OK, store.GetFdExportItem(exportItem.name, "10", actual));
    EXPECT_EQ(UBSE_MEM_EXPORT_RUNNING, actual.state);
    EXPECT_EQ(UBSE_OK, store.GetFdImportItem(importItem.name, "10", actual));
    EXPECT_EQ(UBSE_MEM_IMPORT_RUNNING, actual.state);
}

TEST_F(TestGlobalLedgerSummaryStore, PutNodeSummary_RebuildsFdUntilGlobalUpdate)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto exportItem = CreateTestItem("fd_removed", UBSE_MEM_EXPORT_SUCCESS);
    exportItem.importNodeId = "10";
    store.PutNodeFdExportItem("10", exportItem);
    store.RemoveNodeFdExportItem("10", exportItem.name, "10");

    UbseGlobalNodeLedgerSummary staleReport;
    staleReport.nodeId = "10";
    staleReport.fdSummary.exportItems[GenerateFdSummaryKey(exportItem.name, "10")] = exportItem;
    EXPECT_EQ(UBSE_OK, store.PutNodeSummary(staleReport));

    UbseGlobalLedgerSummaryItem actual;
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetFdExportItem(exportItem.name, "10", actual));
    store.Clear();
    EXPECT_EQ(UBSE_OK, store.PutNodeSummary(staleReport));
    EXPECT_EQ(UBSE_OK, store.GetFdExportItem(exportItem.name, "10", actual));
}

TEST_F(TestGlobalLedgerSummaryStore, PutNodeSummary_ReleasesConvergedFdAuthority)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = CreateTestItem("fd_converged", UBSE_MEM_EXPORT_RUNNING);
    item.importNodeId = "10";
    store.PutNodeFdExportItem("20", item);

    UbseGlobalNodeLedgerSummary report{};
    report.nodeId = "20";
    const auto key = GenerateFdSummaryKey(item.name, item.importNodeId);
    report.fdSummary.exportItems[key] = CreateTestItem(item.name, UBSE_MEM_EXPORT_SUCCESS);
    EXPECT_EQ(UBSE_OK, store.PutNodeSummary(report));
    UbseGlobalLedgerSummaryItem actual{};
    EXPECT_EQ(UBSE_OK, store.GetFdExportItem(item.name, item.importNodeId, actual));
    EXPECT_EQ(UBSE_MEM_EXPORT_RUNNING, actual.state);

    report.fdSummary.exportItems[key] = item;
    EXPECT_EQ(UBSE_OK, store.PutNodeSummary(report));
    report.fdSummary.exportItems[key].state = UBSE_MEM_EXPORT_SUCCESS;
    EXPECT_EQ(UBSE_OK, store.PutNodeSummary(report));
    EXPECT_EQ(UBSE_OK, store.GetFdExportItem(item.name, item.importNodeId, actual));
    EXPECT_EQ(UBSE_MEM_EXPORT_SUCCESS, actual.state);
}

TEST_F(TestGlobalLedgerSummaryStore, PutNodeSummary_DoesNotConvergeDifferentFdRequestId)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = CreateTestItem("fd_new_request", UBSE_MEM_EXPORT_RUNNING);
    item.importNodeId = "10";
    item.requestId = 102;
    store.PutNodeFdExportItem("20", item);

    UbseGlobalNodeLedgerSummary report{};
    report.nodeId = "20";
    const auto key = GenerateFdSummaryKey(item.name, item.importNodeId);
    auto staleItem = item;
    staleItem.requestId = 101;
    report.fdSummary.exportItems[key] = staleItem;
    EXPECT_EQ(UBSE_OK, store.PutNodeSummary(report));
    EXPECT_EQ(UBSE_OK, store.PutNodeSummary(report));

    UbseGlobalLedgerSummaryItem actual{};
    ASSERT_EQ(UBSE_OK, store.GetFdExportItem(item.name, item.importNodeId, actual));
    EXPECT_EQ(102, actual.requestId);
    EXPECT_EQ(UBSE_MEM_EXPORT_RUNNING, actual.state);
}

TEST_F(TestGlobalLedgerSummaryStore, PutNodeSummaryKeepsNewNumaRequestOverOldReport)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = CreateTestItem("numa_new_request", UBSE_MEM_EXPORT_RUNNING);
    item.importNodeId = "10";
    item.requestId = 202;
    store.PutNodeNumaExportItem("20", item);

    UbseGlobalNodeLedgerSummary report{};
    report.nodeId = "20";
    auto stale = item;
    stale.requestId = 101;
    report.numaSummary.exportItems[GenerateNumaSummaryKey(item.name, item.importNodeId)] = stale;
    EXPECT_EQ(UBSE_OK, store.PutNodeSummary(report));
    UbseGlobalLedgerSummaryItem actual{};
    ASSERT_EQ(UBSE_OK, store.GetNumaExportItem(item.name, item.importNodeId, actual));
    EXPECT_EQ(202U, actual.requestId);
}

TEST_F(TestGlobalLedgerSummaryStore, PutNodeSummaryKeepsNewAddrRequestOverOldReport)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = CreateTestItem("addr_new_request", UBSE_MEM_EXPORT_RUNNING);
    item.importNodeId = "10";
    item.requestId = 202;
    store.PutNodeAddrExportItem("20", item);

    UbseGlobalNodeLedgerSummary report{};
    report.nodeId = "20";
    auto stale = item;
    stale.requestId = 101;
    report.addrSummary.exportItems[GenerateFdSummaryKey(item.name, item.importNodeId)] = stale;
    EXPECT_EQ(UBSE_OK, store.PutNodeSummary(report));
    UbseGlobalLedgerSummaryItem actual{};
    ASSERT_EQ(UBSE_OK, store.GetAddrExportItem(item.name, item.importNodeId, actual));
    EXPECT_EQ(202U, actual.requestId);
}

} // namespace ubse::mem::controller::ut
