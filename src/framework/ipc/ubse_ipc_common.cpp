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

#include "ubse_ipc_common.h"

namespace {
// 审计用(moduleCode, opCode) -> 接口名映射表: 与ubse_ipc_common.h中的操作码定义一一对应, 新增操作码时需同步维护
struct UbseIpcApiNameEntry {
    uint16_t moduleCode;
    uint16_t opCode;
    const char* name;
};

constexpr UbseIpcApiNameEntry UBSE_IPC_API_NAME_TABLE[] = {
    {UBSE_MEM, UBSE_MEM_FD_CREATE, "mem.fd_create"},
    {UBSE_MEM, UBSE_MEM_FD_WITH_LEND_INFO, "mem.fd_with_lend_info"},
    {UBSE_MEM, UBSE_MEM_FD_CREATE_WITH_CANDIDATE, "mem.fd_create_with_candidate"},
    {UBSE_MEM, UBSE_MEM_FD_PERMISSION, "mem.fd_permission"},
    {UBSE_MEM, UBSE_MEM_FD_GET, "mem.fd_get"},
    {UBSE_MEM, UBSE_MEM_FD_LIST, "mem.fd_list"},
    {UBSE_MEM, UBSE_MEM_FD_DELETE, "mem.fd_delete"},
    {UBSE_MEM, UBSE_MEM_FD_GET_MEM_ID_BY_IMPORT, "mem.fd_get_mem_id_by_import"},
    {UBSE_MEM, UBSE_MEM_NUMA_CREATE, "mem.numa_create"},
    {UBSE_MEM, UBSE_MEM_NUMA_WITH_LEND_INFO, "mem.numa_with_lend_info"},
    {UBSE_MEM, UBSE_MEM_NUMA_CREATE_WITH_CANDIDATE, "mem.numa_create_with_candidate"},
    {UBSE_MEM, UBSE_MEM_NUMA_GET, "mem.numa_get"},
    {UBSE_MEM, UBSE_MEM_NUMA_LIST, "mem.numa_list"},
    {UBSE_MEM, UBSE_MEM_NUMA_DELETE, "mem.numa_delete"},
    {UBSE_MEM, UBSE_MEM_NUMA_GET_MEM_ID_BY_IMPORT, "mem.numa_get_mem_id_by_import"},
    {UBSE_MEM, UBSE_MEM_SHM_CREATE, "mem.shm_create"},
    {UBSE_MEM, UBSE_MEM_SHM_ATTACH, "mem.shm_attach"},
    {UBSE_MEM, UBSE_MEM_SHM_GET, "mem.shm_get"},
    {UBSE_MEM, UBSE_MEM_SHM_LIST, "mem.shm_list"},
    {UBSE_MEM, UBSE_MEM_SHM_DETACH, "mem.shm_detach"},
    {UBSE_MEM, UBSE_MEM_SHM_DELETE, "mem.shm_delete"},
    {UBSE_MEM, UBSE_MEM_SHM_MEMID_STATUS_GET, "mem.shm_memid_status_get"},
    {UBSE_MEM, UBSE_MEM_SHM_CREATE_WITH_AFFINITY, "mem.shm_create_with_affinity"},
    {UBSE_MEM, UBSE_MEM_SHM_LIST_WITH_PREFIX, "mem.shm_list_with_prefix"},
    {UBSE_MEM, UBSE_MEM_SHM_CREATE_WITH_LENDER, "mem.shm_create_with_lender"},
    {UBSE_MEM, UBSE_MEM_SHM_GET_MEM_ID_BY_IMPORT, "mem.shm_get_mem_id_by_import"},
    {UBSE_MEM, UBSE_MEM_SHM_MIGRATE, "mem.shm_migrate"},
    {UBSE_MEM, UBSE_MEM_SHM_MIGRATE_GET, "mem.shm_migrate_get"},
    {UBSE_MEM, UBSE_MEM_SHM_MIGRATE_CANCEL, "mem.shm_migrate_cancel"},
    {UBSE_MEM, UBSE_MEM_CLI_NODE_BORROW, "mem.cli_node_borrow"},
    {UBSE_MEM, UBSE_MEM_CLI_NODE_LEND, "mem.cli_node_lend"},
    {UBSE_MEM, UBSE_MEM_CLI_BORROW_DETAIL_DEBT_PARTIAL_FETCH, "mem.cli_borrow_detail_debt_partial_fetch"},
    {UBSE_MEM, UBSE_MEM_CLI_CHECK_STATUS, "mem.cli_check_status"},
    {UBSE_MEM, UBSE_MEM_CLI_CONFIG, "mem.cli_config"},
    {UBSE_MEM, UBSE_MEM_CLI_NUMA_STATUS, "mem.cli_numa_status"},
    {UBSE_MEM, UBSE_MEM_CLI_DELETE_MEMORY, "mem.cli_delete_memory"},
    {UBSE_MEM, UBSE_MEM_CLI_NUMA_STATE_QUERY, "mem.cli_numa_state_query"},
    {UBSE_MEM, UBSE_MEM_CLI_NUMA_CREATE, "mem.cli_numa_create"},
    {UBSE_MEM, UBSE_MEM_CLI_NUMA_INFO_GET_BY_NAME, "mem.cli_numa_info_get_by_name"},
    {UBSE_MEM, UBSE_MEM_CLI_FD_CREATE, "mem.cli_fd_create"},
    {UBSE_MEM, UBSE_MEM_CLI_FD_INFO_GET_BY_NAME, "mem.cli_fd_info_get_by_name"},
    {UBSE_MEM, UBSE_MEM_CLI_SHM_CREATE, "mem.cli_shm_create"},
    {UBSE_MEM, UBSE_MEM_CLI_SHM_INFO_GET_BY_NAME, "mem.cli_shm_info_get_by_name"},
    {UBSE_MEM, UBSE_MEM_CLI_SHM_ATTACH, "mem.cli_shm_attach"},
    {UBSE_MEM, UBSE_MEM_CLI_SHM_DETACH, "mem.cli_shm_detach"},
    {UBSE_MEM, UBSE_MEM_CLI_MEMORY_DELETE_BY_NAME_TYPE, "mem.cli_memory_delete_by_name_type"},
    {UBSE_MEM, UBSE_MEM_CLI_PROC_MEM_SET, "mem.cli_proc_mem_set"},
    {UBSE_MEM, UBSE_MEM_CLI_PROC_MEM_REMOVE, "mem.cli_proc_mem_remove"},
    {UBSE_MEM, UBSE_MEM_CLI_PROC_MEM_DISPLAY_CONFIG, "mem.cli_proc_mem_display_config"},
    {UBSE_MEM, UBSE_MEM_CLI_PROC_MEM_DISPLAY_DETAIL, "mem.cli_proc_mem_display_detail"},
    {UBSE_ELECTION, UBSE_ELECTION_QUERY_NODE_ID, "election.query_node_id"},
    {UBSE_NODE, UBSE_NODE_LIST, "node.list"},
    {UBSE_NODE, UBSE_NODE_CPU_TOPO_LIST, "node.cpu_topo_list"},
    {UBSE_NODE, UBSE_NODE_NUMA_MEM_GET, "node.numa_mem_get"},
    {UBSE_NODE, UBSE_NODE_GET, "node.get"},
    {UBSE_NODE, UBSE_NODE_CLI_NODE_INFO, "node.cli_node_info"},
    {UBSE_NODE, UBSE_NODE_CLI_CPU_TOPO_LIST, "node.cli_cpu_topo_list"},
    {UBSE_NODE, UBSE_CLUSTER_INFO, "node.cluster_info"},
    {UBSE_LONG_LINK_REGISTER, UBSE_LONGLINK_FAULT_SHM, "longlink.fault_shm"},
    {UBSE_LONG_LINK_REGISTER, UBSE_LONGLINK_FAULT_FD, "longlink.fault_fd"},
    {UBSE_LONG_LINK_REGISTER, UBSE_LONGLINK_FAULT_NUMA, "longlink.fault_numa"},
    {UBSE_URMA, UBSE_URMA_QOS_CREATE, "urma.qos_create"},
    {UBSE_URMA, UBSE_URMA_QOS_DELETE, "urma.qos_delete"},
    {UBSE_URMA, UBSE_URMA_CLI_QOS_GET, "urma.cli_qos_get"},
    {UBSE_URMA, UBSE_URMA_DEV_GET, "urma.dev_get"},
    {UBSE_URMA, UBSE_URMA_DEV_ALLOC, "urma.dev_alloc"},
    {UBSE_URMA, UBSE_URMA_DEV_FREE, "urma.dev_free"},
    {UBSE_URMA, UBSE_URMA_CLI_DEV_GET, "urma.cli_dev_get"},
    {UBSE_URMA, UBSE_URMA_CLI_QOS_CREATE, "urma.cli_qos_create"},
    {UBSE_URMA, UBSE_URMA_CLI_QOS_DELETE, "urma.cli_qos_delete"},
    {UBSE_URMA, UBSE_URMA_QOS_GET, "urma.qos_get"},
    {UBSE_NPU, UBSE_NPU_TEST, "npu.test"},
    {UBSE_NPU, UBSE_NPU_GET_HOST_DEVICES, "npu.get_host_devices"},
    {UBSE_NPU, UBSE_NPU_ALLOC_UB_DEVICES, "npu.alloc_ub_devices"},
    {UBSE_NPU, UBSE_NPU_FREE_UB_DEVICES, "npu.free_ub_devices"},
    {UBSE_NPU, UBSE_NPU_QUERY_UBA_TID_SIZE, "npu.query_uba_tid_size"},
    {UBSE_NPU, UBSE_NPU_QUERY_PRODUCT_TYPE, "npu.query_product_type"},
    {UBSE_AUDIT, UBSE_AUDIT_REPORT, "audit.report"},
};
} // namespace

const char* UbseIpcApiName(uint16_t moduleCode, uint16_t opCode)
{
    for (const auto& entry : UBSE_IPC_API_NAME_TABLE) {
        if (entry.moduleCode == moduleCode && entry.opCode == opCode) {
            return entry.name;
        }
    }
    return "unknown";
}
