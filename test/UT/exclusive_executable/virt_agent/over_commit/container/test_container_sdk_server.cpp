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

#include "test_container_sdk_server.h"

#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

#include <mockcpp/GlobalMockObject.h>
#include <mockcpp/mokc.h>
#include <securec.h>
#include "ubse_api_server.h"
#include "ubse_error.h"
#include "container_sdk_server.h"
#include "container_service.h"
#include "mem_container_msg.h"
#include "os_helper.h"
#include "vm_error.h"

using namespace vm;
using namespace vm::overcommit;

// Free helper functions are defined in container_sdk_server.cpp without header declarations.
namespace vm {
VmResult GetContainerMemInfoWithStructure(const SrcMemoryBorrowParam& borrowParam, const std::vector<pid_t>& pids,
                                          std::vector<PidInfo>& pidInfos);
VmResult InjectWaterLine(const WaterMark& waterMark);
VmResult ConvertToContainerIds(container_id_list_for_c& containerIdList, std::unordered_set<std::string>& containerIds);
VmResult ConvertToContainerPidInfos(std::unordered_map<std::string, std::vector<pid_t>>& containerInfos,
                                    std::vector<container_pid_info_for_c>& result);
VmResult GetContainerPidsByContainerIds(std::unordered_set<std::string>& containerIds,
                                        std::unordered_map<std::string, std::vector<pid_t>>& containerInfos);
} // namespace vm

namespace ubse::vm::ut {
TestContainerSdkService::TestContainerSdkService() = default;

void TestContainerSdkService::SetUp()
{
    Test::SetUp();
}

void TestContainerSdkService::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

VmResult MockExecuteCommandOk()
{
    return VM_OK;
}

VmResult MockExecuteCommandError()
{
    return VM_ERROR;
}

VmResult testGetPidsByContainerIds(const std::unordered_set<std::string>& containerIds,
                                   std::unordered_map<std::string, std::vector<pid_t>>& containerInfos)
{
    containerInfos["container1"] = {1234, 5678, 91011};
    return VM_OK;
}

UBSRMRSPidNumaInfoCollectFunc testGetContainerMemInfoWithStructure()
{
    return [](const SrcMemoryBorrowParam& borrowParam, const std::vector<pid_t>& pids, std::vector<PidInfo>& pidInfos) {
        PidInfo pidInfo;
        pidInfo.pid = 71685;
        pidInfo.localUsedMem = 1024 * 1024 * 50;
        pidInfo.localNumaIds = {0, 1, 2};
        pidInfo.remoteUsedMem = 1024 * 1024 * 30;
        pidInfo.remoteNumaId = 3;
        pidInfos.push_back(pidInfo);
        return VM_OK;
    };
}

UBSRMRSSetWaterMarkFunc testSetWaterMarkFunc()
{
    return [](const WaterMark&) {
        return VM_OK;
    };
}

UBSRMRSPidNumaInfoCollectFunc NullPidNumaInfoCollectFunc()
{
    return nullptr;
}

UBSRMRSPidNumaInfoCollectFunc ErrorPidNumaInfoCollectFunc()
{
    return [](const SrcMemoryBorrowParam&, const std::vector<pid_t>&, std::vector<PidInfo>&) -> VmResult {
        return VM_ERROR;
    };
}

UBSRMRSPidNumaInfoCollectFunc ThrowPidNumaInfoCollectFunc()
{
    return [](const SrcMemoryBorrowParam&, const std::vector<pid_t>&, std::vector<PidInfo>&) -> VmResult {
        throw std::runtime_error("collect exception");
    };
}

UBSRMRSSetWaterMarkFunc NullSetWaterMarkFunc()
{
    return nullptr;
}

UBSRMRSSetWaterMarkFunc ErrorSetWaterMarkFunc()
{
    return [](const WaterMark&) {
        return VM_ERROR;
    };
}

UBSRMRSSetWaterMarkFunc ThrowSetWaterMarkFunc()
{
    return [](const WaterMark&) -> VmResult {
        throw std::runtime_error("watermark exception");
    };
}

VmResult testGetPidsByContainerIdsOneEntry(const std::unordered_set<std::string>& containerIds,
                                           std::unordered_map<std::string, std::vector<pid_t>>& containerInfos)
{
    containerInfos["only-one"] = {1, 2};
    return VM_OK;
}

TEST_F(TestContainerSdkService, testSDKRegister)
{
    VirtContainerSdk virtContainerSdk;
    MOCKER(RegisterIpcHandler).stubs().will(invoke(MockExecuteCommandOk));
    auto ret = virtContainerSdk.Register();
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestContainerSdkService, testSDKRegisterFailed)
{
    VirtContainerSdk virtContainerSdk;
    auto ret = virtContainerSdk.Register();
    EXPECT_EQ(ret, UBSE_ERROR_MODULE_LOAD_FAILED);
}

TEST_F(TestContainerSdkService, testGetContainerPidsHandler)
{
    VirtContainerSdk virtContainerSdk;

    UbseIpcMessage req;
    UbseRequestContext context;
    auto ret = virtContainerSdk.GetContainerPidsHandler(req, context);
    EXPECT_EQ(ret, VM_ERROR_NULLPTR);
}

TEST_F(TestContainerSdkService, testGetContainerPidsHandler2)
{
    VirtContainerSdk virtContainerSdk;
    UbseIpcMessage req;
    container_id_list_for_c container_list;
    std::string data = "b29b7dbe53e8362090d66e4324a7b1732947f14b5dcdbb17507659bb358d1ea4";
    const std::size_t maxSize = data.size() + 1;
    strcpy_s(container_list.containerId[0], maxSize, data.c_str());
    container_list.containerIdSize = 1;

    ContainerIdListForCInputMsg inputMsg;
    inputMsg.SetInputInfos(container_list);
    inputMsg.Serialize();

    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();

    UbseRequestContext context;
    MOCKER(SendResponse).stubs().will(invoke(MockExecuteCommandOk));
    MOCKER(OsHelper::GetPidsByContainerIds).stubs().will(invoke(testGetPidsByContainerIds));
    auto ret = virtContainerSdk.GetContainerPidsHandler(req, context);
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestContainerSdkService, testGetContainerPidsHandler3)
{
    VirtContainerSdk virtContainerSdk;
    UbseIpcMessage req;
    container_id_list_for_c container_list;
    std::string data = "b29b7dbe53e8362090d66e4324a7b1732947f14b5dcdbb17507659bb358d1ea4";
    const std::size_t maxSize = data.size() + 1;
    strcpy_s(container_list.containerId[0], maxSize, data.c_str());
    container_list.containerIdSize = 1;

    ContainerIdListForCInputMsg inputMsg;
    inputMsg.SetInputInfos(container_list);
    inputMsg.Serialize();

    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();

    UbseRequestContext context;
    MOCKER(SendResponse).stubs().will(invoke(MockExecuteCommandError));
    MOCKER(OsHelper::GetPidsByContainerIds).stubs().will(invoke(testGetPidsByContainerIds));
    auto ret = virtContainerSdk.GetContainerPidsHandler(req, context);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestContainerSdkService, testGetMemInfoForPid)
{
    VirtContainerSdk virtContainerSdk;
    UbseIpcMessage req;
    pid_param_fo_c param = {0};
    snprintf_s(param.srcNid, sizeof(param.srcNid), sizeof(param.srcNid), "2");
    param.pids[0] = 71685;
    param.pid_size = 1;

    MemContainerPidMemInfoInputMsg inputMsg;
    inputMsg.SetInputInfos(param);
    inputMsg.Serialize();

    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();

    UbseRequestContext context;
    MOCKER(SendResponse).stubs().will(invoke(MockExecuteCommandOk));
    MOCKER(MempoolingModule::UBSRMRSPidNumaInfoCollect).stubs().will(invoke(testGetContainerMemInfoWithStructure));
    auto ret = virtContainerSdk.GetMemInfoForPid(req, context);
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestContainerSdkService, testGetMemInfoForPid2)
{
    VirtContainerSdk virtContainerSdk;
    UbseIpcMessage req;
    pid_param_fo_c param = {0};
    snprintf_s(param.srcNid, sizeof(param.srcNid), sizeof(param.srcNid), "2");
    param.pids[0] = 71685;
    param.pid_size = 1;

    MemContainerPidMemInfoInputMsg inputMsg;
    inputMsg.SetInputInfos(param);
    inputMsg.Serialize();

    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();

    UbseRequestContext context;
    MOCKER(SendResponse).stubs().will(invoke(MockExecuteCommandError));
    MOCKER(MempoolingModule::UBSRMRSPidNumaInfoCollect).stubs().will(invoke(testGetContainerMemInfoWithStructure));
    auto ret = virtContainerSdk.GetMemInfoForPid(req, context);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestContainerSdkService, testInjectWaterLineHandler)
{
    VirtContainerSdk virtContainerSdk;
    UbseIpcMessage req;
    WaterMark param;
    param.highWaterMark = 123;
    param.lowWaterMark = 456;

    UpdateWaterLineForCInputMsg inputMsg;
    inputMsg.SetInputInfos(param);
    inputMsg.Serialize();

    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();

    UbseRequestContext context;
    MOCKER(SendResponse).stubs().will(invoke(MockExecuteCommandOk));
    MOCKER(MempoolingModule::UBSRMRSSetWaterMark).stubs().will(invoke(testSetWaterMarkFunc));
    auto ret = virtContainerSdk.InjectWaterLineHandler(req, context);
    EXPECT_NE(ret, VM_OK);
    param.highWaterMark = 80;
    param.lowWaterMark = 60;
    inputMsg.SetInputInfos(param);
    inputMsg.Serialize();
    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();
    ret = virtContainerSdk.InjectWaterLineHandler(req, context);
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestContainerSdkService, testInjectWaterLineHandler2)
{
    VirtContainerSdk virtContainerSdk;
    UbseIpcMessage req;
    WaterMark param;
    param.highWaterMark = 123;
    param.lowWaterMark = 456;

    UpdateWaterLineForCInputMsg inputMsg;
    inputMsg.SetInputInfos(param);
    inputMsg.Serialize();

    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();

    UbseRequestContext context;
    MOCKER(SendResponse).stubs().will(invoke(MockExecuteCommandError));
    MOCKER(MempoolingModule::UBSRMRSSetWaterMark).stubs().will(invoke(testSetWaterMarkFunc));
    auto ret = virtContainerSdk.InjectWaterLineHandler(req, context);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestContainerSdkService, WaterLineMemBorrow)
{
    MemBorrowRequestC memBorrowRequest{{"0", {{0, 0}}, 1}, {100, 200}, 2, {80, 60}};
    MemContainerWaterLineMemBorrowInputMsg inputMsg{memBorrowRequest};
    inputMsg.Serialize();
    UbseIpcMessage req{inputMsg.SerializedData(), inputMsg.SerializedDataSize()};
    UbseRequestContext context;
    MOCKER(&ContainerService::MemBorrow).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(0));
    auto ret = VirtContainerSdk::WaterLineMemBorrow(req, context);
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestContainerSdkService, WaterLineMemBorrowFail)
{
    MemBorrowRequestC memBorrowRequest{{"0", {{0, 0}}, 1}, {100, 200}, 2, {80, 60}};
    MemContainerWaterLineMemBorrowInputMsg inputMsg{memBorrowRequest};
    inputMsg.Serialize();
    UbseIpcMessage req{inputMsg.SerializedData(), inputMsg.SerializedDataSize()};
    UbseRequestContext context;
    MOCKER(&ContainerService::MemBorrow).stubs().will(returnValue(VM_ERROR));
    auto ret = VirtContainerSdk::WaterLineMemBorrow(req, context);
    EXPECT_EQ(ret, VM_ERROR);
    MOCKER(&ContainerService::MemBorrow).reset();
    MOCKER(&ContainerService::MemBorrow).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(1));
    ret = VirtContainerSdk::WaterLineMemBorrow(req, context);
    EXPECT_NE(ret, VM_OK);
}

TEST_F(TestContainerSdkService, WaterLineMemMigrate)
{
    MemMigrateRequestC param{{"0", {{0, 0}}, 1}, {"0", "1"}, 2, {{100, 50}}, 1};
    MemContainerWaterLineMemMigrateInputMsg inputMsg{param};
    inputMsg.Serialize();
    UbseIpcMessage req{inputMsg.SerializedData(), inputMsg.SerializedDataSize()};
    UbseRequestContext context;
    MOCKER(&ContainerService::MemMigrate).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(0));
    auto ret = VirtContainerSdk::WaterLineMemMigrate(req, context);
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestContainerSdkService, WaterLineMemMigrateFail)
{
    MemMigrateRequestC param{{"0", {{0, 0}}, 1}, {"0", "1"}, 2, {{100, 50}}, 1};
    MemContainerWaterLineMemMigrateInputMsg inputMsg{param};
    inputMsg.Serialize();
    UbseIpcMessage req{inputMsg.SerializedData(), inputMsg.SerializedDataSize()};
    UbseRequestContext context;
    MOCKER(&ContainerService::MemMigrate).stubs().will(returnValue(VM_ERROR));
    auto ret = VirtContainerSdk::WaterLineMemMigrate(req, context);
    EXPECT_EQ(ret, VM_ERROR);
    MOCKER(&ContainerService::MemMigrate).reset();
    MOCKER(&ContainerService::MemMigrate).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(1));
    ret = VirtContainerSdk::WaterLineMemMigrate(req, context);
    EXPECT_NE(ret, VM_OK);
}

TEST_F(TestContainerSdkService, WaterLineMemReturn)
{
    MemReturnRequestC param{{"0", {{0, 0}}, 1}, {"0", "1"}, 2, {1, 2}, 2};
    MemContainerWaterLineMemReturnInputMsg inputMsg{param};
    inputMsg.Serialize();
    UbseIpcMessage req{inputMsg.SerializedData(), inputMsg.SerializedDataSize()};
    UbseRequestContext context;
    MOCKER(&ContainerService::MemReturn).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(0));
    auto ret = VirtContainerSdk::WaterLineMemReturn(req, context);
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestContainerSdkService, WaterLineMemReturnFail)
{
    MemReturnRequestC param{{"0", {{0, 0}}, 1}, {"0", "1"}, 2, {1, 2}, 2};
    MemContainerWaterLineMemReturnInputMsg inputMsg{param};
    inputMsg.Serialize();
    UbseIpcMessage req{inputMsg.SerializedData(), inputMsg.SerializedDataSize()};
    UbseRequestContext context;
    MOCKER(&ContainerService::MemReturn).stubs().will(returnValue(VM_ERROR));
    auto ret = VirtContainerSdk::WaterLineMemReturn(req, context);
    EXPECT_EQ(ret, VM_ERROR);
    MOCKER(&ContainerService::MemReturn).reset();
    MOCKER(&ContainerService::MemReturn).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(1));
    ret = VirtContainerSdk::WaterLineMemReturn(req, context);
    EXPECT_NE(ret, VM_OK);
}

// ---------------------------------------------------------------------------
// Supplemental cases for uncovered functions / early-return branches of
// container_sdk_server.cpp.
// ---------------------------------------------------------------------------

TEST_F(TestContainerSdkService, GetContainerMemInfoWithStructure_WhenFuncPtrIsNull_ReturnsError)
{
    SrcMemoryBorrowParam borrowParam{};
    std::vector<pid_t> pids{1};
    std::vector<PidInfo> pidInfos{};
    MOCKER(MempoolingModule::UBSRMRSPidNumaInfoCollect).stubs().will(invoke(NullPidNumaInfoCollectFunc));
    auto ret = ::vm::GetContainerMemInfoWithStructure(borrowParam, pids, pidInfos);
    EXPECT_EQ(ret, VM_ERROR);
    EXPECT_EQ(pidInfos.size(), 0);
}

TEST_F(TestContainerSdkService, GetContainerMemInfoWithStructure_WhenCollectFails_ReturnsError)
{
    SrcMemoryBorrowParam borrowParam{};
    std::vector<pid_t> pids{1};
    std::vector<PidInfo> pidInfos{};
    MOCKER(MempoolingModule::UBSRMRSPidNumaInfoCollect).stubs().will(invoke(ErrorPidNumaInfoCollectFunc));
    auto ret = ::vm::GetContainerMemInfoWithStructure(borrowParam, pids, pidInfos);
    EXPECT_EQ(ret, VM_ERROR);
    EXPECT_EQ(pidInfos.size(), 0);
}

TEST_F(TestContainerSdkService, GetContainerMemInfoWithStructure_WhenCollectThrows_ReturnsError)
{
    SrcMemoryBorrowParam borrowParam{};
    std::vector<pid_t> pids{1};
    std::vector<PidInfo> pidInfos{};
    MOCKER(MempoolingModule::UBSRMRSPidNumaInfoCollect).stubs().will(invoke(ThrowPidNumaInfoCollectFunc));
    auto ret = ::vm::GetContainerMemInfoWithStructure(borrowParam, pids, pidInfos);
    EXPECT_EQ(ret, VM_ERROR);
    EXPECT_EQ(pidInfos.size(), 0);
}

TEST_F(TestContainerSdkService, InjectWaterLine_WhenSetFuncPtrIsNull_ReturnsError)
{
    WaterMark waterMark{80, 60};
    MOCKER(MempoolingModule::UBSRMRSSetWaterMark).stubs().will(invoke(NullSetWaterMarkFunc));
    auto ret = ::vm::InjectWaterLine(waterMark);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestContainerSdkService, InjectWaterLine_WhenSetFails_ReturnsError)
{
    WaterMark waterMark{80, 60};
    MOCKER(MempoolingModule::UBSRMRSSetWaterMark).stubs().will(invoke(ErrorSetWaterMarkFunc));
    auto ret = ::vm::InjectWaterLine(waterMark);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestContainerSdkService, InjectWaterLine_WhenSetThrows_ReturnsError)
{
    WaterMark waterMark{80, 60};
    MOCKER(MempoolingModule::UBSRMRSSetWaterMark).stubs().will(invoke(ThrowSetWaterMarkFunc));
    auto ret = ::vm::InjectWaterLine(waterMark);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestContainerSdkService, InjectWaterLine_WhenHighWaterMarkExceedsHundred_ReturnsError)
{
    WaterMark waterMark{101, 60};
    MOCKER(MempoolingModule::UBSRMRSSetWaterMark).stubs().will(invoke(testSetWaterMarkFunc));
    auto ret = ::vm::InjectWaterLine(waterMark);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestContainerSdkService, InjectWaterLine_WhenHighLessThanLow_ReturnsError)
{
    WaterMark waterMark{50, 60};
    MOCKER(MempoolingModule::UBSRMRSSetWaterMark).stubs().will(invoke(testSetWaterMarkFunc));
    auto ret = ::vm::InjectWaterLine(waterMark);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestContainerSdkService, InjectWaterLine_WhenValid_ReturnsOk)
{
    WaterMark waterMark{80, 60};
    MOCKER(MempoolingModule::UBSRMRSSetWaterMark).stubs().will(invoke(testSetWaterMarkFunc));
    auto ret = ::vm::InjectWaterLine(waterMark);
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestContainerSdkService, ConvertToContainerIds_WhenSizeIsZero_ReturnsError)
{
    container_id_list_for_c containerList{};
    containerList.containerIdSize = 0;
    std::unordered_set<std::string> containerIds{"stale"};
    auto ret = ::vm::ConvertToContainerIds(containerList, containerIds);
    EXPECT_EQ(ret, VM_ERROR);
    EXPECT_EQ(containerIds.size(), 0);
}

TEST_F(TestContainerSdkService, ConvertToContainerIds_WhenEntryIsEmpty_SkipsIt)
{
    container_id_list_for_c containerList{};
    containerList.containerIdSize = 1;
    containerList.containerId[0][0] = '\0';
    std::unordered_set<std::string> containerIds{};
    auto ret = ::vm::ConvertToContainerIds(containerList, containerIds);
    EXPECT_EQ(ret, VM_OK);
    EXPECT_EQ(containerIds.size(), 0);
}

TEST_F(TestContainerSdkService, ConvertToContainerIds_WhenValid_InsertsIds)
{
    container_id_list_for_c containerList{};
    containerList.containerIdSize = 2;
    strcpy_s(containerList.containerId[0], sizeof(containerList.containerId[0]), "container-a");
    strcpy_s(containerList.containerId[1], sizeof(containerList.containerId[1]), "container-b");
    std::unordered_set<std::string> containerIds{};
    auto ret = ::vm::ConvertToContainerIds(containerList, containerIds);
    ASSERT_EQ(ret, VM_OK);
    ASSERT_EQ(containerIds.size(), 2);
    EXPECT_EQ(containerIds.count("container-a"), 1);
    EXPECT_EQ(containerIds.count("container-b"), 1);
}

TEST_F(TestContainerSdkService, ConvertToContainerPidInfos_WhenEmpty_ReturnsError)
{
    std::unordered_map<std::string, std::vector<pid_t>> containerInfos{};
    std::vector<container_pid_info_for_c> result{};
    auto ret = ::vm::ConvertToContainerPidInfos(containerInfos, result);
    EXPECT_EQ(ret, VM_ERROR);
    EXPECT_EQ(result.size(), 0);
}

TEST_F(TestContainerSdkService, ConvertToContainerPidInfos_WhenPidsExceedLimit_Truncates)
{
    std::unordered_map<std::string, std::vector<pid_t>> containerInfos{};
    std::vector<pid_t> pids(static_cast<size_t>(NO_2048) + 100);
    for (size_t i = 0; i < pids.size(); ++i) {
        pids[i] = static_cast<pid_t>(i);
    }
    containerInfos["c1"] = pids;
    std::vector<container_pid_info_for_c> result{};
    auto ret = ::vm::ConvertToContainerPidInfos(containerInfos, result);
    ASSERT_EQ(ret, VM_OK);
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].pidsCount, static_cast<size_t>(NO_2048));
    EXPECT_STREQ(result[0].containerId, "c1");
    EXPECT_EQ(result[0].pids[0], 0);
    EXPECT_EQ(result[0].pids[NO_2048 - 1], NO_2048 - 1);
}

TEST_F(TestContainerSdkService, ConvertToContainerPidInfos_WhenValid_MapsFields)
{
    std::unordered_map<std::string, std::vector<pid_t>> containerInfos{};
    containerInfos["c2"] = {11, 22};
    std::vector<container_pid_info_for_c> result{};
    auto ret = ::vm::ConvertToContainerPidInfos(containerInfos, result);
    ASSERT_EQ(ret, VM_OK);
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].pidsCount, 2);
    EXPECT_EQ(result[0].pids[0], 11);
    EXPECT_EQ(result[0].pids[1], 22);
    EXPECT_STREQ(result[0].containerId, "c2");
}

TEST_F(TestContainerSdkService, GetContainerPidsByContainerIds_WhenOsHelperFails_ReturnsError)
{
    std::unordered_set<std::string> containerIds{"c1"};
    std::unordered_map<std::string, std::vector<pid_t>> containerInfos{};
    MOCKER(OsHelper::GetPidsByContainerIds).stubs().will(returnValue(VM_ERROR));
    auto ret = ::vm::GetContainerPidsByContainerIds(containerIds, containerInfos);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestContainerSdkService, GetContainerPidsByContainerIds_WhenContainerCountMismatch_ReturnsError)
{
    std::unordered_set<std::string> containerIds{"c1", "c2"};
    std::unordered_map<std::string, std::vector<pid_t>> containerInfos{};
    MOCKER(OsHelper::GetPidsByContainerIds).stubs().will(invoke(testGetPidsByContainerIdsOneEntry));
    auto ret = ::vm::GetContainerPidsByContainerIds(containerIds, containerInfos);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestContainerSdkService, GetMemInfoForPid_WhenDeserializeFails_ReturnsError)
{
    VirtContainerSdk virtContainerSdk;
    UbseIpcMessage req{};
    UbseRequestContext context;
    auto ret = virtContainerSdk.GetMemInfoForPid(req, context);
    EXPECT_EQ(ret, VM_ERROR_NULLPTR);
}

TEST_F(TestContainerSdkService, GetContainerPidsHandler_WhenContainerIdSizeIsZero_ReturnsError)
{
    VirtContainerSdk virtContainerSdk;
    container_id_list_for_c containerList{};
    containerList.containerIdSize = 0;
    ContainerIdListForCInputMsg inputMsg;
    inputMsg.SetInputInfos(containerList);
    inputMsg.Serialize();
    UbseIpcMessage req{inputMsg.SerializedData(), inputMsg.SerializedDataSize()};
    UbseRequestContext context;
    auto ret = virtContainerSdk.GetContainerPidsHandler(req, context);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestContainerSdkService, WaterLineMemBorrow_WhenDeserializeFails_ReturnsError)
{
    UbseIpcMessage req{};
    UbseRequestContext context;
    auto ret = VirtContainerSdk::WaterLineMemBorrow(req, context);
    EXPECT_EQ(ret, VM_ERROR_NULLPTR);
}

TEST_F(TestContainerSdkService, WaterLineMemBorrow_WhenGetParamsFails_ReturnsError)
{
    MemBorrowRequestC memBorrowRequest{};
    memBorrowRequest.borrowParam.srcNid[0] = '\0';
    MemContainerWaterLineMemBorrowInputMsg inputMsg{memBorrowRequest};
    inputMsg.Serialize();
    UbseIpcMessage req{inputMsg.SerializedData(), inputMsg.SerializedDataSize()};
    UbseRequestContext context;
    auto ret = VirtContainerSdk::WaterLineMemBorrow(req, context);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestContainerSdkService, WaterLineMemMigrate_WhenDeserializeFails_ReturnsError)
{
    UbseIpcMessage req{};
    UbseRequestContext context;
    auto ret = VirtContainerSdk::WaterLineMemMigrate(req, context);
    EXPECT_EQ(ret, VM_ERROR_NULLPTR);
}

TEST_F(TestContainerSdkService, WaterLineMemMigrate_WhenGetParamsFails_ReturnsError)
{
    MemMigrateRequestC param{};
    param.borrowParam.srcNid[0] = '\0';
    MemContainerWaterLineMemMigrateInputMsg inputMsg{param};
    inputMsg.Serialize();
    UbseIpcMessage req{inputMsg.SerializedData(), inputMsg.SerializedDataSize()};
    UbseRequestContext context;
    auto ret = VirtContainerSdk::WaterLineMemMigrate(req, context);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestContainerSdkService, WaterLineMemReturn_WhenDeserializeFails_ReturnsError)
{
    UbseIpcMessage req{};
    UbseRequestContext context;
    auto ret = VirtContainerSdk::WaterLineMemReturn(req, context);
    EXPECT_EQ(ret, VM_ERROR_NULLPTR);
}

TEST_F(TestContainerSdkService, WaterLineMemReturn_WhenGetParamsFails_ReturnsError)
{
    MemReturnRequestC param{};
    param.borrowParam.srcNid[0] = '\0';
    MemContainerWaterLineMemReturnInputMsg inputMsg{param};
    inputMsg.Serialize();
    UbseIpcMessage req{inputMsg.SerializedData(), inputMsg.SerializedDataSize()};
    UbseRequestContext context;
    auto ret = VirtContainerSdk::WaterLineMemReturn(req, context);
    EXPECT_EQ(ret, VM_ERROR);
}

// ---------------------------------------------------------------------------
// Additional handler-level failure propagation cases.
// ---------------------------------------------------------------------------

namespace {
container_id_list_for_c BuildSingleContainerIdList(const std::string& containerId)
{
    container_id_list_for_c list{};
    list.containerIdSize = 1;
    strcpy_s(list.containerId[0], sizeof(list.containerId[0]), containerId.c_str());
    return list;
}

pid_param_fo_c BuildSinglePidParam(pid_t pid)
{
    pid_param_fo_c param = {0};
    snprintf_s(param.srcNid, sizeof(param.srcNid), sizeof(param.srcNid), "2");
    param.pids[0] = pid;
    param.pid_size = 1;
    return param;
}
} // namespace

// Scenario: OsHelper fails to read container pids; handler must propagate the error
// instead of attempting serialization.
TEST_F(TestContainerSdkService, GetContainerPidsHandler_WhenOsHelperFails_ReturnsError)
{
    VirtContainerSdk virtContainerSdk;
    ContainerIdListForCInputMsg inputMsg{BuildSingleContainerIdList("container-x")};
    inputMsg.Serialize();
    UbseIpcMessage req{inputMsg.SerializedData(), inputMsg.SerializedDataSize()};
    UbseRequestContext context;
    MOCKER(OsHelper::GetPidsByContainerIds).stubs().will(returnValue(VM_ERROR));
    auto ret = virtContainerSdk.GetContainerPidsHandler(req, context);
    EXPECT_EQ(ret, VM_ERROR);
}

// Scenario: PID NUMA info collection returns an error; handler must return error
// before building any response.
TEST_F(TestContainerSdkService, GetMemInfoForPid_WhenCollectFails_ReturnsError)
{
    VirtContainerSdk virtContainerSdk;
    MemContainerPidMemInfoInputMsg inputMsg{BuildSinglePidParam(71685)};
    inputMsg.Serialize();
    UbseIpcMessage req{inputMsg.SerializedData(), inputMsg.SerializedDataSize()};
    UbseRequestContext context;
    MOCKER(MempoolingModule::UBSRMRSPidNumaInfoCollect).stubs().will(invoke(ErrorPidNumaInfoCollectFunc));
    auto ret = virtContainerSdk.GetMemInfoForPid(req, context);
    EXPECT_EQ(ret, VM_ERROR);
}

// Scenario: PID NUMA info collection throws; the exception is caught and converted
// into an error return from the handler.
TEST_F(TestContainerSdkService, GetMemInfoForPid_WhenCollectThrows_ReturnsError)
{
    VirtContainerSdk virtContainerSdk;
    MemContainerPidMemInfoInputMsg inputMsg{BuildSinglePidParam(71685)};
    inputMsg.Serialize();
    UbseIpcMessage req{inputMsg.SerializedData(), inputMsg.SerializedDataSize()};
    UbseRequestContext context;
    MOCKER(MempoolingModule::UBSRMRSPidNumaInfoCollect).stubs().will(invoke(ThrowPidNumaInfoCollectFunc));
    auto ret = virtContainerSdk.GetMemInfoForPid(req, context);
    EXPECT_EQ(ret, VM_ERROR);
}

// Scenario: the injected request has no raw buffer; deserialization fails and the
// handler returns before validating the waterline.
TEST_F(TestContainerSdkService, InjectWaterLineHandler_WhenDeserializeFails_ReturnsError)
{
    VirtContainerSdk virtContainerSdk;
    UbseIpcMessage req{};
    UbseRequestContext context;
    auto ret = virtContainerSdk.InjectWaterLineHandler(req, context);
    EXPECT_EQ(ret, VM_ERROR_NULLPTR);
}

// Scenario: boundary watermarks 0/0 and 100/100 are both valid (integers within
// [0, 100] and high >= low), so injection succeeds at the range edges.
TEST_F(TestContainerSdkService, InjectWaterLine_WhenBoundaryValues_ReturnsOk)
{
    MOCKER(MempoolingModule::UBSRMRSSetWaterMark).stubs().will(invoke(testSetWaterMarkFunc));
    WaterMark lowerEdge{0, 0};
    EXPECT_EQ(::vm::InjectWaterLine(lowerEdge), VM_OK);
    WaterMark upperEdge{100, 100};
    EXPECT_EQ(::vm::InjectWaterLine(upperEdge), VM_OK);
}

// Scenario: a container entry with an empty pid vector still produces one result
// entry with pidsCount == 0.
TEST_F(TestContainerSdkService, ConvertToContainerPidInfos_WhenContainerHasNoPids_ReturnsOkWithZeroCount)
{
    std::unordered_map<std::string, std::vector<pid_t>> containerInfos{};
    containerInfos["c-empty"] = {};
    std::vector<container_pid_info_for_c> result{};
    auto ret = ::vm::ConvertToContainerPidInfos(containerInfos, result);
    ASSERT_EQ(ret, VM_OK);
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].pidsCount, 0);
    EXPECT_STREQ(result[0].containerId, "c-empty");
}

// Scenario: multiple containers must each map to its own result entry with the
// correct pids regardless of unordered_map iteration order.
TEST_F(TestContainerSdkService, ConvertToContainerPidInfos_WhenMultipleContainers_MapsAll)
{
    std::unordered_map<std::string, std::vector<pid_t>> containerInfos{};
    containerInfos["m1"] = {11, 22};
    containerInfos["m2"] = {33};
    containerInfos["m3"] = {44, 55, 66};
    std::vector<container_pid_info_for_c> result{};
    auto ret = ::vm::ConvertToContainerPidInfos(containerInfos, result);
    ASSERT_EQ(ret, VM_OK);
    ASSERT_EQ(result.size(), 3);
    for (const auto& info : result) {
        const std::string id(info.containerId);
        ASSERT_EQ(info.pidsCount, containerInfos[id].size());
        for (size_t i = 0; i < info.pidsCount; ++i) {
            EXPECT_EQ(info.pids[i], containerInfos[id][i]);
        }
    }
}
} // namespace ubse::vm::ut