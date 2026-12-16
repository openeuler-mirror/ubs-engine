/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2024-2024. All rights reserved.
 */

#include "test_resource_collect.h"

#include <limits>

#include <ubse_storage.h>
#include <mockcpp/mockcpp.hpp>

#include <ubse_mem_controller.h>

#include "global_borrow_map_message.h"
#include "migrate_state_storage.h"
#include "resource_collect.h"
#include "resource_query.h"
#include "vm_configuration.h"
#include "vm_info.h"

using namespace vm;
using namespace ubse::storage;
namespace ubse::vm::ut {
void TestResourceCollect::SetUp()
{
    Test::SetUp();
}

void TestResourceCollect::TearDown()
{
    GlobalMockObject::verify();
    Test::TearDown();
}

TEST_F(TestResourceCollect, VmResourceCollectInfoHandleEmpty)
{
    std::vector<HostVmDomainInfo> vmDomainInfoCollectList{};
    std::vector<HostNumaCpuInfo> numaInfoCollectList{};
    auto& resource = ResourceCollect::GetInstance();
    EXPECT_EQ(resource.VmResourceCollectInfoHandle(vmDomainInfoCollectList, numaInfoCollectList),
              VM_MASTER_EMPTY_VECTOR_ERROR);
}

TEST_F(TestResourceCollect, VmResourceCollectInfoHandle)
{
    std::vector<HostVmDomainInfo> vmDomainInfoCollectList{};
    std::vector<HostNumaCpuInfo> numaInfoCollectList{};
    HostVmDomainInfo hostVmDomainInfo{};
    HostNumaCpuInfo hostNumaCpuInfo{};
    hostVmDomainInfo.vmDomainInfos.push_back(::vm::VmDomainInfo{});
    hostNumaCpuInfo.numaCpuInfos.push_back(NumaCpuInfo{});
    hostNumaCpuInfo.numaCpuInfos.push_back(NumaCpuInfo{});
    vmDomainInfoCollectList.push_back(hostVmDomainInfo);
    numaInfoCollectList.push_back(hostNumaCpuInfo);
    auto& resource = ResourceCollect::GetInstance();
    EXPECT_EQ(resource.VmResourceCollectInfoHandle(vmDomainInfoCollectList, numaInfoCollectList), VM_OK);
}

TEST_F(TestResourceCollect, InitGlobalBorrowMap_Failed)
{
    MOCKER(UbseStorageQueryData).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(ResourceCollect::InitGlobalBorrowMap(), VM_ERROR);
    MOCKER(UbseStorageQueryData).reset();
}

uint32_t MockUbseStorageQueryData(const std::string& keyPrefix, const std::string& key, void* ctx,
                                  UbseStorageDealDataFunc func)
{
    BorrowIdStatus borrowIdStatus{.borrowId = "123", .presentNumaId = 0};
    std::unordered_map<std::string, BorrowIdStatus> globalBorrowMap{};
    globalBorrowMap.emplace("123", borrowIdStatus);
    uint64_t index = 1;
    GlobalBorrowMapMessage message{globalBorrowMap, index};
    auto ret = message.Serialize();
    if (ret != VM_OK) {
        return VM_ERROR;
    }
    UbseByteBuffer buff{message.SerializedData(), message.SerializedDataSize()};

    ResourceCollect::QueryHandler(keyPrefix, key, buff, ctx);
    return VM_OK;
}
TEST_F(TestResourceCollect, InitGlobalBorrowMap_Success)
{
    MOCKER(UbseStorageQueryData).stubs().will(invoke(MockUbseStorageQueryData));
    EXPECT_EQ(ResourceCollect::InitGlobalBorrowMap(), VM_OK);
    MOCKER(UbseStorageQueryData).reset();
}

TEST_F(TestResourceCollect, GetVMInfo)
{
    GTEST_SKIP();
    VMNodeLocInfo vmNodeLocInfo{.hostName = "adc"};
    std::unordered_map<std::string, VMBasicInfo> result;
    auto& resource = ResourceCollect::GetInstance();
    resource.ClearGlobalNumaInfo();
    result = resource.GetVMInfo(vmNodeLocInfo);
    EXPECT_TRUE(result.empty());
}

TEST_F(TestResourceCollect, UpdateGlobalNumaInfoMapAndGlobalNumaVMInfoMap)
{
    HostVmDomainInfo hostVmDomainInfo{};
    HostNumaCpuInfo hostNumaCpuInfo{};
    MOCKER(ResourceQuery::GetLocalHostVmCollectData).stubs().will(returnValue(VM_ERROR)).then(returnValue(VM_OK));
    EXPECT_EQ(
        ResourceCollect::GetInstance().UpdateGlobalNumaInfoMapAndGlobalNumaVMInfoMap(hostVmDomainInfo, hostNumaCpuInfo),
        VM_ERROR);
    EXPECT_EQ(
        ResourceCollect::GetInstance().UpdateGlobalNumaInfoMapAndGlobalNumaVMInfoMap(hostVmDomainInfo, hostNumaCpuInfo),
        VM_OK);
}

TEST_F(TestResourceCollect, ResourceCollectInitFail)
{
    MOCKER(&ResourceCollect::UpdateGlobalNumaInfoMapAndGlobalNumaVMInfoMap).stubs().will(returnValue(VM_ERROR));
    auto ret = ResourceCollect::Init();
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestResourceCollect, ResourceCollectUpdateVMStatus)
{
    NumaMemInfoMap numaMemInfoMap{};
    std::string uuid{"id"};
    pid_t pid = 123;
    VmMigrateStatus vmMigrateStatus{MIGRATEABLE};
    MOCKER(&VmConfiguration::GetNodeId).stubs().will(returnValue(std::string("1")));
    MOCKER(MigrateStateStorage::SaveMigrateState).stubs().will(returnValue(VM_ERROR));
    MOCKER(MigrateStateStorage::DelMigrateState).stubs().will(returnValue(VM_ERROR));
    auto ret = ResourceCollect::GetInstance().UpdateVMStatus(numaMemInfoMap, uuid, pid, vmMigrateStatus);
    EXPECT_EQ(ret, VM_ERROR);
    vmMigrateStatus = MIGRATING;
    ret = ResourceCollect::GetInstance().UpdateVMStatus(numaMemInfoMap, uuid, pid, vmMigrateStatus);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestResourceCollect, TestSyncGlobalBorrowMap_MemcpyFailed)
{
    std::vector<UbseNumaMemoryImportDebtInfo> debtInfos{};
    debtInfos.push_back({"borrowName1", "1", {}, 1024, {}});
    MOCKER(memcpy_s).stubs().will(returnValue(1));
    auto ret = ResourceCollect::SyncGlobalBorrowMap(debtInfos);
    EXPECT_EQ(ret, VM_ERROR_NOMEM);
    MOCKER(memcpy_s).reset();
}

TEST_F(TestResourceCollect, TestSyncGlobalBorrowMap_InvalidParam)
{
    std::vector<UbseNumaMemoryImportDebtInfo> debtInfos;
    debtInfos.push_back({"borrowName1", "1", {}, 1024, {}});
    auto ret = ResourceCollect::SyncGlobalBorrowMap(debtInfos);
    EXPECT_EQ(ret, VM_INVALID_PARAM_ERROR);
}

TEST_F(TestResourceCollect, TestSyncGlobalBorrowMap_Success)
{
    std::vector<UbseNumaMemoryImportDebtInfo> debtInfos;
    debtInfos.push_back({"borrowName2", "1", {1}, 1024, {}});
    debtInfos.push_back({"borrowName3-rep", "1", {1}, 1024, {}});
    auto ret = ResourceCollect::SyncGlobalBorrowMap(debtInfos);
    EXPECT_EQ(ret, VM_OK);
}
uint32_t MockGetNodeNumaInfoForFillGlobal(const std::string& nodeId, std::vector<UbseNodeNumaInfo>& numaNodeInfoList)
{
    UbseNodeNumaInfo info{};
    info.numaId = 0;
    info.memLent = 2048;
    numaNodeInfoList.push_back(info);
    return VM_OK;
}

TEST_F(TestResourceCollect, FillGlobalWithNumaMemInfo_BasicCall)
{
    AlarmNumaInfo alarmNumaInfo{};
    alarmNumaInfo.numaLoc.hostId = "host1";
    alarmNumaInfo.numaLoc.numaId = 0;

    std::vector<UbsVirtNumaMemoryDebtInfo> debtInfos;
    UbsVirtNumaMemoryDebtInfo debtInfo{};
    debtInfo.numaId = 0;
    debtInfo.size = 1024;
    debtInfos.push_back(debtInfo);

    MOCKER(UbseGetNodeNumaInfoByNodeId).stubs().will(invoke(MockGetNodeNumaInfoForFillGlobal));
    ResourceCollect::GetInstance().FillGlobalWithNumaMemInfo(alarmNumaInfo, debtInfos);

    auto result = ResourceCollect::GetInstance().GetGlobalSampleNumaInfo();
    EXPECT_FALSE(result.empty());

    MOCKER(UbseGetNodeNumaInfoByNodeId).reset();
}

// ===================== VmResourceCollectInfoHandle size mismatch =====================

TEST_F(TestResourceCollect, VmResourceCollectInfoHandleSizeMismatch)
{
    std::vector<HostVmDomainInfo> vmDomainInfoCollectList(1);
    std::vector<HostNumaCpuInfo> numaInfoCollectList(2);
    EXPECT_EQ(ResourceCollect::GetInstance().VmResourceCollectInfoHandle(vmDomainInfoCollectList, numaInfoCollectList),
              VM_ERROR);
}

TEST_F(TestResourceCollect, ResourceCollectInitSuccess)
{
    MOCKER(&ResourceCollect::UpdateGlobalNumaInfoMapAndGlobalNumaVMInfoMap).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(ResourceCollect::Init(), VM_OK);
    MOCKER(&ResourceCollect::UpdateGlobalNumaInfoMapAndGlobalNumaVMInfoMap).reset();
}

// ===================== GetVMInfo / global sample accessors =====================

TEST_F(TestResourceCollect, GetVMInfoUnknownNodeReturnsEmpty)
{
    VMNodeLocInfo nodeLoc{};
    nodeLoc.hostId = "no-such-host";
    nodeLoc.numaId = 9;
    const auto result = ResourceCollect::GetInstance().GetVMInfo(nodeLoc);
    EXPECT_TRUE(result.empty());
}

TEST_F(TestResourceCollect, GetGlobalSampleAccessors)
{
    auto& resource = ResourceCollect::GetInstance();
    resource.ClearGlobalVMInfo();
    resource.ClearGlobalNumaInfo();
    EXPECT_TRUE(resource.GetGlobalSampleVMInfo().empty());
    EXPECT_TRUE(resource.GetGlobalSampleNumaInfo().empty());
}

// ===================== QueryHandler / global borrow map =====================

TEST_F(TestResourceCollect, QueryHandlerNullCtxKeepsMapUntouched)
{
    BorrowIdStatus status{.borrowId = "keep", .presentNumaId = 1};
    ResourceCollect::globalBorrowMap_.clear();
    ResourceCollect::globalBorrowMap_["keep"] = status;
    UbseByteBuffer buff{};
    ResourceCollect::QueryHandler("prefix", "key", buff, nullptr);
    EXPECT_EQ(ResourceCollect::globalBorrowMap_.count("keep"), 1);
    ResourceCollect::globalBorrowMap_.clear();
}

TEST_F(TestResourceCollect, QueryHandlerEmptyDataKeepsMessageEmpty)
{
    GlobalBorrowMapMessage message{};
    UbseByteBuffer buff{};
    buff.data = nullptr;
    buff.len = 0;
    ResourceCollect::QueryHandler("prefix", "key", buff, &message);
    EXPECT_TRUE(message.GetGlobalBorrowMap().empty());
    EXPECT_EQ(message.GetIndex(), 0);
}

TEST_F(TestResourceCollect, DeInitGlobalBorrowMapClears)
{
    ResourceCollect::globalBorrowMap_.clear();
    ResourceCollect::globalBorrowMap_["id"] = BorrowIdStatus{.borrowId = "id"};
    ResourceCollect::DeInitGlobalBorrowMap();
    EXPECT_TRUE(ResourceCollect::globalBorrowMap_.empty());
}

TEST_F(TestResourceCollect, UpdateGlobalBorrowMapWritesAndPersists)
{
    ResourceCollect::globalBorrowMap_.clear();
    MOCKER(UbseStoragePutData).stubs().will(returnValue(static_cast<uint32_t>(VM_OK)));
    std::vector<BorrowIdStatus> statuses{
        BorrowIdStatus{.borrowId = "b1", .presentNumaId = 2, .memMigrateStatus = MemMigrateStatus::READY_TO_MIGRATE}};
    ResourceCollect::UpdateGlobalBorrowMap(statuses);
    EXPECT_EQ(ResourceCollect::globalBorrowMap_.count("b1"), 1);
    EXPECT_EQ(ResourceCollect::globalBorrowMap_["b1"].presentNumaId, 2);
    MOCKER(UbseStoragePutData).reset();
    ResourceCollect::globalBorrowMap_.clear();
}

TEST_F(TestResourceCollect, DeleteGlobalBorrowMapRemovesIds)
{
    ResourceCollect::globalBorrowMap_.clear();
    ResourceCollect::globalBorrowMap_["a"] = BorrowIdStatus{.borrowId = "a"};
    ResourceCollect::globalBorrowMap_["b"] = BorrowIdStatus{.borrowId = "b"};
    MOCKER(UbseStoragePutData).stubs().will(returnValue(static_cast<uint32_t>(VM_OK)));
    ResourceCollect::DeleteGlobalBorrowMap({"a"});
    EXPECT_EQ(ResourceCollect::globalBorrowMap_.count("a"), 0);
    EXPECT_EQ(ResourceCollect::globalBorrowMap_.count("b"), 1);
    MOCKER(UbseStoragePutData).reset();
    ResourceCollect::globalBorrowMap_.clear();
}

TEST_F(TestResourceCollect, GetGlobalBorrowMapReturnsCopy)
{
    ResourceCollect::globalBorrowMap_.clear();
    ResourceCollect::globalBorrowMap_["x"] = BorrowIdStatus{.borrowId = "x", .presentNumaId = 5};
    const auto map = ResourceCollect::GetInstance().GetGlobalBorrowMap();
    EXPECT_EQ(map.count("x"), 1);
    EXPECT_EQ(map.at("x").presentNumaId, 5);
    ResourceCollect::globalBorrowMap_.clear();
}

// ===================== LoadVmMigrateData =====================

TEST_F(TestResourceCollect, LoadVmMigrateDataFail)
{
    MOCKER(MigrateStateStorage::GetMigrateStates).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(ResourceCollect::GetInstance().LoadVmMigrateData(), VM_ERROR);
    MOCKER(MigrateStateStorage::GetMigrateStates).reset();
}

TEST_F(TestResourceCollect, LoadVmMigrateDataSuccess)
{
    MOCKER(MigrateStateStorage::GetMigrateStates).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(ResourceCollect::GetInstance().LoadVmMigrateData(), VM_OK);
    MOCKER(MigrateStateStorage::GetMigrateStates).reset();
}

// ===================== GetPidsOnNuma filtering =====================

TEST_F(TestResourceCollect, GetPidsOnNumaUnknownNodeReturnsEmpty)
{
    VMNodeLocInfo nodeLoc{};
    nodeLoc.hostId = "unknown-pid-host";
    nodeLoc.numaId = 7;
    EXPECT_TRUE(ResourceCollect::GetInstance().GetPidsOnNuma(nodeLoc, "withOutMigrating").empty());
}

TEST_F(TestResourceCollect, GetPidsOnNumaFiltersByFlag)
{
    auto& resource = ResourceCollect::GetInstance();
    VMNodeLocInfo nodeLoc{};
    nodeLoc.hostId = "pid-host";
    nodeLoc.socketId = 0;
    nodeLoc.numaId = 1;

    VMBasicInfo migrating{};
    migrating.uuid = "vm-migrating";
    migrating.pid = 11;
    migrating.vmMigrateStatus = MIGRATING;
    VMBasicInfo stable{};
    stable.uuid = "vm-stable";
    stable.pid = 22;
    stable.vmMigrateStatus = MIGRATEABLE;
    resource.globalNumaVMInfoMap[nodeLoc] = {{"vm-migrating", migrating}, {"vm-stable", stable}};

    const auto migratingOnly = resource.GetPidsOnNuma(nodeLoc, "migratingOnly");
    ASSERT_EQ(migratingOnly.size(), 1);
    EXPECT_EQ(migratingOnly[0], 11);

    const auto withoutMigrating = resource.GetPidsOnNuma(nodeLoc, "withOutMigrating");
    ASSERT_EQ(withoutMigrating.size(), 1);
    EXPECT_EQ(withoutMigrating[0], 22);

    const auto all = resource.GetPidsOnNuma(nodeLoc, "all");
    EXPECT_EQ(all.size(), 2);

    resource.globalNumaVMInfoMap.erase(nodeLoc);
}

// ===================== InheritNumaInfo / Keep* =====================

TEST_F(TestResourceCollect, InheritNumaInfoCopiesKeptValues)
{
    auto& resource = ResourceCollect::GetInstance();
    VMNodeLocInfo nodeLoc{};
    nodeLoc.hostId = "inherit-host";
    nodeLoc.numaId = 1;
    resource.NumaToKeep[nodeLoc] = NumaInfoToKeep{NumaMigrateStatus::MIGRATEOUT, 12345};

    GlobalNumaInfo info{};
    resource.InheritNumaInfo(info, nodeLoc);
    EXPECT_EQ(info.numaMigrateStatus, NumaMigrateStatus::MIGRATEOUT);
    EXPECT_EQ(info.numaMigrateLastTime, 12345);

    resource.NumaToKeep.erase(nodeLoc);
}

TEST_F(TestResourceCollect, KeepVmBasicInfoAndKeepNumaInfo)
{
    auto& resource = ResourceCollect::GetInstance();
    resource.globalNumaVMInfoMap.clear();
    resource.globalNumaInfoMap.clear();
    resource.VMInfoToKeep.clear();
    resource.NumaToKeep.clear();

    VMNodeLocInfo nodeLoc{};
    nodeLoc.hostId = "keep-host";
    nodeLoc.numaId = 1;
    VMBasicInfo vm{};
    vm.uuid = "keep-uuid";
    vm.vmMigrateStatus = MIGRATING;
    vm.vmMigrateCount = 3;
    vm.vmMigrateInTime = 999;
    resource.globalNumaVMInfoMap[nodeLoc]["keep-uuid"] = vm;

    GlobalNumaInfo numa{};
    numa.numaMigrateStatus = NumaMigrateStatus::MIGRATEIN;
    numa.numaMigrateLastTime = 777;
    resource.globalNumaInfoMap[nodeLoc] = numa;

    resource.KeepVMBasicInfo();
    ASSERT_EQ(resource.VMInfoToKeep.count("keep-uuid"), 1);
    EXPECT_EQ(resource.VMInfoToKeep["keep-uuid"].vmMigrateCount, 3);
    EXPECT_EQ(resource.VMInfoToKeep["keep-uuid"].vmMigrateStatus, MIGRATING);
    EXPECT_EQ(resource.VMInfoToKeep["keep-uuid"].vmMigrateInTime, 999);

    resource.KeepNumaInfo();
    ASSERT_EQ(resource.NumaToKeep.count(nodeLoc), 1);
    EXPECT_EQ(resource.NumaToKeep[nodeLoc].numaMigrateStatus, NumaMigrateStatus::MIGRATEIN);
    EXPECT_EQ(resource.NumaToKeep[nodeLoc].numaMigrateLastTime, 777);

    resource.globalNumaVMInfoMap.clear();
    resource.globalNumaInfoMap.clear();
    resource.VMInfoToKeep.clear();
    resource.NumaToKeep.clear();
}

TEST_F(TestResourceCollect, KeepVMBasicInfoEmptyMapReturnsEarly)
{
    auto& resource = ResourceCollect::GetInstance();
    resource.globalNumaVMInfoMap.clear();
    resource.VMInfoToKeep.clear();
    resource.KeepVMBasicInfo();
    EXPECT_TRUE(resource.VMInfoToKeep.empty());
}

// ===================== AddNumaInfo computation =====================

TEST_F(TestResourceCollect, AddNumaInfoComputesHugePageMemory)
{
    auto& resource = ResourceCollect::GetInstance();
    resource.globalNumaInfoMap.clear();
    resource.NumaToKeep.clear();

    HostNumaCpuInfo hostNuma{};
    hostNuma.nodeId = "numa-host";
    NumaCpuInfo cpu{};
    cpu.socketId = 1;
    cpu.numaId = 2;
    cpu.hostName = "numa-hostname";
    cpu.numaCpuCounts = 8;
    cpu.numaVmCpuAllocated = 4;
    cpu.numaVmMemAllocated = 2;
    cpu.nrHugePage = 4;
    cpu.freeHugePage = 1;
    cpu.status = "normal";
    hostNuma.numaCpuInfos.push_back(cpu);

    resource.AddNumaInfo(hostNuma);

    VMNodeLocInfo nodeLoc{};
    nodeLoc.hostId = "numa-host";
    nodeLoc.hostName = "numa-hostname";
    nodeLoc.socketId = 1;
    nodeLoc.numaId = 2;
    auto sample = resource.GetGlobalSampleNumaInfo();
    ASSERT_EQ(sample.count(nodeLoc), 1);
    const auto& info = sample[nodeLoc];
    EXPECT_EQ(info.numaMemTotal, (4ULL << 20) * 2);
    EXPECT_EQ(info.numaMemUsed, (3ULL << 20) * 2);
    EXPECT_EQ(info.numaVMMemAllocated, 2ULL * 1024);
    EXPECT_EQ(static_cast<int>(info.numaStatus), static_cast<int>(NumaStatus::NORMAL));
    EXPECT_EQ(info.numaCpuUsedCounts, 4);

    resource.globalNumaInfoMap.clear();
}

// ===================== VMDomainInfoToVmBasicInfo =====================

TEST_F(TestResourceCollect, VMDomainInfoToVmBasicInfoNormal)
{
    auto& resource = ResourceCollect::GetInstance();
    resource.VMInfoToKeep.clear();
    VmDomainInfo vmDomain{};
    vmDomain.uuid = "uuid-normal";
    vmDomain.maxMem = 2;
    vmDomain.remoteUsedMem = 3;
    VMBasicInfo info{};
    resource.VMDomainInfoToVmBasicInfo(info, vmDomain);
    EXPECT_EQ(info.uuid, "uuid-normal");
    EXPECT_EQ(info.maxMem, 2ULL * 1024);
    EXPECT_EQ(info.remoteUsedMem, 3ULL * 1024);
}

TEST_F(TestResourceCollect, VMDomainInfoToVmBasicInfoOverflowSaturates)
{
    auto& resource = ResourceCollect::GetInstance();
    resource.VMInfoToKeep.clear();
    VmDomainInfo vmDomain{};
    vmDomain.uuid = "uuid-overflow";
    vmDomain.maxMem = std::numeric_limits<uint64_t>::max();
    vmDomain.remoteUsedMem = std::numeric_limits<uint64_t>::max();
    VMBasicInfo info{};
    resource.VMDomainInfoToVmBasicInfo(info, vmDomain);
    EXPECT_EQ(info.maxMem, std::numeric_limits<uint64_t>::max());
    EXPECT_EQ(info.remoteUsedMem, std::numeric_limits<uint64_t>::max());
}

// ===================== AddVmDomainInfoCollectToVmMap =====================

TEST_F(TestResourceCollect, AddVmDomainInfoCollectToVmMapPopulates)
{
    auto& resource = ResourceCollect::GetInstance();
    resource.globalNumaVMInfoMap.clear();
    resource.VMInfoToKeep.clear();

    HostVmDomainInfo hostVm{};
    hostVm.nodeId = "vm-host";
    hostVm.hostName = "vm-hostname";
    VmDomainInfo vm{};
    vm.uuid = "vm-uuid";
    vm.nodeId = "vm-host";
    vm.hostName = "vm-hostname";
    vm.pid = 321;
    mempooling::VmDomainNumaInfo numaInfo{};
    numaInfo.numaId = 1;
    numaInfo.socketId = 0;
    vm.numaMemInfo[1] = numaInfo;
    hostVm.vmDomainInfos.push_back(vm);

    resource.AddVmDomainInfoCollectToVmMap(hostVm);

    VMNodeLocInfo nodeLoc{};
    nodeLoc.hostId = "vm-host";
    nodeLoc.hostName = "vm-hostname";
    nodeLoc.socketId = 0;
    nodeLoc.numaId = 1;
    const auto vmInfo = resource.GetVMInfo(nodeLoc);
    ASSERT_EQ(vmInfo.count("vm-uuid"), 1);
    EXPECT_EQ(vmInfo.at("vm-uuid").pid, 321);

    resource.globalNumaVMInfoMap.clear();
}

// ===================== FillGlobalWithNumaMemInfo branches =====================

TEST_F(TestResourceCollect, FillGlobalWithNumaMemInfoInvalidHost)
{
    auto& resource = ResourceCollect::GetInstance();
    resource.globalNumaInfoMap.clear();
    AlarmNumaInfo alarmNumaInfo{};
    alarmNumaInfo.numaLoc.hostId = "";
    std::vector<UbsVirtNumaMemoryDebtInfo> debtInfos{};
    resource.FillGlobalWithNumaMemInfo(alarmNumaInfo, debtInfos);
    EXPECT_TRUE(resource.GetGlobalSampleNumaInfo().empty());
}

TEST_F(TestResourceCollect, FillGlobalWithNumaMemInfoNodeInfoFail)
{
    auto& resource = ResourceCollect::GetInstance();
    resource.globalNumaInfoMap.clear();
    AlarmNumaInfo alarmNumaInfo{};
    alarmNumaInfo.numaLoc.hostId = "fill-host";
    alarmNumaInfo.numaLoc.numaId = 0;
    std::vector<UbsVirtNumaMemoryDebtInfo> debtInfos{};
    UbsVirtNumaMemoryDebtInfo debtInfo{};
    debtInfo.numaId = 0;
    debtInfo.size = 1024;
    debtInfos.push_back(debtInfo);

    MOCKER(UbseGetNodeNumaInfoByNodeId).stubs().will(returnValue(static_cast<uint32_t>(VM_ERROR)));
    resource.FillGlobalWithNumaMemInfo(alarmNumaInfo, debtInfos);

    VMNodeLocInfo loc{};
    loc.hostId = "fill-host";
    loc.numaId = 0;
    auto sample = resource.GetGlobalSampleNumaInfo();
    ASSERT_EQ(sample.count(loc), 1);
    EXPECT_EQ(sample[loc].numaMemBorrow, 1024ULL);
    EXPECT_EQ(sample[loc].numaMemLend, 0ULL);
    MOCKER(UbseGetNodeNumaInfoByNodeId).reset();
    resource.globalNumaInfoMap.clear();
}

TEST_F(TestResourceCollect, FillGlobalWithNumaMemInfoBorrowOverflowSaturates)
{
    auto& resource = ResourceCollect::GetInstance();
    resource.globalNumaInfoMap.clear();
    AlarmNumaInfo alarmNumaInfo{};
    alarmNumaInfo.numaLoc.hostId = "fill-host";
    alarmNumaInfo.numaLoc.numaId = 0;
    std::vector<UbsVirtNumaMemoryDebtInfo> debtInfos{};
    UbsVirtNumaMemoryDebtInfo first{};
    first.numaId = 0;
    first.size = std::numeric_limits<uint64_t>::max();
    UbsVirtNumaMemoryDebtInfo second{};
    second.numaId = 0;
    second.size = 1;
    debtInfos.push_back(first);
    debtInfos.push_back(second);

    MOCKER(UbseGetNodeNumaInfoByNodeId).stubs().will(returnValue(static_cast<uint32_t>(VM_ERROR)));
    resource.FillGlobalWithNumaMemInfo(alarmNumaInfo, debtInfos);

    VMNodeLocInfo loc{};
    loc.hostId = "fill-host";
    loc.numaId = 0;
    auto sample = resource.GetGlobalSampleNumaInfo();
    ASSERT_EQ(sample.count(loc), 1);
    EXPECT_EQ(sample[loc].numaMemBorrow, std::numeric_limits<uint64_t>::max());
    MOCKER(UbseGetNodeNumaInfoByNodeId).reset();
    resource.globalNumaInfoMap.clear();
}
} // namespace ubse::vm::ut
