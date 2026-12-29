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

#ifndef IT_MEM_BORROW_CASES_H
#define IT_MEM_BORROW_CASES_H

#include "it_cluster.h"
#include "mem_borrow_p1_cases.h"

#include <string>
#include <vector>

namespace ubse::it::tests::mem_borrow {

// CLI查询节点内存状态测试：调用check memory命令，验证返回包含两个节点的状态信息
void RunP0CliCheckMemOk01(ubse::it::infra::ItCluster& cluster);

// 内存状态巡检（节点启停联动）：双节点均启动时节点2状态ok；停止节点2后变nok；恢复后恢复ok
void RunMemCheckStatusChangeTest(ubse::it::infra::ItCluster& cluster);

// CLI节点借入汇总查询测试
void RunP0CliNodeBorrowOk01(ubse::it::infra::ItCluster& cluster);

// CLI节点借出汇总查询测试
void RunP0CliNodeLendOk01(ubse::it::infra::ItCluster& cluster);

// CLI内存操作测试（短选项）：使用短选项创建→查询borrow_detail→删除NUMA内存
void RunP0CliCreateNumaOk01(ubse::it::infra::ItCluster& cluster);

// CLI内存操作测试（指定链路）：四节点场景，指定链路创建NUMA，精确校验export-node
void RunP0CliCreateNumaLinkIdOk01(ubse::it::infra::ItCluster& cluster);

// CLI内存类型过滤查询测试：创建NUMA/FD/SHARE三种类型内存，按类型和名称查询借用详情，验证完整生命周期
void RunP0CliBorrowDetailOk01(ubse::it::infra::ItCluster& cluster);

// CLI NUMA状态查询测试：查询NUMA状态（基本查询和显示所有大页），验证输出格式
void RunP0CliNumaStatusOk01(ubse::it::infra::ItCluster& cluster);

// CLI内存配置查询测试：查询内存配置信息，验证输出格式
void RunP0CliMemConfigOk01(ubse::it::infra::ItCluster& cluster);

// CLI isLender配置查询测试（false场景）：双节点，节点2配置isLender=false，
// 在master节点查询 display memory -t config，校验节点2为false、节点1为true
void RunP0CliMemConfigLenderFalse01(ubse::it::infra::ItCluster& cluster);

// CLI isLender配置查询测试（true场景）：双节点，节点2配置isLender=true，
// 在master节点查询 display memory -t config，校验节点2为true、节点1为true
void RunP0CliMemConfigLenderTrue01(ubse::it::infra::ItCluster& cluster);

// CLI指定链路创建NUMA测试（三节点单一借出节点）：节点1/2 isLender=false，节点3 isLender=true，
// 节点1指定到节点3的链路创建NUMA，通过borrow_detail校验借出节点（lend_node）为节点3
void RunP0CliCreateNumaOneLenderLink01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_fd_create ====================
void RunP0FdCreateOk01(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateOverLen01(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateInvalidChar01(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateInvalidVal01(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateInvalidVal02(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateDup01(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateNullPtr01(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateBoundMin01(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateBoundMax01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_fd_create_with_lender ====================
void RunP0FdCreateLenderOk01(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateLenderNullPtr01(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateLenderOverLen01(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateLenderInvalidVal01(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateLenderInvalidVal02(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateLenderNullPtr02(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateLenderBadParam01(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateLenderDup01(ubse::it::infra::ItCluster& cluster);
// 四节点边界主机名场景：节点1/2分别指定节点3/4（provider）创建FD内存成功
void RunP0FdCreateLenderBoundaryHostname01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_fd_create_with_candidate ====================
void RunP0FdCreateCandidateOk01(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateCandidateOverLen01(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateCandidateInvalidVal01(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateCandidateInvalidVal02(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateCandidateNullPtr01(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateCandidateBadParam01(ubse::it::infra::ItCluster& cluster);
void RunP0FdCreateCandidateDup01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_fd_permission ====================
void RunP0FdPermChangeOk01(ubse::it::infra::ItCluster& cluster);
void RunP0FdPermNotExist01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_fd_get ====================
void RunP0FdGetOk01(ubse::it::infra::ItCluster& cluster);
void RunP0FdGetNotExist01(ubse::it::infra::ItCluster& cluster);
void RunP0FdGetNullPtr01(ubse::it::infra::ItCluster& cluster);
void RunP0FdGetOverLen01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_fd_list ====================
void RunP0FdListOk01(ubse::it::infra::ItCluster& cluster);
void RunP0FdListNullPtr01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_fd_delete ====================
void RunP0FdDelOk01(ubse::it::infra::ItCluster& cluster);
void RunP0FdDelNotExist01(ubse::it::infra::ItCluster& cluster);
void RunP0FdDelDup01(ubse::it::infra::ItCluster& cluster);
void RunP0FdDelOverLen01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_fd_get_memid_by_import ====================
void RunP0FdMemidByImportOk01(ubse::it::infra::ItCluster& cluster);
void RunP0FdMemidByImportNotExist01(ubse::it::infra::ItCluster& cluster);
void RunP0FdMemidByImportOverLen01(ubse::it::infra::ItCluster& cluster);
void RunP0FdMemidByImportNotExistMemId01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_fd_fault_register ====================
void RunP0FdFaultRegNullPtr01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_numastat_get ====================
void RunP0NumaStatGetFld01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaStatGetNotExist01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaStatGetNullPtr01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_numa_create ====================
void RunP0NumaCreateOk01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateOverLen01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateInvalidChar01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateInvalidVal01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateDup01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateNullPtr01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateBoundMin01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateBoundMax01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_numa_create_with_lender ====================
void RunP0NumaCreateLenderOk01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateLenderOverLen01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateLenderInvalidVal01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateLenderNullPtr01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateLenderNullPtr02(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateLenderBadParam01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateLenderDup01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateLenderBoundMax01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_numa_create_with_candidate ====================
void RunP0NumaCreateCandidateOk01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateCandidateOverLen01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateCandidateInvalidVal01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateCandidateNullPtr01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateCandidateBadParam01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaCreateCandidateDup01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_numa_get ====================
void RunP0NumaGetOk01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaGetNotExist01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaGetNullPtr01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaGetOverLen01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_numa_list ====================
void RunP0NumaListOk01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaListNullPtr01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_numa_delete ====================
void RunP0NumaDelOk01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaDelNotExist01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaDelDup01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaDelOverLen01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_numa_get_memid_by_import ====================
void RunP0NumaMemidByImportNotExist01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaMemidByImportOverLen01(ubse::it::infra::ItCluster& cluster);
void RunP0NumaMemidByImportNotExistMemId01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_numa_fault_register ====================
void RunP0NumaFaultRegNullPtr01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_shm_create ====================
void RunP0ShmCreateOk01(ubse::it::infra::ItCluster& cluster, const std::vector<std::string>& regionNodeIds);
void RunP0ShmCreateSingleNodeOk01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateWithProviderOk01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateOverLen01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateInvalidChar01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateInvalidVal01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateDup01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateInvalidVal02(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateNullPtr01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateBoundMin01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateBoundMax01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateUsrInfoOk01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_shm_create_with_affinity ====================
void RunP0ShmCreateAffinityOk01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateAffinityOverLen01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateAffinityInvalidVal01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateAffinityNullPtr01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateAffinityBadParam01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateAffinityDup01(ubse::it::infra::ItCluster& cluster);
// P0-ShmCreateAffinityAttach-Ok-01: 双节点，亲和创建+指定provider={2}创建128MB共享内存+节点1映射成功
void RunP0ShmCreateAffinityAttachOk01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_shm_create_with_lender ====================
void RunP0ShmCreateLenderOk01(ubse::it::infra::ItCluster& cluster, const std::vector<std::string>& regionNodeIds);
void RunP0ShmCreateLenderOverLen01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateLenderInvalidVal01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateLenderNullPtr01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateLenderBadParam01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmCreateLenderDup01(ubse::it::infra::ItCluster& cluster);
// P0-ShmCreateLender-SocketPort-Ok-01: 指定借出节点socket_id+port_id创建共享内存
void RunP0ShmCreateLenderSocketPortOk01(ubse::it::infra::ItCluster& cluster);
// P0-ShmCreateLender-NumaPort-Ok-01: 指定借出节点numa_id+port_id创建共享内存
void RunP0ShmCreateLenderNumaPortOk01(ubse::it::infra::ItCluster& cluster);
// P0-ShmCreateLender-SocketNuma-Ok-01: 指定借出节点socket_id+numa_id创建共享内存
void RunP0ShmCreateLenderSocketNumaOk01(ubse::it::infra::ItCluster& cluster);
// P0-ShmCreateLender-UsrInfo-Ok-01: 以空值(全0)/空串/"TESTTESTTEST"三种usr_info创建SHM，shm_get校验usr_info回显一致
void RunP0ShmCreateLenderUsrInfoOk01(ubse::it::infra::ItCluster& cluster);
// P0-ShmCreateLender-AllNodes-Ok-01: 四节点依次指定节点1/2/3/4作为借出节点创建4个共享内存，校验mem_size与export_node
void RunP0ShmCreateLenderAllNodesOk01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_shm_attach ====================
void RunP0ShmAttachOk01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmAttachNotReady01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmAttachDup01(ubse::it::infra::ItCluster& cluster);

// P0-ShmAttach-BoundMax-01: name=64字节边界，节点1/2均attach校验出参，shm_get校验整体账本
void RunP0ShmAttachBoundMax01(ubse::it::infra::ItCluster& cluster);

// P0-ShmCreateAttach-Ok-01: 双节点创建1024M共享内存，节点1映射成功
void RunP0ShmCreateAttachOk01(ubse::it::infra::ItCluster& cluster);
void RunShmMigrateLedger(ubse::it::infra::ItCluster& cluster, bool targetAttached, bool failBegin = false);

// 迁移主备切换续跑：迁移进行中 kill 旧主，新主对账后自动续跑迁移会话
void RunShmMigrateResumeAfterMasterSwitch(ubse::it::infra::ItCluster& cluster);
// 续跑窗口内 migrate_get 进度可见：migrated_memids 只增不减
void RunShmMigrateResumeGetProgressDuringRecovery(ubse::it::infra::ItCluster& cluster);
// 旧主降级为备后不再应答迁移会话，新主独占迁移控制权
void RunShmMigrateOldMasterBackAsStandbyNotAnswer(ubse::it::infra::ItCluster& cluster);
// 续跑不重拷贝已提交前缀：新主对账后从已提交水位继续拷贝
void RunShmMigrateResumeWithCommittedPrefix(ubse::it::infra::ItCluster& cluster);
// 迁移源节点被 kill 后新主续跑迁移
void RunShmMigrateResumeAfterKillSourceNode(ubse::it::infra::ItCluster& cluster);
// 迁移参与者离线时新主延迟登记迁移会话，节点回归后再续跑
void RunShmMigrateResumeDeferredWhenParticipantOffline(ubse::it::infra::ItCluster& cluster);
// 续跑失败保留：恢复窗口注入目标switch_end失败，续跑收敛FAILED且已提交块保留、账本ABNORMAL
void RunShmMigrateResumeFailRollback(ubse::it::infra::ItCluster& cluster);
// 恢复窗口取消：kill旧主异步重启，窗口内发起migrate_cancel，会话收敛任一终态不残留
void RunShmMigrateResumeCancelInWindow(ubse::it::infra::ItCluster& cluster);
// 续跑完成后可对同一段共享内存再次发起迁移
void RunShmMigrateReMigrateAfterResume(ubse::it::infra::ItCluster& cluster);
// 多块迁移中 kill 主后新主续跑，逐块推进直至完成
void RunShmMigrateResumeMultiblockMasterRestart(ubse::it::infra::ItCluster& cluster);
// 新主恢复窗口拦截：migrate_get 返回 MASTER_NOT_READY 而非 NOT_EXIST
void RunShmMigrateGetNoNotExistDuringMasterSwitch(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_shm_get ====================
void RunP0ShmGetNotExist01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmGetNullPtr01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmGetOverLen01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_shm_list ====================
void RunP0ShmListOk01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmListNullPtr01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmListOverLen01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_shm_detach ====================
void RunP0ShmDetachOk01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmDetachNotReady01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_shm_delete ====================
void RunP0ShmDelOk01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmDelNotExist01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmDelDup01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmDelOverLen01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_shm_fault_register ====================
void RunP0ShmFaultRegNullPtr01(ubse::it::infra::ItCluster& cluster);

// ==================== ubs_mem_shm_get_memid_by_import ====================
void RunP0ShmMemidByImportOk01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmMemidByImportNotExist01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmMemidByImportOverLen01(ubse::it::infra::ItCluster& cluster);
void RunP0ShmMemidByImportNotExistMemId01(ubse::it::infra::ItCluster& cluster);

// ==================== CLI P0 用例 ====================

// P0-CliCreateNuma-InvalidChar-01: CLI create numa with illegal name
void RunP0CliCreateNumaInvalidChar01(ubse::it::infra::ItCluster& cluster);

// P0-CliCreateNuma-Dup-01: CLI create numa twice, second fails
void RunP0CliCreateNumaDup01(ubse::it::infra::ItCluster& cluster);

// P0-CliCreateFd-Ok-01: CLI create fd success
void RunP0CliCreateFdOk01(ubse::it::infra::ItCluster& cluster);

// P0-CliCreateFd-InvalidVal-01: CLI create fd with size=0
void RunP0CliCreateFdInvalidVal01(ubse::it::infra::ItCluster& cluster);

// P0-CliFd-LongOption-01: CLI create/delete fd with long option
void RunP0CliFdLongOption01(ubse::it::infra::ItCluster& cluster);

// P0-CliCreateShare-Ok-01: CLI create share success
void RunP0CliCreateShareOk01(ubse::it::infra::ItCluster& cluster);

// P0-CliCreateShare-OverLen-01: CLI create share with name too long
void RunP0CliCreateShareOverLen01(ubse::it::infra::ItCluster& cluster);

// P0-CliShare-LongOption-01: CLI create/attach/detach/delete share with long option
void RunP0CliShareLongOption01(ubse::it::infra::ItCluster& cluster);

// P0-CliCreateShare-NameLen64-Ok-01: CLI create share name=64 chars, 4M
void RunP0CliCreateShareNameLen64Ok01(ubse::it::infra::ItCluster& cluster);

// P0-CliDelMem-Ok-01: CLI delete numa/fd/share 成功
void RunP0CliDelMemOk01(ubse::it::infra::ItCluster& cluster);

// P0-CliDelMem-NotExist-01: CLI delete 不存在
void RunP0CliDelMemNotExist01(ubse::it::infra::ItCluster& cluster);

// P0-CliDelMem-Dup-01: CLI delete 重复删除
void RunP0CliDelMemDup01(ubse::it::infra::ItCluster& cluster);

// P0-CliDelMem-OverLen-01: CLI delete name超长
void RunP0CliDelMemOverLen01(ubse::it::infra::ItCluster& cluster);

// P0-CliDelAddr-NotExist-01: CLI delete addr 不存在
void RunP0CliDelAddrNotExist01(ubse::it::infra::ItCluster& cluster);

// P0-CliAttachMem-NotReady-01: CLI attach non-existent shared memory
void RunP0CliAttachMemNotReady01(ubse::it::infra::ItCluster& cluster);

// P0-CliAttachMem-Ok-01: CLI attach 成功
void RunP0CliAttachMemOk01(ubse::it::infra::ItCluster& cluster);

// P0-CliAttachMem-Dup-01: CLI attach 重复
void RunP0CliAttachMemDup01(ubse::it::infra::ItCluster& cluster);

// P0-CliAttachMem-OverLen-01: CLI attach name超长
void RunP0CliAttachMemOverLen01(ubse::it::infra::ItCluster& cluster);

// P0-CliDetachMem-NotReady-01: CLI detach non-attached memory
void RunP0CliDetachMemNotReady01(ubse::it::infra::ItCluster& cluster);

// P0-CliDetachMem-Ok-01: CLI detach 成功
void RunP0CliDetachMemOk01(ubse::it::infra::ItCluster& cluster);

// P0-CliDetachMem-OverLen-01: CLI detach name超长
void RunP0CliDetachMemOverLen01(ubse::it::infra::ItCluster& cluster);

// ==================== ADDR 借用（插件接口，经 mock_plugin 1013 命令通道） ====================

// P0-AddrCreate-Ok-01: 节点1向节点2借出进程地址段，创建成功且账本可见，删除后账本清空
void RunP0AddrCreateOk01(ubse::it::infra::ItCluster& cluster);

// P0-AddrCreate-Dup-01: 同名重复创建应返回已存在
void RunP0AddrCreateDup01(ubse::it::infra::ItCluster& cluster);

// P0-AddrCreate-OverLen-01: name 超长（65 字节）应参数非法
void RunP0AddrCreateOverLen01(ubse::it::infra::ItCluster& cluster);

// P0-AddrCreate-NameBoundMax-01: name 长度边界（64 字节）创建成功
void RunP0AddrCreateNameBoundMax01(ubse::it::infra::ItCluster& cluster);

// P0-AddrCreate-InvalidChar-01: name 含非法字符应参数非法
void RunP0AddrCreateInvalidChar01(ubse::it::infra::ItCluster& cluster);

// P0-AddrCreate-InvalidVal-01: 单段 size 小于 4MB 应参数非法
void RunP0AddrCreateInvalidVal01(ubse::it::infra::ItCluster& cluster);

// P0-AddrCreate-InvalidVal-02: 借出进程 pid 为 0 应参数非法
void RunP0AddrCreateInvalidVal02(ubse::it::infra::ItCluster& cluster);

// P0-AddrCreate-BadFlag-01: flag 取值非法应创建失败
void RunP0AddrCreateBadFlag01(ubse::it::infra::ItCluster& cluster);

// P0-AddrCreate-SegBoundMin-01: 单段 size 等于 4MB 边界创建成功
void RunP0AddrCreateSegBoundMin01(ubse::it::infra::ItCluster& cluster);

// P0-AddrCreate-MultiSeg-Ok-01: 多段地址借用创建成功，账本大小为各段之和
void RunP0AddrCreateMultiSegOk01(ubse::it::infra::ItCluster& cluster);

// P0-AddrCreate-Flag-Ok-01: flag=1（非写接力）创建成功
void RunP0AddrCreateFlagOk01(ubse::it::infra::ItCluster& cluster);

// P0-AddrCreate-Socket-Ok-01: 指定借出方 socket 创建成功
void RunP0AddrCreateSocketOk01(ubse::it::infra::ItCluster& cluster);

// P0-AddrCreate-NumaNotFound-01: 借出进程所在 numa 不存在应返回内部错误
void RunP0AddrCreateNumaNotFound01(ubse::it::infra::ItCluster& cluster);

// P0-AddrCreate-ExportFail-01: 借出节点 obmm 导出失败应创建失败且无账本残留
void RunP0AddrCreateExportFail01(ubse::it::infra::ItCluster& cluster);

// P0-AddrCreate-ImportFail-01: 借入节点 obmm 导入失败应创建失败且无账本残留
void RunP0AddrCreateImportFail01(ubse::it::infra::ItCluster& cluster);

// P0-AddrDel-Ok-01: 创建后删除成功，重复删除应返回不存在
void RunP0AddrDelOk01(ubse::it::infra::ItCluster& cluster);

// P0-AddrDel-NotExist-01: 删除不存在的 addr 借用应返回不存在
void RunP0AddrDelNotExist01(ubse::it::infra::ItCluster& cluster);

// P0-AddrDel-UnimportFail-01: 借入节点 unimport 失败应删除失败
void RunP0AddrDelUnimportFail01(ubse::it::infra::ItCluster& cluster);

// P0-AddrDebt-Query-Ok-01: 借出/借入两侧节点均可查询到同一条 addr 账本
void RunP0AddrDebtQueryOk01(ubse::it::infra::ItCluster& cluster);

// P0-AddrDebt-Multi-01: 多条 addr 借用账本并存，删除后逐条清空
void RunP0AddrDebtMulti01(ubse::it::infra::ItCluster& cluster);

// P0-AddrCreate-NoBorrower-01: borrower.nodeId 为空应参数非法
void RunP0AddrCreateNoBorrower01(ubse::it::infra::ItCluster& cluster);

// P0-AddrCreate-SameNode-01: 借入节点与借出节点相同应调度失败
void RunP0AddrCreateSameNode01(ubse::it::infra::ItCluster& cluster);

// P0-AddrCreate-RoleConflict-01: 借入节点已作为借出方时反向借用应调度失败
void RunP0AddrCreateRoleConflict01(ubse::it::infra::ItCluster& cluster);

// P0-AddrDel-AuthFail-01: 从借出节点发起删除应鉴权失败
void RunP0AddrDelAuthFail01(ubse::it::infra::ItCluster& cluster);

} // namespace ubse::it::tests::mem_borrow

#endif // IT_MEM_BORROW_CASES_H
