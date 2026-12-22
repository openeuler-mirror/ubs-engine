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

#include "test_ubse_mem_debt_info_query_addr.h"
#include <memory>
#include "ubse_common_def.h"
#include "ubse_election.h"
#include "ubse_error.h"
#include "ubse_mem_controller_msg.h"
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

namespace ubse::mem_controller::ut {
using namespace ubse::mem::controller::debt;
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::common::def;
using namespace ubse::election;
using namespace ubse::mem::def;
using namespace ubse::mem::controller;
using namespace ubse::nodeController;

void TestUbseMemDebtInfoQueryAddr::SetUp()
{
    Test::SetUp();
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    UbseGlobalLedgerSummaryStore::GetInstance().Clear();
}

void TestUbseMemDebtInfoQueryAddr::TearDown()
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

static void MockUbseNodeGetByNodeId(const std::string&, def::UbseNode& node)
{
    node.slotId = 10;
    node.hostName = "testHost";
    node.socketId[0] = 2;
    node.socketId[1] = 3;
}

static std::shared_ptr<UbseMemAddrBorrowImportObj> MakeAddrImportObj(const std::string& name,
                                                                     const std::string& exportNodeId)
{
    auto obj = std::make_shared<UbseMemAddrBorrowImportObj>();
    obj->req.name = name;
    obj->req.exportNodeId = exportNodeId;
    obj->req.dstSocket = 5;
    obj->req.exportPid = 12345;
    obj->status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemImportResult ir;
    ir.numaId = 7;
    obj->status.importResults.push_back(ir);
    UbseMemDebtNumaInfo numaInfo;
    numaInfo.size = 4096;
    obj->algoResult.exportNumaInfos.push_back(numaInfo);
    UbseMemAddrInfo addrInfo;
    addrInfo.addr = 0x1000;
    addrInfo.size = 0x2000;
    obj->req.exportAddrList.push_back(addrInfo);
    return obj;
}

// ==================== UbseMemAddrGet ====================

TEST_F(TestUbseMemDebtInfoQueryAddr, AddrGet_NotMaster)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoNotMaster));
    UbseMemDebtQueryRequest req;
    UbseMemAddrDesc desc{};
    EXPECT_EQ(UbseMemAddrGet(req, desc), UBSE_ERR_INTERNAL);
}

TEST_F(TestUbseMemDebtInfoQueryAddr, AddrGet_ImportObjNotFound)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoMaster));
    UbseMemDebtQueryRequest req;
    req.name = "nonexistent";
    req.importNodeId = "importNode";
    UbseMemAddrDesc desc{};
    EXPECT_EQ(UbseMemAddrGet(req, desc), UBSE_ERR_NOT_EXIST);
}

TEST_F(TestUbseMemDebtInfoQueryAddr, AddrGet_ImportResultsEmpty)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoMaster));

    auto obj = std::make_shared<UbseMemAddrBorrowImportObj>();
    obj->req.name = "test";
    obj->status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemDebtNumaInfo numaInfo;
    numaInfo.size = 4096;
    obj->algoResult.exportNumaInfos.push_back(numaInfo);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource("importNode", "test", obj);

    UbseMemDebtQueryRequest req;
    req.name = "test";
    req.importNodeId = "importNode";
    UbseMemAddrDesc desc{};
    EXPECT_EQ(UbseMemAddrGet(req, desc), UBSE_ERROR);
}

TEST_F(TestUbseMemDebtInfoQueryAddr, AddrGet_Success)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoMaster));
    MOCKER_CPP(UbseNodeGetByNodeId).stubs().will(invoke(MockUbseNodeGetByNodeId));

    auto importObj = MakeAddrImportObj("test", "42");
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource("importNode", "test",
                                                                                          importObj);

    UbseMemDebtQueryRequest req;
    req.name = "test";
    req.importNodeId = "importNode";
    UbseMemAddrDesc desc{};
    EXPECT_EQ(UbseMemAddrGet(req, desc), UBSE_OK);
    EXPECT_EQ(desc.name, "test");
    EXPECT_EQ(desc.numaId, 7);
    EXPECT_EQ(desc.importNode.slotId, 10);
    EXPECT_EQ(desc.importNode.hostName, "testHost");
    ASSERT_EQ(desc.importNode.socketIdList.size(), 2);
    EXPECT_EQ(desc.importNode.socketIdList[0], 2);
    EXPECT_EQ(desc.importNode.socketIdList[1], 3);
    EXPECT_EQ(desc.lender.pid, 12345);
    EXPECT_EQ(desc.lender.slotId, 42);
    EXPECT_EQ(desc.lender.socketId, 5);
    ASSERT_EQ(desc.lender.vaLists.size(), 1);
    EXPECT_EQ(desc.lender.vaLists[0].addr, 0x1000);
    EXPECT_EQ(desc.lender.vaLists[0].size, 0x2000);
    EXPECT_EQ(desc.size, 4096);
}

// ==================== GetAddrStageByObj ====================

TEST_F(TestUbseMemDebtInfoQueryAddr, AddrStage_NotExist)
{
    UbseMemResult result = GetAddrStageByObj("nonexistent", "node1");
    EXPECT_EQ(result.stage, UbseMemStage::UBSE_NOT_EXIST);
}

TEST_F(TestUbseMemDebtInfoQueryAddr, AddrStage_OnlyExportExist)
{
    auto exportObj = std::make_shared<UbseMemAddrBorrowExportObj>();
    exportObj->req.name = "test";
    exportObj->req.importNodeId = "importNode";
    exportObj->status.state = UBSE_MEM_EXPORT_SUCCESS;
    UbseMemAddrInfo addrInfo;
    addrInfo.size = 8192;
    exportObj->req.exportAddrList.push_back(addrInfo);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().PutResource(
        "exportNode", GenerateExportObjKey("test", "importNode"), exportObj);

    UbseMemResult result = GetAddrStageByObj("test", "importNode");
    EXPECT_EQ(result.stage, UbseMemStage::UBSE_ERR_WAIT_UNEXPORT);
    EXPECT_EQ(result.realSize, 8192);
}

TEST_F(TestUbseMemDebtInfoQueryAddr, AddrStage_ImportCreating)
{
    auto importObj = std::make_shared<UbseMemAddrBorrowImportObj>();
    importObj->req.name = "test";
    importObj->status.state = UBSE_MEM_IMPORT_RUNNING;
    UbseMemAddrInfo addrInfo;
    addrInfo.size = 4096;
    importObj->req.exportAddrList.push_back(addrInfo);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource("importNode", "test",
                                                                                          importObj);

    auto exportObj = std::make_shared<UbseMemAddrBorrowExportObj>();
    exportObj->req.name = "test";
    exportObj->req.importNodeId = "importNode";
    exportObj->status.state = UBSE_MEM_EXPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().PutResource(
        "exportNode", GenerateExportObjKey("test", "importNode"), exportObj);

    UbseMemResult result = GetAddrStageByObj("test", "importNode");
    EXPECT_EQ(result.stage, UbseMemStage::UBSE_CREATING);
    EXPECT_EQ(result.realSize, 4096);
}

TEST_F(TestUbseMemDebtInfoQueryAddr, AddrStage_ImportDeleting)
{
    auto importObj = std::make_shared<UbseMemAddrBorrowImportObj>();
    importObj->req.name = "test";
    importObj->status.state = UBSE_MEM_IMPORT_DESTROYING;
    UbseMemAddrInfo addrInfo;
    addrInfo.size = 4096;
    importObj->req.exportAddrList.push_back(addrInfo);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource("importNode", "test",
                                                                                          importObj);

    auto exportObj = std::make_shared<UbseMemAddrBorrowExportObj>();
    exportObj->req.name = "test";
    exportObj->req.importNodeId = "importNode";
    exportObj->status.state = UBSE_MEM_EXPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().PutResource(
        "exportNode", GenerateExportObjKey("test", "importNode"), exportObj);

    UbseMemResult result = GetAddrStageByObj("test", "importNode");
    EXPECT_EQ(result.stage, UbseMemStage::UBSE_DELETING);
    EXPECT_EQ(result.realSize, 4096);
}

TEST_F(TestUbseMemDebtInfoQueryAddr, AddrStage_ImportSuccess)
{
    auto importObj = std::make_shared<UbseMemAddrBorrowImportObj>();
    importObj->req.name = "test";
    importObj->status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemAddrInfo addrInfo;
    addrInfo.size = 4096;
    importObj->req.exportAddrList.push_back(addrInfo);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource("importNode", "test",
                                                                                          importObj);

    auto exportObj = std::make_shared<UbseMemAddrBorrowExportObj>();
    exportObj->req.name = "test";
    exportObj->req.importNodeId = "importNode";
    exportObj->status.state = UBSE_MEM_EXPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().PutResource(
        "exportNode", GenerateExportObjKey("test", "importNode"), exportObj);

    UbseMemResult result = GetAddrStageByObj("test", "importNode");
    EXPECT_EQ(result.stage, UbseMemStage::UBSE_EXIST);
}

// ==================== UbseAddrExportObjGet ====================

TEST_F(TestUbseMemDebtInfoQueryAddr, AddrExportObjGet_NotInDebt)
{
    UbseMemAddrBorrowExportObj result = UbseAddrExportObjGet("exportNode", "nonexistent", "importNode", false);
    EXPECT_TRUE(result.req.name.empty());
}

TEST_F(TestUbseMemDebtInfoQueryAddr, AddrExportObjGet_Success)
{
    auto exportObj = std::make_shared<UbseMemAddrBorrowExportObj>();
    exportObj->req.name = "test";
    exportObj->req.importNodeId = "importNode";
    exportObj->status.state = UBSE_MEM_EXPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().PutResource(
        "exportNode", GenerateExportObjKey("test", "importNode"), exportObj);

    UbseMemAddrBorrowExportObj result = UbseAddrExportObjGet("exportNode", "test", "importNode", false);
    EXPECT_EQ(result.req.name, "test");
    EXPECT_EQ(result.req.importNodeId, "importNode");
}

// ==================== UbseAddrImportObjGet ====================

TEST_F(TestUbseMemDebtInfoQueryAddr, AddrImportObjGet_NotInDebt)
{
    UbseMemAddrBorrowImportObj result = UbseAddrImportObjGet("importNode", "nonexistent", false);
    EXPECT_TRUE(result.req.name.empty());
}

TEST_F(TestUbseMemDebtInfoQueryAddr, AddrImportObjGet_Success)
{
    auto importObj = std::make_shared<UbseMemAddrBorrowImportObj>();
    importObj->req.name = "test";
    importObj->status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource("importNode", "test",
                                                                                          importObj);

    UbseMemAddrBorrowImportObj result = UbseAddrImportObjGet("importNode", "test", false);
    EXPECT_EQ(result.req.name, "test");
}

// ==================== Hierarchical CLOS UbseMemAddrGet ====================

namespace {
void StubHierarchicalAddrQueryEnv(bool local = true, bool master = true)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(invoke(MockGetCurrentNodeInfoMaster));
    if (local) {
        MOCKER_CPP(UbseNodeGetByNodeId).stubs().will(invoke(MockUbseNodeGetByNodeId));
    }
    if (master) {
        MOCKER_CPP(UbseNodeGetByNodeIdInMaster).stubs().will(invoke(MockUbseNodeGetByNodeId));
    }
    MOCKER(&adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(true));
    MOCKER(&UbseNodeController::IsHierarchical).stubs().will(returnValue(true));
}
} // namespace

TEST_F(TestUbseMemDebtInfoQueryAddr, AddrGet_HierarchicalClosSummaryHitPopulatesAllFields)
{
    StubHierarchicalAddrQueryEnv(false);

    UbseGlobalLedgerSummaryItem summary{};
    summary.name = "clos_addr";
    summary.importNodeId = "importNode";
    summary.state = UBSE_MEM_IMPORT_SUCCESS;
    summary.importNumaId = 8;
    summary.exportPid = 54321;
    summary.dstSocket = 6;
    summary.exportAddrList = {{0x2000ULL, 0x1000ULL}, {0x4000ULL, 0x3000ULL}};
    summary.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "42", .size = 4096});
    summary.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "42", .size = 8192});
    UbseGlobalLedgerSummaryStore::GetInstance().PutNodeAddrImportItem("importNode", summary);

    UbseMemDebtQueryRequest req{};
    req.name = "clos_addr";
    req.importNodeId = "importNode";
    UbseMemAddrDesc desc{};
    EXPECT_EQ(UBSE_OK, UbseMemAddrGet(req, desc));
    EXPECT_EQ("clos_addr", desc.name);
    EXPECT_EQ(8, desc.numaId);
    EXPECT_EQ(10U, desc.importNode.slotId);
    EXPECT_EQ("testHost", desc.importNode.hostName);
    EXPECT_EQ(42U, desc.lender.slotId);
    EXPECT_EQ(54321U, desc.lender.pid);
    EXPECT_EQ(6, desc.lender.socketId);
    ASSERT_EQ(2U, desc.lender.vaLists.size());
    EXPECT_EQ(0x2000ULL, desc.lender.vaLists[0].addr);
    EXPECT_EQ(0x1000ULL, desc.lender.vaLists[0].size);
    EXPECT_EQ(0x4000ULL, desc.lender.vaLists[1].addr);
    EXPECT_EQ(0x3000ULL, desc.lender.vaLists[1].size);
    EXPECT_EQ(12288U, desc.size);
}

TEST_F(TestUbseMemDebtInfoQueryAddr, AddrGet_HierarchicalClosEmptyAddrListFallsBackToQueryAddrImport)
{
    UbseGlobalLedgerSummaryItem summary{};
    summary.name = "clos_addr_fallback";
    summary.importNodeId = "importNode";
    summary.state = UBSE_MEM_IMPORT_SUCCESS;
    summary.importNumaId = 5;
    summary.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "42", .size = 4096});
    UbseGlobalLedgerSummaryStore::GetInstance().PutNodeAddrImportItem("importNode", summary);

    UbseMemDebtQueryRequest req{};
    req.name = "clos_addr_fallback";
    req.importNodeId = "importNode";
    UbseMemAddrDesc desc{};

    StubHierarchicalAddrQueryEnv(false);
    auto fullObj = *MakeAddrImportObj("clos_addr_fallback", "42");
    MOCKER(QueryAddrImport).expects(once()).with(any(), outBound(fullObj), eq(true)).will(returnValue(UBSE_OK));
    EXPECT_EQ(UBSE_OK, UbseMemAddrGet(req, desc));
    EXPECT_EQ("clos_addr_fallback", desc.name);
    EXPECT_EQ(7, desc.numaId);
    EXPECT_EQ(42U, desc.lender.slotId);
    EXPECT_EQ(12345U, desc.lender.pid);
    ASSERT_EQ(1U, desc.lender.vaLists.size());
    EXPECT_EQ(0x1000ULL, desc.lender.vaLists[0].addr);

    // Fallback RPC failure, empty importResults, empty fullImportObj, and DESTROYED reply handling.
    auto expectFallbackErr = [&](UbseResult rpcRet, UbseMemAddrBorrowImportObj reply, UbseResult expected) {
        GlobalMockObject::verify();
        StubHierarchicalAddrQueryEnv(false, false);
        MOCKER(QueryAddrImport).expects(once()).with(any(), outBound(reply), eq(true)).will(returnValue(rpcRet));
        EXPECT_EQ(expected, UbseMemAddrGet(req, desc));
    };
    expectFallbackErr(UBSE_ERR_DAEMON_UNREACHABLE, fullObj, UBSE_ERR_DAEMON_UNREACHABLE);
    auto emptyResObj = fullObj;
    emptyResObj.status.importResults.clear();
    expectFallbackErr(UBSE_OK, emptyResObj, UBSE_ERROR);
    expectFallbackErr(UBSE_OK, UbseMemAddrBorrowImportObj{}, UBSE_ERR_NOT_EXIST);
    auto destroyedObj = fullObj;
    destroyedObj.status.state = UBSE_MEM_IMPORT_DESTROYED;
    expectFallbackErr(UBSE_OK, destroyedObj, UBSE_ERR_NOT_EXIST);
}

TEST_F(TestUbseMemDebtInfoQueryAddr, AddrGet_HierarchicalClosRejectsInvalidNumaIdBadSlotAndMiss)
{
    StubHierarchicalAddrQueryEnv(false, false);
    MOCKER(QueryAddrImport).expects(never());

    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    UbseMemDebtQueryRequest req{};
    req.importNodeId = "importNode";
    UbseMemAddrDesc desc{};

    // Miss and stale local ledger entry (ignored in hierarchical CLOS) -> UBSE_ERR_NOT_EXIST.
    req.name = "missing_addr";
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, UbseMemAddrGet(req, desc));
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource(
        "importNode", "stale_local_addr", MakeAddrImportObj("stale_local_addr", "42"));
    req.name = "stale_local_addr";
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, UbseMemAddrGet(req, desc));

    // Invalid importNumaId < 0 -> UBSE_ERROR.
    UbseGlobalLedgerSummaryItem negNuma{};
    negNuma.name = "neg_numa_addr";
    negNuma.importNodeId = "importNode";
    negNuma.state = UBSE_MEM_IMPORT_SUCCESS;
    negNuma.importNumaId = -1;
    negNuma.exportAddrList = {{0x1000ULL, 0x1000ULL}};
    negNuma.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "42", .size = 4096});
    store.PutNodeAddrImportItem("importNode", negNuma);
    req.name = "neg_numa_addr";
    EXPECT_EQ(UBSE_ERROR, UbseMemAddrGet(req, desc));

    // Non-numeric exportNodeId -> UBSE_ERROR via ConvertStrToUint32 (no throw).
    UbseGlobalLedgerSummaryItem badSlot = negNuma;
    badSlot.name = "bad_slot_addr";
    badSlot.importNumaId = 3;
    badSlot.exportNumaInfos[0].nodeId = "invalid_node";
    store.PutNodeAddrImportItem("importNode", badSlot);
    req.name = "bad_slot_addr";
    EXPECT_EQ(UBSE_ERROR, UbseMemAddrGet(req, desc));

    // DESTROYED -> UBSE_ERR_NOT_EXIST.
    UbseGlobalLedgerSummaryItem destroyed = negNuma;
    destroyed.name = "destroyed_addr";
    destroyed.importNumaId = 3;
    destroyed.state = UBSE_MEM_IMPORT_DESTROYED;
    store.PutNodeAddrImportItem("importNode", destroyed);
    req.name = "destroyed_addr";
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, UbseMemAddrGet(req, desc));

    // Creating states (EXPORT_RUNNING, IMPORT_RUNNING, EXPORT_SUCCESS) return UBSE_ERROR without QueryAddrImport.
    for (UbseMemState state : {UBSE_MEM_EXPORT_RUNNING, UBSE_MEM_IMPORT_RUNNING, UBSE_MEM_EXPORT_SUCCESS}) {
        UbseGlobalLedgerSummaryItem creating = negNuma;
        creating.name = "creating_addr";
        creating.importNumaId = 3;
        creating.state = state;
        creating.exportAddrList.clear();
        store.PutNodeAddrImportItem("importNode", creating);
        req.name = "creating_addr";
        EXPECT_EQ(UBSE_ERROR, UbseMemAddrGet(req, desc));
    }
}

} // namespace ubse::mem_controller::ut
