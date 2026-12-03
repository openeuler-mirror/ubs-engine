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

#include "scenario.h"
#include "tests/election/election_cases.h"
#include "tests/fault/fault_cases.h"
#include "tests/mem_borrow/mem_borrow_cases.h"
#include "tests/mem_borrow/mem_borrow_fault_log_cases.h"
#include "tests/topo/topo_cases.h"

using ubse::it::infra::Tongsuan1dFullMeshFourNodesScenario;

TEST_F(Tongsuan1dFullMeshFourNodesScenario, ShmMigrateToUnattachedTargetLedger)
{
    ubse::it::tests::mem_borrow::RunShmMigrateLedger(Cluster(), false);
}

TEST_F(Tongsuan1dFullMeshFourNodesScenario, ShmMigrateToAttachedTargetLedger)
{
    ubse::it::tests::mem_borrow::RunShmMigrateLedger(Cluster(), true);
}

TEST_F(Tongsuan1dFullMeshFourNodesScenario, ShmMigrateToAttachedTargetBeginExportFailure)
{
    ubse::it::tests::mem_borrow::RunShmMigrateLedger(Cluster(), true, true);
}

// 注：迁移主备切换续跑用例（ShmMigrateResume* / ShmMigrateReMigrateAfterResume）
// 含kill/重启节点、故障注入与终态留存，已拆分至独立场景二进制
// （tongsuan_1d_four_nodes_migrate_resume_* / tongsuan_1d_four_nodes_migrate_re_migrate），
// 避免同批共享集群时用例间状态污染。

// ====================================================================
// P0 测试 — SDK 接口自身正确性
// ====================================================================

// ==================== Topo P0 ====================

// P0-NodeList-Ok-02: 多节点查询 + LCNE 比对
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0NodeListOk02)
{
    ubse::it::tests::topo::RunP0NodeListOk02(Cluster());
}

// P0-LocalGet-Ok-01: 查询本节点 + LCNE 比对
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0LocalGetOk01)
{
    ubse::it::tests::topo::RunP0LocalGetOk01(Cluster());
}

// P0-LinkList-Ok-01: 链路查询 + LCNE 比对
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0LinkListOk01)
{
    ubse::it::tests::topo::RunP0LinkListOk01(Cluster());
}

// ==================== Mem FD P0 ====================

// P0-FdCreate-Ok-01: 标准创建成功
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0FdCreateOk01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateOk01(Cluster());
}

// P0-NumaCreate-Ok-01: 标准创建成功
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0NumaCreateOk01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateOk01(Cluster());
}

// P0-NumaCreateLender-Ok-01: 指定借出节点
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0NumaCreateLenderOk01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateLenderOk01(Cluster());
}

// P0-FdCreate-InvalidVal-02: size > 256GB
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0FdCreateInvalidVal02)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateInvalidVal02(Cluster());
}

// ==================== Mem FD create_with_lender P0 ====================

// P0-FdCreateLender-Ok-01: 指定借出节点创建
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0FdCreateLenderOk01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateLenderOk01(Cluster());
}

// P0-FdCreateLender-InvalidVal-02: lender_size > 256GB
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0FdCreateLenderInvalidVal02)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateLenderInvalidVal02(Cluster());
}

// ==================== Mem FD create_with_candidate P0 ====================

// P0-FdCreateCandidate-Ok-01: 指定候选节点
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0FdCreateCandidateOk01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateCandidateOk01(Cluster());
}

// P0-FdCreateCandidate-InvalidVal-02: size > 256GB
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0FdCreateCandidateInvalidVal02)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateCandidateInvalidVal02(Cluster());
}

// P0-FdCreateCandidate-Dup-01: 同名重复，候选节点3和4
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0FdCreateCandidateDup01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateCandidateDup01(Cluster());
}

// P0-NumaCreateCandidate-Ok-01: 指定候选节点
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0NumaCreateCandidateOk01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateCandidateOk01(Cluster());
}

// P0-NumaCreateCandidate-Dup-01: 同名重复，候选节点3和4
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0NumaCreateCandidateDup01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateCandidateDup01(Cluster());
}

// ==================== Mem SHM P0 ====================

// P0-ShmCreate-Ok-01: 标准创建成功，region={3,4}
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0ShmCreateOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateOk01(Cluster(), {"3", "4"});
}

// P0-ShmCreateLender-Ok-01: 指定借出节点创建，region={1,2,3,4}
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0ShmCreateLenderOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateLenderOk01(Cluster(), {"1", "2", "3", "4"});
}

// P0-ShmCreateLender-AllNodes-Ok-01: 依次指定节点1/2/3/4作为借出节点创建共享内存，校验mem_size与export_node
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0ShmCreateLenderAllNodesOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateLenderAllNodesOk01(Cluster());
}

// ====================================================================
// P0 测试 — CLI 接口正确性
// ====================================================================

// ==================== CLI Topo P0 ====================

// P0-CliCluster-Ok-01: LCNE vs CLI display cluster 对比GUID
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0CliClusterOk01)
{
    ubse::it::tests::topo::RunP0CliClusterOk01(Cluster());
}

// P0-CliTopoCpu-Ok-01: LCNE vs CLI display topo -t cpu 一致性对比
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0CliTopoCpuOk01)
{
    ubse::it::tests::topo::RunP0CliTopoCpuOk01(Cluster());
}

// ==================== CLI Mem P0 ====================

// P0-CliCreateShare-Ok-01: CLI create share 成功
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0CliCreateShareOk01)
{
    ubse::it::tests::mem_borrow::RunP0CliCreateShareOk01(Cluster());
}

// P0-CliShare-LongOption-01: CLI create/attach/detach/delete share with long option
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0CliShareLongOption01)
{
    ubse::it::tests::mem_borrow::RunP0CliShareLongOption01(Cluster());
}

// P0-CliCreateNuma-LinkId-Ok-01: 指定链路创建 NUMA，精确校验 export-node
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0CliCreateNumaLinkIdOk01)
{
    ubse::it::tests::mem_borrow::RunP0CliCreateNumaLinkIdOk01(Cluster());
}

// ====================================================================
// P1 测试 — SDK 对外行为语义
// ====================================================================

// P1-FdBorrow-MultiNode-Ok-01: 多节点 FD 借用用例
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P1FdBorrowMultiNodeOk01)
{
    ubse::it::tests::mem_borrow::RunP1FdBorrowMultiNodeOk01(Cluster());
}

// P1-FdBorrow-Cycle-01(四节点): 四节点并发借用成环借用失败用例
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P1FdBorrowCycle01)
{
    ubse::it::tests::mem_borrow::RunP1FdBorrowCycle01(Cluster());
}

// P1-NumaCreate-MultiNode-Ok-01(四节点): 多节点 NUMA 创建用例
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P1NumaCreateMultiNodeOk01)
{
    ubse::it::tests::mem_borrow::RunP1NumaCreateMultiNodeOk01(Cluster());
}

// P1-ShmAttach-MultiNode-01: 四节点SHM attach后import_desc_cnt验证
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P1ShmAttachMultiNode01)
{
    ubse::it::tests::mem_borrow::RunP1ShmAttachMultiNode01(Cluster());
}

// P1-ShmDetach-MultiNode-01: 四节点SHM detach后内存账本consumer归空校验
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P1ShmDetachMultiNode01)
{
    ubse::it::tests::mem_borrow::RunP1ShmDetachMultiNode01(Cluster());
}

// P1-ShmCreate-Concurrent-MultiNode-01: 四节点，4节点各自并发创建共享内存，全部创建成功
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P1ShmCreateConcurrentMultiNode01)
{
    ubse::it::tests::mem_borrow::RunP1ShmCreateConcurrentMultiNode01(Cluster());
}

// P1-ShmCreate-WithProviders-MultiNode-01: 四节点，指定2个provider创建共享内存，校验export_node在provider集合内
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P1ShmCreateWithProvidersMultiNode01)
{
    ubse::it::tests::mem_borrow::RunP1ShmCreateWithProvidersMultiNode01(Cluster());
}

// ====================================================================
// 故障 / 选举
// ====================================================================

// 节点OOM故障：触发虚机借用内存进行逃逸
TEST_F(Tongsuan1dFullMeshFourNodesScenario, VmOomEscapeBorrow)
{
    ubse::it::tests::fault::RunVmOomEscapeBorrowTest(Cluster(), "2", {0, 1}, 30);
}

// 选举测试：验证四节点集群收敛为1主+1备+2代理
TEST_F(Tongsuan1dFullMeshFourNodesScenario, ElectionConvergence)
{
    ubse::it::tests::election::RunFourNodeElectionTest(Cluster());
}

// 主节点重启故障：收敛后重启主节点，备节点应接管成为新主，集群最终重新收敛
TEST_F(Tongsuan1dFullMeshFourNodesScenario, MasterRestartStandbyTakesOver)
{
    ubse::it::tests::election::RunFourNodeMasterRestartTest(Cluster());
}

// 错峰启动：节点2先启动并独自成为主，随后节点1、3、4同时启动。
// 验证已存在主节点时其余节点同时启动，集群最终收敛出唯一主（仍为节点2）+ 唯一备。
TEST_F(Tongsuan1dFullMeshFourNodesScenario, ExistingMasterUniqueStandby)
{
    ubse::it::tests::election::RunFourNodeExistingMasterUniqueStandbyTest(Cluster());
}

// 新集群启动平滑：四节点启动收敛后，校验各节点 local:ready 与 cluster:working 状态日志。
TEST_F(Tongsuan1dFullMeshFourNodesScenario, StartupSmooth)
{
    ubse::it::tests::election::RunFourNodeStartupSmoothTest(Cluster());
}

// ====================================================================
// P1 测试 — Fault Log 校验
// ====================================================================

// P1-FaultLog-ShareAttachCheckFailed-01: attach不存在的共享内存 或 attach请求节点不在共享域
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P1FaultLogShareAttachCheckFailed01)
{
    ubse::it::tests::mem_borrow::RunP1FaultLogShareAttachCheckFailed(Cluster());
}

// P1-FaultLog-ShareReturnRegionFailed-01: Share 归还节点不在共享域
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P1FaultLogShareReturnRegionFailed01)
{
    ubse::it::tests::mem_borrow::RunP1FaultLogShareReturnRegionFailed(Cluster());
}

// ====================================================================
// P0 测试 — Link Change 校验
// ====================================================================
TEST_F(Tongsuan1dFullMeshFourNodesScenario, P0CliTopoCpuLinkChange01)
{
    ubse::it::tests::topo::RunP0CliTopoCpuLinkChange01(Cluster());
}
