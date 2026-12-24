// Copyright (c) Huawei Technologies Co., Ltd. 2024-2024. All rights reserved.
#include "test_alarm_handler.h"

#include <rapidjson/document.h>
#include <ubse_election.h>

#include "ubse_error.h"
#include "ubse_event.h"
#include "ubse_ras.h"
#include "alarm_handler.h"
#include "escape_algorithm_helper.h"
#include "mem_handler.h"
#include "resource_collect.h"
#include "status_manager.h"

using namespace vm;

// Free functions defined in alarm_handler.cpp (no public header declaration).
namespace vm {
VmResult ParseNodeLocInfo(const std::string& nodeLocInfoStr, Notify& notify);
VmResult ParseNodeLocInfoJson(rapidjson::Value& pstJson, const std::string& key, Notify& notify);
} // namespace vm

namespace ubse::vm::ut {
TestAlarmHandler::TestAlarmHandler() = default;

void TestAlarmHandler::SetUp()
{
    Test::SetUp();
}

void TestAlarmHandler::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

// RegisterAlarmFaultHandler has two overloads; use MOCKER_CPP to disambiguate.
// Overload 2 (4-arg): uint32_t(ALARM_FAULT_TYPE, std::string, AlarmFaultHandler, AlarmHandlerPriority)
// is the one called by Init() for ALARM_OOM_EVENT.
TEST_F(TestAlarmHandler, InitSuccess)
{
    MOCKER_CPP(&ubse::ras::RegisterAlarmFaultHandler,
               uint32_t(ubse::ras::ALARM_FAULT_TYPE, std::string, ubse::ras::AlarmFaultHandler,
                        ubse::ras::AlarmHandlerPriority))
        .stubs()
        .will(returnValue(UBSE_OK));
    VmResult ret = AlarmHandler::GetInstance().Init();
    EXPECT_EQ(ret, VM_OK);
    MOCKER_CPP(&ubse::ras::RegisterAlarmFaultHandler,
               uint32_t(ubse::ras::ALARM_FAULT_TYPE, std::string, ubse::ras::AlarmFaultHandler,
                        ubse::ras::AlarmHandlerPriority))
        .reset();

    MOCKER_CPP(&ubse::ras::RegisterAlarmFaultHandler,
               uint32_t(ubse::ras::ALARM_FAULT_TYPE, std::string, ubse::ras::AlarmFaultHandler,
                        ubse::ras::AlarmHandlerPriority))
        .stubs()
        .will(returnValue(VM_ERROR));
    ret = AlarmHandler::GetInstance().Init();
    EXPECT_EQ(ret, VM_ERROR);
    MOCKER_CPP(&ubse::ras::RegisterAlarmFaultHandler,
               uint32_t(ubse::ras::ALARM_FAULT_TYPE, std::string, ubse::ras::AlarmFaultHandler,
                        ubse::ras::AlarmHandlerPriority))
        .reset();
}

std::string eventMessage =
    "{\"allNumaInfo\": [{\"mMemTotal\": 127257280512,\"mMemUsed\": 127257280512,\"mMemFree\": 0,\"mMemBorrowed\": "
    "12884901888,\"mMemLent\": 0,\"mMemShared\": 0,\"numaLoc\": \"Node0/0/0\"},{\"mMemTotal\": "
    "10181672960,\"mMemUsed\": 10181672960,\"mMemFree\": 0,\"mMemBorrowed\": 0,\"mMemLent\": 0,\"mMemShared\": "
    "0,\"numaLoc\": \"Node0/0/1\"},{\"mMemTotal\": 0,\"mMemUsed\": 0,\"mMemFree\": 0,\"mMemBorrowed\": "
    "0,\"mMemLent\": 0,\"mMemShared\": 0,\"numaLoc\": \"Node0/1/2\"},{\"mMemTotal\": 0,\"mMemUsed\": "
    "0,\"mMemFree\": 0,\"mMemBorrowed\": 0,\"mMemLent\": 0,\"mMemShared\": 0,\"numaLoc\": "
    "\"Node0/1/3\"},{\"mMemTotal\": 0,\"mMemUsed\": 0,\"mMemFree\": 0,\"mMemBorrowed\": 0,\"mMemLent\": "
    "12884901888,\"mMemShared\": 0,\"numaLoc\": \"Node1/0/0\"},{\"mMemTotal\": 0,\"mMemUsed\": 0,\"mMemFree\": "
    "0,\"mMemBorrowed\": 0,\"mMemLent\": 0,\"mMemShared\": 0,\"numaLoc\": \"Node1/0/1\"},{\"mMemTotal\": "
    "0,\"mMemUsed\": 0,\"mMemFree\": 0,\"mMemBorrowed\": 0,\"mMemLent\": 0,\"mMemShared\": 0,\"numaLoc\": "
    "\"Node1/1/2\"},{\"mMemTotal\": 0,\"mMemUsed\": 0,\"mMemFree\": 0,\"mMemBorrowed\": 0,\"mMemLent\": "
    "0,\"mMemShared\": 0,\"numaLoc\": \"Node1/1/3\"}], \"borrowItem\": [], \"notifyNumaLoc\": "
    "\"Node0/0/1\",\"oomEventFlag\": 1}";

TEST_F(TestAlarmHandler, MemNotifyEventHandlerMemNotify)
{
    MOCKER(&AlarmHandler::AlarmEventHandler).stubs().will(returnValue(VM_OK));

    std::string eventId = UBSE_MEM_BORROW_EVENT_ID;
    VmResult ret = AlarmHandler::MemNotifyEventHandler(eventId, eventMessage);
    MOCKER(&MemHandler::TransNotify).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(ret, VM_ERROR);

    eventId = UBSE_MEM_RETURN_EVENT_ID;
    ret = AlarmHandler::MemNotifyEventHandler(eventId, eventMessage);
    EXPECT_EQ(ret, VM_ERROR);

    eventId = UBSE_MEM_CLEAR_EVENT_ID;
    ret = AlarmHandler::MemNotifyEventHandler(eventId, eventMessage);
    EXPECT_EQ(ret, VM_ERROR);

    eventId = "other";
    ret = AlarmHandler::MemNotifyEventHandler(eventId, eventMessage);
    EXPECT_EQ(ret, VM_ERROR_INVAL);
    MOCKER(&MemHandler::TransNotify).reset();

    MOCKER(&MemHandler::TransNotify).stubs().will(returnValue(VM_OK));
    eventId = UBSE_MEM_BORROW_EVENT_ID;
    MOCKER(&StatusManager::StillInTask).stubs().will(returnValue(true));
    ret = AlarmHandler::MemNotifyEventHandler(eventId, eventMessage);
    EXPECT_EQ(ret, VM_OK);
    MOCKER(&StatusManager::StillInTask).reset();

    MOCKER(&StatusManager::StillInTask).stubs().will(returnValue(false));
    eventId = UBSE_MEM_BORROW_EVENT_ID;
    MOCKER(AlarmHandler::GetVirtDebtInfos).stubs().will(returnValue(VM_ERROR));
    ret = AlarmHandler::MemNotifyEventHandler(eventId, eventMessage);
    EXPECT_EQ(ret, VM_ERROR);
    MOCKER(AlarmHandler::GetVirtDebtInfos).reset();

    MOCKER(AlarmHandler::GetVirtDebtInfos).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::GenAlarmNumaInfo).stubs().will(returnValue(VM_ERROR));
    ret = AlarmHandler::MemNotifyEventHandler(eventId, eventMessage);
    EXPECT_EQ(ret, VM_ERROR);
    MOCKER(AlarmHandler::GenAlarmNumaInfo).reset();

    eventId = UBSE_MEM_BORROW_EVENT_ID;
    MOCKER(AlarmHandler::GenAlarmNumaInfo).stubs().will(returnValue(VM_OK));
    ret = AlarmHandler::MemNotifyEventHandler(eventId, eventMessage);
    EXPECT_EQ(ret, VM_OK);
    MOCKER(AlarmHandler::GenAlarmNumaInfo).reset();
}

UbseResult MockUbseGetNodeNumaInfoByNodeId(const std::string& nodeId, std::vector<UbseNodeNumaInfo>& numaNodeInfoList)
{
    numaNodeInfoList.push_back(UbseNodeNumaInfo{});
    return UBSE_OK;
}

TEST_F(TestAlarmHandler, GenAlarmNumaInfo)
{
    Notify notify{.nodeId = "node", .numaId = 1};
    std::vector<UbsVirtNumaMemoryDebtInfo> debtInfos{};
    AlarmNumaInfo alarmNumaInfo{};
    UbsVirtNumaMemoryDebtInfo debtInfo{};
    debtInfos.push_back(debtInfo);
    MOCKER(UbseGetNodeNumaInfoByNodeId).stubs().will(invoke(MockUbseGetNodeNumaInfoByNodeId));
    EXPECT_EQ(AlarmHandler::GenAlarmNumaInfo(notify, debtInfos, alarmNumaInfo), VM_OK);
    MOCKER(UbseGetNodeNumaInfoByNodeId).reset();
}

TEST_F(TestAlarmHandler, ConvertUbseDebtInfosToVirtDebtInfos)
{
    std::vector<UbseNumaMemoryImportDebtInfo> debtInfos{};
    std::vector<UbsVirtNumaMemoryDebtInfo> virtDebtInfos{};
    debtInfos.push_back(UbseNumaMemoryImportDebtInfo{});
    EXPECT_EQ(AlarmHandler::ConvertUbseDebtInfosToVirtDebtInfos(debtInfos, virtDebtInfos), VM_OK);
}

TEST_F(TestAlarmHandler, GetVirtDebtInfos)
{
    std::vector<UbsVirtNumaMemoryDebtInfo> virtDebtInfos{};
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode)
        .stubs()
        .will(returnValue(UBSE_ERR_AUTH_FAILED))
        .then(returnValue(UBSE_OK));
    EXPECT_EQ(AlarmHandler::GetVirtDebtInfos(virtDebtInfos), VM_ERROR);
    MOCKER(AlarmHandler::ConvertUbseDebtInfosToVirtDebtInfos)
        .stubs()
        .will(returnValue(VM_ERROR))
        .then(returnValue(VM_OK));
    EXPECT_EQ(AlarmHandler::GetVirtDebtInfos(virtDebtInfos), VM_ERROR);
    EXPECT_EQ(AlarmHandler::GetVirtDebtInfos(virtDebtInfos), VM_OK);
}

TEST_F(TestAlarmHandler, TestBorrowClearEventHandler)
{
    VMNodeLocInfo tempNodeLoc = VMNodeLocInfo{
        .hostName = "host1",
        .hostId = "host1",
        .socketId = 1,
        .numaId = 1,
    };
    struct AlarmNumaInfo alarmNumaInfoToEscape = AlarmNumaInfo{
        .isMemReturn = true,
        .numaLoc = tempNodeLoc,
    };
    BorrowItemInfo borrowItemInfo;
    alarmNumaInfoToEscape.borrowItemInfo = {borrowItemInfo};
    auto ret = AlarmHandler::BorrowClearEventHandler(alarmNumaInfoToEscape);
    EXPECT_EQ(ret, VM_INVALID_PARAM_ERROR);
    NodeLocInfo nodeLocInfo = {
        .hostId = "host1",
        .socketId = 1,
        .numaId = 3,
    };
    BorrowItem borrowItem1 = BorrowItem{
        .exportLocNum = 1,
        .exportLocInfo = {nodeLocInfo},
        .exportMemId = 1,
        .importMemId = 2,
        .name = "host1",
    };
    borrowItemInfo = BorrowItemInfo{};
    borrowItemInfo.borrowItem.emplace_back(borrowItem1);
    alarmNumaInfoToEscape.borrowItemInfo = {borrowItemInfo};
    ret = AlarmHandler::BorrowClearEventHandler(alarmNumaInfoToEscape);
    EXPECT_EQ(ret, VM_OK);
}

int MyEscapeAlgorithmOK(const StrategyConfig& conf, AlarmNumaInfo& alarm, GlobalNumaInfoMap& globalMap,
                        EscapeAction& action)
{
    return 0;
}

EscapeAlgorithmFunc MockGetStrategyAlgorithmReturnOK()
{
    return MyEscapeAlgorithmOK;
}

int MyEscapeAlgorithmWarn(const StrategyConfig& conf, AlarmNumaInfo& alarm, GlobalNumaInfoMap& globalMap,
                          EscapeAction& action)
{
    return 1;
}

EscapeAlgorithmFunc MockGetStrategyAlgorithmReturnWarn()
{
    return MyEscapeAlgorithmWarn;
}

EscapeAlgorithmFunc MockGetStrategyAlgorithmReturnNull()
{
    return nullptr;
}

VMNodeLocInfo expectedNodeLocInfo = {"node0", "testHostId", {0}, {0}};
NodeLocInfo curNodeLoc = NodeLocInfo{
    .hostId = expectedNodeLocInfo.hostId,
    .socketId = expectedNodeLocInfo.socketId,
    .numaId = expectedNodeLocInfo.numaId,
};
NodeLocInfo nodeLocInfo = {
    .hostId = "host1",
    .socketId = 1,
    .numaId = 3,
};

GlobalBorrowMap MockGetGlobalBorrowMap()
{
    const VMNodeLocInfo nodeLocInfo{
        .hostName = "host1",
        .hostId = expectedNodeLocInfo.hostId,
        .socketId = expectedNodeLocInfo.socketId,
        .numaId = expectedNodeLocInfo.numaId,
    };
    const BorrowIdStatus borrowIdStatus{
        .borrowId = "host1",
        .presentNumaId = 4,
        .memMigrateStatus = MemMigrateStatus::READY_TO_MIGRATE,
        .nodeLocInfo = nodeLocInfo,
    };
    return GlobalBorrowMap{{"host1", borrowIdStatus}};
}

GlobalBorrowMap MockGetGlobalBorrowMapError()
{
    const VMNodeLocInfo nodeLocInfo{
        .hostName = "host1",
        .hostId = expectedNodeLocInfo.hostId,
        .socketId = expectedNodeLocInfo.socketId,
        .numaId = expectedNodeLocInfo.numaId,
    };
    const BorrowIdStatus borrowIdStatus{
        .borrowId = "host1",
        .presentNumaId = 4,
        .memMigrateStatus = MemMigrateStatus::MIGRATE_SUCCESS,
        .nodeLocInfo = nodeLocInfo,
    };
    return GlobalBorrowMap{{"host1", borrowIdStatus}};
}

TEST_F(TestAlarmHandler, HandlerNoUsedBorrowIdsTrue1)
{
    const BorrowItem borrowItem{
        .exportLocNum = 1,
        .exportLocInfo = {nodeLocInfo},
        .exportMemId = 1,
        .importMemId = 2,
        .name = "host1",
    };
    const BorrowItemInfo borrowItemInfo{.borrowItem = std::vector{borrowItem}};
    const LendItemInfo lendItemInfo{
        .lendItemNum = 0,
        .lendItem = {},
    };
    AlarmNumaInfo alarmNumaInfo{};
    alarmNumaInfo.borrowItemInfo = borrowItemInfo;
    alarmNumaInfo.lendItemInfo = lendItemInfo;
    WatermarkWarningType type = WatermarkWarningType::CLEAR_BORROW;
    const auto ret = AlarmHandler::HandlerNoUsedBorrowIds(alarmNumaInfo, type);
    EXPECT_TRUE(ret);
}

TEST_F(TestAlarmHandler, HandlerNoUsedBorrowIdsTrue2)
{
    const BorrowItem borrowItem{
        .exportLocNum = 1,
        .exportLocInfo = {nodeLocInfo},
        .exportMemId = 1,
        .importMemId = 2,
        .name = "host1",
    };
    const BorrowItemInfo borrowItemInfo{.borrowItem = std::vector{borrowItem}};
    const LendItemInfo lendItemInfo{
        .lendItemNum = 0,
        .lendItem = {},
    };
    AlarmNumaInfo alarmNumaInfo{};
    alarmNumaInfo.borrowItemInfo = borrowItemInfo;
    alarmNumaInfo.lendItemInfo = lendItemInfo;
    WatermarkWarningType type = WatermarkWarningType::LOW_WATERMARK;
    MOCKER_CPP(&ResourceCollect::GetGlobalBorrowMap, GlobalBorrowMap(ResourceCollect::*)())
        .stubs()
        .will(invoke(MockGetGlobalBorrowMapError));

    const auto ret = AlarmHandler::HandlerNoUsedBorrowIds(alarmNumaInfo, type);
    EXPECT_TRUE(ret);
    MOCKER_CPP(&ResourceCollect::GetGlobalBorrowMap, GlobalBorrowMap(ResourceCollect::*)()).reset();
}

TEST_F(TestAlarmHandler, HandlerNoUsedBorrowIdsTrue3)
{
    const BorrowItem borrowItem{
        .exportLocNum = 1,
        .exportLocInfo = {nodeLocInfo},
        .exportMemId = 1,
        .importMemId = 2,
        .name = "host1",
    };
    const BorrowItemInfo borrowItemInfo{.borrowItem = std::vector{borrowItem}};
    const LendItemInfo lendItemInfo{
        .lendItemNum = 0,
        .lendItem = {},
    };
    AlarmNumaInfo alarmNumaInfo{};
    alarmNumaInfo.borrowItemInfo = borrowItemInfo;
    alarmNumaInfo.lendItemInfo = lendItemInfo;
    WatermarkWarningType type = WatermarkWarningType::LOW_WATERMARK;
    MOCKER_CPP(&ResourceCollect::GetGlobalBorrowMap, GlobalBorrowMap(ResourceCollect::*)())
        .stubs()
        .will(invoke(MockGetGlobalBorrowMap));
    const auto ret = AlarmHandler::HandlerNoUsedBorrowIds(alarmNumaInfo, type);
    EXPECT_TRUE(ret);
    MOCKER_CPP(&ResourceCollect::GetGlobalBorrowMap, GlobalBorrowMap(ResourceCollect::*)()).reset();
}

TEST_F(TestAlarmHandler, HandlerNoUsedBorrowIdsTrue4)
{
    const BorrowItemInfo borrowItemInfo{
        .borrowItem = std::vector<BorrowItem>{},
    };
    const LendItemInfo lendItemInfo{
        .lendItemNum = 0,
        .lendItem = {},
    };
    AlarmNumaInfo alarmNumaInfo{};
    alarmNumaInfo.numaLoc = expectedNodeLocInfo;
    alarmNumaInfo.borrowItemInfo = borrowItemInfo;
    alarmNumaInfo.lendItemInfo = lendItemInfo;
    WatermarkWarningType type = WatermarkWarningType::HIGH_WATERMARK;
    MOCKER_CPP(&ResourceCollect::GetGlobalBorrowMap, GlobalBorrowMap(ResourceCollect::*)())
        .stubs()
        .will(invoke(MockGetGlobalBorrowMap));
    const auto ret = AlarmHandler::HandlerNoUsedBorrowIds(alarmNumaInfo, type);
    EXPECT_TRUE(ret);
    MOCKER_CPP(&ResourceCollect::GetGlobalBorrowMap, GlobalBorrowMap(ResourceCollect::*)()).reset();
}

std::vector<std::string> MockGenVectorByBorrowItem(const AlarmNumaInfo& alarmNumaInfo)
{
    std::string borrowId = "host1";
    std::vector<std::string> borrowIdsInMem{borrowId};
    return borrowIdsInMem;
}

TEST_F(TestAlarmHandler, HandlerNoUsedBorrowIdsFalse1)
{
    const BorrowItem borrowItem{
        .exportLocNum = 1,
        .exportLocInfo = {nodeLocInfo},
        .exportMemId = 1,
        .importMemId = 2,
        .name = "host1",
    };
    const BorrowItemInfo borrowItemInfo{.borrowItem = std::vector{borrowItem}};
    const LendItemInfo lendItemInfo{
        .lendItemNum = 0,
        .lendItem = {},
    };
    AlarmNumaInfo alarmNumaInfo;
    alarmNumaInfo.numaLoc = expectedNodeLocInfo;
    alarmNumaInfo.borrowItemInfo = borrowItemInfo;
    alarmNumaInfo.lendItemInfo = lendItemInfo;
    WatermarkWarningType type = WatermarkWarningType::HIGH_WATERMARK;
    MOCKER_CPP(&ResourceCollect::GetGlobalBorrowMap, GlobalBorrowMap(ResourceCollect::*)())
        .stubs()
        .will(invoke(MockGetGlobalBorrowMap));
    MOCKER(AlarmHandler::GenVectorByBorrowItem).stubs().will(invoke(MockGenVectorByBorrowItem));
    MOCKER(StatusManager::ReturnByBorrowIdStatus).stubs().will(returnValue(VM_OK));
    const auto ret = AlarmHandler::HandlerNoUsedBorrowIds(alarmNumaInfo, type);
    EXPECT_FALSE(ret);
    MOCKER(AlarmHandler::GenVectorByBorrowItem).reset();
    MOCKER_CPP(&ResourceCollect::GetGlobalBorrowMap, GlobalBorrowMap(ResourceCollect::*)()).reset();
}

TEST_F(TestAlarmHandler, HandlerNoUsedBorrowIdsFalse2)
{
    const BorrowItem borrowItem{
        .exportLocNum = 1,
        .exportLocInfo = {nodeLocInfo},
        .exportMemId = 1,
        .importMemId = 2,
        .name = "host1",
    };
    const BorrowItemInfo borrowItemInfo{.borrowItem = std::vector{borrowItem}};
    const LendItemInfo lendItemInfo{
        .lendItemNum = 0,
        .lendItem = {},
    };
    AlarmNumaInfo alarmNumaInfo;
    alarmNumaInfo.numaLoc = expectedNodeLocInfo;
    alarmNumaInfo.borrowItemInfo = borrowItemInfo;
    alarmNumaInfo.lendItemInfo = lendItemInfo;
    WatermarkWarningType type = WatermarkWarningType::HIGH_WATERMARK;
    MOCKER_CPP(&ResourceCollect::GetGlobalBorrowMap, GlobalBorrowMap(ResourceCollect::*)())
        .stubs()
        .will(invoke(MockGetGlobalBorrowMap));
    MOCKER(AlarmHandler::GenVectorByBorrowItem).stubs().will(invoke(MockGenVectorByBorrowItem));
    MOCKER(StatusManager::MigrateByBorrowIdStatus).stubs().will(returnValue(VM_OK));
    const auto ret = AlarmHandler::HandlerNoUsedBorrowIds(alarmNumaInfo, type);
    EXPECT_FALSE(ret);
    MOCKER(AlarmHandler::GenVectorByBorrowItem).reset();
    MOCKER_CPP(&ResourceCollect::GetGlobalBorrowMap, GlobalBorrowMap(ResourceCollect::*)()).reset();
}

TEST_F(TestAlarmHandler, GenVectorByBorrowItemSuccess)
{
    const BorrowItem borrowItem{
        .exportLocNum = 1,
        .exportLocInfo = {nodeLocInfo},
        .exportMemId = 1,
        .importMemId = 2,
        .name = "host1",
    };
    const BorrowItemInfo borrowItemInfo{.borrowItem = std::vector{borrowItem}};
    const LendItemInfo lendItemInfo{
        .lendItemNum = 0,
        .lendItem = {},
    };
    AlarmNumaInfo alarmNumaInfo;
    alarmNumaInfo.numaLoc = expectedNodeLocInfo;
    alarmNumaInfo.borrowItemInfo = borrowItemInfo;
    alarmNumaInfo.lendItemInfo = lendItemInfo;
    const auto ret = AlarmHandler::GenVectorByBorrowItem(alarmNumaInfo);
    EXPECT_EQ(ret.size(), 1);
}

TEST_F(TestAlarmHandler, TestAlarmEventHandlerSuccess)
{
    BorrowItem borrowItem = BorrowItem{
        .exportLocNum = 1,
        .exportLocInfo = {nodeLocInfo},
        .exportMemId = 1,
        .importMemId = 2,
        .name = "host1",
    };
    BorrowItemInfo borrowItemInfo = BorrowItemInfo{};
    borrowItemInfo.borrowItem.emplace_back(borrowItem);
    LendItemInfo lendItemInfo = LendItemInfo{
        .lendItemNum = 0,
        .lendItem = {},
    };

    AlarmNumaInfo alarmNumaInfo{};
    alarmNumaInfo.numaLoc = expectedNodeLocInfo;
    alarmNumaInfo.borrowItemInfo = borrowItemInfo;
    alarmNumaInfo.lendItemInfo = lendItemInfo;
    UbsVirtNumaMemoryDebtInfo debtInfo{};
    debtInfo.numaId = 0;
    debtInfo.size = 1;
    std::vector<UbsVirtNumaMemoryDebtInfo> debtInfos{};
    debtInfos.push_back(debtInfo);
    WatermarkWarningType type = WatermarkWarningType::LOW_WATERMARK;
    MOCKER(&EscapeAlgorithmModule::GetStrategyAlgorithm).stubs().will(invoke(MockGetStrategyAlgorithmReturnOK));
    MOCKER(UbseGetNodeNumaInfoByNodeId).stubs().will(invoke(MockUbseGetNodeNumaInfoByNodeId));
    auto ret = AlarmHandler::AlarmEventHandler(alarmNumaInfo, debtInfos, type);
    EXPECT_EQ(ret, VM_OK);
    MOCKER(&EscapeAlgorithmModule::GetStrategyAlgorithm).reset();

    MOCKER(&EscapeAlgorithmModule::GetStrategyAlgorithm).stubs().will(invoke(MockGetStrategyAlgorithmReturnWarn));
    ret = AlarmHandler::AlarmEventHandler(alarmNumaInfo, debtInfos, type);
    EXPECT_EQ(ret, VM_OK);
    MOCKER(&EscapeAlgorithmModule::GetStrategyAlgorithm).reset();
    MOCKER(AlarmHandler::GetGlobalResource).reset();
    MOCKER(UbseGetNodeNumaInfoByNodeId).reset();
}

TEST_F(TestAlarmHandler, TestAlarmEventHandlerFailed)
{
    BorrowItem borrowItem = BorrowItem{
        .exportLocNum = 1,
        .exportLocInfo = {nodeLocInfo},
        .exportMemId = 1,
        .importMemId = 2,
        .name = "host1",
    };
    BorrowItemInfo borrowItemInfo = BorrowItemInfo{};
    borrowItemInfo.borrowItem.emplace_back(borrowItem);
    LendItemInfo lendItemInfo = LendItemInfo{
        .lendItemNum = 0,
        .lendItem = {},
    };
    AlarmNumaInfo alarmNumaInfo{};
    alarmNumaInfo.numaLoc = expectedNodeLocInfo;
    alarmNumaInfo.borrowItemInfo = borrowItemInfo;
    alarmNumaInfo.lendItemInfo = lendItemInfo;
    UbsVirtNumaMemoryDebtInfo debtInfo{};
    debtInfo.numaId = 0;
    debtInfo.size = 1;
    std::vector<UbsVirtNumaMemoryDebtInfo> debtInfos{};
    debtInfos.push_back(debtInfo);
    WatermarkWarningType type = WatermarkWarningType::CLEAR_BORROW;
    MOCKER(&AlarmHandler::BorrowClearEventHandler).stubs().will(returnValue(VM_ERROR));
    auto ret = AlarmHandler::AlarmEventHandler(alarmNumaInfo, debtInfos, type);
    EXPECT_EQ(ret, VM_ERROR);
    MOCKER(&AlarmHandler::BorrowClearEventHandler).reset();

    type = WatermarkWarningType::LOW_WATERMARK;
    MOCKER(&EscapeAlgorithmModule::GetStrategyAlgorithm).stubs().will(invoke(MockGetStrategyAlgorithmReturnNull));
    ret = AlarmHandler::AlarmEventHandler(alarmNumaInfo, debtInfos, type);
    EXPECT_EQ(ret, VM_ERROR);
    MOCKER(&EscapeAlgorithmModule::GetStrategyAlgorithm).reset();
    MOCKER(AlarmHandler::GetGlobalResource).reset();
}

// ===================== OomEventHandler Tests =====================

TEST_F(TestAlarmHandler, OomEventHandlerStillInTask)
{
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    MOCKER(&StatusManager::StillInTask).stubs().will(returnValue(true));
    MOCKER(&StatusManager::WaitForTaskCompletion).stubs();
    MOCKER(&AlarmHandler::ProcessOomActions).stubs().will(returnValue(VM_OK));
    VmResult ret = AlarmHandler::OomEventHandler(notify);
    EXPECT_EQ(ret, VM_OK);
    MOCKER(&AlarmHandler::ProcessOomActions).reset();
    MOCKER(&StatusManager::WaitForTaskCompletion).reset();
    MOCKER(&StatusManager::StillInTask).reset();
}

TEST_F(TestAlarmHandler, OomEventHandlerStillInTaskAfterLock)
{
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    // First StillInTask returns false, second returns true (inside lock guard)
    MOCKER(&StatusManager::StillInTask).stubs().will(returnValue(false)).then(returnValue(true));
    MOCKER(&StatusManager::WaitForTaskCompletion).stubs();
    MOCKER(&AlarmHandler::ProcessOomActions).stubs().will(returnValue(VM_OK));
    VmResult ret = AlarmHandler::OomEventHandler(notify);
    EXPECT_EQ(ret, VM_OK);
    MOCKER(&AlarmHandler::ProcessOomActions).reset();
    MOCKER(&StatusManager::WaitForTaskCompletion).reset();
    MOCKER(&StatusManager::StillInTask).reset();
}

TEST_F(TestAlarmHandler, OomEventHandlerGetVirtDebtInfosFail)
{
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    MOCKER(&StatusManager::StillInTask).stubs().will(returnValue(false));
    MOCKER(AlarmHandler::GetVirtDebtInfos).stubs().will(returnValue(VM_ERROR));
    VmResult ret = AlarmHandler::OomEventHandler(notify);
    EXPECT_EQ(ret, VM_ERROR);
    MOCKER(AlarmHandler::GetVirtDebtInfos).reset();
    MOCKER(&StatusManager::StillInTask).reset();
}

TEST_F(TestAlarmHandler, OomEventHandlerGenAlarmNumaInfoFail)
{
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    MOCKER(&StatusManager::StillInTask).stubs().will(returnValue(false));
    MOCKER(AlarmHandler::GetVirtDebtInfos).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::GenAlarmNumaInfo).stubs().will(returnValue(VM_ERROR));
    VmResult ret = AlarmHandler::OomEventHandler(notify);
    EXPECT_EQ(ret, VM_ERROR);
    MOCKER(AlarmHandler::GenAlarmNumaInfo).reset();
    MOCKER(AlarmHandler::GetVirtDebtInfos).reset();
    MOCKER(&StatusManager::StillInTask).reset();
}

TEST_F(TestAlarmHandler, OomEventHandlerHandlerNoUsedBorrowIdsDispatch)
{
    // HandlerNoUsedBorrowIds returns false -> sync dispatch done, no async borrow wait
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    MOCKER(&StatusManager::StillInTask).stubs().will(returnValue(false));
    MOCKER(AlarmHandler::GetVirtDebtInfos).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::GenAlarmNumaInfo).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::HandlerNoUsedBorrowIds).stubs().will(returnValue(false));
    VmResult ret = AlarmHandler::OomEventHandler(notify);
    EXPECT_EQ(ret, VM_OK);
    MOCKER(AlarmHandler::HandlerNoUsedBorrowIds).reset();
    MOCKER(AlarmHandler::GenAlarmNumaInfo).reset();
    MOCKER(AlarmHandler::GetVirtDebtInfos).reset();
    MOCKER(&StatusManager::StillInTask).reset();
}

TEST_F(TestAlarmHandler, OomEventHandlerAlarmEventHandlerFails)
{
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    MOCKER(&StatusManager::StillInTask).stubs().will(returnValue(false));
    MOCKER(AlarmHandler::GetVirtDebtInfos).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::GenAlarmNumaInfo).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::HandlerNoUsedBorrowIds).stubs().will(returnValue(true));
    MOCKER(AlarmHandler::AlarmEventHandler).stubs().will(returnValue(VM_ERROR));
    VmResult ret = AlarmHandler::OomEventHandler(notify);
    EXPECT_EQ(ret, VM_ERROR);
    MOCKER(AlarmHandler::AlarmEventHandler).reset();
    MOCKER(AlarmHandler::HandlerNoUsedBorrowIds).reset();
    MOCKER(AlarmHandler::GenAlarmNumaInfo).reset();
    MOCKER(AlarmHandler::GetVirtDebtInfos).reset();
    MOCKER(&StatusManager::StillInTask).reset();
}

TEST_F(TestAlarmHandler, OomEventHandlerNoAsyncBorrow)
{
    // Full flow: still-in-task no -> GetVirtDebtInfos ok -> GenAlarmNumaInfo ok
    // -> HandlerNoUsedBorrowIds returns true -> AlarmEventHandler ok (no borrow)
    // -> remainingState is not null -> skip future.get(), return VM_OK
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    MOCKER(&StatusManager::StillInTask).stubs().will(returnValue(false));
    MOCKER(AlarmHandler::GetVirtDebtInfos).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::GenAlarmNumaInfo).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::HandlerNoUsedBorrowIds).stubs().will(returnValue(true));
    MOCKER(AlarmHandler::AlarmEventHandler).stubs().will(returnValue(VM_OK));
    MOCKER(&AlarmHandler::WaitForFreeHugePage).stubs().will(returnValue(VM_OK));
    VmResult ret = AlarmHandler::OomEventHandler(notify);
    EXPECT_EQ(ret, VM_OK);
    MOCKER(&AlarmHandler::WaitForFreeHugePage).reset();
    MOCKER(AlarmHandler::AlarmEventHandler).reset();
    MOCKER(AlarmHandler::HandlerNoUsedBorrowIds).reset();
    MOCKER(AlarmHandler::GenAlarmNumaInfo).reset();
    MOCKER(AlarmHandler::GetVirtDebtInfos).reset();
    MOCKER(&StatusManager::StillInTask).reset();
}

// ===================== WaitForFreeHugePage Tests =====================

TEST_F(TestAlarmHandler, WaitForFreeHugePageSuccess)
{
    HostNumaCpuInfo hostNumaCpuInfo;
    hostNumaCpuInfo.nodeId = "node0";
    NumaCpuInfo numaCpuInfo;
    numaCpuInfo.hostName = "host0";
    numaCpuInfo.socketId = 0;
    numaCpuInfo.numaId = 1;
    numaCpuInfo.nrHugePage = 10;
    numaCpuInfo.freeHugePage = 5;
    numaCpuInfo.status = "normal";
    hostNumaCpuInfo.numaCpuInfos.push_back(numaCpuInfo);

    HostVmDomainInfo hostVmDomainInfo;
    hostVmDomainInfo.nodeId = "node0";
    std::vector<HostVmDomainInfo> vmList{hostVmDomainInfo};
    std::vector<HostNumaCpuInfo> numaList{hostNumaCpuInfo};
    ASSERT_EQ(ResourceCollect::GetInstance().VmResourceCollectInfoHandle(vmList, numaList), VM_OK);

    VMNodeLocInfo numaLoc{.hostId = "node0", .socketId = 0, .numaId = 1};
    VmResult ret = AlarmHandler::WaitForFreeHugePage(numaLoc);
    EXPECT_EQ(ret, VM_OK);
}

// ===================== OomEventHandler new paths (concurrent borrow) =====================

std::shared_ptr<std::shared_future<VmResult>> MockMakeSatisfiedFuture()
{
    std::promise<VmResult> promise;
    promise.set_value(VM_OK);
    return std::make_shared<std::shared_future<VmResult>>(promise.get_future().share());
}

TEST_F(TestAlarmHandler, OomEventHandlerPreLockConcurrentBorrow)
{
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    MOCKER(&StatusManager::StillInTask).stubs().will(returnValue(true));
    MOCKER(&StatusManager::GetInFlightBorrowSharedFuture).stubs().will(invoke(MockMakeSatisfiedFuture));
    MOCKER(&AlarmHandler::WaitForFreeHugePage).stubs().will(returnValue(VM_OK));
    VmResult ret = AlarmHandler::OomEventHandler(notify);
    EXPECT_EQ(ret, VM_OK);
    MOCKER(&AlarmHandler::WaitForFreeHugePage).reset();
    MOCKER(&StatusManager::GetInFlightBorrowSharedFuture).reset();
    MOCKER(&StatusManager::StillInTask).reset();
}

TEST_F(TestAlarmHandler, OomEventHandlerPostLockConcurrentBorrow)
{
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    MOCKER(&StatusManager::StillInTask).stubs().will(returnValue(false)).then(returnValue(true));
    MOCKER(&StatusManager::GetInFlightBorrowSharedFuture).stubs().will(invoke(MockMakeSatisfiedFuture));
    MOCKER(&AlarmHandler::WaitForFreeHugePage).stubs().will(returnValue(VM_OK));
    VmResult ret = AlarmHandler::OomEventHandler(notify);
    EXPECT_EQ(ret, VM_OK);
    MOCKER(&AlarmHandler::WaitForFreeHugePage).reset();
    MOCKER(&StatusManager::GetInFlightBorrowSharedFuture).reset();
    MOCKER(&StatusManager::StillInTask).reset();
}

// ===================== ProcessOomActions direct tests =====================

TEST_F(TestAlarmHandler, ProcessOomActionsGetVirtDebtInfosFail)
{
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    MOCKER(AlarmHandler::GetVirtDebtInfos).stubs().will(returnValue(VM_ERROR));
    VmResult ret = AlarmHandler::ProcessOomActions(notify);
    EXPECT_EQ(ret, VM_ERROR);
    MOCKER(AlarmHandler::GetVirtDebtInfos).reset();
}

TEST_F(TestAlarmHandler, ProcessOomActionsGenAlarmNumaInfoFail)
{
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    MOCKER(AlarmHandler::GetVirtDebtInfos).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::GenAlarmNumaInfo).stubs().will(returnValue(VM_ERROR));
    VmResult ret = AlarmHandler::ProcessOomActions(notify);
    EXPECT_EQ(ret, VM_ERROR);
    MOCKER(AlarmHandler::GenAlarmNumaInfo).reset();
    MOCKER(AlarmHandler::GetVirtDebtInfos).reset();
}

TEST_F(TestAlarmHandler, ProcessOomActionsNoUsedBorrowIds)
{
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    MOCKER(AlarmHandler::GetVirtDebtInfos).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::GenAlarmNumaInfo).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::HandlerNoUsedBorrowIds).stubs().will(returnValue(false));
    VmResult ret = AlarmHandler::ProcessOomActions(notify);
    EXPECT_EQ(ret, VM_OK);
    MOCKER(AlarmHandler::HandlerNoUsedBorrowIds).reset();
    MOCKER(AlarmHandler::GenAlarmNumaInfo).reset();
    MOCKER(AlarmHandler::GetVirtDebtInfos).reset();
}

TEST_F(TestAlarmHandler, ProcessOomActionsAlarmEventHandlerFail)
{
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    MOCKER(AlarmHandler::GetVirtDebtInfos).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::GenAlarmNumaInfo).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::HandlerNoUsedBorrowIds).stubs().will(returnValue(true));
    MOCKER(&StatusManager::SetBorrowCompletionState).stubs();
    MOCKER(AlarmHandler::AlarmEventHandler).stubs().will(returnValue(VM_ERROR));
    MOCKER(&StatusManager::GetAndClearBorrowCompletionState)
        .stubs()
        .will(returnValue(std::shared_ptr<BorrowCompletionState>()));
    VmResult ret = AlarmHandler::ProcessOomActions(notify);
    EXPECT_EQ(ret, VM_ERROR);
    MOCKER(&StatusManager::GetAndClearBorrowCompletionState).reset();
    MOCKER(AlarmHandler::AlarmEventHandler).reset();
    MOCKER(&StatusManager::SetBorrowCompletionState).reset();
    MOCKER(AlarmHandler::HandlerNoUsedBorrowIds).reset();
    MOCKER(AlarmHandler::GenAlarmNumaInfo).reset();
    MOCKER(AlarmHandler::GetVirtDebtInfos).reset();
}

TEST_F(TestAlarmHandler, ProcessOomActionsFullSuccess)
{
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    MOCKER(AlarmHandler::GetVirtDebtInfos).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::GenAlarmNumaInfo).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::HandlerNoUsedBorrowIds).stubs().will(returnValue(true));
    MOCKER(&StatusManager::SetBorrowCompletionState).stubs();
    MOCKER(AlarmHandler::AlarmEventHandler).stubs().will(returnValue(VM_OK));
    auto state = std::make_shared<BorrowCompletionState>();
    MOCKER(&StatusManager::GetAndClearBorrowCompletionState).stubs().will(returnValue(state));
    MOCKER(&AlarmHandler::WaitForFreeHugePage).stubs().will(returnValue(VM_OK));
    VmResult ret = AlarmHandler::ProcessOomActions(notify);
    EXPECT_EQ(ret, VM_OK);
    MOCKER(&AlarmHandler::WaitForFreeHugePage).reset();
    MOCKER(&StatusManager::GetAndClearBorrowCompletionState).reset();
    MOCKER(AlarmHandler::AlarmEventHandler).reset();
    MOCKER(&StatusManager::SetBorrowCompletionState).reset();
    MOCKER(AlarmHandler::HandlerNoUsedBorrowIds).reset();
    MOCKER(AlarmHandler::GenAlarmNumaInfo).reset();
    MOCKER(AlarmHandler::GetVirtDebtInfos).reset();
}

TEST_F(TestAlarmHandler, ProcessOomActionsWaitForFreeHugePageFail)
{
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    MOCKER(AlarmHandler::GetVirtDebtInfos).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::GenAlarmNumaInfo).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::HandlerNoUsedBorrowIds).stubs().will(returnValue(true));
    MOCKER(&StatusManager::SetBorrowCompletionState).stubs();
    MOCKER(AlarmHandler::AlarmEventHandler).stubs().will(returnValue(VM_OK));
    auto state = std::make_shared<BorrowCompletionState>();
    MOCKER(&StatusManager::GetAndClearBorrowCompletionState).stubs().will(returnValue(state));
    MOCKER(&AlarmHandler::WaitForFreeHugePage).stubs().will(returnValue(VM_ERROR));
    VmResult ret = AlarmHandler::ProcessOomActions(notify);
    EXPECT_EQ(ret, VM_OK);
    MOCKER(&AlarmHandler::WaitForFreeHugePage).reset();
    MOCKER(&StatusManager::GetAndClearBorrowCompletionState).reset();
    MOCKER(AlarmHandler::AlarmEventHandler).reset();
    MOCKER(&StatusManager::SetBorrowCompletionState).reset();
    MOCKER(AlarmHandler::HandlerNoUsedBorrowIds).reset();
    MOCKER(AlarmHandler::GenAlarmNumaInfo).reset();
    MOCKER(AlarmHandler::GetVirtDebtInfos).reset();
}

// ===================== OomEventHandler WaitForFreeHugePage timeout log =====================

TEST_F(TestAlarmHandler, OomEventHandlerPreLockWaitForFreeHugePageFail)
{
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    MOCKER(&StatusManager::StillInTask).stubs().will(returnValue(true));
    MOCKER(&StatusManager::GetInFlightBorrowSharedFuture).stubs().will(invoke(MockMakeSatisfiedFuture));
    MOCKER(&AlarmHandler::WaitForFreeHugePage).stubs().will(returnValue(VM_ERROR));
    VmResult ret = AlarmHandler::OomEventHandler(notify);
    EXPECT_EQ(ret, VM_OK); // returns the future's result, not WaitForFreeHugePage's
    MOCKER(&AlarmHandler::WaitForFreeHugePage).reset();
    MOCKER(&StatusManager::GetInFlightBorrowSharedFuture).reset();
    MOCKER(&StatusManager::StillInTask).reset();
}

TEST_F(TestAlarmHandler, OomEventHandlerPostLockWaitForFreeHugePageFail)
{
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    MOCKER(&StatusManager::StillInTask).stubs().will(returnValue(false)).then(returnValue(true));
    MOCKER(&StatusManager::GetInFlightBorrowSharedFuture).stubs().will(invoke(MockMakeSatisfiedFuture));
    MOCKER(&AlarmHandler::WaitForFreeHugePage).stubs().will(returnValue(VM_ERROR));
    VmResult ret = AlarmHandler::OomEventHandler(notify);
    EXPECT_EQ(ret, VM_OK);
    MOCKER(&AlarmHandler::WaitForFreeHugePage).reset();
    MOCKER(&StatusManager::GetInFlightBorrowSharedFuture).reset();
    MOCKER(&StatusManager::StillInTask).reset();
}

// ===================== ProcessOomActions async borrow path =====================
namespace {
std::shared_ptr<BorrowCompletionState> g_asyncBorrowState;
} // namespace

void MockSetBorrowCompletionStateCapture(std::shared_ptr<BorrowCompletionState> state)
{
    g_asyncBorrowState = std::move(state);
}

VmResult MockAlarmEventHandlerSatisfyPromise(AlarmNumaInfo&, std::vector<UbsVirtNumaMemoryDebtInfo>&,
                                             WatermarkWarningType)
{
    if (g_asyncBorrowState) {
        g_asyncBorrowState->promise.set_value(VM_OK);
    }
    return VM_OK;
}

TEST_F(TestAlarmHandler, ProcessOomActionsAsyncBorrowSuccess)
{
    g_asyncBorrowState.reset();
    Notify notify{.nodeId = "node0", .socketId = 0, .numaId = 1, .waterNotify = false, .oomEventFlag = true};
    MOCKER(AlarmHandler::GetVirtDebtInfos).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::GenAlarmNumaInfo).stubs().will(returnValue(VM_OK));
    MOCKER(AlarmHandler::HandlerNoUsedBorrowIds).stubs().will(returnValue(true));

    MOCKER(&StatusManager::SetBorrowCompletionState).stubs().will(invoke(MockSetBorrowCompletionStateCapture));
    MOCKER(AlarmHandler::AlarmEventHandler).stubs().will(invoke(MockAlarmEventHandlerSatisfyPromise));

    MOCKER(&StatusManager::GetAndClearBorrowCompletionState)
        .stubs()
        .will(returnValue(std::shared_ptr<BorrowCompletionState>()));
    MOCKER(&AlarmHandler::WaitForFreeHugePage).stubs().will(returnValue(VM_OK));

    VmResult ret = AlarmHandler::ProcessOomActions(notify);
    EXPECT_EQ(ret, VM_OK);

    g_asyncBorrowState.reset();
    MOCKER(&AlarmHandler::WaitForFreeHugePage).reset();
    MOCKER(&StatusManager::GetAndClearBorrowCompletionState).reset();
    MOCKER(AlarmHandler::AlarmEventHandler).reset();
    MOCKER(&StatusManager::SetBorrowCompletionState).reset();
    MOCKER(AlarmHandler::HandlerNoUsedBorrowIds).reset();
    MOCKER(AlarmHandler::GenAlarmNumaInfo).reset();
    MOCKER(AlarmHandler::GetVirtDebtInfos).reset();
}

// ===================== ParseOomMsg Tests =====================

TEST_F(TestAlarmHandler, ParseOomMsgEmptyInput)
{
    uint16_t numaCount = 0;
    std::vector<uint16_t> numaIds{};
    uint8_t reason = 0;
    EXPECT_EQ(AlarmHandler::ParseOomMsg("", numaCount, numaIds, reason), VM_ERROR);
    EXPECT_TRUE(numaIds.empty());
}

TEST_F(TestAlarmHandler, ParseOomMsgFormatError)
{
    uint16_t numaCount = 0;
    std::vector<uint16_t> numaIds{};
    uint8_t reason = 0;
    EXPECT_EQ(AlarmHandler::ParseOomMsg("1_2", numaCount, numaIds, reason), VM_ERROR);
    EXPECT_TRUE(numaIds.empty());
}

TEST_F(TestAlarmHandler, ParseOomMsgCountMismatch)
{
    uint16_t numaCount = 0;
    std::vector<uint16_t> numaIds{};
    uint8_t reason = 0;
    EXPECT_EQ(AlarmHandler::ParseOomMsg("2_1_2", numaCount, numaIds, reason), VM_ERROR);
    EXPECT_TRUE(numaIds.empty());
}

TEST_F(TestAlarmHandler, ParseOomMsgInvalidNumber)
{
    uint16_t numaCount = 0;
    std::vector<uint16_t> numaIds{};
    uint8_t reason = 0;
    EXPECT_EQ(AlarmHandler::ParseOomMsg("x_1_2", numaCount, numaIds, reason), VM_ERROR);
}

TEST_F(TestAlarmHandler, ParseOomMsgSuccess)
{
    uint16_t numaCount = 0;
    std::vector<uint16_t> numaIds{};
    uint8_t reason = 0;
    EXPECT_EQ(AlarmHandler::ParseOomMsg("1_3_2", numaCount, numaIds, reason), VM_OK);
    EXPECT_EQ(numaCount, 1);
    ASSERT_EQ(numaIds.size(), 1);
    EXPECT_EQ(numaIds[0], 3);
    EXPECT_EQ(reason, 2);
}

// ===================== OomAdapter Tests =====================

uint32_t MockUbseGetCurrentNodeOk(ubse::election::UbseRoleInfo& curNodeInfo)
{
    curNodeInfo.nodeId = "node0";
    return UBSE_OK;
}

uint32_t MockUbseGetNodeNumaInfoEmpty(const std::string&, std::vector<UbseNodeNumaInfo>&)
{
    return UBSE_OK;
}

uint32_t MockUbseGetNodeNumaInfoNotFound(const std::string&, std::vector<UbseNodeNumaInfo>& numaNodeInfoList)
{
    UbseNodeNumaInfo info{};
    info.numaId = 5;
    info.socketId = 2;
    numaNodeInfoList.push_back(info);
    return UBSE_OK;
}

uint32_t MockUbseGetNodeNumaInfoMatch(const std::string&, std::vector<UbseNodeNumaInfo>& numaNodeInfoList)
{
    UbseNodeNumaInfo info{};
    info.numaId = 3;
    info.socketId = 1;
    numaNodeInfoList.push_back(info);
    return UBSE_OK;
}

TEST_F(TestAlarmHandler, OomAdapterUnexpectedEvent)
{
    EXPECT_EQ(AlarmHandler::OomAdapter(static_cast<ubse::ras::ALARM_FAULT_TYPE>(999), "1_0_2"),
              static_cast<uint32_t>(VM_ERROR));
}

TEST_F(TestAlarmHandler, OomAdapterParseFail)
{
    EXPECT_EQ(AlarmHandler::OomAdapter(ubse::ras::ALARM_OOM_EVENT, ""), static_cast<uint32_t>(VM_ERROR));
}

TEST_F(TestAlarmHandler, OomAdapterNonHugePageReason)
{
    // reason=1 != HUGE_PAGE_OOM(2): ignored and returns VM_OK
    EXPECT_EQ(AlarmHandler::OomAdapter(ubse::ras::ALARM_OOM_EVENT, "1_0_1"), static_cast<uint32_t>(VM_OK));
}

TEST_F(TestAlarmHandler, OomAdapterGetCurrentNodeFail)
{
    MOCKER(ubse::election::UbseGetCurrentNodeInfo).stubs().will(returnValue(UBSE_ERR_AUTH_FAILED));
    EXPECT_EQ(AlarmHandler::OomAdapter(ubse::ras::ALARM_OOM_EVENT, "1_0_2"), static_cast<uint32_t>(VM_ERROR));
    MOCKER(ubse::election::UbseGetCurrentNodeInfo).reset();
}

TEST_F(TestAlarmHandler, OomAdapterNumaInfoEmpty)
{
    MOCKER(ubse::election::UbseGetCurrentNodeInfo).stubs().will(invoke(MockUbseGetCurrentNodeOk));
    MOCKER(UbseGetNodeNumaInfoByNodeId).stubs().will(invoke(MockUbseGetNodeNumaInfoEmpty));
    EXPECT_EQ(AlarmHandler::OomAdapter(ubse::ras::ALARM_OOM_EVENT, "1_0_2"), static_cast<uint32_t>(VM_ERROR));
    MOCKER(UbseGetNodeNumaInfoByNodeId).reset();
    MOCKER(ubse::election::UbseGetCurrentNodeInfo).reset();
}

TEST_F(TestAlarmHandler, OomAdapterNumaNotFound)
{
    MOCKER(ubse::election::UbseGetCurrentNodeInfo).stubs().will(invoke(MockUbseGetCurrentNodeOk));
    MOCKER(UbseGetNodeNumaInfoByNodeId).stubs().will(invoke(MockUbseGetNodeNumaInfoNotFound));
    EXPECT_EQ(AlarmHandler::OomAdapter(ubse::ras::ALARM_OOM_EVENT, "1_0_2"), static_cast<uint32_t>(VM_ERROR));
    MOCKER(UbseGetNodeNumaInfoByNodeId).reset();
    MOCKER(ubse::election::UbseGetCurrentNodeInfo).reset();
}

TEST_F(TestAlarmHandler, OomAdapterSuccessDispatch)
{
    MOCKER(ubse::election::UbseGetCurrentNodeInfo).stubs().will(invoke(MockUbseGetCurrentNodeOk));
    MOCKER(UbseGetNodeNumaInfoByNodeId).stubs().will(invoke(MockUbseGetNodeNumaInfoMatch));
    MOCKER(AlarmHandler::OomEventHandler).stubs().will(returnValue(VM_OK));
    // oomNumaId == 3 matches the mocked topology entry
    EXPECT_EQ(AlarmHandler::OomAdapter(ubse::ras::ALARM_OOM_EVENT, "1_3_2"), static_cast<uint32_t>(VM_OK));
    MOCKER(AlarmHandler::OomEventHandler).reset();
    MOCKER(UbseGetNodeNumaInfoByNodeId).reset();
    MOCKER(ubse::election::UbseGetCurrentNodeInfo).reset();
}

// ===================== ParseNodeLocInfo Tests =====================

TEST_F(TestAlarmHandler, ParseNodeLocInfoEmpty)
{
    Notify notify{};
    EXPECT_EQ(::vm::ParseNodeLocInfo("", notify), VM_ERROR_INVAL);
}

TEST_F(TestAlarmHandler, ParseNodeLocInfoNormal)
{
    Notify notify{};
    EXPECT_EQ(::vm::ParseNodeLocInfo("nodeA/1/2", notify), VM_OK);
    EXPECT_EQ(notify.nodeId, "nodeA");
    EXPECT_EQ(notify.socketId, 1);
    EXPECT_EQ(notify.numaId, 2);
}

TEST_F(TestAlarmHandler, ParseNodeLocInfoExtraLevelIgnored)
{
    Notify notify{};
    EXPECT_EQ(::vm::ParseNodeLocInfo("nodeA/1/2/9", notify), VM_OK);
    EXPECT_EQ(notify.nodeId, "nodeA");
    EXPECT_EQ(notify.socketId, 1);
    EXPECT_EQ(notify.numaId, 2);
}

// ===================== ParseNodeLocInfoJson Tests =====================

TEST_F(TestAlarmHandler, ParseNodeLocInfoJsonMissingKey)
{
    rapidjson::Document doc;
    doc.Parse("{\"other\":\"nodeA/1/2\"}");
    Notify notify{};
    EXPECT_EQ(::vm::ParseNodeLocInfoJson(doc, "numaLoc", notify), VM_ERROR);
}

TEST_F(TestAlarmHandler, ParseNodeLocInfoJsonNotString)
{
    rapidjson::Document doc;
    doc.Parse("{\"numaLoc\":123}");
    Notify notify{};
    EXPECT_EQ(::vm::ParseNodeLocInfoJson(doc, "numaLoc", notify), VM_ERROR);
}

TEST_F(TestAlarmHandler, ParseNodeLocInfoJsonInvalidValue)
{
    rapidjson::Document doc;
    doc.Parse("{\"numaLoc\":\"\"}");
    Notify notify{};
    EXPECT_EQ(::vm::ParseNodeLocInfoJson(doc, "numaLoc", notify), VM_ERROR_INVAL);
}

TEST_F(TestAlarmHandler, ParseNodeLocInfoJsonSuccess)
{
    rapidjson::Document doc;
    doc.Parse("{\"numaLoc\":\"nodeB/0/4\"}");
    Notify notify{};
    EXPECT_EQ(::vm::ParseNodeLocInfoJson(doc, "numaLoc", notify), VM_OK);
    EXPECT_EQ(notify.nodeId, "nodeB");
    EXPECT_EQ(notify.socketId, 0);
    EXPECT_EQ(notify.numaId, 4);
}
} // namespace ubse::vm::ut