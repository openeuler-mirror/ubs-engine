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

#include "test_ubs_virt_agent_mem_fragmentation_helper.h"
#include <gmock/gmock-function-mocker.h>
#include <mockcpp/GlobalMockObject.h>
#include <mockcpp/mokc.h>

#include "ubse_ipc_client.h"
#include "mem_fragmentation_msg.h"
#include "mempooling_def.h"
#include "ubs_virt_agent_mem_fragmentation.h"
#include "ubs_virt_agent_mem_fragmentation_helper.h"
#include "vm_serial_util.h"

namespace ubse::vm::ut {
using namespace ::vm;
using namespace ::vm::mempooling;
TestLibvirtAgentMemFragmentationHelper::TestLibvirtAgentMemFragmentationHelper() = default;

void TestLibvirtAgentMemFragmentationHelper::SetUp()
{
    Test::SetUp();
}

void TestLibvirtAgentMemFragmentationHelper::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, ubse_mem_borrow_execute_msg_unpack_fail)
{
    uint8_t* buffer = nullptr;
    uint32_t len = 0;

    mem_borrow_result_c result{};

    virt_agent_ret_t ret = ubse_mem_borrow_execute_msg_unpack(buffer, len, &result);

    EXPECT_EQ(ret, VA_ERROR_DESERIALIZE_FAILED);

    EXPECT_EQ(result.borrow_ids_size, 0);
    EXPECT_EQ(result.present_numa_ids_size, 0);
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, ubse_mem_borrow_execute_msg_unpack_failed)
{
    MemBorrowExecuteResult param{{"1", "2"}, {1, 2}};
    MemFragmentationMemBorrowExecuteOutputMsg msg{param};
    msg.Serialize();

    mem_borrow_result_c result{};
    memset_s(&result, sizeof(result), 0, sizeof(result));

    virt_agent_ret_t ret = ubse_mem_borrow_execute_msg_unpack(msg.SerializedData(), msg.SerializedDataSize(), &result);

    EXPECT_EQ(ret, VA_ERROR_DESERIALIZE_FAILED);
}

VmResult MockDeserialize()
{
    return VM_OK;
}

NodeAntiDictionary CreateTestNodeDict()
{
    NodeAntiDictionary dict;
    dict.entry_count = 2;
    KeyValuePair entry1;
    strcpy_s(entry1.key, VIRT_MEM_MAX_NODE_ID_LENGTH, "key1");
    entry1.value_count = 2;
    strcpy_s(entry1.value[0], VIRT_MEM_MAX_NODE_ID_LENGTH, "value1");
    strcpy_s(entry1.value[1], VIRT_MEM_MAX_NODE_ID_LENGTH, "value2");

    KeyValuePair entry2;
    strcpy_s(entry2.key, VIRT_MEM_MAX_NODE_ID_LENGTH, "key2");
    entry2.value_count = 1;
    strcpy_s(entry2.value[0], VIRT_MEM_MAX_NODE_ID_LENGTH, "value3");
    dict.entries[0] = entry1;
    dict.entries[1] = entry2;

    return dict;
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, allocate_memory_Success)
{
    size_t buffer_size = 1024;
    uint8_t* buffer = allocate_memory(buffer_size);

    EXPECT_NE(buffer, nullptr);
    EXPECT_EQ(buffer_size, sizeof(uint8_t) * buffer_size);

    delete[] buffer;
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, serialize_data_Fail_NullBuffer)
{
    NodeAntiDictionary node_dict = CreateTestNodeDict();
    auto ret = serialize_data(node_dict, nullptr, 0);
    EXPECT_NE(ret, VA_SUCCESS);
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, serialize_data_Success)
{
    NodeAntiDictionary node_dict = CreateTestNodeDict();
    size_t buffer_size = 4096;
    uint8_t* buffer = allocate_memory(buffer_size);

    EXPECT_NE(buffer, nullptr);

    serialize_data(node_dict, buffer, buffer_size);

    uint8_t* ptr = buffer;
    uint32_t entries_count = 0;
    memcpy_s(&entries_count, sizeof(uint32_t), ptr, sizeof(uint32_t));
    EXPECT_EQ(entries_count, node_dict.entry_count);
    ptr += sizeof(uint32_t);

    uint32_t key_length = 0;
    memcpy_s(&key_length, sizeof(uint32_t), ptr, sizeof(uint32_t));
    EXPECT_EQ(key_length, strlen(node_dict.entries[0].key) + 1);
    ptr += sizeof(uint32_t);

    char* key = new char[key_length];
    memcpy_s(key, key_length, ptr, key_length);
    EXPECT_STREQ(key, node_dict.entries[0].key);
    ptr += key_length;

    uint32_t value_count = 0;
    memcpy_s(&value_count, sizeof(uint32_t), ptr, sizeof(uint32_t));
    EXPECT_EQ(value_count, node_dict.entries[0].value_count);
    ptr += sizeof(uint32_t);

    for (size_t j = 0; j < value_count; ++j) {
        uint32_t value_length = 0;
        memcpy_s(&value_length, sizeof(uint32_t), ptr, sizeof(uint32_t));
        ptr += sizeof(uint32_t);

        char* value = new char[value_length];
        memcpy_s(value, value_length, ptr, value_length);
        EXPECT_STREQ(value, node_dict.entries[0].value[j]);
        ptr += value_length;
    }

    delete[] key;
    delete[] buffer;
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, ubse_mem_migrate_strategy_msg_unpack)
{
    MemMigrateStrategy strategy = {0};
    strategy.vmInfoListSize = 2;
    strategy.vmInfoList = new VmMigrateStrategy[strategy.vmInfoListSize];
    strategy.vmInfoList[0].destNumaId = 1;
    strategy.vmInfoList[0].memSize = 2048;
    strategy.vmInfoList[0].pid = 1234;
    strategy.vmInfoList[1].destNumaId = 0;
    strategy.vmInfoList[1].memSize = 4096;
    strategy.vmInfoList[1].pid = 5678;
    strategy.waitingTime = 500;
    MemFragmentationMemMigrateStrategyOutputMsg msg{strategy};
    msg.Serialize();
    MemMigrateStrategy memMigrateStrategy;
    auto ret =
        ubse_mem_migrate_strategy_msg_unpack(msg.SerializedData(), msg.SerializedDataSize(), &memMigrateStrategy);
    EXPECT_EQ(ret, 0);
    free(memMigrateStrategy.vmInfoList);
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, ubse_mem_borrow_strategy_msg_unpack)
{
    borrow_strategy_c borrowStrategyC{};
    borrow_strategy_c outputMsg{};
    MemFragmentationMemBorrowStrategyOutputMsg msg{borrowStrategyC};
    ASSERT_EQ(msg.Serialize(), VM_OK);
    virt_agent_ret_t ret =
        ubse_mem_borrow_strategy_msg_unpack(msg.SerializedData(), msg.SerializedDataSize(), &outputMsg);
    EXPECT_EQ(ret, VA_SUCCESS);
}

/* ---------------- ubse_node_info_unpack ---------------- */

TEST_F(TestLibvirtAgentMemFragmentationHelper, ubse_node_info_unpack_WhenBufferIsNull_ReturnsDeserializeFailed)
{
    numa_info_t* numaInfos = nullptr;
    uint32_t nodeCnt = 0;
    virt_agent_ret_t ret = ubse_node_info_unpack(static_cast<uint8_t*>(nullptr), 0, &numaInfos, &nodeCnt);
    EXPECT_EQ(ret, VA_ERROR_DESERIALIZE_FAILED);
    EXPECT_EQ(nodeCnt, 0u);
    EXPECT_EQ(numaInfos, nullptr);
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, ubse_node_info_unpack_WhenListIsEmpty_ReturnsOk)
{
    MemFragmentationMsg msg{std::vector<NumaInfo>{}};
    ASSERT_EQ(msg.Serialize(), VM_OK);
    numa_info_t* numaInfos = nullptr;
    uint32_t nodeCnt = 1;
    virt_agent_ret_t ret = ubse_node_info_unpack(msg.SerializedData(), msg.SerializedDataSize(), &numaInfos, &nodeCnt);
    EXPECT_EQ(ret, VA_SUCCESS);
    EXPECT_EQ(nodeCnt, 0u);
    EXPECT_EQ(numaInfos, nullptr);
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, ubse_node_info_unpack_WhenHasEntry_CopiesFields)
{
    NumaMetaData metaData;
    metaData.nodeId = "node0";
    metaData.hostName = "host0";
    metaData.numaId = 1;
    metaData.socketId = 0;
    metaData.isLocal = true;
    metaData.memTotal = 1000;
    metaData.memFree = 400;
    metaData.numaPageInfo[2048] = NumaPageData{2048, 10, 5};
    MemFragmentationMsg msg{std::vector<NumaInfo>{NumaInfo{123, metaData}}};
    ASSERT_EQ(msg.Serialize(), VM_OK);

    numa_info_t* numaInfos = nullptr;
    uint32_t nodeCnt = 0;
    virt_agent_ret_t ret = ubse_node_info_unpack(msg.SerializedData(), msg.SerializedDataSize(), &numaInfos, &nodeCnt);
    ASSERT_EQ(ret, VA_SUCCESS);
    ASSERT_EQ(nodeCnt, 1u);
    ASSERT_NE(numaInfos, nullptr);
    EXPECT_STREQ(numaInfos[0].node_id, "node0");
    EXPECT_STREQ(numaInfos[0].host_name, "host0");
    EXPECT_EQ(numaInfos[0].numa_id, 1);
    EXPECT_EQ(numaInfos[0].is_local, 1);
    EXPECT_EQ(numaInfos[0].mem_total, 1000u);
    EXPECT_EQ(numaInfos[0].mem_free, 400u);
    ASSERT_EQ(numaInfos[0].numaPageInfoCount, 1u);
    ASSERT_NE(numaInfos[0].huge_page_data, nullptr);
    EXPECT_EQ(numaInfos[0].huge_page_data[0].pageSize, 2048u);
    free(numaInfos[0].huge_page_data);
    free(numaInfos);
}

/* ---------------- ubse_vm_info_unpack ---------------- */

TEST_F(TestLibvirtAgentMemFragmentationHelper, ubse_vm_info_unpack_WhenBufferIsNull_ReturnsDeserializeFailed)
{
    vm_domain_info_t* vmInfos = nullptr;
    uint32_t nodeCnt = 0;
    virt_agent_ret_t ret = ubse_vm_info_unpack(static_cast<uint8_t*>(nullptr), 0, &vmInfos, &nodeCnt);
    EXPECT_EQ(ret, VA_ERROR_DESERIALIZE_FAILED);
    EXPECT_EQ(nodeCnt, 0u);
    EXPECT_EQ(vmInfos, nullptr);
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, ubse_vm_info_unpack_WhenListIsEmpty_ReturnsOk)
{
    MemFragmentationVmInfoMsg msg{std::vector<VmDomainInfo>{}};
    ASSERT_EQ(msg.Serialize(), VM_OK);
    vm_domain_info_t* vmInfos = nullptr;
    uint32_t nodeCnt = 1;
    virt_agent_ret_t ret = ubse_vm_info_unpack(msg.SerializedData(), msg.SerializedDataSize(), &vmInfos, &nodeCnt);
    EXPECT_EQ(ret, VA_SUCCESS);
    EXPECT_EQ(nodeCnt, 0u);
    EXPECT_EQ(vmInfos, nullptr);
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, ubse_vm_info_unpack_WhenHasEntry_CopiesFields)
{
    VmDomainInfo vmInfo;
    vmInfo.metaData.nodeId = "n1";
    vmInfo.metaData.hostName = "h1";
    vmInfo.metaData.uuid = "uuid1";
    vmInfo.metaData.name = "vm1";
    vmInfo.metaData.state = "running";
    vmInfo.metaData.maxMem = 2048;
    vmInfo.metaData.pid = 1234;
    vmInfo.numaInfo[0] = VmDomainNumaInfo{0, 2048, 1024, 0, true};
    vmInfo.timestamp = 7;
    MemFragmentationVmInfoMsg msg{std::vector<VmDomainInfo>{vmInfo}};
    ASSERT_EQ(msg.Serialize(), VM_OK);

    vm_domain_info_t* vmInfos = nullptr;
    uint32_t nodeCnt = 0;
    virt_agent_ret_t ret = ubse_vm_info_unpack(msg.SerializedData(), msg.SerializedDataSize(), &vmInfos, &nodeCnt);
    ASSERT_EQ(ret, VA_SUCCESS);
    ASSERT_EQ(nodeCnt, 1u);
    ASSERT_NE(vmInfos, nullptr);
    EXPECT_STREQ(vmInfos[0].metadata.nodeId, "n1");
    EXPECT_STREQ(vmInfos[0].metadata.hostName, "h1");
    EXPECT_EQ(vmInfos[0].metadata.pid, 1234);
    EXPECT_EQ(vmInfos[0].timestamp, 7);
    ASSERT_EQ(vmInfos[0].numaInfoCount, 1u);
    ASSERT_NE(vmInfos[0].numaInfo, nullptr);
    EXPECT_EQ(vmInfos[0].numaInfo[0].pageSize, 2048u);
    EXPECT_TRUE(vmInfos[0].numaInfo[0].isLocal);
    free(vmInfos[0].numaInfo);
    free(vmInfos);
}

/* ---------------- GetNodeAntiDictionarySerializedSize ---------------- */

TEST_F(TestLibvirtAgentMemFragmentationHelper, GetNodeAntiDictionarySerializedSize_ComputesExpectedSize)
{
    NodeAntiDictionary dict = CreateTestNodeDict();
    // 4 (entry count) + [4 + 5 ("key1\0")] + 4 + [4 + 7 ("value1\0") + 4 + 7 ("value2\0")]
    // + [4 + 5 ("key2\0")] + 4 + [4 + 7 ("value3\0")] = 63
    EXPECT_EQ(GetNodeAntiDictionarySerializedSize(dict), 63u);
}

/* ---------------- BorrowParamFromCStyle ---------------- */

TEST_F(TestLibvirtAgentMemFragmentationHelper, BorrowParamFromCStyle_WhenSrcIsNull_ReturnsError)
{
    BorrowParam borrowParam;
    EXPECT_EQ(BorrowParamFromCStyle(nullptr, borrowParam), VM_ERROR);
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, BorrowParamFromCStyle_WhenNumaLenExceeds_ReturnsInvalidParam)
{
    mem_fragmentation::mem_borrow_param_s src{};
    src.numa_len = MAX_NUMA_NUM + 1;
    BorrowParam borrowParam;
    EXPECT_EQ(BorrowParamFromCStyle(&src, borrowParam), VM_INVALID_PARAM_ERROR);
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, BorrowParamFromCStyle_WhenNodeIdEmpty_ReturnsError)
{
    mem_fragmentation::mem_borrow_param_s src{};
    src.numa_len = 0;
    BorrowParam borrowParam;
    EXPECT_EQ(BorrowParamFromCStyle(&src, borrowParam), VM_ERROR);
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, BorrowParamFromCStyle_WhenBorrowSizeZero_ReturnsOkWithoutNuma)
{
    mem_fragmentation::mem_borrow_param_s src{};
    strcpy_s(src.src_nid, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    src.borrow_size = 0;
    src.page_size = HUGE_PAGE_SIZE_2M_KB;
    BorrowParam borrowParam;
    EXPECT_EQ(BorrowParamFromCStyle(&src, borrowParam), VM_OK);
    EXPECT_EQ(borrowParam.nodeId, "node0");
    EXPECT_EQ(borrowParam.borrowSize, 0u);
    EXPECT_EQ(borrowParam.pageSize, HUGE_PAGE_SIZE_2M_KB);
    EXPECT_TRUE(borrowParam.numaMetaInfos.empty());
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, BorrowParamFromCStyle_WhenHasNuma_CopiesNumaMetaInfos)
{
    numa_meta_info_s numaMetaInfos[2];
    numaMetaInfos[0].numa_id = 0;
    numaMetaInfos[1].numa_id = 1;
    mem_fragmentation::mem_borrow_param_s src{};
    strcpy_s(src.src_nid, VIRT_MEM_MAX_NODE_ID_LENGTH, "node0");
    src.numa_len = 2;
    src.numa_meta_infos = numaMetaInfos;
    src.borrow_size = 1024;
    src.page_size = HUGE_PAGE_SIZE_1G_KB;
    BorrowParam borrowParam;
    ASSERT_EQ(BorrowParamFromCStyle(&src, borrowParam), VM_OK);
    ASSERT_EQ(borrowParam.numaMetaInfos.size(), 2u);
    EXPECT_EQ(borrowParam.numaMetaInfos[0].numaId, 0);
    EXPECT_EQ(borrowParam.numaMetaInfos[1].numaId, 1);
    EXPECT_EQ(borrowParam.borrowSize, 1024u);
    EXPECT_EQ(borrowParam.pageSize, HUGE_PAGE_SIZE_1G_KB);
}

/* ---------------- BorrowResultToCStyle ---------------- */

TEST_F(TestLibvirtAgentMemFragmentationHelper, BorrowResultToCStyle_WhenEmpty_SetsNullList)
{
    mem_borrow_result_s result{};
    result.mem_borrow_result_list_len = 1;
    ASSERT_EQ(BorrowResultToCStyle({}, result), VM_OK);
    EXPECT_EQ(result.mem_borrow_result_list_len, 0u);
    EXPECT_EQ(result.mem_borrow_result_list, nullptr);
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, BorrowResultToCStyle_WhenHasEntry_CopiesResults)
{
    mem_borrow_result_c entry{};
    entry.borrow_ids_size = 1;
    strcpy_s(entry.borrow_ids_ptr[0], MAX_BORROW_ID_LENGTH, "id1");
    entry.present_numa_ids_size = 1;
    entry.present_numa_ids_ptr[0] = 3;
    mem_borrow_result_s result{};
    ASSERT_EQ(BorrowResultToCStyle({entry}, result), VM_OK);
    ASSERT_EQ(result.mem_borrow_result_list_len, 1u);
    ASSERT_NE(result.mem_borrow_result_list, nullptr);
    EXPECT_EQ(result.mem_borrow_result_list[0].borrow_ids_size, 1u);
    EXPECT_STREQ(result.mem_borrow_result_list[0].borrow_ids_ptr[0], "id1");
    EXPECT_EQ(result.mem_borrow_result_list[0].present_numa_ids_ptr[0], 3);
    free(result.mem_borrow_result_list);
}

/* ---------------- PageSwapEnableFromCStyle ---------------- */

TEST_F(TestLibvirtAgentMemFragmentationHelper, PageSwapEnableFromCStyle_WhenSrcIsNull_ReturnsError)
{
    std::vector<mem_fragmentation::PageSwapPair> pageSwapPairs;
    EXPECT_EQ(PageSwapEnableFromCStyle(nullptr, pageSwapPairs), VM_ERROR);
    EXPECT_TRUE(pageSwapPairs.empty());
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, PageSwapEnableFromCStyle_WhenHasQuotas_CopiesQuotas)
{
    numa_quota_s localQuotas[1] = {{0, 100}};
    numa_quota_s remoteQuotas[1] = {{1, 200}};
    page_swap_pair_s pair{};
    pair.local_numas = localQuotas;
    pair.local_numa_len = 1;
    pair.remote_numas = remoteQuotas;
    pair.remote_numa_len = 1;
    page_swap_enable_s src{};
    src.page_swap_pairs = &pair;
    src.page_swap_pairs_len = 1;

    std::vector<mem_fragmentation::PageSwapPair> pageSwapPairs;
    ASSERT_EQ(PageSwapEnableFromCStyle(&src, pageSwapPairs), VM_OK);
    ASSERT_EQ(pageSwapPairs.size(), 1u);
    ASSERT_EQ(pageSwapPairs[0].localNumaQuotas.size(), 1u);
    EXPECT_EQ(pageSwapPairs[0].localNumaQuotas[0].numaId, 0u);
    EXPECT_EQ(pageSwapPairs[0].localNumaQuotas[0].quota, 100u);
    ASSERT_EQ(pageSwapPairs[0].remoteNumaQuotas.size(), 1u);
    EXPECT_EQ(pageSwapPairs[0].remoteNumaQuotas[0].numaId, 1u);
    EXPECT_EQ(pageSwapPairs[0].remoteNumaQuotas[0].quota, 200u);
}

/* ---------------- NodeInfoListToCStyle ---------------- */

TEST_F(TestLibvirtAgentMemFragmentationHelper, NodeInfoListToCStyle_WhenEmpty_SetsNullInfos)
{
    node_info_list_s list{};
    list.node_len = 1;
    ASSERT_EQ(NodeInfoListToCStyle({}, list), VM_OK);
    EXPECT_EQ(list.node_len, 0u);
    EXPECT_EQ(list.node_infos, nullptr);
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, NodeInfoListToCStyle_WhenNodeCountExceeds_ReturnsError)
{
    std::vector<NodeInfo> nodeInfoList(MAX_NODE_NUM + 1);
    node_info_list_s list{};
    ASSERT_EQ(NodeInfoListToCStyle(nodeInfoList, list), VM_ERROR);
    EXPECT_EQ(list.node_len, 0u);
    EXPECT_EQ(list.node_infos, nullptr);
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, NodeInfoListToCStyle_WhenHasNode_CopiesFields)
{
    NumaMetaData metaData;
    metaData.nodeId = "n0";
    metaData.hostName = "h0";
    metaData.numaId = 0;
    metaData.socketId = 0;
    metaData.isLocal = true;
    metaData.memTotal = 1000;
    metaData.memFree = 200;
    NodeInfo nodeInfo;
    nodeInfo.nodeId = "node0";
    nodeInfo.numaInfos.push_back(NumaInfo{5, metaData});
    nodeInfo.isCurrent = true;
    nodeInfo.isMaster = false;
    nodeInfo.podId = "pod0";

    node_info_list_s list{};
    ASSERT_EQ(NodeInfoListToCStyle({nodeInfo}, list), VM_OK);
    ASSERT_EQ(list.node_len, 1u);
    ASSERT_NE(list.node_infos, nullptr);
    EXPECT_STREQ(list.node_infos[0].node_id, "node0");
    EXPECT_TRUE(list.node_infos[0].is_current);
    EXPECT_FALSE(list.node_infos[0].is_master);
    ASSERT_NE(list.node_infos[0].pod_id, nullptr);
    EXPECT_STREQ(list.node_infos[0].pod_id, "pod0");
    EXPECT_EQ(list.node_infos[0].pod_id_len, 4u);
    ASSERT_EQ(list.node_infos[0].numa_len, 1u);
    ASSERT_NE(list.node_infos[0].numa_infos, nullptr);
    EXPECT_EQ(list.node_infos[0].numa_infos[0].numa_id, 0);
    EXPECT_EQ(list.node_infos[0].numa_infos[0].mem_total, 1000u);
    free(list.node_infos[0].numa_infos[0].huge_page_data);
    free(list.node_infos[0].numa_infos);
    free(list.node_infos[0].pod_id);
    free(list.node_infos);
}

/* ---------------- VmNodeInfoListToCStyle ---------------- */

TEST_F(TestLibvirtAgentMemFragmentationHelper, VmNodeInfoListToCStyle_WhenEmpty_SetsNullInfos)
{
    vm_info_list_s list{};
    list.node_len = 1;
    ASSERT_EQ(VmNodeInfoListToCStyle({}, list), VM_OK);
    EXPECT_EQ(list.node_len, 0u);
    EXPECT_EQ(list.vm_node_infos, nullptr);
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, VmNodeInfoListToCStyle_WhenNodeCountExceeds_ReturnsError)
{
    std::vector<VmNodeInfo> vmNodeInfoList(MAX_NODE_NUM + 1);
    vm_info_list_s list{};
    ASSERT_EQ(VmNodeInfoListToCStyle(vmNodeInfoList, list), VM_ERROR);
    EXPECT_EQ(list.node_len, 0u);
    EXPECT_EQ(list.vm_node_infos, nullptr);
}

TEST_F(TestLibvirtAgentMemFragmentationHelper, VmNodeInfoListToCStyle_WhenHasNode_CopiesFields)
{
    VmDomainInfo vmInfo;
    vmInfo.metaData.nodeId = "n0";
    vmInfo.metaData.hostName = "h0";
    vmInfo.metaData.uuid = "uuid0";
    vmInfo.metaData.name = "vm0";
    vmInfo.metaData.state = "running";
    vmInfo.metaData.maxMem = 2048;
    vmInfo.metaData.pid = 1234;
    vmInfo.numaInfo[0] = VmDomainNumaInfo{0, 2048, 512, 0, true};
    vmInfo.timestamp = 9;

    VmNodeInfo vmNodeInfo;
    vmNodeInfo.nodeId = "node0";
    vmNodeInfo.vmInfos.push_back(vmInfo);
    vmNodeInfo.isCurrent = true;
    vmNodeInfo.isMaster = true;
    vmNodeInfo.podId = "pod1";

    vm_info_list_s list{};
    ASSERT_EQ(VmNodeInfoListToCStyle({vmNodeInfo}, list), VM_OK);
    ASSERT_EQ(list.node_len, 1u);
    ASSERT_NE(list.vm_node_infos, nullptr);
    EXPECT_STREQ(list.vm_node_infos[0].node_id, "node0");
    EXPECT_TRUE(list.vm_node_infos[0].is_current);
    EXPECT_TRUE(list.vm_node_infos[0].is_master);
    ASSERT_NE(list.vm_node_infos[0].pod_id, nullptr);
    EXPECT_STREQ(list.vm_node_infos[0].pod_id, "pod1");
    ASSERT_EQ(list.vm_node_infos[0].vm_len, 1u);
    ASSERT_NE(list.vm_node_infos[0].vm_infos, nullptr);
    EXPECT_STREQ(list.vm_node_infos[0].vm_infos[0].metadata.nodeId, "n0");
    EXPECT_EQ(list.vm_node_infos[0].vm_infos[0].metadata.pid, 1234);
    ASSERT_EQ(list.vm_node_infos[0].vm_infos[0].numaInfoCount, 1u);
    EXPECT_EQ(list.vm_node_infos[0].vm_infos[0].numaInfo[0].pageSize, 2048u);
    free(list.vm_node_infos[0].vm_infos[0].numaInfo);
    free(list.vm_node_infos[0].vm_infos);
    free(list.vm_node_infos[0].pod_id);
    free(list.vm_node_infos);
}

} // namespace ubse::vm::ut