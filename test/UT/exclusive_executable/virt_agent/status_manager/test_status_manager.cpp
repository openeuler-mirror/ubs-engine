/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2024-2024. All rights reserved.
 */
#include "test_status_manager.h"

#include <chrono>
#include <cmath>
#include <thread>

#include <mockcpp/mokc.h>
#include <ubse_storage.h>

#include "resource_collect.h"
#include "status_manager.h"
#include "vm_configuration.h"
#include "vm_task_counter.h"

using namespace vm;
using namespace vm::mempooling;
using namespace ubse::storage;

namespace ubse::ut::vm {
int callCount = 0;
void TestStatusManager::SetUp()
{
    Test::SetUp();
}

void TestStatusManager::TearDown()
{
    GlobalMockObject::verify();
    Test::TearDown();
}

UBSRMRSMemBorrowFunc MockUBSRMRSMemBorrow()
{
    return [](const SrcMemoryBorrowParam& srcParam, const std::vector<uint64_t>& borrowSizes,
              const WaterMark& waterMark, MemBorrowExecuteResult& result) {
        result = {{"testBorrowId"}, {1}};
        return VM_OK;
    };
}

UBSRMRSMemMigrateFunc MockUBSRMRSMemMigrate()
{
    return [](const SrcMemoryBorrowParam&, const std::vector<VMPresetParam>&, const MemBorrowExecuteResult&) {
        return VM_OK;
    };
}

UBSRMRSMemMigrateFunc MockUBSRMRSMemMigrateFail()
{
    return [](const SrcMemoryBorrowParam&, const std::vector<VMPresetParam>&, const MemBorrowExecuteResult&) {
        return VM_ERROR;
    };
}

UBSRMRSMemReturnFunc MockUBSRMRSMemReturn()
{
    return [](const SrcMemoryBorrowParam& srcParam, const std::vector<std::string>& borrowIds,
              const std::vector<pid_t>& pids) {
        callCount++;
        return VM_OK;
    };
}

TEST_F(TestStatusManager, LoadGlobalBorrowMapSuccess)
{
    MOCKER(&ResourceCollect::InitGlobalBorrowMap).stubs().will(returnValue(VM_OK));
    GlobalBorrowMap globalBorrowMap_ = {
        {"id1", {"id1", 4, MemMigrateStatus::READY_TO_MIGRATE, {"compute01", "2", 2, 2}}}, {"id2", {}}};
    MOCKER(MempoolingModule::UBSRMRSMemReturn).stubs().will(invoke(MockUBSRMRSMemReturn));
    StatusManager::LoadGlobalBorrowMap();
    MOCKER(&ResourceCollect::InitGlobalBorrowMap).reset();
    MOCKER(MempoolingModule::UBSRMRSMemReturn).reset();
}

TEST_F(TestStatusManager, LoadGlobalBorrowMapExcludeReady)
{
    MOCKER(&ResourceCollect::InitGlobalBorrowMap).stubs().will(returnValue(VM_OK));
    GlobalBorrowMap globalBorrowMap_ = {
        {"id1", {"id1", 4, {MemMigrateStatus::READY_TO_MIGRATE}, {"compute01", "2", 2, 2}}},
        {"id2", {"id2", 4, {MemMigrateStatus::MIGRATE_SUCCESS}, {"compute01", "2", 2, 2}}}};
    ResourceCollect::globalBorrowMap_ = globalBorrowMap_;
    callCount = 0;
    MOCKER(MempoolingModule::UBSRMRSMemReturn).stubs().will(invoke(MockUBSRMRSMemReturn));
    StatusManager::LoadGlobalBorrowMap();
    EXPECT_EQ(1, callCount);
    MOCKER(&ResourceCollect::InitGlobalBorrowMap).reset();
    MOCKER(MempoolingModule::UBSRMRSMemReturn).reset();
    globalBorrowMap_.clear();
    ResourceCollect::globalBorrowMap_ = globalBorrowMap_;
}

TEST_F(TestStatusManager, LoadGlobalBorrowMapFailed)
{
    GlobalBorrowMap globalBorrowMap_ = {
        {"id1", {"id1", 4, MemMigrateStatus::READY_TO_MIGRATE, {"compute01", "2", 2, 2}}}, {"id2", {}}};
    MOCKER(&ResourceCollect::InitGlobalBorrowMap).stubs().will(returnValue(VM_ERROR));
    StatusManager::LoadGlobalBorrowMap();
    MOCKER(&ResourceCollect::InitGlobalBorrowMap).reset();

    MOCKER(&ResourceCollect::InitGlobalBorrowMap).stubs().will(returnValue(VM_OK));
    MOCKER(MempoolingModule::UBSRMRSMemReturn).stubs().will(returnValue(nullptr));
    StatusManager::LoadGlobalBorrowMap();
    MOCKER(&ResourceCollect::InitGlobalBorrowMap).reset();
    MOCKER(MempoolingModule::UBSRMRSMemReturn).reset();
}

TEST_F(TestStatusManager, EscapeStrategyHandleBorrow)
{
    VMNodeLocInfo nodeLoc = {"host1", "host-id-1", 0, 0};
    EscapeAction escapeAction;
    escapeAction.actionType = EscapeActionType::BORROW;
    escapeAction.curNodeLoc = nodeLoc;
    escapeAction.borrowSizes = {1024, 2048};

    StatusManager::GetInstance().EscapeStrategyHandle(escapeAction);
}

TEST_F(TestStatusManager, TestEscapeStrategyHandleReturn)
{
    VMNodeLocInfo nodeLoc = {"host1", "host-id-1", 0, 0};
    EscapeAction escapeAction;
    escapeAction.actionType = EscapeActionType::RETURN;
    escapeAction.curNodeLoc = nodeLoc;
    escapeAction.returnMemNames = {"123", "456"};
    escapeAction.borrowSizes = {1024, 2048};

    MOCKER(&StatusManager::MemoryReturnOperation).stubs();
    StatusManager::GetInstance().EscapeStrategyHandle(escapeAction);
    MOCKER(&StatusManager::MemoryReturnOperation).reset();
    escapeAction.returnMemNames = {};
    MOCKER(&StatusManager::MemoryReturnOperation).stubs();
    StatusManager::GetInstance().EscapeStrategyHandle(escapeAction);
    MOCKER(&StatusManager::MemoryReturnOperation).reset();
}

TEST_F(TestStatusManager, TestEscapeStrategyHandleNope)
{
    VMNodeLocInfo nodeLoc = {"host1", "host-id-1", 0, 0};
    EscapeAction escapeAction;
    escapeAction.actionType = EscapeActionType::NOPE;
    escapeAction.curNodeLoc = nodeLoc;
    escapeAction.returnMemNames = {"123", "456"};
    escapeAction.borrowSizes = {1024, 2048};

    StatusManager::GetInstance().EscapeStrategyHandle(escapeAction);
}

TEST_F(TestStatusManager, TestEscapeStrategyHandleDefault)
{
    VMNodeLocInfo nodeLoc = {"host1", "host-id-1", 0, 0};
    EscapeAction escapeAction;
    escapeAction.curNodeLoc = nodeLoc;
    escapeAction.returnMemNames = {"123", "456"};
    escapeAction.borrowSizes = {1024, 2048};

    StatusManager::GetInstance().EscapeStrategyHandle(escapeAction);
}

TEST_F(TestStatusManager, TestMemoryBorrowOperationBorrowFail)
{
    VMNodeLocInfo originNode = {"host1", "host-id-1", 0, 0};
    std::vector<pid_t> pids = {1, 2, 3};
    std::vector<uint64_t> borrowSizes = {1024, 2048};
    VmConfiguration::GetInstance().SetDefaultWaterConf();

    MOCKER(MempoolingModule::UBSRMRSMemBorrow).stubs().will(returnValue(static_cast<UBSRMRSMemBorrowFunc>(nullptr)));
    MOCKER(StatusManager::CleanEmptyBorrowRes).expects(never());
    MOCKER(StatusManager::GenerateBorrowIdStatuses).expects(never());
    auto result = StatusManager::GetInstance().MemoryBorrowOperation(originNode, pids, borrowSizes);
    EXPECT_EQ(result, VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).reset();
}

TEST_F(TestStatusManager, TestMemoryBorrowOperationBorrowSuccess)
{
    VMNodeLocInfo originNode = {"host1", "host-id-1", 0, 0};
    std::vector<pid_t> pids = {1, 2, 3};
    std::vector<uint64_t> borrowSizes = {1024, 2048};
    VmConfiguration::GetInstance().SetDefaultWaterConf();

    MOCKER(MempoolingModule::UBSRMRSMemBorrow).stubs().will(invoke(MockUBSRMRSMemBorrow));
    MOCKER(MempoolingModule::UBSRMRSMemMigrate).stubs().will(invoke(MockUBSRMRSMemMigrate));
    MOCKER(StatusManager::MigrateSuccessBorrowId).expects(once());
    auto result = StatusManager::GetInstance().MemoryBorrowOperation(originNode, pids, borrowSizes);
    EXPECT_EQ(result, VM_OK);
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).reset();
    MOCKER(MempoolingModule::UBSRMRSMemMigrate).reset();
}

TEST_F(TestStatusManager, TestMemoryBorrowOperationMigrateFail)
{
    VMNodeLocInfo originNode = {"host1", "host-id-1", 0, 0};
    std::vector<pid_t> pids = {1, 2, 3};
    std::vector<uint64_t> borrowSizes = {1024, 2048};
    VmConfiguration::GetInstance().SetDefaultWaterConf();

    MOCKER(MempoolingModule::UBSRMRSMemBorrow).stubs().will(invoke(MockUBSRMRSMemBorrow));
    MOCKER(MempoolingModule::UBSRMRSMemMigrate).stubs().will(returnValue(static_cast<UBSRMRSMemMigrateFunc>(nullptr)));
    MOCKER(StatusManager::MigrateSuccessBorrowId).expects(never());
    auto result = StatusManager::GetInstance().MemoryBorrowOperation(originNode, pids, borrowSizes);
    EXPECT_EQ(result, VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).reset();
    MOCKER(MempoolingModule::UBSRMRSMemMigrate).reset();
}

TEST_F(TestStatusManager, TestMemoryBorrowOperationMigrateReturnFail)
{
    VMNodeLocInfo originNode = {"host1", "host-id-1", 0, 0};
    std::vector<pid_t> pids = {1, 2, 3};
    std::vector<uint64_t> borrowSizes = {1024, 2048};
    VmConfiguration::GetInstance().SetDefaultWaterConf();

    MOCKER(MempoolingModule::UBSRMRSMemBorrow).stubs().will(invoke(MockUBSRMRSMemBorrow));
    MOCKER(MempoolingModule::UBSRMRSMemMigrate).stubs().will(invoke(MockUBSRMRSMemMigrateFail));
    MOCKER(StatusManager::MigrateSuccessBorrowId).expects(never());
    auto result = StatusManager::GetInstance().MemoryBorrowOperation(originNode, pids, borrowSizes);
    EXPECT_EQ(result, VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).reset();
    MOCKER(MempoolingModule::UBSRMRSMemMigrate).reset();
}

TEST_F(TestStatusManager, TestMemoryReturnOperationSuccess)
{
    VMNodeLocInfo nodeLoc = {"host1", "host-id-1", 0, 0};
    EscapeAction escapeAction;
    escapeAction.curNodeLoc = nodeLoc;
    escapeAction.returnMemNames = {"123", "456"};
    std::vector<pid_t> pids = {1, 2, 3};

    MOCKER(MempoolingModule::UBSRMRSMemReturn).stubs().will(invoke(MockUBSRMRSMemReturn));
    MOCKER(&ResourceCollect::GetPidsOnNuma).stubs().will(returnValue(pids));
    MOCKER(ResourceCollect::GetInstance().DeleteGlobalBorrowMap).expects(once());
    StatusManager::GetInstance().MemoryReturnOperation(escapeAction);
    MOCKER(&ResourceCollect::GetPidsOnNuma).reset();
    MOCKER(MempoolingModule::UBSRMRSMemReturn).reset();
}

TEST_F(TestStatusManager, TestMemoryReturnOperationFailed)
{
    VMNodeLocInfo nodeLoc = {"host1", "host-id-1", 0, 0};
    EscapeAction escapeAction;
    escapeAction.curNodeLoc = nodeLoc;
    escapeAction.returnMemNames = {"123", "456"};
    std::vector<pid_t> pids = {1, 2, 3};

    MOCKER(MempoolingModule::UBSRMRSMemReturn).stubs().will(returnValue(static_cast<UBSRMRSMemReturnFunc>(nullptr)));
    MOCKER(&ResourceCollect::GetPidsOnNuma).stubs().will(returnValue(pids));
    MOCKER(ResourceCollect::GetInstance().DeleteGlobalBorrowMap).expects(never());
    MOCKER(VmTaskCounter::CompleteTask).expects(once());
    StatusManager::GetInstance().MemoryReturnOperation(escapeAction);
    MOCKER(&ResourceCollect::GetPidsOnNuma).reset();
    MOCKER(MempoolingModule::UBSRMRSMemReturn).reset();
}

TEST_F(TestStatusManager, BorrowFilterSetTest)
{
    VMNodeLocInfo nodeInfo = {"compute01", "host1", 0, 1};
    StatusManager::AddTaskFilterSet(nodeInfo);
    EXPECT_TRUE(StatusManager::StillInTask(nodeInfo.hostId, nodeInfo.socketId, nodeInfo.numaId));
    StatusManager::RemoveTaskFilterSet(nodeInfo);
    EXPECT_FALSE(StatusManager::StillInTask(nodeInfo.hostId, nodeInfo.socketId, nodeInfo.numaId));
}

TEST_F(TestStatusManager, MigrateByBorrowIdStatusSuccess)
{
    const SrcMemoryBorrowParam srcMemoryBorrowParam{
        .srcNid = "host1",
        .srcSocketId = 0,
        .srcNumaId = 1,
    };
    const VMNodeLocInfo nodeLocInfo{
        .hostName = "host1",
        .hostId = "host1",
        .socketId = 0,
        .numaId = 1,
    };
    const BorrowIdStatus borrowIdStatus{
        .borrowId = "host1",
        .presentNumaId = 4,
        .memMigrateStatus = MemMigrateStatus::READY_TO_MIGRATE,
        .nodeLocInfo = nodeLocInfo,
    };
    std::vector BorrowIdStatuses{borrowIdStatus};
    MOCKER_CPP(&ResourceCollect::GetPidsOnNuma,
               std::vector<pid_t>(ResourceCollect::*)(const VMNodeLocInfo&, const std::string&))
        .stubs()
        .will(returnValue(std::vector{1}));
    MOCKER(MempoolingModule::UBSRMRSMemMigrate).stubs().will(invoke(MockUBSRMRSMemMigrate));
    const auto ret = StatusManager::MigrateByBorrowIdStatus(srcMemoryBorrowParam, BorrowIdStatuses);
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestStatusManager, MigrateByBorrowIdStatusFail1)
{
    const SrcMemoryBorrowParam srcMemoryBorrowParam{
        .srcNid = "host1",
        .srcSocketId = 0,
        .srcNumaId = 1,
    };
    const VMNodeLocInfo nodeLocInfo{.hostName = "host1", .hostId = "host1", .socketId = 0, .numaId = 1};
    const BorrowIdStatus borrowIdStatus{.borrowId = "host1",
                                        .presentNumaId = 4,
                                        .memMigrateStatus = MemMigrateStatus::READY_TO_MIGRATE,
                                        .nodeLocInfo = nodeLocInfo};
    std::vector BorrowIdStatuses{borrowIdStatus};
    MOCKER_CPP(&ResourceCollect::GetPidsOnNuma,
               std::vector<pid_t>(ResourceCollect::*)(const VMNodeLocInfo&, const std::string&))
        .stubs()
        .will(returnValue(std::vector<pid_t>{}));
    const auto ret = StatusManager::MigrateByBorrowIdStatus(srcMemoryBorrowParam, BorrowIdStatuses);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestStatusManager, MigrateByBorrowIdStatusFail2)
{
    const SrcMemoryBorrowParam srcMemoryBorrowParam{
        .srcNid = "host1",
        .srcSocketId = 0,
        .srcNumaId = 1,
    };
    const VMNodeLocInfo nodeLocInfo{.hostName = "host1", .hostId = "host1", .socketId = 0, .numaId = 1};
    const BorrowIdStatus borrowIdStatus{.borrowId = "host1",
                                        .presentNumaId = 4,
                                        .memMigrateStatus = MemMigrateStatus::READY_TO_MIGRATE,
                                        .nodeLocInfo = nodeLocInfo};
    std::vector BorrowIdStatuses{borrowIdStatus};
    MOCKER_CPP(&ResourceCollect::GetPidsOnNuma,
               std::vector<pid_t>(ResourceCollect::*)(const VMNodeLocInfo&, const std::string&))
        .stubs()
        .will(returnValue(std::vector{1}));
    MOCKER(MempoolingModule::UBSRMRSMemMigrate).stubs().will(returnValue(static_cast<UBSRMRSMemMigrateFunc>(nullptr)));
    const auto ret = StatusManager::MigrateByBorrowIdStatus(srcMemoryBorrowParam, BorrowIdStatuses);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestStatusManager, ReturnByBorrowIdStatusSuccess)
{
    const SrcMemoryBorrowParam srcMemoryBorrowParam{
        .srcNid = "host1",
        .srcSocketId = 0,
        .srcNumaId = 1,
    };
    const VMNodeLocInfo nodeLocInfo{.hostName = "host1", .hostId = "host1", .socketId = 0, .numaId = 1};
    const BorrowIdStatus borrowIdStatus{.borrowId = "host1",
                                        .presentNumaId = 4,
                                        .memMigrateStatus = MemMigrateStatus::READY_TO_MIGRATE,
                                        .nodeLocInfo = nodeLocInfo};
    std::vector BorrowIdStatuses{borrowIdStatus};
    MOCKER_CPP(&ResourceCollect::GetPidsOnNuma,
               std::vector<pid_t>(ResourceCollect::*)(const VMNodeLocInfo&, const std::string&))
        .stubs()
        .will(returnValue(std::vector{1}));
    MOCKER(MempoolingModule::UBSRMRSMemReturn).stubs().will(invoke(MockUBSRMRSMemReturn));
    const auto ret = StatusManager::ReturnByBorrowIdStatus(srcMemoryBorrowParam, BorrowIdStatuses);
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestStatusManager, ReturnByBorrowIdStatusFail1)
{
    const SrcMemoryBorrowParam srcMemoryBorrowParam{
        .srcNid = "host1",
        .srcSocketId = 0,
        .srcNumaId = 1,
    };
    const VMNodeLocInfo nodeLocInfo{.hostName = "host1", .hostId = "host1", .socketId = 0, .numaId = 1};
    const BorrowIdStatus borrowIdStatus{.borrowId = "host1",
                                        .presentNumaId = 4,
                                        .memMigrateStatus = MemMigrateStatus::READY_TO_MIGRATE,
                                        .nodeLocInfo = nodeLocInfo};
    std::vector BorrowIdStatuses{borrowIdStatus};
    MOCKER_CPP(&ResourceCollect::GetPidsOnNuma,
               std::vector<pid_t>(ResourceCollect::*)(const VMNodeLocInfo&, const std::string&))
        .stubs()
        .will(returnValue(std::vector<pid_t>{}));
    const auto ret = StatusManager::ReturnByBorrowIdStatus(srcMemoryBorrowParam, BorrowIdStatuses);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestStatusManager, ReturnByBorrowIdStatusFail2)
{
    const SrcMemoryBorrowParam srcMemoryBorrowParam{
        .srcNid = "host1",
        .srcSocketId = 0,
        .srcNumaId = 1,
    };
    const VMNodeLocInfo nodeLocInfo{.hostName = "host1", .hostId = "host1", .socketId = 0, .numaId = 1};
    const BorrowIdStatus borrowIdStatus{.borrowId = "host1",
                                        .presentNumaId = 4,
                                        .memMigrateStatus = MemMigrateStatus::READY_TO_MIGRATE,
                                        .nodeLocInfo = nodeLocInfo};
    std::vector BorrowIdStatuses{borrowIdStatus};
    MOCKER_CPP(&ResourceCollect::GetPidsOnNuma,
               std::vector<pid_t>(ResourceCollect::*)(const VMNodeLocInfo&, const std::string&))
        .stubs()
        .will(returnValue(std::vector{1}));
    MOCKER(MempoolingModule::UBSRMRSMemReturn).stubs().will(returnValue(static_cast<UBSRMRSMemReturnFunc>(nullptr)));
    const auto ret = StatusManager::ReturnByBorrowIdStatus(srcMemoryBorrowParam, BorrowIdStatuses);
    EXPECT_EQ(ret, VM_ERROR);
}
// ===================== BorrowCompletionState Tests =====================

TEST_F(TestStatusManager, BorrowCompletionStateSetGetClear)
{
    // Test SetBorrowCompletionState and GetAndClearBorrowCompletionState
    auto state = std::make_shared<BorrowCompletionState>();
    EXPECT_NE(state, nullptr);

    // Initially no state
    auto initial = StatusManager::GetAndClearBorrowCompletionState();
    EXPECT_EQ(initial, nullptr);

    // Set then get
    StatusManager::SetBorrowCompletionState(state);
    auto retrieved = StatusManager::GetAndClearBorrowCompletionState();
    EXPECT_EQ(retrieved, state);

    // After clear, should be null again
    auto afterClear = StatusManager::GetAndClearBorrowCompletionState();
    EXPECT_EQ(afterClear, nullptr);
}

TEST_F(TestStatusManager, BorrowCompletionStateOverwrite)
{
    // Overwrite existing state should work
    auto state1 = std::make_shared<BorrowCompletionState>();
    auto state2 = std::make_shared<BorrowCompletionState>();

    StatusManager::SetBorrowCompletionState(state1);
    // Overwrite without getting
    StatusManager::SetBorrowCompletionState(state2);
    // Should get state2 (the last one)
    auto retrieved = StatusManager::GetAndClearBorrowCompletionState();
    EXPECT_EQ(retrieved, state2);
    // state1 promise is destroyed (unique, not shared)
}

TEST_F(TestStatusManager, WhetherEnterBorrowQueueConsumesState)
{
    // Verify that WhetherEnterBorrowQueue consumes the thread-local state
    auto state = std::make_shared<BorrowCompletionState>();
    StatusManager::SetBorrowCompletionState(state);

    VMNodeLocInfo nodeLoc = {"host1", "host-id-1", 0, 0};
    EscapeAction escapeAction;
    escapeAction.actionType = EscapeActionType::BORROW;
    escapeAction.curNodeLoc = nodeLoc;
    escapeAction.borrowSizes = {1024, 2048};

    // This should consume the state from thread_local and push BorrowTask to queue
    StatusManager::GetInstance().WhetherEnterBorrowQueue(escapeAction);

    // State should be consumed (moved into queue)
    auto remaining = StatusManager::GetAndClearBorrowCompletionState();
    EXPECT_EQ(remaining, nullptr);
}

TEST_F(TestStatusManager, WhetherEnterBorrowQueueNoState)
{
    // Verify WhetherEnterBorrowQueue works even without a pre-set state
    VMNodeLocInfo nodeLoc = {"host1", "host-id-1", 0, 0};
    EscapeAction escapeAction;
    escapeAction.actionType = EscapeActionType::BORROW;
    escapeAction.curNodeLoc = nodeLoc;
    escapeAction.borrowSizes = {1024, 2048};

    // No state set before call
    StatusManager::GetInstance().WhetherEnterBorrowQueue(escapeAction);

    // Should not crash; state remains null
    auto remaining = StatusManager::GetAndClearBorrowCompletionState();
    EXPECT_EQ(remaining, nullptr);
}

// ===================== Init / simple state helpers =====================

TEST_F(TestStatusManager, InitReturnsOk)
{
    EXPECT_EQ(StatusManager::GetInstance().Init(), VM_OK);
}

TEST_F(TestStatusManager, MigrateSuccessBorrowIdMarksAllSuccess)
{
    const VMNodeLocInfo nodeLocInfo{.hostName = "h", .hostId = "host1", .socketId = 0, .numaId = 1};
    std::vector<BorrowIdStatus> statuses{
        {.borrowId = "b1",
         .presentNumaId = 2,
         .memMigrateStatus = MemMigrateStatus::READY_TO_MIGRATE,
         .nodeLocInfo = nodeLocInfo},
        {.borrowId = "b2",
         .presentNumaId = 3,
         .memMigrateStatus = MemMigrateStatus::READY_TO_MIGRATE,
         .nodeLocInfo = nodeLocInfo},
    };
    StatusManager::MigrateSuccessBorrowId(statuses);
    ASSERT_EQ(statuses.size(), 2);
    EXPECT_EQ(static_cast<int>(statuses[0].memMigrateStatus), static_cast<int>(MemMigrateStatus::MIGRATE_SUCCESS));
    EXPECT_EQ(static_cast<int>(statuses[1].memMigrateStatus), static_cast<int>(MemMigrateStatus::MIGRATE_SUCCESS));
}

TEST_F(TestStatusManager, CleanEmptyBorrowResFiltersEmptyIds)
{
    MemBorrowExecuteResult result{};
    result.borrowIds = {"a", "", "c"};
    result.presentNumaIds = {1, 2, 3};
    StatusManager::CleanEmptyBorrowRes(result);
    ASSERT_EQ(result.borrowIds.size(), 2);
    EXPECT_EQ(result.borrowIds[0], "a");
    EXPECT_EQ(result.borrowIds[1], "c");
    ASSERT_EQ(result.presentNumaIds.size(), 2);
    EXPECT_EQ(result.presentNumaIds[0], 1);
    EXPECT_EQ(result.presentNumaIds[1], 3);
}

TEST_F(TestStatusManager, GenerateBorrowIdStatusesFields)
{
    const VMNodeLocInfo nodeLocInfo{.hostName = "h", .hostId = "host1", .socketId = 1, .numaId = 2};
    MemBorrowExecuteResult result{};
    result.borrowIds = {"b1"};
    result.presentNumaIds = {7};
    const auto statuses = StatusManager::GenerateBorrowIdStatuses(nodeLocInfo, result);
    ASSERT_EQ(statuses.size(), 1);
    EXPECT_EQ(statuses[0].borrowId, "b1");
    EXPECT_EQ(statuses[0].presentNumaId, 7);
    EXPECT_EQ(static_cast<int>(statuses[0].memMigrateStatus), static_cast<int>(MemMigrateStatus::READY_TO_MIGRATE));
    EXPECT_EQ(statuses[0].nodeLocInfo.hostId, "host1");
    EXPECT_EQ(statuses[0].nodeLocInfo.socketId, 1);
    EXPECT_EQ(statuses[0].nodeLocInfo.numaId, 2);
}

TEST_F(TestStatusManager, ConvertToVmPresetParamBuildsEntries)
{
    VmConfiguration::GetInstance().SetDefaultWaterConf();
    const std::vector<pid_t> pids = {101, 202};
    const auto params = StatusManager::ConvertToVmPresetParam(pids);
    ASSERT_EQ(params.size(), 2);
    EXPECT_EQ(params[0].pid, 101);
    EXPECT_EQ(params[1].pid, 202);
    const auto expectedRatio =
        static_cast<uint16_t>(std::round(VmConfiguration::GetInstance().GetMaxMemBorrow() * 100));
    EXPECT_EQ(params[0].ratio, expectedRatio);
}

// ===================== PerformMemoryBorrow branches =====================

TEST_F(TestStatusManager, PerformMemoryBorrowNullFunction)
{
    VmConfiguration::GetInstance().SetDefaultWaterConf();
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).stubs().will(returnValue(static_cast<UBSRMRSMemBorrowFunc>(nullptr)));
    SrcMemoryBorrowParam param{};
    MemBorrowExecuteResult result{};
    EXPECT_EQ(StatusManager::PerformMemoryBorrow(param, {1024}, result), VM_ERROR_NULLPTR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).reset();
}

TEST_F(TestStatusManager, PerformMemoryBorrowBorrowFail)
{
    VmConfiguration::GetInstance().SetDefaultWaterConf();
    UBSRMRSMemBorrowFunc failFunc = [](const SrcMemoryBorrowParam&, const std::vector<uint64_t>&, const WaterMark&,
                                       MemBorrowExecuteResult&) {
        return static_cast<uint32_t>(VM_ERROR);
    };
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).stubs().will(returnValue(failFunc));
    SrcMemoryBorrowParam param{};
    MemBorrowExecuteResult result{};
    EXPECT_EQ(StatusManager::PerformMemoryBorrow(param, {1024}, result), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).reset();
}

TEST_F(TestStatusManager, PerformMemoryBorrowSizeMismatch)
{
    VmConfiguration::GetInstance().SetDefaultWaterConf();
    UBSRMRSMemBorrowFunc mismatchFunc = [](const SrcMemoryBorrowParam&, const std::vector<uint64_t>&, const WaterMark&,
                                           MemBorrowExecuteResult& result) {
        result.borrowIds = {"b1"};
        result.presentNumaIds = {};
        return static_cast<uint32_t>(VM_OK);
    };
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).stubs().will(returnValue(mismatchFunc));
    SrcMemoryBorrowParam param{};
    MemBorrowExecuteResult result{};
    EXPECT_EQ(StatusManager::PerformMemoryBorrow(param, {1024}, result), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).reset();
}

TEST_F(TestStatusManager, PerformMemoryBorrowSuccess)
{
    VmConfiguration::GetInstance().SetDefaultWaterConf();
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).stubs().will(invoke(MockUBSRMRSMemBorrow));
    SrcMemoryBorrowParam param{};
    MemBorrowExecuteResult result{};
    EXPECT_EQ(StatusManager::PerformMemoryBorrow(param, {1024}, result), VM_OK);
    ASSERT_EQ(result.borrowIds.size(), 1);
    EXPECT_EQ(result.borrowIds[0], "testBorrowId");
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).reset();
}

// ===================== WaitForTaskCompletion =====================

TEST_F(TestStatusManager, WaitForTaskCompletionReturnsAfterRemoval)
{
    const VMNodeLocInfo nodeLoc{.hostName = "h", .hostId = "wait-host", .socketId = 0, .numaId = 1};
    StatusManager::AddTaskFilterSet(nodeLoc);
    EXPECT_TRUE(StatusManager::StillInTask(nodeLoc.hostId, nodeLoc.socketId, nodeLoc.numaId));

    std::thread releaser([nodeLoc]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        StatusManager::RemoveTaskFilterSet(nodeLoc);
    });
    StatusManager::WaitForTaskCompletion(nodeLoc.hostId, nodeLoc.socketId, nodeLoc.numaId);
    releaser.join();

    EXPECT_FALSE(StatusManager::StillInTask(nodeLoc.hostId, nodeLoc.socketId, nodeLoc.numaId));
}

// ===================== BorrowQueueOperation / thread =====================

namespace {
// Wait for the completion promise with a bounded timeout to avoid CI hangs.
bool WaitForCompletion(const std::shared_ptr<BorrowCompletionState>& state, VmResult& out)
{
    if (state->future.wait_for(std::chrono::seconds(5)) != std::future_status::ready) {
        return false;
    }
    out = state->future.get();
    return true;
}

void StopBorrowQueueWorker(std::thread& worker)
{
    {
        std::lock_guard<std::mutex> lock(StatusManager::borrowMutex);
        VmConfiguration::exitFlag.store(true);
    }
    StatusManager::borrowCv.notify_all();
    if (worker.joinable()) {
        worker.join();
    }
    VmConfiguration::exitFlag.store(false);
}
} // namespace

TEST_F(TestStatusManager, BorrowQueueOperationExitsOnFlag)
{
    VmConfiguration::exitFlag.store(true);
    StatusManager::BorrowQueueOperation();
    VmConfiguration::exitFlag.store(false);
}

TEST_F(TestStatusManager, BorrowQueueOperationProcessesEmptyPids)
{
    VmConfiguration::exitFlag.store(false);
    auto state = std::make_shared<BorrowCompletionState>();
    state->future = state->promise.get_future().share();

    EscapeAction action;
    action.actionType = EscapeActionType::BORROW;
    action.curNodeLoc = VMNodeLocInfo{.hostName = "h", .hostId = "queue-host", .socketId = 0, .numaId = 1};
    {
        std::lock_guard<std::mutex> lock(StatusManager::borrowMutex);
        StatusManager::g_borrowQueue.push(BorrowTask{action, state});
    }

    MOCKER_CPP(&ResourceCollect::GetPidsOnNuma,
               std::vector<pid_t>(ResourceCollect::*)(const VMNodeLocInfo&, const std::string&))
        .stubs()
        .will(returnValue(std::vector<pid_t>{}));
    std::thread worker([]() { StatusManager::BorrowQueueOperation(); });

    VmResult borrowResult = VM_OK;
    const bool ready = WaitForCompletion(state, borrowResult);
    StopBorrowQueueWorker(worker);
    MOCKER_CPP(&ResourceCollect::GetPidsOnNuma,
               std::vector<pid_t>(ResourceCollect::*)(const VMNodeLocInfo&, const std::string&))
        .reset();

    ASSERT_TRUE(ready);
    EXPECT_EQ(borrowResult, VM_ERROR);
    EXPECT_FALSE(StatusManager::StillInTask("queue-host", 0, 1));
}

TEST_F(TestStatusManager, BorrowQueueOperationProcessesBorrowSuccess)
{
    VmConfiguration::exitFlag.store(false);
    StatusManager::firstMigFlag.store(true);
    ResourceCollect::globalBorrowMap_.clear();
    auto state = std::make_shared<BorrowCompletionState>();
    state->future = state->promise.get_future().share();

    EscapeAction action;
    action.actionType = EscapeActionType::BORROW;
    action.curNodeLoc = VMNodeLocInfo{.hostName = "h", .hostId = "queue-ok-host", .socketId = 0, .numaId = 1};
    action.borrowSizes = {1024};
    {
        std::lock_guard<std::mutex> lock(StatusManager::borrowMutex);
        StatusManager::g_borrowQueue.push(BorrowTask{action, state});
    }

    MOCKER_CPP(&ResourceCollect::GetPidsOnNuma,
               std::vector<pid_t>(ResourceCollect::*)(const VMNodeLocInfo&, const std::string&))
        .stubs()
        .will(returnValue(std::vector<pid_t>{1}));
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).stubs().will(invoke(MockUBSRMRSMemBorrow));
    MOCKER(MempoolingModule::UBSRMRSMemMigrate).stubs().will(invoke(MockUBSRMRSMemMigrate));
    MOCKER(UbseStoragePutData).stubs().will(returnValue(static_cast<uint32_t>(VM_OK)));

    std::thread worker([]() { StatusManager::BorrowQueueOperation(); });

    VmResult borrowResult = VM_ERROR;
    const bool ready = WaitForCompletion(state, borrowResult);
    StopBorrowQueueWorker(worker);
    MOCKER(UbseStoragePutData).reset();
    MOCKER(MempoolingModule::UBSRMRSMemMigrate).reset();
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).reset();
    MOCKER_CPP(&ResourceCollect::GetPidsOnNuma,
               std::vector<pid_t>(ResourceCollect::*)(const VMNodeLocInfo&, const std::string&))
        .reset();

    ASSERT_TRUE(ready);
    EXPECT_EQ(borrowResult, VM_OK);
    EXPECT_FALSE(StatusManager::StillInTask("queue-ok-host", 0, 1));

    ResourceCollect::globalBorrowMap_.clear();
    StatusManager::firstMigFlag.store(true);
}

TEST_F(TestStatusManager, StartAndStopBorrowQueueThread)
{
    VmConfiguration::exitFlag.store(false);
    StatusManager::StartBorrowQueueThread();
    EXPECT_TRUE(StatusManager::borrowThread.joinable());
    StatusManager::StopBorrowQueueThread();
    EXPECT_FALSE(StatusManager::borrowThread.joinable());
    VmConfiguration::exitFlag.store(false);
}

} // namespace ubse::ut::vm