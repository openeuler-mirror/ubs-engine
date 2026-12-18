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

#include "test_ubse_mem_global_ledger_report.h"

#include "ubse_error.h"
#include "ubse_mem_global_ledger_report.h"
#include "ubse_mem_global_ledger_summary.h"
#include "ubse_mem_global_ledger_summary_store.h"
#include "ubse_mem_share_store.h"
#include "api/ubse_mem_clos_borrow_flow.h"
#include "debt/ubse_mem_debt_ledger.h"
#include "ubse_mem_global_ledger_report.cpp"

namespace ubse::mem::controller::ut {
using namespace ubse::mem::controller;
using namespace ubse::mem::controller::debt;
using namespace ubse::adapter_plugins::mmi;

void TestGlobalLedgerReport::SetUp()
{
    Test::SetUp();
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    store.Clear();
}

void TestGlobalLedgerReport::TearDown()
{
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    store.Clear();
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestGlobalLedgerReport, ReportExportToGlobalMaster_NoCrash_OnEmptyExport)
{
    GlobalMasterStore store;
    UbseMemShareBorrowExportObj exportObj;
    exportObj.req.name = "report_test";
    exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    UbseMemDebtNumaInfo numaInfo{.nodeId = "1", .size = 4096};
    exportObj.algoResult.exportNumaInfos.push_back(numaInfo);
    EXPECT_NO_THROW(store.PutExport(exportObj));
    EXPECT_TRUE(UbseGlobalLedgerSummaryStore::GetInstance().ContainsBorrowName("report_test"));
}

TEST_F(TestGlobalLedgerReport, ReportImportToGlobalMaster_NoCrash)
{
    GlobalMasterStore store;
    UbseMemShareBorrowImportObj importObj;
    importObj.req.name = "import_report_test";
    importObj.importNodeId = "2";
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    EXPECT_NO_THROW(store.PutImport(importObj));
    EXPECT_TRUE(UbseGlobalLedgerSummaryStore::GetInstance().ContainsAttachName("2", "import_report_test"));
}

TEST_F(TestGlobalLedgerReport, GlobalSummaryStore_ExportThenImport_UsesCorrectData)
{
    GlobalMasterStore store;
    UbseMemShareBorrowExportObj exportObj;
    exportObj.req.name = "enrich_test";
    exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    UbseMemDebtNumaInfo numaInfo{.nodeId = "1", .size = 4096};
    exportObj.algoResult.exportNumaInfos.push_back(numaInfo);
    UbseMemObmmInfo obmm{.memId = 99};
    exportObj.status.exportObmmInfo.push_back(obmm);
    store.PutExport(exportObj);
    UbseGlobalLedgerSummaryStore::GetInstance().UpdateNodeExportItemMemIds("1", "enrich_test", {99}, {UB_MEM_HEALTHY});

    UbseMemShareBorrowImportObj importObj;
    importObj.req.name = "enrich_test";
    importObj.importNodeId = "3";
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj.algoResult.exportNumaInfos.push_back(numaInfo);
    store.PutImport(importObj);

    UbseMemShareBorrowImportObj out;
    auto ret = store.LoadImport("3", "enrich_test", out);
    EXPECT_EQ(UBSE_OK, ret);
    EXPECT_FALSE(out.algoResult.exportNumaInfos.empty());
    EXPECT_EQ("1", out.algoResult.exportNumaInfos[0].nodeId);
}

TEST_F(TestGlobalLedgerReport, FullLedgerSummary_ContainsBothExportAndImport)
{
    GlobalMasterStore store;
    for (int i = 1; i <= 2; ++i) {
        UbseMemShareBorrowExportObj eObj;
        eObj.req.name = "full_exp_" + std::to_string(i);
        eObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
        UbseMemDebtNumaInfo numaInfo{.nodeId = std::to_string(i), .size = 1024};
        eObj.algoResult.exportNumaInfos.push_back(numaInfo);
        store.PutExport(eObj);

        UbseMemShareBorrowImportObj iObj;
        iObj.req.name = "full_imp_" + std::to_string(i);
        iObj.importNodeId = std::to_string(i + 10);
        iObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
        store.PutImport(iObj);
    }

    for (int i = 1; i <= 2; ++i) {
        EXPECT_TRUE(UbseGlobalLedgerSummaryStore::GetInstance().ContainsBorrowName("full_exp_" + std::to_string(i)));
        EXPECT_TRUE(UbseGlobalLedgerSummaryStore::GetInstance().ContainsAttachName(std::to_string(i + 10),
                                                                                   "full_imp_" + std::to_string(i)));
    }
}

TEST_F(TestGlobalLedgerReport, RemoveExportFromSummary_ThenCheckGone)
{
    GlobalMasterStore store;
    UbseMemShareBorrowExportObj exportObj;
    exportObj.req.name = "remove_test";
    exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    UbseMemDebtNumaInfo numaInfo{.nodeId = "1", .size = 1024};
    exportObj.algoResult.exportNumaInfos.push_back(numaInfo);
    store.PutExport(exportObj);
    EXPECT_TRUE(UbseGlobalLedgerSummaryStore::GetInstance().ContainsBorrowName("remove_test"));

    store.RemoveExport(exportObj);
    EXPECT_FALSE(UbseGlobalLedgerSummaryStore::GetInstance().ContainsBorrowName("remove_test"));
}

TEST_F(TestGlobalLedgerReport, NumaReport_ReleasesMatchingImportAndExportAuthority)
{
    UbseMemNumaBorrowImportObj imp{};
    imp.req.name = "numa_sync";
    imp.req.importNodeId = "2";
    imp.req.requestId = 501;
    imp.req.usrInfo[0] = 42;
    imp.status.state = UBSE_MEM_IMPORT_SUCCESS;
    imp.status.importResults.push_back(UbseMemImportResult{.memId = 11, .numaId = 6});
    UbseMemNumaBorrowExportObj exp{};
    exp.req = imp.req;
    exp.status.state = UBSE_MEM_EXPORT_SUCCESS;
    exp.status.exportObmmInfo.resize(1);
    exp.status.exportObmmInfo.front().memId = 21;

    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    const auto key = GenerateNumaSummaryKey(imp.req.name, imp.req.importNodeId);
    UbseGlobalNodeLedgerSummary importer{}, exporter{};
    importer.nodeId = "2";
    exporter.nodeId = "1";
    auto& reportedImp = importer.numaSummary.importItems[key];
    auto& reportedExp = exporter.numaSummary.exportItems[key];
    reportedImp = BuildNumaSummaryItem(imp);
    reportedExp = BuildNumaSummaryItem(exp);
    auto localImp = reportedImp;
    auto localExp = reportedExp;
    localImp.usrInfo[0] = localExp.usrInfo[0] = 42;
    localImp.memids = {11};
    localExp.memids = {21};
    store.PutNodeNumaImportItem(importer.nodeId, localImp);
    store.PutNodeNumaExportItem(exporter.nodeId, localExp);
    ASSERT_EQ(UBSE_OK, store.PutNodeSummary(importer));
    ASSERT_EQ(UBSE_OK, store.PutNodeSummary(exporter));

    // 一致上报释放本地权威记录后，后续空表应能清除两端摘要。
    importer.numaSummary.importItems.clear();
    exporter.numaSummary.exportItems.clear();
    ASSERT_EQ(UBSE_OK, store.PutNodeSummary(importer));
    ASSERT_EQ(UBSE_OK, store.PutNodeSummary(exporter));
    UbseGlobalLedgerSummaryItem item{};
    EXPECT_NE(UBSE_OK, store.GetNumaImportItem(imp.req.name, importer.nodeId, item));
    EXPECT_NE(UBSE_OK, store.GetNumaExportItem(imp.req.name, importer.nodeId, item));
}

TEST_F(TestGlobalLedgerReport, BuildNumaAndAddrSummaryItems_PopulateMetadataMemIdsAndImportNumaId)
{
    auto prepareExport = [](auto& obj, const auto& req, std::initializer_list<UbseMemObmmInfo> infos) {
        obj.req = req;
        obj.status.state = UBSE_MEM_EXPORT_SUCCESS;
        obj.status.exportObmmInfo = infos;
    };
    auto expectAddrMetadata = [](const auto& item) {
        EXPECT_EQ(-1, item.importNumaId);
        EXPECT_EQ(9876U, item.exportPid);
        EXPECT_EQ(4, item.dstSocket);
        EXPECT_EQ(1U, item.exportAddrList.size());
    };
    UbseMemObmmInfo obmm1{};
    obmm1.memId = 21;
    UbseMemObmmInfo obmm2{};
    obmm2.memId = 22;

    UbseMemNumaBorrowImportObj numaImport{};
    numaImport.req.name = "numa_meta";
    numaImport.req.importNodeId = "2";
    numaImport.req.requestId = 501;
    for (uint32_t i = 0; i < UBSE_MAX_USR_INFO_LEN; ++i) {
        numaImport.req.usrInfo[i] = static_cast<uint8_t>(i + 10);
    }
    numaImport.status.state = UBSE_MEM_IMPORT_SUCCESS;
    numaImport.status.importResults.push_back(UbseMemImportResult{.memId = 11, .numaId = 6});
    numaImport.status.importResults.push_back(UbseMemImportResult{.memId = 12, .numaId = 6});
    const auto numaImpItem = BuildNumaSummaryItem(numaImport);
    EXPECT_EQ(0, std::memcmp(numaImport.req.usrInfo, numaImpItem.usrInfo, UBSE_MAX_USR_INFO_LEN));
    EXPECT_EQ((std::vector<uint16_t>{11, 12}), numaImpItem.memids);
    EXPECT_EQ(6, numaImpItem.importNumaId);

    UbseMemNumaBorrowExportObj numaExport{};
    prepareExport(numaExport, numaImport.req, {obmm1, obmm2});
    const auto numaExpItem = BuildNumaSummaryItem(numaExport);
    EXPECT_EQ(0, std::memcmp(numaExport.req.usrInfo, numaExpItem.usrInfo, UBSE_MAX_USR_INFO_LEN));
    EXPECT_EQ((std::vector<uint16_t>{21, 22}), numaExpItem.memids);

    // GlobalMasterBuildBorrowSummary(UbseMemNumaBorrowReq) copies usrInfo and requestNodeId.
    numaImport.req.requestNodeId = "req-numa";
    UbseMemAlgoResult algo{};
    algo.blockSize = 128;
    const auto builtNuma = GlobalMasterBuildBorrowSummary(numaImport.req, algo, UBSE_MEM_EXPORT_RUNNING);
    EXPECT_EQ("req-numa", builtNuma.requestNodeId);
    EXPECT_EQ(0, std::memcmp(numaImport.req.usrInfo, builtNuma.usrInfo, UBSE_MAX_USR_INFO_LEN));

    // BuildAddrSummaryItem (import & export) populates metadata; importResult sets importNumaId.
    UbseMemAddrBorrowImportObj addrImport{};
    addrImport.req.name = "addr_meta";
    addrImport.req.importNodeId = "2";
    addrImport.req.requestNodeId = "req-addr";
    addrImport.req.srcNuma = 3;
    addrImport.req.exportPid = 9876;
    addrImport.req.dstSocket = 4;
    addrImport.req.exportAddrList = {{0x10000ULL, 0x2000ULL}};
    addrImport.status.state = UBSE_MEM_IMPORT_SUCCESS;
    addrImport.status.importResults.push_back(UbseMemImportResult{.memId = 31, .numaId = 9});
    const auto addrImpItem = BuildAddrSummaryItem(addrImport);
    EXPECT_EQ(9, addrImpItem.importNumaId);
    EXPECT_EQ(9876U, addrImpItem.exportPid);
    EXPECT_EQ(4, addrImpItem.dstSocket);
    ASSERT_EQ(1U, addrImpItem.exportAddrList.size());
    EXPECT_EQ(0x10000ULL, addrImpItem.exportAddrList[0].addr);
    EXPECT_EQ((std::vector<uint16_t>{31}), addrImpItem.memids);

    addrImport.status.importResults.clear();
    EXPECT_EQ(-1, BuildAddrSummaryItem(addrImport).importNumaId);

    UbseMemAddrBorrowExportObj addrExport{};
    prepareExport(addrExport, addrImport.req, {obmm1});
    const auto addrExpItem = BuildAddrSummaryItem(addrExport);
    expectAddrMetadata(addrExpItem);
    EXPECT_EQ((std::vector<uint16_t>{21}), addrExpItem.memids);

    const auto builtAddr = GlobalMasterBuildBorrowSummary(addrImport.req, algo, UBSE_MEM_EXPORT_RUNNING);
    EXPECT_EQ("req-addr", builtAddr.requestNodeId);
    EXPECT_EQ(UBSE_MEM_EXPORT_RUNNING, builtAddr.state);
    expectAddrMetadata(builtAddr);
}

} // namespace ubse::mem::controller::ut
