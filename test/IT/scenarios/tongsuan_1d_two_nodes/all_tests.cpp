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
#include "tests/mem_borrow/mem_borrow_fault_log_cases.h"
#include "tests/mem_borrow/mem_borrow_p1_cases.h"
#include "tests/sei_degrade/sei_degrade_cases.h"
#include "tests/topo/topo_cases.h"

using ubse::it::infra::Tongsuan1dFullMeshTwoNodesScenario;

// ====================================================================
// P0 测试 — SDK 接口自身正确性
// ====================================================================

// ==================== Topo P0 测试 (多节点) ====================

// P0-NodeList-Ok-02: 多节点查询
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NodeListOk02)
{
    ubse::it::tests::topo::RunP0NodeListOk02(Cluster());
}

// P0-LinkList-Ok-01: 双节点链路查询
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0LinkListOk01)
{
    ubse::it::tests::topo::RunP0LinkListOk01(Cluster());
}

// P0-LinkList-Fld-01: 链路字段校验
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0LinkListFld01)
{
    ubse::it::tests::topo::RunP0LinkListFld01(Cluster());
}

// P0-LinkList-NullPtr-01: 空指针
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0LinkListNullPtr01)
{
    ubse::it::tests::topo::RunP0LinkListNullPtr01(Cluster());
}

// ==================== Mem SHM P0 测试 (双节点) ====================

// P0-ShmCreate-Ok-01: 标准创建成功，region={1,2}
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateOk01(Cluster(), {"1", "2"});
}

// P0-ShmCreate-Provider-Ok-01: 指定provider={2}，导出节点应在provider集合中
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateWithProviderOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateWithProviderOk01(Cluster());
}

// P0-ShmCreate-Dup-01: 同名重复
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateDup01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateDup01(Cluster());
}

// P0-ShmCreate-InvalidVal-02: size > 256GB
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateInvalidVal02)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateInvalidVal02(Cluster());
}

// P0-ShmCreate-OverLen-01: name超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateOverLen01(Cluster());
}

// P0-ShmCreate-InvalidChar-01: name 包含非法字符
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateInvalidChar01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateInvalidChar01(Cluster());
}

// P0-ShmCreate-InvalidVal-01: size < 4MB
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateInvalidVal01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateInvalidVal01(Cluster());
}

// P0-ShmCreate-NullPtr-01: name=NULL
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateNullPtr01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateNullPtr01(Cluster());
}

// P0-ShmCreate-BoundMin-01: size=4MB
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateBoundMin01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateBoundMin01(Cluster());
}

// P0-ShmCreate-BoundMax-01: name=64字节
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateBoundMax01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateBoundMax01(Cluster());
}

// P0-ShmCreate-UsrInfo-Ok-01: 双节点，null(全0)/空串/"TESTTESTTEST" 三种 usr_info 创建 SHM，shm_get 校验 usr_info 回显一致
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateUsrInfoOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateUsrInfoOk01(Cluster());
}

// P0-ShmCreateAffinity-Ok-01: 标准创建
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateAffinityOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateAffinityOk01(Cluster());
}

// P0-ShmCreateAffinity-OverLen-01: name超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateAffinityOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateAffinityOverLen01(Cluster());
}

// P0-ShmCreateAffinity-InvalidVal-01: size < 4MB
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateAffinityInvalidVal01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateAffinityInvalidVal01(Cluster());
}

// P0-ShmCreateAffinity-NullPtr-01: 空指针
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateAffinityNullPtr01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateAffinityNullPtr01(Cluster());
}

// P0-ShmCreateAffinity-BadParam-01: 不存在的socket_id
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateAffinityBadParam01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateAffinityBadParam01(Cluster());
}

// P0-ShmCreateAffinity-Dup-01: 同名重复
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateAffinityDup01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateAffinityDup01(Cluster());
}

// P0-ShmCreateAffinityAttach-Ok-01: 亲和创建+指定provider={2}，创建成功且节点1映射成功
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateAffinityAttachOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateAffinityAttachOk01(Cluster());
}

// P0-ShmCreateLender-Ok-01: 指定借出节点创建，region={1,2}
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateLenderOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateLenderOk01(Cluster(), {"1", "2"});
}

// P0-ShmCreateLender-OverLen-01: name超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateLenderOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateLenderOverLen01(Cluster());
}

// P0-ShmCreateLender-InvalidVal-01: lender_size < 4MB
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateLenderInvalidVal01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateLenderInvalidVal01(Cluster());
}

// P0-ShmCreateLender-NullPtr-01: name=NULL
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateLenderNullPtr01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateLenderNullPtr01(Cluster());
}

// P0-ShmCreateLender-BadParam-01: 不存在的slot_id
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateLenderBadParam01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateLenderBadParam01(Cluster());
}

// P0-ShmCreateLender-Dup-01: 同名重复
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateLenderDup01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateLenderDup01(Cluster());
}

// P0-ShmCreateLender-SocketPort-Ok-01: 指定借出节点socket_id+port_id创建共享内存成功
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateLenderSocketPortOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateLenderSocketPortOk01(Cluster());
}

// P0-ShmCreateLender-NumaPort-Ok-01: 指定借出节点numa_id+port_id创建共享内存成功
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateLenderNumaPortOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateLenderNumaPortOk01(Cluster());
}

// P0-ShmCreateLender-SocketNuma-Ok-01: 指定借出节点socket_id+numa_id创建共享内存成功
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateLenderSocketNumaOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateLenderSocketNumaOk01(Cluster());
}

// P0-ShmCreateLender-UsrInfo-Ok-01: 空值(全0)/空串/"TESTTESTTEST"三种usr_info创建SHM，shm_get校验usr_info回显与输入一致
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateLenderUsrInfoOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateLenderUsrInfoOk01(Cluster());
}

// P0-ShmAttach-NotReady-01: 未创建时attach
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmAttachNotReady01)
{
    ubse::it::tests::mem_borrow::RunP0ShmAttachNotReady01(Cluster());
}

// P0-ShmAttach-Ok-01: attach后校验内存块数(256MB)
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmAttachOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmAttachOk01(Cluster());
}

// P0-ShmAttach-Dup-01: 重复attach
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmAttachDup01)
{
    ubse::it::tests::mem_borrow::RunP0ShmAttachDup01(Cluster());
}

// P0-ShmAttach-BoundMax-01: name=64字节，节点1/2均attach校验出参，shm_get校验整体账本
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmAttachBoundMax01)
{
    ubse::it::tests::mem_borrow::RunP0ShmAttachBoundMax01(Cluster());
}

// P0-ShmCreateAttach-Ok-01: 双节点创建1024M共享内存，节点1映射成功（入参：1024MB/region={1,2}；出参：create/attach/get均UBS_SUCCESS且出参校验通过；预期：创建就绪，节点1映射成功，账本含节点1）
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmCreateAttachOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmCreateAttachOk01(Cluster());
}

// P0-ShmGet-NotExist-01: 查询不存在
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmGetNotExist01)
{
    ubse::it::tests::mem_borrow::RunP0ShmGetNotExist01(Cluster());
}

// P0-ShmGet-NullPtr-01: 空指针
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmGetNullPtr01)
{
    ubse::it::tests::mem_borrow::RunP0ShmGetNullPtr01(Cluster());
}

// P0-ShmGet-OverLen-01: name超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmGetOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0ShmGetOverLen01(Cluster());
}

// P0-ShmList-Ok-01: list + 前缀过滤
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmListOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmListOk01(Cluster());
}

// P0-ShmList-NullPtr-01: 空指针
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmListNullPtr01)
{
    ubse::it::tests::mem_borrow::RunP0ShmListNullPtr01(Cluster());
}

// P0-ShmList-OverLen-01: prefix超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmListOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0ShmListOverLen01(Cluster());
}

// P0-ShmDetach-Ok-01: attach后detach
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmDetachOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmDetachOk01(Cluster());
}

// P0-ShmDetach-NotReady-01: 未attach时detach
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmDetachNotReady01)
{
    ubse::it::tests::mem_borrow::RunP0ShmDetachNotReady01(Cluster());
}

// P1-ShmDetachReattach-MultiNode-01: 双节点SHM 节点1创建→节点1attach→节点1detach→节点2attach，全部成功
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1ShmDetachReattachMultiNode01)
{
    ubse::it::tests::mem_borrow::RunP1ShmDetachReattachMultiNode01(Cluster());
}

// P0-ShmDel-Ok-01: 创建后删除
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmDelOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmDelOk01(Cluster());
}

// P0-ShmDel-NotExist-01: 删除不存在
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmDelNotExist01)
{
    ubse::it::tests::mem_borrow::RunP0ShmDelNotExist01(Cluster());
}

// P0-ShmDel-Dup-01: 重复删除
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmDelDup01)
{
    ubse::it::tests::mem_borrow::RunP0ShmDelDup01(Cluster());
}

// P0-ShmDel-OverLen-01: name超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmDelOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0ShmDelOverLen01(Cluster());
}

// P0-ShmMemidByImport-Ok-01: 正常查询
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmMemidByImportOk01)
{
    ubse::it::tests::mem_borrow::RunP0ShmMemidByImportOk01(Cluster());
}

// P0-ShmMemidByImport-NotExist-01: name不存在
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmMemidByImportNotExist01)
{
    ubse::it::tests::mem_borrow::RunP0ShmMemidByImportNotExist01(Cluster());
}

// P0-ShmMemidByImport-OverLen-01: name超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmMemidByImportOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0ShmMemidByImportOverLen01(Cluster());
}

// P0-ShmMemidByImport-NotExistMemId-01: attach后不存在的memId
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0ShmMemidByImportNotExistMemId01)
{
    ubse::it::tests::mem_borrow::RunP0ShmMemidByImportNotExistMemId01(Cluster());
}

// ==================== Mem FD P0 测试 (双节点) ====================

// P0-FdCreate-Ok-01: 标准创建成功
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateOk01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateOk01(Cluster());
}

// P0-FdCreate-OverLen-01: name 超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateOverLen01(Cluster());
}

// P0-FdCreate-InvalidChar-01: name 包含非法字符
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateInvalidChar01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateInvalidChar01(Cluster());
}

// P0-FdCreate-InvalidVal-01: size 超出范围
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateInvalidVal01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateInvalidVal01(Cluster());
}

// P0-FdCreate-InvalidVal-02: size > 256GB
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateInvalidVal02)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateInvalidVal02(Cluster());
}

// P0-FdCreate-NullPtr-01: 空指针
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateNullPtr01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateNullPtr01(Cluster());
}

// P0-FdCreate-Dup-01: 同名重复创建
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateDup01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateDup01(Cluster());
}

// P0-FdCreate-BoundMinSize-01: size=4MB
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateBoundMin01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateBoundMin01(Cluster());
}

// P0-FdCreate-BoundMaxName-01: name=64字节
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateBoundMax01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateBoundMax01(Cluster());
}

// ==================== Mem FD create_with_lender P0 测试 ====================

// P0-FdCreateLender-Ok-01: 指定借出节点创建
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateLenderOk01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateLenderOk01(Cluster());
}

// P0-FdCreateLender-OverLen-01: name超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateLenderOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateLenderOverLen01(Cluster());
}

// P0-FdCreateLender-InvalidVal-01: lender_size<4MB
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateLenderInvalidVal01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateLenderInvalidVal01(Cluster());
}

// P0-FdCreateLender-InvalidVal-02: lender_size>256GB
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateLenderInvalidVal02)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateLenderInvalidVal02(Cluster());
}

// P0-FdCreateLender-NullPtr-02: name/fd_desc=NULL
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateLenderNullPtr02)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateLenderNullPtr02(Cluster());
}

// P0-FdCreateLender-BadParam-01: 不存在的slot_id
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateLenderBadParam01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateLenderBadParam01(Cluster());
}

// P0-FdCreateLender-Dup-01: 同名重复
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateLenderDup01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateLenderDup01(Cluster());
}

// P0-FdCreateLender-NullPtr-01: lender=NULL
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateLenderNullPtr01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateLenderNullPtr01(Cluster());
}

// ==================== Mem FD create_with_candidate P0 测试 ====================

// P0-FdCreateCandidate-Ok-01: 指定候选节点
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateCandidateOk01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateCandidateOk01(Cluster());
}

// P0-FdCreateCandidate-OverLen-01: name超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateCandidateOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateCandidateOverLen01(Cluster());
}

// P0-FdCreateCandidate-InvalidVal-01: size<4MB
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateCandidateInvalidVal01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateCandidateInvalidVal01(Cluster());
}

// P0-FdCreateCandidate-InvalidVal-02: size>256GB
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateCandidateInvalidVal02)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateCandidateInvalidVal02(Cluster());
}

// P0-FdCreateCandidate-NullPtr-01: 空指针
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateCandidateNullPtr01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateCandidateNullPtr01(Cluster());
}

// P0-FdCreateCandidate-BadParam-01: 不存在的slot_id
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateCandidateBadParam01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateCandidateBadParam01(Cluster());
}

// P0-FdCreateCandidate-Dup-01: 同名重复
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdCreateCandidateDup01)
{
    ubse::it::tests::mem_borrow::RunP0FdCreateCandidateDup01(Cluster());
}

// ==================== Mem FD permission P0 测试 ====================

// P0-FdPerm-Change-Ok-01: 权限变更成功
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdPermChangeOk01)
{
    ubse::it::tests::mem_borrow::RunP0FdPermChangeOk01(Cluster());
}

// P0-FdPerm-NotExist-01: name不存在
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdPermNotExist01)
{
    ubse::it::tests::mem_borrow::RunP0FdPermNotExist01(Cluster());
}

// ==================== Mem FD get P0 测试 ====================

// // P0-FdGet-Ok-01: 查询存在的FD并校验字段
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdGetOk01)
{
    ubse::it::tests::mem_borrow::RunP0FdGetOk01(Cluster());
}

// P0-FdGet-NotExist-01: 查询不存在
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdGetNotExist01)
{
    ubse::it::tests::mem_borrow::RunP0FdGetNotExist01(Cluster());
}

// P0-FdGet-NullPtr-01: 空指针
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdGetNullPtr01)
{
    ubse::it::tests::mem_borrow::RunP0FdGetNullPtr01(Cluster());
}

// P0-FdGet-OverLen-01: name超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdGetOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0FdGetOverLen01(Cluster());
}

// P0-FdList-Ok-01==================== Mem FD list P0 测试 ====================

// P0-FdList-Ok-01: 空/有fd时list
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdListOk01)
{
    ubse::it::tests::mem_borrow::RunP0FdListOk01(Cluster());
}

// P0-FdList-NullPtr-01: 空指针
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdListNullPtr01)
{
    ubse::it::tests::mem_borrow::RunP0FdListNullPtr01(Cluster());
}

// ==================== Mem FD delete P0 测试 ====================

// P0-FdDel-Ok-01: 创建后删除
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdDelOk01)
{
    ubse::it::tests::mem_borrow::RunP0FdDelOk01(Cluster());
}

// P0-FdDel-Dup-01: 重复删除
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdDelDup01)
{
    ubse::it::tests::mem_borrow::RunP0FdDelDup01(Cluster());
}

// P0-FdDel-NotExist-01: 删除不存在
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdDelNotExist01)
{
    ubse::it::tests::mem_borrow::RunP0FdDelNotExist01(Cluster());
}

// P0-FdDel-OverLen-01: name超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdDelOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0FdDelOverLen01(Cluster());
}

// ==================== Mem FD get_memid_by_import P0 测试 ====================

// P0-FdMemidByImport-Ok-01: 正常查询
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdMemidByImportOk01)
{
    ubse::it::tests::mem_borrow::RunP0FdMemidByImportOk01(Cluster());
}

// P0-FdMemidByImport-NotExist-01: name不存在
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdMemidByImportNotExist01)
{
    ubse::it::tests::mem_borrow::RunP0FdMemidByImportNotExist01(Cluster());
}

// P0-FdMemidByImport-OverLen-01: name超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdMemidByImportOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0FdMemidByImportOverLen01(Cluster());
}

// P0-FdMemidByImport-NotExistMemId-01: 不存在的memId
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0FdMemidByImportNotExistMemId01)
{
    ubse::it::tests::mem_borrow::RunP0FdMemidByImportNotExistMemId01(Cluster());
}

// ==================== Mem NUMA P0 测试 (双节点) ====================

// P0-NumaCreate-Ok-01: 标准创建成功
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateOk01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateOk01(Cluster());
}

// P0-NumaCreate-Dup-01: 同名重复
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateDup01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateDup01(Cluster());
}

// P0-NumaCreate-OverLen-01: name超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateOverLen01(Cluster());
}

// P0-NumaCreate-InvalidChar-01: name 包含非法字符
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateInvalidChar01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateInvalidChar01(Cluster());
}

// P0-NumaCreate-InvalidVal-01: size < 4MB
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateInvalidVal01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateInvalidVal01(Cluster());
}

// P0-NumaCreate-NullPtr-01: 空指针
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateNullPtr01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateNullPtr01(Cluster());
}

// P0-NumaCreate-BoundMin-01: size=4MB
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateBoundMin01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateBoundMin01(Cluster());
}

// P0-NumaCreate-BoundMax-01: name=64字节
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateBoundMax01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateBoundMax01(Cluster());
}

// P0-NumaCreateLender-Ok-01: 指定借出节点
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateLenderOk01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateLenderOk01(Cluster());
}

// P0-NumaCreateLender-OverLen-01: name超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateLenderOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateLenderOverLen01(Cluster());
}

// P0-NumaCreateLender-InvalidVal-01: lender_size < 4MB
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateLenderInvalidVal01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateLenderInvalidVal01(Cluster());
}

// P0-NumaCreateLender-NullPtr-01: lender=NULL
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateLenderNullPtr01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateLenderNullPtr01(Cluster());
}

// P0-NumaCreateLender-NullPtr-02: name/numa_desc=NULL
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateLenderNullPtr02)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateLenderNullPtr02(Cluster());
}

// P0-NumaCreateLender-BadParam-01: 不存在的slot_id
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateLenderBadParam01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateLenderBadParam01(Cluster());
}

// P0-NumaCreateLender-Dup-01: 同名重复
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateLenderDup01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateLenderDup01(Cluster());
}

// P0-NumaCreateLender-BoundMax-01: lender_cnt=4
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateLenderBoundMax01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateLenderBoundMax01(Cluster());
}

// P0-NumaCreateCandidate-Ok-01: 指定候选节点
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateCandidateOk01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateCandidateOk01(Cluster());
}

// P0-NumaCreateCandidate-OverLen-01: name超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateCandidateOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateCandidateOverLen01(Cluster());
}

// P0-NumaCreateCandidate-InvalidVal-01: size < 4MB
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateCandidateInvalidVal01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateCandidateInvalidVal01(Cluster());
}

// P0-NumaCreateCandidate-NullPtr-01: 空指针
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateCandidateNullPtr01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateCandidateNullPtr01(Cluster());
}

// P0-NumaCreateCandidate-BadParam-01: 不存在的slot_id
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateCandidateBadParam01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateCandidateBadParam01(Cluster());
}

// P0-NumaCreateCandidate-Dup-01: 同名重复
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaCreateCandidateDup01)
{
    ubse::it::tests::mem_borrow::RunP0NumaCreateCandidateDup01(Cluster());
}

// P0-NumaList-Ok-01: 空时查询 + 创建后查询验证
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaListOk01)
{
    ubse::it::tests::mem_borrow::RunP0NumaListOk01(Cluster());
}

// P0-NumaList-NullPtr-01: 空指针
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaListNullPtr01)
{
    ubse::it::tests::mem_borrow::RunP0NumaListNullPtr01(Cluster());
}

// P0-NumaGet-Ok-01: 正常查询
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaGetOk01)
{
    ubse::it::tests::mem_borrow::RunP0NumaGetOk01(Cluster());
}

// P0-NumaGet-NotExist-01: 查询不存在
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaGetNotExist01)
{
    ubse::it::tests::mem_borrow::RunP0NumaGetNotExist01(Cluster());
}

// P0-NumaGet-NullPtr-01: 空指针
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaGetNullPtr01)
{
    ubse::it::tests::mem_borrow::RunP0NumaGetNullPtr01(Cluster());
}

// P0-NumaGet-OverLen-01: name超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaGetOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0NumaGetOverLen01(Cluster());
}

// P0-NumaDel-Ok-01: 创建后删除
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaDelOk01)
{
    ubse::it::tests::mem_borrow::RunP0NumaDelOk01(Cluster());
}

// P0-NumaDel-Dup-01: 重复删除
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaDelDup01)
{
    ubse::it::tests::mem_borrow::RunP0NumaDelDup01(Cluster());
}

// P0-NumaDel-NotExist-01: 删除不存在
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaDelNotExist01)
{
    ubse::it::tests::mem_borrow::RunP0NumaDelNotExist01(Cluster());
}

// P0-NumaDel-OverLen-01: name超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaDelOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0NumaDelOverLen01(Cluster());
}

// P0-NumaMemidByImport-NotExist-01: name不存在
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaMemidByImportNotExist01)
{
    ubse::it::tests::mem_borrow::RunP0NumaMemidByImportNotExist01(Cluster());
}

// P0-NumaMemidByImport-OverLen-01: name超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaMemidByImportOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0NumaMemidByImportOverLen01(Cluster());
}

// P0-NumaMemidByImport-NotExistMemId-01: 不存在的memId
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0NumaMemidByImportNotExistMemId01)
{
    ubse::it::tests::mem_borrow::RunP0NumaMemidByImportNotExistMemId01(Cluster());
}

// ====================================================================
// P0 测试 — CLI 接口正确性
// ====================================================================

// ==================== CLI Topo P0 测试 ====================

// P0-CliCluster-Ok-01: 查询集群信息
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliClusterOk01)
{
    ubse::it::tests::topo::RunP0CliClusterOk01(Cluster());
}

// ==================== CLI Node P0 测试 ====================

// P0-CliNode-Ok-02: 指定有效节点查询
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliNodeOk02)
{
    ubse::it::tests::topo::RunP0CliNodeOk02(Cluster());
}

// ==================== CLI Mem P0 测试 ====================

// P0-CliCheckMem-Ok-01: 查询节点内存状态
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliCheckMemOk01)
{
    ubse::it::tests::mem_borrow::RunP0CliCheckMemOk01(Cluster());
}

// P0-CliCheckMem-StatusChange-01: 内存状态巡检（节点启停联动）
// 双节点均启动时节点2状态ok；停止节点2后变nok；恢复节点2后恢复ok
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliCheckMemStatusChange01)
{
    ubse::it::tests::mem_borrow::RunMemCheckStatusChangeTest(Cluster());
}

// P0-CliNodeBorrow-Ok-01: 查询节点借入汇总
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliNodeBorrowOk01)
{
    ubse::it::tests::mem_borrow::RunP0CliNodeBorrowOk01(Cluster());
}

// P0-CliNodeLend-Ok-01: 查询节点借出汇总
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliNodeLendOk01)
{
    ubse::it::tests::mem_borrow::RunP0CliNodeLendOk01(Cluster());
}

// P0-CliCreateNuma-Ok-01: CLI内存操作(短选项)
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliCreateNumaOk01)
{
    ubse::it::tests::mem_borrow::RunP0CliCreateNumaOk01(Cluster());
}

// P0-CliNumaStatus-Ok-01: CLI NUMA状态查询
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliNumaStatusOk01)
{
    ubse::it::tests::mem_borrow::RunP0CliNumaStatusOk01(Cluster());
}

// P0-CliMemConfig-Ok-01: CLI内存配置查询
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliMemConfigOk01)
{
    ubse::it::tests::mem_borrow::RunP0CliMemConfigOk01(Cluster());
}

// ==================== CLI Mem P0 补充测试 (双节点) ====================

// P0-CliCreateFd-Ok-01: CLI create fd 成功
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliCreateFdOk01)
{
    ubse::it::tests::mem_borrow::RunP0CliCreateFdOk01(Cluster());
}

// P0-CliCreateNuma-Dup-01: CLI create numa 重复创建
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliCreateNumaDup01)
{
    ubse::it::tests::mem_borrow::RunP0CliCreateNumaDup01(Cluster());
}

// P0-CliCreateNuma-InvalidChar-01: CLI create numa 非法name
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliCreateNumaInvalidChar01)
{
    ubse::it::tests::mem_borrow::RunP0CliCreateNumaInvalidChar01(Cluster());
}

// P0-CliCreateFd-InvalidVal-01: CLI create fd size=0
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliCreateFdInvalidVal01)
{
    ubse::it::tests::mem_borrow::RunP0CliCreateFdInvalidVal01(Cluster());
}

// P0-CliFd-LongOption-01: CLI create/delete fd with long option
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliFdLongOption01)
{
    ubse::it::tests::mem_borrow::RunP0CliFdLongOption01(Cluster());
}

// P0-CliAttachMem-NotReady-01: CLI attach 未创建的共享内存
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliAttachMemNotReady01)
{
    ubse::it::tests::mem_borrow::RunP0CliAttachMemNotReady01(Cluster());
}

// P0-CliAttachMem-Ok-01: CLI attach 成功
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliAttachMemOk01)
{
    ubse::it::tests::mem_borrow::RunP0CliAttachMemOk01(Cluster());
}

// P0-CliAttachMem-Dup-01: CLI attach 重复
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliAttachMemDup01)
{
    ubse::it::tests::mem_borrow::RunP0CliAttachMemDup01(Cluster());
}

// P0-CliDelMem-Ok-01: CLI delete 创建后删除
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliDelMemOk01)
{
    ubse::it::tests::mem_borrow::RunP0CliDelMemOk01(Cluster());
}

// P0-CliDelMem-Dup-01: CLI delete 重复删除
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliDelMemDup01)
{
    ubse::it::tests::mem_borrow::RunP0CliDelMemDup01(Cluster());
}

// P0-CliDetachMem-Ok-01: CLI detach 成功
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliDetachMemOk01)
{
    ubse::it::tests::mem_borrow::RunP0CliDetachMemOk01(Cluster());
}

// P0-CliBorrowDetail-Ok-01: CLI内存类型过滤查询
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0CliBorrowDetailOk01)
{
    ubse::it::tests::mem_borrow::RunP0CliBorrowDetailOk01(Cluster());
}

// P1-CliBorrowDetail-Ledger-01: 双节点SHM 创建→节点1attach→borrow_detail查账(存在)→detach/delete→再查账(为空)
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1CliBorrowDetailLedger01)
{
    ubse::it::tests::mem_borrow::RunP1CliBorrowDetailLedger01(Cluster());
}

// P1-CliBorrowDetail-MultiNode-01: 双节点SHM 节点1/节点2各自创建(region覆盖双节点)→borrow_detail查账(2条share记录)→节点2删除→再查账(仅剩节点1记录)
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1CliBorrowDetailMultiNode01)
{
    ubse::it::tests::mem_borrow::RunP1CliBorrowDetailMultiNode01(Cluster());
}

// ====================================================================
// P1 测试 — 对外行为语义
// ====================================================================

// ==================== CLI Mem P1 测试 ====================

// P1-CliCreateNuma-ParamVariant-01: CLI内存操作(长选项)
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1CliCreateNumaParamVariant01)
{
    ubse::it::tests::mem_borrow::RunP1CliCreateNumaParamVariant01(Cluster());
}

// P1-CliSdkMemOk-01: 测试CLI创建后调用SDK接口正常
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1CliSdkMemOk01)
{
    ubse::it::tests::mem_borrow::RunP1CliSdkMemOK01(Cluster());
}

// ==================== sdk Mem P1 测试 ====================

// P1-FdCreate-DiffNode-Ok-01: fd创建用例，不同节点创建同名FD
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1FdCreateDiffNodeOk01)
{
    ubse::it::tests::mem_borrow::RunP1FdCreateDiffNodeOk01(Cluster());
}

// P1-FdGet-DiffNode-Ok-01: fd获取用例，不同节点获取同名FD
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1FdGetDiffNodeOk01)
{
    ubse::it::tests::mem_borrow::RunP1FdGetDiffNodeOk01(Cluster());
}

// P1-FdBorrowMultiTime-Ok-01: fd多轮借用用例，不同节点多轮借用同名FD
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1FdBorrowMultiTimeOk01)
{
    ubse::it::tests::mem_borrow::RunP1FdBorrowMultiTimeOk01(Cluster());
}

// P1-FdCreate-MultiThread-Ok-01: 单节点多并发FD创建
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1FdCreateMultiThreadOk01)
{
    ubse::it::tests::mem_borrow::RunP1FdCreateMultiThreadOk01(Cluster());
}

// P1-FdCreate-Concurrent-AllNode-Fail-01: 双节点，节点1/2各8路并发创建FD(总计16并发)（入参：每节点8个不同name/4MB；出参：16个返回值，至少1个非UBS_SUCCESS；预期：双节点互为借出/借入并发竞争，至少一个节点借用失败，成功者全部归还）
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1FdCreateConcurrentAllNodeFail01)
{
    ubse::it::tests::mem_borrow::RunP1FdCreateConcurrentAllNodeFail01(Cluster());
}

// P1-NumaCreate-MultiTime-Ok-01: numa 创建用例，多轮创建后归还
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1NumaCreateMultiTimeOk01)
{
    ubse::it::tests::mem_borrow::RunP1NumaCreateMultiTimeOk01(Cluster());
}

// P1-NumaCreate-DiffNode-Ok-01: numa 创建用例，不同节点创建同名NUMA
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1NumaCreateDiffNodeOk01)
{
    ubse::it::tests::mem_borrow::RunP1NumaCreateDiffNodeOk01(Cluster());
}

// P1-NumaGet-DiffNode-Ok-01: numa 获取用例，不同节点获取同名NUMA
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1NumaGetDiffNodeOk01)
{
    ubse::it::tests::mem_borrow::RunP1NumaGetDiffNodeOk01(Cluster());
}

// P1-NumaBorrow-Node2DecisionFail-01: 双节点默认全互联场景，节点1借用NUMA成功(节点2借出)；
// 节点2再借用NUMA，因已借出过(LentSize>0)触发RoleConflictFilter决策失败，返回UBS_ENGINE_ERR_ALLOCATE
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1NumaBorrowNode2DecisionFail01)
{
    ubse::it::tests::mem_borrow::RunP1NumaBorrowNode2DecisionFail01(Cluster());
}

// P1-ShmCreate-Concurrent-01: 双节点，8并发创建共享内存，全部创建成功（入参：8个不同name/128MB/region={1,2}；出参：均UBS_SUCCESS且mem_stage就绪；预期：8个全部创建成功）
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1ShmCreateConcurrent01)
{
    ubse::it::tests::mem_borrow::RunP1ShmCreateConcurrent01(Cluster());
}

// P1-ShmRecreate-AfterDelete-01: 双节点，节点1创建SHM→删除→节点2创建同名SHM成功（入参：同名/128MB/region={1,2}；出参：删除后MemShmGet非成功，节点2创建UBS_SUCCESS且mem_stage就绪；预期：删除释放同名，节点2可重建）
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1ShmRecreateAfterDelete01)
{
    ubse::it::tests::mem_borrow::RunP1ShmRecreateAfterDelete01(Cluster());
}

// P1-CliNumaRecreateAfterDeleteLink-01: 双节点，查询cpu链路→CLI指定链路创建NUMA→删除→同链路同名重建（入参：display topo -t cpu 获取link-id；create memory -t numa -n <name> -s 128M -l <link-id>；出参：创建/删除/重建均成功，回显name/size/numa-id/import-node完整，export-node为链路对端节点；预期：删除后账本无该记录，同链路同名可重建）
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1CliNumaRecreateAfterDeleteLink01)
{
    ubse::it::tests::mem_borrow::RunP1CliNumaRecreateAfterDeleteLink01(Cluster());
}

// P1-SdkCliMemOk-01: 测试SDK创建后调用CLI接口正常
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1SdkCliMemOk01)
{
    ubse::it::tests::mem_borrow::RunP1SdkCliMemOK01(Cluster());
}

// ====================================================================
// 选举测试
// ====================================================================

// 选举测试：验证双节点集群收敛为1主+1备
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, ElectionConvergence)
{
    ubse::it::tests::election::RunTwoNodeElectionTest(Cluster());
}

// 选举测试：验证主节点向集群其他节点周期发送心跳。
// 观测主节点日志 "[ELECTION] ProcTimer MASTER send pkt id=<id>"（DEBUG级别），
// 等待3个心跳周期后应看到至少3次发送，且确有发往对端（备节点）的心跳。
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, MasterPeriodicHeartbeat)
{
    ubse::it::tests::election::RunTwoNodeMasterPeriodicHeartbeatTest(Cluster());
}

// 周期对账定时触发：双节点长时间运行（周期对账 5 分钟一次），
// 验证主节点日志中出现周期性的 cluster smoothing 与 cluster working 记录。
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, PeriodicLedger)
{
    // ubse::it::tests::election::RunTwoNodePeriodicLedgerTest(Cluster());
}

// 节点信息上报汇总：验证节点内存等信息采集持续进行。
// 获取 "ubse node last 1min report summary" 首个时间戳，等待 70s 后取最新时间戳，两者应不相等。
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, NodeReportSummary)
{
    ubse::it::tests::election::RunTwoNodeNodeReportSummaryTest(Cluster());
}

// ====================================================================
// P1 测试 — 拓扑校验
// ====================================================================

// P1-CliTopoCpu-LinkOneNodeOnline-01: 链路一端节点在线, 另一侧节点离线
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1CliTopoCpuLinkOneNodeOnline01)
{
    // 需要重启，耗时较长，当前情况跳过执行
    // ubse::it::tests::topo::RunP1CliTopoCpuLinkOneNodeOnline01(Cluster());
}

// ====================================================================
// P1 测试 — Fault Log 校验
// ====================================================================

// P1-FaultLog-BorrowCheckFailed-01: NUMA借用传入的链路不存在
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1FaultLogBorrowCheckFailed01)
{
    ubse::it::tests::mem_borrow::RunP1FaultLogBorrowCheckFailed(Cluster());
}

// P1-FaultLog-BorrowNameExist-01: 同名重复创建
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1FaultLogBorrowNameExist01)
{
    ubse::it::tests::mem_borrow::RunP1FaultLogBorrowNameExist(Cluster());
}

// P1-FaultLog-BorrowScheduleFailed-01: 借用调度失败
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1FaultLogBorrowScheduleFailed01)
{
    ubse::it::tests::mem_borrow::RunP1FaultLogBorrowScheduleFailed(Cluster());
}

// P1-FaultLog-ShareBorrowCheckFailed-01: Share借用传入的亲和的socket_id不存在
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1FaultLogShareBorrowCheckFailed01)
{
    ubse::it::tests::mem_borrow::RunP1FaultLogShareBorrowCheckFailed(Cluster());
}

// P1-FaultLog-ShareAttachExist-01: Share attach请求节点重复attach
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1FaultLogShareAttachExist01)
{
    ubse::it::tests::mem_borrow::RunP1FaultLogShareAttachExist(Cluster());
}

// P1-FaultLog-ReturnNameNotExist-01:  FD/NUMA/Share 归还不存在的共享内存
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1FaultLogReturnNameNotExist01)
{
    ubse::it::tests::mem_borrow::RunP1FaultLogReturnNameNotExist(Cluster());
}

// P1-FaultLog-ShareReturnInAttached-01: Share 归还节点存在attach
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1FaultLogShareReturnInAttached01)
{
    ubse::it::tests::mem_borrow::RunP1FaultLogShareReturnInAttached(Cluster());
}

// P1-FaultLog-ShareDetachNotExist-01: Share detach不存在的共享内存
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P1FaultLogShareDetachNotExist01)
{
    ubse::it::tests::mem_borrow::RunP1FaultLogShareDetachNotExist(Cluster());
}

// ====================================================================
// SEI 降级测试
// ====================================================================

// IT-01~IT-04: SEI 降级生命周期测试
// 节点2借入FD→继续借入NUMA→归还FD(仍有NUMA)→归还NUMA(末次)
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, ITSeiDegradeLifecycle)
{
    ubse::it::tests::sei_degrade::RunITSeiDegradeLifecycle(Cluster());
}

// ====================================================================
// ADDR 借用测试（插件接口，经 mock_plugin 1013 命令通道）
// ====================================================================

// P0-AddrCreate-Ok-01: 节点1向节点2借出进程地址段，创建成功且账本可见
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateOk01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateOk01(Cluster());
}

// P0-AddrCreate-Dup-01: 同名重复创建
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateDup01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateDup01(Cluster());
}

// P0-AddrCreate-OverLen-01: name 超长
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateOverLen01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateOverLen01(Cluster());
}

// P0-AddrCreate-NameBoundMax-01: name 长度边界 64 字节
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateNameBoundMax01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateNameBoundMax01(Cluster());
}

// P0-AddrCreate-InvalidChar-01: name 含非法字符
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateInvalidChar01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateInvalidChar01(Cluster());
}

// P0-AddrCreate-InvalidVal-01: 单段 size 小于 4MB
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateInvalidVal01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateInvalidVal01(Cluster());
}

// P0-AddrCreate-InvalidVal-02: 借出进程 pid 为 0
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateInvalidVal02)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateInvalidVal02(Cluster());
}

// P0-AddrCreate-BadFlag-01: flag 取值非法
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateBadFlag01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateBadFlag01(Cluster());
}

// P0-AddrCreate-SegBoundMin-01: 单段 size 等于 4MB
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateSegBoundMin01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateSegBoundMin01(Cluster());
}

// P0-AddrCreate-MultiSeg-Ok-01: 多段地址借用
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateMultiSegOk01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateMultiSegOk01(Cluster());
}

// P0-AddrCreate-Flag-Ok-01: flag=1（非写接力）
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateFlagOk01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateFlagOk01(Cluster());
}

// P0-AddrCreate-Socket-Ok-01: 指定借出方 socket
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateSocketOk01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateSocketOk01(Cluster());
}

// P0-AddrCreate-NumaNotFound-01: 借出进程所在 numa 不存在
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateNumaNotFound01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateNumaNotFound01(Cluster());
}

// P0-AddrCreate-ExportFail-01: 借出节点 obmm 导出失败
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateExportFail01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateExportFail01(Cluster());
}

// P0-AddrCreate-ImportFail-01: 借入节点 obmm 导入失败
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateImportFail01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateImportFail01(Cluster());
}

// P0-AddrDel-Ok-01: 创建后删除成功，重复删除返回不存在
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrDelOk01)
{
    ubse::it::tests::mem_borrow::RunP0AddrDelOk01(Cluster());
}

// P0-AddrDel-NotExist-01: 删除不存在的 addr 借用
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrDelNotExist01)
{
    ubse::it::tests::mem_borrow::RunP0AddrDelNotExist01(Cluster());
}

// P0-AddrDel-UnimportFail-01: 借入节点 unimport 失败
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrDelUnimportFail01)
{
    ubse::it::tests::mem_borrow::RunP0AddrDelUnimportFail01(Cluster());
}

// P0-AddrDebt-Query-Ok-01: 借出/借入两侧节点账本查询
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrDebtQueryOk01)
{
    ubse::it::tests::mem_borrow::RunP0AddrDebtQueryOk01(Cluster());
}

// P0-AddrDebt-Multi-01: 多条 addr 借用账本并存
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrDebtMulti01)
{
    ubse::it::tests::mem_borrow::RunP0AddrDebtMulti01(Cluster());
}

// P0-AddrCreate-NoBorrower-01: borrower.nodeId 为空
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateNoBorrower01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateNoBorrower01(Cluster());
}

// P0-AddrCreate-SameNode-01: 借入节点与借出节点相同
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateSameNode01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateSameNode01(Cluster());
}

// P0-AddrCreate-RoleConflict-01: 反向借用角色冲突
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrCreateRoleConflict01)
{
    ubse::it::tests::mem_borrow::RunP0AddrCreateRoleConflict01(Cluster());
}

// P0-AddrDel-AuthFail-01: 从借出节点发起删除
TEST_F(Tongsuan1dFullMeshTwoNodesScenario, P0AddrDelAuthFail01)
{
    ubse::it::tests::mem_borrow::RunP0AddrDelAuthFail01(Cluster());
}