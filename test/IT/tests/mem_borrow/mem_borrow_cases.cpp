/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2026-2026. All rights reserved.
 * ubs-engine is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#include "mem_borrow_cases.h"

#include <gtest/gtest.h>

#include <sys/mman.h>
#include <unistd.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include "ubse_common_def.h"
#include "it_addr_cmd_helper.h"
#include "it_assertion.h"
#include "it_console_log.h"
#include "it_lcne_client.h"
#include "it_sdk_client.h"
#include "it_string_util.h"
#include "it_wait_helper.h"
#include "ubs_engine.h"
#include "ubs_engine_mem.h"
#include "ubs_error.h"

namespace ubse::it::tests::mem_borrow {

namespace {

// 服务端按 nodeId 解析 lender/candidate 的节点标识，CLOS 组网下 slot_id 与 nodeId 不同源，
// 因此统一取节点的 nodeId 数值填充这些字段。
uint32_t NodeIdOf(ubse::it::infra::ItCluster& cluster, const std::string& nodeId)
{
    return static_cast<uint32_t>(std::stoul(cluster.GetNode(nodeId).GetSpec().nodeId));
}

// 服务端节点块大小（IT mock 节点 blockSize=128MB）；NUMA desc 不含 unit_size，按该粒度取整
constexpr uint64_t blockSize = 128ULL * 1024ULL * 1024ULL;

// 多机柜(cluster.pod.capability < 节点数)场景走级联/跨柜借用，服务端按整块分配并回填实际分配大小；
// 单机柜 CLOS 路径回填请求大小。
uint64_t ExpectedMemSize(const ubse::it::infra::ItCluster& cluster, uint64_t requestSize, uint64_t unitSize)
{
    if (!cluster.IsMultiPodClos()) {
        return requestSize;
    }
    if (unitSize == 0) {
        ADD_FAILURE() << "unit_size must be positive for multi-pod allocation";
        return 0;
    }
    return ((requestSize + unitSize - 1) / unitSize) * unitSize;
}

void ExpectMemidCount(uint64_t memSize, uint64_t unitSize, uint32_t memidCount)
{
    ASSERT_GT(unitSize, 0u);
    EXPECT_EQ(memidCount, memSize / unitSize + (memSize % unitSize != 0));
}

constexpr uint64_t fdSize = UBS_MEM_MIN_SIZE;               // 4MB
constexpr uint64_t shmSize = UBS_MEM_MIN_SIZE;              // 4MB
constexpr uint64_t fdSize129M = 129ULL * 1024ULL * 1024ULL; // 129MB, 128M一块 → 2块

void WaitForFdReady(ubse::it::infra::ItSdkClient& sdk, const char* name)
{
    for (int i = 0; i < 60; i++) {
        ubs_mem_fd_desc_t desc{};
        int32_t ret = sdk.MemFdGet(name, &desc);
        if (ret == UBS_SUCCESS && desc.mem_stage == UBSE_EXIST) {
            return;
        }
        sleep(1);
    }
}

bool IsFdExist(ubse::it::infra::ItSdkClient& sdk, const char* name)
{
    ubs_mem_fd_desc_t desc{};
    return sdk.MemFdGet(name, &desc) == UBS_SUCCESS && desc.mem_stage == UBSE_EXIST;
}

// 在 timeoutSec 内等待 FD 一直未进入 EXIST（借用失败仍停留 CREATING 或被移除）。
// 若期间进入 EXIST（借用意外成功）返回 false。
bool WaitForFdNotExist(ubse::it::infra::ItSdkClient& sdk, const char* name, int timeoutSec)
{
    for (int i = 0; i < timeoutSec; ++i) {
        if (IsFdExist(sdk, name)) {
            return false;
        }
        sleep(1);
    }
    return true;
}

int32_t WaitForShmReady(ubse::it::infra::ItSdkClient& sdk, const char* name)
{
    for (int i = 0; i < 60; i++) {
        ubs_mem_shm_desc_t* desc = nullptr;
        int32_t ret = sdk.MemShmGet(name, &desc);
        if (ret == UBS_SUCCESS && desc != nullptr && desc->mem_stage == UBSE_EXIST) {
            free(desc);
            return UBS_SUCCESS;
        }
        if (desc != nullptr) {
            free(desc);
        }
        sleep(1);
    }
    return UBS_ENGINE_ERR_TIMEOUT;
}

// 通过topo链路获取借出节点的port_id/socket_id/numa_id，直接填充lender结构体
// lenderTopoSlotId: 借出节点槽位号，仅用于匹配 topo 链路与节点列表；lender.slot_id 由调用方填 nodeId
// 找到链路返回true；未找到或查询失败返回false
bool FillLenderTopoInfo(ubse::it::infra::ItSdkClient& sdk, uint32_t localSlotId, uint32_t lenderTopoSlotId,
                        ubs_mem_lender_t& lender)
{
    // 从链路获取port_id和socket_id
    ubs_topo_link_t* links = nullptr;
    uint32_t linkCnt = 0;
    if (sdk.TopoLinkList(&links, &linkCnt) != UBS_SUCCESS) {
        free(links);
        return false;
    }
    bool found = false;
    for (uint32_t i = 0; i < linkCnt; i++) {
        if (links[i].slot_id == localSlotId && links[i].peer_slot_id == lenderTopoSlotId) {
            lender.port_id = links[i].peer_port_id;
            lender.socket_id = links[i].peer_socket_id;
            found = true;
            break;
        }
    }
    free(links);
    if (!found) {
        return false;
    }

    // 从节点列表获取numa_id: 在借出节点中找到匹配socket_id的socket，取其第一个numa
    ubs_topo_node_t* nodes = nullptr;
    uint32_t nodeCnt = 0;
    if (sdk.TopoNodeList(&nodes, &nodeCnt) != UBS_SUCCESS) {
        free(nodes);
        return false;
    }
    bool numaFound = false;
    for (uint32_t i = 0; i < nodeCnt; i++) {
        if (nodes[i].slot_id != lenderTopoSlotId) {
            continue;
        }
        for (uint32_t s = 0; s < UBS_TOPO_SOCKET_NUM; s++) {
            if (nodes[i].socket_id[s] == lender.socket_id) {
                lender.numa_id = nodes[i].numa_ids[s][0];
                numaFound = true;
                break;
            }
        }
        break;
    }
    free(nodes);
    return numaFound;
}

// CLOS 组网下 topo 链路查询不可用（服务端返回 NOT_SUPPORTED），无法按链路推导借出端 socket/port。
// 改为按 nodeId 查询借出节点自身的 numa 信息，并从 LCNE 拓扑采集两侧同 socket 上同号且均 UP 的端口显式填写：
// 同 socket 存在多个 UP 端口时，服务端 CheckSpecifyLink 要求必须显式指定端口。
constexpr uint32_t invalidPortId = 0xFFFFFFFF;

// 采集节点各 socket 上 UP 的端口号：CLOS 下 daemon 不提供链路查询，改从 LCNE 拓扑获取
bool CollectUpPortsBySocket(ubse::it::infra::ItCluster& cluster, const std::string& nodeId,
                            std::map<uint32_t, std::set<uint32_t>>& socketPorts)
{
    auto& lcneClient = cluster.GetLcneClient(nodeId);
    std::vector<ubse::it::infra::LcneLinkInfo> links;
    if (lcneClient.GetTopologyLinks(links) != UBSE_OK || lcneClient.BuildUbpuToSocketIdMapping(links) != UBSE_OK) {
        return false;
    }
    for (const auto& link : links) {
        socketPorts[link.localSocketId].insert(link.localPort);
    }
    return true;
}

// 用例中的裸 C API（ubs_mem_fd_create_with_lender 等）走进程全局 SDK 连接，
// 而 ItSdkClient 每次调用都会切到自己的 UDS，因此这里只能用借入方（节点1）的 SDK 查借出节点 numastat，
// 否则后续请求会打到借出节点，导致借入方变成借出方自身。
bool FillClosLenderInfo(ubse::it::infra::ItCluster& cluster, ubse::it::infra::ItSdkClient& sdk,
                        const std::string& lenderNodeId, ubs_mem_lender_t& lender)
{
    ubs_mem_numastat_t* numaMems = nullptr;
    uint32_t numaMemCnt = 0;
    if (sdk.MemNumastatGet(NodeIdOf(cluster, lenderNodeId), &numaMems, &numaMemCnt) != UBS_SUCCESS ||
        numaMems == nullptr || numaMemCnt == 0) {
        free(numaMems);
        return false;
    }

    // 借入方固定为节点1；两侧端口均可知时显式指定端口，否则退化为不指定端口，由服务端自选
    std::map<uint32_t, std::set<uint32_t>> importPorts;
    std::map<uint32_t, std::set<uint32_t>> lenderPorts;
    const bool portsKnown = CollectUpPortsBySocket(cluster, "1", importPorts) &&
                            CollectUpPortsBySocket(cluster, lenderNodeId, lenderPorts);

    // 仅在两侧存在同号 UP 端口的 socket 上选 numa，取空闲内存最多的，保证满足 lender_size
    int32_t best = -1;
    uint64_t bestFree = 0;
    uint32_t bestPort = invalidPortId;
    for (uint32_t i = 0; i < numaMemCnt; i++) {
        uint32_t commonPort = invalidPortId;
        if (portsKnown) {
            auto importIt = importPorts.find(numaMems[i].socket_id);
            auto lenderIt = lenderPorts.find(numaMems[i].socket_id);
            if (importIt == importPorts.end() || lenderIt == lenderPorts.end()) {
                continue;
            }
            for (uint32_t portId : lenderIt->second) {
                if (importIt->second.count(portId) != 0) {
                    commonPort = portId;
                    break;
                }
            }
            if (commonPort == invalidPortId) {
                continue;
            }
        }
        if (best < 0 || numaMems[i].mem_free > bestFree) {
            best = static_cast<int32_t>(i);
            bestFree = numaMems[i].mem_free;
            bestPort = commonPort;
        }
    }
    if (best < 0) {
        free(numaMems);
        return false;
    }
    lender.socket_id = numaMems[best].socket_id;
    lender.numa_id = numaMems[best].numa_id;
    lender.port_id = bestPort;
    free(numaMems);
    return true;
}

// 填充借出方的 socket_id/numa_id/port_id；lender.slot_id 由调用方填 nodeId。
// 所有用例均以节点1作为借入方：FULL_MESH 走 topo 链路，CLOS 走借出节点 numastat（经借入方 SDK 查询）。
bool FillLenderInfo(ubse::it::infra::ItCluster& cluster, ubse::it::infra::ItSdkClient& sdk,
                    const std::string& lenderNodeId, ubs_mem_lender_t& lender)
{
    if (cluster.IsClos()) {
        return FillClosLenderInfo(cluster, sdk, lenderNodeId, lender);
    }
    return FillLenderTopoInfo(sdk, cluster.GetNode("1").GetSpec().slotId,
                              cluster.GetNode(lenderNodeId).GetSpec().slotId, lender);
}
} // namespace

// CLI查询节点内存状态测试
void RunP0CliCheckMemOk01(ubse::it::infra::ItCluster& cluster)
{
    // 获取节点1的CLI调用器
    auto& cliInvoker = cluster.GetCliInvoker("1");
    IT_LOG_INFO << "Executing CLI command: check memory";

    // 执行check memory命令
    std::string output = cliInvoker.ExecCli("check memory");
    IT_LOG_INFO << "CLI output: " << output;

    // 验证输出包含表格结构（node, status, detail列）
    EXPECT_NE(output.find("node"), std::string::npos);
    EXPECT_NE(output.find("status"), std::string::npos);
    EXPECT_NE(output.find("detail"), std::string::npos);

    // 验证输出包含两个节点的信息（节点1和节点2）
    // 根据集群配置，节点ID通常为"1"和"2"
    EXPECT_NE(output.find("1"), std::string::npos);
    EXPECT_NE(output.find("2"), std::string::npos);

    // 验证输出不包含错误信息
    EXPECT_EQ(output.find("ERROR"), std::string::npos);
    EXPECT_EQ(output.find("Failed"), std::string::npos);

    IT_LOG_INFO << "CLI check memory test passed";
}

// CLI内存操作测试（短选项）
void RunP0CliCreateNumaOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& cliInvoker = cluster.GetCliInvoker("1");
    using ubse::it::infra::util::ExtractNodeId;

    // 创建NUMA内存（使用短选项）
    ubse::it::infra::ItMemCreateInfo createInfo;
    EXPECT_IT_OK(cliInvoker.CreateMemoryNuma(createInfo, "it_test_short_opt", "128M"));
    EXPECT_EQ(createInfo.name, "it_test_short_opt");
    EXPECT_EQ(createInfo.size, "128MB");

    // 查询内存借用详情（验证包含刚创建的记录）
    std::vector<ubse::it::infra::ItMemBorrowDetail> borrowDetails;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(borrowDetails));
    EXPECT_GT(borrowDetails.size(), 0);
    bool found = false;
    for (const auto& detail : borrowDetails) {
        if (detail.name == "it_test_short_opt") {
            found = true;
            EXPECT_EQ(detail.type, "numa");
            EXPECT_EQ(ExtractNodeId(detail.borrowNode), createInfo.importNode);
            EXPECT_EQ(ExtractNodeId(detail.lendNode), createInfo.exportNode);
            EXPECT_NE(detail.lendSize.find("128"), std::string::npos);
            break;
        }
    }
    EXPECT_TRUE(found);

    // 查询节点借用内存（使用短选项）
    std::vector<ubse::it::infra::ItNodeBorrowInfo> nodeBorrows;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryNodeBorrow(nodeBorrows));
    EXPECT_GT(nodeBorrows.size(), 0);
    found = false;
    for (const auto& info : nodeBorrows) {
        if (ExtractNodeId(info.borrowNode) == createInfo.importNode) {
            found = true;
            EXPECT_EQ(ExtractNodeId(info.lendNode), createInfo.exportNode);
            EXPECT_NE(info.size.find("128"), std::string::npos);
            break;
        }
    }
    EXPECT_TRUE(found);

    // 查询节点借出内存（使用短选项）
    std::vector<ubse::it::infra::ItNodeLendInfo> nodeLends;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryNodeLend(nodeLends));
    EXPECT_GT(nodeLends.size(), 0);
    found = false;
    for (const auto& info : nodeLends) {
        if (ExtractNodeId(info.lendNode) == createInfo.exportNode) {
            found = true;
            EXPECT_EQ(ExtractNodeId(info.borrowNode), createInfo.importNode);
            EXPECT_NE(info.size.find("128"), std::string::npos);
            break;
        }
    }
    EXPECT_TRUE(found);

    // 删除NUMA内存（使用短选项）
    EXPECT_IT_OK(cliInvoker.DeleteMemory("it_test_short_opt", "numa"));

    // 删除后再次查询，验证账本为空
    std::vector<ubse::it::infra::ItMemBorrowDetail> borrowDetailsAfterDelete;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(borrowDetailsAfterDelete));
    EXPECT_EQ(borrowDetailsAfterDelete.size(), 0);
}

// CLI内存操作测试（长选项）
void RunP1CliCreateNumaParamVariant01(ubse::it::infra::ItCluster& cluster)
{
    auto& cliInvoker = cluster.GetCliInvoker("1");
    using ubse::it::infra::util::ExtractNodeId;

    // 创建NUMA内存（使用长选项）
    ubse::it::infra::ItMemCreateInfo createInfo;
    EXPECT_IT_OK(cliInvoker.CreateMemoryNuma(createInfo, "it_test_long_opt", "128M", "", true));
    EXPECT_EQ(createInfo.name, "it_test_long_opt");
    EXPECT_EQ(createInfo.size, "128MB");

    // 查询内存借用详情（验证包含刚创建的记录）
    std::vector<ubse::it::infra::ItMemBorrowDetail> borrowDetails;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(borrowDetails, "", "", true));
    EXPECT_GT(borrowDetails.size(), 0);
    bool found = false;
    for (const auto& detail : borrowDetails) {
        if (detail.name == "it_test_long_opt") {
            found = true;
            EXPECT_EQ(detail.type, "numa");
            EXPECT_EQ(ExtractNodeId(detail.borrowNode), createInfo.importNode);
            EXPECT_EQ(ExtractNodeId(detail.lendNode), createInfo.exportNode);
            EXPECT_NE(detail.lendSize.find("128"), std::string::npos);
            break;
        }
    }
    EXPECT_TRUE(found);

    // 查询节点借用内存（使用长选项）
    std::vector<ubse::it::infra::ItNodeBorrowInfo> nodeBorrows;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryNodeBorrow(nodeBorrows, true));
    EXPECT_GT(nodeBorrows.size(), 0);
    found = false;
    for (const auto& info : nodeBorrows) {
        if (ExtractNodeId(info.borrowNode) == createInfo.importNode) {
            found = true;
            EXPECT_EQ(ExtractNodeId(info.lendNode), createInfo.exportNode);
            EXPECT_NE(info.size.find("128"), std::string::npos);
            break;
        }
    }
    EXPECT_TRUE(found);

    // 查询节点借出内存（使用长选项）
    std::vector<ubse::it::infra::ItNodeLendInfo> nodeLends;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryNodeLend(nodeLends, true));
    EXPECT_GT(nodeLends.size(), 0);
    found = false;
    for (const auto& info : nodeLends) {
        if (ExtractNodeId(info.lendNode) == createInfo.exportNode) {
            found = true;
            EXPECT_EQ(ExtractNodeId(info.borrowNode), createInfo.importNode);
            EXPECT_NE(info.size.find("128"), std::string::npos);
            break;
        }
    }
    EXPECT_TRUE(found);

    // 删除NUMA内存（使用长选项）
    EXPECT_IT_OK(cliInvoker.DeleteMemory("it_test_long_opt", "numa", true));

    // 删除后再次查询，验证账本为空
    std::vector<ubse::it::infra::ItMemBorrowDetail> borrowDetailsAfterDelete;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(borrowDetailsAfterDelete, "", "", true));
    EXPECT_EQ(borrowDetailsAfterDelete.size(), 0);
}

// CLI内存类型过滤查询测试：NUMA/FD/SHM全生命周期
void RunP1CliBorrowDetailOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& cliInvoker = cluster.GetCliInvoker("1");

    // ===== NUMA: create → display by type → display by name → delete =====
    ubse::it::infra::ItMemCreateInfo numaCreateInfo;
    EXPECT_IT_OK(cliInvoker.CreateMemoryNuma(numaCreateInfo, "it_test_numa", "128M"));
    EXPECT_EQ(numaCreateInfo.name, "it_test_numa");
    EXPECT_EQ(numaCreateInfo.size, "128MB");
    EXPECT_FALSE(numaCreateInfo.numaId.empty());
    EXPECT_FALSE(numaCreateInfo.importNode.empty());
    EXPECT_FALSE(numaCreateInfo.exportNode.empty());

    // ===== FD: create → display by type → delete =====
    ubse::it::infra::ItMemCreateInfo fdCreateInfo;
    EXPECT_IT_OK(cliInvoker.CreateMemoryFd(fdCreateInfo, "it_test_fd", "128M"));
    EXPECT_EQ(fdCreateInfo.name, "it_test_fd");
    EXPECT_EQ(fdCreateInfo.size, "128MB");
    EXPECT_FALSE(fdCreateInfo.memIds.empty());
    EXPECT_FALSE(fdCreateInfo.importNode.empty());
    EXPECT_FALSE(fdCreateInfo.exportNode.empty());

    // ===== SHM: create → attach → display by type → detach → delete =====
    // Phase 1: create share (在借出方创建，输出含 export-node + region)
    ubse::it::infra::ItMemCreateInfo shareCreateInfo;
    EXPECT_IT_OK(cliInvoker.CreateMemoryShare(shareCreateInfo, "it_test_share", "128M", "1,2"));
    EXPECT_EQ(shareCreateInfo.name, "it_test_share");
    EXPECT_EQ(shareCreateInfo.size, "128MB");
    EXPECT_FALSE(shareCreateInfo.exportNode.empty());
    EXPECT_FALSE(shareCreateInfo.region.empty());

    // Phase 2: attach share (在借用方挂载，输出含 mem-ids + import-node + export-node + region)
    ubse::it::infra::ItMemCreateInfo attachInfo;
    EXPECT_IT_OK(cliInvoker.AttachMemory(attachInfo, "it_test_share"));
    EXPECT_EQ(attachInfo.name, "it_test_share");
    EXPECT_EQ(attachInfo.size, "128MB");
    EXPECT_FALSE(attachInfo.memIds.empty());
    EXPECT_FALSE(attachInfo.importNode.empty());
    EXPECT_FALSE(attachInfo.exportNode.empty());
    EXPECT_FALSE(attachInfo.region.empty());

    // ===== Display by type filter =====
    // NUMA type
    std::vector<ubse::it::infra::ItMemBorrowDetail> numaBorrowDetails;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(numaBorrowDetails, "numa"));
    EXPECT_GT(numaBorrowDetails.size(), 0);
    bool foundNuma = false;
    for (const auto& detail : numaBorrowDetails) {
        if (detail.name == "it_test_numa") {
            foundNuma = true;
            EXPECT_EQ(detail.type, "numa");
            EXPECT_NE(detail.lendSize.find("128"), std::string::npos);
            break;
        }
    }
    EXPECT_TRUE(foundNuma);

    // FD type
    std::vector<ubse::it::infra::ItMemBorrowDetail> fdBorrowDetails;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(fdBorrowDetails, "fd"));
    EXPECT_GT(fdBorrowDetails.size(), 0);
    bool foundFd = false;
    for (const auto& detail : fdBorrowDetails) {
        if (detail.name == "it_test_fd") {
            foundFd = true;
            EXPECT_EQ(detail.type, "fd");
            EXPECT_NE(detail.lendSize.find("128"), std::string::npos);
            break;
        }
    }
    EXPECT_TRUE(foundFd);

    // SHARE type
    std::vector<ubse::it::infra::ItMemBorrowDetail> shareBorrowDetails;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(shareBorrowDetails, "share"));
    EXPECT_GT(shareBorrowDetails.size(), 0);
    bool foundShare = false;
    for (const auto& detail : shareBorrowDetails) {
        if (detail.name == "it_test_share") {
            foundShare = true;
            EXPECT_EQ(detail.type, "share");
            break;
        }
    }
    EXPECT_TRUE(foundShare);

    // 账本中只有 NUMA、FD 和 SHM，按 addr 过滤应成功返回空结果。
    std::vector<ubse::it::infra::ItMemBorrowDetail> addrBorrowDetails;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(addrBorrowDetails, "addr"));
    EXPECT_TRUE(addrBorrowDetails.empty());

    // ===== Display by name filter =====
    std::vector<ubse::it::infra::ItMemBorrowDetail> nameBorrowDetails;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(nameBorrowDetails, "", "it_test_numa"));
    EXPECT_EQ(nameBorrowDetails.size(), 1);
    if (nameBorrowDetails.size() > 0) {
        EXPECT_EQ(nameBorrowDetails[0].name, "it_test_numa");
        EXPECT_EQ(nameBorrowDetails[0].type, "numa");
    }

    // Type + name filter
    std::vector<ubse::it::infra::ItMemBorrowDetail> typeAndNameBorrowDetails;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(typeAndNameBorrowDetails, "fd", "it_test_fd"));
    EXPECT_EQ(typeAndNameBorrowDetails.size(), 1);
    if (typeAndNameBorrowDetails.size() > 0) {
        EXPECT_EQ(typeAndNameBorrowDetails[0].name, "it_test_fd");
        EXPECT_EQ(typeAndNameBorrowDetails[0].type, "fd");
    }

    // ===== Cleanup: detach → delete (SHM), delete (FD), delete (NUMA) =====
    EXPECT_IT_OK(cliInvoker.DetachMemory("it_test_share"));
    EXPECT_IT_OK(cliInvoker.DeleteMemory("it_test_share", "share"));
    EXPECT_IT_OK(cliInvoker.DeleteMemory("it_test_fd", "fd"));
    EXPECT_IT_OK(cliInvoker.DeleteMemory("it_test_numa", "numa"));

    // 验证账本为空
    std::vector<ubse::it::infra::ItMemBorrowDetail> borrowDetailsAfterDelete;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(borrowDetailsAfterDelete));
    EXPECT_EQ(borrowDetailsAfterDelete.size(), 0);
}

// CLI NUMA状态查询测试
void RunP0CliNumaStatusOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& cliInvoker = cluster.GetCliInvoker("1");

    // 查询NUMA状态（基本查询，不显示所有大页）
    std::string numaStatusOutput = cliInvoker.DisplayMemoryNumaStatus(false);
    EXPECT_NE(numaStatusOutput.find("node"), std::string::npos);
    EXPECT_NE(numaStatusOutput.find("numa"), std::string::npos);
    EXPECT_NE(numaStatusOutput.find("total"), std::string::npos);
    EXPECT_NE(numaStatusOutput.find("used"), std::string::npos);
    EXPECT_NE(numaStatusOutput.find("free"), std::string::npos);
    EXPECT_NE(numaStatusOutput.find("used_percent"), std::string::npos);
    EXPECT_EQ(numaStatusOutput.find("ERROR"), std::string::npos);

    // 查询NUMA状态（显示所有大页）
    std::string numaStatusAllOutput = cliInvoker.DisplayMemoryNumaStatus(true);
    EXPECT_NE(numaStatusAllOutput.find("node"), std::string::npos);
    EXPECT_NE(numaStatusAllOutput.find("numa"), std::string::npos);
    EXPECT_NE(numaStatusAllOutput.find("total"), std::string::npos);
    EXPECT_NE(numaStatusAllOutput.find("used"), std::string::npos);
    EXPECT_NE(numaStatusAllOutput.find("free"), std::string::npos);
    EXPECT_NE(numaStatusAllOutput.find("used_percent"), std::string::npos);
    // 验证包含所有大页信息（2M和1G）
    EXPECT_NE(numaStatusAllOutput.find("2M"), std::string::npos);
    EXPECT_NE(numaStatusAllOutput.find("1G"), std::string::npos);
    EXPECT_EQ(numaStatusAllOutput.find("ERROR"), std::string::npos);
}

// CLI内存配置查询测试
void RunP0CliMemConfigOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& cliInvoker = cluster.GetCliInvoker("1");

    // 查询内存配置信息
    std::vector<ubse::it::infra::ItMemConfigInfo> configs;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryConfig(configs));
    EXPECT_GT(configs.size(), 0);

    // 验证所有节点的 isLender 都是 "true"
    for (const auto& config : configs) {
        EXPECT_EQ(config.isLender, "true");
        EXPECT_FALSE(config.node.empty());
    }
}

// 四节点SHM attach后import_desc_cnt验证：节点1创建 → 节点2/3/4分别attach(每个返回import_desc_cnt=1) → detach → delete
void RunP1ShmAttachMultiNode01(ubse::it::infra::ItCluster& cluster)
{
    constexpr const char* shmName = "it_shm_4node_attach";
    constexpr uint64_t shmSize = UBS_MEM_MIN_SIZE; // 128MB

    // Step 1: 节点1创建共享内存，region覆盖4个节点
    auto& node1Client = cluster.GetSdkClient("1");
    ubs_mem_nodes_t region{};
    region.node_cnt = 4;
    region.slot_ids[0] = NodeIdOf(cluster, "1");
    region.slot_ids[1] = NodeIdOf(cluster, "2");
    region.slot_ids[2] = NodeIdOf(cluster, "3");
    region.slot_ids[3] = NodeIdOf(cluster, "4");

    IT_LOG_INFO << "Creating SHM on node1: name=" << shmName << ", size=" << shmSize;
    ubs_mem_nodes_t provider{};
    provider.node_cnt = 1;
    provider.slot_ids[0] = NodeIdOf(cluster, "1");
    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};
    int32_t ret = node1Client.MemShmCreate(shmName, shmSize, usrInfo, 0, &region, &provider);
    ASSERT_IT_OK(ret);

    // 等待SHM创建就绪
    auto waitRet = ubse::it::infra::ItWaitHelper::WaitForCondition(
        [&]() {
            ubs_mem_shm_desc_t* shmDesc = nullptr;
            int32_t getRet = node1Client.MemShmGet(shmName, &shmDesc);
            if (getRet != UBS_SUCCESS || shmDesc == nullptr) {
                return false;
            }
            bool ready = (shmDesc->mem_stage == UBSE_EXIST);
            free(shmDesc);
            return ready;
        },
        15000, 200);
    EXPECT_IT_OK(waitRet);

    // Step 2: 节点2/3/4分别attach共享内存
    std::vector<std::string> attachNodes = {"2", "3", "4"};
    for (const auto& nodeId : attachNodes) {
        auto& client = cluster.GetSdkClient(nodeId);
        ubs_mem_shm_desc_t* shmDesc = nullptr;

        IT_LOG_INFO << "Attaching SHM on node " << nodeId;
        ret = client.MemShmAttach(shmName, nullptr, 0, &shmDesc);
        ASSERT_IT_OK(ret);
        ASSERT_NE(shmDesc, nullptr);

        // 关键验证：每个节点attach返回的import_desc_cnt应为1（仅包含本节点的导入信息）
        IT_LOG_INFO << "Node " << nodeId << " attach result: import_desc_cnt=" << shmDesc->import_desc_cnt
                    << ", mem_stage=" << shmDesc->mem_stage;
        EXPECT_EQ(shmDesc->import_desc_cnt, 1u);
        if (shmDesc->import_desc_cnt > 0) {
            EXPECT_EQ(shmDesc->import_desc[0].mem_stage, UBSE_EXIST);
            EXPECT_GT(shmDesc->import_desc[0].memid_cnt, 0u);
        }
        EXPECT_STREQ(shmDesc->name, shmName);
        EXPECT_EQ(shmDesc->mem_size, ExpectedMemSize(cluster, shmSize, shmDesc->unit_size));

        free(shmDesc);
    }

    // Step 3: 节点1通过MemShmGet验证共享内存状态，import_desc_cnt应为3（3个节点已attach）
    {
        ubs_mem_shm_desc_t* shmDesc = nullptr;
        ret = node1Client.MemShmGet(shmName, &shmDesc);
        EXPECT_IT_OK(ret);
        if (shmDesc != nullptr) {
            IT_LOG_INFO << "Node1 Get after attach: import_desc_cnt=" << shmDesc->import_desc_cnt;
            EXPECT_EQ(shmDesc->import_desc_cnt, 3u);
            free(shmDesc);
        }
    }

    // Step 4: 节点2/3/4分别detach
    for (const auto& nodeId : attachNodes) {
        auto& client = cluster.GetSdkClient(nodeId);
        IT_LOG_INFO << "Detaching SHM on node " << nodeId;
        ret = client.MemShmDetach(shmName);
        EXPECT_IT_OK(ret);
    }

    // Step 5: 节点1删除共享内存
    IT_LOG_INFO << "Deleting SHM on node1: " << shmName;
    ret = node1Client.MemShmDelete(shmName);
    EXPECT_IT_OK(ret);
}

// ==================== FD 辅助函数（来自 mem_fd） ====================

// ==================== ubs_mem_fd_create P0 测试 ====================

// P0-FdCreate-Ok-01: 标准创建成功 (双/四节点)
void RunP0FdCreateOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_fd_ok01";
    constexpr uint64_t borrowSize = 129ULL * 1024ULL * 1024ULL; // 129MB, 2 blocks
    ubs_mem_fd_desc_t fdDesc{};

    IT_LOG_INFO << "Creating FD: name=" << name << ", size=" << borrowSize;
    int32_t ret = sdk.MemFdCreate(name, borrowSize, nullptr, 0, MEM_DISTANCE_L0, &fdDesc);
    ASSERT_IT_OK(ret);

    // 1. name: strcmp == 输入 name
    EXPECT_STREQ(fdDesc.name, name) << "fdDesc.name should match input name";
    // 2. mem_stage ∈ {UBSE_CREATING, UBSE_EXIST} (创建中或已完成)
    EXPECT_TRUE(fdDesc.mem_stage == UBSE_CREATING || fdDesc.mem_stage == UBSE_EXIST)
        << "mem_stage should be CREATING or EXIST, actual: " << fdDesc.mem_stage;
    // 3. mem_size == 输入 size
    EXPECT_EQ(fdDesc.mem_size, ExpectedMemSize(cluster, borrowSize, fdDesc.unit_size))
        << "mem_size should equal input size";
    // 4. memid_cnt == ceil(mem_size / unit_size)
    ExpectMemidCount(fdDesc.mem_size, fdDesc.unit_size, fdDesc.memid_cnt);
    // 5. memids[0..1] 非零
    for (uint32_t i = 0; i < fdDesc.memid_cnt && i < UBS_MEM_MAX_MEMID_NUM; i++) {
        EXPECT_GT(fdDesc.memids[i], 0ull) << "memid[" << i << "] should be > 0";
    }
    // 6. unit_size > 0
    EXPECT_GT(fdDesc.unit_size, static_cast<size_t>(0)) << "unit_size should be > 0";
    // 7. import_node.slot_id == 本节点 (nodeId "1" 对应的 slotId)
    uint32_t localNodeId = NodeIdOf(cluster, "1");
    EXPECT_EQ(fdDesc.import_node.slot_id, localNodeId) << "import_node.slot_id should be local node";
    // 8. export_node.slot_id 有效 (>0)
    EXPECT_GT(fdDesc.export_node.slot_id, 0u) << "export_node.slot_id should be valid (>0)";
    // 9. export_node.slot_id != import_node.slot_id (借入与借出节点不同)
    EXPECT_NE(fdDesc.export_node.slot_id, fdDesc.import_node.slot_id)
        << "export_node.slot_id should differ from import_node.slot_id";

    // 清理
    ret = sdk.MemFdDelete(name);
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "P0-FdCreate-Ok-01 done";
}

// P0-FdCreate-OverLen-01: name超长 (单节点)
void RunP0FdCreateOverLen01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    std::string overLenName(48, 'a');
    ubs_mem_fd_desc_t fdDesc{};
    IT_LOG_INFO << "Creating FD with over-length name: length=" << overLenName.length();
    int32_t ret = sdk.MemFdCreate(overLenName.c_str(), fdSize, nullptr, 0, MEM_DISTANCE_L0, &fdDesc);
    EXPECT_IT_ERROR(ret, UBS_ERR_INVALID_ARG) << "name超长应返回UBS_ERR_INVALID_ARG";
    IT_LOG_INFO << "P0-FdCreate-OverLen-01 done";
}

// P0-FdCreate-InvalidVal-01: size < 4MB (双节点)
void RunP0FdCreateInvalidVal01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_fd_inval01";
    ubs_mem_fd_desc_t fdDesc{};

    constexpr uint64_t tooSmall = 1;
    IT_LOG_INFO << "Creating FD with size < 4MB: " << tooSmall;
    int32_t ret = sdk.MemFdCreate(name, tooSmall, nullptr, 0, MEM_DISTANCE_L0, &fdDesc);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_OUT_OF_RANGE);

    IT_LOG_INFO << "P0-FdCreate-InvalidVal-01 done";
}

// P0-FdCreate-InvalidVal-02: size > 256GB（超过 UBS_MEM_MAX_MEMID_NUM * 128MB）
void RunP0FdCreateInvalidVal02(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_fd_inval02";
    ubs_mem_fd_desc_t fdDesc{};

    constexpr uint64_t tooLarge = 257ULL * 1024ULL * 1024ULL * 1024ULL;
    IT_LOG_INFO << "Creating FD with size > 256GB: " << tooLarge;
    int32_t ret = sdk.MemFdCreate(name, tooLarge, nullptr, 0, MEM_DISTANCE_L0, &fdDesc);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_ALLOCATE) << "size > 256GB should return ALLOCATE";

    IT_LOG_INFO << "P0-FdCreate-InvalidVal-02 done";
}

// P0-FdCreate-Dup-01: 同名重复创建 (双节点)
void RunP0FdCreateDup01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_fd_dup01";
    ubs_mem_fd_desc_t fdDesc{};

    IT_LOG_INFO << "Creating FD first time: name=" << name;
    int32_t ret = sdk.MemFdCreate(name, fdSize, nullptr, 0, MEM_DISTANCE_L0, &fdDesc);
    ASSERT_IT_OK(ret);

    // 同名重复创建
    IT_LOG_INFO << "Creating FD with duplicate name: name=" << name;
    ubs_mem_fd_desc_t fdDesc2{};
    ret = sdk.MemFdCreate(name, fdSize, nullptr, 0, MEM_DISTANCE_L0, &fdDesc2);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_EXISTED);

    // 清理
    ret = sdk.MemFdDelete(name);
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "P0-FdCreate-Dup-01 done";
}

// P0-FdCreate-NullPtr-01: 空指针 (单节点)
void RunP0FdCreateNullPtr01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_fd_null01";
    IT_LOG_INFO << "Creating FD with null fd_desc pointer";
    int32_t ret = sdk.MemFdCreate(name, fdSize, nullptr, 0, MEM_DISTANCE_L0, nullptr);
    EXPECT_IT_ERROR(ret, UBS_ERR_NULL_POINTER);
    IT_LOG_INFO << "P0-FdCreate-NullPtr-01 done";
}

// P0-FdCreate-BoundMin-01: size=4MB (双节点)
void RunP0FdCreateBoundMin01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_fd_bmin01";
    constexpr uint64_t minSize = UBS_MEM_MIN_SIZE; // 4MB
    ubs_mem_fd_desc_t fdDesc{};

    IT_LOG_INFO << "Creating FD with boundary min size: " << minSize;
    int32_t ret = sdk.MemFdCreate(name, minSize, nullptr, 0, MEM_DISTANCE_L0, &fdDesc);
    ASSERT_IT_OK(ret);

    uint32_t localNodeId = NodeIdOf(cluster, "1");

    // 出参校验
    EXPECT_TRUE(fdDesc.mem_stage == UBSE_CREATING || fdDesc.mem_stage == UBSE_EXIST);
    EXPECT_EQ(fdDesc.mem_size, minSize) << "mem_size should equal 4MB";
    ExpectMemidCount(fdDesc.mem_size, fdDesc.unit_size, fdDesc.memid_cnt);
    EXPECT_EQ(fdDesc.import_node.slot_id, localNodeId) << "import_node.slot_id should be local node";

    // 清理
    ret = sdk.MemFdDelete(name);
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "P0-FdCreate-BoundMin-01 done";
}

// P0-FdCreate-BoundMax-01: name=47字节 (双节点)
void RunP0FdCreateBoundMax01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    std::string boundName(47, 'x');
    ubs_mem_fd_desc_t fdDesc{};

    IT_LOG_INFO << "Creating FD with boundary max name length: " << boundName.length();
    int32_t ret = sdk.MemFdCreate(boundName.c_str(), fdSize, nullptr, 0, MEM_DISTANCE_L0, &fdDesc);
    ASSERT_IT_OK(ret);

    uint32_t localNodeId = NodeIdOf(cluster, "1");

    // 出参校验
    EXPECT_TRUE(fdDesc.mem_stage == UBSE_CREATING || fdDesc.mem_stage == UBSE_EXIST);
    EXPECT_STREQ(fdDesc.name, boundName.c_str()) << "name should be fully preserved";
    EXPECT_EQ(fdDesc.import_node.slot_id, localNodeId) << "import_node.slot_id should be local node";

    // 清理
    ret = sdk.MemFdDelete(boundName.c_str());
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "P0-FdCreate-BoundMax-01 done";
}

// ==================== ubs_mem_fd_create_with_lender P0 测试 ====================

// P0-FdCreateLender-Ok-01: 指定借出节点创建 (双/四节点)
void RunP0FdCreateLenderOk01(ubse::it::infra::ItCluster& cluster)
{
    // 双节点场景选节点2, 四节点场景选节点3
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    auto& sdk = cluster.GetSdkClient("1");
    uint32_t localNodeId = NodeIdOf(cluster, "1");

    ubs_mem_lender_t lender{};
    lender.slot_id = lenderNodeIdNum;
    ASSERT_TRUE(FillLenderInfo(cluster, sdk, lenderNodeId, lender)) << "Failed to fill lender info";
    lender.lender_size = 129ULL * 1024ULL * 1024ULL;

    const char* name = "it_p0_fd_lender01";

    ubs_mem_fd_desc_t fdDesc{};
    IT_LOG_INFO << "Creating FD with lender: name=" << name << ", size=" << lender.lender_size
                << ", lender slot=" << lenderNodeIdNum;
    int32_t ret = ubs_mem_fd_create_with_lender(name, nullptr, 0, &lender, 1, &fdDesc);
    ASSERT_IT_OK(ret);

    // ====== 出参 fdDesc 字段校验 ======
    // 1. mem_stage ∈ {UBSE_CREATING, UBSE_EXIST}
    EXPECT_TRUE(fdDesc.mem_stage == UBSE_CREATING || fdDesc.mem_stage == UBSE_EXIST)
        << "mem_stage should be CREATING or EXIST, actual: " << fdDesc.mem_stage;
    // 2. mem_size == lender_size
    EXPECT_EQ(fdDesc.mem_size, ExpectedMemSize(cluster, lender.lender_size, fdDesc.unit_size))
        << "mem_size should equal input size";
    // 3. memid_cnt == ceil(mem_size / unit_size)
    ExpectMemidCount(fdDesc.mem_size, fdDesc.unit_size, fdDesc.memid_cnt);
    // 4. memids 非零
    for (uint32_t i = 0; i < fdDesc.memid_cnt && i < UBS_MEM_MAX_MEMID_NUM; i++) {
        EXPECT_GT(fdDesc.memids[i], 0ull) << "memid[" << i << "] should be > 0";
    }
    // 5. unit_size > 0
    EXPECT_GT(fdDesc.unit_size, static_cast<size_t>(0)) << "unit_size should be > 0";
    // 6. export_node.slot_id == lender.slot_id
    EXPECT_EQ(fdDesc.export_node.slot_id, lenderNodeIdNum) << "export_node.slot_id should equal lender slot_id";
    // 7. import_node.slot_id == 本节点
    EXPECT_EQ(fdDesc.import_node.slot_id, localNodeId) << "import_node.slot_id should be local node";
    // 8. export_node.slot_id != import_node.slot_id
    EXPECT_NE(fdDesc.export_node.slot_id, fdDesc.import_node.slot_id)
        << "export_node.slot_id should differ from import_node.slot_id";

    // 清理
    ret = sdk.MemFdDelete(name);
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "P0-FdCreateLender-Ok-01 done";
}

// P0-FdCreateLender-NullPtr-01: lender=NULL (双节点)
void RunP0FdCreateLenderNullPtr01(ubse::it::infra::ItCluster& cluster)
{
    const char* name = "it_p0_fd_lnull01";

    ubs_mem_fd_desc_t fdDesc{};
    IT_LOG_INFO << "Creating FD with lender=NULL and lender_cnt=1";
    int32_t ret = ubs_mem_fd_create_with_lender(name, nullptr, 0, nullptr, 1, &fdDesc);
    EXPECT_IT_ERROR(ret, UBS_ERR_NULL_POINTER);
    IT_LOG_INFO << "P0-FdCreateLender-NullPtr-01 done";
}

// P0-FdCreateLender-OverLen-01: name超长 (双节点)
void RunP0FdCreateLenderOverLen01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    std::string overLenName(48, 'a');
    ubs_mem_lender_t lender{};
    lender.lender_size = fdSize;
    lender.slot_id = lenderNodeIdNum;
    ubs_mem_fd_desc_t fdDesc{};

    int32_t ret = ubs_mem_fd_create_with_lender(overLenName.c_str(), nullptr, 0, &lender, 1, &fdDesc);
    EXPECT_IT_ERROR(ret, UBS_ERR_INVALID_ARG) << "name超长应返回INVALID_ARG";
    IT_LOG_INFO << "P0-FdCreateLender-OverLen-01 done";
}

// P0-FdCreateLender-InvalidVal-01: lender_size < 4MB (双节点)
void RunP0FdCreateLenderInvalidVal01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    const char* name = "it_p0_fd_li01";
    ubs_mem_lender_t lender{};
    lender.lender_size = 1;
    lender.slot_id = lenderNodeIdNum;
    ubs_mem_fd_desc_t fdDesc{};

    int32_t ret = ubs_mem_fd_create_with_lender(name, nullptr, 0, &lender, 1, &fdDesc);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_OUT_OF_RANGE) << "lender_size < 4MB应返回OUT_OF_RANGE";
    IT_LOG_INFO << "P0-FdCreateLender-InvalidVal-01 done";
}

// P0-FdCreateLender-InvalidVal-02: lender_size > 256GB (双/四节点)
void RunP0FdCreateLenderInvalidVal02(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    const char* name = "it_p0_fd_li02";
    constexpr uint64_t tooLarge = 257ULL * 1024ULL * 1024ULL * 1024ULL;
    ubs_mem_lender_t lender{};
    lender.lender_size = tooLarge;
    lender.slot_id = lenderNodeIdNum;
    ubs_mem_fd_desc_t fdDesc{};

    int32_t ret = ubs_mem_fd_create_with_lender(name, nullptr, 0, &lender, 1, &fdDesc);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_ALLOCATE) << "lender_size > 256GB应返回ALLOCATE";
    IT_LOG_INFO << "P0-FdCreateLender-InvalidVal-02 done";
}

// P0-FdCreateLender-NullPtr-02: name=NULL 或 fd_desc=NULL (双节点)
void RunP0FdCreateLenderNullPtr02(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    ubs_mem_lender_t lender{};
    lender.lender_size = fdSize;
    lender.slot_id = lenderNodeIdNum;
    ubs_mem_fd_desc_t fdDesc{};

    int32_t ret = ubs_mem_fd_create_with_lender(nullptr, nullptr, 0, &lender, 1, &fdDesc);
    EXPECT_IT_ERROR(ret, UBS_ERR_NULL_POINTER);
    ret = ubs_mem_fd_create_with_lender("it_p0_fd_l_null02", nullptr, 0, &lender, 1, nullptr);
    EXPECT_IT_ERROR(ret, UBS_ERR_NULL_POINTER);
    IT_LOG_INFO << "P0-FdCreateLender-NullPtr-02 done";
}

// P0-FdCreateLender-BadParam-01: 不存在的slot_id (双节点)
void RunP0FdCreateLenderBadParam01(ubse::it::infra::ItCluster& cluster)
{
    const char* name = "it_p0_fd_lbad01";
    ubs_mem_lender_t lender{};
    lender.lender_size = fdSize;
    lender.slot_id = 999;
    ubs_mem_fd_desc_t fdDesc{};

    int32_t ret = ubs_mem_fd_create_with_lender(name, nullptr, 0, &lender, 1, &fdDesc);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_ALLOCATE) << "不存在的slot_id应返回ALLOCATE";
    IT_LOG_INFO << "P0-FdCreateLender-BadParam-01 done";
}

// P0-FdCreateLender-Dup-01: 同名重复 (双节点)
void RunP0FdCreateLenderDup01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    ubs_mem_lender_t lender{};
    lender.slot_id = lenderNodeIdNum;
    ASSERT_TRUE(FillLenderInfo(cluster, sdk, lenderNodeId, lender)) << "Failed to fill lender info";
    lender.lender_size = fdSize;

    const char* name = "it_p0_fd_ldup01";

    ubs_mem_fd_desc_t fdDesc{};
    ASSERT_IT_OK(ubs_mem_fd_create_with_lender(name, nullptr, 0, &lender, 1, &fdDesc));

    ubs_mem_fd_desc_t dupDesc{};
    int32_t ret = ubs_mem_fd_create_with_lender(name, nullptr, 0, &lender, 1, &dupDesc);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_EXISTED);

    ret = sdk.MemFdDelete(name);
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "P0-FdCreateLender-Dup-01 done";
}

// ==================== ubs_mem_fd_create_with_candidate P0 测试 ====================

// P0-FdCreateCandidate-Ok-01: 指定候选节点 (双/四节点)
void RunP0FdCreateCandidateOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    uint32_t localNodeId = NodeIdOf(cluster, "1");

    const auto& nodeIds = cluster.GetNodeIds();
    uint32_t slotIds[4]{};
    uint32_t slotCnt = 0;
    if (nodeIds.size() >= 4) {
        slotIds[slotCnt++] = NodeIdOf(cluster, "3");
        slotIds[slotCnt++] = NodeIdOf(cluster, "4");
    } else {
        slotIds[slotCnt++] = NodeIdOf(cluster, "2");
    }

    const char* name = "it_p0_fd_cand01";
    constexpr uint64_t borrowSize = 129ULL * 1024ULL * 1024ULL;
    ubs_mem_fd_desc_t fdDesc{};

    IT_LOG_INFO << "Creating FD with candidate: name=" << name << ", size=" << borrowSize << ", slot_cnt=" << slotCnt;
    int32_t ret = ubs_mem_fd_create_with_candidate(name, borrowSize, nullptr, 0, slotIds, slotCnt, &fdDesc);
    ASSERT_IT_OK(ret);

    // ====== 出参 fdDesc 字段校验 ======
    // 1. mem_stage ∈ {UBSE_CREATING, UBSE_EXIST}
    EXPECT_TRUE(fdDesc.mem_stage == UBSE_CREATING || fdDesc.mem_stage == UBSE_EXIST)
        << "mem_stage should be CREATING or EXIST, actual: " << fdDesc.mem_stage;
    // 2. mem_size == 输入 size
    EXPECT_EQ(fdDesc.mem_size, ExpectedMemSize(cluster, borrowSize, fdDesc.unit_size))
        << "mem_size should equal input size";
    // 3. memid_cnt == ceil(mem_size / unit_size)
    ExpectMemidCount(fdDesc.mem_size, fdDesc.unit_size, fdDesc.memid_cnt);
    // 4. memids 非零
    for (uint32_t i = 0; i < fdDesc.memid_cnt && i < UBS_MEM_MAX_MEMID_NUM; i++) {
        EXPECT_GT(fdDesc.memids[i], 0ull) << "memid[" << i << "] should be > 0";
    }
    // 5. unit_size > 0
    EXPECT_GT(fdDesc.unit_size, static_cast<size_t>(0)) << "unit_size should be > 0";
    // 6. export_node.slot_id ∈ slotIds
    bool inSlotIds = false;
    for (uint32_t i = 0; i < slotCnt; i++) {
        if (fdDesc.export_node.slot_id == slotIds[i]) {
            inSlotIds = true;
            break;
        }
    }
    EXPECT_TRUE(inSlotIds) << "export_node.slot_id should be in candidate slot_ids";
    // 7. import_node.slot_id == 本节点
    EXPECT_EQ(fdDesc.import_node.slot_id, localNodeId) << "import_node.slot_id should be local node";
    // 8. export_node.slot_id != import_node.slot_id
    EXPECT_NE(fdDesc.export_node.slot_id, fdDesc.import_node.slot_id)
        << "export_node.slot_id should differ from import_node.slot_id";

    ret = sdk.MemFdDelete(name);
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "P0-FdCreateCandidate-Ok-01 done";
}

// P0-FdCreateCandidate-OverLen-01: name超长 (双节点)
void RunP0FdCreateCandidateOverLen01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string candidateNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t slotIds[1] = {NodeIdOf(cluster, candidateNodeId)};

    std::string overLenName(48, 'a');
    ubs_mem_fd_desc_t fdDesc{};

    int32_t ret = ubs_mem_fd_create_with_candidate(overLenName.c_str(), fdSize, nullptr, 0, slotIds, 1, &fdDesc);
    EXPECT_IT_ERROR(ret, UBS_ERR_INVALID_ARG) << "name超长应返回INVALID_ARG";
    IT_LOG_INFO << "P0-FdCreateCandidate-OverLen-01 done";
}

// P0-FdCreateCandidate-InvalidVal-01: size < 4MB (双节点)
void RunP0FdCreateCandidateInvalidVal01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string candidateNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t slotIds[1] = {NodeIdOf(cluster, candidateNodeId)};

    const char* name = "it_p0_fd_cand_inv01";
    ubs_mem_fd_desc_t fdDesc{};

    int32_t ret = ubs_mem_fd_create_with_candidate(name, 1, nullptr, 0, slotIds, 1, &fdDesc);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_OUT_OF_RANGE) << "size < 4MB应返回OUT_OF_RANGE";
    IT_LOG_INFO << "P0-FdCreateCandidate-InvalidVal-01 done";
}

// P0-FdCreateCandidate-InvalidVal-02: size > 256GB (双/四节点)
void RunP0FdCreateCandidateInvalidVal02(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string candidateNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t slotIds[1] = {NodeIdOf(cluster, candidateNodeId)};

    const char* name = "it_p0_fd_cand_inv02";
    constexpr uint64_t tooLarge = 257ULL * 1024ULL * 1024ULL * 1024ULL;
    ubs_mem_fd_desc_t fdDesc{};

    int32_t ret = ubs_mem_fd_create_with_candidate(name, tooLarge, nullptr, 0, slotIds, 1, &fdDesc);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_ALLOCATE) << "size > 256GB应返回ALLOCATE";
    IT_LOG_INFO << "P0-FdCreateCandidate-InvalidVal-02 done";
}

// P0-FdCreateCandidate-NullPtr-01: 空指针 (双节点)
void RunP0FdCreateCandidateNullPtr01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string candidateNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t slotIds[1] = {NodeIdOf(cluster, candidateNodeId)};
    ubs_mem_fd_desc_t fdDesc{};

    int32_t ret = ubs_mem_fd_create_with_candidate(nullptr, fdSize, nullptr, 0, slotIds, 1, &fdDesc);
    EXPECT_IT_ERROR(ret, UBS_ERR_NULL_POINTER);
    ret = ubs_mem_fd_create_with_candidate("it_p0_fd_cand_null01", fdSize, nullptr, 0, slotIds, 1, nullptr);
    EXPECT_IT_ERROR(ret, UBS_ERR_NULL_POINTER);
    IT_LOG_INFO << "P0-FdCreateCandidate-NullPtr-01 done";
}

// P0-FdCreateCandidate-BadParam-01: 不存在的slot_id (双节点)
void RunP0FdCreateCandidateBadParam01(ubse::it::infra::ItCluster& cluster)
{
    const char* name = "it_p0_fd_cand_bad01";
    uint32_t slotIds[1] = {999};
    ubs_mem_fd_desc_t fdDesc{};

    int32_t ret = ubs_mem_fd_create_with_candidate(name, fdSize, nullptr, 0, slotIds, 1, &fdDesc);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_ALLOCATE) << "不存在的slot_id应返回ALLOCATE";
    IT_LOG_INFO << "P0-FdCreateCandidate-BadParam-01 done";
}

// P0-FdCreateCandidate-Dup-01: 同名重复 (双节点)
void RunP0FdCreateCandidateDup01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const auto& nodeIds = cluster.GetNodeIds();
    uint32_t slotIds[4]{};
    uint32_t slotCnt = 0;
    if (nodeIds.size() >= 4) {
        slotIds[slotCnt++] = NodeIdOf(cluster, "3");
        slotIds[slotCnt++] = NodeIdOf(cluster, "4");
    } else {
        slotIds[slotCnt++] = NodeIdOf(cluster, "2");
    }

    const char* name = "it_p0_fd_cand_dup01";
    ubs_mem_fd_desc_t fdDesc{};

    ASSERT_IT_OK(ubs_mem_fd_create_with_candidate(name, fdSize, nullptr, 0, slotIds, slotCnt, &fdDesc));

    ubs_mem_fd_desc_t dupDesc{};
    int32_t ret = ubs_mem_fd_create_with_candidate(name, fdSize, nullptr, 0, slotIds, slotCnt, &dupDesc);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_EXISTED);

    ret = sdk.MemFdDelete(name);
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "P0-FdCreateCandidate-Dup-01 done";
}

// ==================== ubs_mem_fd_permission P0 测试 ====================

// P0-FdPerm-NotExist-01: name不存在 (单节点)
void RunP0FdPermNotExist01(ubse::it::infra::ItCluster& cluster)
{
    const char* name = "it_p0_fd_perm_notexist";
    ubs_mem_fd_owner_t owner{};
    owner.uid = 0;
    owner.gid = 0;
    owner.pid = 0;

    IT_LOG_INFO << "Setting permission on non-existent FD: name=" << name;
    int32_t ret = ubs_mem_fd_permission(name, &owner, 0644);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_NOT_EXIST);
    IT_LOG_INFO << "P0-FdPerm-NotExist-01 done";
}

// ==================== ubs_mem_fd_get P0 测试 ====================

// P0-FdGet-NotExist-01: 查询不存在 (双节点)
void RunP0FdGetNotExist01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_fd_get_notexist";
    ubs_mem_fd_desc_t fdDesc{};

    IT_LOG_INFO << "Getting non-existent FD: name=" << name;
    int32_t ret = sdk.MemFdGet(name, &fdDesc);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_NOT_EXIST);
    IT_LOG_INFO << "P0-FdGet-NotExist-01 done";
}

// P0-FdGet-NullPtr-01: 空指针 (双节点)
void RunP0FdGetNullPtr01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_fd_get_null";

    IT_LOG_INFO << "Getting FD with null fd_desc pointer";
    int32_t ret = sdk.MemFdGet(name, nullptr);
    EXPECT_IT_ERROR(ret, UBS_ERR_NULL_POINTER);
    IT_LOG_INFO << "P0-FdGet-NullPtr-01 done";
}

// ==================== ubs_mem_fd_list P0 测试 ====================

// P0-FdList-Ok-01: 空时list + 多次借用后list验证字段 (双节点)
void RunP0FdListOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    uint32_t localNodeId = NodeIdOf(cluster, "1");

    // 第一步：空时调用FdList，验证接口可用
    ubs_mem_fd_desc_t* fdDescs = nullptr;
    uint32_t fdDescCnt = 0;
    int32_t ret = sdk.MemFdList(&fdDescs, &fdDescCnt);
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "Empty FdList ok, cnt=" << fdDescCnt;
    if (fdDescs != nullptr) {
        free(fdDescs);
        fdDescs = nullptr;
    }

    // 第二步：创建2个FD
    const char* names[] = {"it_p0_fdlist_01", "it_p0_fdlist_02"};
    constexpr uint64_t sizes[] = {fdSize, fdSize129M};
    ubs_mem_fd_desc_t createDescs[2]{};

    for (int i = 0; i < 2; i++) {
        IT_LOG_INFO << "Creating FD: name=" << names[i] << ", size=" << sizes[i];
        ret = sdk.MemFdCreate(names[i], sizes[i], nullptr, 0, MEM_DISTANCE_L0, &createDescs[i]);
        ASSERT_IT_OK(ret);
    }

    // 第三步：再次调用FdList
    ret = sdk.MemFdList(&fdDescs, &fdDescCnt);
    ASSERT_IT_OK(ret);
    ASSERT_GE(fdDescCnt, 2u);
    IT_LOG_INFO << "FdList after create returned " << fdDescCnt << " entries";

    // 逐条校验字段
    for (uint32_t i = 0; i < fdDescCnt; i++) {
        IT_LOG_INFO << "FdList[" << i << "]: name=" << fdDescs[i].name << ", mem_stage=" << fdDescs[i].mem_stage
                    << ", mem_size=" << fdDescs[i].mem_size << ", import_slot=" << fdDescs[i].import_node.slot_id
                    << ", export_slot=" << fdDescs[i].export_node.slot_id;

        EXPECT_TRUE(fdDescs[i].mem_stage == UBSE_CREATING || fdDescs[i].mem_stage == UBSE_EXIST);
        EXPECT_GT(fdDescs[i].mem_size, 0ull);
        ExpectMemidCount(fdDescs[i].mem_size, fdDescs[i].unit_size, fdDescs[i].memid_cnt);
        EXPECT_EQ(fdDescs[i].import_node.slot_id, localNodeId);
        EXPECT_GT(fdDescs[i].export_node.slot_id, 0u);
        EXPECT_NE(fdDescs[i].export_node.slot_id, fdDescs[i].import_node.slot_id);
    }

    // 验证创建的2个FD都在列表中且mem_size一致
    for (int j = 0; j < 2; j++) {
        bool found = false;
        for (uint32_t i = 0; i < fdDescCnt; i++) {
            if (strcmp(fdDescs[i].name, names[j]) == 0) {
                found = true;
                EXPECT_EQ(fdDescs[i].mem_size, ExpectedMemSize(cluster, sizes[j], fdDescs[i].unit_size));
                break;
            }
        }
        EXPECT_TRUE(found) << "FD " << names[j] << " not found in list";
    }

    if (fdDescs != nullptr) {
        free(fdDescs);
    }

    // 清理
    for (int i = 0; i < 2; i++) {
        sdk.MemFdDelete(names[i]);
    }
    IT_LOG_INFO << "P0-FdList-Ok-01 done";
}

// P0-FdList-NullPtr-01: 空指针 (双节点)
void RunP0FdListNullPtr01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    uint32_t fdDescCnt = 0;

    IT_LOG_INFO << "Listing FDs with null fd_descs pointer";
    int32_t ret = sdk.MemFdList(nullptr, &fdDescCnt);
    EXPECT_IT_ERROR(ret, UBS_ERR_NULL_POINTER);
    IT_LOG_INFO << "P0-FdList-NullPtr-01 done";
}

// ==================== ubs_mem_fd_delete P0 测试 ====================

// P0-FdDel-Ok-01: 创建后删除 (双节点)
void RunP0FdDelOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_fd_del01";
    ubs_mem_fd_desc_t fdDesc{};

    // 创建FD
    IT_LOG_INFO << "Creating FD for delete test: name=" << name;
    int32_t ret = sdk.MemFdCreate(name, fdSize, nullptr, 0, MEM_DISTANCE_L0, &fdDesc);
    ASSERT_IT_OK(ret);

    WaitForFdReady(sdk, name);

    // 删除FD
    IT_LOG_INFO << "Deleting FD: name=" << name;
    ret = sdk.MemFdDelete(name);
    EXPECT_IT_OK(ret);

    // 删除后get应返回NOT_EXIST
    ubs_mem_fd_desc_t getDesc{};
    ret = sdk.MemFdGet(name, &getDesc);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_NOT_EXIST);
    IT_LOG_INFO << "P0-FdDel-Ok-01 done";
}

// P0-FdDel-NotExist-01: 删除不存在 (双节点)
void RunP0FdDelNotExist01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_fd_del_notexist";

    IT_LOG_INFO << "Deleting non-existent FD: name=" << name;
    int32_t ret = sdk.MemFdDelete(name);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_NOT_EXIST);
    IT_LOG_INFO << "P0-FdDel-NotExist-01 done";
}

// P0-FdDel-Dup-01: 重复删除 (双节点)
void RunP0FdDelDup01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_fd_deldup01";
    ubs_mem_fd_desc_t fdDesc{};

    // 创建FD
    IT_LOG_INFO << "Creating FD for duplicate delete test: name=" << name;
    int32_t ret = sdk.MemFdCreate(name, fdSize, nullptr, 0, MEM_DISTANCE_L0, &fdDesc);
    ASSERT_IT_OK(ret);

    WaitForFdReady(sdk, name);

    // 第一次删除
    IT_LOG_INFO << "Deleting FD first time: name=" << name;
    ret = sdk.MemFdDelete(name);
    EXPECT_IT_OK(ret);

    // 第二次删除（重复）
    IT_LOG_INFO << "Deleting FD second time (duplicate): name=" << name;
    ret = sdk.MemFdDelete(name);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_NOT_EXIST);
    IT_LOG_INFO << "P0-FdDel-Dup-01 done";
}

// P0-FdDel-OverLen-01: name超长 (双节点)
void RunP0FdDelOverLen01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    std::string overLenName(48, 'a');

    IT_LOG_INFO << "Deleting FD with over-length name";
    int32_t ret = sdk.MemFdDelete(overLenName.c_str());
    EXPECT_IT_ERROR(ret, UBS_ERR_INVALID_ARG) << "name超长应返回错误";
    IT_LOG_INFO << "P0-FdDel-OverLen-01 done";
}

// ==================== ubs_mem_fd_get_memid_by_import P0 测试 ====================

// P0-FdMemidByImport-Fld-01: 创建后查询字段 (双节点)
void RunP0FdMemidByImportFld01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_fd_memid01";
    ubs_mem_fd_desc_t fdDesc{};

    // 创建FD
    IT_LOG_INFO << "Creating FD for memid query: name=" << name;
    int32_t ret = sdk.MemFdCreate(name, fdSize, nullptr, 0, MEM_DISTANCE_L0, &fdDesc);
    ASSERT_IT_OK(ret);

    WaitForFdReady(sdk, name);

    // 获取FD详情以获得import memid
    ubs_mem_fd_desc_t verifyDesc{};
    ret = sdk.MemFdGet(name, &verifyDesc);
    ASSERT_IT_OK(ret);
    ASSERT_GT(verifyDesc.memid_cnt, 0u);

    // 通过import memid查询export memid
    uint64_t importMemid = verifyDesc.memids[0];
    ubs_mem_export_memid_t memInfo{};
    IT_LOG_INFO << "Querying export memid by import memid: " << importMemid;
    ret = ubs_mem_fd_get_memid_by_import(name, importMemid, &memInfo);
    EXPECT_IT_OK(ret);
    EXPECT_GT(memInfo.export_slot_id, 0u);
    EXPECT_EQ(memInfo.export_slot_id, verifyDesc.export_node.slot_id);
    EXPECT_GT(memInfo.export_memid, 0ull);
    IT_LOG_INFO << "export_slot_id=" << memInfo.export_slot_id << ", export_memid=" << memInfo.export_memid;

    // 清理
    ret = sdk.MemFdDelete(name);
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "P0-FdMemidByImport-Fld-01 done";
}

// P0-FdMemidByImport-NotExist-01: name不存在 (双节点)
void RunP0FdMemidByImportNotExist01(ubse::it::infra::ItCluster& cluster)
{
    const char* name = "it_p0_fd_memid_notexist";
    ubs_mem_export_memid_t memInfo{};

    IT_LOG_INFO << "Querying export memid for non-existent FD: name=" << name;
    int32_t ret = ubs_mem_fd_get_memid_by_import(name, 1, &memInfo);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_NOT_EXIST);
    IT_LOG_INFO << "P0-FdMemidByImport-NotExist-01 done";
}

// ==================== ubs_mem_fd_fault_register P0 测试 ====================

// P0-FdFaultReg-NullPtr-01: NULL handler (单节点)
void RunP0FdFaultRegNullPtr01(ubse::it::infra::ItCluster& cluster)
{
    IT_LOG_INFO << "Registering FD fault handler with NULL";
    int32_t ret = ubs_mem_fd_fault_register(nullptr);
    EXPECT_IT_ERROR(ret, UBS_ERR_NULL_POINTER);
    IT_LOG_INFO << "P0-FdFaultReg-NullPtr-01 done";
}

// ==================== NUMA 函数（来自 mem_numa） ====================

// ==================== ubs_mem_numastat_get ====================

// P0-NumaStatGet-Fld-01: 本节点字段校验 (单节点)
void RunP0NumaStatGetFld01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");

    // 服务端按 nodeId 解析查询节点，CLOS 组网下 slot_id 与 nodeId 不同源
    ubs_mem_numastat_t* numaMems = nullptr;
    uint32_t numaMemCnt = 0;
    int32_t ret = sdk.MemNumastatGet(NodeIdOf(cluster, "1"), &numaMems, &numaMemCnt);
    ASSERT_IT_OK(ret);
    ASSERT_NE(numaMems, nullptr);
    ASSERT_GT(numaMemCnt, 0u);

    // 字段校验
    for (uint32_t i = 0; i < numaMemCnt; i++) {
        EXPECT_GT(numaMems[i].mem_total, 0ull) << "numa[" << i << "] mem_total should be > 0";
        EXPECT_LE(numaMems[i].mem_free, numaMems[i].mem_total) << "numa[" << i << "] mem_free should be <= mem_total";
        EXPECT_GE(numaMems[i].huge_pages_2M, numaMems[i].free_huge_pages_2M)
            << "numa[" << i << "] huge_pages_2M should be >= free_huge_pages_2M";
        EXPECT_GE(numaMems[i].huge_pages_1G, numaMems[i].free_huge_pages_1G)
            << "numa[" << i << "] huge_pages_1G should be >= free_huge_pages_1G";
    }

    free(numaMems);
    IT_LOG_INFO << "P0-NumaStatGet-Fld-01 passed: numa_mem_cnt=" << numaMemCnt;
}

// P0-NumaStatGet-NotExist-01: 不存在的slot_id (单节点)
void RunP0NumaStatGetNotExist01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");

    ubs_mem_numastat_t* numaMems = nullptr;
    uint32_t numaMemCnt = 0;
    int32_t ret = sdk.MemNumastatGet(9999, &numaMems, &numaMemCnt);
    EXPECT_EQ(ret, UBSE_ERR_NODE_NOT_EXIST) << "NumastatGet with non-existent slot_id should return NODE_NOT_EXISTS";

    IT_LOG_INFO << "P0-NumaStatGet-NotExist-01 passed: ret=" << ret;
}

// P0-NumaStatGet-NullPtr-01: 空指针 (单节点)
void RunP0NumaStatGetNullPtr01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");

    ubs_mem_numastat_t* numaMems = nullptr;
    uint32_t numaMemCnt = 0;

    EXPECT_EQ(sdk.MemNumastatGet(1, nullptr, &numaMemCnt), UBS_ERR_NULL_POINTER)
        << "numa_mems=null should return NULL_POINTER";
    EXPECT_EQ(sdk.MemNumastatGet(1, &numaMems, nullptr), UBS_ERR_NULL_POINTER)
        << "numa_mem_cnt=null should return NULL_POINTER";

    IT_LOG_INFO << "P0-NumaStatGet-NullPtr-01 passed";
}

// ==================== ubs_mem_numa_create ====================

// P0-NumaCreate-Ok-01: 标准创建成功 (双节点)
void RunP0NumaCreateOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    uint32_t localNodeId = NodeIdOf(cluster, "1");
    const char* name = "it_p0_numa_create_ok";
    constexpr uint64_t borrowSize = 129ULL * 1024ULL * 1024ULL; // 129MB

    ubs_mem_numa_desc_t numaDesc{};
    int32_t ret = sdk.MemNumaCreate(name, borrowSize, MEM_DISTANCE_L0, &numaDesc);
    ASSERT_IT_OK(ret);

    // 直接验证出参字段
    EXPECT_STREQ(numaDesc.name, name);
    EXPECT_TRUE(numaDesc.mem_stage == UBSE_CREATING || numaDesc.mem_stage == UBSE_EXIST);
    EXPECT_EQ(numaDesc.size, ExpectedMemSize(cluster, borrowSize, blockSize));
    EXPECT_GE(numaDesc.numaid, 0);
    EXPECT_EQ(numaDesc.import_node.slot_id, localNodeId);
    EXPECT_GT(numaDesc.export_node.slot_id, 0u);
    EXPECT_NE(numaDesc.export_node.slot_id, numaDesc.import_node.slot_id);

    // 清理
    ret = sdk.MemNumaDelete(name);
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "P0-NumaCreate-Ok-01 passed";
}

// P0-NumaCreate-OverLen-01: name超长 (双节点)
void RunP0NumaCreateOverLen01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");

    const char* longName = "it_p0_numa_overlen_name_aaaaaaaaaaaaaaaaaaaaaaaaaa";
    ubs_mem_numa_desc_t numaDesc{};
    int32_t ret = sdk.MemNumaCreate(longName, UBS_MEM_MIN_SIZE, MEM_DISTANCE_L0, &numaDesc);
    EXPECT_EQ(ret, UBS_ERR_INVALID_ARG) << "name超长应返回UBS_ERR_INVALID_ARG";

    IT_LOG_INFO << "P0-NumaCreate-OverLen-01 passed: ret=" << ret;
}

// P0-NumaCreate-InvalidVal-01: size < 4MB (双节点)
void RunP0NumaCreateInvalidVal01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");

    ubs_mem_numa_desc_t numaDesc{};
    int32_t ret = sdk.MemNumaCreate("it_p0_numa_invalid_val", 1, MEM_DISTANCE_L0, &numaDesc);
    EXPECT_EQ(ret, UBS_ENGINE_ERR_OUT_OF_RANGE) << "size < 4MB应返回OUT_OF_RANGE";

    IT_LOG_INFO << "P0-NumaCreate-InvalidVal-01 passed: ret=" << ret;
}

// P0-NumaCreate-Dup-01: 同名重复 (双节点)
void RunP0NumaCreateDup01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_numa_dup";

    ubs_mem_numa_desc_t numaDesc{};
    int32_t ret = sdk.MemNumaCreate(name, UBS_MEM_MIN_SIZE, MEM_DISTANCE_L0, &numaDesc);
    ASSERT_IT_OK(ret);

    // 同名重复创建
    ubs_mem_numa_desc_t dupDesc{};
    ret = sdk.MemNumaCreate(name, UBS_MEM_MIN_SIZE, MEM_DISTANCE_L0, &dupDesc);
    EXPECT_EQ(ret, UBS_ENGINE_ERR_EXISTED) << "同名重复创建应返回EXISTED";

    // 清理
    ret = sdk.MemNumaDelete(name);
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "P0-NumaCreate-Dup-01 passed";
}

// P0-NumaCreate-NullPtr-01: 空指针 (双节点)
void RunP0NumaCreateNullPtr01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");

    ubs_mem_numa_desc_t numaDesc{};
    EXPECT_EQ(sdk.MemNumaCreate(nullptr, UBS_MEM_MIN_SIZE, MEM_DISTANCE_L0, &numaDesc), UBS_ERR_NULL_POINTER)
        << "name=null should return NULL_POINTER";
    EXPECT_EQ(sdk.MemNumaCreate("it_p0_numa_nullptr", UBS_MEM_MIN_SIZE, MEM_DISTANCE_L0, nullptr), UBS_ERR_NULL_POINTER)
        << "numa_desc=null should return NULL_POINTER";

    IT_LOG_INFO << "P0-NumaCreate-NullPtr-01 passed";
}

// P0-NumaCreate-BoundMin-01: size=4MB (双节点)
void RunP0NumaCreateBoundMin01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    uint32_t localNodeId = NodeIdOf(cluster, "1");
    const char* name = "it_p0_numa_bound_min";

    ubs_mem_numa_desc_t numaDesc{};
    int32_t ret = sdk.MemNumaCreate(name, UBS_MEM_MIN_SIZE, MEM_DISTANCE_L0, &numaDesc);
    ASSERT_IT_OK(ret);

    // 直接验证出参字段
    EXPECT_TRUE(numaDesc.mem_stage == UBSE_CREATING || numaDesc.mem_stage == UBSE_EXIST);
    EXPECT_EQ(numaDesc.size, static_cast<uint64_t>(UBS_MEM_MIN_SIZE));
    EXPECT_EQ(numaDesc.import_node.slot_id, localNodeId);

    // 清理
    ret = sdk.MemNumaDelete(name);
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "P0-NumaCreate-BoundMin-01 passed";
}

// P0-NumaCreate-BoundMax-01: name=47字节 (双节点)
void RunP0NumaCreateBoundMax01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    uint32_t localNodeId = NodeIdOf(cluster, "1");
    std::string boundName(47, 'x');

    ubs_mem_numa_desc_t numaDesc{};
    int32_t ret = sdk.MemNumaCreate(boundName.c_str(), UBS_MEM_MIN_SIZE, MEM_DISTANCE_L0, &numaDesc);
    ASSERT_IT_OK(ret);

    // 直接验证出参字段
    EXPECT_TRUE(numaDesc.mem_stage == UBSE_CREATING || numaDesc.mem_stage == UBSE_EXIST);
    EXPECT_STREQ(numaDesc.name, boundName.c_str());
    EXPECT_EQ(numaDesc.import_node.slot_id, localNodeId);

    // 清理
    ret = sdk.MemNumaDelete(boundName.c_str());
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "P0-NumaCreate-BoundMax-01 passed";
}

// ==================== ubs_mem_numa_create_with_lender ====================

// P0-NumaCreateLender-Ok-01: 指定借出节点 (双节点/四节点)
void RunP0NumaCreateLenderOk01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    auto& sdk = cluster.GetSdkClient("1");
    uint32_t localNodeId = NodeIdOf(cluster, "1");

    // 通过topo链路获取借出节点的port_id/socket_id/numa_id
    ubs_mem_lender_t lender{};
    lender.slot_id = lenderNodeIdNum;
    ASSERT_TRUE(FillLenderInfo(cluster, sdk, lenderNodeId, lender)) << "Failed to fill lender info";
    lender.lender_size = 129ULL * 1024ULL * 1024ULL;

    const char* name = "it_p0_numa_lender_ok";

    ubs_mem_numa_desc_t numaDesc{};
    int32_t ret = ubs_mem_numa_create_with_lender(name, &lender, 1, &numaDesc);
    ASSERT_IT_OK(ret);

    // 直接验证出参字段
    EXPECT_STREQ(numaDesc.name, name);
    EXPECT_TRUE(numaDesc.mem_stage == UBSE_CREATING || numaDesc.mem_stage == UBSE_EXIST);
    EXPECT_EQ(numaDesc.size, ExpectedMemSize(cluster, lender.lender_size, blockSize));
    EXPECT_GE(numaDesc.numaid, 0);
    EXPECT_EQ(numaDesc.export_node.slot_id, lenderNodeIdNum);
    // 校验导出节点的socket_id与topo指定一致
    bool socketFound = false;
    for (uint32_t s = 0; s < UBS_TOPO_SOCKET_NUM; s++) {
        if (numaDesc.export_node.socket_id[s] == lender.socket_id) {
            socketFound = true;
            break;
        }
    }
    EXPECT_TRUE(socketFound) << "export_node.socket_id should contain " << lender.socket_id;
    EXPECT_EQ(numaDesc.import_node.slot_id, localNodeId);
    EXPECT_NE(numaDesc.export_node.slot_id, numaDesc.import_node.slot_id);

    // 清理
    ret = sdk.MemNumaDelete(name);
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "P0-NumaCreateLender-Ok-01 passed";
}

// P0-NumaCreateLender-OverLen-01: name超长 (双节点)
void RunP0NumaCreateLenderOverLen01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    auto& sdk = cluster.GetSdkClient("1");

    // 通过topo链路获取借出节点的port_id/socket_id/numa_id
    ubs_mem_lender_t lender{};
    lender.slot_id = lenderNodeIdNum;
    ASSERT_TRUE(FillLenderInfo(cluster, sdk, lenderNodeId, lender)) << "Failed to fill lender info";
    lender.lender_size = fdSize;

    std::string overLenName(48, 'a');
    ubs_mem_numa_desc_t numaDesc{};

    int32_t ret = ubs_mem_numa_create_with_lender(overLenName.c_str(), &lender, 1, &numaDesc);
    EXPECT_EQ(ret, UBS_ERR_INVALID_ARG) << "name超长应返回INVALID_ARG";
    IT_LOG_INFO << "P0-NumaCreateLender-OverLen-01 passed";
}

// P0-NumaCreateLender-InvalidVal-01: lender_size < 4MB (双节点)
void RunP0NumaCreateLenderInvalidVal01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    auto& sdk = cluster.GetSdkClient("1");

    // 通过topo链路获取合法的socket_id/numa_id/port_id
    ubs_mem_lender_t lender{};
    lender.slot_id = lenderNodeIdNum;
    ASSERT_TRUE(FillLenderInfo(cluster, sdk, lenderNodeId, lender)) << "Failed to fill lender info";
    lender.lender_size = 1;
    ubs_mem_numa_desc_t numaDesc{};

    int32_t ret = ubs_mem_numa_create_with_lender("it_p0_numa_lender_inv01", &lender, 1, &numaDesc);
    EXPECT_EQ(ret, UBS_ENGINE_ERR_OUT_OF_RANGE) << "lender_size < 4MB应返回OUT_OF_RANGE";
    IT_LOG_INFO << "P0-NumaCreateLender-InvalidVal-01 passed";
}

// P0-NumaCreateLender-NullPtr-01: lender=NULL (双节点)
void RunP0NumaCreateLenderNullPtr01(ubse::it::infra::ItCluster& cluster)
{
    ubs_mem_numa_desc_t numaDesc{};

    int32_t ret = ubs_mem_numa_create_with_lender("it_p0_numa_lender_null", nullptr, 1, &numaDesc);
    EXPECT_EQ(ret, UBS_ERR_NULL_POINTER) << "lender=NULL with lender_cnt>0应返回NULL_POINTER";
    IT_LOG_INFO << "P0-NumaCreateLender-NullPtr-01 passed";
}

// P0-NumaCreateLender-NullPtr-02: name=NULL 或 numa_desc=NULL (双节点)
void RunP0NumaCreateLenderNullPtr02(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    auto& sdk = cluster.GetSdkClient("1");

    // 通过topo链路获取合法的socket_id/numa_id/port_id
    ubs_mem_lender_t lender{};
    lender.slot_id = lenderNodeIdNum;
    ASSERT_TRUE(FillLenderInfo(cluster, sdk, lenderNodeId, lender)) << "Failed to fill lender info";
    lender.lender_size = fdSize;
    ubs_mem_numa_desc_t numaDesc{};

    int32_t ret = ubs_mem_numa_create_with_lender(nullptr, &lender, 1, &numaDesc);
    EXPECT_EQ(ret, UBS_ERR_NULL_POINTER);
    ret = ubs_mem_numa_create_with_lender("it_p0_numa_lender_null02", &lender, 1, nullptr);
    EXPECT_EQ(ret, UBS_ERR_NULL_POINTER);
    IT_LOG_INFO << "P0-NumaCreateLender-NullPtr-02 passed";
}

// P0-NumaCreateLender-BadParam-01: 不存在的slot_id (双节点)
void RunP0NumaCreateLenderBadParam01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    auto& sdk = cluster.GetSdkClient("1");

    // 通过topo链路获取合法的socket_id/numa_id/port_id
    ubs_mem_lender_t lender{};
    lender.slot_id = lenderNodeIdNum;
    ASSERT_TRUE(FillLenderInfo(cluster, sdk, lenderNodeId, lender)) << "Failed to fill lender info";
    lender.lender_size = fdSize;
    lender.slot_id = 999;
    ubs_mem_numa_desc_t numaDesc{};

    int32_t ret = ubs_mem_numa_create_with_lender("it_p0_numa_lender_bad01", &lender, 1, &numaDesc);
    if (cluster.IsClos()) {
        // CLOS 下不做链路存在性校验，调度阶段按指定借出节点过滤不到候选
        EXPECT_EQ(ret, UBS_ENGINE_ERR_ALLOCATE) << "不存在的节点应返回UBS_ENGINE_ERR_ALLOCATE";
    } else {
        EXPECT_EQ(ret, UBS_ENGINE_ERR_LINK_NOT_EXIST) << "不存在的slot_id应返回UBS_ENGINE_ERR_LINK_NOT_EXIST";
    }
    IT_LOG_INFO << "P0-NumaCreateLender-BadParam-01 passed";
}

// P0-NumaCreateLender-Dup-01: 同名重复 (双节点)
void RunP0NumaCreateLenderDup01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    auto& sdk = cluster.GetSdkClient("1");

    // 通过topo链路获取借出节点的port_id/socket_id/numa_id
    ubs_mem_lender_t lender{};
    lender.slot_id = lenderNodeIdNum;
    ASSERT_TRUE(FillLenderInfo(cluster, sdk, lenderNodeId, lender)) << "Failed to fill lender info";
    lender.lender_size = fdSize;

    const char* name = "it_p0_numa_lender_dup";

    ubs_mem_numa_desc_t numaDesc{};
    ASSERT_IT_OK(ubs_mem_numa_create_with_lender(name, &lender, 1, &numaDesc));

    ubs_mem_numa_desc_t dupDesc{};
    int32_t ret = ubs_mem_numa_create_with_lender(name, &lender, 1, &dupDesc);
    EXPECT_EQ(ret, UBS_ENGINE_ERR_EXISTED);

    sdk.MemNumaDelete(name);
    IT_LOG_INFO << "P0-NumaCreateLender-Dup-01 passed";
}

// P0-NumaCreateLender-BoundMax-01: lender_cnt=4 (双节点)
void RunP0NumaCreateLenderBoundMax01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    auto& sdk = cluster.GetSdkClient("1");
    uint32_t localNodeId = NodeIdOf(cluster, "1");

    // 通过topo链路获取借出节点的port_id/socket_id/numa_id
    ubs_mem_lender_t tmpl{};
    tmpl.slot_id = lenderNodeIdNum;
    ASSERT_TRUE(FillLenderInfo(cluster, sdk, lenderNodeId, tmpl)) << "Failed to fill lender info";

    const char* name = "it_p0_numa_lender_max";
    ubs_mem_lender_t lenders[UBS_MEM_MAX_LENDER_CNT]{};
    for (uint32_t i = 0; i < UBS_MEM_MAX_LENDER_CNT; i++) {
        lenders[i].slot_id = lenderNodeIdNum;
        lenders[i].socket_id = tmpl.socket_id;
        lenders[i].numa_id = tmpl.numa_id;
        lenders[i].lender_size = fdSize;
        lenders[i].port_id = tmpl.port_id;
    }

    ubs_mem_numa_desc_t numaDesc{};
    int32_t ret = ubs_mem_numa_create_with_lender(name, lenders, UBS_MEM_MAX_LENDER_CNT, &numaDesc);
    ASSERT_IT_OK(ret);

    // 直接验证出参字段
    EXPECT_TRUE(numaDesc.mem_stage == UBSE_CREATING || numaDesc.mem_stage == UBSE_EXIST);
    EXPECT_EQ(numaDesc.export_node.slot_id, lenderNodeIdNum);
    EXPECT_EQ(numaDesc.import_node.slot_id, localNodeId);

    // 清理
    ret = sdk.MemNumaDelete(name);
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "P0-NumaCreateLender-BoundMax-01 passed";
}

// ==================== ubs_mem_numa_create_with_candidate ====================

// P0-NumaCreateCandidate-Ok-01: 指定候选节点 (双节点)
void RunP0NumaCreateCandidateOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    uint32_t localNodeId = NodeIdOf(cluster, "1");

    const auto& nodeIds = cluster.GetNodeIds();
    uint32_t slotIds[4]{};
    uint32_t slotCnt = 0;
    if (nodeIds.size() >= 4) {
        slotIds[slotCnt++] = NodeIdOf(cluster, "3");
        slotIds[slotCnt++] = NodeIdOf(cluster, "4");
    } else {
        slotIds[slotCnt++] = NodeIdOf(cluster, "2");
    }

    const char* name = "it_p0_numa_candidate_ok";
    constexpr uint64_t borrowSize = 129ULL * 1024ULL * 1024ULL;
    ubs_mem_numa_desc_t numaDesc{};

    int32_t ret = ubs_mem_numa_create_with_candidate(name, borrowSize, slotIds, slotCnt, &numaDesc);
    ASSERT_IT_OK(ret);

    // 直接验证出参字段
    EXPECT_STREQ(numaDesc.name, name);
    EXPECT_TRUE(numaDesc.mem_stage == UBSE_CREATING || numaDesc.mem_stage == UBSE_EXIST);
    EXPECT_EQ(numaDesc.size, ExpectedMemSize(cluster, borrowSize, blockSize));
    EXPECT_GE(numaDesc.numaid, 0);
    bool inSlotIds = false;
    for (uint32_t i = 0; i < slotCnt; i++) {
        if (numaDesc.export_node.slot_id == slotIds[i]) {
            inSlotIds = true;
            break;
        }
    }
    EXPECT_TRUE(inSlotIds);
    EXPECT_EQ(numaDesc.import_node.slot_id, localNodeId);
    EXPECT_NE(numaDesc.export_node.slot_id, numaDesc.import_node.slot_id);

    // 清理
    sdk.MemNumaDelete(name);
    IT_LOG_INFO << "P0-NumaCreateCandidate-Ok-01 passed";
}

// P0-NumaCreateCandidate-OverLen-01: name超长 (双节点)
void RunP0NumaCreateCandidateOverLen01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string candidateNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t slotIds[1] = {NodeIdOf(cluster, candidateNodeId)};

    std::string overLenName(48, 'a');
    ubs_mem_numa_desc_t numaDesc{};

    int32_t ret = ubs_mem_numa_create_with_candidate(overLenName.c_str(), fdSize, slotIds, 1, &numaDesc);
    EXPECT_EQ(ret, UBS_ERR_INVALID_ARG) << "name超长应返回INVALID_ARG";
    IT_LOG_INFO << "P0-NumaCreateCandidate-OverLen-01 passed";
}

// P0-NumaCreateCandidate-InvalidVal-01: size < 4MB (双节点)
void RunP0NumaCreateCandidateInvalidVal01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string candidateNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t slotIds[1] = {NodeIdOf(cluster, candidateNodeId)};

    ubs_mem_numa_desc_t numaDesc{};

    int32_t ret = ubs_mem_numa_create_with_candidate("it_p0_numa_cand_inv01", 1, slotIds, 1, &numaDesc);
    EXPECT_EQ(ret, UBS_ENGINE_ERR_OUT_OF_RANGE) << "size < 4MB应返回OUT_OF_RANGE";
    IT_LOG_INFO << "P0-NumaCreateCandidate-InvalidVal-01 passed";
}

// P0-NumaCreateCandidate-NullPtr-01: 空指针 (双节点)
void RunP0NumaCreateCandidateNullPtr01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string candidateNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t slotIds[1] = {NodeIdOf(cluster, candidateNodeId)};

    ubs_mem_numa_desc_t numaDesc{};

    int32_t ret = ubs_mem_numa_create_with_candidate(nullptr, fdSize, slotIds, 1, &numaDesc);
    EXPECT_EQ(ret, UBS_ERR_NULL_POINTER);
    ret = ubs_mem_numa_create_with_candidate("it_p0_numa_cand_null01", fdSize, slotIds, 1, nullptr);
    EXPECT_EQ(ret, UBS_ERR_NULL_POINTER);
    IT_LOG_INFO << "P0-NumaCreateCandidate-NullPtr-01 passed";
}

// P0-NumaCreateCandidate-BadParam-01: 不存在的slot_id (双节点)
void RunP0NumaCreateCandidateBadParam01(ubse::it::infra::ItCluster& cluster)
{
    uint32_t slotIds[1] = {999};
    ubs_mem_numa_desc_t numaDesc{};

    int32_t ret = ubs_mem_numa_create_with_candidate("it_p0_numa_cand_bad01", fdSize, slotIds, 1, &numaDesc);
    EXPECT_EQ(ret, UBS_ENGINE_ERR_ALLOCATE) << "不存在的slot_id应返回ALLOCATE";
    IT_LOG_INFO << "P0-NumaCreateCandidate-BadParam-01 passed";
}

// P0-NumaCreateCandidate-Dup-01: 同名重复 (双节点)
void RunP0NumaCreateCandidateDup01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    uint32_t slotIds[4]{};
    uint32_t slotCnt = 0;
    if (nodeIds.size() >= 4) {
        slotIds[slotCnt++] = NodeIdOf(cluster, "3");
        slotIds[slotCnt++] = NodeIdOf(cluster, "4");
    } else {
        slotIds[slotCnt++] = NodeIdOf(cluster, "2");
    }

    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_numa_cand_dup";
    ubs_mem_numa_desc_t numaDesc{};

    ASSERT_IT_OK(ubs_mem_numa_create_with_candidate(name, fdSize, slotIds, slotCnt, &numaDesc));

    ubs_mem_numa_desc_t dupDesc{};
    int32_t ret = ubs_mem_numa_create_with_candidate(name, fdSize, slotIds, slotCnt, &dupDesc);
    EXPECT_EQ(ret, UBS_ENGINE_ERR_EXISTED);

    ret = sdk.MemNumaDelete(name);
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "P0-NumaCreateCandidate-Dup-01 passed";
}

// ==================== ubs_mem_numa_get ====================

// P0-NumaGet-NotExist-01: 查询不存在 (单节点)
void RunP0NumaGetNotExist01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");

    ubs_mem_numa_desc_t numaDesc{};
    int32_t ret = sdk.MemNumaGet("it_p0_numa_not_exist", &numaDesc);
    EXPECT_EQ(ret, UBS_ENGINE_ERR_NOT_EXIST) << "查询不存在的numa应返回NOT_EXIST";

    IT_LOG_INFO << "P0-NumaGet-NotExist-01 passed";
}

// P0-NumaGet-NullPtr-01: 空指针 (单节点)
void RunP0NumaGetNullPtr01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");

    EXPECT_EQ(sdk.MemNumaGet("it_p0_numa_get_null", nullptr), UBS_ERR_NULL_POINTER)
        << "numa_desc=null should return NULL_POINTER";

    IT_LOG_INFO << "P0-NumaGet-NullPtr-01 passed";
}

// ==================== ubs_mem_numa_list ====================

// P0-NumaList-Ok-01: 空时查询 + 创建后查询验证 (双节点)
void RunP0NumaListOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    uint32_t localNodeId = NodeIdOf(cluster, "1");

    // 第一步：空时调用NumaList，验证接口可用
    ubs_mem_numa_desc_t* numaDescs = nullptr;
    uint32_t numaDescCnt = 0;
    int32_t ret = ubs_mem_numa_list(&numaDescs, &numaDescCnt);
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "Empty NumaList ok, cnt=" << numaDescCnt;
    if (numaDescs != nullptr) {
        free(numaDescs);
        numaDescs = nullptr;
    }

    // 第二步：创建2个NUMA
    const char* names[] = {"it_p0_numalist_01", "it_p0_numalist_02"};
    constexpr uint64_t sizes[] = {fdSize, fdSize129M};
    ubs_mem_numa_desc_t createDescs[2]{};

    for (int i = 0; i < 2; i++) {
        IT_LOG_INFO << "Creating NUMA: name=" << names[i] << ", size=" << sizes[i];
        ret = sdk.MemNumaCreate(names[i], sizes[i], MEM_DISTANCE_L0, &createDescs[i]);
        ASSERT_IT_OK(ret);
    }

    // 第三步：再次调用NumaList
    ret = ubs_mem_numa_list(&numaDescs, &numaDescCnt);
    ASSERT_IT_OK(ret);
    ASSERT_GE(numaDescCnt, 2u);
    IT_LOG_INFO << "NumaList after create returned " << numaDescCnt << " entries";

    // 逐条校验字段
    for (uint32_t i = 0; i < numaDescCnt; i++) {
        IT_LOG_INFO << "NumaList[" << i << "]: name=" << numaDescs[i].name << ", mem_stage=" << numaDescs[i].mem_stage
                    << ", size=" << numaDescs[i].size << ", import_slot=" << numaDescs[i].import_node.slot_id
                    << ", export_slot=" << numaDescs[i].export_node.slot_id;

        EXPECT_TRUE(numaDescs[i].mem_stage == UBSE_CREATING || numaDescs[i].mem_stage == UBSE_EXIST);
        EXPECT_GT(numaDescs[i].size, 0ull);
        EXPECT_GE(numaDescs[i].numaid, 0);
        EXPECT_EQ(numaDescs[i].import_node.slot_id, localNodeId);
        EXPECT_GT(numaDescs[i].export_node.slot_id, 0u);
        EXPECT_NE(numaDescs[i].export_node.slot_id, numaDescs[i].import_node.slot_id);
    }

    // 验证创建的2个NUMA都在列表中且size一致
    for (int j = 0; j < 2; j++) {
        bool found = false;
        for (uint32_t i = 0; i < numaDescCnt; i++) {
            if (strcmp(numaDescs[i].name, names[j]) == 0) {
                found = true;
                EXPECT_EQ(numaDescs[i].size, ExpectedMemSize(cluster, sizes[j], blockSize));
                break;
            }
        }
        EXPECT_TRUE(found) << "NUMA " << names[j] << " not found in list";
    }

    if (numaDescs != nullptr) {
        free(numaDescs);
    }

    // 清理
    for (int i = 0; i < 2; i++) {
        sdk.MemNumaDelete(names[i]);
    }
    IT_LOG_INFO << "P0-NumaList-Ok-01 done";
}

// P0-NumaList-NullPtr-01: 空指针 (双节点)
void RunP0NumaListNullPtr01(ubse::it::infra::ItCluster& cluster)
{
    ubs_mem_numa_desc_t* numaDescs = nullptr;
    uint32_t numaDescCnt = 0;

    EXPECT_EQ(ubs_mem_numa_list(nullptr, &numaDescCnt), UBS_ERR_NULL_POINTER)
        << "numa_descs=null should return NULL_POINTER";
    EXPECT_EQ(ubs_mem_numa_list(&numaDescs, nullptr), UBS_ERR_NULL_POINTER)
        << "numa_desc_cnt=null should return NULL_POINTER";

    IT_LOG_INFO << "P0-NumaList-NullPtr-01 passed";
}

// ==================== ubs_mem_numa_delete ====================

// P0-NumaDel-Ok-01: 创建后删除 (双节点)
void RunP0NumaDelOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_numa_del_ok";

    // 创建NUMA
    ubs_mem_numa_desc_t numaDesc{};
    int32_t ret = sdk.MemNumaCreate(name, UBS_MEM_MIN_SIZE, MEM_DISTANCE_L0, &numaDesc);
    ASSERT_IT_OK(ret);

    // 等待UBSE_EXIST就绪
    for (auto i = 0; i < 60; i++) {
        sleep(1);
        ubs_mem_numa_desc_t desc{};
        ret = sdk.MemNumaGet(name, &desc);
        if (ret == UBS_SUCCESS && desc.mem_stage == UBSE_EXIST) {
            break;
        }
    }

    // 删除NUMA
    ret = sdk.MemNumaDelete(name);
    EXPECT_IT_OK(ret);

    IT_LOG_INFO << "P0-NumaDel-Ok-01 passed";
}

// P0-NumaDel-NotExist-01: 删除不存在 (单节点)
void RunP0NumaDelNotExist01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");

    int32_t ret = sdk.MemNumaDelete("it_p0_numa_del_notexist");
    EXPECT_EQ(ret, UBS_ENGINE_ERR_NOT_EXIST) << "删除不存在的numa应返回NOT_EXIST";

    IT_LOG_INFO << "P0-NumaDel-NotExist-01 passed";
}

// P0-NumaDel-Dup-01: 重复删除 (双节点)
void RunP0NumaDelDup01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_numa_del_dup";

    // 创建NUMA
    ubs_mem_numa_desc_t numaDesc{};
    int32_t ret = sdk.MemNumaCreate(name, UBS_MEM_MIN_SIZE, MEM_DISTANCE_L0, &numaDesc);
    ASSERT_IT_OK(ret);

    // 等待UBSE_EXIST就绪
    for (auto i = 0; i < 60; i++) {
        sleep(1);
        ubs_mem_numa_desc_t desc{};
        ret = sdk.MemNumaGet(name, &desc);
        if (ret == UBS_SUCCESS && desc.mem_stage == UBSE_EXIST) {
            break;
        }
    }

    // 第一次删除
    ret = sdk.MemNumaDelete(name);
    EXPECT_IT_OK(ret);

    // 等待删除完成
    for (auto i = 0; i < 60; i++) {
        sleep(1);
        ubs_mem_numa_desc_t desc{};
        int32_t getRet = sdk.MemNumaGet(name, &desc);
        if (getRet == UBS_ENGINE_ERR_NOT_EXIST) {
            break;
        }
    }

    // 第二次删除，应返回NOT_EXIST
    ret = sdk.MemNumaDelete(name);
    EXPECT_EQ(ret, UBS_ENGINE_ERR_NOT_EXIST) << "重复删除应返回NOT_EXIST";

    IT_LOG_INFO << "P0-NumaDel-Dup-01 passed";
}

// P0-NumaDel-OverLen-01: name超长 (单节点)
void RunP0NumaDelOverLen01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");

    // UBS_MEM_MAX_NAME_LENGTH=48, 构造48字符的name
    const char* longName = "it_p0_numa_del_overlen_aaaaaaaaaaaaaaaaaaaaaaaaaa";
    int32_t ret = sdk.MemNumaDelete(longName);
    EXPECT_EQ(ret, UBS_ERR_INVALID_ARG) << "name超长应返回UBS_ERR_INVALID_ARG";

    IT_LOG_INFO << "P0-NumaDel-OverLen-01 passed";
}

// ==================== ubs_mem_numa_get_memid_by_import ====================

// P0-NumaMemidByImport-Fld-01: 创建后查询字段 (双节点)
void RunP0NumaMemidByImportFld01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_numa_memid_fld";

    // 创建NUMA
    ubs_mem_numa_desc_t numaDesc{};
    int32_t ret = sdk.MemNumaCreate(name, UBS_MEM_MIN_SIZE, MEM_DISTANCE_L0, &numaDesc);
    ASSERT_IT_OK(ret);

    // 等待UBSE_EXIST就绪
    for (auto i = 0; i < 60; i++) {
        sleep(1);
        ubs_mem_numa_desc_t desc{};
        ret = sdk.MemNumaGet(name, &desc);
        if (ret == UBS_SUCCESS && desc.mem_stage == UBSE_EXIST) {
            break;
        }
    }

    // 获取numa描述信息
    ubs_mem_numa_desc_t verifyDesc{};
    ret = sdk.MemNumaGet(name, &verifyDesc);
    ASSERT_IT_OK(ret);
    EXPECT_EQ(verifyDesc.mem_stage, UBSE_EXIST);
    EXPECT_GE(verifyDesc.numaid, 0);
    EXPECT_EQ(verifyDesc.size, ExpectedMemSize(cluster, UBS_MEM_MIN_SIZE, blockSize));
    EXPECT_GT(verifyDesc.export_node.slot_id, 0u);

    // 通过get_memid_by_import查询导出端memid
    ubs_mem_export_memid_t memInfo{};

    // 使用numaid作为import_memid进行查询
    ret = ubs_mem_numa_get_memid_by_import(name, static_cast<uint64_t>(verifyDesc.numaid), &memInfo);
    if (ret == UBS_SUCCESS) {
        EXPECT_GT(memInfo.export_slot_id, 0u);
        EXPECT_GT(memInfo.export_memid, 0ull);
    }

    // 清理：删除NUMA
    ret = sdk.MemNumaDelete(name);
    EXPECT_IT_OK(ret);

    IT_LOG_INFO << "P0-NumaMemidByImport-Fld-01 passed";
}

// P0-NumaMemidByImport-NotExist-01: name不存在 (单节点)
void RunP0NumaMemidByImportNotExist01(ubse::it::infra::ItCluster& cluster)
{
    ubs_mem_export_memid_t memInfo{};

    int32_t ret = ubs_mem_numa_get_memid_by_import("it_p0_numa_memid_notexist", 0, &memInfo);
    EXPECT_EQ(ret, UBS_ENGINE_ERR_NOT_EXIST) << "name不存在应返回NOT_EXIST";

    IT_LOG_INFO << "P0-NumaMemidByImport-NotExist-01 passed";
}

// ==================== ubs_mem_numa_fault_register ====================

// P0-NumaFaultReg-NullPtr-01: NULL handler (单节点)
void RunP0NumaFaultRegNullPtr01(ubse::it::infra::ItCluster& cluster)
{
    int32_t ret = ubs_mem_numa_fault_register(nullptr);
    EXPECT_NE(ret, UBS_SUCCESS) << "NULL handler should fail";

    IT_LOG_INFO << "P0-NumaFaultReg-NullPtr-01 passed: ret=" << ret;
}

// ==================== SHM 函数（来自 mem_shm，排除 shm_fault_get） ====================

// ==================== ubs_mem_shm_create ====================

// 标准创建 (双节点/四节点，region参数化)
void RunP0ShmCreateOk01(ubse::it::infra::ItCluster& cluster, const std::vector<std::string>& regionNodeIds)
{
    // 使用region中第一个节点作为SDK调用节点
    auto& sdk = cluster.GetSdkClient(regionNodeIds[0]);
    const char* name = "it_p0_shm_create_ok";
    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};

    ubs_mem_nodes_t region{};
    region.node_cnt = static_cast<uint32_t>(regionNodeIds.size());
    for (size_t i = 0; i < regionNodeIds.size(); ++i) {
        region.slot_ids[i] = NodeIdOf(cluster, regionNodeIds[i]);
    }

    constexpr uint64_t shmSize128M = 128ULL * 1024ULL * 1024ULL; // SHM要求size对齐unit_size(128MB)
    IT_LOG_INFO << "Creating SHM: name=" << name << ", size=" << shmSize128M;
    int32_t ret = sdk.MemShmCreate(name, shmSize128M, usrInfo, 0, &region, nullptr);
    ASSERT_IT_OK(ret);

    // 等待就绪
    ret = WaitForShmReady(sdk, name);
    EXPECT_IT_OK(ret);

    // 验证属性
    ubs_mem_shm_desc_t* desc = nullptr;
    ret = sdk.MemShmGet(name, &desc);
    EXPECT_IT_OK(ret);
    if (desc != nullptr) {
        EXPECT_TRUE(desc->mem_stage == UBSE_CREATING || desc->mem_stage == UBSE_EXIST)
            << "mem_stage should be CREATING or EXIST, actual: " << desc->mem_stage;
        EXPECT_EQ(desc->mem_size, shmSize128M) << "mem_size should equal input size";
        EXPECT_GT(desc->unit_size, static_cast<size_t>(0)) << "unit_size should be > 0";
        EXPECT_STREQ(desc->name, name);
        EXPECT_GT(desc->export_node.slot_id, 0u) << "export_node.slot_id should be > 0";
        auto inRegion = std::any_of(region.slot_ids, region.slot_ids + region.node_cnt,
                                    [&](uint32_t id) { return id == desc->export_node.slot_id; });
        EXPECT_TRUE(inRegion) << "export_node.slot_id=" << desc->export_node.slot_id << " should be in region nodes";
        free(desc);
    }

    // 清理
    ret = sdk.MemShmDelete(name);
    EXPECT_IT_OK(ret);

    IT_LOG_INFO << "RunP0ShmCreateOk01 done";
}

// 指定provider创建 (双节点/四节点，验证export_node在provider集合中)
// 指定provider创建 (双节点，region={1,2}, provider={2})
void RunP0ShmCreateWithProviderOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_shm_create_provider";
    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};

    ubs_mem_nodes_t region{};
    region.node_cnt = 2;
    region.slot_ids[0] = NodeIdOf(cluster, "1");
    region.slot_ids[1] = NodeIdOf(cluster, "2");

    ubs_mem_nodes_t provider{};
    provider.node_cnt = 1;
    provider.slot_ids[0] = NodeIdOf(cluster, "2");

    constexpr uint64_t shmSize128M = 128ULL * 1024ULL * 1024ULL;
    IT_LOG_INFO << "Creating SHM with provider: name=" << name << ", size=" << shmSize128M;
    int32_t ret = sdk.MemShmCreate(name, shmSize128M, usrInfo, 0, &region, &provider);
    ASSERT_IT_OK(ret);

    // 等待就绪
    ret = WaitForShmReady(sdk, name);
    EXPECT_IT_OK(ret);

    // 验证属性
    ubs_mem_shm_desc_t* desc = nullptr;
    ret = sdk.MemShmGet(name, &desc);
    EXPECT_IT_OK(ret);
    if (desc != nullptr) {
        EXPECT_TRUE(desc->mem_stage == UBSE_CREATING || desc->mem_stage == UBSE_EXIST)
            << "mem_stage should be CREATING or EXIST, actual: " << desc->mem_stage;
        EXPECT_EQ(desc->mem_size, shmSize128M) << "mem_size should equal input size";
        EXPECT_GT(desc->unit_size, static_cast<size_t>(0)) << "unit_size should be > 0";
        EXPECT_STREQ(desc->name, name);
        EXPECT_GT(desc->export_node.slot_id, 0u) << "export_node.slot_id should be > 0";
        // 导出节点必须在provider集合中
        auto inProvider = std::any_of(provider.slot_ids, provider.slot_ids + provider.node_cnt,
                                      [&](uint32_t id) { return id == desc->export_node.slot_id; });
        EXPECT_TRUE(inProvider) << "export_node.slot_id=" << desc->export_node.slot_id
                                << " should be in provider nodes";
        free(desc);
    }

    // 清理
    ret = sdk.MemShmDelete(name);
    EXPECT_IT_OK(ret);

    IT_LOG_INFO << "RunP0ShmCreateWithProviderOk01 done";
}

// name超长 (双节点)
void RunP0ShmCreateOverLen01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    // 48字符的name，超出UBS_MEM_MAX_NAME_LENGTH限制
    const char* name = "it_p0_shm_name_way_too_long_for_the_max_limit_x_";
    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};

    IT_LOG_INFO << "Creating SHM with overlen name: " << name;
    int32_t ret = sdk.MemShmCreate(name, shmSize, usrInfo, 0, nullptr, nullptr);
    EXPECT_IT_ERROR(ret, UBS_ERR_INVALID_ARG);

    IT_LOG_INFO << "RunP0ShmCreateOverLen01 done";
}

// size < 4MB (双节点)
void RunP0ShmCreateInvalidVal01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_shm_inv_val";
    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};
    constexpr uint64_t invalidSize = 1ULL * 1024ULL * 1024ULL; // 1MB，小于4MB

    IT_LOG_INFO << "Creating SHM with invalid size: " << invalidSize;
    int32_t ret = sdk.MemShmCreate(name, invalidSize, usrInfo, 0, nullptr, nullptr);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_OUT_OF_RANGE);

    IT_LOG_INFO << "RunP0ShmCreateInvalidVal01 done";
}

// 同名重复 (双节点)
void RunP0ShmCreateDup01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_shm_dup";
    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};

    ubs_mem_nodes_t region{};
    region.node_cnt = 2;
    region.slot_ids[0] = NodeIdOf(cluster, "1");
    region.slot_ids[1] = NodeIdOf(cluster, "2");

    // 第一次创建
    IT_LOG_INFO << "Creating SHM first time: name=" << name;
    int32_t ret = sdk.MemShmCreate(name, shmSize, usrInfo, 0, &region, nullptr);
    ASSERT_IT_OK(ret);

    // 等待就绪
    ret = WaitForShmReady(sdk, name);
    ASSERT_IT_OK(ret);

    // 第二次创建同名
    IT_LOG_INFO << "Creating SHM again with same name: " << name;
    ret = sdk.MemShmCreate(name, shmSize, usrInfo, 0, &region, nullptr);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_EXISTED);

    // 清理
    ret = sdk.MemShmDelete(name);
    EXPECT_IT_OK(ret);

    IT_LOG_INFO << "RunP0ShmCreateDup01 done";
}

// size > 256GB (双节点)
void RunP0ShmCreateInvalidVal02(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_shm_inval02";
    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};
    constexpr uint64_t tooLarge = 257ULL * 1024ULL * 1024ULL * 1024ULL;

    IT_LOG_INFO << "Creating SHM with size > 256GB: " << tooLarge;
    int32_t ret = sdk.MemShmCreate(name, tooLarge, usrInfo, 0, nullptr, nullptr);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_ALLOCATE) << "size > 256GB should return ALLOCATE";

    IT_LOG_INFO << "RunP0ShmCreateInvalidVal02 done";
}

// name=NULL (双节点)
void RunP0ShmCreateNullPtr01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};

    IT_LOG_INFO << "Creating SHM with name=NULL";
    int32_t ret = sdk.MemShmCreate(nullptr, shmSize, usrInfo, 0, nullptr, nullptr);
    EXPECT_IT_ERROR(ret, UBS_ERR_NULL_POINTER);

    IT_LOG_INFO << "RunP0ShmCreateNullPtr01 done";
}

// size=4MB 边界值 (双节点)
void RunP0ShmCreateBoundMin01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_shm_bound_min";
    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};

    ubs_mem_nodes_t region{};
    region.node_cnt = 2;
    region.slot_ids[0] = NodeIdOf(cluster, "1");
    region.slot_ids[1] = NodeIdOf(cluster, "2");

    IT_LOG_INFO << "Creating SHM with boundary min size: " << shmSize;
    int32_t ret = sdk.MemShmCreate(name, shmSize, usrInfo, 0, &region, nullptr);
    ASSERT_IT_OK(ret);

    // 等待就绪
    ret = WaitForShmReady(sdk, name);
    EXPECT_IT_OK(ret);

    // 验证属性
    ubs_mem_shm_desc_t* desc = nullptr;
    ret = sdk.MemShmGet(name, &desc);
    EXPECT_IT_OK(ret);
    if (desc != nullptr) {
        EXPECT_TRUE(desc->mem_stage == UBSE_CREATING || desc->mem_stage == UBSE_EXIST);
        EXPECT_EQ(desc->mem_size, shmSize) << "mem_size should equal 4MB";
        EXPECT_GT(desc->unit_size, static_cast<size_t>(0));
        free(desc);
    }

    // 清理
    ret = sdk.MemShmDelete(name);
    EXPECT_IT_OK(ret);

    IT_LOG_INFO << "RunP0ShmCreateBoundMin01 done";
}

// name=47字节 (双节点)
void RunP0ShmCreateBoundMax01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    std::string boundName(47, 'x');
    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};

    ubs_mem_nodes_t region{};
    region.node_cnt = 2;
    region.slot_ids[0] = NodeIdOf(cluster, "1");
    region.slot_ids[1] = NodeIdOf(cluster, "2");

    constexpr uint64_t shmSize128M = 128ULL * 1024ULL * 1024ULL;
    IT_LOG_INFO << "Creating SHM with boundary max name length: " << boundName.length();
    int32_t ret = sdk.MemShmCreate(boundName.c_str(), shmSize128M, usrInfo, 0, &region, nullptr);
    ASSERT_IT_OK(ret);

    ret = WaitForShmReady(sdk, boundName.c_str());
    EXPECT_IT_OK(ret);

    ubs_mem_shm_desc_t* desc = nullptr;
    ret = sdk.MemShmGet(boundName.c_str(), &desc);
    EXPECT_IT_OK(ret);
    if (desc != nullptr) {
        EXPECT_TRUE(desc->mem_stage == UBSE_CREATING || desc->mem_stage == UBSE_EXIST);
        EXPECT_STREQ(desc->name, boundName.c_str()) << "name should be fully preserved";
        EXPECT_EQ(desc->mem_size, shmSize128M);
        EXPECT_GT(desc->unit_size, static_cast<size_t>(0));
        free(desc);
    }

    ret = sdk.MemShmDelete(boundName.c_str());
    EXPECT_IT_OK(ret);
    IT_LOG_INFO << "RunP0ShmCreateBoundMax01 done";
}

// ==================== ubs_mem_shm_create_with_affinity ====================

// 不存在的socket_id (双节点)
void RunP0ShmCreateAffinityBadParam01(ubse::it::infra::ItCluster& cluster)
{
    const char* name = "it_p0_shm_affinity_bp";
    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};
    constexpr uint32_t badSocketId = 9999; // 不存在的socket_id

    ubs_mem_nodes_t region{};
    region.node_cnt = 2;
    region.slot_ids[0] = NodeIdOf(cluster, "1");
    region.slot_ids[1] = NodeIdOf(cluster, "2");

    IT_LOG_INFO << "Creating SHM with affinity bad param: socket_id=" << badSocketId;
    // 直接调用C API
    int32_t ret = ubs_mem_shm_create_with_affinity(name, shmSize, badSocketId, usrInfo, 0, &region, nullptr);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_SHM_AFFINITY_PARAMS_ABNORMAL);

    IT_LOG_INFO << "RunP0ShmCreateAffinityBadParam01 done";
}

// ==================== ubs_mem_shm_create_with_lender ====================

// P0-ShmCreateLender-Ok-01: 指定借出节点 (双/四节点)
void RunP0ShmCreateLenderOk01(ubse::it::infra::ItCluster& cluster, const std::vector<std::string>& regionNodeIds)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    auto& sdk = cluster.GetSdkClient("1");

    ubs_mem_lender_t lender{};
    lender.slot_id = lenderNodeIdNum;
    ASSERT_TRUE(FillLenderInfo(cluster, sdk, lenderNodeId, lender)) << "Failed to fill lender info";
    lender.lender_size = 128ULL * 1024ULL * 1024ULL;

    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};

    ubs_mem_nodes_t region{};
    region.node_cnt = static_cast<uint32_t>(regionNodeIds.size());
    for (size_t i = 0; i < regionNodeIds.size() && i < 16; i++) {
        region.slot_ids[i] = NodeIdOf(cluster, regionNodeIds[i]);
    }

    const char* name = "it_p0_shm_lender_ok";
    IT_LOG_INFO << "Creating SHM with lender: name=" << name << ", lender_slot=" << lenderNodeIdNum;
    int32_t ret = ubs_mem_shm_create_with_lender(name, usrInfo, 0, &region, &lender);
    ASSERT_IT_OK(ret);

    ret = WaitForShmReady(sdk, name);
    EXPECT_IT_OK(ret);

    ubs_mem_shm_desc_t* desc = nullptr;
    ret = sdk.MemShmGet(name, &desc);
    EXPECT_IT_OK(ret);
    if (desc != nullptr) {
        EXPECT_TRUE(desc->mem_stage == UBSE_CREATING || desc->mem_stage == UBSE_EXIST);
        EXPECT_EQ(desc->mem_size, lender.lender_size);
        EXPECT_GT(desc->unit_size, static_cast<size_t>(0));
        EXPECT_EQ(desc->export_node.slot_id, lenderNodeIdNum);
        EXPECT_GT(desc->export_node.slot_id, 0u);
        free(desc);
    }

    ret = sdk.MemShmDelete(name);
    EXPECT_IT_OK(ret);
    IT_LOG_INFO << "P0-ShmCreateLender-Ok-01 passed";
}

// P0-ShmCreateLender-OverLen-01: name超长 (双节点)
void RunP0ShmCreateLenderOverLen01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    auto& sdk = cluster.GetSdkClient("1");

    ubs_mem_lender_t lender{};
    lender.slot_id = lenderNodeIdNum;
    ASSERT_TRUE(FillLenderInfo(cluster, sdk, lenderNodeId, lender)) << "Failed to fill lender info";
    lender.lender_size = shmSize;

    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};
    std::string overLenName(48, 'a');

    ubs_mem_nodes_t region{};
    region.node_cnt = 2;
    region.slot_ids[0] = NodeIdOf(cluster, "1");
    region.slot_ids[1] = NodeIdOf(cluster, "2");

    int32_t ret = ubs_mem_shm_create_with_lender(overLenName.c_str(), usrInfo, 0, &region, &lender);
    EXPECT_EQ(ret, UBS_ERR_INVALID_ARG) << "name超长应返回INVALID_ARG";
    IT_LOG_INFO << "P0-ShmCreateLender-OverLen-01 passed";
}

// P0-ShmCreateLender-InvalidVal-01: lender_size < 4MB (双节点)
void RunP0ShmCreateLenderInvalidVal01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    auto& sdk = cluster.GetSdkClient("1");

    ubs_mem_lender_t lender{};
    lender.slot_id = lenderNodeIdNum;
    ASSERT_TRUE(FillLenderInfo(cluster, sdk, lenderNodeId, lender)) << "Failed to fill lender info";
    lender.lender_size = 1; // < 4MB

    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};

    ubs_mem_nodes_t region{};
    region.node_cnt = 2;
    region.slot_ids[0] = NodeIdOf(cluster, "1");
    region.slot_ids[1] = NodeIdOf(cluster, "2");

    int32_t ret = ubs_mem_shm_create_with_lender("it_p0_shm_lender_inval", usrInfo, 0, &region, &lender);
    EXPECT_EQ(ret, UBS_ENGINE_ERR_OUT_OF_RANGE) << "lender_size<4MB应返回OUT_OF_RANGE";
    IT_LOG_INFO << "P0-ShmCreateLender-InvalidVal-01 passed";
}

// P0-ShmCreateLender-NullPtr-01: name=NULL (双节点)
void RunP0ShmCreateLenderNullPtr01(ubse::it::infra::ItCluster& cluster)
{
    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};

    IT_LOG_INFO << "Creating SHM with lender: name=NULL";
    int32_t ret = ubs_mem_shm_create_with_lender(nullptr, usrInfo, 0, nullptr, nullptr);
    EXPECT_EQ(ret, UBS_ERR_NULL_POINTER) << "name=NULL应返回NULL_POINTER";
    IT_LOG_INFO << "P0-ShmCreateLender-NullPtr-01 passed";
}

// P0-ShmCreateLender-BadParam-01: 不存在的slot_id (双节点)
void RunP0ShmCreateLenderBadParam01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    auto& sdk = cluster.GetSdkClient("1");

    ubs_mem_lender_t lender{};
    lender.slot_id = lenderNodeIdNum;
    ASSERT_TRUE(FillLenderInfo(cluster, sdk, lenderNodeId, lender)) << "Failed to fill lender info";
    lender.lender_size = shmSize;
    lender.slot_id = 999;

    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};

    ubs_mem_nodes_t region{};
    region.node_cnt = 2;
    region.slot_ids[0] = NodeIdOf(cluster, "1");
    region.slot_ids[1] = NodeIdOf(cluster, "2");

    int32_t ret = ubs_mem_shm_create_with_lender("it_p0_shm_lender_bad01", usrInfo, 0, &region, &lender);
    EXPECT_EQ(ret, UBS_ENGINE_ERR_ALLOCATE) << "不存在的slot_id应返回ALLOCATE";
    IT_LOG_INFO << "P0-ShmCreateLender-BadParam-01 passed";
}

// P0-ShmCreateLender-Dup-01: 同名重复 (双节点)
void RunP0ShmCreateLenderDup01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    uint32_t lenderNodeIdNum = NodeIdOf(cluster, lenderNodeId);

    auto& sdk = cluster.GetSdkClient("1");

    ubs_mem_lender_t lender{};
    lender.slot_id = lenderNodeIdNum;
    ASSERT_TRUE(FillLenderInfo(cluster, sdk, lenderNodeId, lender)) << "Failed to fill lender info";
    lender.lender_size = shmSize;

    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};

    ubs_mem_nodes_t region{};
    region.node_cnt = 2;
    region.slot_ids[0] = NodeIdOf(cluster, "1");
    region.slot_ids[1] = NodeIdOf(cluster, "2");

    const char* name = "it_p0_shm_lender_dup";
    IT_LOG_INFO << "Creating SHM with lender first time: name=" << name;
    int32_t ret = ubs_mem_shm_create_with_lender(name, usrInfo, 0, &region, &lender);
    ASSERT_IT_OK(ret);

    int32_t dupRet = ubs_mem_shm_create_with_lender(name, usrInfo, 0, &region, &lender);
    EXPECT_EQ(dupRet, UBS_ENGINE_ERR_EXISTED);

    sdk.MemShmDelete(name);
    IT_LOG_INFO << "P0-ShmCreateLender-Dup-01 passed";
}

// ==================== ubs_mem_shm_attach ====================

// attach后校验内存块数 (双节点, 256MB)
void RunP0ShmAttachOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_shm_attach_ok";
    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};

    ubs_mem_nodes_t region{};
    region.node_cnt = 2;
    region.slot_ids[0] = NodeIdOf(cluster, "1");
    region.slot_ids[1] = NodeIdOf(cluster, "2");

    constexpr uint64_t shmSize256M = 256ULL * 1024ULL * 1024ULL;

    // 创建 SHM
    IT_LOG_INFO << "Creating SHM: name=" << name << ", size=256MB";
    int32_t ret = sdk.MemShmCreate(name, shmSize256M, usrInfo, 0, &region, nullptr);
    ASSERT_IT_OK(ret);

    ret = WaitForShmReady(sdk, name);
    ASSERT_IT_OK(ret);

    // attach
    ubs_mem_shm_desc_t* desc = nullptr;
    IT_LOG_INFO << "Attaching SHM: name=" << name;
    ret = sdk.MemShmAttach(name, nullptr, 0, &desc);
    ASSERT_IT_OK(ret);
    ASSERT_NE(desc, nullptr);

    // 校验
    EXPECT_TRUE(desc->mem_stage == UBSE_CREATING || desc->mem_stage == UBSE_EXIST);
    EXPECT_EQ(desc->mem_size, shmSize256M) << "mem_size should be 256MB";
    EXPECT_GT(desc->unit_size, static_cast<size_t>(0));
    EXPECT_GE(desc->import_desc_cnt, 1u) << "import_desc_cnt should >= 1 after attach";
    if (desc->import_desc_cnt > 0) {
        ExpectMemidCount(desc->mem_size, desc->unit_size, desc->import_desc[0].memid_cnt);
        EXPECT_GT(desc->import_desc[0].memid_cnt, 0u);
        EXPECT_GT(desc->import_desc[0].import_node.slot_id, 0u);
    }
    free(desc);

    // 清理
    ret = sdk.MemShmDetach(name);
    EXPECT_IT_OK(ret);
    ret = sdk.MemShmDelete(name);
    EXPECT_IT_OK(ret);

    IT_LOG_INFO << "RunP0ShmAttachOk01 done";
}

// 未创建时attach (双节点)
void RunP0ShmAttachNotReady01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_shm_not_exist_attach";
    ubs_mem_shm_desc_t* desc = nullptr;

    IT_LOG_INFO << "Attaching SHM that does not exist: " << name;
    int32_t ret = sdk.MemShmAttach(name, nullptr, 0, &desc);
    EXPECT_EQ(ret, UBS_ENGINE_ERR_NOT_EXIST) << "未创建attach应返回UBS_ENGINE_ERR_NOT_EXIST";
    if (desc != nullptr) {
        free(desc);
    }

    IT_LOG_INFO << "RunP0ShmAttachNotReady01 done";
}

// 重复attach (双节点)
void RunP0ShmAttachDup01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_shm_attach_dup";
    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};

    ubs_mem_nodes_t region{};
    region.node_cnt = 2;
    region.slot_ids[0] = NodeIdOf(cluster, "1");
    region.slot_ids[1] = NodeIdOf(cluster, "2");

    // 创建SHM
    IT_LOG_INFO << "Creating SHM: name=" << name;
    int32_t ret = sdk.MemShmCreate(name, shmSize, usrInfo, 0, &region, nullptr);
    ASSERT_IT_OK(ret);

    // 等待就绪
    ret = WaitForShmReady(sdk, name);
    ASSERT_IT_OK(ret);

    // 第一次attach
    ubs_mem_shm_desc_t* desc1 = nullptr;
    IT_LOG_INFO << "Attaching SHM first time";
    ret = sdk.MemShmAttach(name, nullptr, 0, &desc1);
    ASSERT_IT_OK(ret);
    if (desc1 != nullptr) {
        free(desc1);
    }

    // 第二次attach
    ubs_mem_shm_desc_t* desc2 = nullptr;
    IT_LOG_INFO << "Attaching SHM second time";
    ret = sdk.MemShmAttach(name, nullptr, 0, &desc2);
    EXPECT_EQ(ret, UBS_ENGINE_ERR_EXISTED) << "重复attach应返回EXISTED";
    if (desc2 != nullptr) {
        free(desc2);
    }

    // 清理
    ret = sdk.MemShmDetach(name);
    EXPECT_IT_OK(ret);
    ret = sdk.MemShmDelete(name);
    EXPECT_IT_OK(ret);

    IT_LOG_INFO << "RunP0ShmAttachDup01 done";
}

// ==================== ubs_mem_shm_get ====================

// 查询不存在 (单节点)
void RunP0ShmGetNotExist01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_shm_get_not_exist";
    ubs_mem_shm_desc_t* desc = nullptr;

    IT_LOG_INFO << "Getting SHM that does not exist: " << name;
    int32_t ret = sdk.MemShmGet(name, &desc);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_NOT_EXIST);
    if (desc != nullptr) {
        free(desc);
    }

    IT_LOG_INFO << "RunP0ShmGetNotExist01 done";
}

// ==================== ubs_mem_shm_list ====================

// list + 前缀过滤 (双节点)
void RunP0ShmListOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");

    ubs_mem_nodes_t region{};
    region.node_cnt = 2;
    region.slot_ids[0] = NodeIdOf(cluster, "1");
    region.slot_ids[1] = NodeIdOf(cluster, "2");

    // 创建2个不同prefix的SHM
    const char* names[] = {"it_p0_aaa_shm1", "it_p0_bbb_shm2"};
    constexpr uint64_t sizes[] = {128ULL * 1024ULL * 1024ULL, 256ULL * 1024ULL * 1024ULL};
    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};

    for (int i = 0; i < 2; i++) {
        IT_LOG_INFO << "Creating SHM: name=" << names[i] << ", size=" << sizes[i];
        int32_t ret = sdk.MemShmCreate(names[i], sizes[i], usrInfo, 0, &region, nullptr);
        ASSERT_IT_OK(ret);
    }

    // === ubs_mem_shm_list ===
    ubs_mem_shm_desc_t* descs = nullptr;
    uint32_t cnt = 0;
    IT_LOG_INFO << "Listing SHM after create";
    int32_t ret = sdk.MemShmList(&descs, &cnt);
    ASSERT_IT_OK(ret);
    ASSERT_GE(cnt, 2u);
    IT_LOG_INFO << "ShmList returned " << cnt << " entries";

    // 逐条校验字段
    for (uint32_t i = 0; i < cnt; i++) {
        IT_LOG_INFO << "ShmList[" << i << "]: name=" << descs[i].name << ", mem_stage=" << descs[i].mem_stage
                    << ", mem_size=" << descs[i].mem_size << ", export_slot=" << descs[i].export_node.slot_id;
        EXPECT_TRUE(descs[i].mem_stage == UBSE_CREATING || descs[i].mem_stage == UBSE_EXIST);
        EXPECT_GT(descs[i].mem_size, 0ull);
        EXPECT_GT(descs[i].unit_size, static_cast<size_t>(0));
        EXPECT_GT(descs[i].export_node.slot_id, 0u);
        auto inRegion = std::any_of(region.slot_ids, region.slot_ids + region.node_cnt,
                                    [&](uint32_t id) { return id == descs[i].export_node.slot_id; });
        EXPECT_TRUE(inRegion) << "export_node.slot_id=" << descs[i].export_node.slot_id << " should be in region";
    }

    // 验证创建的2个SHM都在列表且mem_size一致
    for (int j = 0; j < 2; j++) {
        bool found = false;
        for (uint32_t i = 0; i < cnt; i++) {
            if (strcmp(descs[i].name, names[j]) == 0) {
                found = true;
                EXPECT_EQ(descs[i].mem_size, sizes[j]);
                break;
            }
        }
        EXPECT_TRUE(found) << "SHM " << names[j] << " not found in list";
    }
    free(descs);
    descs = nullptr;

    // === ubs_mem_shm_list_with_prefix("aaa_") ===
    cnt = 0;
    ret = ubs_mem_shm_list_with_prefix("it_p0_aaa_", &descs, &cnt);
    EXPECT_IT_OK(ret);
    EXPECT_EQ(cnt, 1u) << "prefix 'it_p0_aaa_' should match exactly 1 SHM";
    if (cnt > 0) {
        EXPECT_EQ(descs[0].mem_size, sizes[0]);
        EXPECT_TRUE(strncmp(descs[0].name, "it_p0_aaa_", 10) == 0);
    }
    if (descs != nullptr) {
        free(descs);
        descs = nullptr;
    }

    // list_with_prefix("zzz_") 应返回0条
    cnt = 1;
    ret = ubs_mem_shm_list_with_prefix("zzz_", &descs, &cnt);
    EXPECT_IT_OK(ret);
    EXPECT_EQ(cnt, 0u) << "prefix 'zzz_' should match 0 SHM";
    if (descs != nullptr) {
        free(descs);
    }

    // 清理
    for (int i = 0; i < 2; i++) {
        sdk.MemShmDelete(names[i]);
    }
    IT_LOG_INFO << "P0-ShmList-Ok-01 done";
}

// 空指针 (双节点)
void RunP0ShmListNullPtr01(ubse::it::infra::ItCluster& cluster)
{
    ubs_mem_shm_desc_t* descs = nullptr;
    uint32_t cnt = 0;

    // ubs_mem_shm_list
    EXPECT_EQ(ubs_mem_shm_list(nullptr, &cnt), UBS_ERR_NULL_POINTER)
        << "shm_list: descs=null should return NULL_POINTER";
    EXPECT_EQ(ubs_mem_shm_list(&descs, nullptr), UBS_ERR_NULL_POINTER)
        << "shm_list: shm_cnt=null should return NULL_POINTER";

    // ubs_mem_shm_list_with_prefix
    EXPECT_EQ(ubs_mem_shm_list_with_prefix("test", nullptr, &cnt), UBS_ERR_NULL_POINTER)
        << "shm_list_with_prefix: descs=null should return NULL_POINTER";
    EXPECT_EQ(ubs_mem_shm_list_with_prefix("test", &descs, nullptr), UBS_ERR_NULL_POINTER)
        << "shm_list_with_prefix: shm_cnt=null should return NULL_POINTER";

    IT_LOG_INFO << "P0-ShmList-NullPtr-01 passed";
}

// ==================== ubs_mem_shm_detach ====================

// attach后detach (双节点)
void RunP0ShmDetachOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_shm_detach_ok";
    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};

    ubs_mem_nodes_t region{};
    region.node_cnt = 2;
    region.slot_ids[0] = NodeIdOf(cluster, "1");
    region.slot_ids[1] = NodeIdOf(cluster, "2");

    constexpr uint64_t shmSize128M = 128ULL * 1024ULL * 1024ULL;

    // create
    IT_LOG_INFO << "Creating SHM: name=" << name;
    int32_t ret = sdk.MemShmCreate(name, shmSize128M, usrInfo, 0, &region, nullptr);
    ASSERT_IT_OK(ret);

    ret = WaitForShmReady(sdk, name);
    ASSERT_IT_OK(ret);

    // attach
    ubs_mem_shm_desc_t* desc = nullptr;
    ret = sdk.MemShmAttach(name, nullptr, 0, &desc);
    ASSERT_IT_OK(ret);
    uint32_t importCntBefore = 0;
    if (desc != nullptr) {
        importCntBefore = desc->import_desc_cnt;
        free(desc);
    }

    // detach
    IT_LOG_INFO << "Detaching SHM: name=" << name;
    ret = sdk.MemShmDetach(name);
    EXPECT_IT_OK(ret) << "detach after attach should succeed";

    // 验证 import_desc_cnt 变化
    desc = nullptr;
    ret = sdk.MemShmGet(name, &desc);
    if (ret == UBS_SUCCESS && desc != nullptr) {
        EXPECT_LT(desc->import_desc_cnt, importCntBefore) << "import_desc_cnt should decrease after detach";
        free(desc);
    }

    // 清理
    sdk.MemShmDelete(name);
    IT_LOG_INFO << "P0-ShmDetach-Ok-01 done";
}

// 未attach时detach (双节点)
void RunP0ShmDetachNotReady01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_shm_detach_not_ready";

    IT_LOG_INFO << "Detaching SHM that is not attached: " << name;
    int32_t ret = sdk.MemShmDetach(name);
    EXPECT_EQ(ret, UBS_ENGINE_ERR_SHM_NO_ATTACH) << "未attach时detach应返回SHM_NO_ATTACH";

    IT_LOG_INFO << "P0-ShmDetach-NotReady-01 done";
}

// ==================== ubs_mem_shm_delete ====================

// 创建后删除 (双节点)
void RunP0ShmDelOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_shm_del_ok";
    uint8_t usrInfo[UBS_MEM_MAX_USR_INFO_LEN] = {0};

    ubs_mem_nodes_t region{};
    region.node_cnt = 2;
    region.slot_ids[0] = NodeIdOf(cluster, "1");
    region.slot_ids[1] = NodeIdOf(cluster, "2");

    constexpr uint64_t shmSize128M = 128ULL * 1024ULL * 1024ULL;

    // create
    IT_LOG_INFO << "Creating SHM: name=" << name;
    int32_t ret = sdk.MemShmCreate(name, shmSize128M, usrInfo, 0, &region, nullptr);
    ASSERT_IT_OK(ret);

    // delete
    IT_LOG_INFO << "Deleting SHM: name=" << name;
    ret = sdk.MemShmDelete(name);
    EXPECT_IT_OK(ret) << "delete after create should succeed";

    // 验证已不存在
    ubs_mem_shm_desc_t* desc = nullptr;
    ret = sdk.MemShmGet(name, &desc);
    EXPECT_NE(ret, UBS_SUCCESS) << "SHM should not exist after delete";
    if (desc != nullptr) {
        free(desc);
    }

    IT_LOG_INFO << "P0-ShmDel-Ok-01 done";
}

// 删除不存在 (双节点)
void RunP0ShmDelNotExist01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_p0_shm_del_not_exist";

    IT_LOG_INFO << "Deleting SHM that does not exist: " << name;
    int32_t ret = sdk.MemShmDelete(name);
    EXPECT_EQ(ret, UBS_ENGINE_ERR_NOT_EXIST) << "删除不存在的SHM应返回NOT_EXIST";

    IT_LOG_INFO << "P0-ShmDel-NotExist-01 done";
}

// ==================== ubs_mem_shm_fault_register ====================

// NULL handler (双节点)
void RunP0ShmFaultRegNullPtr01(ubse::it::infra::ItCluster& cluster)
{
    IT_LOG_INFO << "Registering SHM fault with NULL handler";
    int32_t ret = ubs_mem_shm_fault_register(nullptr);
    EXPECT_NE(ret, UBS_SUCCESS) << "Expected failure for NULL handler but got UBS_SUCCESS";

    IT_LOG_INFO << "P0-ShmFaultReg-NullPtr-01 done";
}

// ==================== ubs_mem_shm_get_memid_by_import ====================

// name不存在 (单节点)
void RunP0ShmMemidByImportNotExist01(ubse::it::infra::ItCluster& cluster)
{
    const char* name = "it_p0_shm_memid_not_exist";
    ubs_mem_export_memid_t memInfo{};

    IT_LOG_INFO << "Getting memid by import for non-existent SHM: " << name;
    // 直接调用C API
    int32_t ret = ubs_mem_shm_get_memid_by_import(name, 1, &memInfo);
    EXPECT_IT_ERROR(ret, UBS_ENGINE_ERR_NOT_EXIST);

    IT_LOG_INFO << "RunP0ShmMemidByImportNotExist01 done";
}

// import_memid无效 (单节点)
void RunP0ShmMemidByImportInvalidVal01(ubse::it::infra::ItCluster& cluster)
{
    const char* name = "it_p0_shm_memid_inv_val";
    ubs_mem_export_memid_t memInfo{};
    constexpr uint64_t invalidMemid = 0;

    IT_LOG_INFO << "Getting memid by import with invalid memid=0";
    // 直接调用C API
    int32_t ret = ubs_mem_shm_get_memid_by_import(name, invalidMemid, &memInfo);
    // import_memid=0是无效值，预期返回参数错误
    EXPECT_NE(ret, UBS_SUCCESS) << "Expected failure for invalid import_memid but got UBS_SUCCESS";

    IT_LOG_INFO << "RunP0ShmMemidByImportInvalidVal01 done";
}

// ==================== CLI P0 用例 ====================

void RunP0CliCreateNumaInvalidChar01(ubse::it::infra::ItCluster& cluster)
{
    auto& cliInvoker = cluster.GetCliInvoker("1");
    // 使用单引号包裹非法名称（含空格），CLI 应拒绝
    std::string output = cliInvoker.ExecCli("create memory -t numa -n 'inv@lid_n@me!' -s 128M");
    // ExecuteCommand 在 CLI 失败时返回空字符串
    bool isError = output.empty() || output.find("ERROR") != std::string::npos;
    EXPECT_TRUE(isError) << "CLI create numa with illegal name should fail, got: '" << output << "'";
    IT_LOG_INFO << "P0-CliCreateNuma-InvalidChar-01 passed";
}

void RunP0CliCreateNumaDup01(ubse::it::infra::ItCluster& cluster)
{
    auto& cliInvoker = cluster.GetCliInvoker("1");

    // 第一次创建成功
    ubse::it::infra::ItMemCreateInfo createInfo;
    EXPECT_IT_OK(cliInvoker.CreateMemoryNuma(createInfo, "it_cli_dup_numa", "128M"));
    IT_LOG_INFO << "First CLI create numa succeeded: " << createInfo.name;

    // 第二次同名创建应失败
    ubse::it::infra::ItMemCreateInfo dupInfo;
    auto ret = cliInvoker.CreateMemoryNuma(dupInfo, "it_cli_dup_numa", "128M");
    EXPECT_NE(ret, UBS_SUCCESS) << "CLI create duplicate numa should fail";

    // 清理
    EXPECT_IT_OK(cliInvoker.DeleteMemory("it_cli_dup_numa", "numa"));
    IT_LOG_INFO << "P0-CliCreateNuma-Dup-01 passed";
}

void RunP0CliCreateFdOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& cliInvoker = cluster.GetCliInvoker("1");

    // CLI 创建 FD 内存
    ubse::it::infra::ItMemCreateInfo createInfo;
    EXPECT_IT_OK(cliInvoker.CreateMemoryFd(createInfo, "it_cli_fd_ok", "128M"));
    EXPECT_EQ(createInfo.name, "it_cli_fd_ok");
    EXPECT_EQ(createInfo.size, "128MB");
    EXPECT_FALSE(createInfo.importNode.empty());
    EXPECT_FALSE(createInfo.exportNode.empty());

    // 验证 display borrow_detail 可查到
    std::vector<ubse::it::infra::ItMemBorrowDetail> borrowDetails;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(borrowDetails, "fd"));
    bool found = false;
    for (const auto& detail : borrowDetails) {
        if (detail.name == "it_cli_fd_ok") {
            found = true;
            EXPECT_EQ(detail.type, "fd");
            break;
        }
    }
    EXPECT_TRUE(found) << "CLI display borrow_detail -bt fd should contain it_cli_fd_ok";

    // 清理
    EXPECT_IT_OK(cliInvoker.DeleteMemory("it_cli_fd_ok", "fd"));
    IT_LOG_INFO << "P0-CliCreateFd-Ok-01 passed";
}

void RunP0CliCreateFdInvalidVal01(ubse::it::infra::ItCluster& cluster)
{
    auto& cliInvoker = cluster.GetCliInvoker("1");
    // size=0 是无效值
    std::string output = cliInvoker.ExecCli("create memory -t fd -n it_invalid_fd -s 0");
    bool isError = output.empty() || output.find("ERROR") != std::string::npos;
    EXPECT_TRUE(isError) << "CLI create fd with size=0 should fail, got: '" << output << "'";
    IT_LOG_INFO << "P0-CliCreateFd-InvalidVal-01 passed";
}

void RunP0CliCreateShareOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& cliInvoker = cluster.GetCliInvoker("1");

    // 获取所有节点作为 region（四节点场景）
    auto nodeIds = cluster.GetNodeIds();
    std::string region;
    for (size_t i = 0; i < nodeIds.size(); i++) {
        if (i > 0)
            region += ",";
        region += nodeIds[i];
    }

    // CLI 创建 SHM
    ubse::it::infra::ItMemCreateInfo createInfo;
    EXPECT_IT_OK(cliInvoker.CreateMemoryShare(createInfo, "it_cli_share_ok", "128M", region));
    EXPECT_EQ(createInfo.name, "it_cli_share_ok");
    EXPECT_EQ(createInfo.size, "128MB");

    // 验证 display borrow_detail 可查到
    std::vector<ubse::it::infra::ItMemBorrowDetail> borrowDetails;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(borrowDetails, "share"));
    bool found = false;
    for (const auto& detail : borrowDetails) {
        if (detail.name == "it_cli_share_ok") {
            found = true;
            EXPECT_EQ(detail.type, "share");
            break;
        }
    }
    EXPECT_TRUE(found) << "CLI display borrow_detail -bt share should contain it_cli_share_ok";

    // 清理
    EXPECT_IT_OK(cliInvoker.DeleteMemory("it_cli_share_ok", "share"));
    IT_LOG_INFO << "P0-CliCreateShare-Ok-01 passed";
}

void RunP0CliCreateShareOverLen01(ubse::it::infra::ItCluster& cluster)
{
    auto& cliInvoker = cluster.GetCliInvoker("1");
    // name 超过 47 字符（ubs_mem 限制 48 字节）
    std::string longName(48, 'x');
    std::string output = cliInvoker.ExecCli("create memory -t share -n " + longName + " -s 128M -r 1");
    bool isError = output.empty() || output.find("ERROR") != std::string::npos;
    EXPECT_TRUE(isError) << "CLI create share with name too long should fail, got: '" << output << "'";
    IT_LOG_INFO << "P0-CliCreateShare-OverLen-01 passed";
}

void RunP0CliDelMemNotExist01(ubse::it::infra::ItCluster& cluster)
{
    auto& cliInvoker = cluster.GetCliInvoker("1");
    // 删除不存在的内存资源
    auto ret = cliInvoker.DeleteMemory("it_nonexistent_mem", "numa");
    EXPECT_NE(ret, UBS_SUCCESS) << "CLI delete non-existent memory should fail";
    IT_LOG_INFO << "P0-CliDelMem-NotExist-01 passed";
}

void RunP0CliBorrowDetailEmpty01(ubse::it::infra::ItCluster& cluster)
{
    auto& cliInvoker = cluster.GetCliInvoker("1");
    // 没有任何借用时，查询 borrow_detail 应为空
    std::vector<ubse::it::infra::ItMemBorrowDetail> borrowDetails;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(borrowDetails));
    EXPECT_EQ(borrowDetails.size(), 0) << "borrow_detail should be empty when no borrow exists";
    IT_LOG_INFO << "P0-CliBorrowDetail-Ok-01 passed";
}

void RunP0CliAttachMemNotReady01(ubse::it::infra::ItCluster& cluster)
{
    auto& cliInvoker = cluster.GetCliInvoker("1");
    // 未创建 SHM 时 attach 应失败
    ubse::it::infra::ItMemCreateInfo attachInfo;
    auto ret = cliInvoker.AttachMemory(attachInfo, "it_nonexistent_shm");
    EXPECT_NE(ret, UBS_SUCCESS) << "CLI attach non-existent shared memory should fail";
    IT_LOG_INFO << "P0-CliAttachMem-NotReady-01 passed";
}

void RunP0CliDetachMemNotReady01(ubse::it::infra::ItCluster& cluster)
{
    auto& cliInvoker = cluster.GetCliInvoker("1");
    // 未 attach 时 detach 应失败
    auto ret = cliInvoker.DetachMemory("it_nonexistent_shm");
    EXPECT_NE(ret, UBS_SUCCESS) << "CLI detach non-attached memory should fail";
    IT_LOG_INFO << "P0-CliDetachMem-NotReady-01 passed";
}

// ==================== CLOS FD/NUMA 借用 ====================

namespace {

// CLOS下所有mock节点slotId恒为1，lender按nodeId(std::to_string(slot_id))解析
// 每节点2chip，chip由socket_id标识(非numa_id)：chip0=ubpu1→OS socketId 36，chip1=ubpu2→OS socketId 236
// 每chip 2个NUMA，故chip0 对应 numa 0/1，chip1 对应 numa 2/3
constexpr uint64_t CLOS_REAL_SIZE = 1ULL * 1024ULL * 1024ULL * 1024ULL; // 1GB
constexpr uint32_t CLOS_SOCKET_CHIP0 = 36;                              // chip0 (ubpu1) 的 OS socketId
constexpr uint32_t CLOS_SOCKET_CHIP1 = 236;                             // chip1 (ubpu2) 的 OS socketId
constexpr uint32_t CLOS_PORT_UNSPECIFIED = 0xFFFFFFFF; // 与 SDK_DEFAULT_VALUE 一致：不指定链路，linkInfo 保持空
constexpr uint32_t CLOS_NUMAS_PER_CHIP = 2;
constexpr uint64_t CLOS_NUMA_SIZE = 512ULL * 1024ULL * 1024ULL * 1024ULL; // 512GiB，每 NUMA 可借容量
constexpr uint64_t CLOS_BLOCK_SIZE = 1ULL * 1024ULL * 1024ULL * 1024ULL; // 与场景 obmm.memory.block.size=1024 一致

void FillClosNumaLender(ubs_mem_lender_t& lender, uint32_t nodeId, uint32_t chip, uint32_t numaInChip, uint64_t size)
{
    lender.slot_id = nodeId;
    lender.socket_id = (chip == 0) ? CLOS_SOCKET_CHIP0 : CLOS_SOCKET_CHIP1;
    lender.numa_id = chip * CLOS_NUMAS_PER_CHIP + numaInChip;
    lender.port_id = CLOS_PORT_UNSPECIFIED;
    lender.lender_size = size;
}

void FillClosChipLender(ubs_mem_lender_t& lender, uint32_t nodeId, uint32_t chip, uint64_t size)
{
    FillClosNumaLender(lender, nodeId, chip, 0, size);
}

void ClosCheckFdDesc(const ubs_mem_fd_desc_t& fdDesc, uint64_t expectSize)
{
    EXPECT_TRUE(fdDesc.mem_stage == UBSE_EXIST) << "CLOS fd mem_stage invalid: " << fdDesc.mem_stage;
    EXPECT_EQ(fdDesc.mem_size, expectSize) << "CLOS fd mem_size mismatch";
    EXPECT_GT(fdDesc.unit_size, static_cast<size_t>(0)) << "CLOS fd unit_size should be > 0";
    uint32_t expectedMemidCnt = static_cast<uint32_t>((fdDesc.mem_size + fdDesc.unit_size - 1) / fdDesc.unit_size);
    EXPECT_EQ(fdDesc.memid_cnt, expectedMemidCnt) << "CLOS fd memid_cnt mismatch";
    for (uint32_t i = 0; i < fdDesc.memid_cnt && i < UBS_MEM_MAX_MEMID_NUM; i++) {
        EXPECT_GT(fdDesc.memids[i], 0ull) << "CLOS fd memid[" << i << "] should be > 0";
    }
    EXPECT_EQ(fdDesc.import_node.slot_id, 1u) << "CLOS fd import_node.slot_id should be 1";
    EXPECT_GT(fdDesc.export_node.slot_id, 0u) << "CLOS fd export_node.slot_id should be > 0";
}

void ClosCheckNumaDesc(const ubs_mem_numa_desc_t& numaDesc, const char* name, uint64_t expectSize)
{
    EXPECT_STREQ(numaDesc.name, name) << "CLOS numa name mismatch";
    EXPECT_TRUE(numaDesc.mem_stage == UBSE_EXIST) << "CLOS numa mem_stage invalid: " << numaDesc.mem_stage;
    EXPECT_EQ(numaDesc.size, expectSize) << "CLOS numa size mismatch";
    EXPECT_EQ(numaDesc.import_node.slot_id, 1u) << "CLOS numa import_node.slot_id should be 1";
    EXPECT_GT(numaDesc.export_node.slot_id, 0u) << "CLOS numa export_node.slot_id should be > 0";
}

} // namespace

// CLOS 01级用例：FD SDK入口 —— 节点1借入，显式指定借出节点2 chip0(ubpu1→socket36)，
// 创建→校验desc→get复核→归还
void RunP0ClosFdSdkBorrowOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_clos_fd_sdk_ok";

    ubs_mem_lender_t lender{};
    FillClosChipLender(lender, 2, 0, CLOS_REAL_SIZE);
    ubs_mem_fd_desc_t fdDesc{};
    IT_LOG_INFO << "CLOS fd sdk borrow: name=" << name << ", lenderNode=2 chip0 socket=" << lender.socket_id
                << ", numa=" << lender.numa_id << ", size=" << lender.lender_size;
    int32_t ret = sdk.MemFdCreateWithLender(name, nullptr, 0, &lender, 1, &fdDesc);
    ASSERT_IT_OK(ret) << "CLOS fd sdk create failed";

    ClosCheckFdDesc(fdDesc, lender.lender_size);

    ubs_mem_fd_desc_t getDesc{};
    ret = sdk.MemFdGet(name, &getDesc);
    ASSERT_IT_OK(ret) << "CLOS fd sdk get failed";
    EXPECT_STREQ(getDesc.name, name);
    EXPECT_EQ(getDesc.mem_size, lender.lender_size);
    EXPECT_EQ(getDesc.memid_cnt, fdDesc.memid_cnt);

    ret = sdk.MemFdDelete(name);
    ASSERT_IT_OK(ret) << "CLOS fd sdk delete failed";
    IT_LOG_INFO << "P0-Clos-Fd-Sdk-Borrow-Ok-01 done";
}

// CLOS 01级用例：FD CLI入口 —— 节点1 CLI create memory -t fd(自动调度，走全局主转发)，
// display borrow_detail 校验借用生效，delete 归还
void RunP0ClosFdCliBorrowOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& cliInvoker = cluster.GetCliInvoker("1");
    using ubse::it::infra::util::ExtractNodeId;

    ubse::it::infra::ItMemCreateInfo createInfo;
    EXPECT_IT_OK(cliInvoker.CreateMemoryFd(createInfo, "it_clos_fd_cli_ok", "1G"));
    EXPECT_EQ(createInfo.name, "it_clos_fd_cli_ok");
    EXPECT_EQ(createInfo.size, "1024MB");
    EXPECT_EQ(createInfo.importNode, "1");
    EXPECT_FALSE(createInfo.exportNode.empty()) << "CLI create fd exportNode should be non-empty";
    EXPECT_FALSE(createInfo.memIds.empty()) << "CLI create fd memIds should be non-empty";

    std::vector<ubse::it::infra::ItMemBorrowDetail> borrowDetails;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(borrowDetails, "fd"));
    bool found = false;
    for (const auto& detail : borrowDetails) {
        if (detail.name == "it_clos_fd_cli_ok") {
            found = true;
            EXPECT_EQ(detail.type, "fd");
            EXPECT_EQ(ExtractNodeId(detail.borrowNode), "1");
            EXPECT_FALSE(detail.lendNode.empty()) << "CLI borrow_detail lend_node should be non-empty";
            break;
        }
    }
    EXPECT_TRUE(found) << "CLI display borrow_detail -bt fd should contain it_clos_fd_cli_ok";

    EXPECT_IT_OK(cliInvoker.DeleteMemory("it_clos_fd_cli_ok", "fd"));
    IT_LOG_INFO << "P0-Clos-Fd-Cli-Borrow-Ok-01 done";
}

// CLOS 01级用例：NUMA SDK入口 —— 节点1借入，显式指定借出节点3 chip0(ubpu1→socket36)，
// 创建→校验desc→get复核→归还
void RunP0ClosNumaSdkBorrowOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    const char* name = "it_clos_numa_sdk_ok";

    ubs_mem_lender_t lender{};
    FillClosChipLender(lender, 3, 0, CLOS_REAL_SIZE);
    ubs_mem_numa_desc_t numaDesc{};
    IT_LOG_INFO << "CLOS numa sdk borrow: name=" << name << ", lenderNode=3 chip0 socket=" << lender.socket_id
                << ", numa=" << lender.numa_id << ", size=" << lender.lender_size;
    int32_t ret = sdk.MemNumaCreateWithLender(name, &lender, 1, &numaDesc);
    ASSERT_IT_OK(ret) << "CLOS numa sdk create failed";

    ClosCheckNumaDesc(numaDesc, name, lender.lender_size);

    ubs_mem_numa_desc_t getDesc{};
    ret = sdk.MemNumaGet(name, &getDesc);
    ASSERT_IT_OK(ret) << "CLOS numa sdk get failed";
    EXPECT_STREQ(getDesc.name, name);
    EXPECT_EQ(getDesc.size, lender.lender_size);

    ret = sdk.MemNumaDelete(name);
    ASSERT_IT_OK(ret) << "CLOS numa sdk delete failed";
    IT_LOG_INFO << "P0-Clos-Numa-Sdk-Borrow-Ok-01 done";
}

// CLOS 01级用例：NUMA CLI入口 —— 节点1 CLI create memory -t numa(自动调度，走全局主转发)，
// display borrow_detail 校验借用生效，delete 归还
void RunP0ClosNumaCliBorrowOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& cliInvoker = cluster.GetCliInvoker("1");
    using ubse::it::infra::util::ExtractNodeId;

    ubse::it::infra::ItMemCreateInfo createInfo;
    EXPECT_IT_OK(cliInvoker.CreateMemoryNuma(createInfo, "it_clos_numa_cli_ok", "1G"));
    EXPECT_EQ(createInfo.name, "it_clos_numa_cli_ok");
    EXPECT_EQ(createInfo.size, "1024MB");
    EXPECT_EQ(createInfo.importNode, "1");
    EXPECT_FALSE(createInfo.numaId.empty()) << "CLI create numa numaId should be non-empty";
    EXPECT_FALSE(createInfo.exportNode.empty()) << "CLI create numa exportNode should be non-empty";

    std::vector<ubse::it::infra::ItMemBorrowDetail> borrowDetails;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(borrowDetails, "numa"));
    bool found = false;
    for (const auto& detail : borrowDetails) {
        if (detail.name == "it_clos_numa_cli_ok") {
            found = true;
            EXPECT_EQ(detail.type, "numa");
            EXPECT_EQ(ExtractNodeId(detail.borrowNode), "1");
            EXPECT_FALSE(detail.lendNode.empty()) << "CLI borrow_detail lend_node should be non-empty";
            EXPECT_FALSE(detail.lendNuma.empty()) << "CLI borrow_detail lend_numa should be non-empty";
            break;
        }
    }
    EXPECT_TRUE(found) << "CLI display borrow_detail -bt numa should contain it_clos_numa_cli_ok";

    EXPECT_IT_OK(cliInvoker.DeleteMemory("it_clos_numa_cli_ok", "numa"));
    IT_LOG_INFO << "P0-Clos-Numa-Cli-Borrow-Ok-01 done";
}

// CLOS 填满 decoder 表项边界用例：
// 借入端每 chip 一张 cc 表（ubpu1/ubpu2, mar1, decoder0），512 entry × 4 block × 1GiB = 2TiB。
// 每借出节点每 chip 2 个 NUMA × 512GiB = 1TiB，4 个借出节点每 chip 共 4TiB 可借容量（全集群 8TiB），
// 大于单张表容量 2TiB，因此可以填满表同时借出侧仍有剩余容量。
// 每张表：依次从节点2/3 的 2 个 NUMA 各借 512GiB（4 次共 2TiB=2048 block）填满表项 →
// 再从容量仍空闲的节点4 借 512GiB 必须失败（表满而非容量不足）→
// 删除节点2 numa0 的借用释放 128 个表项后，改从节点4 numa0 借入成功（表项复用）→ 全部清理归还。
void RunP0ClosDecoderTableFull01(ubse::it::infra::ItCluster& cluster)
{
    auto& sdk = cluster.GetSdkClient("1");
    std::vector<std::string> activeNames;
    auto makeName = [](uint32_t nodeId, uint32_t chip, uint32_t numaInChip) {
        return "it_clos_fill_n" + std::to_string(nodeId) + "_c" + std::to_string(chip) + "_u" +
               std::to_string(numaInChip);
    };
    auto removeActive = [&activeNames](const std::string& name) {
        for (auto it = activeNames.begin(); it != activeNames.end(); ++it) {
            if (*it == name) {
                activeNames.erase(it);
                return;
            }
        }
    };
    auto cleanup = [&sdk, &activeNames]() {
        for (const auto& name : activeNames) {
            int32_t ret = sdk.MemFdDelete(name.c_str());
            EXPECT_EQ(ret, UBS_SUCCESS) << "CLOS decoder fill cleanup delete failed, name=" << name;
        }
        activeNames.clear();
    };

    constexpr uint32_t fillBorrowCnt = CLOS_NUMAS_PER_CHIP * 2; // 节点2/3 各2个NUMA
    for (uint32_t chip = 0; chip < 2; ++chip) {
        for (uint32_t idx = 0; idx < fillBorrowCnt; ++idx) {
            uint32_t nodeId = (idx < CLOS_NUMAS_PER_CHIP) ? 2 : 3;
            uint32_t numaInChip = idx % CLOS_NUMAS_PER_CHIP;
            ubs_mem_lender_t lender{};
            FillClosNumaLender(lender, nodeId, chip, numaInChip, CLOS_NUMA_SIZE);
            std::string name = makeName(nodeId, chip, numaInChip);
            ubs_mem_fd_desc_t fdDesc{};
            IT_LOG_INFO << "CLOS decoder fill borrow: name=" << name << ", chip=" << chip
                        << ", size=" << CLOS_NUMA_SIZE;
            int32_t ret = sdk.MemFdCreateWithLender(name.c_str(), nullptr, 0, &lender, 1, &fdDesc);
            if (ret != UBS_SUCCESS) {
                cleanup();
                FAIL() << "CLOS decoder fill borrow failed, name=" << name << ", ret=" << ret;
            }
            activeNames.push_back(name);
            EXPECT_EQ(fdDesc.mem_size, CLOS_NUMA_SIZE) << "CLOS decoder fill mem_size mismatch, name=" << name;
            EXPECT_EQ(fdDesc.unit_size, CLOS_BLOCK_SIZE) << "CLOS decoder fill unit_size mismatch, name=" << name;
            EXPECT_EQ(fdDesc.memid_cnt, static_cast<uint32_t>(CLOS_NUMA_SIZE / CLOS_BLOCK_SIZE))
                << "CLOS decoder fill memid_cnt mismatch, name=" << name;
        }

        // 本 chip 的 cc 表已满，节点4 同 chip 容量仍空闲，再借 512GiB 必须失败
        {
            ubs_mem_lender_t lender{};
            FillClosNumaLender(lender, 4, chip, 0, CLOS_NUMA_SIZE);
            std::string overflowName = "it_clos_fill_overflow_c" + std::to_string(chip);
            ubs_mem_fd_desc_t fdDesc{};
            int32_t ret = sdk.MemFdCreateWithLender(overflowName.c_str(), nullptr, 0, &lender, 1, &fdDesc);
            EXPECT_NE(ret, UBS_SUCCESS) << "CLOS borrow after decoder table full should fail, name=" << overflowName;
        }

        // 删除节点2 numa0 的借用释放 128 个表项后，改从节点4 numa0 借入成功
        {
            std::string deletedName = makeName(2, chip, 0);
            int32_t ret = sdk.MemFdDelete(deletedName.c_str());
            ASSERT_IT_OK(ret) << "CLOS decoder fill delete for reuse failed, name=" << deletedName;
            removeActive(deletedName);

            ubs_mem_lender_t lender{};
            FillClosNumaLender(lender, 4, chip, 0, CLOS_NUMA_SIZE);
            std::string name = makeName(4, chip, 0);
            ubs_mem_fd_desc_t fdDesc{};
            ret = sdk.MemFdCreateWithLender(name.c_str(), nullptr, 0, &lender, 1, &fdDesc);
            ASSERT_IT_OK(ret) << "CLOS decoder re-borrow after releasing table entries failed, name=" << name;
            activeNames.push_back(name);
            EXPECT_EQ(fdDesc.memid_cnt, static_cast<uint32_t>(CLOS_NUMA_SIZE / CLOS_BLOCK_SIZE));
        }
    }

    cleanup();
    IT_LOG_INFO << "P0-Clos-Decoder-Table-Full-01 done";
}

// ==================== Addr 借用（插件面 + pid→numa mock） ====================

namespace {

constexpr const char* ADDR_RESULT_FILE_NAME = "/mock_plugin_addr_result";
constexpr uint64_t ADDR_TEST_VA = 0x7f0000000000ULL;
constexpr uint64_t ADDR_TEST_SIZE = 128ULL * 1024ULL * 1024ULL; // 128MiB，满足导入对齐
constexpr uint32_t ADDR_REMOTE_NUMA_MIN = 34;                   // obmm stub 远端假 numa 起始值
constexpr uint32_t ADDR_REMOTE_NUMA_MAX = 256;
constexpr uint32_t ADDR_SOCKET_CHIP0 = 36;
constexpr uint32_t ADDR_SOCKET_CHIP1 = 236;

using AddrResultMap = std::map<std::string, std::string>;

std::string AddrResultPath(ubse::it::infra::ItNode& node)
{
    return node.GetSpec().workDir + ADDR_RESULT_FILE_NAME;
}

void ClearAddrResult(ubse::it::infra::ItNode& node)
{
    std::error_code ec;
    std::filesystem::remove(AddrResultPath(node), ec);
}

bool TryReadAddrResult(ubse::it::infra::ItNode& node, AddrResultMap& kv)
{
    std::ifstream ifs(AddrResultPath(node));
    if (!ifs.is_open()) {
        return false;
    }
    std::string line;
    while (std::getline(ifs, line)) {
        const size_t pos = line.find('=');
        if (pos == std::string::npos) {
            continue;
        }
        kv[line.substr(0, pos)] = line.substr(pos + 1);
    }
    return !kv.empty();
}

AddrResultMap InjectAddrCommand(ubse::it::infra::ItNode& node, const std::string& command, uint32_t timeoutMs = 30000)
{
    ClearAddrResult(node);
    auto ret = node.InjectAlarmEvent(1013, command);
    EXPECT_EQ(ret, UBSE_OK) << "Inject addr command failed: " << command;
    AddrResultMap kv;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        kv.clear();
        if (TryReadAddrResult(node, kv)) {
            return kv;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    ADD_FAILURE() << "Timeout waiting for mock_plugin addr result, cmd=" << command;
    return kv;
}

std::string MakeAddrCreateCommand(const std::string& name, const std::string& borrowerNodeId, uint32_t slotId,
                                  uint64_t pid)
{
    std::ostringstream oss;
    oss << "ADDR_CREATE_{name:" << name << ",borrower:" << borrowerNodeId << ",slot:" << slotId << ",pid:" << pid
        << ",flag:0,mode:0,va0:" << std::hex << ADDR_TEST_VA << ":" << std::dec << ADDR_TEST_SIZE << "}";
    return oss.str();
}

std::string GetAddrResultStr(const AddrResultMap& kv, const std::string& key)
{
    auto it = kv.find(key);
    if (it == kv.end()) {
        ADD_FAILURE() << "Missing addr result field: " << key;
        return "";
    }
    return it->second;
}

uint64_t GetAddrResultUint(const AddrResultMap& kv, const std::string& key)
{
    const std::string value = GetAddrResultStr(kv, key);
    try {
        return std::stoull(value);
    } catch (const std::exception&) {
        ADD_FAILURE() << "Invalid addr result field: " << key << "=" << value;
        return 0;
    }
}

void ExpectAddrResultRetOk(const AddrResultMap& kv)
{
    ASSERT_FALSE(kv.empty()) << "Addr result empty";
    ASSERT_NE(kv.find("ret"), kv.end()) << "Missing ret field";
    EXPECT_EQ(kv.at("ret"), "0") << "Addr command failed, ret=" << kv.at("ret");
}

void ExpectAddrBorrowDesc(const AddrResultMap& kv, const std::string& name, uint32_t slotId, uint64_t pid,
                          int64_t expectedSocket)
{
    ExpectAddrResultRetOk(kv);
    EXPECT_EQ(GetAddrResultStr(kv, "name"), name);
    EXPECT_EQ(GetAddrResultUint(kv, "pid"), pid);
    EXPECT_EQ(GetAddrResultUint(kv, "size"), ADDR_TEST_SIZE);
    EXPECT_EQ(GetAddrResultUint(kv, "slotId"), slotId);
    EXPECT_EQ(static_cast<int64_t>(GetAddrResultUint(kv, "socketId")), expectedSocket);
    uint64_t numaId = GetAddrResultUint(kv, "numaId");
    EXPECT_GE(numaId, ADDR_REMOTE_NUMA_MIN);
    EXPECT_LT(numaId, ADDR_REMOTE_NUMA_MAX);
    EXPECT_EQ(GetAddrResultStr(kv, "vaCount"), "1");
    EXPECT_EQ(GetAddrResultStr(kv, "va0"), std::to_string(ADDR_TEST_VA) + ":" + std::to_string(ADDR_TEST_SIZE));
}

bool FindDebtItem(const AddrResultMap& kv, const std::string& name, std::string& item)
{
    for (size_t i = 0;; ++i) {
        auto it = kv.find("item" + std::to_string(i));
        if (it == kv.end()) {
            return false;
        }
        if (it->second.rfind(name + ":", 0) == 0) {
            item = it->second;
            return true;
        }
    }
}

bool ParseDebtItem(const std::string& item, std::string& name, uint32_t& slotId, int64_t& socketId, uint64_t& pid,
                   uint64_t& size)
{
    std::stringstream ss(item);
    std::string tokens[6];
    size_t count = 0;
    while (count < 6 && std::getline(ss, tokens[count], ':')) {
        ++count;
    }
    if (count != 6) {
        return false;
    }
    try {
        name = tokens[0];
        slotId = static_cast<uint32_t>(std::stoul(tokens[3]));
        socketId = std::stoll(tokens[4]);
        pid = std::stoull(tokens[5]);
        size = std::stoull(tokens[2]);
    } catch (const std::exception&) {
        return false;
    }
    return true;
}

} // namespace

// ==================== addr (插件侧命令通道, 无 SDK/CLI 入口) ====================

namespace {

constexpr uint64_t addrSegSize = 128ULL * 1024ULL * 1024ULL;       // 与节点 blockSize 对齐
constexpr uint64_t addrTooSmallSegSize = 1ULL * 1024ULL * 1024ULL; // 小于服务端最小段大小(4MB)
constexpr uint32_t addrCmdTimeoutMs = 30000;

// 借出进程虚拟地址段：IT 各节点同机部署，直接用测试进程自身作为借出进程
struct AddrLenderVa {
    void* addr{nullptr};
    uint64_t size{0};

    AddrLenderVa() = default;
    AddrLenderVa(const AddrLenderVa&) = delete;
    AddrLenderVa& operator=(const AddrLenderVa&) = delete;

    ~AddrLenderVa()
    {
        if (addr != nullptr) {
            munmap(addr, size);
        }
    }
};

bool AllocLenderVa(uint64_t size, AddrLenderVa& va)
{
    void* addr = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (addr == MAP_FAILED) {
        return false;
    }
    va.addr = addr;
    va.size = size;
    return true;
}

// ADDR 借用请求必须在借出(导出)节点发起，导出节点与 NUMA 用例保持一致
std::string AddrExportNodeId(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    return (nodeIds.size() >= 4) ? "3" : "2";
}

ubse::it::infra::AddrCmdRequest MakeAddrCreateReq(const std::string& name, const std::string& borrowNodeId,
                                                  uint32_t lenderSlotIdNum, uint64_t pid, uint64_t va, uint64_t size)
{
    ubse::it::infra::AddrCmdRequest req;
    req.op = "create";
    req.name = name;
    req.borrowNodeId = borrowNodeId;
    req.lenderSlotId = lenderSlotIdNum;
    req.pid = pid;
    req.vaList.push_back({va, size});
    return req;
}

ubse::it::infra::AddrCmdResult SendAddrCmd(ubse::it::infra::ItCluster& cluster, const std::string& nodeId,
                                           const ubse::it::infra::AddrCmdRequest& req)
{
    ubse::it::infra::AddrCmdResult result;
    auto ret = ubse::it::infra::ItAddrCmdHelper::Send(cluster, nodeId, req, addrCmdTimeoutMs, result);
    if (ret != UBSE_OK) {
        // 通道失败（含结果文件半解析）时不得残留任何"看起来成功"的结果，ret 保持非 OK 哨兵
        result = ubse::it::infra::AddrCmdResult{};
        EXPECT_UBSE_OK(ret) << "addr cmd send/await failed, node=" << nodeId;
    }
    return result;
}

void DeleteAddrQuietly(ubse::it::infra::ItCluster& cluster, const std::string& exportNodeId, const std::string& name,
                       const std::string& borrowNodeId)
{
    ubse::it::infra::AddrCmdRequest delReq;
    delReq.op = "delete";
    delReq.name = name;
    delReq.borrowNodeId = borrowNodeId;
    auto delResult = SendAddrCmd(cluster, exportNodeId, delReq);
    if (delResult.ret != UBSE_OK) {
        IT_LOG_WARN << "cleanup addr delete failed, name=" << name << ", ret=" << delResult.ret;
    }
}

// 清空目标节点 obmm stub 残留记录，供"删除被跳过"类用例在断言后回收，避免污染同场景后续用例
void ResetObmmRecords(ubse::it::infra::ItCluster& cluster, const std::string& nodeId)
{
    ubse::it::infra::AddrCmdRequest resetReq;
    resetReq.op = "reset_obmm";
    auto resetResult = SendAddrCmd(cluster, nodeId, resetReq);
    EXPECT_UBSE_OK(resetResult.ret) << "reset obmm records failed, node=" << nodeId;
}

// 支持多段虚拟地址的 create 请求，flag/accessMode/socketId 由调用方按需设置
ubse::it::infra::AddrCmdRequest MakeAddrReq(const std::string& name, const std::string& borrowNodeId,
                                            uint32_t lenderSlotIdNum, uint64_t pid,
                                            const std::vector<ubse::it::infra::AddrVaSegment>& vaList)
{
    ubse::it::infra::AddrCmdRequest req;
    req.op = "create";
    req.name = name;
    req.borrowNodeId = borrowNodeId;
    req.lenderSlotId = lenderSlotIdNum;
    req.pid = pid;
    req.vaList = vaList;
    return req;
}

// 按借入节点查询 addr 账本（mock_plugin query 返回该节点全部账本条目）
ubse::it::infra::AddrCmdResult QueryAddrDebt(ubse::it::infra::ItCluster& cluster, const std::string& exportNodeId,
                                             const std::string& queryNodeId)
{
    ubse::it::infra::AddrCmdRequest queryReq;
    queryReq.op = "query";
    queryReq.borrowNodeId = queryNodeId;
    queryReq.queryNodeId = queryNodeId;
    auto result = SendAddrCmd(cluster, exportNodeId, queryReq);
    EXPECT_UBSE_OK(result.ret) << "addr debt query failed, node=" << queryNodeId;
    return result;
}

bool DebtContains(const ubse::it::infra::AddrCmdResult& result, const std::string& name)
{
    for (const auto& item : result.items) {
        if (item.name == name) {
            return true;
        }
    }
    return false;
}

// 节点 mock 控制目录（IT 框架下发给节点进程的 UBSE_IT_MOCK_CTRL_DIR）
std::string MockCtrlPath(ubse::it::infra::ItCluster& cluster, const std::string& nodeId, const std::string& file)
{
    return cluster.GetNode(nodeId).GetSpec().workDir + "/mock_ctrl/" + file;
}

// 写入/清理节点 mock 控制文件；析构时兜底清理，避免影响后续用例
class MockCtrlGuard {
public:
    explicit MockCtrlGuard(ubse::it::infra::ItCluster& cluster) : cluster_(cluster) {}
    MockCtrlGuard(const MockCtrlGuard&) = delete;
    MockCtrlGuard& operator=(const MockCtrlGuard&) = delete;

    ~MockCtrlGuard()
    {
        for (const auto& item : files_) {
            std::remove(MockCtrlPath(cluster_, item.first, item.second).c_str());
        }
    }

    void Set(const std::string& nodeId, const std::string& file, const std::string& content)
    {
        std::ofstream ofs(MockCtrlPath(cluster_, nodeId, file), std::ios::out | std::ios::trunc);
        ofs << content;
        ofs.close();
        files_.emplace_back(nodeId, file);
    }

    void Clear(const std::string& nodeId, const std::string& file)
    {
        std::remove(MockCtrlPath(cluster_, nodeId, file).c_str());
    }

private:
    ubse::it::infra::ItCluster& cluster_;
    std::vector<std::pair<std::string, std::string>> files_;
};

// 借出节点 UMMU 容量守卫：析构时把各 chip 的 TID/ATE 容量恢复为默认（0 = 不限），
// 保证用例中途失败（ASSERT 提前返回）也不残留容量配置影响后续用例
class UmmuCapGuard {
public:
    explicit UmmuCapGuard(ubse::it::infra::ItCluster& cluster, const std::string& lenderNodeId)
        : cluster_(cluster),
          lenderNodeId_(lenderNodeId)
    {
    }

    ~UmmuCapGuard()
    {
        auto& lenderNode = cluster_.GetNode(lenderNodeId_);
        for (uint32_t chip = 0; chip < ubse::it::infra::IT_CHIPS_PER_NODE; ++chip) {
            lenderNode.SetUmmuAteCapacity(chip, 0);
            lenderNode.SetUmmuTidCapacity(chip, 0);
        }
    }

private:
    ubse::it::infra::ItCluster& cluster_;
    std::string lenderNodeId_;
};

// obmm stub 计数与存活记录数（<ctrlDir>/obmm_stats）
struct ObmmStats {
    uint64_t exportOk{0};
    uint64_t exportFail{0};
    uint64_t importOk{0};
    uint64_t importFail{0};
    uint64_t unexportOk{0};
    uint64_t unexportFail{0};
    uint64_t unimportOk{0};
    uint64_t unimportFail{0};
    uint64_t exportAlive{0};
    uint64_t importAlive{0};
};

// 读取节点 obmm stub 统计；节点尚未执行过 obmm 操作时文件不存在，返回 false
bool ReadObmmStats(ubse::it::infra::ItCluster& cluster, const std::string& nodeId, ObmmStats& stats)
{
    std::ifstream ifs(MockCtrlPath(cluster, nodeId, "obmm_stats"));
    if (!ifs.is_open()) {
        return false;
    }
    std::map<std::string, uint64_t> kv;
    std::string line;
    while (std::getline(ifs, line)) {
        auto pos = line.find('=');
        if (pos == std::string::npos) {
            continue;
        }
        kv[line.substr(0, pos)] = std::strtoull(line.substr(pos + 1).c_str(), nullptr, 10);
    }
    auto value = [&kv](const char* key) {
        auto it = kv.find(key);
        return it == kv.end() ? static_cast<uint64_t>(0) : it->second;
    };
    stats.exportOk = value("export_ok");
    stats.exportFail = value("export_fail");
    stats.importOk = value("import_ok");
    stats.importFail = value("import_fail");
    stats.unexportOk = value("unexport_ok");
    stats.unexportFail = value("unexport_fail");
    stats.unimportOk = value("unimport_ok");
    stats.unimportFail = value("unimport_fail");
    stats.exportAlive = value("export_alive");
    stats.importAlive = value("import_alive");
    return true;
}

} // namespace

// P0-Addr-Borrow-FakeNuma-Ok-01: 插件面 addr 借用全流程（经 mock_plugin 命令入口直调 UbseMemAddrCreate/Delete）
// 节点2为导出/发起节点(slotId=2)，节点1为借入节点；节点 pid→numa 由 ubse_os_util_it_mock
// 的 ctrl 文件驱动（addr_numa_id 返回给所有 pid、addr_numa_fail_pid 使指定 pid 读取失败）：
//   1) pid 4242 → numa2(chip1/socket236)：创建成功，desc 与账本回显 socketId=236、远端假 numa 在 [34,256)
//   2) CLI display borrow_detail 全类型查询可见，CLI delete -t addr 归还后账本清空
//   3) pid 4243 → numa0(chip0/socket36)：再次创建验证 socket 随伪造 numa 切换，mock_plugin DELETE 归还
//   4) 令 pid 4242 的 numa 读取失败后同 pid 创建失败
void RunP0AddrBorrowFakeNumaOk01(ubse::it::infra::ItCluster& cluster)
{
    auto& borrowerNode = cluster.GetNode("1");
    auto& lenderNode = cluster.GetNode("2");
    const uint32_t lenderSlotId = lenderNode.GetSpec().slotId;
    const std::string nameChip1 = "it_addr_fake_numa_c1";
    const std::string nameChip0 = "it_addr_fake_numa_c0";
    const std::string nameNoNuma = "it_addr_no_numa_fail";
    const uint64_t pidChip1 = 4242;
    const uint64_t pidChip0 = 4243;

    // 节点 pid→numa mock 控制文件由 MockCtrlGuard 析构兜底清理，避免影响后续用例
    MockCtrlGuard ctrl(cluster);
    auto cleanup = [&]() {
        cluster.GetCliInvoker("1").DeleteMemory(nameChip1, "addr");
        cluster.GetCliInvoker("1").DeleteMemory(nameChip0, "addr");
        cluster.GetCliInvoker("1").DeleteMemory(nameNoNuma, "addr");
    };

    // 1) 伪造 numa2 → chip1/socket236，创建 addr 借用
    ctrl.Set("2", "addr_numa_id", "2");
    auto createKv = InjectAddrCommand(lenderNode, MakeAddrCreateCommand(nameChip1, "1", lenderSlotId, pidChip1));
    ASSERT_FALSE(createKv.empty());
    if (createKv["ret"] != "0") {
        cleanup();
        FAIL() << "addr create with numa2 failed, ret=" << createKv["ret"];
    }
    ExpectAddrBorrowDesc(createKv, nameChip1, lenderSlotId, pidChip1, ADDR_SOCKET_CHIP1);

    // 2) CLI borrow_detail 全类型查询可见该借用（-bt 只接受 numa/fd/share）
    std::vector<ubse::it::infra::ItMemBorrowDetail> borrowDetails;
    EXPECT_IT_OK(cluster.GetCliInvoker("1").DisplayMemoryBorrowDetail(borrowDetails));
    bool found = false;
    for (const auto& detail : borrowDetails) {
        if (detail.name == nameChip1) {
            found = true;
            break;
        }
    }
    EXPECT_TRUE(found) << "display borrow_detail should contain " << nameChip1;

    // 账本查询回显借出信息（pid/socket/size）
    auto debtKv = InjectAddrCommand(borrowerNode, "ADDR_DEBT_{node:1}");
    ExpectAddrResultRetOk(debtKv);
    std::string debtItem;
    ASSERT_TRUE(FindDebtItem(debtKv, nameChip1, debtItem)) << "addr debt not found for " << nameChip1;
    std::string debtName;
    uint32_t debtSlotId = 0;
    int64_t debtSocketId = 0;
    uint64_t debtPid = 0;
    uint64_t debtSize = 0;
    ASSERT_TRUE(ParseDebtItem(debtItem, debtName, debtSlotId, debtSocketId, debtPid, debtSize))
        << "parse addr debt item failed: " << debtItem;
    EXPECT_EQ(debtName, nameChip1);
    EXPECT_EQ(debtSlotId, lenderSlotId);
    EXPECT_EQ(debtSocketId, ADDR_SOCKET_CHIP1);
    EXPECT_EQ(debtPid, pidChip1);
    EXPECT_EQ(debtSize, ADDR_TEST_SIZE);

    // CLI 归还并确认账本清空
    EXPECT_IT_OK(cluster.GetCliInvoker("1").DeleteMemory(nameChip1, "addr"));
    debtKv = InjectAddrCommand(borrowerNode, "ADDR_DEBT_{node:1}");
    ExpectAddrResultRetOk(debtKv);
    EXPECT_EQ(GetAddrResultUint(debtKv, "count"), 0);

    // 3) 伪造 numa0 → chip0/socket36
    ctrl.Set("2", "addr_numa_id", "0");
    createKv = InjectAddrCommand(lenderNode, MakeAddrCreateCommand(nameChip0, "1", lenderSlotId, pidChip0));
    ASSERT_FALSE(createKv.empty());
    if (createKv["ret"] != "0") {
        cleanup();
        FAIL() << "addr create with numa0 failed, ret=" << createKv["ret"];
    }
    ExpectAddrBorrowDesc(createKv, nameChip0, lenderSlotId, pidChip0, ADDR_SOCKET_CHIP0);
    auto deleteKv = InjectAddrCommand(borrowerNode, "ADDR_DELETE_{name:" + nameChip0 + ",borrower:1}");
    ExpectAddrResultRetOk(deleteKv);

    // 4) 令 pid 4242 的 numa 读取失败后同 pid 创建应失败
    ctrl.Set("2", "addr_numa_fail_pid", std::to_string(pidChip1));
    auto failKv = InjectAddrCommand(lenderNode, MakeAddrCreateCommand(nameNoNuma, "1", lenderSlotId, pidChip1));
    ASSERT_FALSE(failKv.empty());
    EXPECT_NE(failKv["ret"], "0") << "addr create for pid with unreadable numa should fail";

    cleanup();
    IT_LOG_INFO << "P0-Addr-Borrow-FakeNuma-Ok-01 done";
}

// ==================== UMMU TID/ATE 表容量（提供方 export 侧上限） ====================

// P0-UmmuTidFullLargeBlock-Borrow-01: 全尺寸 TID 表占满（two_nodes 默认 blockSize=128MiB）。
// 一笔借用路由至单个 socket（ScoreAndRank topK=1），128GiB = 1024 个 export block，借出方该
// socket 的 TID 表（capacity=1024）被真实占满（tidUsed=1024）；而 ATE 段（granule=0 → 2MiB/段）
// 仅占 128GiB/2MiB=64K/128K，仍有余量可记录——证明 TID 是这笔借用下的约束项。
// 与 block512 场景的 ATE 全尺寸占满用例互补，共同验证 TID/ATE 两容量解耦。
// 删除首借释放全部 TID/ATE 表项后恢复。
void RunP0UmmuTidFullLargeBlockBorrow01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    const std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    const uint32_t lenderSlotId = cluster.GetNode(lenderNodeId).GetSpec().slotId;
    const uint32_t localSlotId = cluster.GetNode("1").GetSpec().slotId;

    auto& sdk = cluster.GetSdkClient("1");
    auto& lenderNode = cluster.GetNode(lenderNodeId);

    // blockSize=128MiB（two_nodes 默认，os.page_size=4K → 128M）
    constexpr uint64_t blockSize = 128ULL * 1024ULL * 1024ULL;
    constexpr uint64_t fillSize = 128ULL * 1024ULL * 1024ULL * 1024ULL;              // 128GiB = 1024 block
    constexpr uint32_t kExports = static_cast<uint32_t>(fillSize / blockSize);       // 1024
    constexpr uint64_t segmentSize = 2ULL * 1024ULL * 1024ULL;                       // granule=0 → 2MiB/段
    constexpr uint32_t kAteSegments = static_cast<uint32_t>(fillSize / segmentSize); // 64K 段
    constexpr uint32_t kTidCapacity = 1024;
    constexpr uint64_t smallBorrow = 128ULL * 1024ULL * 1024ULL; // 128MiB → 1 block

    ubs_mem_lender_t lender{};
    lender.slot_id = lenderSlotId;
    ASSERT_TRUE(FillLenderTopoInfo(sdk, localSlotId, lenderSlotId, lender))
        << "No topo link from " << localSlotId << " to " << lenderSlotId;
    lender.lender_size = fillSize;

    for (uint32_t chip = 0; chip < ubse::it::infra::IT_CHIPS_PER_NODE; ++chip) {
        ASSERT_IT_OK(lenderNode.SetUmmuAteGranule(chip, 0));
        ASSERT_IT_OK(lenderNode.SetUmmuAteCapacity(chip, ubse::it::infra::ObmmStubControl::IT_ATE_SEGMENTS_MAX));
        ASSERT_IT_OK(lenderNode.SetUmmuTidCapacity(chip, kTidCapacity));
    }
    // 析构兜底恢复容量，失败路径也不残留
    UmmuCapGuard ummuGuard(cluster, lenderNodeId);
    const char* nameFull1 = "it_p0_ummu_tidfull1";
    const char* nameFull2 = "it_p0_ummu_tidfull2";

    ubs_mem_fd_desc_t fdDesc{};
    ASSERT_IT_OK(ubs_mem_fd_create_with_lender(nameFull1, nullptr, 0, &lender, 1, &fdDesc));
    WaitForFdReady(sdk, nameFull1);
    ASSERT_TRUE(IsFdExist(sdk, nameFull1)) << "首笔 128GiB 借用应导出成功";
    EXPECT_EQ(lenderNode.GetUmmuTidUsed(0) + lenderNode.GetUmmuTidUsed(1), kExports)
        << "128GiB 借用于 128MiB block 时应导出 1024 次、真实占满借出方 TID 表(1024)";
    EXPECT_EQ(lenderNode.GetUmmuAteUsed(0) + lenderNode.GetUmmuAteUsed(1), kAteSegments)
        << "128GiB 借用于 granule=0 时应仅占 64K 个 ATE 段，仍余 64K 可记录——TID 才是约束项";

    // 删除首借释放全部 TID/ATE 表项后恢复
    ASSERT_IT_OK(sdk.MemFdDelete(nameFull1));
    EXPECT_EQ(lenderNode.GetUmmuTidUsed(0) + lenderNode.GetUmmuTidUsed(1), 0u) << "删除借用应释放全部 TID";
    EXPECT_EQ(lenderNode.GetUmmuAteUsed(0) + lenderNode.GetUmmuAteUsed(1), 0u) << "删除借用应释放全部 ATE 段";
    lender.lender_size = smallBorrow;
    ASSERT_IT_OK(ubs_mem_fd_create_with_lender(nameFull2, nullptr, 0, &lender, 1, &fdDesc));
    WaitForFdReady(sdk, nameFull2);
    ASSERT_TRUE(IsFdExist(sdk, nameFull2)) << "删除释放全部 TID/ATE 表项后借用应恢复成功";

    sdk.MemFdDelete(nameFull2);
    IT_LOG_INFO << "P0-UmmuTidFullLargeBlock-Borrow-01 done";
}

// P0-UmmuAteFullLargeBlock-Borrow-01（blockSize=512MiB 场景）：验证 TID/ATE 对 blockSize 的解耦依赖。
// 一笔导出 = 1 block = 1 TID + blockSize/granuleSize 个连续 ate 段。256GiB 借用于 512MiB block 下
// 导出 512 次（SplitObmmExportSize → 每 block 一次 obmm_export）：TID 占用 512（余 512/1024），
// ate 段占用 512×256=131072=128K（granule=0 → 2MiB/段，位图占满）。第二笔（128MiB→1 block→需 256 段）
// 无连续段 → 导出失败（-ENOSPC，FD 不达 EXIST）；失败发生在 ate 而非 TID，故 TID 占用保持不变。
// 删除首借释放全部段后恢复。
void RunP0UmmuAteFullLargeBlockBorrow01(ubse::it::infra::ItCluster& cluster)
{
    const auto& nodeIds = cluster.GetNodeIds();
    const std::string lenderNodeId = (nodeIds.size() >= 4) ? "3" : "2";
    const uint32_t lenderSlotId = cluster.GetNode(lenderNodeId).GetSpec().slotId;
    const uint32_t localSlotId = cluster.GetNode("1").GetSpec().slotId;

    auto& sdk = cluster.GetSdkClient("1");
    auto& lenderNode = cluster.GetNode(lenderNodeId);

    // blockSize=512MiB（场景配置 obmm.memory.block.size=512(MB)）
    constexpr uint64_t blockSize = 512ULL * 1024ULL * 1024ULL;
    constexpr uint64_t fillSize = 256ULL * 1024ULL * 1024ULL * 1024ULL;                   // 256GiB = 512 block
    constexpr uint32_t kExports = static_cast<uint32_t>(fillSize / blockSize);            // 512
    constexpr uint32_t kSegments = ubse::it::infra::ObmmStubControl::IT_ATE_SEGMENTS_MAX; // 128K
    constexpr uint32_t kTidCapacity = 1024;
    constexpr uint64_t smallBorrow = 128ULL * 1024ULL * 1024ULL; // 128MiB → 1 block

    ubs_mem_lender_t lender{};
    lender.slot_id = lenderSlotId;
    ASSERT_TRUE(FillLenderTopoInfo(sdk, localSlotId, lenderSlotId, lender))
        << "No topo link from " << localSlotId << " to " << lenderSlotId;
    lender.lender_size = fillSize;

    for (uint32_t chip = 0; chip < ubse::it::infra::IT_CHIPS_PER_NODE; ++chip) {
        ASSERT_IT_OK(lenderNode.SetUmmuAteGranule(chip, 0));
        ASSERT_IT_OK(lenderNode.SetUmmuAteCapacity(chip, kSegments));
        ASSERT_IT_OK(lenderNode.SetUmmuTidCapacity(chip, kTidCapacity));
    }
    // 析构兜底恢复容量，失败路径也不残留
    UmmuCapGuard ummuGuard(cluster, lenderNodeId);
    const char* nameFull1 = "it_p0_ummu_ate128k1";
    const char* nameFull2 = "it_p0_ummu_ate128k2";
    const char* nameFull3 = "it_p0_ummu_ate128k3";

    ubs_mem_fd_desc_t fdDesc{};
    ASSERT_IT_OK(ubs_mem_fd_create_with_lender(nameFull1, nullptr, 0, &lender, 1, &fdDesc));
    WaitForFdReady(sdk, nameFull1);
    ASSERT_TRUE(IsFdExist(sdk, nameFull1)) << "首笔 256GiB 借用应导出成功";
    EXPECT_EQ(lenderNode.GetUmmuAteUsed(0) + lenderNode.GetUmmuAteUsed(1), kSegments)
        << "256GiB 借用于 512MiB block/granule=0 时应占满 128K 个连续 2MiB ATE 段";
    EXPECT_EQ(lenderNode.GetUmmuTidUsed(0) + lenderNode.GetUmmuTidUsed(1), kExports)
        << "256GiB 借用于 512MiB block 时应仅导出 512 次、占用 512 个 TID";

    // ate 段 100% 占用而 TID 仍有余量：第二笔（128MiB→1 block→需 256 段）无连续段 → 导出失败
    lender.lender_size = smallBorrow;
    int32_t fullRet = ubs_mem_fd_create_with_lender(nameFull2, nullptr, 0, &lender, 1, &fdDesc);
    EXPECT_NE(fullRet, UBS_SUCCESS) << "借出方 ate 段占满时第二笔借用应导出失败";
    EXPECT_TRUE(WaitForFdNotExist(sdk, nameFull2, 8)) << "借出方 ate 段占满时第二笔借用不应创建 FD";
    EXPECT_EQ(lenderNode.GetUmmuTidUsed(0) + lenderNode.GetUmmuTidUsed(1), kExports)
        << "失败发生在 ate 段占满而非 TID 占满，第二笔借用后 TID 占用应保持不变";

    // 删除首借释放全部段后恢复
    ASSERT_IT_OK(sdk.MemFdDelete(nameFull1));
    EXPECT_EQ(lenderNode.GetUmmuAteUsed(0) + lenderNode.GetUmmuAteUsed(1), 0u) << "删除借用应释放全部 ATE 段";
    EXPECT_EQ(lenderNode.GetUmmuTidUsed(0) + lenderNode.GetUmmuTidUsed(1), 0u) << "删除借用应释放全部 TID";
    lender.lender_size = fillSize;
    ASSERT_IT_OK(ubs_mem_fd_create_with_lender(nameFull3, nullptr, 0, &lender, 1, &fdDesc));
    WaitForFdReady(sdk, nameFull3);
    ASSERT_TRUE(IsFdExist(sdk, nameFull3)) << "删除释放全部 ate 段后借用应恢复成功";

    sdk.MemFdDelete(nameFull2);
    sdk.MemFdDelete(nameFull3);
    IT_LOG_INFO << "P0-UmmuAteFullLargeBlock-Borrow-01 done";
}

// P0-AddrCreate-Ok-01: 插件侧 addr 借用成功（命令下发到借出节点）
void RunP0AddrCreateOk01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);
    const uint32_t exportNodeIdNum = NodeIdOf(cluster, exportNodeId);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const std::string name = "it_p0_addr_create_ok";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, exportNodeIdNum, static_cast<uint64_t>(getpid()),
                                       reinterpret_cast<uint64_t>(va.addr), va.size);
    auto createResult = SendAddrCmd(cluster, exportNodeId, createReq);

    ASSERT_UBSE_OK(createResult.ret) << "addr create should succeed";
    ASSERT_EQ(createResult.items.size(), 1u);
    EXPECT_EQ(createResult.items[0].name, name);
    EXPECT_EQ(createResult.items[0].lenderPid, static_cast<uint64_t>(getpid()));
    EXPECT_EQ(createResult.items[0].lenderSlotId, exportNodeIdNum);

    DeleteAddrQuietly(cluster, exportNodeId, name, borrowerNodeId);
    IT_LOG_INFO << "P0-AddrCreate-Ok-01 passed";
}

// P0-AddrCreate-Dup-01: 同名重复借用
void RunP0AddrCreateDup01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const std::string name = "it_p0_addr_create_dup";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    auto createResult = SendAddrCmd(cluster, exportNodeId, createReq);
    ASSERT_UBSE_OK(createResult.ret) << "first addr create should succeed";

    auto dupResult = SendAddrCmd(cluster, exportNodeId, createReq);
    EXPECT_EQ(dupResult.ret, UBSE_ERR_EXISTED) << "duplicate addr create should return UBSE_ERR_EXISTED";

    DeleteAddrQuietly(cluster, exportNodeId, name, borrowerNodeId);
    IT_LOG_INFO << "P0-AddrCreate-Dup-01 passed";
}

// P0-AddrCreate-OverLen-01: name 超长
void RunP0AddrCreateOverLen01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const std::string name(64, 'a');
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    EXPECT_EQ(result.ret, UBSE_ERR_INVALID_ARG) << "over-length name should be rejected";

    IT_LOG_INFO << "P0-AddrCreate-OverLen-01 passed";
}

// P0-AddrCreate-InvalidChar-01: name 含非法字符
void RunP0AddrCreateInvalidChar01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    // 1013 命令通道只允许 sentry 白名单字符（字母数字与 _ {} ' " : [] , 空格 -），
    // '$' 等字符会让整个事件被 hasInvalidChars 丢弃，因此这里用同样被 CheckName 拒绝的 '['
    const std::string name = "it_p0_addr_bad[1]";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    EXPECT_EQ(result.ret, UBSE_ERR_INVALID_ARG) << "name with illegal character should be rejected";

    IT_LOG_INFO << "P0-AddrCreate-InvalidChar-01 passed";
}

// P0-AddrCreate-InvalidVal-01: 借出进程 pid=0
void RunP0AddrCreateInvalidVal01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const std::string name = "it_p0_addr_pid_zero";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId), 0,
                                       reinterpret_cast<uint64_t>(va.addr), va.size);
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    EXPECT_EQ(result.ret, UBSE_ERR_INVALID_ARG) << "pid=0 should be rejected";

    IT_LOG_INFO << "P0-AddrCreate-InvalidVal-01 passed";
}

// P0-AddrCreate-InvalidVal-02: 地址段大小小于 4MB
void RunP0AddrCreateInvalidVal02(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrTooSmallSegSize, va)) << "mmap lender va failed";

    const std::string name = "it_p0_addr_small_seg";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    EXPECT_EQ(result.ret, UBSE_ERR_INVALID_ARG) << "segment smaller than 4MB should be rejected";

    IT_LOG_INFO << "P0-AddrCreate-InvalidVal-02 passed";
}

// P0-AddrDel-Ok-01: 创建后删除
void RunP0AddrDelOk01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const std::string name = "it_p0_addr_del_ok";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    auto createResult = SendAddrCmd(cluster, exportNodeId, createReq);
    ASSERT_UBSE_OK(createResult.ret) << "addr create should succeed";

    ubse::it::infra::AddrCmdRequest delReq;
    delReq.op = "delete";
    delReq.name = name;
    delReq.borrowNodeId = borrowerNodeId;
    auto delResult = SendAddrCmd(cluster, exportNodeId, delReq);
    EXPECT_UBSE_OK(delResult.ret) << "addr delete should succeed";

    IT_LOG_INFO << "P0-AddrDel-Ok-01 passed";
}

// P0-AddrDel-NotExist-01: 删除不存在的借用
void RunP0AddrDelNotExist01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    ubse::it::infra::AddrCmdRequest delReq;
    delReq.op = "delete";
    delReq.name = "it_p0_addr_not_exist";
    delReq.borrowNodeId = borrowerNodeId;
    auto result = SendAddrCmd(cluster, exportNodeId, delReq);
    EXPECT_EQ(result.ret, UBSE_ERR_NOT_EXIST) << "delete non-existent addr borrow should return UBSE_ERR_NOT_EXIST";

    IT_LOG_INFO << "P0-AddrDel-NotExist-01 passed";
}

// P0-AddrDebtQuery-Ok-01: 创建后按借入节点查询 addr 账本
void RunP0AddrDebtQueryOk01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const std::string name = "it_p0_addr_debt_query";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    auto createResult = SendAddrCmd(cluster, exportNodeId, createReq);
    ASSERT_UBSE_OK(createResult.ret) << "addr create should succeed";

    ubse::it::infra::AddrCmdRequest queryReq;
    queryReq.op = "query";
    queryReq.name = name;
    queryReq.borrowNodeId = borrowerNodeId;
    queryReq.queryNodeId = borrowerNodeId;
    auto queryResult = SendAddrCmd(cluster, exportNodeId, queryReq);
    ASSERT_UBSE_OK(queryResult.ret) << "addr debt query should succeed";

    bool found = false;
    for (const auto& item : queryResult.items) {
        if (item.name == name) {
            found = true;
            EXPECT_EQ(item.lenderPid, static_cast<uint64_t>(getpid()));
            EXPECT_EQ(item.lenderSlotId, NodeIdOf(cluster, exportNodeId));
        }
    }
    EXPECT_TRUE(found) << "addr debt query should contain name=" << name << ", count=" << queryResult.items.size();

    DeleteAddrQuietly(cluster, exportNodeId, name, borrowerNodeId);
    IT_LOG_INFO << "P0-AddrDebtQuery-Ok-01 passed";
}

// P0-AddrCreate-MultiSeg-01: 一个请求携带两段虚拟地址
void RunP0AddrCreateMultiSeg01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize * 2, va)) << "mmap lender va failed";

    const uint64_t segSize = addrSegSize; // 两段各 128MiB，满足 NUMA_REMOTE 导入 128MiB 对齐
    const uint64_t base = reinterpret_cast<uint64_t>(va.addr);
    const std::string name = "it_p0_addr_multi_seg";
    auto createReq = MakeAddrReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId), static_cast<uint64_t>(getpid()),
                                 {{base, segSize}, {base + segSize, segSize}});
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    EXPECT_UBSE_OK(result.ret) << "multi-segment addr create should succeed";
    EXPECT_EQ(result.items.size(), 1u);
    if (result.items.size() == 1u) {
        EXPECT_EQ(result.items[0].size, addrSegSize * 2) << "ledger size should be the sum of all segments";
        IT_LOG_INFO << "P0-AddrCreate-MultiSeg-01 ledger size=" << result.items[0].size;
    }

    if (result.ret == UBSE_OK) {
        DeleteAddrQuietly(cluster, exportNodeId, name, borrowerNodeId);
    }
    IT_LOG_INFO << "P0-AddrCreate-MultiSeg-01 passed, ret=" << result.ret;
}

// P0-AddrCreate-Flag-01: flag=1（写时延补偿）
void RunP0AddrCreateFlag01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const std::string name = "it_p0_addr_flag";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    createReq.flag = 1;
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    EXPECT_UBSE_OK(result.ret) << "addr create with flag=1 should succeed";

    if (result.ret == UBSE_OK) {
        DeleteAddrQuietly(cluster, exportNodeId, name, borrowerNodeId);
    }
    IT_LOG_INFO << "P0-AddrCreate-Flag-01 passed, ret=" << result.ret;
}

// P0-AddrCreate-AccessMode-01: exportAccessMode=1
void RunP0AddrCreateAccessMode01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const std::string name = "it_p0_addr_access_mode1";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    createReq.exportAccessMode = 1;
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    EXPECT_UBSE_OK(result.ret) << "addr create with exportAccessMode=1 should succeed";

    if (result.ret == UBSE_OK) {
        DeleteAddrQuietly(cluster, exportNodeId, name, borrowerNodeId);
    }
    IT_LOG_INFO << "P0-AddrCreate-AccessMode-01 passed, ret=" << result.ret;
}

// P0-AddrCreate-AccessMode-02: exportAccessMode=2（服务端降级为 0）
void RunP0AddrCreateAccessMode02(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const std::string name = "it_p0_addr_access_mode2";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    createReq.exportAccessMode = 2;
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    EXPECT_UBSE_OK(result.ret) << "addr create with exportAccessMode=2 should be downgraded, not rejected";

    if (result.ret == UBSE_OK) {
        DeleteAddrQuietly(cluster, exportNodeId, name, borrowerNodeId);
    }
    IT_LOG_INFO << "P0-AddrCreate-AccessMode-02 passed, ret=" << result.ret;
}

// P0-AddrCreate-Socket-01: lenderSocketId=0
void RunP0AddrCreateSocket01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const std::string name = "it_p0_addr_socket0";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    createReq.lenderSocketId = 0;
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    EXPECT_UBSE_OK(result.ret) << "addr create with lenderSocketId=0 should succeed";

    if (result.ret == UBSE_OK) {
        DeleteAddrQuietly(cluster, exportNodeId, name, borrowerNodeId);
    }
    IT_LOG_INFO << "P0-AddrCreate-Socket-01 passed, ret=" << result.ret;
}

// P0-AddrCreate-Socket-02: lenderSocketId=1
void RunP0AddrCreateSocket02(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const std::string name = "it_p0_addr_socket1";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    createReq.lenderSocketId = 1;
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    EXPECT_UBSE_OK(result.ret) << "addr create with lenderSocketId=1 should succeed";

    if (result.ret == UBSE_OK) {
        DeleteAddrQuietly(cluster, exportNodeId, name, borrowerNodeId);
    }
    IT_LOG_INFO << "P0-AddrCreate-Socket-02 passed, ret=" << result.ret;
}

// P0-AddrCreate-NameBoundMax-01: name=47 字节（服务端要求 size < 48）
void RunP0AddrCreateNameBoundMax01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const std::string name(47, 'a');
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    EXPECT_UBSE_OK(result.ret) << "name with 47 bytes should be accepted";

    if (result.ret == UBSE_OK) {
        DeleteAddrQuietly(cluster, exportNodeId, name, borrowerNodeId);
    }
    IT_LOG_INFO << "P0-AddrCreate-NameBoundMax-01 passed, ret=" << result.ret;
}

// P0-AddrCreate-NameBoundOver-01: name=48 字节（超出上限）
void RunP0AddrCreateNameBoundOver01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const std::string name(48, 'a');
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    EXPECT_EQ(result.ret, UBSE_ERR_INVALID_ARG) << "name with 48 bytes should be rejected";

    IT_LOG_INFO << "P0-AddrCreate-NameBoundOver-01 passed, ret=" << result.ret;
}

// P0-AddrCreate-SegBoundMin-01: 地址段大小=4MB（服务端最小段大小）
void RunP0AddrCreateSegBoundMin01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(UBS_MEM_MIN_SIZE, va)) << "mmap lender va failed";

    const std::string name = "it_p0_addr_seg_min";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    // 富模型语义：4MB 段满足服务端最小段大小(4MB)，但小于 cc 表最小映射粒度(8MiB)，
    // decoder 无法映射，创建失败并映射为 INTERNAL(1005)；base 最小模型无 grain 概念才接受
    EXPECT_EQ(result.ret, UBS_ENGINE_ERR_INTERNAL) << "4MB segment below cc-table grain(8MiB) should fail at decoder";

    if (result.ret == UBSE_OK) {
        DeleteAddrQuietly(cluster, exportNodeId, name, borrowerNodeId);
    }
    IT_LOG_INFO << "P0-AddrCreate-SegBoundMin-01 passed, ret=" << result.ret;
}

// P0-AddrCreate-EmptyVaList-01: vaList 为空
void RunP0AddrCreateEmptyVaList01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    const std::string name = "it_p0_addr_empty_va";
    auto createReq =
        MakeAddrReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId), static_cast<uint64_t>(getpid()), {});
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    // 实测：空 vaList 能通过参数校验，在算法分配阶段失败
    EXPECT_EQ(result.ret, UBSE_ERR_ALLOCATE) << "addr create with empty vaList should fail in allocation";

    if (result.ret == UBSE_OK) {
        DeleteAddrQuietly(cluster, exportNodeId, name, borrowerNodeId);
    }
    IT_LOG_INFO << "P0-AddrCreate-EmptyVaList-01 passed, ret=" << result.ret;
}

// P0-AddrCreate-DupSeg-01: 同一段虚拟地址重复出现两次（探索服务端行为）
void RunP0AddrCreateDupSeg01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const uint64_t base = reinterpret_cast<uint64_t>(va.addr);
    const std::string name = "it_p0_addr_dup_seg";
    auto createReq = MakeAddrReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId), static_cast<uint64_t>(getpid()),
                                 {{base, addrSegSize}, {base, addrSegSize}});
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    // 实测：服务端不对地址段去重，重复段按两段累加，账本大小为请求的两倍
    EXPECT_UBSE_OK(result.ret) << "duplicate segments are accepted by server";
    EXPECT_EQ(result.items.size(), 1u);
    if (result.items.size() == 1u) {
        EXPECT_EQ(result.items[0].size, addrSegSize * 2) << "ledger size should count duplicated segments twice";
    }

    if (result.ret == UBSE_OK) {
        DeleteAddrQuietly(cluster, exportNodeId, name, borrowerNodeId);
    }
    IT_LOG_INFO << "P0-AddrCreate-DupSeg-01 passed";
}

// P0-AddrCreate-BadPid-01: 借出进程 numa 信息读取失败
void RunP0AddrCreateBadPid01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    // 借用不存在的 pid，并让导出节点的 pid→numa mock 对该 pid 返回失败
    const uint64_t badPid = static_cast<uint64_t>(getpid()) + 1000000;
    MockCtrlGuard ctrl(cluster);
    ctrl.Set(exportNodeId, "addr_numa_fail_pid", std::to_string(badPid));

    const std::string name = "it_p0_addr_bad_pid";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId), badPid,
                                       reinterpret_cast<uint64_t>(va.addr), va.size);
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    EXPECT_EQ(result.ret, UBSE_ERR_INTERNAL) << "pid whose numa info is unreadable should fail with INTERNAL";

    if (result.ret == UBSE_OK) {
        DeleteAddrQuietly(cluster, exportNodeId, name, borrowerNodeId);
    }
    IT_LOG_INFO << "P0-AddrCreate-BadPid-01 passed, ret=" << result.ret;
}

// P0-AddrCreate-NodeMismatch-01: 命令下发节点与 lenderSlotId 指向的导出节点不一致
void RunP0AddrCreateNodeMismatch01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const std::string name = "it_p0_addr_node_mismatch";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    // 命令下发到借入节点，而 lenderSlotId 仍指向导出节点
    auto result = SendAddrCmd(cluster, borrowerNodeId, createReq);
    EXPECT_EQ(result.ret, UBSE_ERR_INVALID_ARG) << "export node mismatching request node should be rejected";

    IT_LOG_INFO << "P0-AddrCreate-NodeMismatch-01 passed, ret=" << result.ret;
}

// P0-AddrCreate-NumaNotFound-01: pid 所在 numa 在节点 numa 信息中不存在
void RunP0AddrCreateNumaNotFound01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    MockCtrlGuard ctrl(cluster);
    ctrl.Set(exportNodeId, "addr_numa_id", "99"); // IT mock 节点不存在该 numa

    const std::string name = "it_p0_addr_numa_not_found";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    EXPECT_EQ(result.ret, UBSE_ERR_INTERNAL) << "numa not found on export node should fail with INTERNAL";

    if (result.ret == UBSE_OK) {
        DeleteAddrQuietly(cluster, exportNodeId, name, borrowerNodeId);
    }
    IT_LOG_INFO << "P0-AddrCreate-NumaNotFound-01 passed, ret=" << result.ret;
}

// P0-AddrCreate-ExportFail-01: obmm 导出失败，账本与 obmm 记录均不应残留
void RunP0AddrCreateExportFail01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    ObmmStats before{};
    if (!ReadObmmStats(cluster, exportNodeId, before)) {
        IT_LOG_WARN << "obmm stats missing on export node, treat baseline as zero";
    }

    MockCtrlGuard ctrl(cluster);
    ctrl.Set(exportNodeId, "obmm_fail", "export_useraddr");

    const std::string name = "it_p0_addr_export_fail";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    EXPECT_EQ(result.ret, UBSE_MMI_OBMM_OP_FAILED) << "addr create should fail when obmm export fails";

    auto debt = QueryAddrDebt(cluster, exportNodeId, borrowerNodeId);
    EXPECT_FALSE(DebtContains(debt, name)) << "failed create must not leave ledger entry";

    ObmmStats after{};
    ASSERT_TRUE(ReadObmmStats(cluster, exportNodeId, after)) << "obmm stats should exist after export attempt";
    EXPECT_GT(after.exportFail, before.exportFail) << "obmm export failure should be recorded";
    EXPECT_EQ(after.exportAlive, before.exportAlive) << "export records must not remain after failure";

    IT_LOG_INFO << "P0-AddrCreate-ExportFail-01 passed, ret=" << result.ret << ", exportFail=" << after.exportFail
                << ", exportAlive=" << after.exportAlive;
}

// P0-AddrCreate-ImportFail-01: obmm 导入失败，导出侧应回滚且两侧无残留
void RunP0AddrCreateImportFail01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    ObmmStats exportBefore{};
    ObmmStats importBefore{};
    if (!ReadObmmStats(cluster, exportNodeId, exportBefore)) {
        IT_LOG_WARN << "obmm stats missing on export node, treat baseline as zero";
    }
    if (!ReadObmmStats(cluster, borrowerNodeId, importBefore)) {
        IT_LOG_WARN << "obmm stats missing on import node, treat baseline as zero";
    }

    MockCtrlGuard ctrl(cluster);
    ctrl.Set(borrowerNodeId, "obmm_fail", "import"); // 导入在借入节点执行

    const std::string name = "it_p0_addr_import_fail";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    auto result = SendAddrCmd(cluster, exportNodeId, createReq);
    EXPECT_EQ(result.ret, UBSE_MMI_OBMM_OP_FAILED) << "addr create should fail when obmm import fails";

    auto debt = QueryAddrDebt(cluster, exportNodeId, borrowerNodeId);
    EXPECT_FALSE(DebtContains(debt, name)) << "failed create must not leave ledger entry";

    ObmmStats exportAfter{};
    ObmmStats importAfter{};
    ASSERT_TRUE(ReadObmmStats(cluster, exportNodeId, exportAfter));
    ASSERT_TRUE(ReadObmmStats(cluster, borrowerNodeId, importAfter));
    EXPECT_GT(importAfter.importFail, importBefore.importFail) << "obmm import failure should be recorded";
    EXPECT_EQ(importAfter.importAlive, importBefore.importAlive) << "import records must not remain after failure";
    EXPECT_EQ(exportAfter.exportAlive, exportBefore.exportAlive) << "export records must be rolled back";

    IT_LOG_INFO << "P0-AddrCreate-ImportFail-01 passed, ret=" << result.ret << ", importFail=" << importAfter.importFail
                << ", exportAlive=" << exportAfter.exportAlive << ", importAlive=" << importAfter.importAlive;
}

// P0-AddrDel-UnimportFail-01: obmm unimport 失败，账本保留，解除注入后重试删除应成功
void RunP0AddrDelUnimportFail01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    // 基线取创建之前，删除成功后两侧 obmm 记录应回到基线
    ObmmStats exportBefore{};
    ObmmStats importBefore{};
    if (!ReadObmmStats(cluster, exportNodeId, exportBefore)) {
        IT_LOG_WARN << "obmm stats missing on export node, treat baseline as zero";
    }
    if (!ReadObmmStats(cluster, borrowerNodeId, importBefore)) {
        IT_LOG_WARN << "obmm stats missing on import node, treat baseline as zero";
    }

    const std::string name = "it_p0_addr_unimport_fail";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    auto createResult = SendAddrCmd(cluster, exportNodeId, createReq);
    ASSERT_UBSE_OK(createResult.ret) << "addr create should succeed";

    MockCtrlGuard ctrl(cluster);
    ctrl.Set(borrowerNodeId, "obmm_fail", "unimport");

    ubse::it::infra::AddrCmdRequest delReq;
    delReq.op = "delete";
    delReq.name = name;
    delReq.borrowNodeId = borrowerNodeId;
    auto delResult = SendAddrCmd(cluster, exportNodeId, delReq);
    EXPECT_EQ(delResult.ret, UBSE_MMI_OBMM_OP_FAILED) << "delete should fail when obmm unimport fails";

    auto debt = QueryAddrDebt(cluster, exportNodeId, borrowerNodeId);
    EXPECT_TRUE(DebtContains(debt, name)) << "ledger entry should survive a failed delete";

    // 解除注入后重试删除应成功，且两侧 obmm 记录无残留
    ctrl.Clear(borrowerNodeId, "obmm_fail");
    auto retryResult = SendAddrCmd(cluster, exportNodeId, delReq);
    EXPECT_UBSE_OK(retryResult.ret) << "delete should succeed after injection is cleared";

    debt = QueryAddrDebt(cluster, exportNodeId, borrowerNodeId);
    EXPECT_FALSE(DebtContains(debt, name)) << "ledger entry should be removed after successful delete";

    ObmmStats exportAfter{};
    ObmmStats importAfter{};
    ASSERT_TRUE(ReadObmmStats(cluster, exportNodeId, exportAfter));
    ASSERT_TRUE(ReadObmmStats(cluster, borrowerNodeId, importAfter));
    EXPECT_EQ(exportAfter.exportAlive, exportBefore.exportAlive) << "export records must be released";
    EXPECT_EQ(importAfter.importAlive, importBefore.importAlive) << "import records must be released";

    IT_LOG_INFO << "P0-AddrDel-UnimportFail-01 passed, delRet=" << delResult.ret << ", retryRet=" << retryResult.ret;
}

// P0-AddrDel-UnexportFail-01: obmm unexport 失败
void RunP0AddrDelUnexportFail01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    // 基线取创建之前：失败删除后导出记录应多 1，重试成功后回到基线
    ObmmStats exportBefore{};
    if (!ReadObmmStats(cluster, exportNodeId, exportBefore)) {
        IT_LOG_WARN << "obmm stats missing on export node, treat baseline as zero";
    }

    const std::string name = "it_p0_addr_unexport_fail";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    auto createResult = SendAddrCmd(cluster, exportNodeId, createReq);
    ASSERT_UBSE_OK(createResult.ret) << "addr create should succeed";

    MockCtrlGuard ctrl(cluster);
    ctrl.Set(exportNodeId, "obmm_fail", "unexport");

    ubse::it::infra::AddrCmdRequest delReq;
    delReq.op = "delete";
    delReq.name = name;
    delReq.borrowNodeId = borrowerNodeId;
    auto delResult = SendAddrCmd(cluster, exportNodeId, delReq);
    // 实测两条路径行为不一致：
    // 本地路径（单机柜/非级联）统一映射为 UNIMPORT_SUCCESS；
    // 跨柜级联路径直接透传导出节点错误码（GlobalMasterHandleExportDestroy 用 exportObj.errorCode）
    const bool multiPod = cluster.IsMultiPodClos();
    const uint32_t expectedDelRet = multiPod ? UBSE_MMI_OBMM_OP_FAILED : UBSE_ERR_UNIMPORT_SUCCESS;
    EXPECT_EQ(delResult.ret, expectedDelRet) << "delete should fail when obmm unexport fails";

    ObmmStats exportAfterFail{};
    ASSERT_TRUE(ReadObmmStats(cluster, exportNodeId, exportAfterFail));
    EXPECT_GT(exportAfterFail.unexportFail, exportBefore.unexportFail) << "obmm unexport failure should be recorded";
    EXPECT_EQ(exportAfterFail.exportAlive, exportBefore.exportAlive + 1)
        << "export record must survive a failed unexport";

    auto debt = QueryAddrDebt(cluster, exportNodeId, borrowerNodeId);
    if (multiPod) {
        // 跨柜级联：unimport 成功时已删除 import 摘要，unexport 失败仅把 export 摘要回滚为 EXPORT_SUCCESS，
        // 按借入节点查账本已看不到该条目
        EXPECT_FALSE(DebtContains(debt, name)) << "cascade path drops import summary before unexport";
    } else {
        EXPECT_TRUE(DebtContains(debt, name)) << "ledger entry should survive a failed unexport";
    }

    // 解除注入后重试删除应成功，账本清空且导出记录回到基线
    ctrl.Clear(exportNodeId, "obmm_fail");
    auto retryResult = SendAddrCmd(cluster, exportNodeId, delReq);
    EXPECT_UBSE_OK(retryResult.ret) << "delete should succeed after injection is cleared";

    debt = QueryAddrDebt(cluster, exportNodeId, borrowerNodeId);
    EXPECT_FALSE(DebtContains(debt, name)) << "ledger entry should be removed after successful delete";

    ObmmStats exportAfterRetry{};
    ASSERT_TRUE(ReadObmmStats(cluster, exportNodeId, exportAfterRetry));
    EXPECT_EQ(exportAfterRetry.exportAlive, exportBefore.exportAlive) << "export records must be released";

    IT_LOG_INFO << "P0-AddrDel-UnexportFail-01 passed, delRet=" << delResult.ret << ", retryRet=" << retryResult.ret;
}

// P0-AddrDel-NameMismatch-01: obmm 元数据名字不匹配，unimport/unexport 应被跳过
void RunP0AddrDelNameMismatch01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const std::string name = "it_p0_addr_name_mismatch";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    auto createResult = SendAddrCmd(cluster, exportNodeId, createReq);
    ASSERT_UBSE_OK(createResult.ret) << "addr create should succeed";

    ObmmStats exportBefore{};
    ObmmStats importBefore{};
    ASSERT_TRUE(ReadObmmStats(cluster, exportNodeId, exportBefore));
    ASSERT_TRUE(ReadObmmStats(cluster, borrowerNodeId, importBefore));

    // 两侧 obmm 元数据名字均与资源名不一致
    MockCtrlGuard ctrl(cluster);
    ctrl.Set(exportNodeId, "addr_meta_name", "it_addr_meta_mismatch");
    ctrl.Set(borrowerNodeId, "addr_meta_name", "it_addr_meta_mismatch");

    ubse::it::infra::AddrCmdRequest delReq;
    delReq.op = "delete";
    delReq.name = name;
    delReq.borrowNodeId = borrowerNodeId;
    auto delResult = SendAddrCmd(cluster, exportNodeId, delReq);
    // 实测：两侧 memid 全部被跳过时删除仍返回成功
    EXPECT_UBSE_OK(delResult.ret) << "delete reports success even if all memids are skipped";

    ObmmStats exportAfter{};
    ObmmStats importAfter{};
    ASSERT_TRUE(ReadObmmStats(cluster, exportNodeId, exportAfter));
    ASSERT_TRUE(ReadObmmStats(cluster, borrowerNodeId, importAfter));
    // 名字不匹配的 memid 不应被释放
    EXPECT_EQ(exportAfter.unexportOk, exportBefore.unexportOk) << "unexport must be skipped on name mismatch";
    EXPECT_EQ(importAfter.unimportOk, importBefore.unimportOk) << "unimport must be skipped on name mismatch";
    EXPECT_EQ(exportAfter.exportAlive, exportBefore.exportAlive) << "export records must not be released";
    EXPECT_EQ(importAfter.importAlive, importBefore.importAlive) << "import records must not be released";

    auto debt = QueryAddrDebt(cluster, exportNodeId, borrowerNodeId);
    // 实测：账本条目已删除，obmm 侧记录未被释放
    EXPECT_FALSE(DebtContains(debt, name)) << "ledger entry is removed while obmm records remain";
    IT_LOG_INFO << "P0-AddrDel-NameMismatch-01 ret=" << delResult.ret << ", ledgerCount=" << debt.items.size()
                << ", contains=" << DebtContains(debt, name);

    // 显式回收本次用例故意留下的 obmm 残留记录：IT 无对账流程，节点进程在场景内复用，
    // 不清理会污染后续用例的计数与记录状态
    ResetObmmRecords(cluster, exportNodeId);
    ResetObmmRecords(cluster, borrowerNodeId);
    ObmmStats exportReset{};
    ObmmStats importReset{};
    ASSERT_TRUE(ReadObmmStats(cluster, exportNodeId, exportReset));
    ASSERT_TRUE(ReadObmmStats(cluster, borrowerNodeId, importReset));
    EXPECT_EQ(exportReset.exportAlive, 0u) << "export records must be reclaimed after reset";
    EXPECT_EQ(importReset.importAlive, 0u) << "import records must be reclaimed after reset";
}

// P0-AddrDel-TypeMismatch-01: obmm 元数据借用类型不匹配，unimport/unexport 应被跳过
void RunP0AddrDelTypeMismatch01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const std::string name = "it_p0_addr_type_mismatch";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    auto createResult = SendAddrCmd(cluster, exportNodeId, createReq);
    ASSERT_UBSE_OK(createResult.ret) << "addr create should succeed";

    ObmmStats exportBefore{};
    ObmmStats importBefore{};
    ASSERT_TRUE(ReadObmmStats(cluster, exportNodeId, exportBefore));
    ASSERT_TRUE(ReadObmmStats(cluster, borrowerNodeId, importBefore));

    // 两侧 obmm 元数据借用类型均上报为 FD_BORROW(0)，与 ADDR_BORROW(3) 不一致
    MockCtrlGuard ctrl(cluster);
    ctrl.Set(exportNodeId, "addr_meta_type", "0");
    ctrl.Set(borrowerNodeId, "addr_meta_type", "0");

    ubse::it::infra::AddrCmdRequest delReq;
    delReq.op = "delete";
    delReq.name = name;
    delReq.borrowNodeId = borrowerNodeId;
    auto delResult = SendAddrCmd(cluster, exportNodeId, delReq);
    // 实测：两侧 memid 全部被跳过时删除仍返回成功
    EXPECT_UBSE_OK(delResult.ret) << "delete reports success even if all memids are skipped";

    ObmmStats exportAfter{};
    ObmmStats importAfter{};
    ASSERT_TRUE(ReadObmmStats(cluster, exportNodeId, exportAfter));
    ASSERT_TRUE(ReadObmmStats(cluster, borrowerNodeId, importAfter));
    // 类型不匹配的 memid 不应被释放
    EXPECT_EQ(exportAfter.unexportOk, exportBefore.unexportOk) << "unexport must be skipped on type mismatch";
    EXPECT_EQ(importAfter.unimportOk, importBefore.unimportOk) << "unimport must be skipped on type mismatch";
    EXPECT_EQ(exportAfter.exportAlive, exportBefore.exportAlive) << "export records must not be released";
    EXPECT_EQ(importAfter.importAlive, importBefore.importAlive) << "import records must not be released";

    auto debt = QueryAddrDebt(cluster, exportNodeId, borrowerNodeId);
    // 实测：账本条目已删除，obmm 侧记录未被释放
    EXPECT_FALSE(DebtContains(debt, name)) << "ledger entry is removed while obmm records remain";
    IT_LOG_INFO << "P0-AddrDel-TypeMismatch-01 ret=" << delResult.ret << ", ledgerCount=" << debt.items.size()
                << ", contains=" << DebtContains(debt, name);

    // 显式回收本次用例故意留下的 obmm 残留记录：IT 无对账流程，节点进程在场景内复用，
    // 不清理会污染后续用例的计数与记录状态
    ResetObmmRecords(cluster, exportNodeId);
    ResetObmmRecords(cluster, borrowerNodeId);
    ObmmStats exportReset{};
    ObmmStats importReset{};
    ASSERT_TRUE(ReadObmmStats(cluster, exportNodeId, exportReset));
    ASSERT_TRUE(ReadObmmStats(cluster, borrowerNodeId, importReset));
    EXPECT_EQ(exportReset.exportAlive, 0u) << "export records must be reclaimed after reset";
    EXPECT_EQ(importReset.importAlive, 0u) << "import records must be reclaimed after reset";
}

// P0-AddrDebt-AfterDel-01: 删除后账本条目应消失
void RunP0AddrDebtAfterDel01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa va;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, va)) << "mmap lender va failed";

    const std::string name = "it_p0_addr_debt_after_del";
    auto createReq = MakeAddrCreateReq(name, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(va.addr), va.size);
    auto createResult = SendAddrCmd(cluster, exportNodeId, createReq);
    ASSERT_UBSE_OK(createResult.ret) << "addr create should succeed";

    auto debtBefore = QueryAddrDebt(cluster, exportNodeId, borrowerNodeId);
    ASSERT_TRUE(DebtContains(debtBefore, name)) << "ledger should contain the created borrow";

    ubse::it::infra::AddrCmdRequest delReq;
    delReq.op = "delete";
    delReq.name = name;
    delReq.borrowNodeId = borrowerNodeId;
    auto delResult = SendAddrCmd(cluster, exportNodeId, delReq);
    ASSERT_UBSE_OK(delResult.ret) << "addr delete should succeed";

    auto debtAfter = QueryAddrDebt(cluster, exportNodeId, borrowerNodeId);
    EXPECT_FALSE(DebtContains(debtAfter, name)) << "ledger entry should be gone after delete";
    EXPECT_EQ(debtAfter.items.size() + 1, debtBefore.items.size()) << "ledger count should decrease by one";

    IT_LOG_INFO << "P0-AddrDebt-AfterDel-01 passed, before=" << debtBefore.items.size()
                << ", after=" << debtAfter.items.size();
}

// P0-AddrDebt-Multi-01: 两条借用共存，删除其一后另一条仍在
void RunP0AddrDebtMulti01(ubse::it::infra::ItCluster& cluster)
{
    const std::string borrowerNodeId = "1";
    const std::string exportNodeId = AddrExportNodeId(cluster);

    AddrLenderVa vaFirst;
    AddrLenderVa vaSecond;
    ASSERT_TRUE(AllocLenderVa(addrSegSize, vaFirst)) << "mmap lender va failed";
    ASSERT_TRUE(AllocLenderVa(addrSegSize, vaSecond)) << "mmap lender va failed";

    const std::string firstName = "it_p0_addr_debt_multi_1";
    const std::string secondName = "it_p0_addr_debt_multi_2";
    auto firstReq = MakeAddrCreateReq(firstName, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                      static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(vaFirst.addr),
                                      vaFirst.size);
    auto secondReq = MakeAddrCreateReq(secondName, borrowerNodeId, NodeIdOf(cluster, exportNodeId),
                                       static_cast<uint64_t>(getpid()), reinterpret_cast<uint64_t>(vaSecond.addr),
                                       vaSecond.size);
    auto firstResult = SendAddrCmd(cluster, exportNodeId, firstReq);
    ASSERT_UBSE_OK(firstResult.ret) << "first addr create should succeed";
    auto secondResult = SendAddrCmd(cluster, exportNodeId, secondReq);
    ASSERT_UBSE_OK(secondResult.ret) << "second addr create should succeed";

    auto debtBoth = QueryAddrDebt(cluster, exportNodeId, borrowerNodeId);
    ASSERT_TRUE(DebtContains(debtBoth, firstName)) << "ledger should contain first borrow";
    ASSERT_TRUE(DebtContains(debtBoth, secondName)) << "ledger should contain second borrow";

    auto& cliInvoker = cluster.GetCliInvoker(borrowerNodeId);
    std::vector<ubse::it::infra::ItMemBorrowDetail> details;
    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(details, "addr"));
    std::set<std::string> names;
    for (const auto& detail : details) {
        EXPECT_EQ(detail.type, "addr");
        names.insert(detail.name);
    }
    EXPECT_EQ(names, (std::set<std::string>{firstName, secondName}));

    EXPECT_IT_OK(cliInvoker.DisplayMemoryBorrowDetail(details, "addr", firstName, true));
    EXPECT_FALSE(details.empty());
    for (const auto& detail : details) {
        EXPECT_EQ(detail.type, "addr");
        EXPECT_EQ(detail.name, firstName);
    }

    ubse::it::infra::AddrCmdRequest delReq;
    delReq.op = "delete";
    delReq.name = firstName;
    delReq.borrowNodeId = borrowerNodeId;
    auto delResult = SendAddrCmd(cluster, exportNodeId, delReq);
    ASSERT_UBSE_OK(delResult.ret) << "first addr delete should succeed";

    auto debtAfterFirst = QueryAddrDebt(cluster, exportNodeId, borrowerNodeId);
    EXPECT_FALSE(DebtContains(debtAfterFirst, firstName)) << "deleted borrow should be gone";
    EXPECT_TRUE(DebtContains(debtAfterFirst, secondName)) << "remaining borrow should stay";
    EXPECT_EQ(debtAfterFirst.items.size() + 1, debtBoth.items.size()) << "ledger count should decrease by one";

    delReq.name = secondName;
    auto secondDelResult = SendAddrCmd(cluster, exportNodeId, delReq);
    EXPECT_UBSE_OK(secondDelResult.ret) << "second addr delete should succeed";

    auto debtAfterSecond = QueryAddrDebt(cluster, exportNodeId, borrowerNodeId);
    EXPECT_FALSE(DebtContains(debtAfterSecond, secondName)) << "deleted borrow should be gone";

    IT_LOG_INFO << "P0-AddrDebt-Multi-01 passed, both=" << debtBoth.items.size()
                << ", afterFirst=" << debtAfterFirst.items.size() << ", afterSecond=" << debtAfterSecond.items.size();
}

} // namespace ubse::it::tests::mem_borrow
