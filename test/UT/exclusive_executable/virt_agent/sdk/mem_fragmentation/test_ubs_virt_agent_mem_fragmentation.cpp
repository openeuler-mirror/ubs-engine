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

#include "test_ubs_virt_agent_mem_fragmentation.h"
#include <gmock/gmock-function-mocker.h>
#include <mockcpp/GlobalMockObject.h>
#include <mockcpp/mokc.h>

#include <securec.h>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "ubse_ipc_client.h"
#include "ubs_virt_agent_mem_fragmentation.h"
#include "ubs_virt_agent_mem_fragmentation_helper.h"
#include "vm_serial_util.h"

using namespace vm;
using namespace vm::mempooling;
namespace ubse::vm::ut {

constexpr uint32_t TEST_VIRT_MAX_NODE_ID_LENGTH = 48;

namespace {
// Fills the response buffer with a serialized single-node node_info_list message.
uint32_t StubInvokeNodeInfoList(uint16_t, uint16_t, const ubse_api_buffer_t*, ubse_api_buffer_t* responseData)
{
    ::vm::mem_fragmentation::NodeInfo nodeInfo;
    nodeInfo.nodeId = "n1";
    NumaMetaData metaData;
    metaData.nodeId = "n1";
    metaData.hostName = "h1";
    metaData.numaId = 0;
    nodeInfo.numaInfos.push_back(NumaInfo{1, metaData});
    nodeInfo.isCurrent = true;
    ::vm::mem_fragmentation::MemFragmentationNodeInfoListMsg msg(
        std::vector<::vm::mem_fragmentation::NodeInfo>{nodeInfo});
    if (msg.Serialize() != VM_OK) {
        return 1;
    }
    responseData->buffer = static_cast<uint8_t*>(malloc(msg.SerializedDataSize()));
    if (responseData->buffer == nullptr) {
        return 1;
    }
    responseData->length = msg.SerializedDataSize();
    if (memcpy_s(responseData->buffer, msg.SerializedDataSize(), msg.SerializedData(), msg.SerializedDataSize()) != 0) {
        free(responseData->buffer);
        responseData->buffer = nullptr;
        responseData->length = 0;
        return 1;
    }
    return 0;
}

// Fills the response buffer with a serialized single-node vm_info_list message.
uint32_t StubInvokeVmInfoList(uint16_t, uint16_t, const ubse_api_buffer_t*, ubse_api_buffer_t* responseData)
{
    VmDomainInfo vmInfo;
    vmInfo.metaData.nodeId = "n1";
    vmInfo.metaData.hostName = "h1";
    vmInfo.metaData.uuid = "uuid1";
    vmInfo.metaData.name = "vm1";
    vmInfo.metaData.state = "running";
    vmInfo.numaInfo[0] = VmDomainNumaInfo{0, 2048, 1024, 0, true};
    ::vm::mem_fragmentation::VmNodeInfo vmNodeInfo;
    vmNodeInfo.nodeId = "n1";
    vmNodeInfo.vmInfos.push_back(vmInfo);
    vmNodeInfo.isCurrent = true;
    ::vm::mem_fragmentation::MemFragmentationVmInfoListMsg msg(
        std::vector<::vm::mem_fragmentation::VmNodeInfo>{vmNodeInfo});
    if (msg.Serialize() != VM_OK) {
        return 1;
    }
    responseData->buffer = static_cast<uint8_t*>(malloc(msg.SerializedDataSize()));
    if (responseData->buffer == nullptr) {
        return 1;
    }
    responseData->length = msg.SerializedDataSize();
    if (memcpy_s(responseData->buffer, msg.SerializedDataSize(), msg.SerializedData(), msg.SerializedDataSize()) != 0) {
        free(responseData->buffer);
        responseData->buffer = nullptr;
        responseData->length = 0;
        return 1;
    }
    return 0;
}

// Fills the response buffer with a serialized borrow result message.
uint32_t StubInvokeMemBorrowResult(uint16_t, uint16_t, const ubse_api_buffer_t*, ubse_api_buffer_t* responseData)
{
    mem_borrow_result_c entry{};
    entry.borrow_ids_size = 1;
    strcpy_s(entry.borrow_ids_ptr[0], MAX_BORROW_ID_LENGTH, "id1");
    entry.present_numa_ids_size = 1;
    entry.present_numa_ids_ptr[0] = 0;
    ::vm::mem_fragmentation::MemFragmentationMemBorrowResultMsg msg(std::vector<mem_borrow_result_c>{entry});
    if (msg.Serialize() != VM_OK) {
        return 1;
    }
    responseData->buffer = static_cast<uint8_t*>(malloc(msg.SerializedDataSize()));
    if (responseData->buffer == nullptr) {
        return 1;
    }
    responseData->length = msg.SerializedDataSize();
    if (memcpy_s(responseData->buffer, msg.SerializedDataSize(), msg.SerializedData(), msg.SerializedDataSize()) != 0) {
        free(responseData->buffer);
        responseData->buffer = nullptr;
        responseData->length = 0;
        return 1;
    }
    return 0;
}
} // namespace

TestLibvirtAgentMemFragmentation::TestLibvirtAgentMemFragmentation() = default;

void TestLibvirtAgentMemFragmentation::SetUp()
{
    Test::SetUp();
}

void TestLibvirtAgentMemFragmentation::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_node_info_InvalidParameters)
{
    numa_info_t* node_list = nullptr;
    uint32_t node_cnt = 0;

    auto ret = ubs_virt_agent_mem_fragmentation_node_info(nullptr, &node_cnt);
    EXPECT_EQ(ret, VA_ERROR_INVALID_PARAM);

    ret = ubs_virt_agent_mem_fragmentation_node_info(&node_list, nullptr);
    EXPECT_EQ(ret, VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_node_info_InvokeCallFailed)
{
    numa_info_t* node_list{};
    uint32_t node_cnt = 0;

    virt_agent_ret_t ret = ubs_virt_agent_mem_fragmentation_node_info(&node_list, &node_cnt);
    EXPECT_EQ(ret, VA_ERROR_BASE);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_node_info_unpack_fail)
{
    numa_info_t* node_list{};
    uint32_t node_cnt = 0;
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    virt_agent_ret_t ret = ubs_virt_agent_mem_fragmentation_node_info(&node_list, &node_cnt);
    EXPECT_EQ(ret, VA_ERROR_DESERIALIZE_FAILED);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_node_info)
{
    numa_info_t* node_list{};
    uint32_t node_cnt = 0;
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    MOCKER(ubse_node_info_unpack).stubs().will(returnValue(0));
    virt_agent_ret_t ret = ubs_virt_agent_mem_fragmentation_node_info(&node_list, &node_cnt);
    EXPECT_EQ(ret, VA_SUCCESS);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_vm_info_InvalidParameters)
{
    vm_domain_info_t* node_list = nullptr;
    uint32_t node_cnt = 0;

    auto ret = ubs_virt_agent_mem_fragmentation_vm_info(nullptr, &node_cnt);
    EXPECT_EQ(ret, VA_ERROR_INVALID_PARAM);

    ret = ubs_virt_agent_mem_fragmentation_vm_info(&node_list, nullptr);
    EXPECT_EQ(ret, VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_vm_info_fail)
{
    vm_domain_info_t* node_list{};
    uint32_t node_cnt = 0;
    virt_agent_ret_t ret = ubs_virt_agent_mem_fragmentation_vm_info(&node_list, &node_cnt);
    EXPECT_EQ(ret, VA_ERROR_BASE);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_vm_info_unpack_fail)
{
    vm_domain_info_t* node_list{};
    uint32_t node_cnt = 0;
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    virt_agent_ret_t ret = ubs_virt_agent_mem_fragmentation_vm_info(&node_list, &node_cnt);
    EXPECT_EQ(ret, VA_ERROR_DESERIALIZE_FAILED);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_vm_info)
{
    vm_domain_info_t* node_list{};
    uint32_t node_cnt = 0;
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    MOCKER(ubse_vm_info_unpack).stubs().will(returnValue(0));
    virt_agent_ret_t ret = ubs_virt_agent_mem_fragmentation_vm_info(&node_list, &node_cnt);
    EXPECT_EQ(ret, VA_SUCCESS);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_node_anti_affinity_InvalidParameters)
{
    auto ret = ubs_virt_agent_mem_fragmentation_node_anti_affinity(nullptr);
    EXPECT_EQ(ret, VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_node_anti_affinity_fail)
{
    NodeAntiDictionary dict = {.entries = {{.key = "1", .value = {"2"}, .value_count = 1}}, .entry_count = 1};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(1));
    virt_agent_ret_t ret = ubs_virt_agent_mem_fragmentation_node_anti_affinity(&dict);
    EXPECT_EQ(ret, VA_ERROR_BASE);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_node_anti_affinity_AllocateMemoryFailed)
{
    NodeAntiDictionary dict = {.entries = {{.key = "1", .value = {"2"}, .value_count = 1}}, .entry_count = 1};

    MOCKER(allocate_memory).stubs().will(returnValue(static_cast<uint8_t*>(nullptr)));
    virt_agent_ret_t ret = ubs_virt_agent_mem_fragmentation_node_anti_affinity(&dict);
    EXPECT_EQ(ret, VA_ERROR_MEM_ALLOCATE_FAILED);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_strategy_InvalidParameters)
{
    virt_agent_ret_t ret = ubs_virt_agent_mem_borrow_strategy(nullptr, nullptr);
    EXPECT_EQ(ret, VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_strategy_fail)
{
    src_memory_borrow_param src_param{"0", 0, 0, 100};
    borrow_strategy_c borrow_strategy{"0", 0, 0, 100, {"0", 0, 0, {0}, {100}}, 100};
    virt_agent_ret_t ret = ubs_virt_agent_mem_borrow_strategy(&src_param, &borrow_strategy);
    EXPECT_EQ(ret, VA_ERROR_BASE);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_strategy_unpack_fail)
{
    src_memory_borrow_param src_param{"0", 0, 0, 100};
    borrow_strategy_c borrow_strategy{"0", 0, 0, 100, {"0", 0, 0, {0}, {100}}, 100};

    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    MOCKER(ubse_mem_borrow_strategy_msg_unpack).stubs().will(returnValue(1));
    virt_agent_ret_t ret = ubs_virt_agent_mem_borrow_strategy(&src_param, &borrow_strategy);
    EXPECT_EQ(ret, VA_ERROR_DESERIALIZE_FAILED);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_strategy)
{
    src_memory_borrow_param src_param{"0", 0, 0, 100};
    borrow_strategy_c borrow_strategy{"0", 0, 0, 100, {"0", 0, 0, {0}, {100}}, 100};

    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    MOCKER(ubse_mem_borrow_strategy_msg_unpack).stubs().will(returnValue(0));
    virt_agent_ret_t ret = ubs_virt_agent_mem_borrow_strategy(&src_param, &borrow_strategy);
    EXPECT_EQ(ret, VA_SUCCESS);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_migrate_strategy_InvalidParameters)
{
    virt_agent_ret_t ret = ubs_virt_agent_mem_migrate_strategy(nullptr, nullptr);
    EXPECT_EQ(ret, VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_migrate_strategy)
{
    MemMigrateStrategySrcParam param = {.borrowInNode = "node0"};
    param.borrowSize = 0;
    param.vmInfoListSize = 2;
    param.vmInfoList[0].pid = 1234;
    param.vmInfoList[0].ratio = 80;
    param.vmInfoList[1].pid = 5678;
    param.vmInfoList[1].ratio = 60;
    MemMigrateStrategy strategy{};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    MOCKER(ubse_mem_migrate_strategy_msg_unpack).stubs().will(returnValue(0));
    virt_agent_ret_t ret = ubs_virt_agent_mem_migrate_strategy(&param, &strategy);
    EXPECT_EQ(ret, VA_SUCCESS);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_migrate_strategy_InvokeFail)
{
    MemMigrateStrategySrcParam param = {.borrowInNode = "node0"};
    param.borrowSize = 0;
    param.vmInfoListSize = 2;
    param.vmInfoList[0].pid = 1234;
    param.vmInfoList[0].ratio = 80;
    param.vmInfoList[1].pid = 5678;
    param.vmInfoList[1].ratio = 60;
    MemMigrateStrategy strategy{};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(1));
    virt_agent_ret_t ret = ubs_virt_agent_mem_migrate_strategy(&param, &strategy);
    EXPECT_EQ(ret, VA_ERROR_BASE);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_migrate_strategy_UnpackFail)
{
    MemMigrateStrategySrcParam param = {.borrowInNode = "node0"};
    param.borrowSize = 0;
    param.vmInfoListSize = 2;
    param.vmInfoList[0].pid = 1234;
    param.vmInfoList[0].ratio = 80;
    param.vmInfoList[1].pid = 5678;
    param.vmInfoList[1].ratio = 60;
    MemMigrateStrategy strategy{};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    MOCKER(ubse_mem_migrate_strategy_msg_unpack).stubs().will(returnValue(1));
    virt_agent_ret_t ret = ubs_virt_agent_mem_migrate_strategy(&param, &strategy);
    EXPECT_EQ(ret, VA_ERROR_BASE);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_return_InvalidParameters)
{
    char* task_id = nullptr;
    uint32_t task_id_len = 0;
    virt_agent_ret_t ret = ubs_virt_agent_mem_return(true, &task_id, &task_id_len);
    EXPECT_EQ(ret, VA_ERROR_BASE);

    task_id = nullptr;
    task_id_len = 0;
    ret = ubs_virt_agent_mem_return(true, &task_id, nullptr);
    EXPECT_EQ(ret, VA_ERROR_INVALID_PARAM);

    task_id = nullptr;
    task_id_len = 0;
    ret = ubs_virt_agent_mem_return(true, &task_id, &task_id_len);
    EXPECT_EQ(ret, VA_ERROR_BASE);

    ret = ubs_virt_agent_mem_return(false, &task_id, &task_id_len);
    EXPECT_EQ(ret, VA_ERROR_BASE);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_return)
{
    char* task_id = nullptr;
    uint32_t task_id_len = 0;
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    virt_agent_ret_t ret = ubs_virt_agent_mem_return(true, &task_id, &task_id_len);
    EXPECT_EQ(ret, VA_ERROR_BASE);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_return_MencpyFail)
{
    char* task_id = nullptr;
    uint32_t task_id_len = 0;

    MOCKER(memcpy_s).stubs().will(returnValue(1));
    virt_agent_ret_t ret = ubs_virt_agent_mem_return(true, &task_id, &task_id_len);
    EXPECT_EQ(ret, VA_ERROR_MEM_COPY_FAILED);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_migrate_execute_InvalidParameters)
{
    virt_agent_ret_t ret = ubs_virt_agent_mem_migrate_execute(nullptr);
    EXPECT_EQ(ret, VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_migrate_execute)
{
    MemMigrateExecuteSrcParam param = {.borrowInNode = "node0", .borrowIds = {"id1", "id2"}};
    param.borrowIdsCount = 2;
    param.vmInfoListSize = 2;
    param.vmInfoList[0].destNumaId = 1;
    param.vmInfoList[0].memSize = 2048;
    param.vmInfoList[0].pid = 1234;
    param.vmInfoList[1].destNumaId = 0;
    param.vmInfoList[1].memSize = 4096;
    param.vmInfoList[1].pid = 5678;
    param.waitingTime = 1000;
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    virt_agent_ret_t ret = ubs_virt_agent_mem_migrate_execute(&param);
    EXPECT_EQ(ret, VA_SUCCESS);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_migrate_execute_InvokeFail)
{
    MemMigrateExecuteSrcParam param = {.borrowInNode = "node0", .borrowIds = {"id1"}};
    param.borrowIdsCount = 1;
    param.vmInfoListSize = 2;
    param.vmInfoList[0].destNumaId = 1;
    param.vmInfoList[0].memSize = 2048;
    param.vmInfoList[0].pid = 1234;
    param.waitingTime = 1000;
    MOCKER(ubse_invoke_call).stubs().will(returnValue(1));
    virt_agent_ret_t ret = ubs_virt_agent_mem_migrate_execute(&param);
    EXPECT_EQ(ret, VA_ERROR_BASE);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_rollback_InvalidParameters)
{
    RollbackSrcParam srcParam{.borrow_id_size = 0};
    virt_agent_ret_t ret = ubs_virt_agent_mem_rollback(&srcParam);
    EXPECT_EQ(ret, VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_rollback)
{
    RollbackSrcParam srcParam{.node_id = "test_node", .borrow_id_list = {"id1", "id2"}, .borrow_id_size = 2};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    virt_agent_ret_t ret = ubs_virt_agent_mem_rollback(&srcParam);
    EXPECT_EQ(ret, VA_SUCCESS);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_rollback_InvokeFail)
{
    RollbackSrcParam srcParam{.node_id = "test_node", .borrow_id_list = {"id1", "id2"}, .borrow_id_size = 2};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(1));
    virt_agent_ret_t ret = ubs_virt_agent_mem_rollback(&srcParam);
    EXPECT_EQ(ret, VA_ERROR_BASE);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_sync_task_query_TaskIdIsNull)
{
    async_task_info_c result{};
    virt_agent_ret_t ret = ubs_virt_agent_sync_task_query(nullptr, 8, &result);
    EXPECT_EQ(ret, VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_sync_task_query_ResultIsNull)
{
    char taskId[MEM_TASK_ID_MAX] = "test_task_id";
    virt_agent_ret_t ret = ubs_virt_agent_sync_task_query(taskId, strlen(taskId), nullptr);
    EXPECT_EQ(ret, VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_sync_task_query_TaskIdLenIsZero)
{
    char taskId[MEM_TASK_ID_MAX] = "test_task_id";
    async_task_info_c result{};
    virt_agent_ret_t ret = ubs_virt_agent_sync_task_query(taskId, 0, &result);
    EXPECT_EQ(ret, VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_sync_task_query_TaskIdLenExceedMax)
{
    char taskId[MEM_TASK_ID_MAX] = "test_task_id";
    async_task_info_c result{};
    virt_agent_ret_t ret = ubs_virt_agent_sync_task_query(taskId, MEM_TASK_ID_MAX + 1, &result);
    EXPECT_EQ(ret, VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_sync_task_query_AllParamsInvalid)
{
    virt_agent_ret_t ret = ubs_virt_agent_sync_task_query(nullptr, 0, nullptr);
    EXPECT_EQ(ret, VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_sync_task_query_AllocateMemoryFailed)
{
#ifdef __SANITIZE_ADDRESS__
    GTEST_SKIP() << "ASAN intercepts operator new[], so allocation failure cannot be mocked with mockcpp";
#endif
    char taskId[MEM_TASK_ID_MAX] = "test_task_id";
    async_task_info_c result{};
    MOCKER(operator new[]).stubs().will(returnValue(static_cast<uint8_t*>(nullptr)));
    virt_agent_ret_t ret = ubs_virt_agent_sync_task_query(taskId, strlen(taskId), &result);
    EXPECT_EQ(ret, VA_ERROR_MEM_ALLOCATE_FAILED);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_sync_task_query_MemcpyFailed)
{
    char taskId[MEM_TASK_ID_MAX] = "test_task_id";
    async_task_info_c result{};
    MOCKER(memcpy_s).stubs().will(returnValue(1));
    virt_agent_ret_t ret = ubs_virt_agent_sync_task_query(taskId, strlen(taskId), &result);
    EXPECT_EQ(ret, VA_ERROR_MEM_COPY_FAILED);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_sync_task_query_InvokeCallFailed)
{
    char taskId[MEM_TASK_ID_MAX] = "test_task_id";
    async_task_info_c result{};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(1));
    virt_agent_ret_t ret = ubs_virt_agent_sync_task_query(taskId, strlen(taskId), &result);
    EXPECT_EQ(ret, VA_ERROR_BASE);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_sync_task_query_UnpackFailed)
{
    char taskId[MEM_TASK_ID_MAX] = "test_task_id";
    async_task_info_c result{};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    MOCKER(ubse_mem_task_info_query_msg_unpack).stubs().will(returnValue(static_cast<virt_agent_ret_t>(1)));
    virt_agent_ret_t ret = ubs_virt_agent_sync_task_query(taskId, strlen(taskId), &result);
    EXPECT_EQ(ret, VA_ERROR_BASE);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_sync_task_query_Success)
{
    char taskId[MEM_TASK_ID_MAX] = "test_task_id";
    async_task_info_c result{};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    MOCKER(ubse_mem_task_info_query_msg_unpack).stubs().will(returnValue(VA_SUCCESS));
    virt_agent_ret_t ret = ubs_virt_agent_sync_task_query(taskId, strlen(taskId), &result);
    EXPECT_EQ(ret, VA_SUCCESS);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_sync_task_query_SuccessWithEmptyTaskId)
{
    char taskId[MEM_TASK_ID_MAX] = {0};
    async_task_info_c result{};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    MOCKER(ubse_mem_task_info_query_msg_unpack).stubs().will(returnValue(VA_SUCCESS));
    virt_agent_ret_t ret = ubs_virt_agent_sync_task_query(taskId, 1, &result);
    EXPECT_EQ(ret, VA_SUCCESS);
    GlobalMockObject::verify();
}

/* ---------------- node_info_list / vm_info_list / heartbeat ---------------- */

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_node_info_list_WhenParamNull_ReturnsInvalid)
{
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_node_info_list(nullptr), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_node_info_list_WhenInvokeFail_ReturnsBase)
{
    node_info_list_s list{};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(1));
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_node_info_list(&list), VA_ERROR_BASE);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation,
       ubs_virt_agent_mem_fragmentation_node_info_list_WhenDeserializeFail_ReturnsError)
{
    node_info_list_s list{};
    // A successful invoke with an empty response cannot be deserialized.
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_node_info_list(&list), VA_ERROR_DESERIALIZE_FAILED);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_node_info_list_WhenConvertFail_ReturnsBase)
{
    node_info_list_s list{};
    MOCKER(ubse_invoke_call).stubs().will(invoke(StubInvokeNodeInfoList));
    MOCKER(NodeInfoListToCStyle).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_node_info_list(&list), VA_ERROR_BASE);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_node_info_list_Success)
{
    node_info_list_s list{};
    MOCKER(ubse_invoke_call).stubs().will(invoke(StubInvokeNodeInfoList));
    MOCKER(NodeInfoListToCStyle).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_node_info_list(&list), VA_SUCCESS);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_vm_info_list_WhenParamNull_ReturnsInvalid)
{
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_vm_info_list(nullptr), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_vm_info_list_WhenInvokeFail_ReturnsBase)
{
    vm_info_list_s list{};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(1));
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_vm_info_list(&list), VA_ERROR_BASE);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_vm_info_list_WhenDeserializeFail_ReturnsError)
{
    vm_info_list_s list{};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_vm_info_list(&list), VA_ERROR_DESERIALIZE_FAILED);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_vm_info_list_WhenConvertFail_ReturnsBase)
{
    vm_info_list_s list{};
    MOCKER(ubse_invoke_call).stubs().will(invoke(StubInvokeVmInfoList));
    MOCKER(VmNodeInfoListToCStyle).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_vm_info_list(&list), VA_ERROR_BASE);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_vm_info_list_Success)
{
    vm_info_list_s list{};
    MOCKER(ubse_invoke_call).stubs().will(invoke(StubInvokeVmInfoList));
    MOCKER(VmNodeInfoListToCStyle).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_vm_info_list(&list), VA_SUCCESS);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_heartbeat_WhenInvokeFail_ReturnsBase)
{
    MOCKER(ubse_invoke_call).stubs().will(returnValue(1));
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_heartbeat(), VA_ERROR_BASE);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_heartbeat_Success)
{
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_heartbeat(), VA_SUCCESS);
    GlobalMockObject::verify();
}

/* ---------------- mem_borrow ---------------- */

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_WhenParamOrResultNull_ReturnsInvalid)
{
    mem_borrow_param_s param{};
    mem_borrow_result_s result{};
    EXPECT_EQ(ubs_virt_agent_mem_borrow(nullptr, true, &result), VA_ERROR_INVALID_PARAM);
    EXPECT_EQ(ubs_virt_agent_mem_borrow(&param, true, nullptr), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_WhenNodeIdEmpty_ReturnsInvalid)
{
    mem_borrow_param_s param{};
    param.page_size = HUGE_PAGE_SIZE_2M_KB;
    mem_borrow_result_s result{};
    EXPECT_EQ(ubs_virt_agent_mem_borrow(&param, true, &result), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_WhenPageSizeInvalid_ReturnsInvalid)
{
    mem_borrow_param_s param{};
    strcpy_s(param.src_nid, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    param.borrow_size = 0;
    param.page_size = 4096;
    mem_borrow_result_s result{};
    EXPECT_EQ(ubs_virt_agent_mem_borrow(&param, true, &result), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_WhenInvokeFail_ReturnsBase)
{
    mem_borrow_param_s param{};
    strcpy_s(param.src_nid, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    param.page_size = HUGE_PAGE_SIZE_2M_KB;
    mem_borrow_result_s result{};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(1));
    EXPECT_EQ(ubs_virt_agent_mem_borrow(&param, true, &result), VA_ERROR_BASE);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_WhenDeserializeFail_ReturnsError)
{
    mem_borrow_param_s param{};
    strcpy_s(param.src_nid, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    param.page_size = HUGE_PAGE_SIZE_2M_KB;
    mem_borrow_result_s result{};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    EXPECT_EQ(ubs_virt_agent_mem_borrow(&param, true, &result), VA_ERROR_DESERIALIZE_FAILED);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_WhenConvertFail_ReturnsBase)
{
    mem_borrow_param_s param{};
    strcpy_s(param.src_nid, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    param.page_size = HUGE_PAGE_SIZE_2M_KB;
    mem_borrow_result_s result{};
    MOCKER(ubse_invoke_call).stubs().will(invoke(StubInvokeMemBorrowResult));
    MOCKER(BorrowResultToCStyle).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(ubs_virt_agent_mem_borrow(&param, true, &result), VA_ERROR_BASE);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_Success)
{
    mem_borrow_param_s param{};
    strcpy_s(param.src_nid, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    param.page_size = HUGE_PAGE_SIZE_2M_KB;
    mem_borrow_result_s result{};
    MOCKER(ubse_invoke_call).stubs().will(invoke(StubInvokeMemBorrowResult));
    MOCKER(BorrowResultToCStyle).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(ubs_virt_agent_mem_borrow(&param, true, &result), VA_SUCCESS);
    GlobalMockObject::verify();
}

/* ---------------- page_swap_enable ---------------- */

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_page_swap_enable_WhenParamNull_ReturnsInvalid)
{
    EXPECT_EQ(ubs_virt_agent_page_swap_enable(1234, nullptr), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_page_swap_enable_WhenInvokeFail_ReturnsBase)
{
    page_swap_enable_s param{};
    param.page_swap_pairs_len = 0;
    param.page_swap_pairs = nullptr;
    MOCKER(ubse_invoke_call).stubs().will(returnValue(1));
    EXPECT_EQ(ubs_virt_agent_page_swap_enable(1234, &param), VA_ERROR_BASE);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_page_swap_enable_Success)
{
    page_swap_enable_s param{};
    param.page_swap_pairs_len = 0;
    param.page_swap_pairs = nullptr;
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    EXPECT_EQ(ubs_virt_agent_page_swap_enable(1234, &param), VA_SUCCESS);
    GlobalMockObject::verify();
}

/* ---------------- mem_borrow_execute ---------------- */

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_execute_WhenSettingNull_ReturnsInvalid)
{
    mem_borrow_result_c result{};
    EXPECT_EQ(ubs_virt_agent_mem_borrow_execute(nullptr, &result), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_execute_WhenDestSizeExceeds_ReturnsInvalid)
{
    borrow_setting_c setting{};
    strcpy_s(setting.borrow_strategy.src_host_id, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    setting.borrow_strategy.dest_numa_infos_size = MAX_DEST_PARAM_SIZE + 1;
    setting.page_size = HUGE_PAGE_SIZE_2M_KB;
    mem_borrow_result_c result{};
    EXPECT_EQ(ubs_virt_agent_mem_borrow_execute(&setting, &result), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_execute_WhenNumaNumsExceeds_ReturnsInvalid)
{
    borrow_setting_c setting{};
    strcpy_s(setting.borrow_strategy.src_host_id, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    setting.borrow_strategy.dest_numa_infos_size = 1;
    setting.borrow_strategy.dest_numa_infos[0].numa_nums = MAX_DEST_NUMA_NUM + 1;
    setting.page_size = HUGE_PAGE_SIZE_2M_KB;
    mem_borrow_result_c result{};
    EXPECT_EQ(ubs_virt_agent_mem_borrow_execute(&setting, &result), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_execute_WhenPageSizeInvalid_ReturnsInvalid)
{
    borrow_setting_c setting{};
    strcpy_s(setting.borrow_strategy.src_host_id, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    setting.borrow_strategy.dest_numa_infos_size = 0;
    setting.page_size = 4096;
    mem_borrow_result_c result{};
    EXPECT_EQ(ubs_virt_agent_mem_borrow_execute(&setting, &result), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_execute_WhenInvokeFail_ReturnsBase)
{
    borrow_setting_c setting{};
    strcpy_s(setting.borrow_strategy.src_host_id, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    setting.borrow_strategy.dest_numa_infos_size = 0;
    setting.page_size = HUGE_PAGE_SIZE_2M_KB;
    mem_borrow_result_c result{};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(1));
    EXPECT_EQ(ubs_virt_agent_mem_borrow_execute(&setting, &result), VA_ERROR_BASE);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_execute_WhenUnpackFail_ReturnsError)
{
    borrow_setting_c setting{};
    strcpy_s(setting.borrow_strategy.src_host_id, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    setting.borrow_strategy.dest_numa_infos_size = 0;
    setting.page_size = HUGE_PAGE_SIZE_2M_KB;
    mem_borrow_result_c result{};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    MOCKER(ubse_mem_borrow_execute_msg_unpack).stubs().will(returnValue(static_cast<virt_agent_ret_t>(1)));
    EXPECT_EQ(ubs_virt_agent_mem_borrow_execute(&setting, &result), VA_ERROR_DESERIALIZE_FAILED);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_execute_WhenPageSizeZero_UsesDefaultAndSucceeds)
{
    borrow_setting_c setting{};
    strcpy_s(setting.borrow_strategy.src_host_id, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    setting.borrow_strategy.dest_numa_infos_size = 0;
    setting.page_size = 0;
    mem_borrow_result_c result{};
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    MOCKER(ubse_mem_borrow_execute_msg_unpack).stubs().will(returnValue(VA_SUCCESS));
    EXPECT_EQ(ubs_virt_agent_mem_borrow_execute(&setting, &result), VA_SUCCESS);
    GlobalMockObject::verify();
}

/* ---------------- node_anti_affinity ---------------- */

TEST_F(TestLibvirtAgentMemFragmentation,
       ubs_virt_agent_mem_fragmentation_node_anti_affinity_WhenEntryCountZero_ReturnsInvalid)
{
    NodeAntiDictionary dict{};
    dict.entry_count = 0;
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_node_anti_affinity(&dict), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation,
       ubs_virt_agent_mem_fragmentation_node_anti_affinity_WhenEntryCountExceeds_ReturnsInvalid)
{
    NodeAntiDictionary dict{};
    dict.entry_count = MAX_NODE_NUM + 1;
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_node_anti_affinity(&dict), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation,
       ubs_virt_agent_mem_fragmentation_node_anti_affinity_WhenKeyTooLong_ReturnsInvalid)
{
    NodeAntiDictionary dict{};
    dict.entry_count = 1;
    memset(dict.entries[0].key, 'a', VIRT_MEM_MAX_NODE_ID_LENGTH);
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_node_anti_affinity(&dict), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation,
       ubs_virt_agent_mem_fragmentation_node_anti_affinity_WhenValueCountExceeds_ReturnsInvalid)
{
    NodeAntiDictionary dict{};
    dict.entry_count = 1;
    strcpy_s(dict.entries[0].key, VIRT_MEM_MAX_NODE_ID_LENGTH, "k1");
    dict.entries[0].value_count = MAX_NODE_NUM + 1;
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_node_anti_affinity(&dict), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation,
       ubs_virt_agent_mem_fragmentation_node_anti_affinity_WhenValueTooLong_ReturnsInvalid)
{
    NodeAntiDictionary dict{};
    dict.entry_count = 1;
    strcpy_s(dict.entries[0].key, VIRT_MEM_MAX_NODE_ID_LENGTH, "k1");
    dict.entries[0].value_count = 1;
    memset(dict.entries[0].value[0], 'a', VIRT_MEM_MAX_NODE_ID_LENGTH);
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_node_anti_affinity(&dict), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation,
       ubs_virt_agent_mem_fragmentation_node_anti_affinity_WhenSerializeFail_ReturnsCode)
{
    NodeAntiDictionary dict{};
    dict.entry_count = 1;
    strcpy_s(dict.entries[0].key, VIRT_MEM_MAX_NODE_ID_LENGTH, "k1");
    dict.entries[0].value_count = 1;
    strcpy_s(dict.entries[0].value[0], VIRT_MEM_MAX_NODE_ID_LENGTH, "v1");
    MOCKER(serialize_data).stubs().will(returnValue(VA_ERROR_MEM_COPY_FAILED));
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_node_anti_affinity(&dict), VA_ERROR_MEM_COPY_FAILED);
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_fragmentation_node_anti_affinity_Success)
{
    NodeAntiDictionary dict{};
    dict.entry_count = 1;
    strcpy_s(dict.entries[0].key, VIRT_MEM_MAX_NODE_ID_LENGTH, "k1");
    dict.entries[0].value_count = 1;
    strcpy_s(dict.entries[0].value[0], VIRT_MEM_MAX_NODE_ID_LENGTH, "v1");
    MOCKER(serialize_data).stubs().will(returnValue(VA_SUCCESS));
    MOCKER(ubse_invoke_call).stubs().will(returnValue(0));
    EXPECT_EQ(ubs_virt_agent_mem_fragmentation_node_anti_affinity(&dict), VA_SUCCESS);
    GlobalMockObject::verify();
}

/* ---------------- extra invalid-parameter branches ---------------- */

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_borrow_strategy_WhenSrcNidTooLong_ReturnsInvalid)
{
    src_memory_borrow_param srcParam{};
    memset(srcParam.src_nid, 'a', VIRT_MEM_MAX_NODE_ID_LENGTH);
    borrow_strategy_c borrowStrategy{};
    EXPECT_EQ(ubs_virt_agent_mem_borrow_strategy(&srcParam, &borrowStrategy), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_migrate_strategy_WhenVmInfoListSizeZero_ReturnsInvalid)
{
    MemMigrateStrategySrcParam param{};
    strcpy_s(param.borrowInNode, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    param.vmInfoListSize = 0;
    MemMigrateStrategy strategy{};
    EXPECT_EQ(ubs_virt_agent_mem_migrate_strategy(&param, &strategy), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_migrate_strategy_WhenVmInfoListSizeExceeds_ReturnsInvalid)
{
    MemMigrateStrategySrcParam param{};
    strcpy_s(param.borrowInNode, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    param.vmInfoListSize = MAX_VM_NUM + 1;
    MemMigrateStrategy strategy{};
    EXPECT_EQ(ubs_virt_agent_mem_migrate_strategy(&param, &strategy), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_migrate_strategy_WhenBorrowInNodeTooLong_ReturnsInvalid)
{
    MemMigrateStrategySrcParam param{};
    memset(param.borrowInNode, 'a', VIRT_MEM_MAX_NODE_ID_LENGTH);
    param.vmInfoListSize = 1;
    MemMigrateStrategy strategy{};
    EXPECT_EQ(ubs_virt_agent_mem_migrate_strategy(&param, &strategy), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_migrate_execute_WhenVmInfoListSizeZero_ReturnsInvalid)
{
    MemMigrateExecuteSrcParam param{};
    strcpy_s(param.borrowInNode, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    param.vmInfoListSize = 0;
    EXPECT_EQ(ubs_virt_agent_mem_migrate_execute(&param), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_migrate_execute_WhenBorrowIdTooLong_ReturnsInvalid)
{
    MemMigrateExecuteSrcParam param{};
    strcpy_s(param.borrowInNode, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    param.vmInfoListSize = 1;
    param.borrowIdsCount = 1;
    memset(param.borrowIds[0], 'a', MAX_BORROW_ID_LENGTH);
    EXPECT_EQ(ubs_virt_agent_mem_migrate_execute(&param), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_rollback_WhenNodeIdTooLong_ReturnsInvalid)
{
    RollbackSrcParam srcParam{};
    memset(srcParam.node_id, 'a', VIRT_MEM_MAX_NODE_ID_LENGTH);
    srcParam.borrow_id_size = 1;
    strcpy_s(srcParam.borrow_id_list[0], MAX_BORROW_ID_LENGTH, "id1");
    EXPECT_EQ(ubs_virt_agent_mem_rollback(&srcParam), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_rollback_WhenBorrowIdTooLong_ReturnsInvalid)
{
    RollbackSrcParam srcParam{};
    strcpy_s(srcParam.node_id, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    srcParam.borrow_id_size = 1;
    memset(srcParam.borrow_id_list[0], 'a', MAX_BORROW_ID_LENGTH);
    EXPECT_EQ(ubs_virt_agent_mem_rollback(&srcParam), VA_ERROR_INVALID_PARAM);
}

TEST_F(TestLibvirtAgentMemFragmentation, ubs_virt_agent_mem_rollback_WhenBorrowIdSizeExceeds_ReturnsInvalid)
{
    RollbackSrcParam srcParam{};
    strcpy_s(srcParam.node_id, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    srcParam.borrow_id_size = MAX_BORROW_ID_COUNT + 1;
    EXPECT_EQ(ubs_virt_agent_mem_rollback(&srcParam), VA_ERROR_INVALID_PARAM);
}

} // namespace ubse::vm::ut