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

#ifndef IT_SDK_CLIENT_H
#define IT_SDK_CLIENT_H

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>

#include "ubse_common_def.h"
#include "ubse_error.h"
#include "ubs_engine.h"
#include "ubs_engine_mem.h"
#include "ubs_engine_npu.h"
#include "ubs_engine_topo.h"
#include "ubs_engine_urma.h"
#include "ubs_error.h"

namespace ubse::it::infra {

using ubse::common::def::UbseResult;

/**
 * @brief SDK client wrapper for IT testing.
 *
 * Wraps the real SDK C API (ubs_engine_client_initialize/finalize, etc.)
 * with per-node UDS path management. Calls real daemon, NOT mocks.
 *
 * CLI-related queries (GetRole, GetMasterNodeId, etc.) have been moved
 * to ItCliInvoker, which is now owned by ItNode (not by this class).
 * Use ItNode::GetCliInvoker() or ItCluster::GetCliInvoker(nodeId).
 */
class ItSdkClient {
public:
    explicit ItSdkClient(const std::string& udsPath, const std::string& logDir = "");

    ~ItSdkClient();

    UbseResult Initialize();
    void Finalize();
    bool IsInitialized() const;

    // --- Topo APIs ---
    int32_t TopoNodeList(ubs_topo_node_t** nodeList, uint32_t* nodeCnt);
    int32_t TopoNodeLocalGet(ubs_topo_node_t* node);
    int32_t TopoLinkList(ubs_topo_link_t** cpuLinks, uint32_t* cpuLinkCnt);

    // --- Mem FD APIs ---
    int32_t MemFdCreate(const char* name, uint64_t size, const ubs_mem_fd_owner_t* owner, mode_t mode,
                        ubs_mem_distance_t distance, ubs_mem_fd_desc_t* fdDesc);
    int32_t MemFdCreateWithLender(const char* name, const ubs_mem_fd_owner_t* owner, mode_t mode,
                                  const ubs_mem_lender_t* lender, uint32_t lender_cnt, ubs_mem_fd_desc_t* fd_desc);
    int32_t MemFdGet(const char* name, ubs_mem_fd_desc_t* fdDesc);
    int32_t MemFdDelete(const char* name);
    int32_t MemFdList(ubs_mem_fd_desc_t** fdDescs, uint32_t* fdDescCnt);
    int32_t MemNumastatGet(uint32_t slotId, ubs_mem_numastat_t** numaMems, uint32_t* numaMemCnt);

    // --- Mem NUMA APIs ---
    int32_t MemNumaCreate(const char* name, uint64_t size, ubs_mem_distance_t distance, ubs_mem_numa_desc_t* numaDesc);
    int32_t MemNumaCreateWithLender(const char* name, const ubs_mem_lender_t* lender, uint32_t lender_cnt,
                                    ubs_mem_numa_desc_t* numa_desc);
    int32_t MemNumaGet(const char* name, ubs_mem_numa_desc_t* numaDesc);
    int32_t MemNumaDelete(const char* name);

    // --- Mem SHM APIs ---
    int32_t MemShmCreate(const char* name, uint64_t size, uint8_t usrInfo[32], uint64_t flag,
                         const ubs_mem_nodes_t* region, const ubs_mem_nodes_t* provider);
    int32_t MemShmCreateWithLender(const char* name, uint8_t usr_info[UBS_MEM_MAX_USR_INFO_LEN], uint64_t flag,
                                   const ubs_mem_nodes_t* region, const ubs_mem_lender_t* lender);
    int32_t MemShmCreateWithAffinity(const char* name, uint64_t size, uint64_t affinity, uint8_t usrInfo[32],
                                     uint64_t flag, const ubs_mem_nodes_t* region, const ubs_mem_nodes_t* provider);
    int32_t MemShmAttach(const char* name, const ubs_mem_fd_owner_t* owner, mode_t mode, ubs_mem_shm_desc_t** shmDesc);
    int32_t MemShmDetach(const char* name);
    int32_t MemShmDelete(const char* name);
    int32_t MemShmGet(const char* name, ubs_mem_shm_desc_t** shmDesc);
    int32_t MemShmMigrate(const char* name, uint32_t targetSlotId);
    int32_t MemShmMigrateGet(const char* name, ubs_mem_shm_migrate_desc_t** desc);
    int32_t MemShmMigrateCancel(const char* name);
    int32_t MemShmList(ubs_mem_shm_desc_t** shmDescs, uint32_t* shmDescCnt);
    // --- NPU APIs ---
    int32_t NpuDeviceListQuery(ubs_ub_devices_list_t* deviceList);
    int32_t NpuDeviceAlloc(ubs_ub_alloc_devices_info_t* allocInfo, uint8_t* newBusInstanceGuid,
                           ubs_ub_devices_list_t* deviceList);
    int32_t NpuDeviceFree(ubs_ub_alloc_devices_info_t* allocInfo);
    void NpuDeviceListFree(ubs_ub_devices_list_t* deviceList);
    int32_t UbaTidSizeQuery(uint8_t* busInstanceGuid, uint32_t* tid, uint64_t* uba, uint64_t* size);

    // --- URMA QoS APIs ---
    int32_t UrmaQosCreate(const ubs_urma_qos_config_t* configs, uint32_t count);
    int32_t UrmaQosDelete();
    int32_t UrmaQosGet(ubs_urma_qos_config_t** configs, uint32_t* count);

    const std::string& GetUdsPath() const;
    const std::string& GetLogDir() const;

private:
    int32_t InvokeSdk(const std::function<int32_t()>& operation);
    static std::mutex sdkMutex_;

    std::string udsPath_;
    std::string logDir_;
    std::atomic_bool initialized_{false};
};

} // namespace ubse::it::infra

#endif // IT_SDK_CLIENT_H
