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
#include "test_ubse_mem_controller_numa_api.h"

#include "ubse_com_module.h"
#include "ubse_election.h"
#include "ubse_mem_debt_info_query.h"
#include "ubse_mem_debt_ledger.h"
#include "ubse_mmi_interface_impl.h"
#include "adapter_plugins/mti/ubse_mti_eid_interface.h"
#include "message/ubse_mem_simpo_types.h"
#include "src/controllers/mem/mem_decoder_utils/ubse_mem_decoder_utils.h"
#include "ubse_mem_controller_numa_api.cpp"

namespace ubse::mem_controller::numa::ut {
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::mem::controller::message;
using namespace ubse::mem::controller;

namespace {
struct CapturedClosImportCall {
    int calls{0};
    std::string exportNodeId{};
    std::string importNodeId{};
    uint32_t specifiedPortId{0};
    uint32_t attachSocketIdToSet{0};
    bool setAttachSocketId{false};
};

CapturedClosImportCall g_capturedClosImportCall{};

uint32_t CaptureGetCnaInfoWhenImportClos(const std::string& exportNodeId, const std::string& importNodeId,
                                         UbseMemBorrowImportBaseObj& importObj, uint32_t specifiedPortId)
{
    ++g_capturedClosImportCall.calls;
    g_capturedClosImportCall.exportNodeId = exportNodeId;
    g_capturedClosImportCall.importNodeId = importNodeId;
    g_capturedClosImportCall.specifiedPortId = specifiedPortId;
    if (g_capturedClosImportCall.setAttachSocketId) {
        importObj.algoResult.attachSocketId = g_capturedClosImportCall.attachSocketIdToSet;
    }
    return UBSE_OK;
}
} // namespace

void TestUbseMemControllerNumaApi::SetUp()
{
    Test::SetUp();
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    UbseGlobalLedgerSummaryStore::GetInstance().Clear();
    g_capturedClosImportCall = {};
}
void TestUbseMemControllerNumaApi::TearDown()
{
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    UbseGlobalLedgerSummaryStore::GetInstance().Clear();
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestUbseMemControllerNumaApi, GetPortIdSuccess)
{
    UbseCpuInfo cpuInfo;
    UbsePortInfo portInfo;
    portInfo.portId = "1";
    portInfo.portStatus = PortStatus::UP;
    UbseMemDebtNumaInfo numaInfo;
    portInfo.remoteSlotId = "1";
    cpuInfo.portInfos["1"] = portInfo;
    auto ret = ubse::mem::controller::GetPortId(cpuInfo, numaInfo, "1");
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerNumaApi, GetPortIdFail)
{
    UbseCpuInfo cpuInfo;
    UbsePortInfo portInfo;
    portInfo.portStatus = PortStatus::DOWN;
    UbseMemDebtNumaInfo numaInfo;
    portInfo.remoteSlotId = "1";
    cpuInfo.portInfos["1"] = portInfo;
    auto ret = ubse::mem::controller::GetPortId(cpuInfo, numaInfo, "1");
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseMemControllerNumaApi, FillChipIdAndPortIdForExport)
{
    ubse::nodeController::UbseNodeInfo nodeInfo;
    UbseCpuLocation cpuLocation{"1", 1};
    UbseCpuInfo cpuInfo;
    UbseMemDebtNumaInfo numaInfo;
    int socketId = 36;
    cpuInfo.socketId = socketId;
    cpuInfo.chipId = "1";
    numaInfo.socketId = socketId;
    nodeInfo.cpuInfos[cpuLocation] = cpuInfo;
    MOCKER_CPP(ubse::mem::controller::FillChipIdAndPortIdByNodeId).stubs().will(returnValue(UBSE_OK));
    auto ret = ubse::mem::controller::FillChipIdAndPortIdByNodeId(nodeInfo, numaInfo, "1");
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerNumaApi, FillChipIdForImport)
{
    ubse::nodeController::UbseNodeInfo nodeInfo;
    UbseCpuLocation cpuLocation{"1", 1};
    UbseCpuInfo cpuInfo;
    UbseMemDebtNumaInfo numaInfo;
    int socketId = 36;
    cpuInfo.socketId = socketId;
    cpuInfo.chipId = "1";
    numaInfo.socketId = socketId;
    nodeInfo.cpuInfos[cpuLocation] = cpuInfo;
    auto ret = ubse::mem::controller::FillChipIdAndPortIdForImport(nodeInfo, numaInfo);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerNumaApi, ConstructNumaObjs)
{
    UbseMemNumaBorrowImportObj importObj;
    UbseMemDebtNumaInfo exportNumaInfo{"2", 36, 0};
    UbseMemDebtNumaInfo importNumaInfo{"1", 36, 0};
    ubse::nodeController::UbseNodeInfo nodeInfo;
    importObj.algoResult.exportNumaInfos.push_back(exportNumaInfo);
    importObj.algoResult.importNumaInfos.push_back(importNumaInfo);
    UbseMemNumaBorrowExportObj exportObj;
    UbseMemNumaBorrowReq req;
    req.linkInfo.lenderPort = 1;
    MOCKER_CPP(&UbseNodeController::GetNodeById).stubs().will(returnValue(nodeInfo));
    MOCKER_CPP(ubse::mem::controller::FillChipIdAndPortIdByNodeId).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(ubse::mem::controller::FillChipIdAndPortIdForImport).stubs().will(returnValue(UBSE_OK));
    auto ret = ubse::mem::controller::ConstructNumaObjs(importObj, exportObj, req);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerNumaApi, SendNumaExportObjRetriesToCurrentMaster)
{
    std::shared_ptr<ubse::com::UbseComModule> comModule = std::make_shared<ubse::com::UbseComModule>();
    UbseMemNumaBorrowExportObj exportObj;
    MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(comModule));
    const auto func = &ubse::com::UbseComModule::RpcSend<UbseMemNumaBorrowExportobjSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(func).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
    MOCKER_CPP(ubse::election::UbseGetMasterInfo).stubs().will(returnValue(UBSE_OK));
    auto ret = ReportObjResultToMaster(exportObj);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerNumaApi, LocalBorrowExportSendFailureRemovesBothObjects)
{
    UbseMemNumaBorrowImportObj importObj;
    importObj.req.name = "test";
    importObj.req.importNodeId = "1";
    importObj.req.requestNodeId = "1";
    UbseMemNumaBorrowExportObj exportObj;
    exportObj.req = importObj.req;
    UbseMemDebtNumaInfo numaInfo{"2", 36, 0};
    exportObj.algoResult.exportNumaInfos.push_back(numaInfo);
    const auto exportKey = GenerateExportObjKey("test", "1");
    auto ret = LocalMasterStartBorrowExport(
        importObj, exportObj, "2", exportKey, MemType::NUMA, 0, [](const auto&, const auto&) { return UBSE_ERROR; },
        [](uint32_t, const auto&) { return UBSE_ERROR; });
    EXPECT_EQ(ret, UBSE_ERROR);
    EXPECT_EQ(UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowImportObj>().GetResource("1", "test"),
              nullptr);
    EXPECT_EQ(UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowExportObj>().GetResource("2", exportKey),
              nullptr);
}

TEST_F(TestUbseMemControllerNumaApi, ValidSocketAndNumaIdParams)
{
    UbseMemNumaBorrowReq req;
    req.linkInfo.lenderSocketId = 36;
    ubse::adapter_plugins::mmi::UbseNumaLocation numaLocation{"2", 0};
    req.lenderLocs.push_back(numaLocation);
    ubse::nodeController::UbseNodeInfo nodeInfo;
    ubse::nodeController::UbseNumaLocation numaLocation1{"2", 0};
    ubse::nodeController::UbseNumaInfo numaInfo;
    nodeInfo.numaInfos[numaLocation1] = numaInfo;
    MOCKER_CPP(&UbseNodeController::GetNodeById).stubs().will(returnValue(nodeInfo));
    auto ret = ValidSocketAndNumaIdParams(req);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerNumaApi, DealSendNumaUnExportObjFailed)
{
    UbseMemOperationResp resp;
    const std::string name = "test";
    UbseMemNumaBorrowExportObj exportObj;
    MOCKER_CPP(BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    auto ret = DealSendNumaUnExportObjFailed(resp, name, exportObj);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerNumaApi, DealSendNumaUnImportObjFailed)
{
    UbseMemNumaBorrowImportObj importObj;
    const UbseMemReturnReq req;
    UbseMemOperationResp resp;
    const std::string name;
    MOCKER_CPP(BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    auto ret = DealSendNumaUnImportObjFailed(importObj, req, resp, name);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerNumaApi, NumaReturnExistImportExportDestroyed)
{
    UbseMemNumaBorrowImportObj importObj;
    bool hasExport = true;
    UbseMemNumaBorrowExportObj exportObj;
    const UbseMemReturnReq req;
    UbseMemOperationResp resp;
    importObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
    MOCKER_CPP(BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    auto ret = NumaReturnExistImport(importObj, hasExport, exportObj, req, resp);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerNumaApi, NumaReturnExistImportImportDestroyed)
{
    UbseMemNumaBorrowImportObj importObj;
    bool hasExport = true;
    UbseMemNumaBorrowExportObj exportObj;
    UbseMemDebtNumaInfo numaInfo{"1", 36, 0};
    exportObj.algoResult.exportNumaInfos.push_back(numaInfo);
    const UbseMemReturnReq req;
    UbseMemOperationResp resp;
    importObj.status.state = UBSE_MEM_IMPORT_DESTROYED;
    exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    MOCKER_CPP(BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    MOCKER(SendObjToExecutor<UbseMemNumaBorrowExportObj>).stubs().will(returnValue(UBSE_OK));
    auto ret = NumaReturnExistImport(importObj, hasExport, exportObj, req, resp);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerNumaApi, NumaReturnExistImportImportSuccess)
{
    UbseMemNumaBorrowImportObj importObj;
    bool hasExport = true;
    UbseMemNumaBorrowExportObj exportObj;
    UbseMemDebtNumaInfo numaInfo{"1", 36, 0};
    exportObj.algoResult.exportNumaInfos.push_back(numaInfo);
    const UbseMemReturnReq req;
    UbseMemOperationResp resp;
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    MOCKER_CPP(BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    MOCKER(SendObjToExecutor<UbseMemNumaBorrowImportObj>).stubs().will(returnValue(UBSE_OK));
    auto ret = NumaReturnExistImport(importObj, hasExport, exportObj, req, resp);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerNumaApi, FindBorrowObjPair)
{
    const std::string name = "test";
    const std::string importNodeId = "1";
    auto [importObjPtr, exportObjPtr] =
        ubse::mem::controller::debt::FindBorrowObjPair<UbseMemNumaBorrowImportObj, UbseMemNumaBorrowExportObj>(
            name, importNodeId);
    EXPECT_EQ(importObjPtr, nullptr);
    EXPECT_EQ(exportObjPtr, nullptr);
}

TEST_F(TestUbseMemControllerNumaApi, HandleSingleExportReturnExportDestroyed)
{
    const UbseMemReturnReq req;
    UbseMemOperationResp resp;
    UbseMemNumaBorrowExportObj exportObj;
    exportObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
    MOCKER_CPP(BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    auto ret = HandleSingleExportReturn(req, resp, exportObj);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerNumaApi, HandleSingleExportReturnExportSuccess)
{
    const UbseMemReturnReq req;
    UbseMemOperationResp resp;
    UbseMemNumaBorrowExportObj exportObj;
    exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    MOCKER_CPP(BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    auto ret = HandleSingleExportReturn(req, resp, exportObj);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseMemControllerNumaApi, UbseMemNumaReturnImportNodeNok)
{
    UbseMemReturnReq req{};
    req.name = "test";
    req.importNodeId = "1";
    UbseMemOperationResp resp;
    const std::string realRequestNodeId = "1";
    MOCKER_CPP(WaitInitLedgerSuccess).stubs().will(returnValue(UBSE_ERROR));
    auto ret = UbseMemNumaReturn(req, resp, realRequestNodeId);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseMemControllerNumaApi, UbseMemNumaReturnNoBorrowObj)
{
    UbseMemReturnReq req{};
    req.name = "test";
    req.importNodeId = "1";
    UbseMemOperationResp resp;
    const std::string realRequestNodeId = "1";
    MOCKER_CPP(WaitInitLedgerSuccess).stubs().will(returnValue(UBSE_OK));
    auto ret = UbseMemNumaReturn(req, resp, realRequestNodeId);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseMemControllerNumaApi, UbseMemNumaReturn)
{
    UbseMemReturnReq req{};
    req.name = "test";
    req.importNodeId = "1";
    UbseMemOperationResp resp;
    const std::string realRequestNodeId = "1";
    MOCKER_CPP(WaitInitLedgerSuccess).stubs().will(returnValue(UBSE_OK));
    auto ret = UbseMemNumaReturn(req, resp, realRequestNodeId);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestUbseMemControllerNumaApi, CheckNumaResourceState)
{
    std::string name = "test";
    std::string importNodeId = "1";
    UbseMemNumaBorrowImportObj importObj;
    importObj.req.name = name;
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowImportObj>().PutResource(
        importNodeId, name, std::make_shared<UbseMemNumaBorrowImportObj>(importObj));
    auto ret = CheckNumaResourceState(name, importNodeId);
    EXPECT_EQ(ret, UBSE_ERR_EXISTED);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowImportObj>().RemoveResource(importNodeId, name);
}

TEST_F(TestUbseMemControllerNumaApi, GlobalMasterNumaExportSuccessHandle_LenderPort)
{
    struct Row {
        const char* tag;
        uint64_t id;
        int lender;
        uint32_t expectedPort;
    };
    const Row rows[] = {
        {"clos_numa_port", 9001, 3, 3U},
        {"clos_numa_no_port", 9002, INVALID_PORT_ID, UINT32_MAX},
    };
    for (const auto& row : rows) {
        GlobalMockObject::verify();
        SCOPED_TRACE(row.tag);
        auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
        store.Clear();
        g_capturedClosImportCall = {};

        UbseMemNumaBorrowReq borrowReq{};
        borrowReq.name = row.tag;
        borrowReq.importNodeId = "2";
        borrowReq.requestNodeId = "2";
        borrowReq.requestId = row.id;
        borrowReq.size = 4096;
        borrowReq.linkInfo = {"1", 0, row.lender};

        UbseMemAlgoResult algo{};
        algo.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "1", .socketId = 0, .numaId = 0, .size = 4096});
        store.PutNodeNumaImportItem("2", GlobalMasterBuildBorrowSummary(borrowReq, algo, UBSE_MEM_IMPORT_RUNNING));
        store.PutNodeNumaExportItem("1", GlobalMasterBuildBorrowSummary(borrowReq, algo, UBSE_MEM_EXPORT_RUNNING));

        UbseMemNumaBorrowExportObj exportObj{};
        exportObj.req = borrowReq;
        exportObj.algoResult = algo;
        exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;

        MOCKER_CPP(GetCnaInfoWhenImportClos).stubs().will(invoke(CaptureGetCnaInfoWhenImportClos));
        MOCKER_CPP(&ubse::mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<UbseMemNumaBorrowExportObj>)
            .stubs()
            .will(returnValue(UBSE_OK));
        MOCKER_CPP(ForwardNumaImportObjToCascade).stubs().will(returnValue(UBSE_OK));

        EXPECT_EQ(UBSE_OK, GlobalMasterNumaExportSuccessHandle(exportObj, "1"));
        EXPECT_EQ(1, g_capturedClosImportCall.calls);
        EXPECT_EQ("1", g_capturedClosImportCall.exportNodeId);
        EXPECT_EQ("2", g_capturedClosImportCall.importNodeId);
        EXPECT_EQ(row.expectedPort, g_capturedClosImportCall.specifiedPortId);
    }
}

TEST_F(TestUbseMemControllerNumaApi, ValidClosSpecifiedLink_ResolvesAttachSocket)
{
    MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
    g_capturedClosImportCall.setAttachSocketId = true;
    g_capturedClosImportCall.attachSocketIdToSet = 7U;
    MOCKER_CPP(GetCnaInfoWhenImportClos).stubs().will(invoke(CaptureGetCnaInfoWhenImportClos));

    UbseMemNumaBorrowReq req{};
    req.importNodeId = "2";
    req.srcSocket = ubse::adapter_plugins::mmi::INVALID_SOCKET_ID;
    req.linkInfo = {"1", 0, 2};

    int resolvedAttachSocketId = ubse::adapter_plugins::mmi::INVALID_SOCKET_ID;
    EXPECT_TRUE(ValidClosSpecifiedLink(req, &resolvedAttachSocketId));
    EXPECT_EQ(g_capturedClosImportCall.calls, 1);
    EXPECT_EQ(g_capturedClosImportCall.exportNodeId, "1");
    EXPECT_EQ(g_capturedClosImportCall.importNodeId, "2");
    EXPECT_EQ(g_capturedClosImportCall.specifiedPortId, 2U);
    EXPECT_EQ(resolvedAttachSocketId, 7);

    // Explicit srcSocket mismatch against resolved attachSocketId is rejected; matching succeeds.
    req.srcSocket = 0;
    EXPECT_FALSE(ValidClosSpecifiedLink(req));
    req.srcSocket = 7;
    EXPECT_TRUE(ValidClosSpecifiedLink(req));
}

TEST_F(TestUbseMemControllerNumaApi, ValidClosSpecifiedLink_RejectsInvalidLenderLink)
{
    struct Row {
        const char* tag;
        UbseMemLenderLinkInfo link;
        bool valid;
    };
    const Row rows[] = {
        {"empty lender node", {"", 0, 2}, false},
        {"negative socket", {"1", -2, 2}, false},
        {"negative port", {"1", 0, -2}, false},
        {"missing port", {"1", 0, INVALID_PORT_ID}, false},
        {"missing socket", {"1", ubse::adapter_plugins::mmi::INVALID_SOCKET_ID, 2}, false},
        {"unspecified", {}, true},
    };
    MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
    MOCKER_CPP(GetCnaInfoWhenImportClos).expects(never());
    for (const auto& row : rows) {
        SCOPED_TRACE(row.tag);
        UbseMemNumaBorrowReq req{};
        req.importNodeId = "2";
        req.linkInfo = row.link;
        EXPECT_EQ(row.valid, ValidClosSpecifiedLink(req));
    }
}

TEST_F(TestUbseMemControllerNumaApi, UbseMemNumaBorrow_InvalidClosSpecifiedLinkReturnsErrorWithoutScheduling)
{
    for (bool hierarchical : {false, true}) {
        GlobalMockObject::verify();
        SCOPED_TRACE(hierarchical ? "clos_hier" : "clos_local");
        UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
        UbseGlobalLedgerSummaryStore::GetInstance().Clear();

        MOCKER_CPP(IsMemBorrowFeatureSupported).stubs().will(returnValue(true));
        MOCKER_CPP(WaitInitLedgerSuccess).stubs().will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
        MOCKER_CPP(GetCnaInfoWhenImportClos).expects(once()).will(returnValue(UBSE_ERROR));
        MOCKER_CPP(BuildOperationRespWhenFail)
            .expects(once())
            .will(invoke(+[](UbseMemOperationResp&, const std::string&, const std::string&, std::string,
                             uint32_t errorCode, MemOperationType) -> uint32_t {
                EXPECT_EQ(UBSE_ERR_LINK_NOT_ALLOWED, errorCode);
                return UBSE_OK;
            }));
        MOCKER_CPP(&ubse::mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<UbseMemNumaBorrowImportObj>)
            .expects(never());
        MOCKER(SendObjToExecutor<UbseMemNumaBorrowExportObj>).expects(never());
        MOCKER_CPP(ForwardNumaExportObjToCascade).expects(never());

        UbseMemNumaBorrowReq req{};
        req.name = hierarchical ? "clos_hier_bad_link" : "clos_local_bad_link";
        req.requestNodeId = "2";
        req.importNodeId = "2";
        req.requestId = hierarchical ? 1102 : 1101;
        req.size = 4096;
        req.srcSocket = ubse::adapter_plugins::mmi::INVALID_SOCKET_ID;
        req.linkInfo = {"1", 0, 2};

        UbseMemOperationResp resp{};
        EXPECT_EQ(UBSE_ERR_LINK_NOT_ALLOWED,
                  hierarchical ? UbseMemNumaBorrowClos(req, resp) : UbseMemNumaBorrow(req, resp));
    }
}

TEST_F(TestUbseMemControllerNumaApi, UbseMemNumaBorrow_BackfillsSrcSocketIntoScheduleAndExportObj)
{
    struct Row {
        const char* tag;
        uint64_t id;
        bool hierarchical;
    };
    const Row rows[] = {
        {"clos_local_backfill", 1001, false},
        {"clos_hier_backfill", 1002, true},
    };
    for (const auto& row : rows) {
        GlobalMockObject::verify();
        SCOPED_TRACE(row.tag);
        UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
        UbseGlobalLedgerSummaryStore::GetInstance().Clear();
        g_capturedClosImportCall = {};
        g_capturedClosImportCall.setAttachSocketId = true;
        g_capturedClosImportCall.attachSocketIdToSet = 7U;

        MOCKER_CPP(IsMemBorrowFeatureSupported).stubs().will(returnValue(true));
        MOCKER_CPP(WaitInitLedgerSuccess).stubs().will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
        MOCKER_CPP(GetCnaInfoWhenImportClos).expects(once()).will(invoke(CaptureGetCnaInfoWhenImportClos));
        MOCKER_CPP(&ubse::mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<UbseMemNumaBorrowImportObj>)
            .expects(once())
            .will(invoke(+[](ubse::mem::scheduler::SchedulerImpl*, UbseMemNumaBorrowImportObj& obj) -> uint32_t {
                EXPECT_EQ(7, obj.req.srcSocket);
                obj.algoResult.exportNumaInfos.push_back(
                    {.nodeId = "1", .socketId = 0, .numaId = 0, .size = obj.req.size});
                obj.algoResult.importNumaInfos.push_back(
                    {.nodeId = obj.req.importNodeId, .socketId = obj.req.srcSocket, .numaId = 0, .size = obj.req.size});
                return UBSE_OK;
            }));
        MOCKER_CPP(FillImportNumaPortAndChipId)
            .expects(once())
            .will(invoke(+[](const std::string&, int, const std::string&, std::vector<UbseMemDebtNumaInfo>&,
                             uint32_t specifiedPortId) { EXPECT_EQ(2U, specifiedPortId); }));
        if (row.hierarchical) {
            MOCKER_CPP(ForwardNumaExportObjToCascade)
                .expects(once())
                .will(invoke(+[](const UbseMemNumaBorrowExportObj& obj) -> UbseResult {
                    EXPECT_EQ(7, obj.req.srcSocket);
                    return UBSE_OK;
                }));
        } else {
            MOCKER(SendObjToExecutor<UbseMemNumaBorrowExportObj>)
                .expects(once())
                .will(invoke(+[](const std::string&, const UbseMemNumaBorrowExportObj& obj) -> UbseResult {
                    EXPECT_EQ(7, obj.req.srcSocket);
                    return UBSE_OK;
                }));
        }

        UbseMemNumaBorrowReq req{};
        req.name = row.tag;
        req.requestNodeId = "2";
        req.importNodeId = "2";
        req.requestId = row.id;
        req.size = 4096;
        req.srcSocket = ubse::adapter_plugins::mmi::INVALID_SOCKET_ID;
        req.linkInfo = {"1", 0, 2};

        UbseMemOperationResp resp{};
        EXPECT_EQ(UBSE_OK, row.hierarchical ? UbseMemNumaBorrowClos(req, resp) : UbseMemNumaBorrow(req, resp));
        EXPECT_EQ(2U, g_capturedClosImportCall.specifiedPortId);
        if (row.hierarchical) {
            UbseGlobalLedgerSummaryItem summary{};
            EXPECT_EQ(UBSE_OK, UbseGlobalLedgerSummaryStore::GetInstance().GetNumaImportItem(req.name, "2", summary));
            EXPECT_EQ(UBSE_OK, UbseGlobalLedgerSummaryStore::GetInstance().GetNumaExportItem(req.name, "2", summary));
        } else {
            auto storedImport =
                UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowImportObj>().GetResource("2", req.name);
            ASSERT_NE(storedImport, nullptr);
            EXPECT_EQ(storedImport->req.srcSocket, 7);
            auto storedExport = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowExportObj>().GetResource(
                "1", GenerateExportObjKey(req.name, req.importNodeId));
            ASSERT_NE(storedExport, nullptr);
            EXPECT_EQ(storedExport->req.srcSocket, 7);
        }
    }
}

TEST_F(TestUbseMemControllerNumaApi, ClosNumaReturnSingleImportResidualAllowsExporter)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    const std::string name = "numa_single_import_residual_exporter";

    UbseGlobalLedgerSummaryItem importItem{};
    importItem.name = name;
    importItem.importNodeId = "1";
    importItem.state = UBSE_MEM_IMPORT_SUCCESS;
    importItem.userInfo.uid = 1000;
    importItem.userInfo.username = "alice";
    importItem.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "2"});
    store.PutNodeNumaImportItem("1", importItem);

    UbseMemReturnReq req{};
    req.name = name;
    req.importNodeId = "1";
    req.requestNodeId = "2";
    req.requestId = 701;
    req.udsInfo.uid = 1000;
    req.udsInfo.username = "alice";

    UbseMemNumaBorrowImportObj fullImportObj{};
    fullImportObj.req.name = name;
    fullImportObj.req.importNodeId = "1";
    fullImportObj.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "2"});
    fullImportObj.algoResult.importNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "1"});

    std::string masterId = "master-node";
    MOCKER_CPP(IsMemBorrowFeatureSupported).stubs().will(returnValue(true));
    MOCKER_CPP(ubse::election::UbseGetMasterNodeId).stubs().with(outBound(masterId)).will(returnValue(UBSE_OK));
    MOCKER_CPP(WaitInitLedgerSuccess).expects(once()).will(returnValue(UBSE_OK));
    MOCKER_CPP(QueryNumaImport)
        .expects(once())
        .with(any(), outBound(fullImportObj), eq(true))
        .will(returnValue(UBSE_OK));
    MOCKER_CPP(ForwardNumaImportObjToCascade).expects(once()).will(returnValue(UBSE_OK));

    UbseMemOperationResp resp{};
    EXPECT_EQ(UBSE_OK, UbseMemNumaReturnClos(req, resp, "2"));
    UbseGlobalLedgerSummaryItem updated{};
    ASSERT_EQ(UBSE_OK, store.GetNumaImportItem(name, "1", updated));
    EXPECT_EQ(UBSE_MEM_IMPORT_DESTROYING, updated.state);
}

TEST_F(TestUbseMemControllerNumaApi, NonClosNumaReturnCallbacksCompleteCleanly)
{
    election::UbseRoleInfo masterInfo{};
    masterInfo.nodeId = "3";
    MOCKER_CPP(election::UbseGetCurrentNodeInfo).stubs().with(outBound(masterInfo)).will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
    MOCKER_CPP(WaitInitLedgerSuccess).expects(once()).will(returnValue(UBSE_OK));

    UbseMemNumaBorrowImportObj ledgerImport{};
    ledgerImport.req.name = ledgerImport.returnReq.name = "non_clos_numa_return";
    ledgerImport.req.importNodeId = ledgerImport.returnReq.importNodeId = "1";
    ledgerImport.req.requestNodeId = ledgerImport.returnReq.requestNodeId = "1";
    ledgerImport.req.requestId = ledgerImport.returnReq.requestId = 9001;
    ledgerImport.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "2"});
    ledgerImport.algoResult.importNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "1"});
    ledgerImport.status.state = UBSE_MEM_IMPORT_DESTROYING;
    ledgerImport.status.expectState = UBSE_MEM_IMPORT_DESTROYED;

    UbseMemNumaBorrowExportObj ledgerExport{};
    ledgerExport.req = ledgerImport.req;
    ledgerExport.algoResult = ledgerImport.algoResult;
    ledgerExport.status.state = UBSE_MEM_EXPORT_SUCCESS;
    ledgerExport.status.expectState = UBSE_MEM_EXPORT_SUCCESS;

    auto& importMap = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowImportObj>();
    auto& exportMap = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowExportObj>();
    const auto exportKey = GenerateExportObjKey("non_clos_numa_return", "1");
    importMap.PutResource("1", "non_clos_numa_return", ledgerImport);
    exportMap.PutResource("2", exportKey, ledgerExport);

    MOCKER_CPP(&ubse::mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<UbseMemNumaBorrowImportObj>)
        .expects(once())
        .will(returnValue(UBSE_OK));
    MOCKER_CPP(&ubse::mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<UbseMemNumaBorrowExportObj>)
        .expects(once())
        .will(returnValue(UBSE_OK));
    MOCKER(SendObjToExecutor<UbseMemNumaBorrowExportObj>)
        .expects(once())
        .will(
            invoke(+[](const std::string& nodeId, const UbseMemNumaBorrowExportObj& obj) -> UbseResult {
                EXPECT_EQ("2", nodeId);
                EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, obj.status.state);
                EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYED, obj.status.expectState);
                return UBSE_OK;
            }));
    MOCKER_CPP(BuildOperationRespWhenSuccess)
        .expects(once())
        .will(invoke(+[](UbseMemOperationResp& resp, UbseResult errorCode, MemOperationType type) -> uint32_t {
            EXPECT_EQ(UBSE_OK, errorCode);
            EXPECT_EQ("non_clos_numa_return", resp.name);
            EXPECT_EQ("1", resp.requestNodeId);
            EXPECT_EQ(9001U, resp.requestId);
            EXPECT_EQ(MemOperationType::NUMA_RETURN, type);
            return UBSE_OK;
        }));

    auto importDestroyed = ledgerImport;
    importDestroyed.status.state = UBSE_MEM_IMPORT_DESTROYED;
    EXPECT_EQ(UBSE_OK, UbseMemNumaBorrowImportObjCallback(importDestroyed));
    EXPECT_EQ(nullptr, importMap.GetResource("1", "non_clos_numa_return"));

    auto storedExport = exportMap.GetResource("2", exportKey);
    ASSERT_NE(nullptr, storedExport);
    auto exportDestroyed = *storedExport;
    exportDestroyed.status.state = UBSE_MEM_EXPORT_DESTROYED;
    EXPECT_EQ(UBSE_OK, UbseMemNumaBorrowExportObjCallback(exportDestroyed));
    EXPECT_EQ(nullptr, exportMap.GetResource("2", exportKey));
}

TEST_F(TestUbseMemControllerNumaApi, GlobalMasterNumaCallbacks_RejectEmptyNodeIdAndEmptyImportResults)
{
    UbseMemNumaBorrowExportObj exportObj{};
    exportObj.req.name = "numa_cb_invalid";
    exportObj.req.importNodeId = "2";
    exportObj.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = ""});
    EXPECT_EQ(UBSE_ERR_INVALID_ARG, GlobalMasterHandlerNumaBorrowExportCallback(exportObj));

    exportObj.algoResult.exportNumaInfos[0].nodeId = "1";
    exportObj.req.importNodeId.clear();
    EXPECT_EQ(UBSE_ERR_INVALID_ARG, GlobalMasterHandlerNumaBorrowExportCallback(exportObj));

    UbseMemNumaBorrowImportObj importObj{};
    importObj.req.name = "numa_cb_invalid";
    importObj.req.requestNodeId = "2";
    importObj.req.requestId = 910;
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj.status.expectState = UBSE_MEM_IMPORT_SUCCESS;
    EXPECT_EQ(UBSE_ERR_INVALID_ARG, GlobalMasterHandlerNumaBorrowImportCallback(importObj));

    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    importObj.req.importNodeId = "2";
    UbseGlobalLedgerSummaryItem item{};
    item.name = importObj.req.name;
    item.importNodeId = "2";
    item.requestId = 910;
    item.state = UBSE_MEM_IMPORT_RUNNING;
    store.PutNodeNumaImportItem("2", item);

    MOCKER_CPP(&ubse::mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<UbseMemNumaBorrowImportObj>)
        .expects(never());
    MOCKER_CPP(BuildOperationRespWhenSuccess).expects(never());
    MOCKER_CPP(BuildOperationRespWhenFail)
        .expects(once())
        .will(invoke(+[](UbseMemOperationResp&, const std::string& name, const std::string& requestNodeId, std::string,
                         uint32_t errorCode, MemOperationType type) -> uint32_t {
            EXPECT_EQ("numa_cb_invalid", name);
            EXPECT_EQ("2", requestNodeId);
            EXPECT_EQ(UBSE_ERR_INTERNAL, errorCode);
            EXPECT_EQ(MemOperationType::NUMA_BORROW, type);
            return errorCode;
        }));

    EXPECT_EQ(UBSE_ERR_INTERNAL, GlobalMasterHandlerNumaBorrowImportCallback(importObj));
    UbseGlobalLedgerSummaryItem updated{};
    ASSERT_EQ(UBSE_OK, store.GetNumaImportItem(importObj.req.name, "2", updated));
    EXPECT_EQ(UBSE_MEM_IMPORT_RUNNING, updated.state);
}

TEST_F(TestUbseMemControllerNumaApi, DeleteNumaExport_EmptyExportNumaInfosReturnsErrorWithoutLedgerEntry)
{
    auto& exportMap = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowExportObj>();
    UbseMemNumaBorrowExportObj exportObj{};
    exportObj.req.name = "numa_empty_export_infos";
    exportObj.req.importNodeId = "2";
    exportObj.req.requestNodeId = "2";
    exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;

    MOCKER(SendObjToExecutor<UbseMemNumaBorrowExportObj>).expects(never());

    EXPECT_EQ(UBSE_ERROR, DeleteNumaExport(exportObj));
    EXPECT_TRUE(exportMap.GetAllNodeMaps().empty());
}

} // namespace ubse::mem_controller::numa::ut
