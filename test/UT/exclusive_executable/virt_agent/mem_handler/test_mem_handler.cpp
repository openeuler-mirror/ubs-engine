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

#include "test_mem_handler.h"

#include <securec.h>
#include <ubse_error.h>
#include <ubse_event.h>
#include <ubse_timer.h>
#include <limits>
#include <mockcpp/mockcpp.hpp>
#include <stdexcept>
#include "alarm_handler.h"
#include "mem_handler.h"
#include "resource_collect.h"
#include "resource_query.h"
#include "vm_configuration.h"
#include "vm_error.h"
#include "vm_string_util.h"

using namespace vm;
using namespace ubse::event;
namespace ubse::ut::vm {
const uint64_t BORROW_SIZE = 1073741824;
const uint16_t REMOTE_NUMA_ID = 5;
void TestMemHandler::SetUp()
{
    Test::SetUp();
}

void TestMemHandler::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestMemHandler, InitAndTerminate)
{
    MOCKER(ubse::timer::UbseTimerHandlerRegister).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(MemHandler::GetInstance().Init(), VM_OK);
    EXPECT_NO_THROW(MemHandler::GetInstance().Terminate());
    MOCKER(ubse::timer::UbseTimerHandlerRegister).reset();
}

const int ERR_WATERMARK = 123;

TEST_F(TestMemHandler, NotifyVm)
{
    WatermarkWarningType warningType = WatermarkWarningType::LOW_WATERMARK;
    Notify notify;

    MOCKER(AlarmHandler::MemNotifyEventHandler).stubs().will(returnValue(VM_OK));
    VmResult result = MemHandler::NotifyVm(warningType, notify);
    EXPECT_EQ(result, VM_OK);
    MOCKER(AlarmHandler::MemNotifyEventHandler).reset();

    warningType = WatermarkWarningType::CLEAR_BORROW;
    MOCKER(AlarmHandler::MemNotifyEventHandler).stubs().will(returnValue(VM_ERROR));
    result = MemHandler::NotifyVm(warningType, notify);
    EXPECT_EQ(result, VM_ERROR);
}

TEST_F(TestMemHandler, ToString)
{
    std::string lowWaterMark = "LOW_WATERMARK";
    std::string highWaterMark = "HIGH_WATERMARK";
    std::string clearBorrow = "CLEAR_BORROW";
    std::string noWarn = "NO_WARN";
    std::string errStr;

    EXPECT_EQ(MemHandler::ToString(WatermarkWarningType::LOW_WATERMARK), lowWaterMark);
    EXPECT_EQ(MemHandler::ToString(WatermarkWarningType::HIGH_WATERMARK), highWaterMark);
    EXPECT_EQ(MemHandler::ToString(WatermarkWarningType::CLEAR_BORROW), clearBorrow);
    EXPECT_EQ(MemHandler::ToString(WatermarkWarningType::NO_WARN), noWarn);
    EXPECT_EQ(MemHandler::ToString((WatermarkWarningType)ERR_WATERMARK), errStr);
}

VmResult MockGetVmCollectData(HostVmDomainInfo& hostVmDomainInfo, HostNumaCpuInfo& hostNumaCpuInfo)
{
    NumaCpuInfo numaCpuInfo1 = {.socketId = 0, .nodeId = "Node0", .numaId = 0, .nrHugePage = 0};
    NumaCpuInfo numaCpuInfo2 = {.socketId = 0, .nodeId = "Node0", .numaId = 1, .nrHugePage = 1};
    hostNumaCpuInfo.numaCpuInfos.emplace_back(numaCpuInfo1);
    hostNumaCpuInfo.numaCpuInfos.emplace_back(numaCpuInfo2);
    return VM_OK;
}

TEST_F(TestMemHandler, IsVmExists)
{
    NumaCpuInfo numaCpuInfo{};
    HostVmDomainInfo hostVmDomainInfo{};
    EXPECT_FALSE(MemHandler::IsVmExists(numaCpuInfo, hostVmDomainInfo));

    numaCpuInfo.numaId = 1;
    numaCpuInfo.socketId = 0;
    VmDomainInfo vmDomainInfo;
    mempooling::VmDomainNumaInfo vmDomainNumaInfo{1, 0, 0, 0, 0};
    vmDomainInfo.numaMemInfo.emplace(1, vmDomainNumaInfo);
    hostVmDomainInfo.vmDomainInfos.push_back(vmDomainInfo);

    vmDomainInfo.numaMemInfo.clear();
    hostVmDomainInfo.vmDomainInfos.clear();
    vmDomainNumaInfo.numaId = 0;
    vmDomainInfo.numaMemInfo.emplace(0, vmDomainNumaInfo);
    hostVmDomainInfo.vmDomainInfos.push_back(vmDomainInfo);
    EXPECT_FALSE(MemHandler::IsVmExists(numaCpuInfo, hostVmDomainInfo));
}

TEST_F(TestMemHandler, WaterNotifyEvents)
{
    NumaCpuInfo numaCpuInfo{};
    constexpr uint64_t totalHugePage = 1000;
    constexpr uint64_t HighFreeHugePage = 80;
    constexpr uint64_t LowFreeHugePage = 400;
    constexpr uint64_t ErrorFreeHugePage = 2000;
    numaCpuInfo.nrHugePage = totalHugePage;
    numaCpuInfo.freeHugePage = ErrorFreeHugePage;
    size_t borrowInfoSize = 1;
    Notify notify{};
    MOCKER_CPP(&VmConfiguration::GetBorrowWatermark, std::string(VmConfiguration::*)())
        .stubs()
        .will(returnValue(std::string("92")));
    MOCKER_CPP(&VmConfiguration::GetLowWatermark, std::string(VmConfiguration::*)())
        .stubs()
        .will(returnValue(std::string("80")));
    auto ret = MemHandler::WaterNotifyEvent(numaCpuInfo, borrowInfoSize, notify);
    EXPECT_EQ(ret, WatermarkWarningType::NO_WARN);
    numaCpuInfo.freeHugePage = HighFreeHugePage;
    ret = MemHandler::WaterNotifyEvent(numaCpuInfo, borrowInfoSize, notify);
    EXPECT_EQ(ret, WatermarkWarningType::HIGH_WATERMARK);
    numaCpuInfo.freeHugePage = LowFreeHugePage;
    ret = MemHandler::WaterNotifyEvent(numaCpuInfo, borrowInfoSize, notify);
    EXPECT_EQ(ret, WatermarkWarningType::LOW_WATERMARK);
    borrowInfoSize = 0;
    ret = MemHandler::WaterNotifyEvent(numaCpuInfo, borrowInfoSize, notify);
    EXPECT_EQ(ret, WatermarkWarningType::NO_WARN);
}

TEST_F(TestMemHandler, NotifyReturnMemTest)
{
    NumaCpuInfo numaCpuInfo = {.socketId = 0, .nodeId = "Node0", .numaId = 0};
    MOCKER(MemHandler::NotifyVm).stubs().will(returnValue(VM_OK));
    MemHandler::NotifyReturnMem(numaCpuInfo);
}

TEST_F(TestMemHandler, TransNotifyTest)
{
    Notify notify = Notify{
        .percent = 1,
        .highWaterMark = 1,
        .lowWaterMark = 1,
        .nodeId = "Node0",
        .socketId = 0,
        .numaId = 0,
        .memTotal = 1,
        .memUsed = 1,
        .memFree = 0,
    };
    std::string json = notify.ToJson();

    Notify notify1;

    EXPECT_EQ(MemHandler::TransNotify(json, notify1), VM_OK);
}

TEST_F(TestMemHandler, MemNotifyEventHandlerTest)
{
    VmConfiguration::GetInstance().Initialize(1);
    MOCKER(&ResourceQuery::GetLocalHostVmCollectData).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(MemHandler::CheckNumaWaterLine(), VM_ERROR);
    MOCKER(&ResourceQuery::GetLocalHostVmCollectData).reset();

    MOCKER(&ResourceQuery::GetLocalHostVmCollectData).stubs().will(invoke(MockGetVmCollectData));
    MOCKER(&MemHandler::GetMemoryBorrowInfo).stubs().will(returnValue(VM_OK));
    MOCKER(MemHandler::IsVmExists).stubs().will(returnValue(true));
    MOCKER(MemHandler::NotifyReturnMem).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(MemHandler::CheckNumaWaterLine(), VM_OK);
    MOCKER(MemHandler::IsVmExists).reset();

    MOCKER(MemHandler::IsVmExists).stubs().will(returnValue(false));
    MOCKER(MemHandler::WaterNotifyEvent).stubs().will(returnValue(WatermarkWarningType::HIGH_WATERMARK));
    MOCKER(MemHandler::NotifyVm).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(MemHandler::CheckNumaWaterLine(), VM_OK);
}

UbseResult MockUbseGetNumaMemDebtInfoWithNode(std::vector<UbseNumaMemoryImportDebtInfo>& debtInfos)
{
    UbseNumaMemoryImportDebtInfo debtInfo{};
    return UBSE_OK;
}

TEST_F(TestMemHandler, GetMemoryBorrowInfoTest)
{
    std::unordered_map<unsigned int, unsigned int> borrowInfo;
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).stubs().will(returnValue(UBSE_ERR_AUTH_FAILED));
    EXPECT_EQ(MemHandler::GetMemoryBorrowInfo(borrowInfo), VM_ERROR);
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).reset();
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).stubs().will(invoke(MockUbseGetNumaMemDebtInfoWithNode));
    EXPECT_EQ(MemHandler::GetMemoryBorrowInfo(borrowInfo), VM_OK);
}

UbseResult MockUbseGetNumaMemDebtInfoWithData(std::vector<UbseNumaMemoryImportDebtInfo>& debtInfos)
{
    UbseNumaMemoryImportDebtInfo debtInfo{};
    debtInfo.name = "borrow1";
    debtInfo.remoteNumaId = 1;
    debtInfo.size = BORROW_SIZE;
    debtInfos.emplace_back(debtInfo);
    return UBSE_OK;
}

TEST_F(TestMemHandler, GetBorrowDebtInfos_ShouldReturnError_WhenQueryFailed)
{
    std::vector<UbseNumaMemoryImportDebtInfo> debtInfos;
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).stubs().will(returnValue(UBSE_ERR_AUTH_FAILED));
    EXPECT_EQ(MemHandler::GetBorrowDebtInfos(debtInfos), VM_ERROR);
    EXPECT_TRUE(debtInfos.empty());
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).reset();
}

TEST_F(TestMemHandler, GetBorrowDebtInfos_ShouldReturnDebtInfos_WhenQuerySuccess)
{
    std::vector<UbseNumaMemoryImportDebtInfo> debtInfos;
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).stubs().will(invoke(MockUbseGetNumaMemDebtInfoWithData));
    EXPECT_EQ(MemHandler::GetBorrowDebtInfos(debtInfos), VM_OK);
    ASSERT_EQ(debtInfos.size(), 1);
    EXPECT_EQ(debtInfos[0].name, "borrow1");
    EXPECT_EQ(debtInfos[0].remoteNumaId, 1);
    EXPECT_EQ(debtInfos[0].size, BORROW_SIZE);
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).reset();
}

static int g_parThenOkCallCount = 0;

VmResult MockQueryHostNumaLocal(HostVmDomainInfo& /* vmInfo */, HostNumaCpuInfo& numaInfo)
{
    NumaCpuInfo numa{};
    numa.nodeId = "Node0";
    numa.socketId = 0;
    numa.numaId = 0;
    numa.isLocal = true;
    numa.nrHugePage = 1000;
    numa.freeHugePage = 100;
    numaInfo.numaCpuInfos.push_back(numa);
    return VM_OK;
}

VmResult MockQueryHostNumaNonLocal(HostVmDomainInfo& /* vmInfo */, HostNumaCpuInfo& numaInfo)
{
    NumaCpuInfo numa{};
    numa.nodeId = "Node0";
    numa.socketId = 0;
    numa.numaId = 0;
    numa.isLocal = false;
    numa.nrHugePage = 1000;
    numa.freeHugePage = 100;
    numaInfo.numaCpuInfos.push_back(numa);
    return VM_OK;
}

VmResult MockQueryHostNumaHugePageZero(HostVmDomainInfo& /* vmInfo */, HostNumaCpuInfo& numaInfo)
{
    NumaCpuInfo numa{};
    numa.nodeId = "Node0";
    numa.socketId = 0;
    numa.numaId = 0;
    numa.isLocal = true;
    numa.nrHugePage = 0;
    numa.freeHugePage = 0;
    numaInfo.numaCpuInfos.push_back(numa);
    return VM_OK;
}

VmResult MockBorrowInfoEmpty(std::unordered_map<unsigned int, unsigned int>& /* borrowInfo */)
{
    return VM_OK;
}

VmResult MockBorrowInfoWithOneEntry(std::unordered_map<unsigned int, unsigned int>& borrowInfo)
{
    borrowInfo[0] = 1;
    return VM_OK;
}

UbseResult MockDebtWithUsrInfo(std::vector<UbseNumaMemoryImportDebtInfo>& debtInfos)
{
    UbseNumaMemoryImportDebtInfo debtInfo{};
    int16_t numaId = 3;
    (void)memcpy_s(debtInfo.usrInfo, sizeof(debtInfo.usrInfo), &numaId, sizeof(numaId));
    debtInfos.emplace_back(debtInfo);
    return UBSE_OK;
}

UbseResult MockDebtParSuccessThenOk(std::vector<UbseNumaMemoryImportDebtInfo>& /* debtInfos */)
{
    ++g_parThenOkCallCount;
    if (g_parThenOkCallCount == 1) {
        return UBSE_MEMCONTROLLER_ERROR_PAR_SUCCESS;
    }
    return UBSE_OK;
}

TEST_F(TestMemHandler, IsVmExists_MatchNumaAndSocket)
{
    NumaCpuInfo numaCpuInfo{};
    numaCpuInfo.numaId = 1;
    numaCpuInfo.socketId = 0;
    HostVmDomainInfo hostVmDomainInfo{};
    VmDomainInfo vmDomainInfo;
    mempooling::VmDomainNumaInfo vmDomainNumaInfo{1, 0, 0, 0, 0};
    vmDomainInfo.numaMemInfo.emplace(1, vmDomainNumaInfo);
    hostVmDomainInfo.vmDomainInfos.push_back(vmDomainInfo);
    EXPECT_TRUE(MemHandler::IsVmExists(numaCpuInfo, hostVmDomainInfo));
}

TEST_F(TestMemHandler, WaterNotifyEvent_ParseWaterMarkThrows)
{
    NumaCpuInfo numaCpuInfo{};
    numaCpuInfo.nrHugePage = 1000;
    numaCpuInfo.freeHugePage = 500;
    Notify notify{};
    MOCKER(VmStringUtil::SafeStoi16).stubs().will(throws(std::runtime_error("bad number")));
    EXPECT_EQ(MemHandler::WaterNotifyEvent(numaCpuInfo, 1, notify), WatermarkWarningType::NO_WARN);
    MOCKER(VmStringUtil::SafeStoi16).reset();
}

TEST_F(TestMemHandler, TransNotify_InvalidJson)
{
    Notify notify{};
    EXPECT_EQ(MemHandler::TransNotify("{invalid json", notify), VM_ERROR);
}

TEST_F(TestMemHandler, TransNotify_MissingField)
{
    Notify notify{};
    EXPECT_NE(MemHandler::TransNotify("{}", notify), VM_OK);
}

TEST_F(TestMemHandler, SizeMb2Byte_OverflowSaturates)
{
    const uint64_t huge = std::numeric_limits<uint64_t>::max();
    EXPECT_EQ(MemHandler::SizeMb2Byte(huge), huge / 2);
}

TEST_F(TestMemHandler, CheckNumaWaterLine_GetBorrowInfoFail)
{
    MOCKER(&ResourceQuery::GetLocalHostVmCollectData).stubs().will(invoke(MockQueryHostNumaLocal));
    MOCKER(MemHandler::GetMemoryBorrowInfo).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(MemHandler::CheckNumaWaterLine(), VM_ERROR);
    MOCKER(&ResourceQuery::GetLocalHostVmCollectData).reset();
    MOCKER(MemHandler::GetMemoryBorrowInfo).reset();
}

TEST_F(TestMemHandler, CheckNumaWaterLine_SkipNonLocalNuma)
{
    MOCKER(&ResourceQuery::GetLocalHostVmCollectData).stubs().will(invoke(MockQueryHostNumaNonLocal));
    MOCKER(MemHandler::GetMemoryBorrowInfo).stubs().will(invoke(MockBorrowInfoEmpty));
    EXPECT_EQ(MemHandler::CheckNumaWaterLine(), VM_OK);
    MOCKER(&ResourceQuery::GetLocalHostVmCollectData).reset();
    MOCKER(MemHandler::GetMemoryBorrowInfo).reset();
}

TEST_F(TestMemHandler, CheckNumaWaterLine_NoVmWithBorrowNotifyReturn)
{
    MOCKER(&ResourceQuery::GetLocalHostVmCollectData).stubs().will(invoke(MockQueryHostNumaLocal));
    MOCKER(MemHandler::GetMemoryBorrowInfo).stubs().will(invoke(MockBorrowInfoWithOneEntry));
    MOCKER(MemHandler::IsVmExists).stubs().will(returnValue(false));
    MOCKER(MemHandler::NotifyReturnMem).expects(once());
    EXPECT_EQ(MemHandler::CheckNumaWaterLine(), VM_OK);
    MOCKER(&ResourceQuery::GetLocalHostVmCollectData).reset();
    MOCKER(MemHandler::GetMemoryBorrowInfo).reset();
    MOCKER(MemHandler::IsVmExists).reset();
    MOCKER(MemHandler::NotifyReturnMem).reset();
}

TEST_F(TestMemHandler, CheckNumaWaterLine_HugePageZeroSkip)
{
    MOCKER(&ResourceQuery::GetLocalHostVmCollectData).stubs().will(invoke(MockQueryHostNumaHugePageZero));
    MOCKER(MemHandler::GetMemoryBorrowInfo).stubs().will(invoke(MockBorrowInfoEmpty));
    MOCKER(MemHandler::IsVmExists).stubs().will(returnValue(true));
    EXPECT_EQ(MemHandler::CheckNumaWaterLine(), VM_OK);
    MOCKER(&ResourceQuery::GetLocalHostVmCollectData).reset();
    MOCKER(MemHandler::GetMemoryBorrowInfo).reset();
    MOCKER(MemHandler::IsVmExists).reset();
}

TEST_F(TestMemHandler, CheckNumaWaterLine_NoWarnContinue)
{
    MOCKER(&ResourceQuery::GetLocalHostVmCollectData).stubs().will(invoke(MockQueryHostNumaLocal));
    MOCKER(MemHandler::GetMemoryBorrowInfo).stubs().will(invoke(MockBorrowInfoEmpty));
    MOCKER(MemHandler::IsVmExists).stubs().will(returnValue(true));
    MOCKER(MemHandler::WaterNotifyEvent).stubs().will(returnValue(WatermarkWarningType::NO_WARN));
    MOCKER(MemHandler::NotifyVm).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(MemHandler::CheckNumaWaterLine(), VM_OK);
    MOCKER(&ResourceQuery::GetLocalHostVmCollectData).reset();
    MOCKER(MemHandler::GetMemoryBorrowInfo).reset();
    MOCKER(MemHandler::IsVmExists).reset();
    MOCKER(MemHandler::WaterNotifyEvent).reset();
    MOCKER(MemHandler::NotifyVm).reset();
}

TEST_F(TestMemHandler, GetMemoryBorrowInfo_WithDebtData)
{
    std::unordered_map<unsigned int, unsigned int> borrowInfo;
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).stubs().will(invoke(MockDebtWithUsrInfo));
    MOCKER(ResourceCollect::SyncGlobalBorrowMap).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(MemHandler::GetMemoryBorrowInfo(borrowInfo), VM_OK);
    EXPECT_EQ(borrowInfo[3], 1U);
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).reset();
    MOCKER(ResourceCollect::SyncGlobalBorrowMap).reset();
}

TEST_F(TestMemHandler, GetMemoryBorrowInfo_MemcpyFail)
{
    std::unordered_map<unsigned int, unsigned int> borrowInfo;
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).stubs().will(invoke(MockDebtWithUsrInfo));
    MOCKER(ResourceCollect::SyncGlobalBorrowMap).stubs().will(returnValue(VM_OK));
    MOCKER(memcpy_s).stubs().will(returnValue(1));
    EXPECT_EQ(MemHandler::GetMemoryBorrowInfo(borrowInfo), VM_ERROR);
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).reset();
    MOCKER(ResourceCollect::SyncGlobalBorrowMap).reset();
    MOCKER(memcpy_s).reset();
}

TEST_F(TestMemHandler, GetBorrowDebtInfos_ParSuccessRetryThenOk)
{
    g_parThenOkCallCount = 0;
    std::vector<UbseNumaMemoryImportDebtInfo> debtInfos;
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).stubs().will(invoke(MockDebtParSuccessThenOk));
    EXPECT_EQ(MemHandler::GetBorrowDebtInfos(debtInfos), VM_OK);
    EXPECT_EQ(g_parThenOkCallCount, 2);
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).reset();
}

VmResult MockQueryHostNumaLowWatermark(HostVmDomainInfo& /* vmInfo */, HostNumaCpuInfo& numaInfo)
{
    NumaCpuInfo numa{};
    numa.nodeId = "Node0";
    numa.socketId = 0;
    numa.numaId = 0;
    numa.isLocal = true;
    numa.nrHugePage = 1000;
    numa.freeHugePage = 500;
    numaInfo.numaCpuInfos.push_back(numa);
    return VM_OK;
}

static std::string g_capturedEventId;

VmResult MockMemNotifyEventHandlerCapture(std::string& eventId, std::string& /* eventMessage */)
{
    g_capturedEventId = eventId;
    return VM_OK;
}

TEST_F(TestMemHandler, CheckNumaWaterLine_NoVmWithoutBorrowShouldNotNotify)
{
    MOCKER(&ResourceQuery::GetLocalHostVmCollectData).stubs().will(invoke(MockQueryHostNumaLocal));
    MOCKER(MemHandler::GetMemoryBorrowInfo).stubs().will(invoke(MockBorrowInfoEmpty));
    MOCKER(MemHandler::IsVmExists).stubs().will(returnValue(false));
    MOCKER(MemHandler::NotifyReturnMem).expects(never());
    EXPECT_EQ(MemHandler::CheckNumaWaterLine(), VM_OK);
    MOCKER(&ResourceQuery::GetLocalHostVmCollectData).reset();
    MOCKER(MemHandler::GetMemoryBorrowInfo).reset();
    MOCKER(MemHandler::IsVmExists).reset();
    MOCKER(MemHandler::NotifyReturnMem).reset();
}

TEST_F(TestMemHandler, CheckNumaWaterLine_LowWatermarkShouldNotifyVm)
{
    MOCKER(&ResourceQuery::GetLocalHostVmCollectData).stubs().will(invoke(MockQueryHostNumaLowWatermark));
    MOCKER(MemHandler::GetMemoryBorrowInfo).stubs().will(invoke(MockBorrowInfoWithOneEntry));
    MOCKER(MemHandler::IsVmExists).stubs().will(returnValue(true));
    MOCKER_CPP(&VmConfiguration::GetBorrowWatermark, std::string(VmConfiguration::*)())
        .stubs()
        .will(returnValue(std::string("92")));
    MOCKER_CPP(&VmConfiguration::GetLowWatermark, std::string(VmConfiguration::*)())
        .stubs()
        .will(returnValue(std::string("80")));
    MOCKER(AlarmHandler::MemNotifyEventHandler).expects(once()).will(returnValue(VM_OK));
    EXPECT_EQ(MemHandler::CheckNumaWaterLine(), VM_OK);
    MOCKER(&ResourceQuery::GetLocalHostVmCollectData).reset();
    MOCKER(MemHandler::GetMemoryBorrowInfo).reset();
    MOCKER(MemHandler::IsVmExists).reset();
    MOCKER_CPP(&VmConfiguration::GetBorrowWatermark, std::string(VmConfiguration::*)()).reset();
    MOCKER_CPP(&VmConfiguration::GetLowWatermark, std::string(VmConfiguration::*)()).reset();
    MOCKER(AlarmHandler::MemNotifyEventHandler).reset();
}

TEST_F(TestMemHandler, GetMemoryBorrowInfo_SyncGlobalBorrowMapFail)
{
    std::unordered_map<unsigned int, unsigned int> borrowInfo;
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).stubs().will(invoke(MockUbseGetNumaMemDebtInfoWithNode));
    MOCKER(ResourceCollect::SyncGlobalBorrowMap).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(MemHandler::GetMemoryBorrowInfo(borrowInfo), VM_ERROR);
    EXPECT_TRUE(borrowInfo.empty());
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).reset();
    MOCKER(ResourceCollect::SyncGlobalBorrowMap).reset();
}

TEST_F(TestMemHandler, NotifyVm_HighWatermarkUsesBorrowEvent)
{
    Notify notify{};
    g_capturedEventId.clear();
    MOCKER(AlarmHandler::MemNotifyEventHandler).stubs().will(invoke(MockMemNotifyEventHandlerCapture));
    EXPECT_EQ(MemHandler::NotifyVm(WatermarkWarningType::HIGH_WATERMARK, notify), VM_OK);
    EXPECT_EQ(g_capturedEventId, UBSE_MEM_BORROW_EVENT_ID);
    MOCKER(AlarmHandler::MemNotifyEventHandler).reset();
}

TEST_F(TestMemHandler, Init_TimerRegisterFail)
{
    MOCKER(ubse::timer::UbseTimerHandlerRegister).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(MemHandler::GetInstance().Init(), VM_ERROR);
    MOCKER(ubse::timer::UbseTimerHandlerRegister).reset();
}
} // namespace ubse::ut::vm
