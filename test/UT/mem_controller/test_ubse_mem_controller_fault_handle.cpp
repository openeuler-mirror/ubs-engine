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

#include "test_ubse_mem_controller_fault_handle.h"

#include <atomic>
#include <condition_variable>
#include <future>
#include <mockcpp/mockcpp.hpp>
#include <thread>
#include <type_traits>
#include "ubse_api_server_module.h"
#include "ubse_com_module.h"
#include "ubse_conf_module.h"
#include "ubse_context.h"
#include "ubse_election.h"
#include "ubse_error.h"
#include "ubse_event.h"
#include "ubse_mem_controller_api.h"
#include "ubse_mem_controller_fault_handle.h"
#include "ubse_mem_controller_fd_api.h"
#include "ubse_mem_controller_helper.h"
#include "ubse_mem_debt_info_query.h"
#include "ubse_mem_debt_ledger.h"
#include "ubse_mem_global_ledger_summary_store.h"
#include "ubse_mem_share_store.h"
#include "ubse_mem_single_import_message.h"
#include "ubse_node_static_info_mgr.h"
#include "ubse_ras.h"
#include "ubse_serial_util.h"
#include "ubse_thread_pool_module.h"
#include "ubse_timer.h"
#include "message/ubse_mem_controller_def_simpo.h"
#include "ubse_mem_controller_common_api.hpp"
#include "ubse_mem_controller_fault_handle.cpp"

namespace ubse::mem_controller::ut {
using namespace ubse::ras;
using namespace ubse::mem::controller;
using namespace ubse::config;
using namespace ubse::context;
using namespace ubse::election;
using namespace ubse::serial;
using namespace ubse::event;
using namespace ubse::mem::def;
using namespace ubse::mem::controller::debt;
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::task_executor;
using namespace ubse::nodeMgr;

// Mock IsHierarchicalMode: true=双层选主, false=非双层
// GetRootIpList 返回 vector<string> 可直接 mock；GetAllNodesStoredByGroup 返回
// unordered_map<uint16_t, vector<UbseNodeStaticInfo>>，因 UbseNodeStaticInfo 无 operator==，
// mockcpp 无法 mock，改用 SetNodes 设置真实数据（按 groupId 组织）
static void MockHierarchicalMode(bool hierarchical)
{
    if (hierarchical) {
        std::vector<std::string> emptyRoots;
        MOCKER_CPP(ubse::nodeMgr::GetRootIpList).stubs().will(returnValue(emptyRoots));
        std::vector<UbseNodeStaticInfo> nodes;
        UbseNodeStaticInfo n1;
        n1.nodeId = "ut_hier_node1";
        n1.groupId = 1;
        UbseNodeStaticInfo n2;
        n2.nodeId = "ut_hier_node2";
        n2.groupId = 2;
        nodes.push_back(n1);
        nodes.push_back(n2);
        UbseNodeStaticInfoMgr::GetInstance().SetNodes(nodes);
    } else {
        std::vector<std::string> roots{"10.0.0.1"};
        MOCKER_CPP(ubse::nodeMgr::GetRootIpList).stubs().will(returnValue(roots));
    }
}

static void ResetClosFaultFixtureState();

void TestUbseMemControllerFaultHandle::SetUp()
{
    Test::SetUp();
    ResetClosFaultFixtureState();
    UbseMemFaultManager::ResetClosCleanupForTest();
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    store.ResetAuthorityPolicyForTest();
    store.Clear();
}
void TestUbseMemControllerFaultHandle::TearDown()
{
    UbseMemFaultManager::ResetClosCleanupForTest();
    UbseMemFaultManager::executorPtr = nullptr;
    closCleanupExecutorPtr = nullptr;
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    store.ResetAuthorityPolicyForTest();
    store.Clear();
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    g_pendingFaultEvents.clear();
    g_portDownRecords.clear();
    ResetClosFaultFixtureState();
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestUbseMemControllerFaultHandle, InitMemFaultManager_CreateTaskExecutorFailed)
{
    MOCKER(&UbseMemFaultManager::CreateTaskExecutor).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(UBSE_ERROR, UbseMemFaultManager::InitMemFaultManager());
}

TEST_F(TestUbseMemControllerFaultHandle, InitMemFaultManager_RegisterAlarmFailed)
{
    MOCKER(&UbseMemFaultManager::CreateTaskExecutor).stubs().will(returnValue(UBSE_OK));
    MOCKER(UbseRegRpcService).stubs().will(returnValue(UBSE_OK));
    MOCKER(RegisterAlarmFaultHandler, uint32_t(ALARM_FAULT_TYPE, std::string, AlarmFaultHandler, AlarmHandlerPriority))
        .stubs()
        .will(returnValue(UBSE_ERROR));
    EXPECT_EQ(UBSE_ERROR, UbseMemFaultManager::InitMemFaultManager());
}

TEST_F(TestUbseMemControllerFaultHandle, InitMemFaultManager_SubEventFailed)
{
    MOCKER(&UbseMemFaultManager::CreateTaskExecutor).stubs().will(returnValue(UBSE_OK));
    MOCKER(UbseRegRpcService).stubs().will(returnValue(UBSE_OK));
    MOCKER(RegisterAlarmFaultHandler, uint32_t(ALARM_FAULT_TYPE, std::string, AlarmFaultHandler, AlarmHandlerPriority))
        .stubs()
        .will(returnValue(UBSE_OK));
    MOCKER_CPP(UbseSubEvent).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(UBSE_ERROR, UbseMemFaultManager::InitMemFaultManager());
}

TEST_F(TestUbseMemControllerFaultHandle, InitMemFaultManager_Success)
{
    MOCKER(&UbseMemFaultManager::CreateTaskExecutor).stubs().will(returnValue(UBSE_OK));
    MOCKER(UbseRegRpcService).stubs().will(returnValue(UBSE_OK));
    MOCKER(RegisterAlarmFaultHandler, uint32_t(ALARM_FAULT_TYPE, std::string, AlarmFaultHandler, AlarmHandlerPriority))
        .stubs()
        .will(returnValue(UBSE_OK));
    MOCKER_CPP(UbseSubEvent).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(ubse::timer::UbseTimerHandlerRegister).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::InitMemFaultManager());
}

TEST_F(TestUbseMemControllerFaultHandle, InitMemFaultManager_TimerRegisterFailed)
{
    MOCKER(&UbseMemFaultManager::CreateTaskExecutor).stubs().will(returnValue(UBSE_OK));
    MOCKER(UbseRegRpcService).stubs().will(returnValue(UBSE_OK));
    MOCKER(RegisterAlarmFaultHandler, uint32_t(ALARM_FAULT_TYPE, std::string, AlarmFaultHandler, AlarmHandlerPriority))
        .stubs()
        .will(returnValue(UBSE_OK));
    MOCKER_CPP(UbseSubEvent).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(ubse::timer::UbseTimerHandlerRegister).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(UBSE_ERROR, UbseMemFaultManager::InitMemFaultManager());
}

TEST_F(TestUbseMemControllerFaultHandle, InitMemFaultManager_PortUpDownSubEventFailed)
{
    MOCKER(&UbseMemFaultManager::CreateTaskExecutor).stubs().will(returnValue(UBSE_OK));
    MOCKER(UbseRegRpcService).stubs().will(returnValue(UBSE_OK));
    MOCKER(RegisterAlarmFaultHandler, uint32_t(ALARM_FAULT_TYPE, std::string, AlarmFaultHandler, AlarmHandlerPriority))
        .stubs()
        .will(returnValue(UBSE_OK));
    MOCKER_CPP(UbseSubEvent).stubs().will(returnValue(UBSE_OK)).then(returnValue(UBSE_ERROR));
    EXPECT_EQ(UBSE_ERROR, UbseMemFaultManager::InitMemFaultManager());
}

TEST_F(TestUbseMemControllerFaultHandle, DeInitMemFaultManager_UnRegisterFailed)
{
    MOCKER_CPP(ubse::timer::UbseTimerHandlerUnregister).stubs();
    MOCKER(UnRegisterAlarmFaultHandler).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(UBSE_ERROR, UbseMemFaultManager::DeInitMemFaultManager());
}

TEST_F(TestUbseMemControllerFaultHandle, DeInitMemFaultManager_RemoveTaskExecutorFailed)
{
    MOCKER_CPP(ubse::timer::UbseTimerHandlerUnregister).stubs();
    MOCKER(UnRegisterAlarmFaultHandler).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(ubse::event::UbseUnSubEvent).stubs().will(returnValue(UBSE_OK));
    MOCKER(&UbseMemFaultManager::RemoveTaskExecutor).stubs().will(returnValue(UBSE_ERROR_NULLPTR));
    EXPECT_EQ(UBSE_ERROR_NULLPTR, UbseMemFaultManager::DeInitMemFaultManager());
}

TEST_F(TestUbseMemControllerFaultHandle, DeInitMemFaultManager_Success)
{
    MOCKER_CPP(ubse::timer::UbseTimerHandlerUnregister).stubs();
    MOCKER(UnRegisterAlarmFaultHandler).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(ubse::event::UbseUnSubEvent).stubs().will(returnValue(UBSE_OK));
    MOCKER(&UbseMemFaultManager::RemoveTaskExecutor).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::DeInitMemFaultManager());
}

TEST_F(TestUbseMemControllerFaultHandle, PanicRebootFaultEventHandler_EmptyMessage)
{
    std::string eventId = "UbsePanicAndRebootFaultLocalEvent";
    std::string eventMessage;
    EXPECT_EQ(UbseMemFaultManager::PanicRebootFaultEventHandler(eventId, eventMessage), UBSE_ERROR_INVAL);
}

TEST_F(TestUbseMemControllerFaultHandle, PanicRebootFaultEventHandler_InvalidFormat)
{
    std::string eventId = "UbsePanicAndRebootFaultLocalEvent";
    std::string eventMessage = "invalid_no_underscore";
    EXPECT_NE(UbseMemFaultManager::PanicRebootFaultEventHandler(eventId, eventMessage), UBSE_OK);

    std::string eventMessage2 = "nodeId_invalid_type";
    EXPECT_NE(UbseMemFaultManager::PanicRebootFaultEventHandler(eventId, eventMessage2), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, PanicRebootFaultEventHandler_InvalidFaultType)
{
    std::string eventId = "UbsePanicAndRebootFaultLocalEvent";
    std::string eventMessage = "1_not_a_number";
    EXPECT_NE(UbseMemFaultManager::PanicRebootFaultEventHandler(eventId, eventMessage), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, MemReportWhenExportNodeOnFault_EmptyFaultId)
{
    std::string faultId;
    EXPECT_EQ(UbseMemFaultManager::MemReportWhenExportNodeOnFault(ALARM_MEM_FAULT, faultId), UBSE_ERROR_INVAL);
}

TEST_F(TestUbseMemControllerFaultHandle, MemReportWhenExportNodeOnFault_NullExecutor)
{
    UbseMemFaultManager::executorPtr = nullptr;
    std::string faultId = "1";
    EXPECT_EQ(UbseMemFaultManager::MemReportWhenExportNodeOnFault(ALARM_MEM_FAULT, faultId), UBSE_ERROR_NULLPTR);
}

TEST_F(TestUbseMemControllerFaultHandle, ParseFaultInfo_InvalidJson)
{
    uint64_t memId = 0;
    UbMemFaultType type;
    EXPECT_NE(ParseFaultInfo("not json", memId, type), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, ParseFaultInfo_MissingMemId)
{
    uint64_t memId = 0;
    UbMemFaultType type;
    EXPECT_NE(ParseFaultInfo(R"({"raw_ubus_mem_err_type": 0})", memId, type), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, ParseFaultInfo_MissingFaultType)
{
    uint64_t memId = 0;
    UbMemFaultType type;
    EXPECT_NE(ParseFaultInfo(R"({"memid": 1})", memId, type), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, ParseFaultInfo_ValidJson)
{
    uint64_t memId = 0;
    UbMemFaultType type;
    EXPECT_EQ(ParseFaultInfo(R"({"memid": 100, "raw_ubus_mem_err_type": 0})", memId, type), UBSE_OK);
    EXPECT_EQ(memId, 100);
    EXPECT_EQ(type, UB_MEM_ATOMIC_DATA_ERR);
}

TEST_F(TestUbseMemControllerFaultHandle, FindNameByMemIdInImportObj_GetNodeIdFailed)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(returnValue(UBSE_ERROR));
    uint64_t memId = 1;
    std::string memName;
    std::string memType;
    UbseUdsInfo udsInfo;
    uint64_t handleId = 0;
    EXPECT_NE(FindNameByMemIdInImportObj(memId, memName, memType, udsInfo, handleId), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, FindNameByMemIdInImportObj_FoundInShareImport)
{
    UbseRoleInfo roleInfo("1", "master");
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(roleInfo)).will(returnValue(UBSE_OK));

    UbseMemShareBorrowImportObj shareImportObj{};
    shareImportObj.req.name = "shareTest";
    shareImportObj.importNodeId = "1";
    shareImportObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    shareImportObj.status.importResults.emplace_back(UbseMemImportResult{.memId = 100});
    UbseMemDebtNumaInfo exportNmaInfo{.nodeId = "2", .socketId = 0, .numaId = 0, .size = 128};
    shareImportObj.algoResult.exportNumaInfos.emplace_back(exportNmaInfo);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowImportObj>().PutResource("1", "shareTest",
                                                                                           shareImportObj);

    uint64_t memId = 100;
    std::string memName;
    std::string memType;
    UbseUdsInfo udsInfo;
    uint64_t handleId = 0;
    EXPECT_EQ(FindNameByMemIdInImportObj(memId, memName, memType, udsInfo, handleId), UBSE_OK);
    EXPECT_EQ(memName, "shareTest");
    EXPECT_EQ(memType, "share");
    EXPECT_EQ(handleId, 100);
}

TEST_F(TestUbseMemControllerFaultHandle, FindNameByMemIdInImportObj_FoundInFdImport)
{
    UbseRoleInfo roleInfo("1", "master");
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(roleInfo)).will(returnValue(UBSE_OK));

    UbseMemFdBorrowImportObj fdImportObj{};
    fdImportObj.req.name = "fdTest";
    fdImportObj.req.importNodeId = "1";
    fdImportObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    fdImportObj.status.importResults.emplace_back(UbseMemImportResult{.memId = 200});
    UbseMemDebtNumaInfo exportNmaInfo{.nodeId = "2", .socketId = 0, .numaId = 0, .size = 128};
    fdImportObj.algoResult.exportNumaInfos.emplace_back(exportNmaInfo);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowImportObj>().PutResource("1", "fdTest", fdImportObj);

    uint64_t memId = 200;
    std::string memName;
    std::string memType;
    UbseUdsInfo udsInfo;
    uint64_t handleId = 0;
    EXPECT_EQ(FindNameByMemIdInImportObj(memId, memName, memType, udsInfo, handleId), UBSE_OK);
    EXPECT_EQ(memName, "fdTest");
    EXPECT_EQ(memType, "fd");
    EXPECT_EQ(handleId, 200);
}

TEST_F(TestUbseMemControllerFaultHandle, FindNameByMemIdInImportObj_NotFound)
{
    UbseRoleInfo roleInfo("1", "master");
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(roleInfo)).will(returnValue(UBSE_OK));

    uint64_t memId = 999;
    std::string memName;
    std::string memType;
    UbseUdsInfo udsInfo;
    uint64_t handleId = 0;
    EXPECT_NE(FindNameByMemIdInImportObj(memId, memName, memType, udsInfo, handleId), UBSE_OK);
    EXPECT_EQ(memType, "unknown");
}

TEST_F(TestUbseMemControllerFaultHandle, SendMemFaultMessageByType_NullExecutor)
{
    UbseMemFaultManager::executorPtr = nullptr;
    UbseUdsInfo udsInfo{};
    EXPECT_EQ(UbseMemFaultManager::SendMemFaultMessageByType("share", 1, "test", udsInfo, UB_MEM_ATOMIC_DATA_ERR),
              UBSE_ERROR_NULLPTR);
}

TEST_F(TestUbseMemControllerFaultHandle, MemFaultHandler_ParseFaultInfoFailed)
{
    EXPECT_NE(UbseMemFaultManager::MemFaultHandler(ALARM_MEM_FAULT, "invalid"), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, MemFaultHandler_FindNameFailed)
{
    UbseRoleInfo roleInfo("1", "master");
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(roleInfo)).will(returnValue(UBSE_OK));
    EXPECT_NE(UbseMemFaultManager::MemFaultHandler(ALARM_MEM_FAULT, R"({"memid": 999, "raw_ubus_mem_err_type": 0})"),
              UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, BmcFaultHandler_NotMaster)
{
    UbseRoleInfo curNodeInfo("1", ELECTION_ROLE_AGENT);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(curNodeInfo)).will(returnValue(UBSE_OK));
    EXPECT_EQ(UbseMemFaultManager::BmcFaultHandler(ALARM_REBOOT_EVENT, "faultNode1"), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, BmcFaultHandler_GetNodeInfoFailed)
{
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(UbseMemFaultManager::BmcFaultHandler(ALARM_REBOOT_EVENT, "faultNode1"), UBSE_ERROR);
}

TEST_F(TestUbseMemControllerFaultHandle, BmcFaultHandler_SendFailed)
{
    UbseRoleInfo curNodeInfo("master", ELECTION_ROLE_MASTER);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(curNodeInfo)).will(returnValue(UBSE_OK));

    std::vector<UbseRoleInfo> roleInfos;
    roleInfos.emplace_back("agent1", ELECTION_ROLE_AGENT);
    MOCKER_CPP(UbseGetAllNodeInfos).stubs().with(outBound(roleInfos)).will(returnValue(UBSE_OK));
    MOCKER_CPP(UbseRpcAsyncSend).stubs().will(returnValue(UBSE_ERROR));

    EXPECT_EQ(UbseMemFaultManager::BmcFaultHandler(ALARM_REBOOT_EVENT, "faultNode1"), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, BmcFaultHandler_DuplicateEvent)
{
    UbseRoleInfo curNodeInfo("master", ELECTION_ROLE_MASTER);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(curNodeInfo)).will(returnValue(UBSE_OK));

    std::vector<UbseRoleInfo> roleInfos;
    roleInfos.emplace_back("agent1", ELECTION_ROLE_AGENT);
    MOCKER_CPP(UbseGetAllNodeInfos).stubs().with(outBound(roleInfos)).will(returnValue(UBSE_OK));
    MOCKER_CPP(UbseRpcAsyncSend).stubs().will(returnValue(UBSE_OK));

    EXPECT_EQ(UbseMemFaultManager::BmcFaultHandler(ALARM_REBOOT_EVENT, "faultNode1"), UBSE_OK);
    EXPECT_EQ(UbseMemFaultManager::BmcFaultHandler(ALARM_REBOOT_EVENT, "faultNode1"), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, BmcFaultHandler_NoNodesAvailable)
{
    UbseRoleInfo curNodeInfo("master", ELECTION_ROLE_MASTER);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(curNodeInfo)).will(returnValue(UBSE_OK));

    std::vector<UbseRoleInfo> roleInfos;
    MOCKER_CPP(UbseGetAllNodeInfos).stubs().with(outBound(roleInfos)).will(returnValue(UBSE_OK));

    EXPECT_EQ(UbseMemFaultManager::BmcFaultHandler(ALARM_REBOOT_EVENT, "faultNode1"), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, BmcFaultHandler_GetAllNodeInfosFailed)
{
    UbseRoleInfo curNodeInfo("master", ELECTION_ROLE_MASTER);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(curNodeInfo)).will(returnValue(UBSE_OK));
    MOCKER_CPP(UbseGetAllNodeInfos).stubs().will(returnValue(UBSE_ERROR));

    EXPECT_EQ(UbseMemFaultManager::BmcFaultHandler(ALARM_REBOOT_EVENT, "faultNode1"), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, FaultDeliverTimerHandler_NullExecutor)
{
    UbseMemFaultManager::executorPtr = nullptr;
    EXPECT_EQ(UbseMemFaultManager::FaultDeliverTimerHandler(), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, FaultDeliverTimerHandler_ProcessesPendingEvents)
{
    UbseMemFaultManager::executorPtr = nullptr;

    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().will(returnValue(UBSE_OK));

    std::vector<UbseRoleInfo> roleInfos;
    roleInfos.emplace_back("agent1", ELECTION_ROLE_AGENT);
    MOCKER_CPP(UbseGetAllNodeInfos).stubs().with(outBound(roleInfos)).will(returnValue(UBSE_OK));
    MOCKER_CPP(UbseRpcAsyncSend).stubs().will(returnValue(UBSE_OK));

    PushFaultEvent("faultNode1", static_cast<uint32_t>(ALARM_REBOOT_EVENT));

    ProcessFaultEvents();

    EXPECT_TRUE(g_pendingFaultEvents.empty());
}

TEST_F(TestUbseMemControllerFaultHandle, FaultAgentsNotifyHandler_DeserializeFailed)
{
    UbseByteBuffer req{.data = nullptr, .len = 0, .freeFunc = nullptr};
    UbseByteBuffer resp{.data = nullptr, .len = 0, .freeFunc = nullptr};

    UbseMemFaultManager::FaultAgentsNotifyHandler(req, resp);
}

TEST_F(TestUbseMemControllerFaultHandle, FaultAgentsNotifyHandler_Success)
{
    std::string faultNodeId = "faultNode1";
    uint32_t faultTypeValue = static_cast<uint32_t>(ALARM_REBOOT_EVENT);

    UbseSerialization output;
    output << faultNodeId << faultTypeValue;
    ASSERT_TRUE(output.Check());

    UbseByteBuffer req{.data = output.GetBuffer(), .len = output.GetLength(), .freeFunc = nullptr};
    UbseByteBuffer resp{.data = nullptr, .len = 0, .freeFunc = nullptr};

    MOCKER(&UbseMemFaultManager::MemReportWhenExportNodeOnFault).stubs().will(returnValue(UBSE_OK));

    UbseMemFaultManager::FaultAgentsNotifyHandler(req, resp);
}

TEST_F(TestUbseMemControllerFaultHandle, SingleImportDebtNotifyHandler_DeserializeFailed)
{
    UbseByteBuffer req{.data = nullptr, .len = 0, .freeFunc = nullptr};
    UbseByteBuffer resp{.data = nullptr, .len = 0, .freeFunc = nullptr};

    UbseMemFaultManager::SingleImportDebtNotifyHandler(req, resp);
}

TEST_F(TestUbseMemControllerFaultHandle, SingleImportDebtNotifyHandler_Success)
{
    ubse::mem::controller::message::UbseMemSingleImportMessage msg;

    ubse::mem::def::ShareHandleInfo shareInfo{};
    shareInfo.name = "shareTest";
    shareInfo.memIds.insert(100);
    shareInfo.udsInfo.uid = 1000;
    shareInfo.udsInfo.gid = 1000;
    shareInfo.udsInfo.pid = 1;

    ubse::mem::def::NumaHandleInfo numaInfo{};
    numaInfo.name = "numaTest";
    numaInfo.numaIds.insert(1);
    numaInfo.udsInfo.uid = 1000;
    numaInfo.udsInfo.gid = 1000;
    numaInfo.udsInfo.pid = 1;

    ubse::mem::def::FdHandleInfo fdInfo{};
    fdInfo.name = "fdTest";
    fdInfo.memIds.insert(300);
    fdInfo.udsInfo.uid = 1000;
    fdInfo.udsInfo.gid = 1000;
    fdInfo.udsInfo.pid = 1;

    ubse::mem::def::ShareHandleInfoVec shareVec;
    ubse::mem::def::NumaHandleInfoVec numaVec;
    ubse::mem::def::FdHandleInfoVec fdVec;

    shareVec.push_back(shareInfo);
    numaVec.push_back(numaInfo);
    fdVec.push_back(fdInfo);

    msg.SetShareHandleInfoVec(shareVec);
    msg.SetNumaHandleInfoVec(numaVec);
    msg.SetFdHandleInfoVec(fdVec);
    msg.Serialize();

    UbseByteBuffer req{.data = msg.SerializedData(), .len = msg.SerializedDataSize(), .freeFunc = [](uint8_t*) -> void {
                       }};
    UbseByteBuffer resp{.data = nullptr, .len = 0, .freeFunc = nullptr};

    using ExecuteFuncType = bool (UbseTaskExecutor::*)(const std::function<void()>&);
    MOCKER(static_cast<ExecuteFuncType>(&UbseTaskExecutor::Execute)).stubs().will(returnValue(true));
    auto mockExecutor = UbseTaskExecutor::Create("test", 1, 1000);
    UbseMemFaultManager::executorPtr = mockExecutor;

    UbseMemFaultManager::SingleImportDebtNotifyHandler(req, resp);
}

TEST_F(TestUbseMemControllerFaultHandle, SingleImportDebtNotifyHandler_NullExecutor)
{
    UbseMemFaultManager::executorPtr = nullptr;

    ubse::mem::controller::message::UbseMemSingleImportMessage msg;

    ubse::mem::def::ShareHandleInfo shareInfo{};
    shareInfo.name = "shareTest";
    shareInfo.memIds.insert(100);
    shareInfo.udsInfo.uid = 1000;
    shareInfo.udsInfo.gid = 1000;
    shareInfo.udsInfo.pid = 1;

    ubse::mem::def::ShareHandleInfoVec shareVec;
    shareVec.push_back(shareInfo);

    msg.SetShareHandleInfoVec(shareVec);
    msg.Serialize();

    UbseByteBuffer req{.data = msg.SerializedData(), .len = msg.SerializedDataSize(), .freeFunc = [](uint8_t*) -> void {
                       }};
    UbseByteBuffer resp{.data = nullptr, .len = 0, .freeFunc = nullptr};

    UbseMemFaultManager::SingleImportDebtNotifyHandler(req, resp);
}

TEST_F(TestUbseMemControllerFaultHandle, ReportSingleImportDebt_EmptyHandles)
{
    ubse::mem::def::ShareHandleInfoVec shareVec;
    ubse::mem::def::NumaHandleInfoVec numaVec;
    ubse::mem::def::FdHandleInfoVec fdVec;

    EXPECT_EQ(UbseMemFaultManager::ReportSingleImportDebt("targetNode1", shareVec, numaVec, fdVec), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, ReportSingleImportDebt_WithHandlesSuccess)
{
    ubse::mem::def::ShareHandleInfoVec shareVec;
    ubse::mem::def::NumaHandleInfoVec numaVec;
    ubse::mem::def::FdHandleInfoVec fdVec;

    ubse::mem::def::ShareHandleInfo shareInfo{};
    shareInfo.name = "shareTest";
    shareInfo.memIds.insert(100);
    shareInfo.udsInfo.uid = 1000;
    shareInfo.udsInfo.gid = 1000;
    shareInfo.udsInfo.pid = 1;
    shareVec.push_back(shareInfo);

    MOCKER_CPP(UbseRpcAsyncSend).stubs().will(returnValue(UBSE_OK));

    EXPECT_EQ(UbseMemFaultManager::ReportSingleImportDebt("targetNode1", shareVec, numaVec, fdVec), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, ReportSingleImportDebt_SendFailed)
{
    ubse::mem::def::ShareHandleInfoVec shareVec;
    ubse::mem::def::NumaHandleInfoVec numaVec;
    ubse::mem::def::FdHandleInfoVec fdVec;

    ubse::mem::def::ShareHandleInfo shareInfo{};
    shareInfo.name = "shareTest";
    shareInfo.memIds.insert(100);
    shareInfo.udsInfo.uid = 1000;
    shareInfo.udsInfo.gid = 1000;
    shareInfo.udsInfo.pid = 1;
    shareVec.push_back(shareInfo);

    MOCKER_CPP(UbseRpcAsyncSend).stubs().will(returnValue(UBSE_ERROR));

    EXPECT_NE(UbseMemFaultManager::ReportSingleImportDebt("targetNode1", shareVec, numaVec, fdVec), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, SubmitMemReportTaskWhenNodeStopsMemoryService_GetNodeIdFailed)
{
    MOCKER_CPP(UbseGetCurrentNodeId).stubs().will(returnValue(UBSE_ERROR));

    SubmitMemReportTaskWhenNodeStopsMemoryService("faultId1");
}

TEST_F(TestUbseMemControllerFaultHandle, SubmitMemReportTaskWhenNodeStopsMemoryService_QueryShareFailed)
{
    MOCKER_CPP(UbseGetCurrentNodeId).stubs().will(returnValue(UBSE_OK));

    MOCKER_CPP(debt::UbseQueryShareImportHandleByExportNodeId).stubs().will(returnValue(UBSE_ERROR));
    MOCKER_CPP(debt::UbseQueryNumaImportHandleByExportNodeId).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(debt::UbseQueryFdImportHandleByExportNodeId).stubs().will(returnValue(UBSE_OK));

    SubmitMemReportTaskWhenNodeStopsMemoryService("faultId1");
}

TEST_F(TestUbseMemControllerFaultHandle, SubmitMemReportTaskWhenNodeStopsMemoryService_QueryNumaFailed)
{
    MOCKER_CPP(UbseGetCurrentNodeId).stubs().will(returnValue(UBSE_OK));

    MOCKER_CPP(debt::UbseQueryShareImportHandleByExportNodeId).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(debt::UbseQueryNumaImportHandleByExportNodeId).stubs().will(returnValue(UBSE_ERROR));
    MOCKER_CPP(debt::UbseQueryFdImportHandleByExportNodeId).stubs().will(returnValue(UBSE_OK));

    SubmitMemReportTaskWhenNodeStopsMemoryService("faultId1");
}

TEST_F(TestUbseMemControllerFaultHandle, SubmitMemReportTaskWhenNodeStopsMemoryService_QueryFdFailed)
{
    MOCKER_CPP(UbseGetCurrentNodeId).stubs().will(returnValue(UBSE_OK));

    MOCKER_CPP(debt::UbseQueryShareImportHandleByExportNodeId).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(debt::UbseQueryNumaImportHandleByExportNodeId).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(debt::UbseQueryFdImportHandleByExportNodeId).stubs().will(returnValue(UBSE_ERROR));

    SubmitMemReportTaskWhenNodeStopsMemoryService("faultId1");
}

TEST_F(TestUbseMemControllerFaultHandle, SubmitMemReportTaskWhenNodeStopsMemoryService_AllSuccess)
{
    MOCKER_CPP(UbseGetCurrentNodeId).stubs().will(returnValue(UBSE_OK));

    MOCKER_CPP(debt::UbseQueryShareImportHandleByExportNodeId).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(debt::UbseQueryNumaImportHandleByExportNodeId).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(debt::UbseQueryFdImportHandleByExportNodeId).stubs().will(returnValue(UBSE_OK));

    SubmitMemReportTaskWhenNodeStopsMemoryService("faultId1");
}

TEST_F(TestUbseMemControllerFaultHandle, SendSingleFaultMemBlockMessage_ApiServerNullptr)
{
    std::shared_ptr<UbseApiServerModule> nullPtr;
    MOCKER(&UbseContext::GetModule<UbseApiServerModule>).stubs().will(returnValue(nullPtr));

    UbseMemFault fault{.memName = "testMem", .handleId = 100, .type = UbseIpcMemFaultType::UB_MEM_ATOMIC_DATA_ERR};
    UbseUdsInfo udsInfo{.uid = 1000, .gid = 1000, .pid = 1};

    auto result =
        SendSingleFaultMemBlockMessage<UBSE_LONGLINK_FAULT_SHM, UBSE_LONG_LINK_REGISTER>("share", fault, udsInfo);
    EXPECT_NE(result, UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, SendSingleFaultMemBlockMessage_SerializeFailed)
{
    auto apiServerPtr = std::make_shared<UbseApiServerModule>();
    MOCKER(&UbseContext::GetModule<UbseApiServerModule>).stubs().will(returnValue(apiServerPtr));
    MOCKER(SerializeMemFault).stubs().will(returnValue(UBSE_ERROR_SERIALIZE_FAILED));

    UbseMemFault fault{.memName = "testMem", .handleId = 100, .type = UbseIpcMemFaultType::UB_MEM_ATOMIC_DATA_ERR};
    UbseUdsInfo udsInfo{.uid = 1000, .gid = 1000, .pid = 1};

    auto result =
        SendSingleFaultMemBlockMessage<UBSE_LONGLINK_FAULT_SHM, UBSE_LONG_LINK_REGISTER>("share", fault, udsInfo);
    EXPECT_NE(result, UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, MemFaultHandler_SuccessShareType)
{
    UbseRoleInfo roleInfo("1", "master");
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(roleInfo)).will(returnValue(UBSE_OK));

    UbseMemShareBorrowImportObj shareImportObj{};
    shareImportObj.req.name = "shareTest";
    shareImportObj.importNodeId = "1";
    shareImportObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    shareImportObj.status.importResults.emplace_back(UbseMemImportResult{.memId = 100});
    shareImportObj.req.udsInfo.uid = 1000;
    shareImportObj.req.udsInfo.gid = 1000;
    shareImportObj.req.udsInfo.pid = 1;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowImportObj>().PutResource("1", "shareTest",
                                                                                           shareImportObj);

    using ExecuteFuncType = bool (UbseTaskExecutor::*)(const std::function<void()>&);
    MOCKER(static_cast<ExecuteFuncType>(&UbseTaskExecutor::Execute)).stubs().will(returnValue(true));
    auto mockExecutor = UbseTaskExecutor::Create("test", 1, 1000);
    UbseMemFaultManager::executorPtr = mockExecutor;

    EXPECT_EQ(UbseMemFaultManager::MemFaultHandler(ALARM_MEM_FAULT, R"({"memid": 100, "raw_ubus_mem_err_type": 0})"),
              UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, MemFaultHandler_SuccessFdType)
{
    UbseRoleInfo roleInfo("1", "master");
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(roleInfo)).will(returnValue(UBSE_OK));

    UbseMemFdBorrowImportObj fdImportObj{};
    fdImportObj.req.name = "fdTest";
    fdImportObj.req.importNodeId = "1";
    fdImportObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    fdImportObj.status.importResults.emplace_back(UbseMemImportResult{.memId = 200});
    fdImportObj.req.udsInfo.uid = 1000;
    fdImportObj.req.udsInfo.gid = 1000;
    fdImportObj.req.udsInfo.pid = 1;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowImportObj>().PutResource("1", "fdTest", fdImportObj);

    using ExecuteFuncType = bool (UbseTaskExecutor::*)(const std::function<void()>&);
    MOCKER(static_cast<ExecuteFuncType>(&UbseTaskExecutor::Execute)).stubs().will(returnValue(true));
    auto executor = UbseTaskExecutor::Create("test", 1, 1000);
    UbseMemFaultManager::executorPtr = executor;

    EXPECT_EQ(UbseMemFaultManager::MemFaultHandler(ALARM_MEM_FAULT, R"({"memid": 200, "raw_ubus_mem_err_type": 0})"),
              UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, MemFaultHandler_SuccessNumaType)
{
    UbseRoleInfo roleInfo("1", "master");
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(roleInfo)).will(returnValue(UBSE_OK));

    UbseMemNumaBorrowImportObj numaImportObj{};
    numaImportObj.req.name = "numaTest";
    numaImportObj.req.importNodeId = "1";
    numaImportObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemImportResult numaResult{};
    numaResult.memId = 300;
    numaResult.numaId = 1;
    numaImportObj.status.importResults.emplace_back(numaResult);
    numaImportObj.req.udsInfo.uid = 1000;
    numaImportObj.req.udsInfo.gid = 1000;
    numaImportObj.req.udsInfo.pid = 1;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowImportObj>().PutResource("1", "numaTest",
                                                                                          numaImportObj);

    using ExecuteFuncType = bool (UbseTaskExecutor::*)(const std::function<void()>&);
    MOCKER(static_cast<ExecuteFuncType>(&UbseTaskExecutor::Execute)).stubs().will(returnValue(true));
    auto executor = UbseTaskExecutor::Create("test", 1, 1000);
    UbseMemFaultManager::executorPtr = executor;

    EXPECT_EQ(UbseMemFaultManager::MemFaultHandler(ALARM_MEM_FAULT, R"({"memid": 300, "raw_ubus_mem_err_type": 0})"),
              UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, FindNameByMemIdInImportObj_FoundInNumaImport)
{
    UbseRoleInfo roleInfo("1", "master");
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(roleInfo)).will(returnValue(UBSE_OK));

    UbseMemNumaBorrowImportObj numaImportObj{};
    numaImportObj.req.name = "numaTest";
    numaImportObj.req.importNodeId = "1";
    numaImportObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemImportResult numaResult{};
    numaResult.memId = 300;
    numaResult.numaId = 5;
    numaImportObj.status.importResults.emplace_back(numaResult);
    numaImportObj.req.udsInfo.uid = 1000;
    numaImportObj.req.udsInfo.gid = 1000;
    numaImportObj.req.udsInfo.pid = 1;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemNumaBorrowImportObj>().PutResource("1", "numaTest",
                                                                                          numaImportObj);

    uint64_t memId = 300;
    std::string memName;
    std::string memType;
    UbseUdsInfo udsInfo;
    uint64_t handleId = 0;
    EXPECT_EQ(FindNameByMemIdInImportObj(memId, memName, memType, udsInfo, handleId), UBSE_OK);
    EXPECT_EQ(memName, "numaTest");
    EXPECT_EQ(memType, "numa");
    EXPECT_EQ(handleId, 5);
}

TEST_F(TestUbseMemControllerFaultHandle, ProcessFaultEvents_EmptyQueue)
{
    UbseRoleInfo curNodeInfo("master", ELECTION_ROLE_MASTER);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(curNodeInfo)).will(returnValue(UBSE_OK));

    std::vector<UbseRoleInfo> roleInfos;
    MOCKER_CPP(UbseGetAllNodeInfos).stubs().with(outBound(roleInfos)).will(returnValue(UBSE_OK));

    ProcessFaultEvents();
}

TEST_F(TestUbseMemControllerFaultHandle, ProcessFaultEvents_TimeoutRemovesEvent)
{
    UbseRoleInfo curNodeInfo("master", ELECTION_ROLE_MASTER);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(curNodeInfo)).will(returnValue(UBSE_OK));

    std::vector<UbseRoleInfo> roleInfos;
    roleInfos.emplace_back("agent1", ELECTION_ROLE_AGENT);
    MOCKER_CPP(UbseGetAllNodeInfos).stubs().with(outBound(roleInfos)).will(returnValue(UBSE_OK));
    MOCKER_CPP(UbseRpcAsyncSend).stubs().will(returnValue(UBSE_OK));

    PushFaultEvent("faultNode1", static_cast<uint32_t>(ALARM_REBOOT_EVENT));

    for (auto& [key, event] : g_pendingFaultEvents) {
        event.retryCount = FAULT_DELIVER_MAX_RETRY_COUNT + 1;
    }

    ProcessFaultEvents();

    EXPECT_TRUE(g_pendingFaultEvents.empty());
}

TEST_F(TestUbseMemControllerFaultHandle, SendFaultToNode_SerializeFailed)
{
    EXPECT_NE(SendFaultToNode("targetNode", "faultNode1", 100), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, SendFaultToNode_Success)
{
    MOCKER_CPP(UbseRpcAsyncSend).stubs().will(returnValue(UBSE_OK));

    EXPECT_EQ(SendFaultToNode("targetNode", "faultNode1", 100), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, CreateTaskExecutor_GetModuleFailed)
{
    std::shared_ptr<UbseTaskExecutorModule> nullPtr;
    MOCKER(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(nullPtr));

    EXPECT_EQ(UbseMemFaultManager::CreateTaskExecutor("test"), UBSE_ERROR_NULLPTR);
}

TEST_F(TestUbseMemControllerFaultHandle, CreateTaskExecutor_Success)
{
    auto taskExecModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(taskExecModule));

    auto ret = taskExecModule->Create("test", 1, 1000);
    if (ret == UBSE_OK) {
        EXPECT_EQ(UbseMemFaultManager::CreateTaskExecutor("test"), UBSE_OK);
        EXPECT_NE(UbseMemFaultManager::executorPtr, nullptr);
        taskExecModule->Remove("test");
    }
}

TEST_F(TestUbseMemControllerFaultHandle, RemoveTaskExecutor_GetModuleFailed)
{
    std::shared_ptr<UbseTaskExecutorModule> nullPtr;
    MOCKER(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(nullPtr));

    EXPECT_EQ(UbseMemFaultManager::RemoveTaskExecutor("test"), UBSE_ERROR_NULLPTR);
}

TEST_F(TestUbseMemControllerFaultHandle, RemoveTaskExecutor_Success)
{
    auto taskExecModule = std::make_shared<UbseTaskExecutorModule>();
    MOCKER(&UbseContext::GetModule<UbseTaskExecutorModule>).stubs().will(returnValue(taskExecModule));

    auto ret = taskExecModule->Create("test", 1, 1000);
    if (ret == UBSE_OK) {
        UbseMemFaultManager::executorPtr = taskExecModule->Get("test");
        EXPECT_EQ(UbseMemFaultManager::RemoveTaskExecutor("test"), UBSE_OK);
    }
}

TEST_F(TestUbseMemControllerFaultHandle, DeInitMemFaultManager_UnSubEventFailed)
{
    MOCKER_CPP(ubse::timer::UbseTimerHandlerUnregister).stubs();
    MOCKER(UnRegisterAlarmFaultHandler).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(ubse::event::UbseUnSubEvent).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(UBSE_ERROR, UbseMemFaultManager::DeInitMemFaultManager());
}

TEST_F(TestUbseMemControllerFaultHandle, DeInitMemFaultManager_PortUpDownUnSubEventFailed)
{
    MOCKER_CPP(ubse::timer::UbseTimerHandlerUnregister).stubs();
    MOCKER(UnRegisterAlarmFaultHandler).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(ubse::event::UbseUnSubEvent).stubs().will(returnValue(UBSE_OK)).then(returnValue(UBSE_ERROR));
    EXPECT_EQ(UBSE_ERROR, UbseMemFaultManager::DeInitMemFaultManager());
}

TEST_F(TestUbseMemControllerFaultHandle, InitMemFaultManager_RegRpcServiceFailed)
{
    MOCKER(&UbseMemFaultManager::CreateTaskExecutor).stubs().will(returnValue(UBSE_OK));
    MOCKER(UbseRegRpcService).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(UBSE_ERROR, UbseMemFaultManager::InitMemFaultManager());
}

TEST_F(TestUbseMemControllerFaultHandle, ParsePortDownUpEventMsg_ValidDown)
{
    PortEventInfo info;
    EXPECT_EQ(ParsePortDownUpEventMsg("DOWN;1:2:3:0", info), UBSE_OK);
    EXPECT_EQ(info.status, "DOWN");
    EXPECT_EQ(info.slotId, "1");
    EXPECT_EQ(info.chipId, "2");
    EXPECT_EQ(info.portId, "3");
}

TEST_F(TestUbseMemControllerFaultHandle, ParsePortDownUpEventMsg_ValidUp)
{
    PortEventInfo info;
    EXPECT_EQ(ParsePortDownUpEventMsg("UP;10:20:30:0", info), UBSE_OK);
    EXPECT_EQ(info.status, "UP");
    EXPECT_EQ(info.slotId, "10");
    EXPECT_EQ(info.chipId, "20");
    EXPECT_EQ(info.portId, "30");
}

TEST_F(TestUbseMemControllerFaultHandle, ParsePortDownUpEventMsg_NoSemicolon)
{
    PortEventInfo info;
    EXPECT_EQ(ParsePortDownUpEventMsg("DOWN1:2:3:0", info), UBSE_ERROR_INVAL);
}

TEST_F(TestUbseMemControllerFaultHandle, ParsePortDownUpEventMsg_InvalidStatus)
{
    PortEventInfo info;
    EXPECT_EQ(ParsePortDownUpEventMsg("INVALID;1:2:3:0", info), UBSE_ERROR_INVAL);
}

TEST_F(TestUbseMemControllerFaultHandle, ParsePortDownUpEventMsg_MissingColonSlotChip)
{
    PortEventInfo info;
    EXPECT_EQ(ParsePortDownUpEventMsg("DOWN;1", info), UBSE_ERROR_INVAL);
}

TEST_F(TestUbseMemControllerFaultHandle, ParsePortDownUpEventMsg_MissingColonChipPort)
{
    PortEventInfo info;
    EXPECT_EQ(ParsePortDownUpEventMsg("DOWN;1:2", info), UBSE_ERROR_INVAL);
}

TEST_F(TestUbseMemControllerFaultHandle, ParsePortDownUpEventMsg_MissingColonPortSuffix)
{
    PortEventInfo info;
    EXPECT_EQ(ParsePortDownUpEventMsg("DOWN;1:2:3", info), UBSE_ERROR_INVAL);
}

TEST_F(TestUbseMemControllerFaultHandle, ParsePortDownUpEventMsg_EmptyFields)
{
    PortEventInfo info;
    EXPECT_EQ(ParsePortDownUpEventMsg("DOWN;:2:3:0", info), UBSE_ERROR_INVAL);
}

TEST_F(TestUbseMemControllerFaultHandle, PortDownUpEventHandle_EmptyMessage)
{
    std::string eventId;
    std::string eventMsg;
    EXPECT_EQ(UbseMemFaultManager::PortDownUpEventHandle(eventId, eventMsg), UBSE_ERROR_INVAL);
}

TEST_F(TestUbseMemControllerFaultHandle, PortDownUpEventHandle_InvalidFormat)
{
    std::string eventId;
    std::string eventMsg = "INVALID";
    EXPECT_EQ(UbseMemFaultManager::PortDownUpEventHandle(eventId, eventMsg), UBSE_ERROR_INVAL);
}

TEST_F(TestUbseMemControllerFaultHandle, PortDownUpEventHandle_PortDownSuccess)
{
    std::string eventId;
    std::string eventMsg = "DOWN;1:2:5:0";

    using ExecuteFuncType = bool (UbseTaskExecutor::*)(const std::function<void()>&);
    MOCKER(static_cast<ExecuteFuncType>(&UbseTaskExecutor::Execute)).stubs().will(returnValue(true));
    auto mockExecutor = UbseTaskExecutor::Create("test", 1, 1000);
    UbseMemFaultManager::executorPtr = mockExecutor;

    EXPECT_EQ(UbseMemFaultManager::PortDownUpEventHandle(eventId, eventMsg), UBSE_OK);
    // TryErasePortDown 返回 true 说明端口确实已 Down
    PortEventInfo info{.status = "DOWN", .slotId = "1", .chipId = "2", .portId = "5"};
    EXPECT_TRUE(TryErasePortDown(info));
}

TEST_F(TestUbseMemControllerFaultHandle, PortDownUpEventHandle_PortDownAlreadyDown)
{
    std::string eventId;
    std::string eventMsg = "DOWN;1:2:5:0";

    PortEventInfo info{.status = "DOWN", .slotId = "1", .chipId = "2", .portId = "5"};
    TryAddPortDown(info);

    EXPECT_EQ(UbseMemFaultManager::PortDownUpEventHandle(eventId, eventMsg), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, PortDownUpEventHandle_PortUpSuccess)
{
    PortEventInfo info{.status = "DOWN", .slotId = "1", .chipId = "2", .portId = "5"};
    TryAddPortDown(info);

    using ExecuteFuncType = bool (UbseTaskExecutor::*)(const std::function<void()>&);
    MOCKER(static_cast<ExecuteFuncType>(&UbseTaskExecutor::Execute)).stubs().will(returnValue(true));
    auto mockExecutor = UbseTaskExecutor::Create("test", 1, 1000);
    UbseMemFaultManager::executorPtr = mockExecutor;

    std::string eventId;
    std::string eventMsg = "UP;1:2:5:0";
    EXPECT_EQ(UbseMemFaultManager::PortDownUpEventHandle(eventId, eventMsg), UBSE_OK);
    // TryErasePortDown 返回 false 说明端口已不在 Down 记录中
    EXPECT_FALSE(TryErasePortDown(info));
}

TEST_F(TestUbseMemControllerFaultHandle, PortDownUpEventHandle_PortUpNotInDownRecord)
{
    std::string eventId;
    std::string eventMsg = "UP;1:2:5:0";
    EXPECT_EQ(UbseMemFaultManager::PortDownUpEventHandle(eventId, eventMsg), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, OnePortDownHandle_NullExecutor)
{
    UbseMemFaultManager::executorPtr = nullptr;
    PortEventInfo info{.status = "DOWN", .slotId = "1", .chipId = "2", .portId = "5"};
    EXPECT_EQ(UbseMemFaultManager::OnePortDownHandle(info), UBSE_ERROR_NULLPTR);
}

TEST_F(TestUbseMemControllerFaultHandle, OnePortDownHandle_Success)
{
    using ExecuteFuncType = bool (UbseTaskExecutor::*)(const std::function<void()>&);
    MOCKER(static_cast<ExecuteFuncType>(&UbseTaskExecutor::Execute)).stubs().will(returnValue(true));
    auto mockExecutor = UbseTaskExecutor::Create("test", 1, 1000);
    UbseMemFaultManager::executorPtr = mockExecutor;

    PortEventInfo info{.status = "DOWN", .slotId = "1", .chipId = "2", .portId = "5"};
    EXPECT_EQ(UbseMemFaultManager::OnePortDownHandle(info), UBSE_OK);
}

TEST_F(TestUbseMemControllerFaultHandle, OnePortUpHandle_NullExecutor)
{
    UbseMemFaultManager::executorPtr = nullptr;
    PortEventInfo info{.status = "UP", .slotId = "1", .chipId = "2", .portId = "5"};
    EXPECT_EQ(UbseMemFaultManager::OnePortUpHandle(info), UBSE_ERROR_NULLPTR);
}

TEST_F(TestUbseMemControllerFaultHandle, OnePortUpHandle_Success)
{
    using ExecuteFuncType = bool (UbseTaskExecutor::*)(const std::function<void()>&);
    MOCKER(static_cast<ExecuteFuncType>(&UbseTaskExecutor::Execute)).stubs().will(returnValue(true));
    auto mockExecutor = UbseTaskExecutor::Create("test", 1, 1000);
    UbseMemFaultManager::executorPtr = mockExecutor;

    PortEventInfo info{.status = "UP", .slotId = "1", .chipId = "2", .portId = "5"};
    EXPECT_EQ(UbseMemFaultManager::OnePortUpHandle(info), UBSE_OK);
}
TEST_F(TestUbseMemControllerFaultHandle, DeleteShareImportDebtInfoByNodeId_DeletesTargetOnly)
{
    UbseMemShareBorrowImportObj obj1;
    obj1.req.name = "shm1";
    obj1.importNodeId = "3";
    obj1.status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowImportObj>().PutResource("3", "shm1", obj1);

    UbseMemShareBorrowImportObj obj2;
    obj2.req.name = "shm2";
    obj2.importNodeId = "3";
    obj2.status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowImportObj>().PutResource("3", "shm2", obj2);

    UbseMemShareBorrowImportObj otherObj;
    otherObj.req.name = "other_shm";
    otherObj.importNodeId = "2";
    otherObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowImportObj>().PutResource("2", "other_shm", otherObj);

    nodeController::UbseNodeInfo faultNode{};
    faultNode.nodeId = "3";
    faultNode.clusterState = nodeController::UbseNodeClusterState::UBSE_NODE_FAULT;
    MOCKER_CPP(&nodeController::UbseNodeController::GetNodeByIdSilent).stubs().will(returnValue(faultNode));
    MOCKER_CPP(&UbseCheckWithoutGlobalMasterNodeId).stubs().will(returnValue(true));

    DeleteShareImportDebtInfoByNodeId("3");

    CascadeMasterStore store;
    UbseMemShareBorrowImportObj out;
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.LoadImport("3", "shm1", out));
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.LoadImport("3", "shm2", out));
    EXPECT_EQ(UBSE_OK, store.LoadImport("2", "other_shm", out));
}

TEST_F(TestUbseMemControllerFaultHandle, DeleteShareImportDebtInfoByNodeId_NothingToDelete_NoCrash)
{
    MOCKER_CPP(&UbseCheckWithoutGlobalMasterNodeId).stubs().will(returnValue(true));

    DeleteShareImportDebtInfoByNodeId("99");
}

TEST_F(TestUbseMemControllerFaultHandle, DeleteShareImportDebtInfoByNodeId_MixedNodes_DeletesTargetOnly)
{
    UbseMemShareBorrowImportObj targetObj;
    targetObj.req.name = "shm_mixed";
    targetObj.importNodeId = "5";
    targetObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowImportObj>().PutResource("5", "shm_mixed", targetObj);

    UbseMemShareBorrowImportObj otherObj;
    otherObj.req.name = "other_shm";
    otherObj.importNodeId = "6";
    otherObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemShareBorrowImportObj>().PutResource("6", "other_shm", otherObj);

    nodeController::UbseNodeInfo faultNode{};
    faultNode.nodeId = "5";
    faultNode.clusterState = nodeController::UbseNodeClusterState::UBSE_NODE_FAULT;
    MOCKER_CPP(&nodeController::UbseNodeController::GetNodeByIdSilent).stubs().will(returnValue(faultNode));
    MOCKER_CPP(&UbseCheckWithoutGlobalMasterNodeId).stubs().will(returnValue(true));

    DeleteShareImportDebtInfoByNodeId("5");

    CascadeMasterStore store;
    UbseMemShareBorrowImportObj out;
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.LoadImport("5", "shm_mixed", out));
    EXPECT_EQ(UBSE_OK, store.LoadImport("6", "other_shm", out));
}

TEST_F(TestUbseMemControllerFaultHandle, CascadeHandlerDeleteFaultImportDebt_RemovesFdLedgersForFaultNode)
{
    auto& ledger = UbseMemDebtLedger::GetInstance();
    UbseMemFdBorrowImportObj faultImport{};
    faultImport.req.name = "fault_fd_import";
    ledger.GetDebtMap<UbseMemFdBorrowImportObj>().PutResource("fault-node", faultImport.req.name, faultImport);
    UbseMemFdBorrowExportObj faultExport{};
    faultExport.req.name = "fault_fd_export";
    auto faultExportKey = GenerateExportObjKey(faultExport.req.name, "fault-node");
    ledger.GetDebtMap<UbseMemFdBorrowExportObj>().PutResource("fault-node", faultExportKey, faultExport);

    UbseMemFdBorrowImportObj otherImport{};
    otherImport.req.name = "other_fd_import";
    ledger.GetDebtMap<UbseMemFdBorrowImportObj>().PutResource("other-node", otherImport.req.name, otherImport);
    UbseMemFdBorrowExportObj otherExport{};
    otherExport.req.name = "other_fd_export";
    auto otherExportKey = GenerateExportObjKey(otherExport.req.name, "other-node");
    ledger.GetDebtMap<UbseMemFdBorrowExportObj>().PutResource("other-node", otherExportKey, otherExport);

    nodeController::UbseNodeInfo faultNode{};
    faultNode.nodeId = "fault-node";
    faultNode.clusterState = nodeController::UbseNodeClusterState::UBSE_NODE_FAULT;
    MOCKER_CPP(&nodeController::UbseNodeController::GetNodeByIdSilent).stubs().will(returnValue(faultNode));

    EXPECT_EQ(UBSE_OK, CascadeHandlerDeleteFaultImportDebt("fault-node"));
    EXPECT_EQ(nullptr, ledger.GetDebtMap<UbseMemFdBorrowImportObj>().GetResource("fault-node", faultImport.req.name));
    EXPECT_EQ(nullptr, ledger.GetDebtMap<UbseMemFdBorrowExportObj>().GetResource("fault-node", faultExportKey));
    EXPECT_EQ(nullptr, ledger.GetDebtMap<UbseMemFdBorrowExportObj>().GetExportResourceByResId(faultExportKey));
    EXPECT_NE(nullptr, ledger.GetDebtMap<UbseMemFdBorrowImportObj>().GetResource("other-node", otherImport.req.name));
    EXPECT_NE(nullptr, ledger.GetDebtMap<UbseMemFdBorrowExportObj>().GetResource("other-node", otherExportKey));
}

TEST_F(TestUbseMemControllerFaultHandle, CascadeHandlerDeleteFaultImportDebt_RejectsNonFaultAndMissingNode)
{
    auto& ledger = UbseMemDebtLedger::GetInstance();
    UbseMemFdBorrowImportObj workingImport{};
    workingImport.req.name = "working_fd_import";
    ledger.GetDebtMap<UbseMemFdBorrowImportObj>().PutResource("working-node", workingImport.req.name, workingImport);
    UbseMemShareBorrowImportObj missingImport{};
    missingImport.req.name = "missing_shm_import";
    ledger.GetDebtMap<UbseMemShareBorrowImportObj>().PutResource("missing-node", missingImport.req.name, missingImport);

    nodeController::UbseNodeInfo workingNode{};
    workingNode.nodeId = "working-node";
    workingNode.clusterState = nodeController::UbseNodeClusterState::UBSE_NODE_WORKING;
    MOCKER_CPP(&nodeController::UbseNodeController::GetNodeByIdSilent).stubs().will(returnValue(workingNode));
    EXPECT_EQ(UBSE_ERROR, CascadeHandlerDeleteFaultImportDebt("working-node"));
    EXPECT_NE(nullptr,
              ledger.GetDebtMap<UbseMemFdBorrowImportObj>().GetResource("working-node", workingImport.req.name));

    GlobalMockObject::verify();
    nodeController::UbseNodeInfo missingNode{};
    MOCKER_CPP(&nodeController::UbseNodeController::GetNodeByIdSilent).stubs().will(returnValue(missingNode));
    EXPECT_EQ(UBSE_ERROR, CascadeHandlerDeleteFaultImportDebt("missing-node"));
    EXPECT_NE(nullptr,
              ledger.GetDebtMap<UbseMemShareBorrowImportObj>().GetResource("missing-node", missingImport.req.name));
}

// === 新增 UT：覆盖三种场景(Clos单层/Clos双层/非Clos) × ②③ 故障 ===

// 辅助函数：Clos双层全局主拓扑（currentNode为全局主，包含两个组主）
static UbseResult MockTopoInfoClosDoubleLayerGlobalMaster(UbseElectionModule*, HaTopologyInfo& topoInfo)
{
    topoInfo.currentNode.nodeId = "globalMaster";
    topoInfo.currentNode.globalRole = GlobalRoleType::GLOBAL_MASTER;
    topoInfo.currentGroup.groupId = "1";
    topoInfo.currentGroup.groupMasterId = "groupMaster1";
    GroupTopology group2;
    group2.groupId = "2";
    group2.groupMasterId = "groupMaster2";
    topoInfo.groups.push_back(group2);
    return UBSE_OK;
}

// --- Clos单层 ---

// Clos单层 ②BMC节点宕机：本地主处理并广播全部节点
TEST_F(TestUbseMemControllerFaultHandle, BmcFaultHandler_ClosSingleLayer_MasterBroadcastsToAllNodes)
{
    MockHierarchicalMode(false);
    MOCKER(&UbseSmbios::IsClosType).stubs().will(returnValue(true));

    UbseRoleInfo curNodeInfo("master", ELECTION_ROLE_MASTER);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(curNodeInfo)).will(returnValue(UBSE_OK));

    std::vector<UbseRoleInfo> roleInfos;
    roleInfos.emplace_back("agent1", ELECTION_ROLE_AGENT);
    roleInfos.emplace_back("agent2", ELECTION_ROLE_AGENT);
    MOCKER_CPP(UbseGetAllNodeInfos).stubs().with(outBound(roleInfos)).will(returnValue(UBSE_OK));
    MOCKER_CPP(UbseRpcAsyncSend).stubs().will(returnValue(UBSE_OK));

    EXPECT_EQ(UbseMemFaultManager::BmcFaultHandler(ALARM_REBOOT_EVENT, "faultNode1"), UBSE_OK);
}

// Clos单层 ③Panic/Reboot：本地主只转发不清理本节点债务（由 agent 通过 FaultAgentsNotifyHandler 清理）
TEST_F(TestUbseMemControllerFaultHandle, PanicRebootFaultEventHandler_ClosSingleLayer_ForwardsOnlyNoLocalCleanup)
{
    MockHierarchicalMode(false);
    MOCKER(&UbseSmbios::IsClosType).stubs().will(returnValue(true));

    // ShouldHandlePanicLocal=false：主节点不调用本地清理
    MOCKER(&UbseMemFaultManager::MemReportWhenExportNodeOnFault).expects(never());

    UbseRoleInfo curNodeInfo("master", ELECTION_ROLE_MASTER);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(curNodeInfo)).will(returnValue(UBSE_OK));

    std::vector<UbseRoleInfo> roleInfos;
    roleInfos.emplace_back("agent1", ELECTION_ROLE_AGENT);
    MOCKER_CPP(UbseGetAllNodeInfos).stubs().with(outBound(roleInfos)).will(returnValue(UBSE_OK));
    MOCKER_CPP(UbseRpcAsyncSend).stubs().will(returnValue(UBSE_OK));

    std::string eventId = "UbsePanicAndRebootFaultLocalEvent";
    std::string eventMessage = "faultNode1_1007";
    EXPECT_EQ(UbseMemFaultManager::PanicRebootFaultEventHandler(eventId, eventMessage), UBSE_OK);
}

// --- Clos双层 ---

// Clos双层 ②BMC节点宕机：非全局主节点跳过处理
TEST_F(TestUbseMemControllerFaultHandle, BmcFaultHandler_ClosDoubleLayer_NotGlobalMaster_Skips)
{
    MockHierarchicalMode(true);

    std::shared_ptr<UbseElectionModule> nullModule;
    MOCKER_CPP(&UbseContext::GetModule<UbseElectionModule>).stubs().will(returnValue(nullModule));

    UbseRoleInfo curNodeInfo("node1", ELECTION_ROLE_AGENT);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(curNodeInfo)).will(returnValue(UBSE_OK));

    EXPECT_EQ(UbseMemFaultManager::BmcFaultHandler(ALARM_REBOOT_EVENT, "faultNode1"), UBSE_OK);
    EXPECT_TRUE(g_pendingFaultEvents.empty());
}

// Clos双层 ②BMC节点宕机：全局主处理并广播各组主
TEST_F(TestUbseMemControllerFaultHandle, BmcFaultHandler_ClosDoubleLayer_GlobalMaster_BroadcastsToGroupMasters)
{
    MockHierarchicalMode(true);

    auto electionModule = std::make_shared<UbseElectionModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseElectionModule>).stubs().will(returnValue(electionModule));
    MOCKER(&UbseElectionModule::GetCurNodeGlobalTopoInfo).stubs().will(invoke(MockTopoInfoClosDoubleLayerGlobalMaster));

    UbseRoleInfo curNodeInfo("globalMaster", ELECTION_ROLE_MASTER);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(curNodeInfo)).will(returnValue(UBSE_OK));
    MOCKER_CPP(UbseRpcAsyncSend).stubs().will(returnValue(UBSE_OK));

    EXPECT_EQ(UbseMemFaultManager::BmcFaultHandler(ALARM_REBOOT_EVENT, "faultNode1"), UBSE_OK);
}

// Clos双层 ③Panic/Reboot：非全局主节点跳过处理
TEST_F(TestUbseMemControllerFaultHandle, PanicRebootFaultEventHandler_ClosDoubleLayer_NotGlobalMaster_Skips)
{
    MockHierarchicalMode(true);

    std::shared_ptr<UbseElectionModule> nullModule;
    MOCKER_CPP(&UbseContext::GetModule<UbseElectionModule>).stubs().will(returnValue(nullModule));

    std::string eventId = "UbsePanicAndRebootFaultLocalEvent";
    std::string eventMessage = "faultNode1_1007";
    EXPECT_EQ(UbseMemFaultManager::PanicRebootFaultEventHandler(eventId, eventMessage), UBSE_OK);
    EXPECT_TRUE(g_pendingFaultEvents.empty());
}

// Clos双层 ③Panic/Reboot：全局主只转发给各组主，不清理本节点债务（由组长/agent 通过 FaultAgentsNotifyHandler 清理）
TEST_F(TestUbseMemControllerFaultHandle,
       PanicRebootFaultEventHandler_ClosDoubleLayer_GlobalMaster_ForwardsOnlyNoLocalCleanup)
{
    MockHierarchicalMode(true);

    auto electionModule = std::make_shared<UbseElectionModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseElectionModule>).stubs().will(returnValue(electionModule));
    MOCKER(&UbseElectionModule::GetCurNodeGlobalTopoInfo).stubs().will(invoke(MockTopoInfoClosDoubleLayerGlobalMaster));

    // ShouldHandlePanicLocal=false：全局主不调用本地清理
    MOCKER(&UbseMemFaultManager::MemReportWhenExportNodeOnFault).expects(never());

    UbseRoleInfo curNodeInfo("globalMaster", ELECTION_ROLE_MASTER);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(curNodeInfo)).will(returnValue(UBSE_OK));
    MOCKER_CPP(UbseRpcAsyncSend).stubs().will(returnValue(UBSE_OK));

    std::string eventId = "UbsePanicAndRebootFaultLocalEvent";
    std::string eventMessage = "faultNode1_1007";
    EXPECT_EQ(UbseMemFaultManager::PanicRebootFaultEventHandler(eventId, eventMessage), UBSE_OK);
}

// --- 非Clos ---

// 非Clos ②BMC节点宕机：本地主处理并广播全部节点
TEST_F(TestUbseMemControllerFaultHandle, BmcFaultHandler_NonClos_MasterBroadcastsToAllNodes)
{
    MockHierarchicalMode(false);
    MOCKER(&UbseSmbios::IsClosType).stubs().will(returnValue(false));

    UbseRoleInfo curNodeInfo("master", ELECTION_ROLE_MASTER);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(curNodeInfo)).will(returnValue(UBSE_OK));

    std::vector<UbseRoleInfo> roleInfos;
    roleInfos.emplace_back("agent1", ELECTION_ROLE_AGENT);
    roleInfos.emplace_back("agent2", ELECTION_ROLE_AGENT);
    MOCKER_CPP(UbseGetAllNodeInfos).stubs().with(outBound(roleInfos)).will(returnValue(UBSE_OK));
    MOCKER_CPP(UbseRpcAsyncSend).stubs().will(returnValue(UBSE_OK));

    EXPECT_EQ(UbseMemFaultManager::BmcFaultHandler(ALARM_REBOOT_EVENT, "faultNode1"), UBSE_OK);
}

// 非Clos ③Panic/Reboot：本地主先自扫本地，不广播
TEST_F(TestUbseMemControllerFaultHandle, PanicRebootFaultEventHandler_NonClos_ProcessesNoBroadcast)
{
    MockHierarchicalMode(false);
    MOCKER(&UbseSmbios::IsClosType).stubs().will(returnValue(false));

    MOCKER(&UbseMemFaultManager::MemReportWhenExportNodeOnFault).stubs().will(returnValue(UBSE_OK));

    std::string eventId = "UbsePanicAndRebootFaultLocalEvent";
    std::string eventMessage = "faultNode1_1007";
    EXPECT_EQ(UbseMemFaultManager::PanicRebootFaultEventHandler(eventId, eventMessage), UBSE_OK);
    // 验证非Clos场景下③Panic/Reboot不触发广播
    EXPECT_TRUE(g_pendingFaultEvents.empty());
}

// 非Clos ③Panic/Reboot：agent 节点也需清理本节点导入债务（bug 修复回归）
// 重构前：agent 节点因 ShouldHandle=false 直接 return，漏清理本节点债务
// 重构后：ShouldHandlePanicLocal 恒真，agent 节点也会调用 MemReportWhenExportNodeOnFault
TEST_F(TestUbseMemControllerFaultHandle, PanicRebootFaultEventHandler_NonClos_AgentAlsoProcessesLocalCleanup)
{
    MockHierarchicalMode(false);
    MOCKER(&UbseSmbios::IsClosType).stubs().will(returnValue(false));

    UbseRoleInfo curNodeInfo("agent1", ELECTION_ROLE_AGENT);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(curNodeInfo)).will(returnValue(UBSE_OK));

    // 期望：agent 节点也调用本节点清理
    MOCKER(&UbseMemFaultManager::MemReportWhenExportNodeOnFault).expects(once()).will(returnValue(UBSE_OK));

    std::string eventId = "UbsePanicAndRebootFaultLocalEvent";
    std::string eventMessage = "faultNode1_1007";
    EXPECT_EQ(UbseMemFaultManager::PanicRebootFaultEventHandler(eventId, eventMessage), UBSE_OK);
    // 不触发广播
    EXPECT_TRUE(g_pendingFaultEvents.empty());
}

// 非Clos ③Panic/Reboot：本节点清理失败时返回错误，不进入转发
TEST_F(TestUbseMemControllerFaultHandle, PanicRebootFaultEventHandler_NonClos_LocalCleanupFailed)
{
    MockHierarchicalMode(false);
    MOCKER(&UbseSmbios::IsClosType).stubs().will(returnValue(false));

    MOCKER(&UbseMemFaultManager::MemReportWhenExportNodeOnFault).stubs().will(returnValue(UBSE_ERROR));

    std::string eventId = "UbsePanicAndRebootFaultLocalEvent";
    std::string eventMessage = "faultNode1_1007";
    EXPECT_EQ(UbseMemFaultManager::PanicRebootFaultEventHandler(eventId, eventMessage), UBSE_ERROR);
    EXPECT_TRUE(g_pendingFaultEvents.empty());
}

// === TDD: Strategy 单元测试 ===

// GetStrategy 工厂路由验证
TEST_F(TestUbseMemControllerFaultHandle, GetStrategy_ClosDoubleLayer)
{
    MockHierarchicalMode(true);
    EXPECT_EQ(GetStrategy().Name(), "CLOS_DOUBLE_LAYER");
}

TEST_F(TestUbseMemControllerFaultHandle, GetStrategy_ClosSingleLayer)
{
    MockHierarchicalMode(false);
    MOCKER(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
    EXPECT_EQ(GetStrategy().Name(), "CLOS_SINGLE_LAYER");
}

TEST_F(TestUbseMemControllerFaultHandle, GetStrategy_NonClos)
{
    MockHierarchicalMode(false);
    MOCKER(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
    EXPECT_EQ(GetStrategy().Name(), "NON_CLOS");
}

// ClosDoubleLayerStrategy: ShouldHandleBmc/ShouldProcessFaultQueue/ShouldForwardPanic 依赖全局主，ShouldHandlePanicLocal 恒假
TEST_F(TestUbseMemControllerFaultHandle, ClosDoubleLayerStrategy_ShouldHandle_GlobalMaster)
{
    MockHierarchicalMode(true);
    auto electionModule = std::make_shared<UbseElectionModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseElectionModule>).stubs().will(returnValue(electionModule));
    MOCKER(&UbseElectionModule::GetCurNodeGlobalTopoInfo).stubs().will(invoke(MockTopoInfoClosDoubleLayerGlobalMaster));
    auto& s = GetStrategy();
    EXPECT_TRUE(s.ShouldHandleBmc());
    EXPECT_TRUE(s.ShouldProcessFaultQueue());
    EXPECT_FALSE(s.ShouldHandlePanicLocal());
    EXPECT_TRUE(s.ShouldForwardPanic());
}

TEST_F(TestUbseMemControllerFaultHandle, ClosDoubleLayerStrategy_ShouldHandle_NotGlobalMaster)
{
    MockHierarchicalMode(true);
    std::shared_ptr<UbseElectionModule> nullModule;
    MOCKER_CPP(&UbseContext::GetModule<UbseElectionModule>).stubs().will(returnValue(nullModule));
    auto& s = GetStrategy();
    EXPECT_FALSE(s.ShouldHandleBmc());
    EXPECT_FALSE(s.ShouldProcessFaultQueue());
    EXPECT_FALSE(s.ShouldHandlePanicLocal());
    EXPECT_FALSE(s.ShouldForwardPanic());
}

// ClosDoubleLayerStrategy: 策略属性
TEST_F(TestUbseMemControllerFaultHandle, ClosDoubleLayerStrategy_Policy)
{
    MockHierarchicalMode(true);
    auto& s = GetStrategy();
    EXPECT_TRUE(s.ShouldForwardToGroupNodes());
}

// ClosSingleLayerStrategy: ShouldHandleBmc/ShouldProcessFaultQueue/ShouldForwardPanic 依赖本地主，ShouldHandlePanicLocal 恒假
TEST_F(TestUbseMemControllerFaultHandle, ClosSingleLayerStrategy_ShouldHandle_LocalMaster)
{
    MockHierarchicalMode(false);
    MOCKER(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
    UbseRoleInfo curNodeInfo("master", ELECTION_ROLE_MASTER);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(curNodeInfo)).will(returnValue(UBSE_OK));
    auto& s = GetStrategy();
    EXPECT_TRUE(s.ShouldHandleBmc());
    EXPECT_TRUE(s.ShouldProcessFaultQueue());
    EXPECT_FALSE(s.ShouldHandlePanicLocal());
    EXPECT_TRUE(s.ShouldForwardPanic());
}

TEST_F(TestUbseMemControllerFaultHandle, ClosSingleLayerStrategy_Policy)
{
    MockHierarchicalMode(false);
    MOCKER(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
    auto& s = GetStrategy();
    EXPECT_FALSE(s.ShouldForwardToGroupNodes());
}

// NonClosStrategy: ShouldHandleBmc/ShouldProcessFaultQueue 依赖本地主，ShouldHandlePanicLocal 恒真，ShouldForwardPanic 恒假
TEST_F(TestUbseMemControllerFaultHandle, NonClosStrategy_ShouldHandle_LocalMaster)
{
    MockHierarchicalMode(false);
    MOCKER(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
    UbseRoleInfo curNodeInfo("master", ELECTION_ROLE_MASTER);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(curNodeInfo)).will(returnValue(UBSE_OK));
    auto& s = GetStrategy();
    EXPECT_TRUE(s.ShouldHandleBmc());
    EXPECT_TRUE(s.ShouldProcessFaultQueue());
    EXPECT_TRUE(s.ShouldHandlePanicLocal());
    EXPECT_FALSE(s.ShouldForwardPanic());
}

// NonClosStrategy: 非 master 节点 ShouldHandlePanicLocal 仍为 true（所有节点都清理本节点债务）
TEST_F(TestUbseMemControllerFaultHandle, NonClosStrategy_ShouldHandlePanicLocal_AlwaysTrueForAgent)
{
    MockHierarchicalMode(false);
    MOCKER(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
    UbseRoleInfo curNodeInfo("agent1", ELECTION_ROLE_AGENT);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(curNodeInfo)).will(returnValue(UBSE_OK));
    auto& s = GetStrategy();
    EXPECT_FALSE(s.ShouldHandleBmc());
    EXPECT_FALSE(s.ShouldProcessFaultQueue());
    EXPECT_TRUE(s.ShouldHandlePanicLocal());
    EXPECT_FALSE(s.ShouldForwardPanic());
}

TEST_F(TestUbseMemControllerFaultHandle, NonClosStrategy_Policy)
{
    MockHierarchicalMode(false);
    MOCKER(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
    auto& s = GetStrategy();
    EXPECT_FALSE(s.ShouldForwardToGroupNodes());
}

// GetTargetNodeIds: ClosDoubleLayer 走 GetAllManagingGroupMasterIds
TEST_F(TestUbseMemControllerFaultHandle, ClosDoubleLayerStrategy_GetTargetNodeIds)
{
    MockHierarchicalMode(true);
    auto electionModule = std::make_shared<UbseElectionModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseElectionModule>).stubs().will(returnValue(electionModule));
    MOCKER(&UbseElectionModule::GetCurNodeGlobalTopoInfo).stubs().will(invoke(MockTopoInfoClosDoubleLayerGlobalMaster));
    std::set<std::string> ids;
    EXPECT_TRUE(GetStrategy().GetTargetNodeIds(ids));
    EXPECT_EQ(ids.size(), 2u); // groupMaster1 + groupMaster2
}

// GetTargetNodeIds: NonClos 走 GetAllNodeIdsFromRoleInfos
TEST_F(TestUbseMemControllerFaultHandle, NonClosStrategy_GetTargetNodeIds)
{
    MockHierarchicalMode(false);
    MOCKER(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
    std::vector<UbseRoleInfo> roleInfos;
    roleInfos.emplace_back("node1", ELECTION_ROLE_MASTER);
    roleInfos.emplace_back("node2", ELECTION_ROLE_AGENT);
    MOCKER_CPP(UbseGetAllNodeInfos).stubs().with(outBound(roleInfos)).will(returnValue(UBSE_OK));
    std::set<std::string> ids;
    EXPECT_TRUE(GetStrategy().GetTargetNodeIds(ids));
    EXPECT_EQ(ids.size(), 2u);
}

// ==================== Async CLOS Fault Cleanup & Orphaned Peer Export Sweep ====================

namespace {
struct ClosFaultFixtureState {
    std::vector<std::pair<ALARM_FAULT_TYPE, std::string>> registeredAlarms;
    std::vector<std::pair<ALARM_FAULT_TYPE, std::string>> unregisteredAlarms;
    std::vector<std::string> createdExecutors;
    std::vector<std::string> removedExecutors;
    ALARM_FAULT_TYPE failRegisterEvent{ALARM_MEM_FAULT};
    bool failRegister{false};
    std::string failCreateExecutorName{};

    std::unordered_map<std::string, nodeController::UbseNodeInfo> nodes;
    bool isGlobalMaster{true};
    int getNodeByIdCalls{0};
    int cascadeCalls{0};
    std::vector<uint32_t> cascadeResults;
    std::function<void()> onCascadeCall;

    struct FailureRespRecord {
        MemOperationType op;
        std::string name;
        std::string requestNodeId;
        uint64_t requestId;
        uint32_t errorCode;
    };
    std::vector<FailureRespRecord> failureResps;

    struct SchedRecord {
        MemType type;
        bool isExport;
        std::string name;
        UbseMemState state;
        uint32_t blockSize;
        size_t importNumaCount;
    };
    std::vector<SchedRecord> schedRecords;

    int queryFdCalls{0};
    std::vector<UbseMemDebtQueryRequest> queryFdRequests;
    std::vector<std::pair<UbseResult, UbseMemFdBorrowExportObj>> queryFdResponses;
    std::function<void(const UbseMemDebtQueryRequest&)> onQueryFdCall;
    int queryNumaCalls{0};
    UbseMemNumaBorrowExportObj queryNumaObj{};
    int queryAddrCalls{0};
    UbseMemAddrBorrowExportObj queryAddrObj{};

    std::vector<UbseMemFdBorrowExportObj> forwardedFdExports;
    std::vector<UbseMemNumaBorrowExportObj> forwardedNumaExports;
    std::vector<UbseMemAddrBorrowExportObj> forwardedAddrExports;
    std::vector<std::function<void()>> deferredLoopbackTasks;
};

ClosFaultFixtureState g_closFaultState{};

UbseResult MockTopoDoubleLayerGlobalMaster(UbseElectionModule*, HaTopologyInfo& topoInfo)
{
    topoInfo.currentNode.nodeId = "globalMaster";
    topoInfo.currentNode.globalRole = GlobalRoleType::GLOBAL_MASTER;
    return UBSE_OK;
}

UbseResult MockTopoDoubleLayerNonGlobalMaster(UbseElectionModule*, HaTopologyInfo& topoInfo)
{
    topoInfo.currentNode.nodeId = "groupMaster1";
    topoInfo.currentNode.globalRole = GlobalRoleType::GLOBAL_NONE;
    return UBSE_OK;
}

UbseResult MockTopoDoubleLayerFromState(UbseElectionModule* mod, HaTopologyInfo& topoInfo)
{
    return g_closFaultState.isGlobalMaster ? MockTopoDoubleLayerGlobalMaster(mod, topoInfo) :
                                             MockTopoDoubleLayerNonGlobalMaster(mod, topoInfo);
}

nodeController::UbseNodeInfo LookupNodeByIdFromState(nodeController::UbseNodeController*, const std::string& id)
{
    ++g_closFaultState.getNodeByIdCalls;
    auto it = g_closFaultState.nodes.find(id);
    return it == g_closFaultState.nodes.end() ? nodeController::UbseNodeInfo{} : it->second;
}

std::unordered_map<std::string, nodeController::UbseNodeInfo> GetAllNodesFromState(nodeController::UbseNodeController*)
{
    return g_closFaultState.nodes;
}

uint32_t InvokeCascadeDeleteFromState(const std::string&)
{
    const size_t idx = static_cast<size_t>(g_closFaultState.cascadeCalls++);
    if (g_closFaultState.onCascadeCall) {
        g_closFaultState.onCascadeCall();
    }
    if (idx < g_closFaultState.cascadeResults.size()) {
        return g_closFaultState.cascadeResults[idx];
    }
    return UBSE_OK;
}

uint32_t CaptureRegisterAlarm(ALARM_FAULT_TYPE event, std::string name, AlarmFaultHandler, AlarmHandlerPriority)
{
    if (g_closFaultState.failRegister && event == g_closFaultState.failRegisterEvent &&
        name == CLOS_IMPORT_MEM_FAULT_ALARM_NAME) {
        return UBSE_ERROR;
    }
    g_closFaultState.registeredAlarms.emplace_back(event, name);
    return UBSE_OK;
}

uint32_t CaptureUnregisterAlarm(ALARM_FAULT_TYPE event, std::string& name)
{
    g_closFaultState.unregisteredAlarms.emplace_back(event, name);
    return UBSE_OK;
}

UbseResult CaptureCreateExecutor(const std::string& name)
{
    if (!g_closFaultState.failCreateExecutorName.empty() && name == g_closFaultState.failCreateExecutorName) {
        return UBSE_ERROR;
    }
    g_closFaultState.createdExecutors.push_back(name);
    return UBSE_OK;
}

UbseResult CaptureRemoveExecutor(const std::string& name)
{
    g_closFaultState.removedExecutors.push_back(name);
    return UBSE_OK;
}

uint32_t CaptureFailResp(UbseMemOperationResp& resp, const std::string& name, const std::string& reqNodeId, std::string,
                         uint32_t errCode, MemOperationType op)
{
    g_closFaultState.failureResps.push_back({op, name, reqNodeId, resp.requestId, errCode});
    return UBSE_OK;
}

template <MemType Type, bool IsExport, class Obj>
uint32_t CaptureSchedChange(ubse::mem::scheduler::SchedulerImpl*, Obj& obj)
{
    g_closFaultState.schedRecords.push_back({Type, IsExport, obj.req.name, obj.status.state, obj.algoResult.blockSize,
                                             obj.algoResult.importNumaInfos.size()});
    return UBSE_OK;
}

UbseResult InvokeQueryFdExportFromState(UbseMemDebtQueryRequest req, UbseMemFdBorrowExportObj& obj, bool)
{
    g_closFaultState.queryFdRequests.push_back(req);
    const size_t idx = static_cast<size_t>(g_closFaultState.queryFdCalls++);
    if (g_closFaultState.onQueryFdCall) {
        g_closFaultState.onQueryFdCall(req);
    }
    if (idx < g_closFaultState.queryFdResponses.size()) {
        obj = g_closFaultState.queryFdResponses[idx].second;
        return g_closFaultState.queryFdResponses[idx].first;
    }
    return UBSE_ERR_NOT_EXIST;
}

UbseResult InvokeQueryNumaExportFromState(UbseMemDebtQueryRequest, UbseMemNumaBorrowExportObj& obj, bool)
{
    ++g_closFaultState.queryNumaCalls;
    obj = g_closFaultState.queryNumaObj;
    return UBSE_OK;
}

UbseResult InvokeQueryAddrExportFromState(UbseMemDebtQueryRequest, UbseMemAddrBorrowExportObj& obj, bool)
{
    ++g_closFaultState.queryAddrCalls;
    obj = g_closFaultState.queryAddrObj;
    return UBSE_OK;
}

UbseResult CaptureForwardFdExport(const UbseMemFdBorrowExportObj& obj)
{
    g_closFaultState.forwardedFdExports.push_back(obj);
    return UBSE_OK;
}

UbseResult CaptureForwardNumaExport(const UbseMemNumaBorrowExportObj& obj)
{
    g_closFaultState.forwardedNumaExports.push_back(obj);
    return UBSE_OK;
}

UbseResult CaptureForwardAddrExport(const UbseMemAddrBorrowExportObj& obj)
{
    g_closFaultState.forwardedAddrExports.push_back(obj);
    return UBSE_OK;
}

UbseResult LoopbackFdQueryRpcSend(com::UbseComModule*, const com::SendParam& param,
                                  mem::controller::message::UbseMemDebtQueryRequestSimpoPtr& reqSimpo,
                                  ubse::message::UbseBaseMessagePtr& rspMsg, bool)
{
    EXPECT_EQ("globalMaster", param.GetRemoteId());
    if (reqSimpo->Serialize() != UBSE_OK) {
        return UBSE_ERROR;
    }
    UbseByteBuffer reqBuf{reqSimpo->SerializedData(), reqSimpo->SerializedDataSize(), nullptr};
    UbseByteBuffer rspBuf{};
    const auto ret = QueryFdExportHandler(reqBuf, rspBuf);
    if (ret != UBSE_OK) {
        if (rspBuf.freeFunc != nullptr) {
            rspBuf.freeFunc(rspBuf.data);
        }
        return ret;
    }
    const auto setRet = rspMsg->SetInputRawData(rspBuf.data, static_cast<uint32_t>(rspBuf.len));
    const auto deserRet = setRet == UBSE_OK ? rspMsg->Deserialize() : setRet;
    if (rspBuf.freeFunc != nullptr) {
        rspBuf.freeFunc(rspBuf.data);
    }
    return deserRet;
}

UbseResult CaptureLoopbackForwardFdExport(const UbseMemFdBorrowExportObj& obj)
{
    g_closFaultState.forwardedFdExports.push_back(obj);
    g_closFaultState.deferredLoopbackTasks.push_back(
        [obj]() { EXPECT_EQ(UBSE_OK, CascadeMasterHandlerGlobalFdExportObj(obj)); });
    return UBSE_OK;
}

void SetupDoubleLayerGlobalMasterMocks(bool stubGetNodeById = true)
{
    MockHierarchicalMode(true);
    auto electionModule = std::make_shared<UbseElectionModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseElectionModule>).stubs().will(returnValue(electionModule));
    MOCKER(&UbseElectionModule::GetCurNodeGlobalTopoInfo).stubs().will(invoke(MockTopoDoubleLayerFromState));
    if (stubGetNodeById) {
        MOCKER_CPP(&nodeController::UbseNodeController::GetNodeById).stubs().will(invoke(LookupNodeByIdFromState));
    }
    MOCKER_CPP(&nodeController::UbseNodeController::GetNodeByIdSilent).stubs().will(invoke(LookupNodeByIdFromState));
    MOCKER_CPP(&nodeController::UbseNodeController::GetAllNodes).stubs().will(invoke(GetAllNodesFromState));
}

nodeController::UbseNodeInfo MakeNodeInfo(const std::string& id, nodeController::UbseNodeClusterState state)
{
    nodeController::UbseNodeInfo info{};
    info.nodeId = id;
    info.clusterState = state;
    return info;
}

struct ClosCleanupHarness {
    UbseGlobalLedgerSummaryStore::TimePoint now{std::chrono::seconds(1000)};
    std::vector<std::function<void()>> tasks;
    bool acceptTask = true;

    explicit ClosCleanupHarness(bool clock = true, bool exec = true)
    {
        if (clock) {
            UbseMemFaultManager::SetClosCleanupClockForTest([this] { return now; });
        }
        if (exec) {
            CaptureTasks();
        }
    }

    void CaptureTasks()
    {
        UbseMemFaultManager::SetClosCleanupExecutorForTest([this](std::function<void()> task) {
            if (acceptTask) {
                tasks.push_back(std::move(task));
            }
            return acceptTask;
        });
    }

    void RunLast()
    {
        auto task = tasks.back();
        task();
    }
};

struct ScopedAuthorityPolicy {
    ScopedAuthorityPolicy(UbseGlobalLedgerSummaryStore::TimePoint& now, int live, int tomb, int fault, int sweep)
    {
        using std::chrono::seconds;
        auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
        store.SetAuthorityClockForTest([&now] { return now; });
        store.SetAuthorityPolicyForTest({seconds(live), seconds(tomb), seconds(fault), seconds(sweep)});
    }

    ~ScopedAuthorityPolicy()
    {
        UbseGlobalLedgerSummaryStore::GetInstance().ResetAuthorityPolicyForTest();
    }
};

using NodeState = nodeController::UbseNodeClusterState;

void SetNode(const std::string& id, NodeState state)
{
    g_closFaultState.nodes[id] = MakeNodeInfo(id, state);
}

UbseGlobalLedgerSummaryItem Item(const std::string& name, const std::string& importNode, UbseMemState state,
                                 uint64_t reqId = 0, const std::string& exportNode = "", uint64_t size = 0)
{
    UbseGlobalLedgerSummaryItem item{};
    item.name = name;
    item.importNodeId = importNode;
    item.state = state;
    item.requestId = reqId;
    if (!exportNode.empty()) {
        item.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = exportNode, .size = size});
    }
    return item;
}

template <class Obj>
Obj PeerExport(const std::string& name, const std::string& importNode, const std::string& exportNode,
               uint64_t reqId = 0, UbseMemState state = UBSE_MEM_EXPORT_SUCCESS)
{
    Obj obj{};
    obj.req.name = name;
    obj.req.importNodeId = importNode;
    obj.req.requestId = reqId;
    obj.status.state = state;
    if constexpr (std::is_same_v<Obj, UbseMemAddrBorrowExportObj>) {
        obj.req.exportNodeId = exportNode;
    }
    obj.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = exportNode});
    obj.algoResult.importNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = importNode});
    return obj;
}

template <MemType Type, bool IsExport, class Obj>
void StubSchedCapture()
{
    MOCKER_CPP(&ubse::mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<Obj>)
        .stubs()
        .will(invoke(CaptureSchedChange<Type, IsExport, Obj>));
}

void StubAllSchedCaptures()
{
    StubSchedCapture<MemType::FD, true, UbseMemFdBorrowExportObj>();
    StubSchedCapture<MemType::FD, false, UbseMemFdBorrowImportObj>();
    StubSchedCapture<MemType::NUMA, true, UbseMemNumaBorrowExportObj>();
    StubSchedCapture<MemType::NUMA, false, UbseMemNumaBorrowImportObj>();
    StubSchedCapture<MemType::ADDR, true, UbseMemAddrBorrowExportObj>();
    StubSchedCapture<MemType::ADDR, false, UbseMemAddrBorrowImportObj>();
    StubSchedCapture<MemType::SHM, true, UbseMemShareBorrowExportObj>();
    StubSchedCapture<MemType::SHM, false, UbseMemShareBorrowImportObj>();
}

template <class Obj>
void ExpectReclaimed(const Obj& obj)
{
    const uint64_t reclaimId = obj.req.requestId;
    EXPECT_EQ(static_cast<uint64_t>(UbseRequestType::INTERNAL_RECLAIM), reclaimId >> REQUEST_TYPE_SHIFT);
    EXPECT_EQ(UbseRequestType::INTERNAL_RECLAIM, UbseRequestIdUtil::ParseRequestType(reclaimId));
    EXPECT_FALSE(IsSdkRequest(reclaimId));
    EXPECT_EQ(reclaimId, obj.returnReq.requestId);
    EXPECT_TRUE(obj.returnReq.requestNodeId.empty());
    EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, obj.status.state);
    EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYED, obj.status.expectState);
}

void ExpectExportIntact(const std::string& name, const std::string& impNode, uint64_t reqId)
{
    UbseGlobalLedgerSummaryItem out{};
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    ASSERT_EQ(UBSE_OK, store.GetFdExportItem(name, impNode, out));
    EXPECT_EQ(UBSE_MEM_EXPORT_SUCCESS, out.state);
    EXPECT_EQ(reqId, out.requestId);
}
} // namespace

static void ResetClosFaultFixtureState()
{
    g_closFaultState = {};
}

TEST_F(TestUbseMemControllerFaultHandle, InitAndDeInitMemFaultManager_ClosRegistersAndUnregistersAllThreeEvents)
{
    MOCKER(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
    MOCKER(&UbseMemFaultManager::CreateTaskExecutor).stubs().will(invoke(CaptureCreateExecutor));
    MOCKER(&UbseMemFaultManager::RemoveTaskExecutor).stubs().will(invoke(CaptureRemoveExecutor));
    MOCKER(UbseRegRpcService).stubs().will(returnValue(UBSE_OK));
    MOCKER(RegisterAlarmFaultHandler, uint32_t(ALARM_FAULT_TYPE, std::string, AlarmFaultHandler, AlarmHandlerPriority))
        .stubs()
        .will(invoke(CaptureRegisterAlarm));
    MOCKER(UnRegisterAlarmFaultHandler).stubs().will(invoke(CaptureUnregisterAlarm));
    MOCKER_CPP(UbseSubEvent).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(ubse::event::UbseUnSubEvent).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(ubse::timer::UbseTimerHandlerRegister).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(ubse::timer::UbseTimerHandlerUnregister).stubs();
    MOCKER(UbseElectionChangeAttachHandler).expects(never());
    MOCKER(UbseElectionChangeDeAttachHandler).expects(never());

    auto hasExecutor = [](const auto& vec, const char* name) {
        return std::find(vec.begin(), vec.end(), name) != vec.end();
    };
    auto hasAlarm = [](const auto& vec, ALARM_FAULT_TYPE ev) {
        return std::any_of(vec.begin(), vec.end(), [&](const auto& p) {
            return p.first == ev && p.second == CLOS_IMPORT_MEM_FAULT_ALARM_NAME;
        });
    };

    // 1. Success creates ClosFaultCleanup executor and registers all 3 CLOS fault events.
    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::InitMemFaultManager());
    EXPECT_TRUE(hasExecutor(g_closFaultState.createdExecutors, CLOS_CLEANUP_NAME));
    EXPECT_TRUE(hasAlarm(g_closFaultState.registeredAlarms, ALARM_PANIC_EVENT));
    EXPECT_TRUE(hasAlarm(g_closFaultState.registeredAlarms, ALARM_KERNEL_REBOOT_EVENT));
    EXPECT_TRUE(hasAlarm(g_closFaultState.registeredAlarms, ALARM_REBOOT_EVENT));

    // 2. DeInit unregisters all 3 CLOS fault events and removes executor.
    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::DeInitMemFaultManager());
    EXPECT_TRUE(hasAlarm(g_closFaultState.unregisteredAlarms, ALARM_PANIC_EVENT));
    EXPECT_TRUE(hasAlarm(g_closFaultState.unregisteredAlarms, ALARM_KERNEL_REBOOT_EVENT));
    EXPECT_TRUE(hasAlarm(g_closFaultState.unregisteredAlarms, ALARM_REBOOT_EVENT));
    EXPECT_TRUE(hasExecutor(g_closFaultState.removedExecutors, CLOS_CLEANUP_NAME));

    // 3. Partial alarm registration failure on 3rd event rolls back the first 2 events and executor.
    g_closFaultState = {};
    g_closFaultState.failRegister = true;
    g_closFaultState.failRegisterEvent = ALARM_REBOOT_EVENT;
    EXPECT_EQ(UBSE_ERROR, UbseMemFaultManager::InitMemFaultManager());
    EXPECT_TRUE(hasAlarm(g_closFaultState.unregisteredAlarms, ALARM_PANIC_EVENT));
    EXPECT_TRUE(hasAlarm(g_closFaultState.unregisteredAlarms, ALARM_KERNEL_REBOOT_EVENT));
    EXPECT_FALSE(hasAlarm(g_closFaultState.unregisteredAlarms, ALARM_REBOOT_EVENT));
    EXPECT_TRUE(hasExecutor(g_closFaultState.removedExecutors, CLOS_CLEANUP_NAME));

    // 4. ClosFaultCleanup executor creation failure returns UBSE_ERROR without alarm registration.
    g_closFaultState = {};
    g_closFaultState.failCreateExecutorName = CLOS_CLEANUP_NAME;
    EXPECT_EQ(UBSE_ERROR, UbseMemFaultManager::InitMemFaultManager());
    EXPECT_FALSE(hasExecutor(g_closFaultState.createdExecutors, CLOS_CLEANUP_NAME));
    EXPECT_FALSE(hasAlarm(g_closFaultState.registeredAlarms, ALARM_PANIC_EVENT));
    EXPECT_FALSE(hasAlarm(g_closFaultState.registeredAlarms, ALARM_KERNEL_REBOOT_EVENT));
    EXPECT_FALSE(hasAlarm(g_closFaultState.registeredAlarms, ALARM_REBOOT_EVENT));
}

TEST_F(TestUbseMemControllerFaultHandle, ClosImportMemFaultHandler_RejectsEmptyReturnsWithoutLockAndCoalesces)
{
    ClosCleanupHarness cleanup(false);

    // Rejects empty faultNodeId.
    EXPECT_EQ(UBSE_ERROR_INVAL, UbseMemFaultManager::ClosImportMemFaultHandler(ALARM_PANIC_EVENT, ""));
    EXPECT_TRUE(cleanup.tasks.empty());
    EXPECT_EQ(0U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());

    // Returns UBSE_OK immediately without acquiring LoggingLockGuard while another thread holds it
    // for a real resource on dead-node.
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    store.PutNodeFdImportItem("dead-node", Item("held_key", "dead-node", UBSE_MEM_IMPORT_SUCCESS));
    UbseMemFdBorrowImportObj localImp{};
    localImp.req.name = "held_key";
    localImp.req.importNodeId = "dead-node";
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowImportObj>().PutResource("dead-node", "held_key",
                                                                                        localImp);

    std::mutex syncMu;
    std::condition_variable cv;
    bool locked = false;
    bool release = false;
    const std::string lockKey = GenerateExportObjKey("held_key", "dead-node");
    std::thread holder([&]() {
        LoggingLockGuard heldLock(lockKey);
        {
            std::lock_guard lk(syncMu);
            locked = true;
        }
        cv.notify_one();
        std::unique_lock lk(syncMu);
        cv.wait(lk, [&] { return release; });
    });
    struct ReleaseGuard {
        std::mutex& mu;
        std::condition_variable& cond;
        bool& done;
        std::thread& worker;
        void Unlock()
        {
            if (worker.joinable()) {
                {
                    std::lock_guard lk(mu);
                    done = true;
                }
                cond.notify_one();
                worker.join();
            }
        }
        ~ReleaseGuard()
        {
            Unlock();
        }
    } releaseGuard{syncMu, cv, release, holder};
    {
        std::unique_lock lk(syncMu);
        cv.wait(lk, [&] { return locked; });
    }
    auto callFuture = std::async(std::launch::async, []() {
        return UbseMemFaultManager::ClosImportMemFaultHandler(ALARM_PANIC_EVENT, "dead-node");
    });
    const auto waitStatus = callFuture.wait_for(std::chrono::seconds(2));
    releaseGuard.Unlock();
    ASSERT_EQ(std::future_status::ready, waitStatus);
    EXPECT_EQ(UBSE_OK, callFuture.get());

    // Coalesces second enqueue while task is already scheduled.
    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::ClosImportMemFaultHandler(ALARM_REBOOT_EVENT, "dead-node-2"));
    EXPECT_EQ(1U, cleanup.tasks.size());
    EXPECT_EQ(2U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
}

TEST_F(TestUbseMemControllerFaultHandle, ClosImportMemFaultHandler_ExecutorRejectionRecoversOnTimerTick)
{
    ClosCleanupHarness cleanup(false);
    cleanup.acceptTask = false;

    SetupDoubleLayerGlobalMasterMocks();
    SetNode("dead-node", NodeState::UBSE_NODE_FAULT);
    MOCKER(DeleteShareImportDebtInfoByNodeId).stubs().will(invoke(InvokeCascadeDeleteFromState));

    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::ClosImportMemFaultHandler(ALARM_KERNEL_REBOOT_EVENT, "dead-node"));
    EXPECT_TRUE(cleanup.tasks.empty());
    EXPECT_EQ(1U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());

    // Next 5s timer tick re-schedules cleanly once executor accepts again.
    cleanup.acceptTask = true;
    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::FaultDeliverTimerHandler());
    ASSERT_EQ(1U, cleanup.tasks.size());
    cleanup.RunLast();
    EXPECT_EQ(1, g_closFaultState.cascadeCalls);
    EXPECT_EQ(0U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());

    // Production closCleanupExecutorPtr->Execute() rejection resets closCleanupScheduled_ under closCleanupMutex_
    // so an immediate subsequent schedule succeeds.
    UbseMemFaultManager::SetClosCleanupExecutorForTest({});
    using ExecuteFuncType = bool (UbseTaskExecutor::*)(const std::function<void()>&);
    MOCKER(static_cast<ExecuteFuncType>(&UbseTaskExecutor::Execute))
        .expects(exactly(2))
        .will(returnValue(false))
        .then(returnValue(true));
    closCleanupExecutorPtr = UbseTaskExecutor::Create("clos_exec_ut", 1, 16);

    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::ClosImportMemFaultHandler(ALARM_PANIC_EVENT, "dead-node"));
    EXPECT_FALSE(closCleanupScheduled_.load());
    EXPECT_EQ(1U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());

    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::ClosImportMemFaultHandler(ALARM_REBOOT_EVENT, "dead-node"));
    EXPECT_TRUE(closCleanupScheduled_.load());
    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::FaultDeliverTimerHandler());
    closCleanupExecutorPtr = nullptr;
}

TEST_F(TestUbseMemControllerFaultHandle, ClosFaultCleanup_MidPassReenqueueBumpsGenerationAndReschedules)
{
    ClosCleanupHarness cleanup(false);

    SetupDoubleLayerGlobalMasterMocks();
    SetNode("dead-node", NodeState::UBSE_NODE_FAULT);
    bool reEnqueued = false;
    g_closFaultState.onCascadeCall = [&]() {
        if (!reEnqueued) {
            reEnqueued = true;
            EXPECT_EQ(UBSE_OK, UbseMemFaultManager::ClosImportMemFaultHandler(ALARM_REBOOT_EVENT, "dead-node"));
        }
    };
    MOCKER(DeleteShareImportDebtInfoByNodeId).stubs().will(invoke(InvokeCascadeDeleteFromState));

    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::ClosImportMemFaultHandler(ALARM_PANIC_EVENT, "dead-node"));
    ASSERT_EQ(1U, cleanup.tasks.size());

    // Pass 1 sees mid-pass generation bump -> keeps entry AND Completion guard schedules pass 2.
    cleanup.RunLast();
    EXPECT_EQ(1, g_closFaultState.cascadeCalls);
    EXPECT_EQ(1U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
    ASSERT_EQ(2U, cleanup.tasks.size());

    // Pass 2 completes with no further generation bump -> erases entry.
    cleanup.RunLast();
    EXPECT_EQ(2, g_closFaultState.cascadeCalls);
    EXPECT_EQ(0U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
}

namespace {
struct CleanupDisposition {
    const char* node;
    std::optional<NodeState> state;
    const char* summary = nullptr;
    UbseResult expected = UBSE_OK;
};

// Queue each batch before running the worker: coalescing is part of the check.
template <size_t N>
void EnqueueCleanupBatch(ClosCleanupHarness& cleanup, const CleanupDisposition (&nodes)[N], int advanceSeconds = 0)
{
    for (const auto& row : nodes) {
        if (row.state) {
            SetNode(row.node, *row.state);
        }
    }
    if (advanceSeconds) {
        cleanup.now += std::chrono::seconds(advanceSeconds);
    }
    for (const auto& row : nodes) {
        SCOPED_TRACE(row.node);
        EXPECT_EQ(UBSE_OK, UbseMemFaultManager::ClosImportMemFaultHandler(ALARM_PANIC_EVENT, row.node));
    }
}
} // namespace

TEST_F(TestUbseMemControllerFaultHandle, ClosFaultCleanup_LiveNodeDropsEntryWithoutRpcOrTombstoneRefresh)
{
    ClosCleanupHarness cleanup;
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    ScopedAuthorityPolicy policy{cleanup.now, 600, 300, 60, 600};

    SetupDoubleLayerGlobalMasterMocks();
    MOCKER(DeleteShareImportDebtInfoByNodeId).expects(never());

    // Pre-seed a fault tombstone on "n_working" at t0 (expires at t0+60s).
    auto oldItem = Item("tomb_check", "n_working", UBSE_MEM_STATE_INIT);
    store.PutNodeFdImportItem("n_working", oldItem);
    ASSERT_EQ(1U, store.RemoveFaultItemsForKey("n_working", GenerateFdSummaryKey("tomb_check", "n_working")).size());

    // Seed live items on nodes in WORKING, INIT, SMOOTHING.
    auto keepItem = Item("keep_live", "n_working", UBSE_MEM_STATE_INIT);
    store.PutNodeFdImportItem("n_working", keepItem);
    const CleanupDisposition nodes[] = {
        {"n_working", NodeState::UBSE_NODE_WORKING},
        {"n_init", NodeState::UBSE_NODE_INIT},
        {"n_smooth", NodeState::UBSE_NODE_SMOOTHING},
    };
    EnqueueCleanupBatch(cleanup, nodes, 40);
    ASSERT_EQ(1U, cleanup.tasks.size());
    cleanup.RunLast();

    // All 3 live nodes dropped cleanly with zero RPCs, intact items, and NO tombstone refresh.
    EXPECT_EQ(0U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
    UbseGlobalLedgerSummaryItem out{};
    EXPECT_EQ(UBSE_OK, store.GetFdImportItem("keep_live", "n_working", out));

    // At t0+60s original tombstone expires (proving it was NOT refreshed at t0+40s).
    cleanup.now += std::chrono::seconds(20);
    UbseGlobalNodeLedgerSummary report{};
    report.nodeId = "n_working";
    report.fdSummary.importItems[GenerateFdSummaryKey("tomb_check", "n_working")] = oldItem;
    ASSERT_EQ(UBSE_OK, store.PutNodeSummary(report));
    EXPECT_EQ(UBSE_OK, store.GetFdImportItem("tomb_check", "n_working", out));
}

TEST_F(TestUbseMemControllerFaultHandle, ClosFaultCleanup_UncertainAndAbsentNodesDeferExpireAndRecheckAfterCascade)
{
    ClosCleanupHarness cleanup;
    const auto baseTime = cleanup.now;
    SetupDoubleLayerGlobalMasterMocks(false);
    MOCKER_CPP(&nodeController::UbseNodeController::GetNodeById).expects(never());
    MOCKER(DeleteShareImportDebtInfoByNodeId).stubs().will(invoke(InvokeCascadeDeleteFromState));
    MOCKER(QueryFdExport).expects(never());

    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    SetNode("peerE", NodeState::UBSE_NODE_WORKING);
    store.PutNodeFdExportItem("peerE", Item("orphan_prebmc", "n_prebmc", UBSE_MEM_EXPORT_SUCCESS, 0, "peerE"));
    const CleanupDisposition initial[] = {
        {"n_prebmc", NodeState::UBSE_NODE_PRE_BMC, "fd_prebmc"},
        {"n_unknown", NodeState::UBSE_NODE_UNKNOWN, "fd_unknown"},
        {"n_dead", std::nullopt, "fd_dead"},
        {"n_survivor", std::nullopt, "fd_survivor"},
        {"n_gone", std::nullopt, "fd_gone"},
    };
    for (const auto& row : initial) {
        store.PutNodeFdImportItem(row.node, Item(row.summary, row.node, UBSE_MEM_IMPORT_SUCCESS));
    }
    SetNode("n_prebmc", NodeState::UBSE_NODE_PRE_BMC);
    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::ClosImportMemFaultHandler(ALARM_REBOOT_EVENT, "n_prebmc"));
    const CleanupDisposition rest[] = {initial[1], initial[2], initial[3], initial[4]};
    EnqueueCleanupBatch(cleanup, rest);
    ASSERT_EQ(1U, cleanup.tasks.size());
    cleanup.RunLast();

    UbseGlobalLedgerSummaryItem out{};
    EXPECT_EQ(5U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
    EXPECT_EQ(0, g_closFaultState.cascadeCalls);
    for (const auto& row : initial) {
        EXPECT_EQ(UBSE_OK, store.GetFdImportItem(row.summary, row.node, out));
    }
    EXPECT_EQ(UBSE_OK, store.GetFdExportItem("orphan_prebmc", "n_prebmc", out));

    // Disappearing PRE_BMC stays deferred; absent nodes resolve on FAULT (cleaned) or WORKING (dropped).
    g_closFaultState.nodes.erase("n_prebmc");
    SetNode("n_dead", NodeState::UBSE_NODE_FAULT);
    SetNode("n_survivor", NodeState::UBSE_NODE_WORKING);
    cleanup.now += std::chrono::seconds(30);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(1, g_closFaultState.cascadeCalls);
    EXPECT_EQ(3U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetFdImportItem("fd_dead", "n_dead", out));
    EXPECT_EQ(UBSE_OK, store.GetFdImportItem("fd_survivor", "n_survivor", out));
    EXPECT_EQ(UBSE_OK, store.GetFdImportItem("fd_prebmc", "n_prebmc", out));
    EXPECT_EQ(UBSE_OK, store.GetFdExportItem("orphan_prebmc", "n_prebmc", out));

    // Restoring n_prebmc to SMOOTHING drops it while keeping all debts intact.
    SetNode("n_prebmc", NodeState::UBSE_NODE_SMOOTHING);
    cleanup.now += std::chrono::seconds(30);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(2U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
    EXPECT_EQ(UBSE_OK, store.GetFdImportItem("fd_prebmc", "n_prebmc", out));

    // Stuck UNKNOWN and absent entries stay deferred at 24h - 1s and expire at 24h without cleanup.
    cleanup.now = baseTime + std::chrono::hours(24) - std::chrono::seconds(1);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(2U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
    EXPECT_EQ(1, g_closFaultState.cascadeCalls);

    cleanup.now = baseTime + std::chrono::hours(24);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(0U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
    EXPECT_EQ(1, g_closFaultState.cascadeCalls);
    EXPECT_EQ(UBSE_OK, store.GetFdImportItem("fd_unknown", "n_unknown", out));
    EXPECT_EQ(UBSE_OK, store.GetFdImportItem("fd_gone", "n_gone", out));

    // Mid-cascade disappearance triggers post-cascade canClean() recheck and skips CleanupFaultSummaries.
    SetNode("n_vanish", NodeState::UBSE_NODE_FAULT);
    store.PutNodeFdImportItem("n_vanish", Item("fd_vanish", "n_vanish", UBSE_MEM_IMPORT_SUCCESS));
    g_closFaultState.onCascadeCall = []() {
        g_closFaultState.nodes.erase("n_vanish");
    };
    EnqueueClosCleanup("n_vanish", false);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(2, g_closFaultState.cascadeCalls);
    EXPECT_EQ(UBSE_OK, store.GetFdImportItem("fd_vanish", "n_vanish", out));
    EXPECT_EQ(1U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
}

TEST_F(TestUbseMemControllerFaultHandle, ClosFaultCleanup_NonGlobalMasterDoubleLayerDoesNeitherCleanupNorSweep)
{
    MockHierarchicalMode(true);
    auto electionModule = std::make_shared<UbseElectionModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseElectionModule>).stubs().will(returnValue(electionModule));
    MOCKER(&UbseElectionModule::GetCurNodeGlobalTopoInfo).stubs().will(invoke(MockTopoDoubleLayerNonGlobalMaster));
    MOCKER(DeleteShareImportDebtInfoByNodeId).expects(never());
    MOCKER(QueryFdExport).expects(never());

    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = Item("non_gm_fd", "dead", UBSE_MEM_EXPORT_SUCCESS);
    store.PutNodeFdExportItem("peerE", item);

    EnqueueClosCleanup("dead", false);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(0U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
    UbseGlobalLedgerSummaryItem out{};
    EXPECT_EQ(UBSE_OK, store.GetFdExportItem("non_gm_fd", "dead", out));
}

TEST_F(TestUbseMemControllerFaultHandle,
       ClosFaultCleanup_SingleLayerClosMasterCleansLocalLedgerWithoutGlobalSummaryOrSweep)
{
    MockHierarchicalMode(false);
    MOCKER(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
    UbseRoleInfo masterRole("localMaster", ELECTION_ROLE_MASTER);
    MOCKER_CPP(UbseGetCurrentNodeInfo).stubs().with(outBound(masterRole)).will(returnValue(UBSE_OK));
    MOCKER_CPP(UbseCheckWithoutGlobalMasterNodeId).stubs().will(returnValue(true));
    SetNode("dead-node", NodeState::UBSE_NODE_FAULT);
    MOCKER_CPP(&nodeController::UbseNodeController::GetNodeById).expects(never());
    MOCKER_CPP(&nodeController::UbseNodeController::GetNodeByIdSilent).stubs().will(invoke(LookupNodeByIdFromState));
    MOCKER(QueryFdExport).expects(never());

    auto& ledger = UbseMemDebtLedger::GetInstance();
    auto seedLocal = [&](const std::string& node, const std::string& impName, const std::string& expName) {
        UbseMemFdBorrowImportObj localImp{};
        localImp.req.name = impName;
        localImp.req.importNodeId = node;
        localImp.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "peer", .size = 4096});
        ledger.GetDebtMap<UbseMemFdBorrowImportObj>().PutResource(node, impName, localImp);

        UbseMemFdBorrowExportObj localExp{};
        localExp.req.name = expName;
        localExp.req.importNodeId = "peer";
        localExp.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = node, .size = 4096});
        ledger.GetDebtMap<UbseMemFdBorrowExportObj>().PutResource(node, GenerateExportObjKey(expName, "peer"),
                                                                  localExp);
    };
    seedLocal("dead-node", "sl_fd_imp", "sl_fd_exp");
    seedLocal("absent-node", "sl_absent_fd_imp", "sl_absent_fd_exp");

    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    store.PutNodeFdImportItem("dead-node", Item("untouched_summary", "dead-node", UBSE_MEM_STATE_INIT));

    using Scheduler = ubse::mem::scheduler::SchedulerImpl;
    MOCKER_CPP(&Scheduler::MemoryObjChangeHandler<UbseMemFdBorrowImportObj>)
        .expects(once())
        .will(invoke(CaptureSchedChange<MemType::FD, false, UbseMemFdBorrowImportObj>));
    MOCKER_CPP(&Scheduler::MemoryObjChangeHandler<UbseMemFdBorrowExportObj>)
        .expects(once())
        .will(invoke(CaptureSchedChange<MemType::FD, true, UbseMemFdBorrowExportObj>));

    EnqueueClosCleanup("dead-node", false);
    EnqueueClosCleanup("absent-node", false);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();

    EXPECT_EQ(1U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
    EXPECT_EQ(nullptr, ledger.GetDebtMap<UbseMemFdBorrowImportObj>().GetResource("dead-node", "sl_fd_imp"));
    EXPECT_EQ(nullptr, ledger.GetDebtMap<UbseMemFdBorrowExportObj>().GetResource(
                           "dead-node", GenerateExportObjKey("sl_fd_exp", "peer")));
    EXPECT_NE(nullptr, ledger.GetDebtMap<UbseMemFdBorrowImportObj>().GetResource("absent-node", "sl_absent_fd_imp"));
    EXPECT_NE(nullptr, ledger.GetDebtMap<UbseMemFdBorrowExportObj>().GetResource(
                           "absent-node", GenerateExportObjKey("sl_absent_fd_exp", "peer")));
    ASSERT_EQ(2U, g_closFaultState.schedRecords.size());
    UbseGlobalLedgerSummaryItem out{};
    EXPECT_EQ(UBSE_OK, store.GetFdImportItem("untouched_summary", "dead-node", out));
}

TEST_F(TestUbseMemControllerFaultHandle,
       ClosFaultCleanup_DoubleLayerRemovesFaultItemsPreservesPeerImportsNotifiesSchedulerAndDedupsFailures)
{
    SetupDoubleLayerGlobalMasterMocks();
    SetNode("dead", NodeState::UBSE_NODE_FAULT);
    SetNode("peer", NodeState::UBSE_NODE_WORKING);
    SetNode("reqNode", NodeState::UBSE_NODE_WORKING);
    MOCKER(DeleteShareImportDebtInfoByNodeId).expects(once()).will(returnValue(UBSE_OK));
    MOCKER(&BuildOperationRespWhenFail).stubs().will(invoke(CaptureFailResp));
    StubAllSchedCaptures();

    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto makeItem = [](const std::string& name, const std::string& impNode, const std::string& expNode,
                       UbseMemState state, uint64_t reqId, const std::string& reqNode) {
        auto item = Item(name, impNode, state, reqId, expNode, 128ULL * 1024 * 1024);
        item.requestNodeId = reqNode;
        item.blockSize = 0; // Verify the default block size fallback.
        return item;
    };

    // Faulted-node imports: in-flight surviving req, steady state (no fail resp), dead requester (no fail resp).
    store.PutNodeFdImportItem("dead",
                              makeItem("dead_imp_fd_live", "dead", "peer", UBSE_MEM_IMPORT_RUNNING, 101, "reqNode"));
    store.PutNodeNumaImportItem("dead",
                                makeItem("dead_imp_numa_steady", "dead", "peer", UBSE_MEM_IMPORT_SUCCESS, 102, ""));
    store.PutNodeAddrImportItem(
        "dead", makeItem("dead_imp_addr_deadreq", "dead", "peer", UBSE_MEM_IMPORT_DESTROYING, 103, "dead"));

    // Faulted-node exports + matching in-flight peer imports (same key/reqId -> deduplicate to one failure resp).
    store.PutNodeFdExportItem("dead",
                              makeItem("dead_exp_peer_fd", "peer", "dead", UBSE_MEM_EXPORT_RUNNING, 201, "reqNode"));
    store.PutNodeFdImportItem("peer",
                              makeItem("dead_exp_peer_fd", "peer", "dead", UBSE_MEM_EXPORT_RUNNING, 201, "reqNode"));
    store.PutNodeNumaExportItem(
        "dead", makeItem("dead_exp_numa_ret", "peer", "dead", UBSE_MEM_EXPORT_DESTROYING, 202, "reqNode"));
    store.PutNodeAddrExportItem(
        "dead", makeItem("dead_exp_peer_addr", "peer", "dead", UBSE_MEM_EXPORT_RUNNING, 203, "reqNode"));
    store.PutNodeAddrImportItem(
        "peer", makeItem("dead_exp_peer_addr", "peer", "dead", UBSE_MEM_EXPORT_RUNNING, 203, "reqNode"));

    // Peer imports past export phase (must be preserved).
    store.PutNodeFdImportItem("peer", makeItem("peer_imp_fd_succ", "peer", "dead", UBSE_MEM_IMPORT_SUCCESS, 301, ""));
    store.PutNodeNumaImportItem(
        "peer", makeItem("peer_imp_numa_dest", "peer", "dead", UBSE_MEM_IMPORT_DESTROYING, 302, "reqNode"));
    store.PutNodeAddrImportItem("peer",
                                makeItem("peer_imp_addr_run", "peer", "dead", UBSE_MEM_IMPORT_RUNNING, 303, "reqNode"));

    // SHM on dead: removed + scheduler notified, zero failure response (SHM export leaves importNodeId empty).
    store.PutNodeImportItem("dead", makeItem("shm_imp", "dead", "peer", UBSE_MEM_IMPORT_RUNNING, 401, "reqNode"));
    store.PutNodeExportItem("dead", makeItem("shm_exp", "", "dead", UBSE_MEM_EXPORT_RUNNING, 402, "reqNode"));

    EnqueueClosCleanup("dead", false);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();

    // Faulted-node imports/exports, matching in-flight peer imports, and SHM all removed.
    UbseGlobalLedgerSummaryItem out{};
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetFdImportItem("dead_imp_fd_live", "dead", out));
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetNumaImportItem("dead_imp_numa_steady", "dead", out));
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetAddrImportItem("dead_imp_addr_deadreq", "dead", out));
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetFdExportItem("dead_exp_peer_fd", "peer", out));
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetFdImportItem("dead_exp_peer_fd", "peer", out));
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetNumaExportItem("dead_exp_numa_ret", "peer", out));
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetAddrExportItem("dead_exp_peer_addr", "peer", out));
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetAddrImportItem("dead_exp_peer_addr", "peer", out));
    EXPECT_FALSE(store.ContainsAttachName("dead", "shm_imp"));
    EXPECT_FALSE(store.ContainsBorrowName("shm_exp"));

    // Peer imports past export phase preserved intact on surviving peer.
    EXPECT_EQ(UBSE_OK, store.GetFdImportItem("peer_imp_fd_succ", "peer", out));
    EXPECT_EQ(UBSE_OK, store.GetNumaImportItem("peer_imp_numa_dest", "peer", out));
    EXPECT_EQ(UBSE_OK, store.GetAddrImportItem("peer_imp_addr_run", "peer", out));

    // All 10 removed items notified SchedulerImpl with DESTROYED state, blockSize=128; SHM export keeps empty
    // importNumaInfos so SchedulerAccountManager matches {name, exportNodeId, BorrowedType::SHM}.
    ASSERT_EQ(10U, g_closFaultState.schedRecords.size());
    for (const auto& rec : g_closFaultState.schedRecords) {
        EXPECT_EQ(rec.isExport ? UBSE_MEM_EXPORT_DESTROYED : UBSE_MEM_IMPORT_DESTROYED, rec.state);
        EXPECT_EQ(128U, rec.blockSize);
        const size_t expectedImportCount = (rec.type == MemType::SHM && rec.isExport) ? 0U : 1U;
        EXPECT_EQ(expectedImportCount, rec.importNumaCount);
    }

    // Deduplicated UBSE_ERR_NODE_FAULT sent strictly to the 4 surviving FD/NUMA/ADDR in-flight operations.
    ASSERT_EQ(4U, g_closFaultState.failureResps.size());
    auto hasResp = [](MemOperationType op, const std::string& name, uint64_t reqId) {
        return std::any_of(g_closFaultState.failureResps.begin(), g_closFaultState.failureResps.end(),
                           [&](const auto& r) {
                               return r.op == op && r.name == name && r.requestId == reqId &&
                                      r.requestNodeId == "reqNode" && r.errorCode == UBSE_ERR_NODE_FAULT;
                           });
    };
    EXPECT_TRUE(hasResp(MemOperationType::FD_BORROW, "dead_imp_fd_live", 101));
    EXPECT_TRUE(hasResp(MemOperationType::FD_BORROW, "dead_exp_peer_fd", 201));
    EXPECT_TRUE(hasResp(MemOperationType::NUMA_RETURN, "dead_exp_numa_ret", 202));
    EXPECT_TRUE(hasResp(MemOperationType::ADDR_BORROW, "dead_exp_peer_addr", 203));
    EXPECT_EQ(0U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
}

TEST_F(TestUbseMemControllerFaultHandle, ClosFaultCleanup_ShmExportReleasesRealSchedulerAccount)
{
    struct ScopedSchedulerCacheReset {
        ScopedSchedulerCacheReset()
        {
            ubse::mem::scheduler::SchedulerImpl::GetInstance().ClearCache();
        }
        ~ScopedSchedulerCacheReset()
        {
            ubse::mem::scheduler::SchedulerImpl::GetInstance().ClearCache();
        }
    } schedReset;

    SetupDoubleLayerGlobalMasterMocks();
    SetNode("dead", NodeState::UBSE_NODE_FAULT);
    MOCKER(DeleteShareImportDebtInfoByNodeId).expects(once()).will(returnValue(UBSE_OK));

    auto& sched = ubse::mem::scheduler::SchedulerImpl::GetInstance();
    UbseMemShareBorrowExportObj shmExp{};
    shmExp.req.name = "shm_exp_real";
    shmExp.algoResult.blockSize = 128;
    shmExp.algoResult.exportNumaInfos.push_back(
        UbseMemDebtNumaInfo{.nodeId = "dead", .socketId = 0, .numaId = 0, .size = 128ULL * 1024 * 1024});
    shmExp.status.state = UBSE_MEM_EXPORT_SUCCESS;
    ASSERT_EQ(UBSE_OK, sched.MemoryObjChangeHandler(shmExp));
    const ubse::mem::scheduler::SchedulerAccountID accountId{"shm_exp_real", "dead",
                                                             ubse::mem::scheduler::BorrowedType::SHM};
    ASSERT_EQ(1U, sched.account_->shareAccount_.count(accountId));

    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    store.PutNodeExportItem("dead", Item("shm_exp_real", "", UBSE_MEM_EXPORT_SUCCESS, 0, "dead", 128ULL * 1024 * 1024));

    EnqueueClosCleanup("dead", false);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();

    EXPECT_FALSE(store.ContainsBorrowName("shm_exp_real"));
    EXPECT_EQ(0U, sched.account_->shareAccount_.count(accountId));
    EXPECT_TRUE(sched.account_->shareAccount_.empty());
}

TEST_F(TestUbseMemControllerFaultHandle, ClosFaultCleanup_CascadeRetryBackoffRefreshesTombstonesAndExpiresAt24h)
{
    ClosCleanupHarness cleanup(true, false);
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    ScopedAuthorityPolicy policy{cleanup.now, 600, 300, 60, 600};

    SetupDoubleLayerGlobalMasterMocks();
    SetNode("dead", NodeState::UBSE_NODE_FAULT);
    g_closFaultState.cascadeResults = {UBSE_ERROR, UBSE_ERROR, UBSE_ERROR, UBSE_ERROR, UBSE_OK};
    MOCKER(DeleteShareImportDebtInfoByNodeId).stubs().will(invoke(InvokeCascadeDeleteFromState));

    auto item = Item("retry_fd", "dead", UBSE_MEM_IMPORT_SUCCESS);
    store.PutNodeFdImportItem("dead", item);

    EnqueueClosCleanup("dead", false);
    // Attempt 1 at t0 -> fails -> backoff 30s (nextRetryAt=t0+30s).
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(1, g_closFaultState.cascadeCalls);
    EXPECT_EQ(1U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());

    // t0+29s: still in backoff, no RPC.
    cleanup.now += std::chrono::seconds(29);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(1, g_closFaultState.cascadeCalls);

    // Attempt 2 at t0+30s -> fails -> backoff 60s (nextRetryAt=t0+90s, refreshAt=t0+60s, fence=t0+90s).
    cleanup.now += std::chrono::seconds(1);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(2, g_closFaultState.cascadeCalls);

    // t0+60s: in backoff (no RPC), refreshes fault tombstones to t0+120s so fence survives 60s backoff!
    cleanup.now += std::chrono::seconds(30);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(2, g_closFaultState.cascadeCalls);

    // Attempt 3 at t0+90s -> fails -> backoff 120s (nextRetryAt=t0+210s, refreshAt=t0+120s, fence=t0+150s).
    cleanup.now += std::chrono::seconds(30);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(3, g_closFaultState.cascadeCalls);

    // t0+120s: in backoff (no RPC), refreshes fault tombstones to t0+180s!
    cleanup.now += std::chrono::seconds(30);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(3, g_closFaultState.cascadeCalls);

    // At t0+160s (> t0+150s), stale report is STILL fenced thanks to in-backoff refresh!
    cleanup.now += std::chrono::seconds(40);
    UbseGlobalNodeLedgerSummary staleReport{};
    staleReport.nodeId = "dead";
    staleReport.fdSummary.importItems[GenerateFdSummaryKey("retry_fd", "dead")] = item;
    ASSERT_EQ(UBSE_OK, store.PutNodeSummary(staleReport));
    UbseGlobalLedgerSummaryItem out{};
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetFdImportItem("retry_fd", "dead", out));

    // t0+209s: still in backoff; Attempt 4 at t0+210s -> fails -> backoff 300s (nextRetryAt=t0+510s).
    cleanup.now += std::chrono::seconds(49);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(3, g_closFaultState.cascadeCalls);
    cleanup.now += std::chrono::seconds(1);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(4, g_closFaultState.cascadeCalls);

    // t0+509s: still in backoff; Attempt 5 at t0+510s -> succeeds and removes entry.
    cleanup.now += std::chrono::seconds(299);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(4, g_closFaultState.cascadeCalls);
    cleanup.now += std::chrono::seconds(1);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(5, g_closFaultState.cascadeCalls);
    EXPECT_EQ(0U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());

    // Persistent failure expires at 24h wall-clock cap.
    g_closFaultState.cascadeCalls = 0;
    g_closFaultState.cascadeResults = {UBSE_ERROR, UBSE_ERROR};
    EnqueueClosCleanup("dead", false);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(1U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
    cleanup.now += std::chrono::hours(24);
    UbseMemFaultManager::RunClosFaultCleanupAndSweepLoop();
    EXPECT_EQ(1, g_closFaultState.cascadeCalls);
    EXPECT_EQ(0U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
}

TEST_F(TestUbseMemControllerFaultHandle, SeedClosFaultCleanupOnTakeover_SeedsOnlyFaultNodesOnDoubleLayerGlobalMaster)
{
    ClosCleanupHarness cleanup(false);

    SetupDoubleLayerGlobalMasterMocks();
    SetNode("fault1", NodeState::UBSE_NODE_FAULT);
    SetNode("fault2", NodeState::UBSE_NODE_FAULT);
    SetNode("ok", NodeState::UBSE_NODE_WORKING);
    SetNode("pre", NodeState::UBSE_NODE_PRE_BMC);

    UbseMemFaultManager::SeedClosFaultCleanupOnTakeover();
    EXPECT_EQ(2U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
    EXPECT_EQ(1U, cleanup.tasks.size());

    // Non-Global-Master is a no-op.
    UbseMemFaultManager::ResetClosCleanupForTest();
    cleanup.tasks.clear();
    cleanup.CaptureTasks();
    g_closFaultState.isGlobalMaster = false;
    UbseMemFaultManager::SeedClosFaultCleanupOnTakeover();
    EXPECT_EQ(0U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
    EXPECT_TRUE(cleanup.tasks.empty());
}

TEST_F(TestUbseMemControllerFaultHandle, SeedClosFaultCleanupOnTakeover_ResetsSweepThrottleAndBackoff)
{
    ClosCleanupHarness cleanup;
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    SetupDoubleLayerGlobalMasterMocks();
    SetNode("peerE", NodeState::UBSE_NODE_WORKING);
    SetNode("deadImp", NodeState::UBSE_NODE_FAULT);

    store.PutNodeFdExportItem("peerE", Item("takeover_orphan", "deadImp", UBSE_MEM_EXPORT_SUCCESS, 601, "peerE", 4096));
    g_closFaultState.queryFdResponses = {
        {UBSE_ERROR, UbseMemFdBorrowExportObj{}},
        {UBSE_ERR_NOT_EXIST, UbseMemFdBorrowExportObj{}},
    };
    MOCKER(QueryFdExport).stubs().will(invoke(InvokeQueryFdExportFromState));
    MOCKER_CPP(&ubse::mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<UbseMemFdBorrowExportObj>)
        .stubs()
        .will(invoke(CaptureSchedChange<MemType::FD, true, UbseMemFdBorrowExportObj>));

    // Pass 1 at t0 fails QueryFdExport -> sets lastPeerExportSweepAt_ and 30s orphan retry backoff.
    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::FaultDeliverTimerHandler());
    ASSERT_EQ(1U, cleanup.tasks.size());
    cleanup.RunLast();
    EXPECT_EQ(1, g_closFaultState.queryFdCalls);

    // At t0+5s (< SWEEP_PERIOD and < retry backoff), regular timer tick is throttled.
    cleanup.now += std::chrono::seconds(5);
    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::FaultDeliverTimerHandler());
    ASSERT_EQ(2U, cleanup.tasks.size());
    cleanup.RunLast();
    EXPECT_EQ(1, g_closFaultState.queryFdCalls);

    // Takeover with no queued fault nodes sets closSweepResetPending_ and schedules an immediate sweep
    // that clears both SWEEP_PERIOD throttle and stale orphan retry backoff.
    g_closFaultState.nodes.erase("deadImp");
    UbseMemFaultManager::SeedClosFaultCleanupOnTakeover();
    EXPECT_EQ(0U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
    ASSERT_EQ(3U, cleanup.tasks.size());

    SetNode("deadImp", NodeState::UBSE_NODE_FAULT);
    cleanup.RunLast();
    EXPECT_EQ(2, g_closFaultState.queryFdCalls);
    UbseGlobalLedgerSummaryItem out{};
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetFdExportItem("takeover_orphan", "deadImp", out));
}

TEST_F(TestUbseMemControllerFaultHandle, ClosFaultCleanup_CrossCabinetViewLagReseedsOnThrottledSweep)
{
    ClosCleanupHarness cleanup;

    SetupDoubleLayerGlobalMasterMocks();
    SetNode("lagNode", NodeState::UBSE_NODE_WORKING);
    MOCKER(DeleteShareImportDebtInfoByNodeId).stubs().will(invoke(InvokeCascadeDeleteFromState));

    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto item = Item("lag_fd", "lagNode", UBSE_MEM_IMPORT_SUCCESS);
    store.PutNodeFdImportItem("lagNode", item);

    // Pass 1 at t0: view still says WORKING -> drops entry and keeps summary intact.
    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::ClosImportMemFaultHandler(ALARM_PANIC_EVENT, "lagNode"));
    ASSERT_EQ(1U, cleanup.tasks.size());
    cleanup.RunLast();
    EXPECT_EQ(0, g_closFaultState.cascadeCalls);
    EXPECT_EQ(0U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
    UbseGlobalLedgerSummaryItem out{};
    EXPECT_EQ(UBSE_OK, store.GetFdImportItem("lag_fd", "lagNode", out));

    // Cross-cabinet state converges to UBSE_NODE_FAULT; 30s throttled sweep re-seeds lagNode.
    g_closFaultState.nodes["lagNode"].clusterState = nodeController::UbseNodeClusterState::UBSE_NODE_FAULT;
    cleanup.now += std::chrono::seconds(30);
    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::FaultDeliverTimerHandler());
    ASSERT_EQ(2U, cleanup.tasks.size());
    cleanup.RunLast();
    EXPECT_EQ(1U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());

    // Next tick cleans lagNode completely.
    cleanup.now += std::chrono::seconds(5);
    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::FaultDeliverTimerHandler());
    ASSERT_EQ(3U, cleanup.tasks.size());
    cleanup.RunLast();
    EXPECT_EQ(1, g_closFaultState.cascadeCalls);
    EXPECT_EQ(0U, UbseMemFaultManager::PendingClosFaultCleanupCountForTest());
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetFdImportItem("lag_fd", "lagNode", out));
}

TEST_F(TestUbseMemControllerFaultHandle,
       SweepOrphanedClosPeerExports_TimerThrottlesAt30sEnforcesBackoffAndRemovesMissingOrEmptyExport)
{
    ClosCleanupHarness cleanup;
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    ScopedAuthorityPolicy policy{cleanup.now, 600, 300, 60, 600};

    SetupDoubleLayerGlobalMasterMocks();
    SetNode("peerE", NodeState::UBSE_NODE_WORKING);
    SetNode("deadImp", NodeState::UBSE_NODE_FAULT);

    auto expNotExist = Item("orphan_not_exist", "deadImp", UBSE_MEM_EXPORT_SUCCESS, 501, "peerE", 4096);
    store.PutNodeFdExportItem("peerE", expNotExist);

    UbseGlobalLedgerSummaryItem expEmptyObj = expNotExist;
    expEmptyObj.name = "orphan_empty_obj";
    expEmptyObj.requestId = 502;
    store.PutNodeFdExportItem("peerE", expEmptyObj);

    // Map key order: "orphan_empty_obj_deadImp" before "orphan_not_exist_deadImp".
    // Sweep 1 (t0): empty_obj returns UBSE_OK + empty obj (removed immediately); not_exist fails (backed off 30s).
    // Sweep 2 (t0+30s): not_exist returns UBSE_ERR_NOT_EXIST (removed with faultTtl + scheduler notify).
    g_closFaultState.queryFdResponses = {
        {UBSE_OK, UbseMemFdBorrowExportObj{}},
        {UBSE_ERROR, UbseMemFdBorrowExportObj{}},
        {UBSE_ERR_NOT_EXIST, UbseMemFdBorrowExportObj{}},
    };
    MOCKER(QueryFdExport).stubs().will(invoke(InvokeQueryFdExportFromState));
    MOCKER_CPP(&ubse::mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<UbseMemFdBorrowExportObj>)
        .stubs()
        .will(invoke(CaptureSchedChange<MemType::FD, true, UbseMemFdBorrowExportObj>));

    // Tick 1 at t0: runs sweep.
    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::FaultDeliverTimerHandler());
    ASSERT_EQ(1U, cleanup.tasks.size());
    cleanup.RunLast();
    EXPECT_EQ(2, g_closFaultState.queryFdCalls);
    UbseGlobalLedgerSummaryItem out{};
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetFdExportItem("orphan_empty_obj", "deadImp", out));
    EXPECT_EQ(UBSE_OK, store.GetFdExportItem("orphan_not_exist", "deadImp", out));
    ASSERT_EQ(1U, g_closFaultState.schedRecords.size());
    EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYED, g_closFaultState.schedRecords[0].state);

    // Tick at t0+5s and t0+25s: throttled (< 30s), zero additional QueryFdExport calls.
    cleanup.now += std::chrono::seconds(5);
    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::FaultDeliverTimerHandler());
    cleanup.RunLast();
    cleanup.now += std::chrono::seconds(20);
    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::FaultDeliverTimerHandler());
    cleanup.RunLast();
    EXPECT_EQ(2, g_closFaultState.queryFdCalls);

    // Tick at t0+30s: throttle & candidate backoff elapsed -> removes orphan_not_exist with faultTtl + sched notify.
    cleanup.now += std::chrono::seconds(5);
    EXPECT_EQ(UBSE_OK, UbseMemFaultManager::FaultDeliverTimerHandler());
    cleanup.RunLast();
    EXPECT_EQ(3, g_closFaultState.queryFdCalls);
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetFdExportItem("orphan_not_exist", "deadImp", out));
    ASSERT_EQ(2U, g_closFaultState.schedRecords.size());
    EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYED, g_closFaultState.schedRecords[1].state);

    // Verify faultTtl tombstone fences stale report before 60s.
    cleanup.now += std::chrono::seconds(59);
    UbseGlobalNodeLedgerSummary stale{};
    stale.nodeId = "peerE";
    stale.fdSummary.exportItems[GenerateFdSummaryKey("orphan_not_exist", "deadImp")] = expNotExist;
    ASSERT_EQ(UBSE_OK, store.PutNodeSummary(stale));
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetFdExportItem("orphan_not_exist", "deadImp", out));
}

TEST_F(TestUbseMemControllerFaultHandle,
       SweepOrphanedClosPeerExports_ReclaimsLiveOrphanExportWithReservedInternalRequestId)
{
    ClosCleanupHarness cleanup(true, false);
    SetupDoubleLayerGlobalMasterMocks();
    SetNode("peerE", NodeState::UBSE_NODE_WORKING);
    SetNode("deadImp", NodeState::UBSE_NODE_FAULT);

    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    store.PutNodeFdExportItem("peerE", Item("live_fd", "deadImp", UBSE_MEM_EXPORT_SUCCESS, 11, "peerE", 4096));
    store.PutNodeNumaExportItem("peerE", Item("live_numa", "deadImp", UBSE_MEM_EXPORT_SUCCESS, 12, "peerE", 4096));
    store.PutNodeAddrExportItem("peerE", Item("live_addr", "deadImp", UBSE_MEM_EXPORT_SUCCESS, 13, "peerE", 4096));

    auto fdObj = PeerExport<UbseMemFdBorrowExportObj>("live_fd", "deadImp", "peerE", 11);
    g_closFaultState.queryFdResponses = {{UBSE_OK, fdObj}};
    g_closFaultState.queryNumaObj = PeerExport<UbseMemNumaBorrowExportObj>("live_numa", "deadImp", "peerE", 12);
    g_closFaultState.queryAddrObj = PeerExport<UbseMemAddrBorrowExportObj>("live_addr", "deadImp", "peerE", 13);

    MOCKER(QueryFdExport).stubs().will(invoke(InvokeQueryFdExportFromState));
    MOCKER(QueryNumaExport).stubs().will(invoke(InvokeQueryNumaExportFromState));
    MOCKER(QueryAddrExport).stubs().will(invoke(InvokeQueryAddrExportFromState));
    MOCKER(ForwardFdExportObjToCascade).stubs().will(invoke(CaptureForwardFdExport));
    MOCKER(ForwardNumaExportObjToCascade).stubs().will(invoke(CaptureForwardNumaExport));
    MOCKER(ForwardAddrExportObjToCascade).stubs().will(invoke(CaptureForwardAddrExport));

    UbseMemFaultManager::SweepOrphanedClosPeerExports();

    ASSERT_EQ(1U, g_closFaultState.forwardedFdExports.size());
    ASSERT_EQ(1U, g_closFaultState.forwardedNumaExports.size());
    ASSERT_EQ(1U, g_closFaultState.forwardedAddrExports.size());
    ExpectReclaimed(g_closFaultState.forwardedFdExports[0]);
    ExpectReclaimed(g_closFaultState.forwardedNumaExports[0]);
    ExpectReclaimed(g_closFaultState.forwardedAddrExports[0]);

    UbseGlobalLedgerSummaryItem out{};
    ASSERT_EQ(UBSE_OK, store.GetFdExportItem("live_fd", "deadImp", out));
    EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, out.state);
    EXPECT_EQ(g_closFaultState.forwardedFdExports[0].req.requestId, out.requestId);
    EXPECT_TRUE(out.requestNodeId.empty());

    // Negative cases: empty importNumaInfos, mismatched ADDR req.exportNodeId, non-SUCCESS state, and mismatched
    // requestId are skipped and backed off.
    store.PutNodeFdExportItem("peerE", Item("bad_fd_empty_imp", "deadImp", UBSE_MEM_EXPORT_SUCCESS, 14, "peerE", 4096));
    auto badFd = PeerExport<UbseMemFdBorrowExportObj>("bad_fd_empty_imp", "deadImp", "peerE", 14);
    badFd.algoResult.importNumaInfos.clear();
    g_closFaultState.queryFdResponses.push_back({UBSE_OK, badFd});

    store.PutNodeFdExportItem("peerE", Item("bad_fd_state", "deadImp", UBSE_MEM_EXPORT_SUCCESS, 16, "peerE", 4096));
    g_closFaultState.queryFdResponses.push_back(
        {UBSE_OK,
         PeerExport<UbseMemFdBorrowExportObj>("bad_fd_state", "deadImp", "peerE", 16, UBSE_MEM_EXPORT_RUNNING)});

    store.PutNodeFdExportItem("peerE", Item("bad_fd_reqid", "deadImp", UBSE_MEM_EXPORT_SUCCESS, 17, "peerE", 4096));
    g_closFaultState.queryFdResponses.push_back(
        {UBSE_OK, PeerExport<UbseMemFdBorrowExportObj>("bad_fd_reqid", "deadImp", "peerE", 999)});

    store.PutNodeAddrExportItem("peerE", Item("bad_addr_node", "deadImp", UBSE_MEM_EXPORT_SUCCESS, 15, "peerE", 4096));
    auto badAddr = PeerExport<UbseMemAddrBorrowExportObj>("bad_addr_node", "deadImp", "peerE", 15);
    badAddr.req.exportNodeId = "otherPeer";
    g_closFaultState.queryAddrObj = badAddr;

    UbseMemFaultManager::SweepOrphanedClosPeerExports();
    EXPECT_EQ(4, g_closFaultState.queryFdCalls);
    EXPECT_EQ(2, g_closFaultState.queryAddrCalls);
    EXPECT_EQ(1U, g_closFaultState.forwardedFdExports.size());
    EXPECT_EQ(1U, g_closFaultState.forwardedAddrExports.size());
    ExpectExportIntact("bad_fd_empty_imp", "deadImp", 14U);
    ExpectExportIntact("bad_fd_state", "deadImp", 16U);
    ExpectExportIntact("bad_fd_reqid", "deadImp", 17U);
    ASSERT_EQ(UBSE_OK, store.GetAddrExportItem("bad_addr_node", "deadImp", out));
    EXPECT_EQ(UBSE_MEM_EXPORT_SUCCESS, out.state);
    EXPECT_EQ(15U, out.requestId);

    // Immediate re-sweep respects candidate backoff without re-querying.
    UbseMemFaultManager::SweepOrphanedClosPeerExports();
    EXPECT_EQ(4, g_closFaultState.queryFdCalls);
    EXPECT_EQ(2, g_closFaultState.queryAddrCalls);
}

TEST_F(TestUbseMemControllerFaultHandle,
       SweepOrphanedClosPeerExports_LoopbackPeerOnGlobalMasterCompletesWithoutDeadlock)
{
    SetupDoubleLayerGlobalMasterMocks();
    SetNode("globalMaster", NodeState::UBSE_NODE_WORKING);
    SetNode("deadImp", NodeState::UBSE_NODE_FAULT);

    // peerE's cascade master IS Global Master itself: seed both local debt ledger and global summary store.
    const std::string name = "loopback_fd";
    UbseMemFdBorrowExportObj localObj{};
    localObj.req.name = name;
    localObj.req.importNodeId = "deadImp";
    localObj.req.requestId = 901;
    localObj.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "globalMaster", .size = 4096});
    localObj.algoResult.importNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "deadImp", .size = 4096});
    localObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    const auto exportKey = GenerateExportObjKey(name, "deadImp");
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowExportObj>().PutResource("globalMaster", exportKey,
                                                                                        localObj);

    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    auto summary = Item(name, "deadImp", UBSE_MEM_EXPORT_SUCCESS, 901);
    summary.exportNumaInfos = localObj.algoResult.exportNumaInfos;
    store.PutNodeFdExportItem("globalMaster", summary);

    // Wire real QueryFdExport -> QueryFdExportHandler loopback (while ReclaimOrphanExport holds LoggingLockGuard)
    // and async ClosCbHandler-equivalent handoff for ForwardFdExportObjToCascade.
    std::string selfMaster = "globalMaster";
    MOCKER_CPP(UbseGetCascadeMasterNodeIdByAgentNodeId)
        .stubs()
        .with(any(), outBound(selfMaster))
        .will(returnValue(UBSE_OK));
    auto comModule = std::make_shared<com::UbseComModule>();
    MOCKER_CPP(&UbseContext::GetModule<com::UbseComModule>).stubs().will(returnValue(comModule));
    const auto queryRpcSend = &com::UbseComModule::RpcSend<mem::controller::message::UbseMemDebtQueryRequestSimpoPtr,
                                                           ubse::message::UbseBaseMessagePtr>;
    MOCKER_CPP(queryRpcSend).expects(once()).will(invoke(LoopbackFdQueryRpcSend));
    MOCKER(ForwardFdExportObjToCascade).expects(once()).will(invoke(CaptureLoopbackForwardFdExport));
    MOCKER(SendObjToExecutor<UbseMemFdBorrowExportObj>).expects(once()).will(returnValue(UBSE_OK));

    // Sweep holds LoggingLockGuard across QueryFdExport loopback + async Forward handoff without deadlocking.
    UbseMemFaultManager::SweepOrphanedClosPeerExports();
    ASSERT_EQ(1U, g_closFaultState.forwardedFdExports.size());
    EXPECT_EQ(static_cast<uint64_t>(UbseRequestType::INTERNAL_RECLAIM),
              g_closFaultState.forwardedFdExports[0].req.requestId >> REQUEST_TYPE_SHIFT);
    ASSERT_EQ(1U, g_closFaultState.deferredLoopbackTasks.size());

    // After Sweep releases LoggingLockGuard, the queued local cascade handler acquires the lock cleanly.
    g_closFaultState.deferredLoopbackTasks.front()();
    auto storedLocal =
        UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowExportObj>().GetResource("globalMaster", exportKey);
    ASSERT_NE(nullptr, storedLocal);
    EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, storedLocal->status.state);
    EXPECT_EQ(g_closFaultState.forwardedFdExports[0].req.requestId, storedLocal->req.requestId);
}

TEST_F(TestUbseMemControllerFaultHandle, SweepOrphanedClosPeerExports_OnlyConfirmedFaultImporterIsReclaimed)
{
    ClosCleanupHarness cleanup;
    SetupDoubleLayerGlobalMasterMocks();
    SetNode("peerE", NodeState::UBSE_NODE_WORKING);
    SetNode("workingImp", NodeState::UBSE_NODE_WORKING);
    SetNode("unknownImp", NodeState::UBSE_NODE_UNKNOWN);
    SetNode("preBmcImp", NodeState::UBSE_NODE_PRE_BMC);
    SetNode("initImp", NodeState::UBSE_NODE_INIT);
    SetNode("smoothingImp", NodeState::UBSE_NODE_SMOOTHING);
    SetNode("faultImp", NodeState::UBSE_NODE_FAULT);

    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    const std::vector<std::tuple<std::string, std::string, uint64_t>> protectedExports = {
        {"exp_absent", "absentImp", 101}, {"exp_working", "workingImp", 102}, {"exp_unknown", "unknownImp", 103},
        {"exp_prebmc", "preBmcImp", 104}, {"exp_init", "initImp", 105},       {"exp_smoothing", "smoothingImp", 106},
    };
    for (const auto& [name, impNode, reqId] : protectedExports) {
        store.PutNodeFdExportItem("peerE", Item(name, impNode, UBSE_MEM_EXPORT_SUCCESS, reqId, "peerE", 4096));
    }
    store.PutNodeFdExportItem("peerE", Item("exp_fault", "faultImp", UBSE_MEM_EXPORT_SUCCESS, 107, "peerE", 4096));

    g_closFaultState.queryFdResponses = {
        {UBSE_OK, PeerExport<UbseMemFdBorrowExportObj>("exp_fault", "faultImp", "peerE", 107)},
        {UBSE_OK, PeerExport<UbseMemFdBorrowExportObj>("exp_absent", "absentImp", "peerE", 101)},
    };
    MOCKER(QueryFdExport).stubs().will(invoke(InvokeQueryFdExportFromState));
    MOCKER(ForwardFdExportObjToCascade).stubs().will(invoke(CaptureForwardFdExport));

    UbseMemFaultManager::SeedClosFaultCleanupOnTakeover();
    UbseMemFaultManager::SweepOrphanedClosPeerExports();
    cleanup.now += std::chrono::seconds(300);
    UbseMemFaultManager::SweepOrphanedClosPeerExports();
    cleanup.now += std::chrono::hours(24) - std::chrono::seconds(300);
    UbseMemFaultManager::SweepOrphanedClosPeerExports();

    ASSERT_EQ(1, g_closFaultState.queryFdCalls);
    ASSERT_EQ(1U, g_closFaultState.queryFdRequests.size());
    EXPECT_EQ("exp_fault", g_closFaultState.queryFdRequests[0].name);
    EXPECT_EQ("faultImp", g_closFaultState.queryFdRequests[0].importNodeId);
    ASSERT_EQ(1U, g_closFaultState.forwardedFdExports.size());
    const auto& reclaimed = g_closFaultState.forwardedFdExports[0];
    EXPECT_EQ("exp_fault", reclaimed.req.name);
    EXPECT_EQ("faultImp", reclaimed.req.importNodeId);
    ExpectReclaimed(reclaimed);

    UbseGlobalLedgerSummaryItem out{};
    ASSERT_EQ(UBSE_OK, store.GetFdExportItem("exp_fault", "faultImp", out));
    EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, out.state);
    EXPECT_EQ(reclaimed.req.requestId, out.requestId);
    for (const auto& [name, impNode, reqId] : protectedExports) {
        ExpectExportIntact(name, impNode, reqId);
    }

    // Once absentImp is reported UBSE_NODE_FAULT, the next sweep reclaims exp_absent with INTERNAL_RECLAIM.
    SetNode("absentImp", NodeState::UBSE_NODE_FAULT);
    UbseMemFaultManager::SweepOrphanedClosPeerExports();
    ASSERT_EQ(2, g_closFaultState.queryFdCalls);
    ASSERT_EQ(2U, g_closFaultState.forwardedFdExports.size());
    const auto& lateReclaimed = g_closFaultState.forwardedFdExports[1];
    EXPECT_EQ("exp_absent", lateReclaimed.req.name);
    EXPECT_EQ("absentImp", lateReclaimed.req.importNodeId);
    ExpectReclaimed(lateReclaimed);
    ASSERT_EQ(UBSE_OK, store.GetFdExportItem("exp_absent", "absentImp", out));
    EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, out.state);
    EXPECT_EQ(lateReclaimed.req.requestId, out.requestId);
}

TEST_F(TestUbseMemControllerFaultHandle, SweepOrphanedClosPeerExports_StateOrRoleChangeMidQueryAborts)
{
    ClosCleanupHarness cleanup(true, false);
    SetupDoubleLayerGlobalMasterMocks(false);
    MOCKER_CPP(&nodeController::UbseNodeController::GetNodeById).expects(never());
    MOCKER(QueryFdExport).stubs().will(invoke(InvokeQueryFdExportFromState));
    MOCKER(ForwardFdExportObjToCascade).expects(never());
    MOCKER_CPP(&ubse::mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<UbseMemFdBorrowExportObj>).expects(never());

    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    SetNode("peerE", NodeState::UBSE_NODE_WORKING);

    // 1. Live export response: confirmed UBSE_NODE_FAULT importer disappears mid-query -> aborts.
    SetNode("deadImp", NodeState::UBSE_NODE_FAULT);
    store.PutNodeFdExportItem("peerE", Item("exp_live", "deadImp", UBSE_MEM_EXPORT_SUCCESS, 401, "peerE", 4096));
    g_closFaultState.queryFdResponses = {
        {UBSE_OK, PeerExport<UbseMemFdBorrowExportObj>("exp_live", "deadImp", "peerE", 401)}};
    g_closFaultState.onQueryFdCall = [](const UbseMemDebtQueryRequest& req) {
        g_closFaultState.nodes.erase(req.importNodeId);
    };
    UbseMemFaultManager::SweepOrphanedClosPeerExports();
    EXPECT_EQ(1, g_closFaultState.queryFdCalls);
    ExpectExportIntact("exp_live", "deadImp", 401U);

    // 2. Missing export response: importer transitions to UBSE_NODE_WORKING mid-query -> no removal.
    SetNode("deadImp2", NodeState::UBSE_NODE_FAULT);
    store.PutNodeFdExportItem("peerE", Item("exp_missing", "deadImp2", UBSE_MEM_EXPORT_SUCCESS, 402, "peerE", 4096));
    g_closFaultState.queryFdResponses.push_back({UBSE_ERR_NOT_EXIST, UbseMemFdBorrowExportObj{}});
    g_closFaultState.onQueryFdCall = [](const UbseMemDebtQueryRequest& req) {
        SetNode(req.importNodeId, NodeState::UBSE_NODE_WORKING);
    };
    UbseMemFaultManager::SweepOrphanedClosPeerExports();
    EXPECT_EQ(2, g_closFaultState.queryFdCalls);
    ExpectExportIntact("exp_missing", "deadImp2", 402U);

    // 3. Global-master demotion mid-query aborts before any post-query GetNodeByIdSilent lookup.
    SetNode("deadImp3", NodeState::UBSE_NODE_FAULT);
    store.PutNodeFdExportItem("peerE", Item("exp_demote", "deadImp3", UBSE_MEM_EXPORT_SUCCESS, 404, "peerE", 4096));
    g_closFaultState.queryFdResponses.push_back(
        {UBSE_OK, PeerExport<UbseMemFdBorrowExportObj>("exp_demote", "deadImp3", "peerE", 404)});
    g_closFaultState.getNodeByIdCalls = 0;
    g_closFaultState.onQueryFdCall = [](const UbseMemDebtQueryRequest&) {
        EXPECT_EQ(2, g_closFaultState.getNodeByIdCalls);
        g_closFaultState.isGlobalMaster = false;
    };
    UbseMemFaultManager::SweepOrphanedClosPeerExports();
    EXPECT_EQ(3, g_closFaultState.queryFdCalls);
    EXPECT_EQ(2, g_closFaultState.getNodeByIdCalls);
    EXPECT_TRUE(g_closFaultState.forwardedFdExports.empty());
    EXPECT_TRUE(g_closFaultState.schedRecords.empty());
    ExpectExportIntact("exp_demote", "deadImp3", 404U);
}

} // namespace ubse::mem_controller::ut
