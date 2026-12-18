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

#include "test_ubse_mem_controller_fd_api.h"

#include <ubse_com_module.h>
#include <ubse_error.h>
#include "ubse_context.h"
#include "ubse_election.h"
#include "ubse_election_module.h"
#include "ubse_mem_account.h"
#include "ubse_mem_advice.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_controller_helper.h"
#include "ubse_mem_controller_msg.h"
#include "ubse_mem_fd_forward.h"
#include "ubse_mem_global_ledger_summary_store.h"
#include "ubse_mem_scheduler_impl.h"
#include "ubse_mem_sign_verifier.h"
#include "ubse_mem_util.h"
#include "ubse_mmi_module.h"
#include "ubse_node_controller.h"
#include "debt/ubse_mem_debt_ledger.h"
#include "logging_lock_guard.h"
#include "message/ubse_mem_operation_resp_simpo.h"
#include "message/ubse_mem_simpo_types.h"
#include "src/adapter_plugins/mti/lcne/ubse_lcne_decoder_entry.h"
#include "src/controllers/mem/mem_decoder_utils/ubse_mem_decoder_utils.h"
#include "ubse_mem_controller_common_api.hpp"
#include "ubse_mem_obj_executor.hpp"

namespace ubse::mem::controller {
common::def::UbseResult CycleCheckDecoderHandle();
} // namespace ubse::mem::controller

namespace ubse::mem_controller::fd::ut {
using namespace ubse::mem::controller;
using namespace ubse::election;
using namespace ubse::mem::controller::message;
using namespace ubse::mem::controller::debt;
using namespace ubse::mem::decoder::utils;
using namespace ubse::mmi;
using namespace ubse::context;
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::com;

const std::string NODE_ONE = "1";
const std::string NODE_TWO = "2";

void SendFdExportObjSuccess(std::shared_ptr<com::UbseComModule>& module)
{
    module = std::make_shared<com::UbseComModule>();
    MOCKER_CPP(&context::UbseContext::GetModule<com::UbseComModule>).stubs().will(returnValue(module));
    const auto func =
        &com::UbseComModule::RpcSend<mem::controller::message::UbseMemFdBorrowExportobjSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(func).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
}
void MasterSendFdExpoprtObjError()
{
    const auto func =
        &com::UbseComModule::RpcSend<mem::controller::message::UbseMemFdBorrowExportobjSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(func).stubs().will(returnValue(UBSE_ERROR));
}
void AgentSendFdExportObjError()
{
    const auto func =
        &com::UbseComModule::RpcSend<mem::controller::message::UbseMemFdBorrowExportobjSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(func).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
}

void SendFdImportObjSuccess(std::shared_ptr<com::UbseComModule>& module)
{
    module = std::make_shared<com::UbseComModule>();
    MOCKER_CPP(&context::UbseContext::GetModule<com::UbseComModule>).stubs().will(returnValue(module));
    const auto func =
        &com::UbseComModule::RpcSend<mem::controller::message::UbseMemFdBorrowImportobjSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(func).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
}
void AgentSendAddrImportObjError()
{
    const auto func =
        &com::UbseComModule::RpcSend<mem::controller::message::UbseMemFdBorrowImportobjSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(func).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
}
void MasterSendAddrImportObjError()
{
    const auto func =
        &com::UbseComModule::RpcSend<mem::controller::message::UbseMemFdBorrowImportobjSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(func).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
}
void BuildOperationSuccessMock(std::shared_ptr<com::UbseComModule>& module)
{
    module = std::make_shared<com::UbseComModule>();
    MOCKER_CPP(&context::UbseContext::GetModule<com::UbseComModule>).stubs().will(returnValue(module));
    const auto func =
        &com::UbseComModule::RpcSend<mem::controller::message::UbseMemOperationRespSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(func).stubs().will(returnValue(UBSE_OK));
}

void ExportCallbackCommonSetup(election::UbseRoleInfo& currentInfo, election::UbseRoleInfo& masterInfo,
                               std::shared_ptr<com::UbseComModule>& module)
{
    // 当前节点为0号节点
    currentInfo.nodeId = NODE_TWO;
    MOCKER(election::UbseGetCurrentNodeInfo).stubs().with(outBound(currentInfo)).will(returnValue(UBSE_OK));
    // 模拟主节点为1号节点
    masterInfo.nodeId = NODE_ONE;
    MOCKER_CPP(&election::UbseGetMasterInfo).stubs().with(outBound(masterInfo)).will(returnValue(UBSE_OK));
    // 模拟RPC MODULE获取成功
    module = std::make_shared<com::UbseComModule>();
    MOCKER_CPP(&context::UbseContext::GetModule<com::UbseComModule>).stubs().will(returnValue(module));
}

void AddToExportObjMap(const std::string& name, const std::string& nodeId, UbseMemFdBorrowExportObj& fdBorrowExportObj)
{
    auto exportKey = mem::controller::GenerateExportObjKey(name, nodeId);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowExportObj>().PutResource(nodeId, exportKey,
                                                                                        fdBorrowExportObj);
}
void AddToImportObjMap(const std::string& name, const std::string& nodeId, UbseMemFdBorrowImportObj& fdBorrowImportObj)
{
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowImportObj>().PutResource(nodeId, name,
                                                                                        fdBorrowImportObj);
}

void TestUbseMemControllerFdApi::SetUp()
{
    election::UbseRoleInfo masterInfo;
    masterInfo.nodeId = NODE_ONE;
    MOCKER_CPP(&election::UbseGetMasterInfo).stubs().with(outBound(masterInfo)).will(returnValue(UBSE_OK));
    Test::SetUp();
}
void TestUbseMemControllerFdApi::TearDown()
{
    UbseGlobalLedgerSummaryStore::GetInstance().Clear();
    UbseGlobalLedgerSummaryStore::GetInstance().ResetAuthorityPolicyForTest();
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestUbseMemControllerFdApi, CascadeMasterForwardFdDestroyedCallbackCanRetryAfterRemoval)
{
    UbseMemFdBorrowImportObj obj{};
    obj.req.name = "fd_removed_destroy_callback";
    obj.req.importNodeId = NODE_ONE;
    obj.status.state = UBSE_MEM_IMPORT_DESTROYED;
    obj.status.expectState = UBSE_MEM_IMPORT_DESTROYED;
    MOCKER(ForwardFdImportCallbackToGlobal).expects(once()).will(returnValue(UBSE_OK));

    EXPECT_EQ(UBSE_OK, CascadeMasterForwardFdImportCallback(obj));
}

TEST_F(TestUbseMemControllerFdApi, ClosBorrowRollbackDestroyCallbackUsesBorrowRequestId)
{
    const std::string name = "fd_clos_rollback_destroy_callback";
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    UbseGlobalLedgerSummaryItem item{};
    item.name = name;
    item.importNodeId = NODE_ONE;
    item.requestId = 44;
    item.state = UBSE_MEM_EXPORT_DESTROYING;
    store.PutNodeFdExportItem(NODE_TWO, item);

    UbseMemFdBorrowExportObj callback{};
    callback.req.name = name;
    callback.req.importNodeId = NODE_ONE;
    callback.req.requestId = 44;
    callback.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = NODE_TWO});
    callback.status.state = UBSE_MEM_EXPORT_DESTROYED;
    callback.status.expectState = UBSE_MEM_EXPORT_DESTROYED;
    ASSERT_TRUE(callback.returnReq.requestNodeId.empty());
    MOCKER_CPP(&ubse::mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<UbseMemFdBorrowExportObj>)
        .expects(once())
        .will(returnValue(UBSE_OK));

    EXPECT_EQ(UBSE_OK, GlobalMasterHandlerFdBorrowExportCallback(callback));
    UbseGlobalLedgerSummaryItem remaining{};
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetFdExportItem(name, NODE_ONE, remaining));
}

TEST_F(TestUbseMemControllerFdApi, GlobalMasterFdImportDestroyFailureRestoresSummary)
{
    const std::string name = "fd_import_destroy_failure";
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    UbseGlobalLedgerSummaryItem item{};
    item.name = name;
    item.importNodeId = NODE_ONE;
    item.state = UBSE_MEM_IMPORT_DESTROYING;
    store.PutNodeFdImportItem(NODE_ONE, item);

    UbseMemFdBorrowImportObj callback{};
    callback.req.name = name;
    callback.req.importNodeId = NODE_ONE;
    callback.returnReq.requestNodeId = NODE_ONE;
    callback.status.state = UBSE_MEM_IMPORT_SUCCESS;
    callback.status.expectState = UBSE_MEM_IMPORT_DESTROYED;
    MOCKER(&BuildOperationRespWhenFail).expects(once()).will(returnValue(UBSE_OK));

    EXPECT_EQ(UBSE_OK, GlobalMasterHandlerFdBorrowImportCallback(callback));
    UbseGlobalLedgerSummaryItem remaining{};
    ASSERT_EQ(UBSE_OK, store.GetFdImportItem(name, NODE_ONE, remaining));
    EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, remaining.state);
    store.RemoveNodeFdImportItem(NODE_ONE, name, NODE_ONE);
}

TEST_F(TestUbseMemControllerFdApi, GlobalMasterFdImportSuccessUpdatesSummary)
{
    const std::string name = "fd_import_success_summary";
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    UbseGlobalLedgerSummaryItem item{};
    item.name = name;
    item.importNodeId = NODE_ONE;
    item.requestId = 42;
    item.state = UBSE_MEM_IMPORT_RUNNING;
    store.PutNodeFdImportItem(NODE_ONE, item);

    UbseMemFdBorrowImportObj callback{};
    callback.req.name = name;
    callback.req.importNodeId = NODE_ONE;
    callback.req.requestNodeId = NODE_ONE;
    callback.req.requestId = 42;
    callback.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = NODE_TWO});
    UbseMemImportResult result{};
    result.memId = 7;
    result.numaId = 2;
    callback.status.importResults.push_back(result);
    callback.status.state = UBSE_MEM_IMPORT_SUCCESS;
    callback.status.expectState = UBSE_MEM_IMPORT_SUCCESS;
    MOCKER_CPP(&ubse::mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<UbseMemFdBorrowImportObj>)
        .expects(once())
        .will(returnValue(UBSE_OK));
    MOCKER(&BuildOperationRespWhenSuccess).expects(once()).will(returnValue(UBSE_OK));

    EXPECT_EQ(UBSE_OK, GlobalMasterHandlerFdBorrowImportCallback(callback));
    UbseGlobalLedgerSummaryItem updated{};
    ASSERT_EQ(UBSE_OK, store.GetFdImportItem(name, NODE_ONE, updated));
    EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, updated.state);
    EXPECT_EQ(std::vector<uint16_t>{7}, updated.memids);
    store.RemoveNodeFdImportItem(NODE_ONE, name, NODE_ONE);
}

TEST_F(TestUbseMemControllerFdApi, GlobalMasterFdCallbacks_RejectEmptyNodeIdAndEmptyImportResults)
{
    UbseMemFdBorrowExportObj exportObj{};
    exportObj.req.name = "fd_cb_invalid";
    exportObj.req.importNodeId = NODE_ONE;
    exportObj.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = ""});
    EXPECT_EQ(UBSE_ERR_INVALID_ARG, GlobalMasterHandlerFdBorrowExportCallback(exportObj));

    exportObj.algoResult.exportNumaInfos[0].nodeId = NODE_TWO;
    exportObj.req.importNodeId.clear();
    EXPECT_EQ(UBSE_ERR_INVALID_ARG, GlobalMasterHandlerFdBorrowExportCallback(exportObj));

    UbseMemFdBorrowImportObj importObj{};
    importObj.req.name = "fd_cb_invalid";
    importObj.req.requestNodeId = NODE_ONE;
    importObj.req.requestId = 910;
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj.status.expectState = UBSE_MEM_IMPORT_SUCCESS;
    EXPECT_EQ(UBSE_ERR_INVALID_ARG, GlobalMasterHandlerFdBorrowImportCallback(importObj));

    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    importObj.req.importNodeId = NODE_ONE;
    UbseGlobalLedgerSummaryItem item{};
    item.name = importObj.req.name;
    item.importNodeId = NODE_ONE;
    item.requestId = 910;
    item.state = UBSE_MEM_IMPORT_RUNNING;
    store.PutNodeFdImportItem(NODE_ONE, item);

    MOCKER_CPP(&ubse::mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<UbseMemFdBorrowImportObj>).expects(never());
    MOCKER(&BuildOperationRespWhenSuccess).expects(never());
    MOCKER(&BuildOperationRespWhenFail)
        .expects(once())
        .will(invoke(+[](UbseMemOperationResp&, const std::string& name, const std::string& requestNodeId, std::string,
                         uint32_t errorCode, MemOperationType type) -> uint32_t {
            EXPECT_EQ("fd_cb_invalid", name);
            EXPECT_EQ(NODE_ONE, requestNodeId);
            EXPECT_EQ(UBSE_ERR_INTERNAL, errorCode);
            EXPECT_EQ(MemOperationType::FD_BORROW, type);
            return errorCode;
        }));

    EXPECT_EQ(UBSE_ERR_INTERNAL, GlobalMasterHandlerFdBorrowImportCallback(importObj));
    UbseGlobalLedgerSummaryItem updated{};
    ASSERT_EQ(UBSE_OK, store.GetFdImportItem(importObj.req.name, NODE_ONE, updated));
    EXPECT_EQ(UBSE_MEM_IMPORT_RUNNING, updated.state);
}

TEST_F(TestUbseMemControllerFdApi, ClosFdBorrowScheduleFailureRespondsWithoutSummary)
{
    UbseMemFdBorrowReq req{};
    req.name = "fd_clos_schedule_failed";
    req.importNodeId = NODE_ONE;
    req.requestNodeId = NODE_TWO;
    req.requestId = 44;
    MOCKER(IsMemBorrowFeatureSupported).stubs().will(returnValue(true));
    MOCKER(WaitInitLedgerSuccess).expects(once()).will(invoke(+[](const std::string& nodeId) -> uint32_t {
        EXPECT_EQ(NODE_ONE, nodeId);
        LoggingLockGuard probe(GenerateExportObjKey("fd_clos_schedule_failed", NODE_ONE));
        return UBSE_OK;
    }));
    MOCKER_CPP(&ubse::mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<UbseMemFdBorrowImportObj>)
        .expects(once())
        .will(returnValue(UBSE_ERROR));
    MOCKER(&BuildOperationRespWhenFail)
        .expects(once())
        .with(any(), eq(req.name), eq(req.requestNodeId), eq(std::string("Failed to allocate")), eq(UBSE_ERR_ALLOCATE),
              eq(MemOperationType::FD_BORROW))
        .will(returnValue(UBSE_ERR_ALLOCATE));

    UbseMemOperationResp resp{};
    EXPECT_EQ(UBSE_ERR_ALLOCATE, UbseMemFdBorrowClos(req, resp));
    LoggingLockGuard after(GenerateExportObjKey(req.name, NODE_ONE));
    EXPECT_EQ(req.name, resp.name);
    EXPECT_EQ(req.requestId, resp.requestId);
    UbseGlobalLedgerSummaryItem item{};
    EXPECT_EQ(UBSE_ERR_NOT_EXIST,
              UbseGlobalLedgerSummaryStore::GetInstance().GetFdImportItem(req.name, NODE_ONE, item));
}

TEST_F(TestUbseMemControllerFdApi, ClosFdReturnWithImportSummaryDispatchesUnimport)
{
    const std::string name = "fd_return_import_summary";
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    UbseGlobalLedgerSummaryItem item{};
    item.name = name;
    item.importNodeId = NODE_ONE;
    item.state = UBSE_MEM_IMPORT_SUCCESS;
    store.PutNodeFdImportItem(NODE_ONE, item);

    UbseMemFdBorrowImportObj fullImportObj{};
    fullImportObj.req.name = name;
    fullImportObj.req.importNodeId = NODE_ONE;
    fullImportObj.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = NODE_TWO});
    fullImportObj.algoResult.importNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = NODE_ONE});
    MOCKER(IsMemBorrowFeatureSupported).stubs().will(returnValue(true));
    MOCKER(CheckCommonReturnPermission).stubs().will(returnValue(true));
    MOCKER(WaitInitLedgerSuccess).stubs().will(returnValue(UBSE_OK));
    MOCKER(QueryFdImport).stubs().with(any(), outBound(fullImportObj), eq(true)).will(returnValue(UBSE_OK));
    MOCKER(ForwardFdImportObjToCascade).expects(once()).will(returnValue(UBSE_OK));

    UbseMemReturnReq req{};
    req.name = name;
    req.importNodeId = NODE_ONE;
    req.requestNodeId = NODE_ONE;
    req.requestId = 43;
    UbseMemOperationResp resp{};
    EXPECT_EQ(UBSE_OK, UbseMemFdReturnClos(req, resp, NODE_ONE));
    UbseGlobalLedgerSummaryItem updated{};
    ASSERT_EQ(UBSE_OK, store.GetFdImportItem(name, NODE_ONE, updated));
    EXPECT_EQ(UBSE_MEM_IMPORT_DESTROYING, updated.state);
    store.RemoveNodeFdImportItem(NODE_ONE, name, NODE_ONE);
}

TEST_F(TestUbseMemControllerFdApi, ClosFdReturnRoutesToSingleExportWhenImportDestroyed)
{
    const std::string name = "fd_return_destroyed_import_live_export";
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    UbseGlobalLedgerSummaryItem exportItem{};
    exportItem.name = name;
    exportItem.importNodeId = NODE_ONE;
    exportItem.state = UBSE_MEM_EXPORT_SUCCESS;
    exportItem.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = NODE_TWO});
    store.PutNodeFdExportItem(NODE_TWO, exportItem);

    UbseGlobalLedgerSummaryItem importItem{};
    importItem.name = name;
    importItem.importNodeId = NODE_ONE;
    importItem.state = UBSE_MEM_IMPORT_DESTROYED;
    store.PutNodeFdImportItem(NODE_ONE, importItem);

    UbseMemFdBorrowExportObj fullExportObj{};
    fullExportObj.req.name = name;
    fullExportObj.req.importNodeId = NODE_ONE;
    fullExportObj.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = NODE_TWO});
    fullExportObj.algoResult.importNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = NODE_ONE});

    MOCKER(IsMemBorrowFeatureSupported).stubs().will(returnValue(true));
    MOCKER(CheckCommonReturnPermission).stubs().will(returnValue(true));
    MOCKER(QueryFdImport).expects(never());
    MOCKER(ForwardFdImportObjToCascade).expects(never());
    MOCKER(QueryFdExport).expects(once()).with(any(), outBound(fullExportObj), eq(true)).will(returnValue(UBSE_OK));
    MOCKER(ForwardFdExportObjToCascade).expects(once()).will(returnValue(UBSE_OK));

    UbseMemReturnReq req{};
    req.name = name;
    req.importNodeId = NODE_ONE;
    req.requestNodeId = NODE_ONE;
    req.requestId = 44;
    UbseMemOperationResp resp{};
    EXPECT_EQ(UBSE_OK, UbseMemFdReturnClos(req, resp, NODE_ONE));

    UbseGlobalLedgerSummaryItem updated{};
    ASSERT_EQ(UBSE_OK, store.GetFdExportItem(name, NODE_ONE, updated));
    EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, updated.state);
}

TEST_F(TestUbseMemControllerFdApi, FdExecutorsRejectMissingExportNumaInfo)
{
    UbseMemFdBorrowImportObj importObj{};
    importObj.req.name = "fd_missing_import_numa";
    importObj.status.state = UBSE_MEM_IMPORT_RUNNING;
    EXPECT_EQ(UBSE_ERR_INTERNAL, ubse::obj::executor::AgentFdImportExecutor{}.DoExecute(importObj));

    UbseMemFdBorrowExportObj exportObj{};
    exportObj.req.name = "fd_missing_export_numa";
    exportObj.status.state = UBSE_MEM_EXPORT_RUNNING;
    EXPECT_EQ(UBSE_ERR_INTERNAL, ubse::obj::executor::AgentFdExportExecutor{}.DoExecute(exportObj));
}

TEST_F(TestUbseMemControllerFdApi, FdExportSignFailureUnexports)
{
    UbseMemFdBorrowExportObj exportObj{};
    exportObj.req.name = "fd_sign_failure";
    exportObj.status.state = UBSE_MEM_EXPORT_RUNNING;
    exportObj.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = NODE_TWO});

    MOCKER(IsHighSafety).stubs().will(returnValue(true));
    MOCKER(&UbseContext::GetModule<UbseMmiModule>).stubs().will(returnValue(std::make_shared<UbseMmiModule>()));
    MOCKER(&UbseMmiModule::UbseMemFdExportExecutor).expects(once()).will(returnValue(UBSE_OK));
    MOCKER(&UbseMemSignVerifier::SignAndVerify).stubs().will(returnValue(UBSE_ERROR));
    MOCKER(&UbseMmiModule::UbseMemFdUnExportExecutor).expects(once()).will(returnValue(UBSE_OK));

    EXPECT_EQ(UBSE_ERROR, ubse::obj::executor::AgentFdExportExecutor{}.DoExecute(exportObj));
}

TEST_F(TestUbseMemControllerFdApi, AgentSendFdExportObjFailedTest)
{
    UbseMemFdBorrowExportObj exportObj;
    exportObj.req.name = "test";
    UbseMemDebtNumaInfo numaInfo;
    numaInfo.nodeId = NODE_TWO;
    std::vector<UbseMemDebtNumaInfo> numaInfos;
    numaInfos.emplace_back(numaInfo);
    exportObj.algoResult.exportNumaInfos = numaInfos;
    exportObj.req.requestNodeId = "1";
    exportObj.status.state = UBSE_MEM_EXPORT_DESTROYING;

    election::UbseRoleInfo currentInfo{};
    election::UbseRoleInfo masterInfo{};
    std::shared_ptr<com::UbseComModule> module;
    ExportCallbackCommonSetup(currentInfo, masterInfo, module);
    AgentSendFdExportObjError();
    auto ret = UbseMemFdBorrowExportObjCallback(exportObj);
    EXPECT_EQ(UBSE_OK, ret);
}

TEST_F(TestUbseMemControllerFdApi, UbseMemFdReturnSuccessTest)
{
    MOCKER(WaitInitLedgerSuccess).stubs().will(returnValue(UBSE_OK));
    UbseMemFdBorrowExportObj exportObj;
    UbseMemDebtNumaInfo numaInfo{};
    numaInfo.nodeId = NODE_ONE;
    exportObj.algoResult.exportNumaInfos.push_back(numaInfo);
    UbseMemFdBorrowImportObj importObj;
    importObj.algoResult = exportObj.algoResult;
    std::string name = "test";
    AddToExportObjMap(name, NODE_ONE, exportObj);
    AddToImportObjMap(name, NODE_ONE, importObj);

    UbseMemReturnReq req;
    req.name = name;
    req.importNodeId = NODE_ONE;
    UbseMemOperationResp resp;

    std::shared_ptr<com::UbseComModule> module;
    SendFdImportObjSuccess(module);
    EXPECT_EQ(UBSE_OK, UbseMemFdReturn(req, resp, NODE_ONE));
}

TEST_F(TestUbseMemControllerFdApi, UbseMemFdReturnSendFailedTest)
{
    MOCKER(&BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    UbseMemFdBorrowExportObj exportObj;
    UbseMemDebtNumaInfo numaInfo{};
    numaInfo.nodeId = NODE_ONE;
    exportObj.algoResult.exportNumaInfos.push_back(numaInfo);
    UbseMemFdBorrowImportObj importObj;
    importObj.algoResult = exportObj.algoResult;
    std::string name = "test";
    AddToExportObjMap(name, NODE_ONE, exportObj);
    AddToImportObjMap(name, NODE_ONE, importObj);

    UbseMemReturnReq req;
    req.name = name;
    req.importNodeId = NODE_ONE;
    UbseMemOperationResp resp;

    std::shared_ptr<com::UbseComModule> module;
    BuildOperationSuccessMock(module);
    EXPECT_EQ(UBSE_OK, UbseMemFdReturn(req, resp, NODE_ONE));
}

TEST_F(TestUbseMemControllerFdApi, UbseMemFdReturnNotExistTest)
{
    MOCKER(&BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    UbseMemReturnReq req;
    UbseMemOperationResp resp;
    std::shared_ptr<com::UbseComModule> module;
    BuildOperationSuccessMock(module);
    EXPECT_EQ(UBSE_OK, UbseMemFdReturn(req, resp, NODE_ONE));
}

TEST_F(TestUbseMemControllerFdApi, UbseMemFdReturnRejectsExportWithoutNumaInfo)
{
    MOCKER(WaitInitLedgerSuccess).stubs().will(returnValue(UBSE_OK));
    MOCKER(SendObj<UbseMemFdBorrowExportObj>).expects(never());
    MOCKER(&BuildOperationRespWhenFail)
        .expects(once())
        .will(invoke(+[](UbseMemOperationResp&, const std::string&, const std::string&, std::string, uint32_t errorCode,
                         MemOperationType type) -> uint32_t {
            EXPECT_EQ(UBSE_ERR_INTERNAL, errorCode);
            EXPECT_EQ(MemOperationType::FD_RETURN, type);
            return UBSE_OK;
        }));
    UbseMemFdBorrowExportObj exportObj{};
    exportObj.req.name = "fd_return_missing_export_info";
    exportObj.req.importNodeId = NODE_ONE;
    exportObj.req.requestNodeId = NODE_ONE;
    exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    AddToExportObjMap(exportObj.req.name, NODE_ONE, exportObj);

    UbseMemReturnReq req{};
    req.name = exportObj.req.name;
    req.importNodeId = NODE_ONE;
    req.requestNodeId = NODE_ONE;
    UbseMemOperationResp resp{};
    EXPECT_EQ(UBSE_OK, UbseMemFdReturn(req, resp, NODE_ONE));
}

TEST_F(TestUbseMemControllerFdApi, UbseMemFdReturnCheckPermissionFailedTest)
{
    MOCKER(&BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    UbseMemFdBorrowExportObj exportObj;
    UbseMemDebtNumaInfo numaInfo;
    numaInfo.nodeId = NODE_TWO;
    exportObj.algoResult.exportNumaInfos.push_back(numaInfo);
    UbseMemFdBorrowImportObj importObj;
    std::string name = "test";
    AddToExportObjMap(name, NODE_ONE, exportObj);
    AddToImportObjMap(name, NODE_ONE, importObj);

    UbseMemReturnReq req;
    req.name = name;
    req.importNodeId = NODE_ONE;
    UbseUdsInfo udsInfo{.uid = 1000, .gid = 1000, .pid = 1000, .username = "ubsmd"};
    req.udsInfo = udsInfo;
    UbseMemOperationResp resp;
    std::shared_ptr<com::UbseComModule> module;
    BuildOperationSuccessMock(module);
    EXPECT_EQ(UBSE_OK, UbseMemFdReturn(req, resp, NODE_ONE));
}

TEST_F(TestUbseMemControllerFdApi, UbseMemFdReturnImportNotExistTest)
{
    MOCKER(&BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    UbseMemFdBorrowExportObj exportObj;
    UbseMemDebtNumaInfo numaInfo;
    numaInfo.nodeId = NODE_TWO;
    exportObj.algoResult.exportNumaInfos.push_back(numaInfo);
    exportObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
    std::string name = "test";
    AddToExportObjMap(name, NODE_ONE, exportObj);

    UbseMemReturnReq req;
    req.name = name;
    req.importNodeId = NODE_ONE;
    UbseMemOperationResp resp;

    std::shared_ptr<com::UbseComModule> module;
    BuildOperationSuccessMock(module);
    EXPECT_EQ(UBSE_OK, UbseMemFdReturn(req, resp, NODE_ONE));

    exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    AddToExportObjMap(name, NODE_ONE, exportObj);
    SendFdExportObjSuccess(module);

    EXPECT_EQ(UBSE_OK, UbseMemFdReturn(req, resp, NODE_ONE));
}

TEST_F(TestUbseMemControllerFdApi, UbseMemFdReturnExistTest)
{
    MOCKER(&BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    UbseMemFdBorrowExportObj exportObj;
    UbseMemDebtNumaInfo numaInfo;
    numaInfo.nodeId = NODE_TWO;
    exportObj.algoResult.exportNumaInfos.push_back(numaInfo);
    UbseMemFdBorrowImportObj importObj;
    importObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
    std::string name = "test";
    AddToExportObjMap(name, NODE_ONE, exportObj);
    AddToImportObjMap(name, NODE_ONE, importObj);

    UbseMemReturnReq req;
    req.name = name;
    req.importNodeId = NODE_ONE;
    UbseMemOperationResp resp;
    std::shared_ptr<com::UbseComModule> module;
    BuildOperationSuccessMock(module);

    EXPECT_EQ(UBSE_OK, UbseMemFdReturn(req, resp, NODE_ONE));

    importObj.status.state = UBSE_MEM_IMPORT_DESTROYED;
    exportObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
    AddToExportObjMap(name, NODE_ONE, exportObj);
    AddToImportObjMap(name, NODE_ONE, importObj);
    EXPECT_EQ(UBSE_OK, UbseMemFdReturn(req, resp, NODE_ONE));

    exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    AddToExportObjMap(name, NODE_ONE, exportObj);
    SendFdExportObjSuccess(module);
    EXPECT_EQ(UBSE_OK, UbseMemFdReturn(req, resp, NODE_ONE));
}

TEST_F(TestUbseMemControllerFdApi, UbseMemFdPermissionSuccessTest)
{
    UbseMemFdBorrowImportObj importObj;
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    std::string name = "test";
    AddToImportObjMap(name, NODE_ONE, importObj);

    UbseMemFdPermissionReq req;
    req.name = name;
    req.requestNodeId = NODE_ONE;
    std::shared_ptr<com::UbseComModule> module = std::make_shared<com::UbseComModule>();
    MOCKER_CPP(&context::UbseContext::GetModule<com::UbseComModule>).stubs().will(returnValue(module));
    const auto func = &com::UbseComModule::RpcSend<mem::controller::message::UbseMemFdBorrowImportobjSimpoPtr,
                                                   UbseMemOperationRespSimpoPtr>;
    MOCKER_CPP(func).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
    EXPECT_EQ(UBSE_OK, UbseMemFdPermission(req, NODE_ONE));
}

TEST_F(TestUbseMemControllerFdApi, UbseMemFdPermissionTest)
{
    std::string name = "fd_test";
    const uint32_t UBS_ENGINE_ERR_NOT_EXIST = 1007;
    const uint32_t UBS_ENGINE_ERR_AUTH_FAILED = 1003;
    const uint32_t UBS_ENGINE_ERR_INTERNAL = 1005;
    UbseMemFdPermissionReq req;
    req.name = name;
    req.requestNodeId = NODE_ONE;
    uint32_t ret = UbseMemFdPermission(req, NODE_ONE);
    EXPECT_EQ(UBS_ENGINE_ERR_NOT_EXIST, ret);

    UbseMemFdBorrowImportObj importObj;
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    AddToImportObjMap(name, NODE_ONE, importObj);

    std::shared_ptr<com::UbseComModule> module = std::make_shared<com::UbseComModule>();
    MOCKER_CPP(&context::UbseContext::GetModule<com::UbseComModule>).stubs().will(returnValue(module));
    const auto func = &com::UbseComModule::RpcSend<mem::controller::message::UbseMemFdBorrowImportobjSimpoPtr,
                                                   UbseMemOperationRespSimpoPtr>;
    MOCKER_CPP(func).stubs().will(returnValue(UBSE_ERROR));
    ret = UbseMemFdPermission(req, NODE_ONE);
    EXPECT_EQ(UBS_ENGINE_ERR_INTERNAL, ret);

    UbseUdsInfo udsInfo{.uid = 1000, .gid = 1000, .pid = 1000, .username = "ubsmd"};
    req.udsInfo = udsInfo;
    ret = UbseMemFdPermission(req, NODE_ONE);
    EXPECT_EQ(UBS_ENGINE_ERR_AUTH_FAILED, ret);
}

TEST_F(TestUbseMemControllerFdApi, UbseMemFdBorrowImportObjForPermissionCallbackTest)
{
    UbseMemDebtNumaInfo numaInfo;
    numaInfo.nodeId = NODE_TWO;
    std::vector<UbseMemDebtNumaInfo> numaInfos;
    numaInfos.emplace_back(numaInfo);
    UbseMemFdBorrowImportObj importObj;
    importObj.req.name = "test";
    importObj.req.importNodeId = NODE_ONE;
    importObj.req.size = 1024;
    numaInfos.emplace_back(numaInfo);
    importObj.algoResult.importNumaInfos = numaInfos;
    importObj.algoResult.exportNumaInfos = numaInfos;
    UbseRoleInfo master;
    MOCKER_CPP(&election::UbseGetMasterInfo).stubs().with(outBound(master)).will(returnValue(UBSE_OK));
    MOCKER(&context::UbseContext::GetModule<UbseMmiModule>)
        .stubs()
        .will(returnValue(std::make_shared<UbseMmiModule>()));
    MOCKER(&UbseMmiModule::UbseMemFdImportExecutor).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(UbseMemFdBorrowImportObjForPermissionCallback(importObj), UBSE_OK);
}

TEST_F(TestUbseMemControllerFdApi, FdImportRunningCallback)
{
    UbseMemDebtNumaInfo numaInfo;
    numaInfo.nodeId = NODE_TWO;
    std::vector<UbseMemDebtNumaInfo> numaInfos;
    numaInfos.emplace_back(numaInfo);
    UbseMemFdBorrowImportObj importObj;
    importObj.req.name = "test";
    importObj.req.importNodeId = NODE_ONE;
    numaInfos.emplace_back(numaInfo);
    importObj.algoResult.importNumaInfos = numaInfos;
    importObj.algoResult.exportNumaInfos = numaInfos;
    importObj.status.state = UBSE_MEM_IMPORT_RUNNING;
    UbseRoleInfo currentInfo{};
    currentInfo.nodeId = NODE_ONE;
    MOCKER(UbseGetCurrentNodeInfo).stubs().with(outBound(currentInfo)).will(returnValue(UBSE_OK));
    MOCKER_CPP(&MemDecoderUtils::GetChipAndDieId).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&MemDecoderUtils::GetChipAndDieId).stubs().will(returnValue(UBSE_OK));
    auto ret = UbseMemFdBorrowImportObjCallback(importObj);
    EXPECT_EQ(UBSE_ERROR_NULLPTR, ret);
}

TEST_F(TestUbseMemControllerFdApi, UbseMemFdBorrowExportObjCallbackAgentHighSafe)
{
    UbseMemFdBorrowExportObj exportObj;
    exportObj.req.name = "test";
    UbseMemDebtNumaInfo numaInfo;
    numaInfo.nodeId = "0";
    std::vector<UbseMemDebtNumaInfo> numaInfos;
    numaInfos.emplace_back(numaInfo);
    exportObj.algoResult.exportNumaInfos = numaInfos;
    exportObj.req.requestNodeId = "1";
    UbseRoleInfo currentInfo{};
    currentInfo.nodeId = "0";
    exportObj.status.state = UBSE_MEM_EXPORT_RUNNING;
    MOCKER(UbseGetCurrentNodeInfo).stubs().with(outBound(currentInfo)).will(returnValue(UBSE_OK));
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(std::make_shared<UbseComModule>()));
    const auto func1 = &UbseComModule::RpcSend<UbseMemFdBorrowExportobjSimpoPtr, UbseBaseMessagePtr>;
    MOCKER(func1).stubs().will(returnValue(UBSE_OK));
    MOCKER(&context::UbseContext::GetModule<UbseMmiModule>)
        .stubs()
        .will(returnValue(std::make_shared<UbseMmiModule>()));
    MOCKER(&UbseMmiModule::UbseMemFdExportExecutor).stubs().will(returnValue(UBSE_OK));
    MOCKER(IsHighSafety).stubs().will(returnValue(true));
    auto ret = UbseMemFdBorrowExportObjCallback(exportObj);
    EXPECT_EQ(UBSE_OK, ret);
    EXPECT_EQ(UBSE_OK, exportObj.errorCode);
    UbseMemObmmInfo obmmInfo;
    exportObj.status.exportObmmInfo.push_back(obmmInfo);
    ret = UbseMemFdBorrowExportObjCallback(exportObj);
    EXPECT_EQ(UBSE_OK, ret);
}

namespace {
constexpr uint32_t DECODER_TEST_CHIP_ID = 1;
constexpr uint32_t DECODER_TEST_CARD_ID = 2;
constexpr uint32_t DECODER_TEST_MAR_ID = 1;
constexpr uint64_t DECODER_TEST_DECODER_HANDLE = 0x1234;
constexpr uint64_t DECODER_TEST_UNIMPORT_HANDLE = 0x5678;

struct DecoderLedgerSnapshot {
    bool mmiInvoked = false;
    bool found = false;
    UbseMemState state = UBSE_MEM_IMPORT_DESTROYED;
    uint64_t handle = 0;
    UbseResult cycleCheckRet = UBSE_ERROR;
};

DecoderLedgerSnapshot g_decoderSnapshot{};

void CaptureDecoderFdImportLedger(const std::string& name)
{
    g_decoderSnapshot.mmiInvoked = true;
    auto stored = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowImportObj>().GetResource(NODE_ONE, name);
    if (stored != nullptr) {
        g_decoderSnapshot.found = true;
        g_decoderSnapshot.state = stored->status.state;
        g_decoderSnapshot.handle = stored->status.decoderResult.empty() ? 0 : stored->status.decoderResult[0].handle;
    }
}

UbseMemFdBorrowImportObj BuildDecoderFdImportObj(const std::string& name, UbseMemState state, uint64_t requestId)
{
    UbseMemFdBorrowImportObj obj{};
    obj.req.name = name;
    obj.req.importNodeId = obj.req.requestNodeId = NODE_ONE;
    obj.req.requestId = requestId;
    obj.req.size = 1024;
    obj.req.ubseMemPrivData.cacheableFlag = 1;
    UbseMemDebtNumaInfo numaInfo{.nodeId = NODE_TWO, .socketId = 0};
    obj.algoResult.exportNumaInfos.push_back(numaInfo);
    obj.algoResult.importNumaInfos.push_back(numaInfo);
    obj.status.state = state;
    obj.status.expectState = (state == UBSE_MEM_IMPORT_RUNNING) ? UBSE_MEM_IMPORT_SUCCESS : UBSE_MEM_IMPORT_DESTROYED;
    return obj;
}

struct FdDecoderScope {
    election::UbseRoleInfo nodeRole{};

    FdDecoderScope()
    {
        GlobalMockObject::verify();
        UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
        g_decoderSnapshot = {};
        nodeRole.nodeId = NODE_ONE;
        MOCKER_CPP(&election::UbseGetMasterInfo).stubs().with(outBound(nodeRole)).will(returnValue(UBSE_OK));
        MOCKER(election::UbseGetCurrentNodeInfo).stubs().with(outBound(nodeRole)).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(std::make_shared<UbseComModule>()));
        const auto sendFunc = &UbseComModule::RpcSend<UbseMemFdBorrowImportobjSimpoPtr, UbseBaseMessagePtr>;
        MOCKER_CPP(sendFunc).stubs().will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseContext::GetModule<UbseMmiModule>).stubs().will(returnValue(std::make_shared<UbseMmiModule>()));
        nodeController::UbseNodeInfo nodeInfo{};
        nodeInfo.nodeId = NODE_ONE;
        auto& cpuInfo = nodeInfo.cpuInfos[{NODE_ONE, DECODER_TEST_CHIP_ID}];
        cpuInfo.socketId = 0;
        cpuInfo.chipId = std::to_string(DECODER_TEST_CHIP_ID);
        cpuInfo.cardId = std::to_string(DECODER_TEST_CARD_ID);
        MOCKER(&nodeController::UbseNodeController::GetCurNode).stubs().will(returnValue(nodeInfo));
    }

    auto Stored(const std::string& name)
    {
        return UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowImportObj>().GetResource(NODE_ONE, name);
    }

    void ExpectSnapshot(UbseMemState state, uint64_t handle)
    {
        EXPECT_TRUE(g_decoderSnapshot.mmiInvoked && g_decoderSnapshot.found);
        EXPECT_EQ(state, g_decoderSnapshot.state);
        EXPECT_EQ(handle, g_decoderSnapshot.handle);
    }
};

uint32_t AddTestDecoderEntry(const std::pair<uint32_t, uint32_t>&, const std::vector<UbseMemObmmInfo>&,
                             const ImportDecoderParam&, UbseMemImportStatus& status)
{
    auto& res = status.decoderResult.emplace_back();
    res.marId = DECODER_TEST_MAR_ID;
    res.handle = DECODER_TEST_DECODER_HANDLE;
    res.valid = true;
    return UBSE_OK;
}
} // namespace

TEST_F(TestUbseMemControllerFdApi, FdImportStagesDecoderResultAndCleansUpOnFailure)
{
    {
        FdDecoderScope scope;
        MOCKER(&nodeController::UbseNodeController::GetCurrentNodeId).stubs().will(returnValue(NODE_ONE));
        MOCKER(ImportToAddDecoderEntry).expects(once()).will(invoke(AddTestDecoderEntry));
        MOCKER(MemDecoderUtils::GetAllHandles)
            .expects(once())
            .will(invoke(+[](uint8_t, DecoderLocTohandleValueMap& handleValues) -> UbseResult {
                service::mem::DecoderEntryLoc loc{DECODER_TEST_CHIP_ID, DECODER_TEST_CARD_ID, DECODER_TEST_MAR_ID, 0};
                handleValues[loc].emplace_back().handle = DECODER_TEST_DECODER_HANDLE;
                return UBSE_OK;
            }));
        MOCKER(lcne::UbseLcneDecoderEntry::DeleteDecoderEntry).expects(never());
        MOCKER(&UbseMmiModule::UbseMemFdImportExecutor)
            .expects(once())
            .will(invoke(+[](UbseMmiModule*, UbseMemFdBorrowImportObj& obj) -> uint32_t {
                CaptureDecoderFdImportLedger(obj.req.name);
                g_decoderSnapshot.cycleCheckRet = ubse::mem::controller::CycleCheckDecoderHandle();
                return UBSE_OK;
            }));

        auto obj = BuildDecoderFdImportObj("fd_decoder_staged_cycle_check", UBSE_MEM_IMPORT_RUNNING, 101);
        EXPECT_EQ(UBSE_OK, UbseMemFdBorrowImportObjCallback(obj));
        scope.ExpectSnapshot(UBSE_MEM_IMPORT_RUNNING, DECODER_TEST_DECODER_HANDLE);
        EXPECT_EQ(UBSE_OK, g_decoderSnapshot.cycleCheckRet);
        auto stored = scope.Stored(obj.req.name);
        ASSERT_NE(nullptr, stored);
        EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, stored->status.state);
        ASSERT_EQ(1U, stored->status.decoderResult.size());
        EXPECT_EQ(DECODER_TEST_DECODER_HANDLE, stored->status.decoderResult[0].handle);
    }
    {
        FdDecoderScope scope;
        MOCKER(ImportToAddDecoderEntry).expects(once()).will(returnValue(UBSE_ERROR));
        MOCKER(UnimportToDelDecoderEntry).expects(once());
        MOCKER(&UbseMmiModule::UbseMemFdImportExecutor).expects(never());
        auto obj = BuildDecoderFdImportObj("fd_decoder_failure", UBSE_MEM_IMPORT_RUNNING, 102);
        EXPECT_EQ(UBSE_OK, UbseMemFdBorrowImportObjCallback(obj));
        EXPECT_EQ(nullptr, scope.Stored(obj.req.name));
    }
    {
        FdDecoderScope scope;
        MOCKER(ImportToAddDecoderEntry).expects(once()).will(invoke(AddTestDecoderEntry));
        MOCKER(UnimportToDelDecoderEntry).expects(once());
        MOCKER(&UbseMmiModule::UbseMemFdImportExecutor)
            .expects(once())
            .will(invoke(+[](UbseMmiModule*, UbseMemFdBorrowImportObj& obj) -> uint32_t {
                CaptureDecoderFdImportLedger(obj.req.name);
                return UBSE_ERROR;
            }));
        auto obj = BuildDecoderFdImportObj("fd_decoder_mmi_failure", UBSE_MEM_IMPORT_RUNNING, 103);
        EXPECT_EQ(UBSE_OK, UbseMemFdBorrowImportObjCallback(obj));
        scope.ExpectSnapshot(UBSE_MEM_IMPORT_RUNNING, DECODER_TEST_DECODER_HANDLE);
        EXPECT_EQ(nullptr, scope.Stored(obj.req.name));
    }
}

TEST_F(TestUbseMemControllerFdApi, FdUnImportTransitionsDestroyingAndHandlesRollbackOrErase)
{
    auto seedDestroy = [](const std::string& name, uint64_t importId, uint64_t destroyId) {
        auto existing = BuildDecoderFdImportObj(name, UBSE_MEM_IMPORT_SUCCESS, importId);
        existing.status.expectState = UBSE_MEM_IMPORT_SUCCESS;
        auto& res = existing.status.decoderResult.emplace_back();
        res.marId = DECODER_TEST_MAR_ID;
        res.handle = DECODER_TEST_UNIMPORT_HANDLE;
        res.valid = true;
        AddToImportObjMap(name, NODE_ONE, existing);
        auto destroyReq = BuildDecoderFdImportObj(name, UBSE_MEM_IMPORT_DESTROYING, destroyId);
        destroyReq.status.decoderResult = existing.status.decoderResult;
        return destroyReq;
    };

    {
        FdDecoderScope scope;
        const std::string name = "fd_decoder_unimport_fail_rollback";
        auto destroyReq = seedDestroy(name, 104, 105);
        destroyReq.returnReq.requestNodeId = NODE_TWO;
        destroyReq.returnReq.requestId = 105;
        MOCKER(&UbseMmiModule::UbseMemFdUnImportExecutor)
            .expects(once())
            .will(invoke(+[](UbseMmiModule*, const UbseMemFdBorrowImportObj& obj) -> uint32_t {
                CaptureDecoderFdImportLedger(obj.req.name);
                return UBSE_ERROR;
            }));
        MOCKER(UnimportToDelDecoderEntry).expects(never());
        MOCKER(SendObj<UbseMemFdBorrowImportObj>)
            .expects(once())
            .will(invoke(+[](const std::string&, const UbseMemFdBorrowImportObj& obj, bool isMaster) -> UbseResult {
                EXPECT_FALSE(isMaster);
                EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, obj.status.state);
                EXPECT_EQ(UBSE_MEM_IMPORT_DESTROYED, obj.status.expectState);
                EXPECT_EQ(NODE_TWO, obj.returnReq.requestNodeId);
                EXPECT_EQ(105U, obj.returnReq.requestId);
                EXPECT_EQ(UBSE_ERROR, obj.errorCode);
                return UBSE_OK;
            }));
        EXPECT_EQ(UBSE_OK, UbseMemFdBorrowImportObjCallback(destroyReq));
        scope.ExpectSnapshot(UBSE_MEM_IMPORT_DESTROYING, DECODER_TEST_UNIMPORT_HANDLE);
        auto afterFail = scope.Stored(name);
        ASSERT_NE(nullptr, afterFail);
        EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, afterFail->status.state);
        EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, afterFail->status.expectState);
        EXPECT_TRUE(afterFail->returnReq.requestNodeId.empty());
        EXPECT_EQ(0U, afterFail->returnReq.requestId);
        EXPECT_EQ(UBSE_OK, afterFail->errorCode);
        ASSERT_EQ(1U, afterFail->status.decoderResult.size());
        EXPECT_EQ(DECODER_TEST_UNIMPORT_HANDLE, afterFail->status.decoderResult[0].handle);
    }
    {
        FdDecoderScope scope;
        const std::string name = "fd_decoder_unimport_success_erase";
        auto destroyReq = seedDestroy(name, 106, 107);
        MOCKER(&UbseMmiModule::UbseMemFdUnImportExecutor)
            .expects(once())
            .will(invoke(+[](UbseMmiModule*, const UbseMemFdBorrowImportObj& obj) -> uint32_t {
                CaptureDecoderFdImportLedger(obj.req.name);
                return UBSE_OK;
            }));
        MOCKER(UnimportToDelDecoderEntry).expects(once());
        EXPECT_EQ(UBSE_OK, UbseMemFdBorrowImportObjCallback(destroyReq));
        scope.ExpectSnapshot(UBSE_MEM_IMPORT_DESTROYING, DECODER_TEST_UNIMPORT_HANDLE);
        EXPECT_EQ(nullptr, scope.Stored(name));
    }
}

TEST_F(TestUbseMemControllerFdApi, ClosFdReturnSingleImportResidualAllowsExporterAndRejectsEmptyNode)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    const std::string name = "fd_single_import_residual_exporter";
    UbseGlobalLedgerSummaryItem importItem{};
    importItem.name = name;
    importItem.importNodeId = NODE_ONE;
    importItem.state = UBSE_MEM_IMPORT_SUCCESS;
    importItem.userInfo.uid = 1000;
    importItem.userInfo.username = "alice";
    importItem.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = NODE_TWO});
    store.PutNodeFdImportItem(NODE_ONE, importItem);

    UbseMemReturnReq req{};
    req.name = name;
    req.importNodeId = NODE_ONE;
    req.requestNodeId = NODE_TWO;
    req.requestId = 601;
    req.udsInfo.uid = 1000;
    req.udsInfo.username = "alice";

    UbseMemFdBorrowImportObj fullImportObj{};
    fullImportObj.req.name = name;
    fullImportObj.req.importNodeId = NODE_ONE;
    fullImportObj.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = NODE_TWO});
    fullImportObj.algoResult.importNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = NODE_ONE});

    std::string masterId = "master-node";
    MOCKER(IsMemBorrowFeatureSupported).stubs().will(returnValue(true));
    MOCKER(election::UbseGetMasterNodeId).stubs().with(outBound(masterId)).will(returnValue(UBSE_OK));
    MOCKER(WaitInitLedgerSuccess).expects(once()).will(returnValue(UBSE_OK));
    MOCKER(QueryFdImport).expects(once()).with(any(), outBound(fullImportObj), eq(true)).will(returnValue(UBSE_OK));
    MOCKER(ForwardFdImportObjToCascade).expects(once()).will(returnValue(UBSE_OK));

    UbseMemOperationResp resp{};
    EXPECT_EQ(UBSE_OK, UbseMemFdReturnClos(req, resp, NODE_TWO));
    UbseGlobalLedgerSummaryItem updated{};
    ASSERT_EQ(UBSE_OK, store.GetFdImportItem(name, NODE_ONE, updated));
    EXPECT_EQ(UBSE_MEM_IMPORT_DESTROYING, updated.state);

    GlobalMockObject::verify();
    store.Clear();
    importItem.exportNumaInfos.clear();
    store.PutNodeFdImportItem(NODE_ONE, importItem);
    req.requestNodeId = NODE_ONE;
    req.requestId = 603;
    MOCKER(IsMemBorrowFeatureSupported).stubs().will(returnValue(true));
    MOCKER(BorrowFailedAdvice).stubs();
    MOCKER(election::UbseGetMasterNodeId).expects(never());
    MOCKER(QueryFdImport).expects(never());
    MOCKER(ForwardFdImportObjToCascade).expects(never());
    MOCKER(BuildOperationRespWhenFail)
        .expects(once())
        .will(invoke(+[](UbseMemOperationResp&, const std::string&, const std::string&, std::string, uint32_t errorCode,
                         MemOperationType type) -> uint32_t {
            EXPECT_EQ(UBSE_ERR_AUTH_FAILED, errorCode);
            EXPECT_EQ(MemOperationType::FD_RETURN, type);
            return errorCode;
        }));
    EXPECT_EQ(UBSE_ERR_AUTH_FAILED, UbseMemFdReturnClos(req, resp, ""));
}

} // namespace ubse::mem_controller::fd::ut
