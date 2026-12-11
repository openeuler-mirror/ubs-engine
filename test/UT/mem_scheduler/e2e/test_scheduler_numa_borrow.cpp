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

#include "test_scheduler_fixture.h"

#include "ubse_mem_scheduler_ext_util.h"
#include "ubse_sched_ext_registry.h"

namespace ubse::mem::scheduler::ut {
namespace {

using namespace ubse::common::def;
using ubse::sched_ext::SchedExtRegistry;

UbseMemNumaBorrowImportObj MakeNumaObj(const std::string& name, uint64_t size, int srcSocket = 36,
                                       uint32_t highWatermark = 100)
{
    adapter_plugins::mmi::UbseMemNumaBorrowImportObj obj{};
    obj.req.name = name;
    obj.req.requestNodeId = "1";
    obj.req.importNodeId = "1";
    obj.req.size = size;
    obj.req.srcSocket = srcSocket;
    obj.req.highWatermark = highWatermark;
    obj.status.state = adapter_plugins::mmi::UBSE_MEM_SCHEDULING;
    return obj;
}

void SetupTwoNodeEnv(std::unordered_map<std::string, UbseNodeInfo>& nodeMap)
{
    nodeMap = CreateNodeMap(2);
    AddFullMeshPeers(nodeMap);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);
    SetupMockNodeMap(nodeMap);
}

void SetupTwoNodeNuma1DFullmesh(std::unordered_map<std::string, UbseNodeInfo>& nodeMap, bool socket36Up,
                                bool socket276Up)
{
    nodeMap = CreateNodeMap(2);
    if (socket36Up) {
        AddPeerRelation(nodeMap["2"], "1", 0, 0);
        AddPeerRelation(nodeMap["1"], "2", 0, 0);
    }
    if (socket276Up) {
        AddPeerRelation(nodeMap["2"], "1", 1, 1);
        AddPeerRelation(nodeMap["1"], "2", 1, 1);
    }
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);
    SetupMockNodeMap(nodeMap);
}

} // namespace

/**
 * @brief 用例 1: NumaBorrowWithHighWatermark
 *
 * MemoryObjChangeHandler SCHEDULING 调度决策。
 * srcSocket=36, highWatermark=80, NumaPlaneFilter + LinkPortDownFilter 均通过。
 * highWatermark=80（保留 20% 水位线），2GB free × 80% = 1.6GB > 128MB，调度成功。
 *
 * 前置状态: 两节点已注册, 全互联链路, 节点2空闲内存充足
 *
 * 测试输入: UbseMemNumaBorrowImportObj{srcSocket:36, highWatermark:80, state:SCHEDULING}
 *
 * 操作步骤:
 *   1. 注册两节点, full-mesh peer, Mock GetAllNodes
 *   2. 构造 NUMA import obj(srcSocket=36, highWatermark=80, state:SCHEDULING)
 *   3. 调用 MemoryObjChangeHandler(obj)
 *      - ScheduleBorrow → Filter 链通过 → Score 决策 → FillAlgoResult
 *      - UpdateSchedulerAccount → UpdateByBothNotExist → AddNumaLend + AddNumaBorrow
 *
 * 预期输出:
 *   1. 返回值 == UBSE_OK
 *   2. algoResult.exportNumaInfos[0].nodeId == "2"（仅从节点2借出）
 *   3. algoResult.exportNumaInfos[0].socketId == 36（出借 socket 为 srcSocket 匹配的 36）
 *   4. algoResult.importNumaInfos 非空
 *   5. 节点2对应出借 NUMA 的 GetMemLentSize() == 128MB
 *   6. 节点1对应 NUMA 的 GetMemBorrowSize() == 128MB
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrowWithHighWatermark)
{
    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    SetupTwoNodeEnv(nodeMap);
    auto& impl = SchedulerImpl::GetInstance();

    auto obj = MakeNumaObj("numa-borrow-1", BYTE_128MB, 36, 80);
    ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    ASSERT_FALSE(obj.algoResult.importNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "2");
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].socketId, 36);
    EXPECT_EQ(obj.algoResult.importNumaInfos[0].nodeId, "1");

    auto exportSize = obj.algoResult.exportNumaInfos[0].size;
    auto exportNumaId = static_cast<NumaId>(obj.algoResult.exportNumaInfos[0].numaId);
    auto exportNuma = impl.nodeInfo_->GetNumaInfo("2", exportNumaId);
    ASSERT_NE(exportNuma, nullptr);
    EXPECT_EQ(exportNuma->GetMemLentSize(), exportSize);

    auto importSize = obj.algoResult.importNumaInfos[0].size;
    auto importSocket =
        impl.nodeInfo_->GetSocketInfo("1", static_cast<SocketId>(obj.algoResult.importNumaInfos[0].socketId));
    ASSERT_NE(importSocket, nullptr);
    auto* importNuma = importSocket->GetAllNumaInfos().begin()->second.get();
    EXPECT_EQ(importNuma->GetMemBorrowSize(), importSize);
}

/**
 * @brief 用例 2: NumaBorrowMaxTimes
 *
 * NUMA 借用次数超限：requestSize=1024MB, blockSize=128, srcSocket=36。
 * 每次消耗 8 blocks，单个 socket 最多 1024/8=128 次。
 * 129 次时 LendTimesFilter 拒绝。
 *
 * 前置状态: 两节点已注册（1, 2），blockSize=128。全互联链路，两节点同组。
 *           节点2 socket36 下各 NUMA freeSize 设置 128GB。
 *
 * 测试输入:
 *   numaImportObj[i]: {req: {name:"numa-max-i", requestNodeId:"1", importNodeId:"1", size:1024MB, srcSocket:36, highWatermark:100}, status: SCHEDULING}
 *   // i = 1..129
 *
 * 操作步骤:
 *   1. 注册两节点，full-mesh peer，Mock GetAllNodes
 *   2. 将节点2各 NUMA 的 freeSize 设为 128GB（KB 单位）
 *   3. 循环 128 次：构造不同 name 的 NUMA import obj，调用 MemoryObjChangeHandler
 *   4. 第 129 次借用
 *
 * 预期输出:
 *   1. 前 128 次借用返回 == UBSE_OK
 *   2. 第 129 次借用返回 != UBSE_OK（LendTimesFilter 过滤）
 *   3. 第 128 次后 socket36 的 GetLentCount() == 1024
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrowMaxTimes)
{
    auto nodeMap = CreateNodeMap(2);
    AddFullMeshPeers(nodeMap);

    constexpr uint64_t HUGE_KB = 128ULL * 1024 * 1024;
    for (auto& [loc, numa] : nodeMap["2"].numaInfos) {
        (void)loc;
        numa.size = HUGE_KB;
        numa.freeSize = HUGE_KB;
    }

    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);
    SetupMockNodeMap(nodeMap);

    auto& impl = SchedulerImpl::GetInstance();
    auto socket = impl.nodeInfo_->GetSocketInfo("2", 36);
    ASSERT_NE(socket, nullptr);

    for (int i = 1; i <= 128; i++) {
        auto obj = MakeNumaObj("numa-max-" + std::to_string(i), BYTE_1GB);
        ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_OK) << "Failed at iteration " << i;
    }
    EXPECT_EQ(socket->GetLentCount(), 1024u);

    auto obj129 = MakeNumaObj("numa-max-129", BYTE_1GB);
    ASSERT_NE(impl.MemoryObjChangeHandler(obj129), UBSE_OK);
}

// ==================== NUMA HugePage Variants ====================

/**
 * @brief 用例 3: NumaBorrowFullLifecycle
 *
 * NUMA 借用完整生命周期：SCHEDULING → AddNumaBorrow + AddNumaLend,
 * IMPORT_DESTROYED → SubNumaBorrow (memBorrow 归零),
 * EXPORT_DESTROYED → SubNumaLend (memLent 归零).
 *
 * 前置状态: 两节点已注册，全互联链路
 *
 * 测试输入:
 *   步骤1: UbseMemNumaBorrowImportObj{state: SCHEDULING}
 *   步骤2: 同一 obj{state: IMPORT_DESTROYED}
 *   步骤3: 同一 obj{state: EXPORT_DESTROYED}
 *
 * 操作步骤:
 *   1. 调用 MemoryObjChangeHandler(obj) with SCHEDULING → AddNumaBorrow + AddNumaLend
 *   2. 验证 import 节点 NUMA memBorrow == importSize, export 节点 memLent == exportSize
 *   3. obj.status.state = IMPORT_DESTROYED → MemoryObjChangeHandler → SubNumaBorrow
 *   4. 验证 import 节点 NUMA memBorrow == 0
 *   5. obj.status.state = EXPORT_DESTROYED → MemoryObjChangeHandler → SubNumaLend
 *   6. 验证 export 节点 NUMA memLent == 0
 *
 * 预期输出:
 *   1. 步骤1/3/5 返回值 == UBSE_OK
 *   2. 步骤4: memBorrow == 0
 *   3. 步骤6: memLent == 0
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrowFullLifecycle)
{
    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    SetupTwoNodeEnv(nodeMap);
    auto& impl = SchedulerImpl::GetInstance();

    auto obj = MakeNumaObj("numa-full-lifecycle", BYTE_128MB);
    ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_OK);

    auto importSize = obj.algoResult.importNumaInfos[0].size;
    auto importSocket =
        impl.nodeInfo_->GetSocketInfo("1", static_cast<SocketId>(obj.algoResult.importNumaInfos[0].socketId));
    ASSERT_NE(importSocket, nullptr);
    auto* importNuma = importSocket->GetAllNumaInfos().begin()->second.get();
    EXPECT_EQ(importNuma->GetMemBorrowSize(), importSize);

    auto exportSize = obj.algoResult.exportNumaInfos[0].size;
    auto exportNumaId = static_cast<NumaId>(obj.algoResult.exportNumaInfos[0].numaId);
    auto exportNuma = impl.nodeInfo_->GetNumaInfo("2", exportNumaId);
    ASSERT_NE(exportNuma, nullptr);
    EXPECT_EQ(exportNuma->GetMemLentSize(), exportSize);

    obj.status.state = adapter_plugins::mmi::UBSE_MEM_IMPORT_DESTROYED;
    ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_OK);
    EXPECT_EQ(importNuma->GetMemBorrowSize(), 0u);
    EXPECT_GT(exportNuma->GetMemLentSize(), 0u);

    obj.status.state = adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYED;
    ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_OK);
    EXPECT_EQ(exportNuma->GetMemLentSize(), 0u);
}

/**
 * @brief 用例 4: NumaBorrowInHugetlbPmd
 *
 * NUMA + HUGETLB_PMD, 验证 2M 大页计算路径。
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrowInHugetlbPmd)
{
    auto nodeMap = CreateNodeMap(2, UbseAllocator::HUGETLB_PMD, 64);
    SetHugeNumaMemPoolZero(nodeMap);
    for (auto& [_, node] : nodeMap) {
        for (auto& [loc, numa] : node.numaInfos) {
            (void)loc;
            numa.nr_hugepages_2M = NUM_32;
            numa.free_hugepages_2M = NUM_32;
        }
    }
    AddFullMeshPeers(nodeMap);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);
    SetupMockNodeMap(nodeMap);

    auto obj = MakeNumaObj("numa-hugepmd", BYTE_128MB);
    ASSERT_EQ(SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "2");

    auto& impl = SchedulerImpl::GetInstance();
    auto exportNumaId = static_cast<NumaId>(obj.algoResult.exportNumaInfos[0].numaId);
    auto exportNuma = impl.nodeInfo_->GetNumaInfo("2", exportNumaId);
    ASSERT_NE(exportNuma, nullptr);
    EXPECT_GT(exportNuma->GetMemTotalSize(), 0u);
}

/**
 * @brief 用例 5: NumaBorrowInHugetlbPud
 *
 * NUMA + HUGETLB_PUD, 验证 1G 大页计算路径。
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrowInHugetlbPud)
{
    auto nodeMap = CreateNodeMap(2, UbseAllocator::HUGETLB_PUD, 1024);
    SetHugeNumaMemPoolZero(nodeMap);
    for (auto& [_, node] : nodeMap) {
        for (auto& [loc, numa] : node.numaInfos) {
            (void)loc;
            numa.nr_hugepages_1G = NUM_32;
            numa.free_hugepages_1G = NUM_16;
        }
    }
    AddFullMeshPeers(nodeMap);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);
    SetupMockNodeMap(nodeMap);

    auto obj = MakeNumaObj("numa-hugepud", BYTE_128MB);
    ASSERT_EQ(SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "2");

    auto& impl = SchedulerImpl::GetInstance();
    auto exportNumaId = static_cast<NumaId>(obj.algoResult.exportNumaInfos[0].numaId);
    auto exportNuma = impl.nodeInfo_->GetNumaInfo("2", exportNumaId);
    ASSERT_NE(exportNuma, nullptr);
    EXPECT_GT(exportNuma->GetMemTotalSize(), 0u);
}

/**
 * @brief 用例 6: NumaBorrowInHugetlbPmd64K
 *
 * NUMA + HUGETLB_PMD + 64K 页, 验证 512M 大页计算路径。
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrowInHugetlbPmd64K)
{
    SetPageSize("65536");

    auto nodeMap = CreateNodeMap(2, UbseAllocator::HUGETLB_PMD, 64);
    SetHugeNumaMemPoolZero(nodeMap);
    for (auto& [_, node] : nodeMap) {
        for (auto& [loc, numa] : node.numaInfos) {
            (void)loc;
            numa.nr_hugepages_512M = 32;
            numa.free_hugepages_512M = 16;
        }
    }
    AddFullMeshPeers(nodeMap);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);
    SetupMockNodeMap(nodeMap);

    auto obj = MakeNumaObj("numa-hugepmd-64k", BYTE_128MB);
    ASSERT_EQ(SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "2");

    auto& impl = SchedulerImpl::GetInstance();
    auto exportNumaId = static_cast<NumaId>(obj.algoResult.exportNumaInfos[0].numaId);
    auto exportNuma = impl.nodeInfo_->GetNumaInfo("2", exportNumaId);
    ASSERT_NE(exportNuma, nullptr);
    EXPECT_GT(exportNuma->GetMemTotalSize(), 0u);
}

/**
 * @brief 用例: BuddyBasePoolExcludesHugePagePools
 *
 * BUDDY_HIGHMEM 基页池基数 = MemTotal − 大页池占用。
 * NUMA0: MemTotal=4GB, MemFree=1GB, 2M 池 512 页(1GB) + 1G 池 1 页(1GB)。
 * 修复后 memTotal=2GB、memUsed=1GB；修复前 memTotal=4GB 且大页内存被重复计入已用。
 */
TEST_F(TestSchedulerEndToEnd, BuddyBasePoolExcludesHugePagePools)
{
    auto nodeMap = CreateNodeMap(2);
    for (auto& [_, node] : nodeMap) {
        for (auto& [loc, numa] : node.numaInfos) {
            (void)loc;
            if (numa.socketId != 36) {
                continue;
            }
            numa.nr_hugepages_2M = 512;
            numa.free_hugepages_2M = 512;
            numa.nr_hugepages_1G = 1;
            numa.free_hugepages_1G = 1;
            numa.hugepage_pool_bytes = 2ULL * BYTE_1GB;
            numa.freeSize = KB_1GB;
        }
    }
    SetHugeNumaMemPoolZero(nodeMap);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);

    auto& impl = SchedulerImpl::GetInstance();
    ASSERT_EQ(impl.nodeInfo_->UpdateAllNumaMemInfo(nodeMap), UBSE_OK);

    auto numa = impl.nodeInfo_->GetNumaInfo("2", 0);
    ASSERT_NE(numa, nullptr);
    EXPECT_EQ(numa->GetMemTotalSize(), 2 * BYTE_1GB);
    EXPECT_EQ(numa->GetMemFreeSize(), BYTE_1GB);
    EXPECT_EQ(numa->GetMemUsedSize(), BYTE_1GB);
    EXPECT_EQ(numa->GetAvailableLendSize(80), 2 * BYTE_1GB * 80 / 100 - BYTE_1GB);
}

/**
 * @brief 用例: BuddyBasePoolExcludesHugePages64K
 *
 * 64K 基础页 + BUDDY_HIGHMEM 基页池基数 = MemTotal − 512M 大页池。
 * NUMA0: MemTotal=4GB, MemFree=1GB, 512M 池 2 页(1GB)。
 * 修复后 memTotal=3GB、memUsed=2GB；修复前 memTotal=4GB。
 */
TEST_F(TestSchedulerEndToEnd, BuddyBasePoolExcludesHugePages64K)
{
    SetPageSize("65536");

    auto nodeMap = CreateNodeMap(2);
    for (auto& [_, node] : nodeMap) {
        for (auto& [loc, numa] : node.numaInfos) {
            (void)loc;
            if (numa.socketId != 36) {
                continue;
            }
            numa.nr_hugepages_512M = 2;
            numa.free_hugepages_512M = 2;
            numa.hugepage_pool_bytes = BYTE_1GB;
            numa.freeSize = KB_1GB;
        }
    }
    SetHugeNumaMemPoolZero(nodeMap);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);

    auto& impl = SchedulerImpl::GetInstance();
    ASSERT_EQ(impl.nodeInfo_->UpdateAllNumaMemInfo(nodeMap), UBSE_OK);

    auto numa = impl.nodeInfo_->GetNumaInfo("2", 0);
    ASSERT_NE(numa, nullptr);
    EXPECT_EQ(numa->GetMemTotalSize(), 3 * BYTE_1GB);
    EXPECT_EQ(numa->GetMemFreeSize(), BYTE_1GB);
    EXPECT_EQ(numa->GetMemUsedSize(), 2 * BYTE_1GB);
    EXPECT_EQ(numa->GetAvailableLendSize(80), 3 * BYTE_1GB * 80 / 100 - 2 * BYTE_1GB);
}

/**
 * @brief 用例: BuddyBasePoolClampsToZeroWhenPoolExceedsMemTotal
 *
 * 大页池字节数大于 MemTotal（如采集不同步）时，基页池钳位为 0 而不是无符号回绕。
 * NUMA0: MemTotal=4GB, MemFree=1GB, 大页池 5GB。
 * memTotal=0, memFree 被钳位到 memTotal, memUsed=0, 可借出量为 0。
 */
TEST_F(TestSchedulerEndToEnd, BuddyBasePoolClampsToZeroWhenPoolExceedsMemTotal)
{
    auto nodeMap = CreateNodeMap(2);
    for (auto& [_, node] : nodeMap) {
        for (auto& [loc, numa] : node.numaInfos) {
            (void)loc;
            if (numa.socketId != 36) {
                continue;
            }
            numa.hugepage_pool_bytes = 5ULL * BYTE_1GB;
            numa.freeSize = KB_1GB;
        }
    }
    SetHugeNumaMemPoolZero(nodeMap);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);

    auto& impl = SchedulerImpl::GetInstance();
    ASSERT_EQ(impl.nodeInfo_->UpdateAllNumaMemInfo(nodeMap), UBSE_OK);

    auto numa = impl.nodeInfo_->GetNumaInfo("2", 0);
    ASSERT_NE(numa, nullptr);
    EXPECT_EQ(numa->GetMemTotalSize(), 0u);
    EXPECT_EQ(numa->GetMemFreeSize(), 0u);
    EXPECT_EQ(numa->GetMemUsedSize(), 0u);
    EXPECT_EQ(numa->GetAvailableLendSize(80), 0u);
}

// ==================== NUMA + 1Dfullmesh (LinkPortDownFilter) ====================

/**
 * @brief 用例 7: NumaBorrow1DFullmesh_PeerSocketDown
 *
 * 1Dfullmesh 下 node2 socket276 可达，srcSocket=276，NumaPlaneFilter + LinkPortDownFilter 均通过，从 socket276 出借。
 *
 * 前置状态: 两节点已注册, 1Dfullmesh 链路, socket36 down, socket276 up
 *
 * 测试输入: UbseMemNumaBorrowImportObj{srcSocket:276, state:SCHEDULING}
 *
 * 操作步骤:
 *   1. SetupTwoNodeNuma1DFullmesh(socket36=false, socket276=true)
 *   2. 构造 NUMA import obj(srcSocket=276), 调用 MemoryObjChangeHandler
 *
 * 预期输出:
 *   1. 返回值 == UBSE_OK
 *   2. exportNumaInfos[0].socketId == 276
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrow1DFullmesh_PeerSocketDown)
{
    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    SetupTwoNodeNuma1DFullmesh(nodeMap, false, true);

    auto obj = MakeNumaObj("numa-1dfull-sock276up", BYTE_128MB, 276);
    ASSERT_EQ(SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "2");
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].socketId, 276);
}

/**
 * @brief 用例 8: NumaBorrow1DFullmesh_SrcSocketUnreachable
 *
 * srcSocket=36 但 socket36 不可达。NumaPlaneFilter 先限为 socket36 平面，LinkPortDownFilter 过滤不可达 socket，候选为空。
 *
 * 前置状态: 两节点已注册, 1Dfullmesh 链路, socket36 down, socket276 up
 *
 * 测试输入: UbseMemNumaBorrowImportObj{srcSocket:36, state:SCHEDULING}
 *
 * 操作步骤:
 *   1. SetupTwoNodeNuma1DFullmesh(socket36=false, socket276=true)
 *   2. 构造 NUMA import obj(srcSocket=36), 调用 MemoryObjChangeHandler
 *
 * 预期输出:
 *   1. 返回值 != UBSE_OK
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrow1DFullmesh_SrcSocketUnreachable)
{
    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    SetupTwoNodeNuma1DFullmesh(nodeMap, false, true);

    auto obj = MakeNumaObj("numa-1dfull-src-unreachable", BYTE_128MB, 36);
    ASSERT_NE(SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj), UBSE_OK);
}

/**
 * @brief 用例 9: NumaBorrow1DFullmesh_MultiNodePartition
 *
 * 3 节点，node1 可达 node2 不可达 node3。LinkPortDownFilter 过滤 node3。
 *
 * 前置状态: 3 节点已注册（1~3）, 节点间以 1Dfullmesh 方式互联, node2↔node3 可达
 *
 * 测试输入: UbseMemNumaBorrowImportObj{srcSocket:36, state:SCHEDULING}
 *
 * 操作步骤:
 *   1. CreateNodeMap(3), 添加 peer 关系使 node1↔node2 互联, node2↔node3 互联
 *   2. 注册全部 3 节点, Mock GetAllNodes
 *   3. 构造 NUMA import obj, 调用 MemoryObjChangeHandler
 *
 * 预期输出:
 *   1. 返回值 == UBSE_OK
 *   2. exportNumaInfos[0].nodeId == "2"
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrow1DFullmesh_MultiNodePartition)
{
    auto nodeMap = CreateNodeMap(3);
    AddPeerRelation(nodeMap["1"], "2", 0, 0);
    AddPeerRelation(nodeMap["1"], "2", 1, 1);
    AddPeerRelation(nodeMap["2"], "1", 0, 0);
    AddPeerRelation(nodeMap["2"], "1", 1, 1);
    AddPeerRelation(nodeMap["2"], "3", 0, 0);
    AddPeerRelation(nodeMap["2"], "3", 1, 1);
    AddPeerRelation(nodeMap["3"], "2", 0, 0);
    AddPeerRelation(nodeMap["3"], "2", 1, 1);

    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["3"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);
    SetupMockNodeMap(nodeMap);

    auto obj = MakeNumaObj("numa-1dfull-partition", BYTE_128MB, 36);
    ASSERT_EQ(SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "2");
}

// ==================== NUMA without srcSocket ====================

/**
 * @brief 用例 10: NumaBorrowWithoutSrcSocket
 *
 * srcSocket=-1 时 NumaPlaneFilter 不加入 filter 链，所有 socket 均候选。
 *
 * 前置状态: 两节点已注册, 全互联链路
 *
 * 测试输入: UbseMemNumaBorrowImportObj{srcSocket:-1, state:SCHEDULING}
 *
 * 操作步骤:
 *   1. SetupTwoNodeEnv(nodeMap)
 *   2. 构造 NUMA import obj(srcSocket=-1), 调用 MemoryObjChangeHandler
 *
 * 预期输出:
 *   1. 返回值 == UBSE_OK
 *   2. exportNumaInfos 非空
 *   3. importNumaInfos 非空
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrowWithoutSrcSocket)
{
    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    SetupTwoNodeEnv(nodeMap);

    auto obj = MakeNumaObj("numa-no-src", BYTE_128MB, -1);
    ASSERT_EQ(SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    ASSERT_FALSE(obj.algoResult.importNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "2");
    EXPECT_EQ(obj.algoResult.importNumaInfos[0].nodeId, "1");
}

// ==================== NUMA STATE_FAILED ====================

/**
 * @brief 用例 11: NumaBorrow_StateFailed
 *
 * SCHEDULING → STATE_FAILED，memLent + memBorrow 全部归还。
 *
 * 前置状态: 两节点已注册, 全互联链路
 *
 * 测试输入:
 *   步骤1: UbseMemNumaBorrowImportObj{state: SCHEDULING}
 *   步骤2: 同一 obj{state: STATE_FAILED}
 *
 * 操作步骤:
 *   1. 调用 MemoryObjChangeHandler(obj) with SCHEDULING → AddNumaBorrow + AddNumaLend
 *   2. 验证 memLent > 0, memBorrow > 0
 *   3. obj.status.state = STATE_FAILED → MemoryObjChangeHandler → 全部归还
 *   4. 验证 memLent == 0, memBorrow == 0
 *
 * 预期输出:
 *   1. 步骤1 返回 UBSE_OK
 *   2. 步骤3 返回 UBSE_OK
 *   3. memLent == 0 && memBorrow == 0
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrow_StateFailed)
{
    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    SetupTwoNodeEnv(nodeMap);
    auto& impl = SchedulerImpl::GetInstance();

    auto obj = MakeNumaObj("numa-failed", BYTE_128MB);
    ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_OK);

    auto exportNumaId = static_cast<NumaId>(obj.algoResult.exportNumaInfos[0].numaId);
    auto exportNuma = impl.nodeInfo_->GetNumaInfo("2", exportNumaId);
    ASSERT_NE(exportNuma, nullptr);
    EXPECT_GT(exportNuma->GetMemLentSize(), 0u);

    auto importSocket =
        impl.nodeInfo_->GetSocketInfo("1", static_cast<SocketId>(obj.algoResult.importNumaInfos[0].socketId));
    ASSERT_NE(importSocket, nullptr);
    auto* importNuma = importSocket->GetAllNumaInfos().begin()->second.get();
    EXPECT_GT(importNuma->GetMemBorrowSize(), 0u);

    obj.status.state = adapter_plugins::mmi::UBSE_MEM_STATE_FAILED;
    ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_OK);
    EXPECT_EQ(exportNuma->GetMemLentSize(), 0u);
    EXPECT_EQ(importNuma->GetMemBorrowSize(), 0u);
}

// ==================== NUMA + LinkInfoFilter ====================

/**
 * @brief 用例 12: NumaBorrowWithLinkInfo
 *
 * NUMA 借用指定 linkInfo.lenderNode="2" + lenderSocketId=36，LinkInfoFilter 过滤到 node2/socket36。
 *
 * 前置状态: 两节点已注册, 全互联链路
 *
 * 测试输入: UbseMemNumaBorrowImportObj{srcSocket:36, linkInfo:{lenderNode:"2", lenderSocketId:36}, state:SCHEDULING}
 *
 * 操作步骤:
 *   1. SetupTwoNodeEnv(nodeMap)
 *   2. 构造 NUMA import obj(linkInfo.lenderNode="2", lenderSocketId=36), 调用 MemoryObjChangeHandler
 *
 * 预期输出:
 *   1. 返回值 == UBSE_OK
 *   2. exportNumaInfos[0].socketId == 36
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrowWithLinkInfo)
{
    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    SetupTwoNodeEnv(nodeMap);
    auto& impl = SchedulerImpl::GetInstance();

    auto obj = MakeNumaObj("numa-linkinfo", BYTE_128MB, 36);
    obj.req.linkInfo.lenderNode = "2";
    obj.req.linkInfo.lenderSocketId = 36;
    ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "2");
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].socketId, 36);
}

/**
 * @brief 用例 13: NumaBorrowWithLinkInfo_WrongNode
 *
 * linkInfo.lenderNode="3" 不存在，LinkInfoFilter 过滤后无候选。
 *
 * 前置状态: 两节点已注册, 全互联链路
 *
 * 测试输入: UbseMemNumaBorrowImportObj{srcSocket:36, linkInfo:{lenderNode:"3", lenderSocketId:36}, state:SCHEDULING}
 *
 * 操作步骤:
 *   1. SetupTwoNodeEnv(nodeMap)
 *   2. 构造 NUMA import obj(linkInfo.lenderNode="3"), 调用 MemoryObjChangeHandler
 *
 * 预期输出:
 *   1. 返回值 != UBSE_OK
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrowWithLinkInfo_WrongNode)
{
    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    SetupTwoNodeEnv(nodeMap);
    auto& impl = SchedulerImpl::GetInstance();

    auto obj = MakeNumaObj("numa-linkinfo-wrong", BYTE_128MB, 36);
    obj.req.linkInfo.lenderNode = "3";
    obj.req.linkInfo.lenderSocketId = 36;
    ASSERT_NE(impl.MemoryObjChangeHandler(obj), UBSE_OK);
}

// ==================== NUMA + CandidateList ====================

/**
 * @brief 用例 14: NumaBorrowWithCandidateList
 *
 * 4 节点，candidateNodeList=["3"]，CandidateFilter 仅保留 node3。
 *
 * 前置状态: 4 节点已注册（1~4）, 全互联链路
 *
 * 测试输入: UbseMemNumaBorrowImportObj{candidateNodeList:["3"], state:SCHEDULING}
 *
 * 操作步骤:
 *   1. CreateNodeMap(4), AddFullMeshPeers
 *   2. 注册全部 4 节点, Mock GetAllNodes
 *   3. 构造 NUMA import obj(candidateNodeList=["3"]), 调用 MemoryObjChangeHandler
 *
 * 预期输出:
 *   1. 返回值 == UBSE_OK
 *   2. exportNumaInfos[0].nodeId == "3"
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrowWithCandidateList)
{
    auto nodeMap = CreateNodeMap(4);
    AddFullMeshPeers(nodeMap);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["3"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["4"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);
    SetupMockNodeMap(nodeMap);

    adapter_plugins::mmi::UbseMemNumaBorrowImportObj obj{};
    obj.req.name = "numa-candidate-3";
    obj.req.requestNodeId = "1";
    obj.req.importNodeId = "1";
    obj.req.size = BYTE_128MB;
    obj.req.srcSocket = 36;
    obj.req.candidateNodeList = {"3"};
    obj.status.state = adapter_plugins::mmi::UBSE_MEM_SCHEDULING;

    ASSERT_EQ(SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "3");
}

// ==================== P2: NUMA HighWatermark Zero ====================

/**
 * @brief 用例 15: NumaHighWatermarkZero
 *
 * highWatermark=0，全部内存保留作为水位，SocketFreeMemoryFilter 可借出为 0。
 *
 * 前置状态: 两节点已注册, 全互联链路
 *
 * 测试输入: UbseMemNumaBorrowImportObj{highWatermark:0, state:SCHEDULING}
 *
 * 操作步骤:
 *   1. SetupTwoNodeEnv(nodeMap)
 *   2. 构造 NUMA import obj(highWatermark=0), 调用 MemoryObjChangeHandler
 *
 * 预期输出:
 *   1. 返回值 != UBSE_OK
 */
TEST_F(TestSchedulerEndToEnd, NumaHighWatermarkZero)
{
    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    SetupTwoNodeEnv(nodeMap);

    auto obj = MakeNumaObj("numa-hwm-0", BYTE_128MB, 36, 0);
    ASSERT_NE(SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj), UBSE_OK);
}

/**
 * @brief 用例 16: NumaBorrow_FaultNodeInCandidate
 *
 * 4 节点，candidateNodeList=["1","2","3"]，node2 为 FAULT。
 * NodeStateFilter 过滤 node2，BorrowedLenderFilter 过滤 importNode(node1)，
 * 仅剩 node3，从 node3 出借。
 *
 * 前置状态: 4 节点已注册（1~4）, 全互联链路, node2 clusterState = FAULT
 *
 * 测试输入: UbseMemNumaBorrowImportObj{candidateNodeList:["1","2","3"], state:SCHEDULING}
 *
 * 操作步骤:
 *   1. CreateNodeMap(4), 设 node2 FAULT, AddFullMeshPeers
 *   2. 注册全部 4 节点, Mock GetAllNodes
 *   3. 构造 NUMA import obj(candidateNodeList=["1","2","3"]), 调用 MemoryObjChangeHandler
 *
 * 预期输出:
 *   1. 返回值 == UBSE_OK
 *   2. exportNumaInfos[0].nodeId == "3"
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrow_FaultNodeInCandidate)
{
    auto nodeMap = CreateNodeMap(4);
    nodeMap["2"].clusterState = UbseNodeClusterState::UBSE_NODE_FAULT;
    AddFullMeshPeers(nodeMap);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["3"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["4"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);
    SetupMockNodeMap(nodeMap);

    adapter_plugins::mmi::UbseMemNumaBorrowImportObj obj{};
    obj.req.name = "numa-fault-candidate";
    obj.req.requestNodeId = "1";
    obj.req.importNodeId = "1";
    obj.req.size = BYTE_128MB;
    obj.req.srcSocket = 36;
    obj.req.candidateNodeList = {"1", "2", "3"};
    obj.status.state = adapter_plugins::mmi::UBSE_MEM_SCHEDULING;

    ASSERT_EQ(SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "3");
}

// ==================== PerformancePriority E2E ====================

/**
 * @brief 用例 16: NumaBorrowPerformancePriority_BandwidthDistribution
 *
 * 验证 BorrowBandwidthScore 使借出负载低的 lender 被优先选中。
 * Phase1 用 candidateNodeList=["3"] 预加载 node3 借出量（10 次）。
 * Phase2 无限制借用——node2（零负载）带宽评分优于 node3（高负载），应选中 node2。
 *
 * 前置状态: 三节点已注册（1 borrower, 2, 3 lenders），全互联链路
 *           SetupSchedulerMode("performance-priority")
 *
 * 测试输入:
 *   Phase1: UbseMemNumaBorrowImportObj×10{candidateNodeList:["3"], srcSocket:36, state:SCHEDULING}
 *   Phase2: UbseMemNumaBorrowImportObj{srcSocket:36, state:SCHEDULING}
 *
 * 预期输出:
 *   1. Phase1 10 次均返回 UBSE_OK
 *   2. Phase2 返回值 == UBSE_OK
 *   3. Phase2 algoResult.exportNumaInfos[0].nodeId == "2"（低负载 lender 胜出）
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrowPerformancePriority_BandwidthDistribution)
{
    auto nodeMap = CreateNodeMap(3);
    AddFullMeshPeers(nodeMap);
    SetupSchedulerMode("performance-priority");
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["3"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);
    SetupMockNodeMap(nodeMap);

    auto& impl = SchedulerImpl::GetInstance();

    // Phase1: preload node3 with 10 borrows
    for (int i = 0; i < 10; ++i) {
        adapter_plugins::mmi::UbseMemNumaBorrowImportObj preload{};
        preload.req.name = "bandwidth-preload-" + std::to_string(i);
        preload.req.requestNodeId = "1";
        preload.req.importNodeId = "1";
        preload.req.size = BYTE_128MB;
        preload.req.srcSocket = 36;
        preload.req.candidateNodeList = {"3"};
        preload.status.state = adapter_plugins::mmi::UBSE_MEM_SCHEDULING;
        ASSERT_EQ(impl.MemoryObjChangeHandler(preload), UBSE_OK);
    }

    // Phase2: borrow without restriction → should pick node2 (less loaded)
    auto obj = MakeNumaObj("bandwidth-test", BYTE_128MB);
    ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "2");
}

/**
 * @brief 用例 17: NumaBorrowPerformancePriority_ToleranceBelowBlockSize
 *
 * bandwidth.tolerance=32 < blockSize(128)，应触发兜底为 2*blockSize=256。
 *
 * 前置状态: 两节点已注册（blockSize=128）, 全互联链路
 *           SetupSchedulerMode("performance-priority", "32")
 *
 * 测试输入: UbseMemNumaBorrowImportObj{srcSocket:36, size:128MB, state:SCHEDULING}
 *
 * 预期输出:
 *   1. 返回值 == UBSE_OK
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrowPerformancePriority_ToleranceBelowBlockSize)
{
    auto nodeMap = CreateNodeMap(2);
    AddFullMeshPeers(nodeMap);
    SetupSchedulerMode("performance-priority", "32");
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);
    SetupMockNodeMap(nodeMap);

    auto obj = MakeNumaObj("tolerance-below-block", BYTE_128MB);
    ASSERT_EQ(SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "2");
}

/**
 * @brief 用例 18: NumaBorrowPerformancePriority_MultipleLendersSequential
 *
 * 4 节点（1 borrower + 3 lenders），连续 3 次借用（每次 256MB）。
 * performance-priority 下 3 次借用应分散到 3 个不同 lender。
 *
 * 前置状态: 四节点已注册（1 borrower, 2~4 lenders），全互联链路
 *           SetupSchedulerMode("performance-priority")
 *
 * 测试输入: UbseMemNumaBorrowImportObj×3{srcSocket:36, size:256MB, state:SCHEDULING}
 *
 * 预期输出:
 *   1. 3 次均返回 UBSE_OK
 *   2. 每次 algoResult.exportNumaInfos 非空
 *   3. 3 个 lender 均被借出过
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrowPerformancePriority_MultipleLendersSequential)
{
    auto nodeMap = CreateNodeMap(4);
    AddFullMeshPeers(nodeMap);
    SetupSchedulerMode("performance-priority");
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["3"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["4"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);
    SetupMockNodeMap(nodeMap);

    auto& impl = SchedulerImpl::GetInstance();
    std::set<std::string> usedLenders;

    for (int i = 0; i < 3; ++i) {
        adapter_plugins::mmi::UbseMemNumaBorrowImportObj obj{};
        obj.req.name = "multi-lender-" + std::to_string(i);
        obj.req.requestNodeId = "1";
        obj.req.importNodeId = "1";
        obj.req.size = BYTE_256MB;
        obj.req.srcSocket = 36;
        obj.status.state = adapter_plugins::mmi::UBSE_MEM_SCHEDULING;

        ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_OK);
        ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
        usedLenders.insert(obj.algoResult.exportNumaInfos[0].nodeId);
    }

    EXPECT_EQ(usedLenders.size(), 3u);
}

/**
 * @brief 用例 19: NumaBorrowPerformancePriority_ModePrecedence
 *
 * 同时配置 scheduler.mode=performance-priority 和 lender.balance=true，
 * scheduler.mode 应优先。不走 Reliability 路径（不存在 params_["lenderBalance"]）。
 *
 * 前置状态: 两节点已注册, 全互联链路
 *           SetupSchedulerMode("performance-priority", "", true)
 *
 * 预期输出:
 *   1. 返回值 == UBSE_OK
 *   2. algoResult.exportNumaInfos[0].nodeId == "2"
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrowPerformancePriority_ModePrecedence)
{
    auto nodeMap = CreateNodeMap(2);
    AddFullMeshPeers(nodeMap);
    SetupSchedulerMode("performance-priority", "", true);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);
    SetupMockNodeMap(nodeMap);

    auto obj = MakeNumaObj("mode-precedence", BYTE_128MB);
    ASSERT_EQ(SchedulerImpl::GetInstance().MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "2");
}

// ==================== NUMA + Ext Numa Score ====================

namespace {

// 模块码在 test_scheduler_fixture.h 中统一定义, TearDown 据此清理注册
constexpr char kExtNumaScoreName[] = "TestNumaScorePenalizeNuma0";

// 使 numaId==0 代价最高、其余为 0，用于验证 SortNumasByExtScore 将受罚 NUMA 排后
int TestNumaScorePenalizeNuma0(void* ctx, const UbseSchedExtRequestView* request, const UbseSchedExtSocketView* socket,
                               const UbseSchedExtNumaView* numa, double* cost, char* reason, size_t reasonLen)
{
    (void)ctx;
    (void)request;
    (void)socket;
    (void)reason;
    (void)reasonLen;
    *cost = (numa->numaId == 0) ? 1.0 : 0.0;
    return UBSE_SCHED_EXT_OK;
}

} // namespace

/**
 * @brief 用例: NumaBorrowWithoutNumaScorePicksFreestNuma
 *
 * 基线：未 opt-in NUMA 评分时，socket36 内按空闲降序选 NUMA（numa0 free=2GB > numa1 free=1GB）。
 *
 * 前置状态: 两节点已注册, 全互联链路, srcSocket=36
 *
 * 测试输入: UbseMemNumaBorrowImportObj{srcSocket:36, size:128MB, state:SCHEDULING}
 *
 * 操作步骤:
 *   1. SetupTwoNodeEnv(nodeMap)
 *   2. 构造 NUMA import obj(srcSocket=36), 调用 MemoryObjChangeHandler
 *
 * 预期输出:
 *   1. 返回值 == UBSE_OK
 *   2. exportNumaInfos[0].nodeId == "2"
 *   3. exportNumaInfos[0].numaId == 0（空闲最大者优先）
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrowWithoutNumaScorePicksFreestNuma)
{
    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    SetupTwoNodeEnv(nodeMap);
    auto& impl = SchedulerImpl::GetInstance();

    auto obj = MakeNumaObj("numa-freest-baseline", BYTE_128MB, 36);
    ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "2");
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].numaId, 0);
}

/**
 * @brief 用例: NumaBorrowWithNumaScorePenalizesNuma0
 *
 * opt-in NUMA 评分：注册使 numaId==0 代价最高的 NUMA score，请求携带 extraNumaScoreNames。
 * SortNumasByExtScore 按代价升序重排，受罚的 numa0 排后，选中的借出 NUMA 应为 numa1。
 *
 * 前置状态: 两节点已注册, 全互联链路, srcSocket=36, NUMA score 已注册(moduleCode=0x7001)
 *
 * 测试输入: UbseMemNumaBorrowImportObj{srcSocket:36, extraNumaScoreNames:["TestNumaScorePenalizeNuma0"], state:SCHEDULING}
 *
 * 操作步骤:
 *   1. 注册 NUMA score
 *   2. SetupTwoNodeEnv(nodeMap)
 *   3. 构造 NUMA import obj(srcSocket=36, extraNumaScoreNames), 调用 MemoryObjChangeHandler
 *   4. 注销 NUMA score
 *
 * 预期输出:
 *   1. 返回值 == UBSE_OK
 *   2. exportNumaInfos[0].nodeId == "2"
 *   3. exportNumaInfos[0].numaId == 1（受罚的 numa0 被排后）
 */
TEST_F(TestSchedulerEndToEnd, NumaBorrowWithNumaScorePenalizesNuma0)
{
    auto& registry = SchedExtRegistry::GetInstance();
    ScopedExtModuleInit initWindow(kExtNumaScoreModuleCode);
    ASSERT_EQ(registry.RegisterNumaScore(kExtNumaScoreModuleCode, kExtNumaScoreName, 1.0, TestNumaScorePenalizeNuma0,
                                         nullptr),
              UBSE_SCHED_EXT_OK);

    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    SetupTwoNodeEnv(nodeMap);
    auto& impl = SchedulerImpl::GetInstance();

    auto obj = MakeNumaObj("numa-ext-score", BYTE_128MB, 36);
    obj.req.extraNumaScoreNames = {kExtNumaScoreName};
    ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "2");
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].numaId, 1);

    registry.UnregisterAll(kExtNumaScoreModuleCode);
}

// ==================== Ext Score 读取请求参数 ====================

namespace {

constexpr char kExtParamScoreName[] = "TestScoreReadsRequestParams";

struct CapturedRequestParams {
    int paramCount = 0;
    bool affinitySocketIdVisible = false;
    int affinitySocketId = -1;
    bool linkInfoVisible = false;
    std::string linkInfoValue;
    bool lenderInfosVisible = false;
    bool candidateNodeListVisible = false;
};

// 校验请求视图 params 数组投影 + 解析 helper: 捕获决策参数供测试断言
int TestScoreReadsRequestParams(void* ctx, const UbseSchedExtRequestView* request, const UbseSchedExtSocketView* socket,
                                double* cost, char* reason, size_t reasonLen)
{
    (void)socket;
    (void)reason;
    (void)reasonLen;
    auto* captured = static_cast<CapturedRequestParams*>(ctx);
    captured->paramCount = static_cast<int>(request->paramCount);

    const auto* p = UbseSchedExtFindParam(request, "affinitySocketId");
    captured->affinitySocketIdVisible = (p != nullptr && p->type == UBSE_SCHED_EXT_PARAM_INT);
    captured->affinitySocketId = UbseSchedExtParamToInt(p);

    p = UbseSchedExtFindParam(request, "linkInfo");
    if (p != nullptr && p->type == UBSE_SCHED_EXT_PARAM_LINK_INFO) {
        UbseSchedExtToken fields[3]; // lenderNode lenderSocketId lenderPort
        size_t n = UbseSchedExtSplit(p->value, p->valueLen, '\t', fields, 3);
        captured->linkInfoVisible = (n == 3);
        if (n == 3) {
            captured->linkInfoValue = std::string(fields[0].ptr, fields[0].len) + "\t" +
                                      std::string(fields[1].ptr, fields[1].len) + "\t" +
                                      std::string(fields[2].ptr, fields[2].len);
        }
    }

    p = UbseSchedExtFindParam(request, "lenderInfos");
    if (p != nullptr && p->type == UBSE_SCHED_EXT_PARAM_LENDER_INFO_LIST) {
        UbseSchedExtToken records[4];
        size_t n = UbseSchedExtSplit(p->value, p->valueLen, '\n', records, 4);
        if (n > 0) {
            UbseSchedExtToken fields[5]; // nodeId socketId numaId portId size
            size_t nf = UbseSchedExtSplit(records[0].ptr, records[0].len, '\t', fields, 5);
            captured->lenderInfosVisible = (nf == 5 && std::string(fields[0].ptr, fields[0].len) == "2");
        }
    }

    p = UbseSchedExtFindParam(request, "candidateNodeList");
    if (p != nullptr && p->type == UBSE_SCHED_EXT_PARAM_STR_LIST) {
        UbseSchedExtToken records[8];
        captured->candidateNodeListVisible = (UbseSchedExtSplit(p->value, p->valueLen, '\n', records, 8) > 0);
    }

    *cost = 0.0;
    return UBSE_SCHED_EXT_OK;
}

} // namespace

/**
 * @brief 用例: ExtScoreReadsRequestParams
 *
 * 验证 sched_ext 请求视图的 params 数组把决策参数投影给插件回调:
 * srcSocket→affinitySocketId(INT), linkInfo→linkInfo(LINK_INFO 扁平编码),
 * lenderLocs/sizes→lenderInfos(LENDER_INFO_LIST), candidateNodeList→合成键 candidateNodeList。
 *
 * 前置状态: 两节点已注册, 全互联链路, socket score 已注册(moduleCode=0x7002)
 *
 * 测试输入: UbseMemNumaBorrowImportObj{srcSocket:36, linkInfo:{lenderNode:"2",lenderSocketId:36},
 *           lenderLocs:[{nodeId:"2",numaId:0}], lenderSizes:[128MB], candidateNodeList:["2"],
 *           extraScoreNames:["TestScoreReadsRequestParams"], state:SCHEDULING}
 *
 * 操作步骤:
 *   1. 注册 socket score(ctx=&captured)
 *   2. SetupTwoNodeEnv(nodeMap)
 *   3. 构造带全参数的 NUMA import obj, 调用 MemoryObjChangeHandler
 *   4. 注销 score
 *
 * 预期输出:
 *   1. 返回值 == UBSE_OK
 *   2. captured.paramCount > 0
 *   3. affinitySocketId 可见且 == 36
 *   4. linkInfo 可见, 值为 "2\t36\t"(无效 lenderPort 编码为空字段)
 *   5. lenderInfos 可见
 *   6. candidateNodeList(合成键)可见
 */
TEST_F(TestSchedulerEndToEnd, ExtScoreReadsRequestParams)
{
    CapturedRequestParams captured;
    auto& registry = SchedExtRegistry::GetInstance();
    ScopedExtModuleInit initWindow(kExtParamModuleCode);
    ASSERT_EQ(
        registry.RegisterScore(kExtParamModuleCode, kExtParamScoreName, 1.0, TestScoreReadsRequestParams, &captured),
        UBSE_SCHED_EXT_OK);

    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    SetupTwoNodeEnv(nodeMap);
    auto& impl = SchedulerImpl::GetInstance();

    auto obj = MakeNumaObj("ext-score-params", BYTE_128MB, 36);
    obj.req.linkInfo.lenderNode = "2";
    obj.req.linkInfo.lenderSocketId = 36;
    obj.req.lenderLocs = {{"2", 0}};
    obj.req.lenderSizes = {BYTE_128MB};
    obj.req.candidateNodeList = {"2"};
    obj.req.extraScoreNames = {kExtParamScoreName};
    ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_OK);

    EXPECT_GT(captured.paramCount, 0);
    EXPECT_TRUE(captured.affinitySocketIdVisible);
    EXPECT_EQ(captured.affinitySocketId, 36);
    EXPECT_TRUE(captured.linkInfoVisible);
    EXPECT_EQ(captured.linkInfoValue, "2\t36\t");
    EXPECT_TRUE(captured.lenderInfosVisible);
    EXPECT_TRUE(captured.candidateNodeListVisible);

    registry.UnregisterAll(kExtParamModuleCode);
}

// ==================== ProcessMem 风格 NUMA 压力评分 ====================

namespace {

// 与 process_mem::decision::kProcessMemNumaScoreName / kProcessMemPressureScoreName 同名同语义。
// 使用字面量而非包含 process_mem 决策头: 该插件为 dlopen SHARED 插件, 其头文件依赖
// IPC/RPC/mempooling 运行时而无法在 mem_scheduler UT 内实例化, 这里注册同公式的忠实副本。
constexpr char kProcessMemNumaScoreName[] = "ProcessMemNumaScore";
constexpr char kProcessMemPressureScoreName[] = "ProcessMemPressureScore";
constexpr uint64_t kPressuredNumaGap = 512ULL * 1024 * 1024; // 512MB 压力缺口
constexpr uint64_t kLighterNumaGap = 256ULL * 1024 * 1024;   // 256MB 压力缺口

// 与 process_mem_plugin.cpp GetNumaReserveGap 同语义: 按 moduleCode 从 NUMA 视图
// 插件指标中读回压力缺口, 无该指标返回 0
uint64_t TestReadNumaGap(const UbseSchedExtNumaView& numa)
{
    for (size_t i = 0; i < numa.metricCount; ++i) {
        const auto& metric = numa.metrics[i];
        if (metric.moduleCode != kPressureModuleCode || metric.payload == nullptr ||
            metric.payloadLen != sizeof(uint64_t)) {
            continue;
        }
        uint64_t gap = 0;
        memcpy(&gap, metric.payload, sizeof(gap));
        return gap;
    }
    return 0;
}

// 与 process_mem_plugin.cpp ProcessMemPressureScore 同公式: socket 内各 NUMA 缺口求和,
// cost = reserve/(reserve+free), 越接近压力线的 socket 代价越高
int TestProcessMemStyleSocketPressureScore(void* ctx, const UbseSchedExtRequestView* request,
                                           const UbseSchedExtSocketView* socket, double* cost, char* reason,
                                           size_t reasonLen)
{
    (void)ctx;
    (void)request;
    (void)reason;
    (void)reasonLen;
    if (socket == nullptr || cost == nullptr || socket->numas == nullptr || socket->numaCount == 0) {
        return UBSE_SCHED_EXT_OK;
    }
    uint64_t reserve = 0;
    uint64_t free = 0;
    for (size_t i = 0; i < socket->numaCount; ++i) {
        reserve += TestReadNumaGap(socket->numas[i]);
        free += socket->numas[i].memFree;
    }
    *cost = reserve == 0 ? 0.0 : static_cast<double>(reserve) / static_cast<double>(reserve + free);
    return UBSE_SCHED_EXT_OK;
}

// 与 process_mem_plugin.cpp ProcessMemNumaScore 同公式: 单 NUMA cost = gap/(gap+free),
// 越高越先被排后, 影响 socket 内 NUMA 选择顺序
int TestProcessMemStyleNumaScore(void* ctx, const UbseSchedExtRequestView* request,
                                 const UbseSchedExtSocketView* socket, const UbseSchedExtNumaView* numa, double* cost,
                                 char* reason, size_t reasonLen)
{
    (void)ctx;
    (void)request;
    (void)socket;
    (void)reason;
    (void)reasonLen;
    if (numa == nullptr || cost == nullptr) {
        return UBSE_SCHED_EXT_OK;
    }
    uint64_t gap = TestReadNumaGap(*numa);
    *cost = gap == 0 ? 0.0 : static_cast<double>(gap) / static_cast<double>(gap + numa->memFree);
    return UBSE_SCHED_EXT_OK;
}

// 按 process_mem 采集侧编码向指定 NUMA 注入压力缺口 ext metric(8 字节原始载荷)
void TestInjectNumaGap(std::unordered_map<std::string, UbseNodeInfo>& nodeMap, const std::string& nodeId,
                       uint32_t numaId, uint64_t gap)
{
    const std::string gapBytes(reinterpret_cast<const char*>(&gap), sizeof(gap));
    nodeMap[nodeId].numaInfos[ubse::nodeController::UbseNumaLocation{nodeId, numaId}].extMetrics[kPressureModuleCode] =
        gapBytes;
}

// 注册 process_mem 同名的 socket 压力评分 + NUMA 压力评分(同公式副本)
void RegisterProcessMemStyleScores(SchedExtRegistry& registry)
{
    ScopedExtModuleInit initWindow(kPressureModuleCode);
    ASSERT_EQ(registry.RegisterScore(kPressureModuleCode, kProcessMemPressureScoreName, 1.0,
                                     TestProcessMemStyleSocketPressureScore, nullptr),
              UBSE_SCHED_EXT_OK);
    ASSERT_EQ(registry.RegisterNumaScore(kPressureModuleCode, kProcessMemNumaScoreName, 1.0,
                                         TestProcessMemStyleNumaScore, nullptr),
              UBSE_SCHED_EXT_OK);
}

} // namespace

/**
 * @brief 用例: ProcessMemStyleNumaScoreAvoidsPressuredNuma
 *
 * 验证 process_mem NUMA 压力评分的决策效果: 节点2 numa0 注入 512MB 压力缺口 ext metric
 * (经 mock GetAllNodes → UpdateAllNumaMemInfo → UpdateExtMetrics 进调度缓存),
 * 注册同名 "ProcessMemNumaScore" 评分器, 请求 opt-in extraNumaScoreNames。
 * 基线 numa0 free=2GB > numa1 free=1GB 会选 numa0; 压力评分下 numa0 cost≈0.2 > numa1 cost=0,
 * SortNumasByExtScore 将 numa0 排后, 选中的借出 NUMA 应为 numa1。
 *
 * 前置状态: 两节点已注册, 全互联链路, srcSocket=36, NUMA score "ProcessMemNumaScore"
 *           已注册(moduleCode=0x7003), 节点2 numa0 带 512MB 压力缺口 ext metric
 *
 * 测试输入: UbseMemNumaBorrowImportObj{srcSocket:36, extraNumaScoreNames:["ProcessMemNumaScore"], state:SCHEDULING}
 *
 * 操作步骤:
 *   1. 注册 NUMA score(同名)
 *   2. 构造两节点 nodeMap, 全互联; 注入节点2 numa0 压力 ext metric
 *   3. NodeObjChangeHandler 注册两节点, SetupMockNodeMap 挂 mock GetAllNodes
 *   4. 构造 NUMA import obj(srcSocket=36, extraNumaScoreNames), 调用 MemoryObjChangeHandler
 *   5. 注销 NUMA score
 *
 * 预期输出:
 *   1. 返回值 == UBSE_OK
 *   2. exportNumaInfos[0].nodeId == "2"
 *   3. exportNumaInfos[0].numaId == 1(带压力缺口的 numa0 被排后, 选空闲 numa1)
 */
TEST_F(TestSchedulerEndToEnd, ProcessMemStyleNumaScoreAvoidsPressuredNuma)
{
    auto& registry = SchedExtRegistry::GetInstance();
    ScopedExtModuleInit initWindow(kPressureModuleCode);
    ASSERT_EQ(registry.RegisterNumaScore(kPressureModuleCode, kProcessMemNumaScoreName, 1.0,
                                         TestProcessMemStyleNumaScore, nullptr),
              UBSE_SCHED_EXT_OK);

    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    nodeMap = CreateNodeMap(2);
    AddFullMeshPeers(nodeMap);
    TestInjectNumaGap(nodeMap, "2", 0, kPressuredNumaGap);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);
    SetupMockNodeMap(nodeMap);

    auto& impl = SchedulerImpl::GetInstance();
    auto obj = MakeNumaObj("pm-pressure-sort", BYTE_128MB, 36);
    obj.req.extraNumaScoreNames = {kProcessMemNumaScoreName};
    ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "2");
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].numaId, 1);

    registry.UnregisterAll(kPressureModuleCode);
}

/**
 * @brief 用例: ProcessMemPressureCleanNodeSocketWins
 *
 * 跨节点验证: 借出节点2的所有 socket 的 NUMA 都带压力缺口, 借出节点3 无任何压力。
 * socket 压力评分("ProcessMemPressureScore")使节点2 socket36 代价高、节点3 socket36 代价为 0,
 * 决策应选择无压力节点3 的 socket; NUMA 评分在节点3 内无缺口, 退化为按空闲降序选 numa0。
 *
 * 前置状态: 三节点已注册(节点1借入, 节点2/3借出), 全互联链路, srcSocket=36, socket+NUMA
 *           压力评分均已注册(moduleCode=0x7003), 节点2 四个 NUMA 均带 512MB 压力缺口
 *
 * 测试输入: UbseMemNumaBorrowImportObj{srcSocket:36, extraScoreNames:["ProcessMemPressureScore"],
 *           extraNumaScoreNames:["ProcessMemNumaScore"], state:SCHEDULING}
 *
 * 操作步骤:
 *   1. 注册 socket+NUMA 压力评分(同名副本)
 *   2. 构造三节点 nodeMap, 全互联; 注入节点2 全部四个 NUMA 压力缺口
 *   3. NodeObjChangeHandler 注册三节点, SetupMockNodeMap 挂 mock GetAllNodes
 *   4. 构造 NUMA import obj(srcSocket=36, opt-in 两个评分), 调用 MemoryObjChangeHandler
 *   5. 注销评分
 *
 * 预期输出:
 *   1. 返回值 == UBSE_OK
 *   2. exportNumaInfos[0].nodeId == "3"(无压力节点的 socket 被选中)
 *   3. exportNumaInfos[0].numaId == 0(节点3 内无压力, 按空闲降序选 numa0)
 */
TEST_F(TestSchedulerEndToEnd, ProcessMemPressureCleanNodeSocketWins)
{
    auto& registry = SchedExtRegistry::GetInstance();
    RegisterProcessMemStyleScores(registry);

    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    nodeMap = CreateNodeMap(3);
    AddFullMeshPeers(nodeMap);
    TestInjectNumaGap(nodeMap, "2", 0, kPressuredNumaGap);
    TestInjectNumaGap(nodeMap, "2", 1, kPressuredNumaGap);
    TestInjectNumaGap(nodeMap, "2", 2, kPressuredNumaGap);
    TestInjectNumaGap(nodeMap, "2", 3, kPressuredNumaGap);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["3"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);
    SetupMockNodeMap(nodeMap);

    auto& impl = SchedulerImpl::GetInstance();
    auto obj = MakeNumaObj("pm-clean-node", BYTE_128MB, 36);
    obj.req.extraScoreNames = {kProcessMemPressureScoreName};
    obj.req.extraNumaScoreNames = {kProcessMemNumaScoreName};
    ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "3");
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].numaId, 0);

    registry.UnregisterAll(kPressureModuleCode);
}

/**
 * @brief 用例: ProcessMemPressureStillPicksFreeNuma
 *
 * 两个借出节点(节点2/3)的 socket 上都有压力 NUMA(节点2 numa0 缺口 256MB, 节点3 numa0
 * 缺口 512MB), 但各 socket 内均有无压力的 numa1。socket 压力评分下节点2 socket36 代价更低
 * 被选中; NUMA 评分把带缺口的 numa0 排后, 决策结果应由无压力的 numa1 提供内存。
 *
 * 前置状态: 三节点已注册(节点1借入, 节点2/3借出), 全互联链路, srcSocket=36, socket+NUMA
 *           压力评分均已注册(moduleCode=0x7003), 节点2/3 的 socket36 numa0 带压力缺口
 *
 * 测试输入: UbseMemNumaBorrowImportObj{srcSocket:36, extraScoreNames:["ProcessMemPressureScore"],
 *           extraNumaScoreNames:["ProcessMemNumaScore"], state:SCHEDULING}
 *
 * 操作步骤:
 *   1. 注册 socket+NUMA 压力评分(同名副本)
 *   2. 构造三节点 nodeMap, 全互联; 注入节点2 numa0(256MB)、节点3 numa0(512MB)压力缺口
 *   3. NodeObjChangeHandler 注册三节点, SetupMockNodeMap 挂 mock GetAllNodes
 *   4. 构造 NUMA import obj(srcSocket=36, opt-in 两个评分), 调用 MemoryObjChangeHandler
 *   5. 注销评分
 *
 * 预期输出:
 *   1. 返回值 == UBSE_OK
 *   2. exportNumaInfos[0].nodeId == "2"(socket 压力更低者)
 *   3. exportNumaInfos[0].numaId == 1(带压力缺口的 numa0 被排后, 由无压力的 numa1 提供内存)
 */
TEST_F(TestSchedulerEndToEnd, ProcessMemPressureStillPicksFreeNuma)
{
    auto& registry = SchedExtRegistry::GetInstance();
    RegisterProcessMemStyleScores(registry);

    std::unordered_map<std::string, UbseNodeInfo> nodeMap;
    nodeMap = CreateNodeMap(3);
    AddFullMeshPeers(nodeMap);
    TestInjectNumaGap(nodeMap, "2", 0, kLighterNumaGap);
    TestInjectNumaGap(nodeMap, "3", 0, kPressuredNumaGap);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["2"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["3"]);
    SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeMap["1"]);
    SetupMockNodeMap(nodeMap);

    auto& impl = SchedulerImpl::GetInstance();
    auto obj = MakeNumaObj("pm-free-numa", BYTE_128MB, 36);
    obj.req.extraScoreNames = {kProcessMemPressureScoreName};
    obj.req.extraNumaScoreNames = {kProcessMemNumaScoreName};
    ASSERT_EQ(impl.MemoryObjChangeHandler(obj), UBSE_OK);

    ASSERT_FALSE(obj.algoResult.exportNumaInfos.empty());
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].nodeId, "2");
    EXPECT_EQ(obj.algoResult.exportNumaInfos[0].numaId, 1);

    registry.UnregisterAll(kPressureModuleCode);
}

} // namespace ubse::mem::scheduler::ut
