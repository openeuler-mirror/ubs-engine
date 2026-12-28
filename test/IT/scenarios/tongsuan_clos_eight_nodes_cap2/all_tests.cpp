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
#include "tests/mem_borrow/mem_borrow_cases.h"

using ubse::it::infra::TongsuanClosEightNodesCap2Scenario;

// P1-Election-MultiNode-02: CLOS 八节点(cluster.pod.capability=2)分层选举
// 每个pod含2节点,各节点 display cluster 返回2节点(1主1备),display cluster -g 返回4个全局主节点
TEST_F(TongsuanClosEightNodesCap2Scenario, P1ElectionEightNodeClosCap2Ok01)
{
    ubse::it::tests::election::RunEightNodeClosCap2ElectionTest(Cluster());
}

// ==================== Mem FD P0 测试 (CLOS 八节点 capability=2) ====================

// P0-FdCreate-Ok-01: 标准创建成功
TEST_F(TongsuanClosEightNodesCap2Scenario, P0FdCreateOk01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateOk01(Cluster());
}

// P0-FdCreate-InvalidVal-02: size > 256GB
TEST_F(TongsuanClosEightNodesCap2Scenario, P0FdCreateInvalidVal02)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateInvalidVal02(Cluster());
}

// ==================== Mem FD create_with_lender P0 测试 ====================

// P0-FdCreateLender-Ok-01: 指定借出节点创建
TEST_F(TongsuanClosEightNodesCap2Scenario, P0FdCreateLenderOk01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateLenderOk01(Cluster());
}

// P0-FdCreateLender-InvalidVal-02: lender_size > 256GB
TEST_F(TongsuanClosEightNodesCap2Scenario, P0FdCreateLenderInvalidVal02)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateLenderInvalidVal02(Cluster());
}

// ==================== Mem FD create_with_candidate P0 测试 ====================

// P0-FdCreateCandidate-Ok-01: 指定候选节点
TEST_F(TongsuanClosEightNodesCap2Scenario, P0FdCreateCandidateOk01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateCandidateOk01(Cluster());
}

// P0-FdCreateCandidate-InvalidVal-02: size > 256GB
TEST_F(TongsuanClosEightNodesCap2Scenario, P0FdCreateCandidateInvalidVal02)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateCandidateInvalidVal02(Cluster());
}

// P0-FdCreateCandidate-Dup-01: 同名重复，候选节点3和4
TEST_F(TongsuanClosEightNodesCap2Scenario, P0FdCreateCandidateDup01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateCandidateDup01(Cluster());
}

// ==================== Mem NUMA P0 测试 ====================

// P0-NumaCreate-Ok-01: 标准创建成功
TEST_F(TongsuanClosEightNodesCap2Scenario, P0NumaCreateOk01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateOk01(Cluster());
}

// P0-NumaCreateLender-Ok-01: 指定借出节点
TEST_F(TongsuanClosEightNodesCap2Scenario, P0NumaCreateLenderOk01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateLenderOk01(Cluster());
}

// P0-NumaCreateCandidate-Ok-01: 指定候选节点
TEST_F(TongsuanClosEightNodesCap2Scenario, P0NumaCreateCandidateOk01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateCandidateOk01(Cluster());
}

// P0-NumaCreateCandidate-Dup-01: 同名重复，候选节点3和4
TEST_F(TongsuanClosEightNodesCap2Scenario, P0NumaCreateCandidateDup01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateCandidateDup01(Cluster());
}

// ==================== Mem SHM P0 测试 (CLOS 八节点 capability=2) ====================

// P0-ShmCreate-Ok-01: 标准创建成功，region={3,4}
TEST_F(TongsuanClosEightNodesCap2Scenario, P0ShmCreateOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateOk01(Cluster(), {"3", "4"});
}

// P0-ShmCreateLender-Ok-01: 指定借出节点创建，region={3,4}
TEST_F(TongsuanClosEightNodesCap2Scenario, P0ShmCreateLenderOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateLenderOk01(Cluster(), {"3", "4"});
}

// ==================== CLI P0 测试 ====================

// P0-CliCreateShare-Ok-01: CLI create share 成功
TEST_F(TongsuanClosEightNodesCap2Scenario, P0CliCreateShareOk01)
{
    ubse::it::tests::mem_borrow::RunP0CliCreateShareOk01(Cluster());
}

// ==================== Mem FD 查询/删除 P0 测试 ====================

// P0-FdDel-Ok-01: 创建后删除
TEST_F(TongsuanClosEightNodesCap2Scenario, P0FdDelOk01)
{
    ubse::it::tests::mem_borrow::RunP0FdDelOk01(Cluster());
}

// P0-FdDel-NotExist-01: 删除不存在的FD
TEST_F(TongsuanClosEightNodesCap2Scenario, P0FdDelNotExist01)
{
    ubse::it::tests::mem_borrow::RunP0FdDelNotExist01(Cluster());
}

// P0-FdGet-NotExist-01: 查询不存在的FD
TEST_F(TongsuanClosEightNodesCap2Scenario, P0FdGetNotExist01)
{
    ubse::it::tests::mem_borrow::RunP0FdGetNotExist01(Cluster());
}

// P0-FdList-Ok-01: 列举FD
TEST_F(TongsuanClosEightNodesCap2Scenario, P0FdListOk01)
{
    ubse::it::tests::mem_borrow::RunP0FdListOk01(Cluster());
}

// P0-FdMemidByImport-Fld-01: import memid反查export memid
TEST_F(TongsuanClosEightNodesCap2Scenario, P0FdMemidByImportFld01)
{
    ubse::it::tests::mem_borrow::RunP0FdMemidByImportFld01(Cluster());
}

// ==================== Mem NUMA 查询/删除 P0 测试 ====================

// P0-NumaDel-Ok-01: 创建后删除
TEST_F(TongsuanClosEightNodesCap2Scenario, P0NumaDelOk01)
{
    ubse::it::tests::mem_borrow::RunP0NumaDelOk01(Cluster());
}

// P0-NumaDel-NotExist-01: 删除不存在的NUMA
TEST_F(TongsuanClosEightNodesCap2Scenario, P0NumaDelNotExist01)
{
    ubse::it::tests::mem_borrow::RunP0NumaDelNotExist01(Cluster());
}

// P0-NumaList-Ok-01: 列举NUMA
TEST_F(TongsuanClosEightNodesCap2Scenario, P0NumaListOk01)
{
    ubse::it::tests::mem_borrow::RunP0NumaListOk01(Cluster());
}

// P0-NumaMemidByImport-Fld-01: import memid反查export memid
TEST_F(TongsuanClosEightNodesCap2Scenario, P0NumaMemidByImportFld01)
{
    ubse::it::tests::mem_borrow::RunP0NumaMemidByImportFld01(Cluster());
}

// P0-NumaStatGet-Fld-01: numastat字段校验
TEST_F(TongsuanClosEightNodesCap2Scenario, P0NumaStatGetFld01)
{
    ubse::it::tests::mem_borrow::RunP0NumaStatGetFld01(Cluster());
}

// ==================== Mem SHM 生命周期 P0 测试 ====================

// P0-ShmDel-Ok-01: 创建后删除
TEST_F(TongsuanClosEightNodesCap2Scenario, P0ShmDelOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmDelOk01(Cluster());
}

// P0-ShmAttach-Ok-01: attach共享内存
TEST_F(TongsuanClosEightNodesCap2Scenario, P0ShmAttachOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmAttachOk01(Cluster());
}

// P0-ShmDetach-Ok-01: detach共享内存
TEST_F(TongsuanClosEightNodesCap2Scenario, P0ShmDetachOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmDetachOk01(Cluster());
}

// P0-ShmList-Ok-01: 列举SHM
TEST_F(TongsuanClosEightNodesCap2Scenario, P0ShmListOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmListOk01(Cluster());
}

// P0-ShmGet-NotExist-01: 查询不存在的SHM
TEST_F(TongsuanClosEightNodesCap2Scenario, P0ShmGetNotExist01)
{
    ubse::it::tests::mem_borrow::RunP0ShmGetNotExist01(Cluster());
}

// ==================== Mem ADDR P0 测试 (CLOS 八节点 capability=2, 跨柜级联) ====================
// 命令下发到借出/导出节点(节点3, pod1)，借入方为节点1(pod0)，跨 pod 借用由本地级联主经
// CascadeMasterSendAddrBorrowReqToGlobalMaster 转发到全局主处理，覆盖 UbseMemAddrBorrowClos 级联转发路径。

// P0-AddrCreate-Ok-01: 插件侧 addr 跨柜借用成功
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateOk01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateOk01(Cluster());
}

// P0-AddrCreate-Dup-01: 同名重复借用
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateDup01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateDup01(Cluster());
}

// P0-AddrDel-Ok-01: 创建后删除
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrDelOk01)
{
    ubse::it::tests::mem_borrow::RunP0AddrDelOk01(Cluster());
}

// P0-AddrDel-NotExist-01: 删除不存在的借用
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrDelNotExist01)
{
    ubse::it::tests::mem_borrow::RunP0AddrDelNotExist01(Cluster());
}

// P0-AddrDebtQuery-Ok-01: 创建后查询 addr 账本
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrDebtQueryOk01)
{
    ubse::it::tests::mem_borrow::RunP0AddrDebtQueryOk01(Cluster());
}

// P0-AddrCreate-MultiSeg-01: 一个请求携带两段虚拟地址
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateMultiSeg01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateMultiSeg01(Cluster());
}

// P0-AddrCreate-Flag-01: flag=1
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateFlag01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateFlag01(Cluster());
}

// P0-AddrCreate-AccessMode-01: exportAccessMode=1
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateAccessMode01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateAccessMode01(Cluster());
}

// P0-AddrCreate-AccessMode-02: exportAccessMode=2 降级
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateAccessMode02)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateAccessMode02(Cluster());
}

// P0-AddrCreate-Socket-01: lenderSocketId=0
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateSocket01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateSocket01(Cluster());
}

// P0-AddrCreate-Socket-02: lenderSocketId=1
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateSocket02)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateSocket02(Cluster());
}

// P0-AddrCreate-NameBoundMax-01: name=47 字节
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateNameBoundMax01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateNameBoundMax01(Cluster());
}

// P0-AddrCreate-NameBoundOver-01: name=48 字节
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateNameBoundOver01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateNameBoundOver01(Cluster());
}

// P0-AddrCreate-SegBoundMin-01: 地址段 4MB
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateSegBoundMin01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateSegBoundMin01(Cluster());
}

// P0-AddrCreate-EmptyVaList-01: vaList 为空
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateEmptyVaList01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateEmptyVaList01(Cluster());
}

// P0-AddrCreate-DupSeg-01: 同一段地址重复出现
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateDupSeg01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateDupSeg01(Cluster());
}

// P0-AddrCreate-BadPid-01: 借出进程 numa 信息读取失败
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateBadPid01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateBadPid01(Cluster());
}

// P0-AddrCreate-NodeMismatch-01: 下发节点与导出节点不一致
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateNodeMismatch01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateNodeMismatch01(Cluster());
}

// P0-AddrCreate-NumaNotFound-01: 导出节点 numa 不存在
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateNumaNotFound01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateNumaNotFound01(Cluster());
}

// P0-AddrCreate-ExportFail-01: obmm 导出失败
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateExportFail01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateExportFail01(Cluster());
}

// P0-AddrCreate-ImportFail-01: obmm 导入失败
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrCreateImportFail01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateImportFail01(Cluster());
}

// P0-AddrDel-UnimportFail-01: obmm unimport 失败
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrDelUnimportFail01)
{
    ubse::it::tests::mem_borrow::RunP0AddrDelUnimportFail01(Cluster());
}

// P0-AddrDel-UnexportFail-01: obmm unexport 失败
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrDelUnexportFail01)
{
    ubse::it::tests::mem_borrow::RunP0AddrDelUnexportFail01(Cluster());
}

// P0-AddrDel-NameMismatch-01: obmm 元数据名字不匹配
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrDelNameMismatch01)
{
    ubse::it::tests::mem_borrow::RunP0AddrDelNameMismatch01(Cluster());
}

// P0-AddrDel-TypeMismatch-01: obmm 元数据类型不匹配
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrDelTypeMismatch01)
{
    ubse::it::tests::mem_borrow::RunP0AddrDelTypeMismatch01(Cluster());
}

// P0-AddrDebt-AfterDel-01: 删除后账本条目消失
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrDebtAfterDel01)
{
    ubse::it::tests::mem_borrow::RunP0AddrDebtAfterDel01(Cluster());
}

// P0-AddrDebt-Multi-01: 两条借用共存，删除其一
TEST_F(TongsuanClosEightNodesCap2Scenario, P0AddrDebtMulti01)
{
    ubse::it::tests::mem_borrow::RunP0AddrDebtMulti01(Cluster());
}

// ==================== Mem P1 测试 ====================

// P1-ShmAttach-MultiNode-01: 多节点SHM attach后import_desc_cnt验证
TEST_F(TongsuanClosEightNodesCap2Scenario, P1ShmAttachMultiNode01)
{
    ubse::it::tests::mem_borrow::RunP1ShmAttachMultiNode01(Cluster());
}

// P1-Election-MultiNode-02: CLOS 八节点(cluster.pod.capability=2)全局主故障切换
// 收敛后kill全局主节点，全局备检测全局主心跳超时后升为全局主；重启原全局主后全局选举重新收敛为4个全局节点。
// 该用例会 kill 并重启节点，放在最后执行，避免影响前面的内存借用用例。
TEST_F(TongsuanClosEightNodesCap2Scenario, P1ElectionEightNodeClosCap2GlobalFailoverOk01)
{
    ubse::it::tests::election::RunEightNodeClosCap2GlobalFailoverTest(Cluster());
}
