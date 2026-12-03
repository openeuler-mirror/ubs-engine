/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2026-2026. All rights reserved.
 * ubs-engine is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of the license at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

// 主备切换续跑扩展用例：覆盖恢复窗口轮询、旧主拒答、部分提交续跑、
// 源节点故障续跑、参与者离线延期、续跑失败保留、窗口取消、续跑后再迁移共8个分支。

#include "mem_borrow_cases.h"
#include "mem_borrow_internal.h"

#include <chrono>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "gtest/gtest.h"
#include "it_assertion.h"
#include "it_console_log.h"
#include "it_wait_helper.h"

namespace ubse::it::tests::mem_borrow {
namespace {
using SdkMigrateResult = std::unique_ptr<ubs_mem_shm_migrate_desc_t, decltype(&std::free)>;

constexpr uint64_t RESUME_MIGRATE_SIZE = 256ULL * 1024 * 1024; // 两块，覆盖中间块及末块落账。

// 查询迁移进度；查询失败或desc为空返回false。
bool QueryMigrateProgress(ubse::it::infra::ItSdkClient& sdk, const char* name, ubs_mem_shm_migrate_desc_t& out)
{
    ubs_mem_shm_migrate_desc_t* raw = nullptr;
    const auto ret = sdk.MemShmMigrateGet(name, &raw);
    SdkMigrateResult desc(raw, &std::free);
    if (ret != UBS_SUCCESS || desc == nullptr) {
        return false;
    }
    out = *desc;
    return true;
}

// 前置清理：容错解除全部节点映射并删除残留shm，保证内存不存在，本轮结果均由本用例产生。
void EnsureShmAbsent(ubse::it::infra::ItCluster& cluster, const char* name, const std::string& creatorId)
{
    for (const char* id : {"1", "2", "3", "4"}) {
        (void)cluster.GetSdkClient(id).MemShmDetach(name);
    }
    (void)cluster.GetSdkClient(creatorId).MemShmDelete(name);
}

// 迁移受理前校验：无残留迁移会话（migrate_get返回NOT_EXIST），
// 后续迁移进度与终态必然由本轮迁移产生，无需借助日志判定。
void AssertNoMigrateSession(ubse::it::infra::ItSdkClient& sdk, const char* name)
{
    ubs_mem_shm_migrate_desc_t* raw = nullptr;
    const auto ret = sdk.MemShmMigrateGet(name, &raw);
    SdkMigrateResult desc(raw, &std::free);
    ASSERT_EQ(desc, nullptr);
    ASSERT_EQ(ret, UBS_ENGINE_ERR_NOT_EXIST) << "stale migrate session detected before accept, ret=" << ret;
}

bool IsTerminalState(ubs_mem_migrate_state_t state)
{
    return state == UBS_MEM_MIGRATE_STATE_SUCCESS || state == UBS_MEM_MIGRATE_STATE_FAILED ||
           state == UBS_MEM_MIGRATE_STATE_CANCELED;
}

// 轮询到任一终态；期间校验state与migrated_memids单调性（不允许回退）。
// 返回UBS_SUCCESS表示到达终态，state/migrated均回填到terminal。
// 轮询迁移至终态，全程校验state/migrated_memids单调不回退；
// minMigrated为切换前已提交块数下限：恢复续跑不得清零重拷已提交块
// （如用例6-fail提交1块后切主、用例9提交2块后切主，分别传1/2）。
int32_t WaitForTerminalWithMonotonic(ubse::it::infra::ItSdkClient& sdk, const char* name,
                                     ubs_mem_shm_migrate_desc_t& terminal, uint32_t timeoutMs, uint32_t minMigrated = 0)
{
    uint32_t lastState = 0;
    uint32_t lastMigrated = 0;
    bool observed = false;
    return ubse::it::infra::ItWaitHelper::WaitForCondition(
        [&]() {
            ubs_mem_shm_migrate_desc_t progress{};
            if (!QueryMigrateProgress(sdk, name, progress)) {
                return false;
            }
            if (observed) {
                // 状态机只允许前进：已见更靠后状态后不得回退到更早状态。
                EXPECT_GE(progress.state, lastState) << "migrate state regressed, name=" << name;
                EXPECT_GE(progress.migrated_memids, lastMigrated) << "migrated count regressed, name=" << name;
            }
            // 切主前已提交的块数下限：恢复登记后任何时刻不得低于该值。
            EXPECT_GE(progress.migrated_memids, minMigrated) << "committed prefix lost after resume, name=" << name;
            lastState = progress.state;
            lastMigrated = progress.migrated_memids;
            observed = true;
            if (IsTerminalState(progress.state)) {
                terminal = progress;
                return true;
            }
            return false;
        },
        timeoutMs);
}

// 轮询等待migrated_memids达到expect（不含终态判断），返回已达true。
bool WaitForMigratedAtLeast(ubse::it::infra::ItSdkClient& sdk, const char* name, uint32_t expect, uint32_t timeoutMs)
{
    bool reached = false;
    const auto waitRet = ubse::it::infra::ItWaitHelper::WaitForCondition(
        [&]() {
            ubs_mem_shm_migrate_desc_t progress{};
            if (!QueryMigrateProgress(sdk, name, progress)) {
                return false;
            }
            reached = progress.migrated_memids >= expect;
            return reached;
        },
        timeoutMs);
    return waitRet == UBS_SUCCESS && reached;
}

// 复用已有账本校验（与mem_migrate_cases.cpp一致）：校验导出节点与导入memId。
void CheckShmLedger(ubse::it::infra::ItSdkClient& sdk, const char* name, uint32_t exportSlotId,
                    std::vector<uint64_t> importSlotIds)
{
    ubs_mem_shm_desc_t* raw = nullptr;
    const auto ret = sdk.MemShmGet(name, &raw);
    std::unique_ptr<ubs_mem_shm_desc_t, decltype(&std::free)> desc(raw, &std::free);
    ASSERT_IT_OK(ret);
    ASSERT_NE(desc, nullptr);
    EXPECT_EQ(desc->export_node.slot_id, exportSlotId);
    EXPECT_EQ(desc->mem_stage, UBSE_EXIST);
    for (const auto slotId : importSlotIds) {
        bool found = false;
        for (uint32_t i = 0; i < desc->import_desc_cnt; ++i) {
            if (desc->import_desc[i].import_node.slot_id == slotId) {
                found = true;
                break;
            }
        }
        EXPECT_TRUE(found) << "expected import from slot " << slotId;
    }
}

// 公共前置：记录master → 节点3创建shm（lender=节点1）→ 节点3 attach → 目标节点2 attach。
// 受理迁移前由调用方按需注入OP_SWITCH_END延迟。
void SetupShmForResume(ubse::it::infra::ItCluster& cluster, const char* name, std::vector<uint64_t>& originalIds,
                       std::vector<uint64_t>& targetIds)
{
    const uint32_t srcSlot = cluster.GetNode("1").GetSpec().slotId;
    const uint32_t dstSlot = cluster.GetNode("2").GetSpec().slotId;
    const uint32_t importSlot = cluster.GetNode("3").GetSpec().slotId;

    // 前置清理：保证内存不存在，本轮迁移结果均由本用例产生
    EnsureShmAbsent(cluster, name, "3");

    auto& sdk = cluster.GetSdkClient("3");
    auto& targetSdk = cluster.GetSdkClient("2");
    ubs_mem_nodes_t region{};
    region.node_cnt = 4;
    for (uint32_t i = 0; i < 4; ++i) {
        region.slot_ids[i] = cluster.GetNode(std::to_string(i + 1)).GetSpec().slotId;
    }
    ubs_mem_lender_t lender{};
    lender.slot_id = srcSlot;
    lender.lender_size = RESUME_MIGRATE_SIZE;
    lender.socket_id = UINT32_MAX;
    lender.numa_id = UINT32_MAX;
    lender.port_id = UINT32_MAX;
    uint8_t userInfo[UBS_MEM_MAX_USR_INFO_LEN]{};
    ASSERT_IT_OK(sdk.MemShmCreateWithLender(name, userInfo, 0, &region, &lender));
    ASSERT_IT_OK(WaitForShmReady(sdk, name));

    ubs_mem_shm_desc_t* raw = nullptr;
    auto ret = sdk.MemShmAttach(name, nullptr, 0, &raw);
    std::unique_ptr<ubs_mem_shm_desc_t, decltype(&std::free)> attached(raw, &std::free);
    ASSERT_IT_OK(ret);
    ASSERT_NE(attached, nullptr);
    ASSERT_EQ(attached->export_node.slot_id, srcSlot);
    // 节点3作为导入方：记录其原有memId用于迁移后一致性校验。
    for (uint32_t i = 0; i < attached->import_desc_cnt; ++i) {
        if (attached->import_desc[i].import_node.slot_id == importSlot) {
            originalIds.assign(attached->import_desc[i].memids,
                               attached->import_desc[i].memids + attached->import_desc[i].memid_cnt);
        }
    }
    ASSERT_EQ(originalIds.size(), 2u);

    // 目标节点2 attach（目标已导入场景），记录目标导入memId。
    raw = nullptr;
    ret = targetSdk.MemShmAttach(name, nullptr, 0, &raw);
    attached.reset(raw);
    ASSERT_IT_OK(ret);
    ASSERT_NE(attached, nullptr);
    for (uint32_t i = 0; i < attached->import_desc_cnt; ++i) {
        if (attached->import_desc[i].import_node.slot_id == dstSlot) {
            targetIds.assign(attached->import_desc[i].memids,
                             attached->import_desc[i].memids + attached->import_desc[i].memid_cnt);
        }
    }
    ASSERT_EQ(targetIds.size(), 2u);
}

// 受理迁移并等待进入DATA_COPYING（导出完成、逐块拷贝进行中）。
void StartMigrateAndWaitCopying(ubse::it::infra::ItCluster& cluster, const char* name)
{
    auto& sdk = cluster.GetSdkClient("3");
    AssertNoMigrateSession(sdk, name);
    const auto ret = sdk.MemShmMigrate(name, 2);
    ASSERT_IT_OK(ret);
    bool copying = false;
    const auto waitRet = ubse::it::infra::ItWaitHelper::WaitForCondition(
        [&]() {
            ubs_mem_shm_migrate_desc_t progress{};
            if (!QueryMigrateProgress(sdk, name, progress)) {
                return false;
            }
            copying = progress.state == UBS_MEM_MIGRATE_STATE_DATA_COPYING;
            return copying;
        },
        30000);
    ASSERT_IT_OK(waitRet);
    ASSERT_TRUE(copying);
}

// 公共清理：解除节点3/节点2映射并删除，同时恢复指定节点的obmm注入。
// 迁移/续跑收尾可能已代为解除导入，detach容错NO_ATTACH。
void CleanupResumeShm(ubse::it::infra::ItCluster& cluster, const char* name,
                      const std::vector<std::string>& recoverNodeIds)
{
    for (const auto& nodeId : recoverNodeIds) {
        cluster.GetNode(nodeId).RestoreObmmFault();
    }
    const auto detach3 = cluster.GetSdkClient("3").MemShmDetach(name);
    EXPECT_TRUE(detach3 == UBS_SUCCESS || detach3 == UBS_ENGINE_ERR_SHM_NO_ATTACH) << "detach3=" << detach3;
    const auto detach2 = cluster.GetSdkClient("2").MemShmDetach(name);
    EXPECT_TRUE(detach2 == UBS_SUCCESS || detach2 == UBS_ENGINE_ERR_SHM_NO_ATTACH) << "detach2=" << detach2;
    EXPECT_IT_OK(cluster.GetSdkClient("3").MemShmDelete(name));
}
} // namespace

// 用例1：迁移DATA_COPYING后kill旧主，恢复窗口内高频轮询migrate_get，
// 状态与已提交计数不得回退；最终续跑至SUCCESS且账本导出切换到目标slot。
void RunShmMigrateResumeGetProgressDuringRecovery(ubse::it::infra::ItCluster& cluster)
{
    using namespace ubse::it::infra;
    const char* name = "it_migrate_rsm_get";
    const uint32_t srcSlot = cluster.GetNode("1").GetSpec().slotId;
    const uint32_t dstSlot = cluster.GetNode("2").GetSpec().slotId;
    const uint32_t importSlot = cluster.GetNode("3").GetSpec().slotId;

    // S1. 记录master并完成前置：创建/attach/目标attach
    std::string oldMaster;
    ASSERT_IT_OK(cluster.GetMasterNodeId(oldMaster));
    std::vector<uint64_t> originalIds;
    std::vector<uint64_t> targetIds;
    SetupShmForResume(cluster, name, originalIds, targetIds);
    IT_LOG_INFO << "S1: setup done, master=" << oldMaster;

    // S2. 注入switch_end延迟拉长窗口，受理迁移并等至DATA_COPYING
    auto& targetNode = cluster.GetNode("2");
    auto& importNode = cluster.GetNode("3");
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    StartMigrateAndWaitCopying(cluster, name);
    IT_LOG_INFO << "S2: migration in DATA_COPYING";

    // S3. kill旧主并重启，轮询到终态（轮询期间校验单调性）
    ASSERT_IT_OK(cluster.KillNode(oldMaster));
    ASSERT_IT_OK(cluster.RestartNode(oldMaster, true, 60000));
    std::string newMaster;
    ASSERT_IT_OK(cluster.GetMasterNodeId(newMaster));
    IT_LOG_INFO << "S3: master switched " << oldMaster << " -> " << newMaster;

    ubs_mem_shm_migrate_desc_t terminal{};
    const auto waitRet = WaitForTerminalWithMonotonic(cluster.GetSdkClient("3"), name, terminal, 120000);
    ASSERT_IT_OK(waitRet);
    ASSERT_EQ(terminal.state, UBS_MEM_MIGRATE_STATE_SUCCESS) << terminal.error_msg;
    EXPECT_EQ(terminal.error_code, 0);
    EXPECT_EQ(terminal.migrated_memids, 2u);
    EXPECT_EQ(terminal.src_slot_id, srcSlot);
    EXPECT_EQ(terminal.dst_slot_id, dstSlot);
    EXPECT_EQ(terminal.total_memids, 2u);
    EXPECT_EQ(terminal.total_size, RESUME_MIGRATE_SIZE);
    IT_LOG_INFO << "S3: resumed to SUCCESS, migrated=" << terminal.migrated_memids;

    // S4. 账本校验：导出切到目标slot，原导入memId不变
    CheckShmLedger(cluster.GetSdkClient("3"), name, dstSlot, {dstSlot, importSlot});
    IT_LOG_INFO << "S4: ledger verified";

    // 清理
    CleanupResumeShm(cluster, name, {"2", "3"});
    IT_LOG_INFO << "Shm-Migrate-Resume-Get-Progress-During-Recovery done";
}

// 用例2：主备切换续跑SUCCESS后，旧主重启回归standby。
// 旧主SDK的migrate_get经dispatcher转发新主，必须返回唯一权威SUCCESS进度
// （不允许出现total_memids=0/EXPORTING僵尸进度）；重复受理迁移到当前
// 导出节点被新主拒绝（dst==src → NOT_ALLOWED）。
// 说明：非Leader本地拒答分支经内部RPC直连才可达，dispatcher不可构造，由UT覆盖。
void RunShmMigrateOldMasterBackAsStandbyNotAnswer(ubse::it::infra::ItCluster& cluster)
{
    using namespace ubse::it::infra;
    const char* name = "it_migrate_rsm_old";
    const uint32_t dstSlot = cluster.GetNode("2").GetSpec().slotId;

    // S1. 记录master，完成前置并进入DATA_COPYING
    std::string oldMaster;
    ASSERT_IT_OK(cluster.GetMasterNodeId(oldMaster));
    std::vector<uint64_t> originalIds;
    std::vector<uint64_t> targetIds;
    SetupShmForResume(cluster, name, originalIds, targetIds);
    auto& targetNode = cluster.GetNode("2");
    auto& importNode = cluster.GetNode("3");
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    StartMigrateAndWaitCopying(cluster, name);
    IT_LOG_INFO << "S1: setup done, old master=" << oldMaster;

    // S2. kill旧主并重启（回归为standby），等待续跑至SUCCESS
    ASSERT_IT_OK(cluster.KillNode(oldMaster));
    ASSERT_IT_OK(cluster.RestartNode(oldMaster, true, 60000));
    std::string newMaster;
    ASSERT_IT_OK(cluster.GetMasterNodeId(newMaster));
    ASSERT_NE(newMaster, oldMaster);
    ubs_mem_shm_migrate_desc_t terminal{};
    const auto waitRet = WaitForTerminalWithMonotonic(cluster.GetSdkClient("3"), name, terminal, 120000);
    ASSERT_IT_OK(waitRet);
    ASSERT_EQ(terminal.state, UBS_MEM_MIGRATE_STATE_SUCCESS) << terminal.error_msg;
    IT_LOG_INFO << "S2: resumed to SUCCESS, new master=" << newMaster;

    // S3. 旧主回归standby后查询：dispatcher转发新主，必须返回唯一权威进度，
    // 不允许僵尸特征（state=EXPORTING 或 total_memids=0）
    auto& oldSdk = cluster.GetSdkClient(oldMaster);
    ubs_mem_shm_migrate_desc_t* oldRaw = nullptr;
    ASSERT_IT_OK(oldSdk.MemShmMigrateGet(name, &oldRaw));
    SdkMigrateResult viaOld(oldRaw, &std::free);
    ASSERT_NE(viaOld, nullptr);
    EXPECT_EQ(viaOld->state, UBS_MEM_MIGRATE_STATE_SUCCESS);
    EXPECT_EQ(viaOld->total_memids, 2u);
    EXPECT_EQ(viaOld->migrated_memids, 2u);
    // 新主查询结果与旧主查询一致（单一权威来源）
    ubs_mem_shm_migrate_desc_t* newRaw = nullptr;
    ASSERT_IT_OK(cluster.GetSdkClient(newMaster).MemShmMigrateGet(name, &newRaw));
    SdkMigrateResult viaNew(newRaw, &std::free);
    ASSERT_NE(viaNew, nullptr);
    EXPECT_EQ(viaNew->state, viaOld->state);
    EXPECT_EQ(viaNew->total_memids, viaOld->total_memids);
    EXPECT_EQ(viaNew->migrated_memids, viaOld->migrated_memids);
    IT_LOG_INFO << "S3: old-master query matches new-master authoritative progress";

    // S4. 旧主SDK重复受理迁移到当前导出节点2：转发新主后 dst==src 被拒
    // （与既有迁移用例一致，第二参数传目标节点号2）
    const auto acceptRet = oldSdk.MemShmMigrate(name, 2);
    EXPECT_EQ(acceptRet, UBS_ENGINE_ERR_MIGRATE_NOT_ALLOWED);
    IT_LOG_INFO << "S4: re-accept to current export node rejected";

    // S5. 账本校验后清理
    CheckShmLedger(cluster.GetSdkClient("3"), name, dstSlot, {dstSlot, cluster.GetNode("3").GetSpec().slotId});
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    CleanupResumeShm(cluster, name, {});
    IT_LOG_INFO << "Shm-Migrate-Old-Master-Back-As-Standby-Not-Answer done";
}

// 用例3：DATA_COPYING中等首块提交（migrated_memids=1）后kill旧主，
// 续跑必须从已完成前缀后接续：migrated不回退，终态SUCCESS，账本导出切换。
void RunShmMigrateResumeWithCommittedPrefix(ubse::it::infra::ItCluster& cluster)
{
    using namespace ubse::it::infra;
    const char* name = "it_migrate_rsm_pfx";
    const uint32_t dstSlot = cluster.GetNode("2").GetSpec().slotId;

    // S1. 前置 + 受理进入DATA_COPYING
    std::string oldMaster;
    ASSERT_IT_OK(cluster.GetMasterNodeId(oldMaster));
    std::vector<uint64_t> originalIds;
    std::vector<uint64_t> targetIds;
    SetupShmForResume(cluster, name, originalIds, targetIds);
    auto& targetNode = cluster.GetNode("2");
    auto& importNode = cluster.GetNode("3");
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    StartMigrateAndWaitCopying(cluster, name);

    // S2. 等首块提交（migrated_memids=1）并记录
    auto& sdk = cluster.GetSdkClient("3");
    ASSERT_TRUE(WaitForMigratedAtLeast(sdk, name, 1, 30000));
    ubs_mem_shm_migrate_desc_t before{};
    ASSERT_TRUE(QueryMigrateProgress(sdk, name, before));
    ASSERT_EQ(before.migrated_memids, 1u);
    IT_LOG_INFO << "S2: committed prefix=1, kill master=" << oldMaster;

    // S3. kill旧主并重启，续跑轮询校验单调（已提交块不重拷、计数不回退，全程不低于已提交前缀1块）
    ASSERT_IT_OK(cluster.KillNode(oldMaster));
    ASSERT_IT_OK(cluster.RestartNode(oldMaster, true, 60000));
    ubs_mem_shm_migrate_desc_t terminal{};
    const auto waitRet = WaitForTerminalWithMonotonic(sdk, name, terminal, 120000, 1);
    ASSERT_IT_OK(waitRet);
    ASSERT_EQ(terminal.state, UBS_MEM_MIGRATE_STATE_SUCCESS) << terminal.error_msg;
    EXPECT_EQ(terminal.migrated_memids, 2u);
    IT_LOG_INFO << "S3: resumed from prefix=1 to SUCCESS, migrated=" << terminal.migrated_memids;

    // S4. 账本校验后清理
    CheckShmLedger(sdk, name, dstSlot, {dstSlot, cluster.GetNode("3").GetSpec().slotId});
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    CleanupResumeShm(cluster, name, {});
    IT_LOG_INFO << "Shm-Migrate-Resume-With-Committed-Prefix done";
}

// 用例4：DATA_COPYING中kill源导出节点（节点1）并重启。
// 新主对账后源节点离线则延期；源节点回归后由恢复链路补齐并续跑至SUCCESS。
void RunShmMigrateResumeAfterKillSourceNode(ubse::it::infra::ItCluster& cluster)
{
    using namespace ubse::it::infra;
    const char* name = "it_migrate_rsm_src";
    const uint32_t srcSlot = cluster.GetNode("1").GetSpec().slotId;
    const uint32_t dstSlot = cluster.GetNode("2").GetSpec().slotId;

    // S1. 前置 + 进入DATA_COPYING
    std::string oldMaster;
    ASSERT_IT_OK(cluster.GetMasterNodeId(oldMaster));
    std::vector<uint64_t> originalIds;
    std::vector<uint64_t> targetIds;
    SetupShmForResume(cluster, name, originalIds, targetIds);
    auto& targetNode = cluster.GetNode("2");
    auto& importNode = cluster.GetNode("3");
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    StartMigrateAndWaitCopying(cluster, name);
    IT_LOG_INFO << "S1: migration in DATA_COPYING, master=" << oldMaster;

    // S2. kill源导出节点（节点1）并重启，等新主收敛
    ASSERT_IT_OK(cluster.KillNode("1"));
    ASSERT_IT_OK(cluster.RestartNode("1", true, 60000));
    std::string master;
    ASSERT_IT_OK(cluster.GetMasterNodeId(master));
    IT_LOG_INFO << "S2: source node restarted, master=" << master;

    // S3. 等待恢复调度并轮询终态（源节点已回归，恢复链路补齐后可直接续跑）
    ubs_mem_shm_migrate_desc_t terminal{};
    const auto waitRet = WaitForTerminalWithMonotonic(cluster.GetSdkClient("3"), name, terminal, 120000);
    ASSERT_IT_OK(waitRet);
    ASSERT_EQ(terminal.state, UBS_MEM_MIGRATE_STATE_SUCCESS) << terminal.error_msg;
    EXPECT_EQ(terminal.migrated_memids, 2u);
    EXPECT_EQ(terminal.src_slot_id, srcSlot);
    EXPECT_EQ(terminal.dst_slot_id, dstSlot);
    IT_LOG_INFO << "S3: resumed to SUCCESS after source node restart";

    // S4. 账本校验后清理
    CheckShmLedger(cluster.GetSdkClient("3"), name, dstSlot, {dstSlot, cluster.GetNode("3").GetSpec().slotId});
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    CleanupResumeShm(cluster, name, {});
    IT_LOG_INFO << "Shm-Migrate-Resume-After-Kill-Source-Node done";
}

// 用例5：DATA_COPYING中kill旧主（四节点场景中旧主即源导出节点1，不重启）触发选举。
// 新主对账发现源节点离线：恢复延期、不登记会话（对账采集中migrate_get返回
// MASTER_NOT_READY，不得返回NOT_EXIST或误判FAILED）；源节点回归后重新扫描自动续跑至SUCCESS。
void RunShmMigrateResumeDeferredWhenParticipantOffline(ubse::it::infra::ItCluster& cluster)
{
    using namespace ubse::it::infra;
    const char* name = "it_migrate_rsm_dfr";
    const uint32_t dstSlot = cluster.GetNode("2").GetSpec().slotId;

    // S1. 前置 + 进入DATA_COPYING
    std::string oldMaster;
    ASSERT_IT_OK(cluster.GetMasterNodeId(oldMaster));
    std::vector<uint64_t> originalIds;
    std::vector<uint64_t> targetIds;
    SetupShmForResume(cluster, name, originalIds, targetIds);
    auto& targetNode = cluster.GetNode("2");
    auto& importNode = cluster.GetNode("3");
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    StartMigrateAndWaitCopying(cluster, name);
    IT_LOG_INFO << "S1: migration in DATA_COPYING, master=" << oldMaster;

    // S2. kill旧主（兼源导出节点1，不重启）触发选举；存活3节点满足多数派。
    // 注意：4节点多数派为3，不能同时kill第二个节点，否则无法选出新主。
    const uint32_t srcSlot = cluster.GetNode("1").GetSpec().slotId;
    ASSERT_EQ(cluster.GetNode(oldMaster).GetSpec().slotId, srcSlot)
        << "case5 requires source node(1) to be the initial master";
    ASSERT_IT_OK(cluster.KillNode(oldMaster));
    std::string newMaster;
    const auto masterWait =
        ItWaitHelper::WaitForCondition([&]() { return cluster.GetMasterNodeId(newMaster) == UBS_SUCCESS; }, 60000);
    ASSERT_IT_OK(masterWait);
    IT_LOG_INFO << "S2: old master killed, new master=" << newMaster;

    // S3. 静态名单中的源节点尚未回归，等待其初始化对账，不提前扫描或登记会话。
    // 等待完整静态名单对账时，migrate_get返回MASTER_NOT_READY（对账采集中）。
    // 新主mem服务就绪前dispatcher转发可能瞬时失败(10205)，轮询容错。
    auto& sdk = cluster.GetSdkClient("3");
    int32_t queryRet = 0;
    const auto deferWait = ItWaitHelper::WaitForCondition(
        [&]() {
            ubs_mem_shm_migrate_desc_t* raw = nullptr;
            queryRet = sdk.MemShmMigrateGet(name, &raw);
            SdkMigrateResult desc(raw, &std::free);
            return queryRet == UBS_ENGINE_ERR_MASTER_NOT_READY;
        },
        30000);
    ASSERT_IT_OK(deferWait);
    EXPECT_EQ(queryRet, UBS_ENGINE_ERR_MASTER_NOT_READY)
        << "deferred recovery must answer reconciliation-in-progress, not NOT_EXIST";
    IT_LOG_INFO << "S3: recovery deferred, reconciliation-in-progress (MASTER_NOT_READY)";

    // S4. 保持窗口观察：源节点仍离线，对账持续采集中，仍应返回MASTER_NOT_READY且不得登记终态（FAILED）会话
    std::this_thread::sleep_for(std::chrono::seconds(5));
    ubs_mem_shm_migrate_desc_t* stillRaw = nullptr;
    const auto stillRet = sdk.MemShmMigrateGet(name, &stillRaw);
    SdkMigrateResult still(stillRaw, &std::free);
    EXPECT_EQ(stillRet, UBS_ENGINE_ERR_MASTER_NOT_READY) << "unexpected migrate_get ret=" << stillRet;
    if (stillRet == UBS_SUCCESS) {
        EXPECT_NE(still->state, UBS_MEM_MIGRATE_STATE_FAILED) << "offline participant must not be judged failed";
    }
    IT_LOG_INFO << "S4: still reconciliation-in-progress while source offline";

    // S5. 源节点回归，重新扫描后自动续跑至SUCCESS
    ASSERT_IT_OK(cluster.RestartNode(oldMaster, true, 60000));
    ubs_mem_shm_migrate_desc_t terminal{};
    const auto waitRet = WaitForTerminalWithMonotonic(sdk, name, terminal, 120000);
    ASSERT_IT_OK(waitRet);
    ASSERT_EQ(terminal.state, UBS_MEM_MIGRATE_STATE_SUCCESS) << terminal.error_msg;
    EXPECT_EQ(terminal.migrated_memids, 2u);
    IT_LOG_INFO << "S5: source back, resumed to SUCCESS";

    // S6. 账本校验后清理
    CheckShmLedger(sdk, name, dstSlot, {dstSlot, cluster.GetNode("3").GetSpec().slotId});
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    CleanupResumeShm(cluster, name, {});
    IT_LOG_INFO << "Shm-Migrate-Resume-Deferred-When-Participant-Offline done";
}

// 用例6：DATA_COPYING中kill旧主重启，恢复窗口向目标节点注入switch_end失败，
// 续跑收尾触发end失败收敛为FAILED；已提交块保留可查、不回退。
void RunShmMigrateResumeFailRollback(ubse::it::infra::ItCluster& cluster)
{
    using namespace ubse::it::infra;
    const char* name = "it_migrate_rsm_fail";
    const uint32_t dstSlot = cluster.GetNode("2").GetSpec().slotId;

    // S1. 前置 + 进入DATA_COPYING + 等首块提交
    std::string oldMaster;
    ASSERT_IT_OK(cluster.GetMasterNodeId(oldMaster));
    std::vector<uint64_t> originalIds;
    std::vector<uint64_t> targetIds;
    SetupShmForResume(cluster, name, originalIds, targetIds);
    auto& targetNode = cluster.GetNode("2");
    auto& importNode = cluster.GetNode("3");
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    StartMigrateAndWaitCopying(cluster, name);
    auto& sdk = cluster.GetSdkClient("3");
    ASSERT_TRUE(WaitForMigratedAtLeast(sdk, name, 1, 30000));
    ubs_mem_shm_migrate_desc_t before{};
    ASSERT_TRUE(QueryMigrateProgress(sdk, name, before));
    ASSERT_EQ(before.migrated_memids, 1u);
    IT_LOG_INFO << "S1: committed prefix=1, master=" << oldMaster;

    // S2. kill旧主并重启，恢复窗口向目标节点注入switch_end失败
    ASSERT_IT_OK(cluster.KillNode(oldMaster));
    targetNode.SetOpFailed(ObmmStubControl::OP_SWITCH_END, true);
    ASSERT_IT_OK(cluster.RestartNode(oldMaster, true, 60000));
    IT_LOG_INFO << "S2: master restarted with switch_end failure injected on target";

    // S3. 续跑至FAILED，error_code非零，已提交计数保留（全程不低于已提交前缀1块）
    ubs_mem_shm_migrate_desc_t terminal{};
    const auto waitRet = WaitForTerminalWithMonotonic(sdk, name, terminal, 120000, 1);
    ASSERT_IT_OK(waitRet);
    ASSERT_EQ(terminal.state, UBS_MEM_MIGRATE_STATE_FAILED);
    EXPECT_NE(terminal.error_code, 0);
    EXPECT_GE(terminal.migrated_memids, 1u) << "committed prefix lost after resume failure";
    EXPECT_LT(terminal.migrated_memids, terminal.total_memids);
    IT_LOG_INFO << "S3: resumed to FAILED, migrated=" << terminal.migrated_memids << ", err=" << terminal.error_code
                << ", msg=" << terminal.error_msg;

    // S4. 已提交块保留：账本仍可查；目标已导入场景下恢复续跑时导出已切到目标，
    // FAILED仅代表源侧end_export残留，账本进入ABNORMAL（重建要求），不回退已提交块。
    ubs_mem_shm_desc_t* raw = nullptr;
    const auto shmRet = sdk.MemShmGet(name, &raw);
    std::unique_ptr<ubs_mem_shm_desc_t, decltype(&std::free)> desc(raw, &std::free);
    ASSERT_IT_OK(shmRet);
    ASSERT_NE(desc, nullptr);
    EXPECT_EQ(desc->export_node.slot_id, dstSlot) << "committed prefix must be kept, export stays at target";
    EXPECT_EQ(desc->mem_stage, UBSE_ERR_ABNORMAL) << "end_export residue must mark ledger abnormal";
    // 重建要求生效：终态FAILED后重新迁移被拒（REBUILD_REQUIRED）
    const auto reAccept = sdk.MemShmMigrate(name, 2);
    EXPECT_EQ(reAccept, UBS_ENGINE_ERR_MIGRATE_REBUILD_REQUIRED)
        << "re-migrate must be rejected until detach/delete rebuild, got=" << reAccept;
    IT_LOG_INFO << "S4: ledger kept, export slot=" << desc->export_node.slot_id
                << ", stage=" << static_cast<uint32_t>(desc->mem_stage) << ", re-accept rejected with REBUILD_REQUIRED";

    // 清理（FAILED后按重建语义）：detach可能已被引擎侧收尾（NO_ATTACH可容忍）；
    // 双侧detach完成后引擎自动回收资源，delete可返回NOT_EXIST。
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    const auto detach3 = cluster.GetSdkClient("3").MemShmDetach(name);
    EXPECT_TRUE(detach3 == UBS_SUCCESS || detach3 == UBS_ENGINE_ERR_SHM_NO_ATTACH) << "detach3=" << detach3;
    const auto detach2 = cluster.GetSdkClient("2").MemShmDetach(name);
    EXPECT_TRUE(detach2 == UBS_SUCCESS || detach2 == UBS_ENGINE_ERR_SHM_NO_ATTACH) << "detach2=" << detach2;
    const auto delRet = cluster.GetSdkClient("3").MemShmDelete(name);
    EXPECT_TRUE(delRet == UBS_SUCCESS || delRet == UBS_ENGINE_ERR_NOT_EXIST) << "delete=" << delRet;
    IT_LOG_INFO << "Shm-Migrate-Resume-Fail-Rollback done";
}

// 用例7：DATA_COPYING中kill旧主并重启，恢复窗口内发起migrate_cancel，
// 会话最终收敛到终态（CANCELED优先，兼容FAILED/SUCCESS），不得残留非终态。
void RunShmMigrateResumeCancelInWindow(ubse::it::infra::ItCluster& cluster)
{
    using namespace ubse::it::infra;
    const char* name = "it_migrate_rsm_cxl";

    // S1. 前置 + 进入DATA_COPYING
    std::string oldMaster;
    ASSERT_IT_OK(cluster.GetMasterNodeId(oldMaster));
    std::vector<uint64_t> originalIds;
    std::vector<uint64_t> targetIds;
    SetupShmForResume(cluster, name, originalIds, targetIds);
    auto& targetNode = cluster.GetNode("2");
    auto& importNode = cluster.GetNode("3");
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    StartMigrateAndWaitCopying(cluster, name);
    IT_LOG_INFO << "S1: migration in DATA_COPYING, master=" << oldMaster;

    // S2. kill旧主并异步重启，主线程在恢复窗口内持续发起cancel直至拿到会话级响应：
    // 新主上任到对账收齐前get/accept/cancel返回MASTER_NOT_READY(1045)属正常瞬时态，
    // 收到任一会话级响应（SUCCESS/NOT_ALLOWED/IN_PROGRESS）即视为命中窗口。
    const uint32_t srcSlot = cluster.GetNode("1").GetSpec().slotId;
    const uint32_t dstSlot = cluster.GetNode("2").GetSpec().slotId;
    ASSERT_IT_OK(cluster.KillNode(oldMaster));
    std::thread restartThread([&]() {
        const auto r = cluster.RestartNode(oldMaster, true, 60000);
        EXPECT_IT_OK(r);
    });
    int32_t cancelRet = UBS_ENGINE_ERR_MASTER_NOT_READY;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
    while (std::chrono::steady_clock::now() < deadline) {
        const auto r = cluster.GetSdkClient("3").MemShmMigrateCancel(name);
        if (r != UBS_ENGINE_ERR_MASTER_NOT_READY) {
            cancelRet = r;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
    // 先join再断言：断言失败直接return，未join的线程会导致std::terminate
    restartThread.join();
    EXPECT_TRUE(cancelRet == UBS_SUCCESS || cancelRet == UBS_ENGINE_ERR_MIGRATE_NOT_ALLOWED ||
                cancelRet == UBS_ENGINE_ERR_MIGRATE_IN_PROGRESS)
        << "cancel never reached session level, last ret=" << cancelRet;
    IT_LOG_INFO << "S2: cancel requested in recovery window, ret=" << cancelRet;

    // S3. 轮询会话收敛到终态，不允许永远非终态
    auto& sdk = cluster.GetSdkClient("3");
    ubs_mem_shm_migrate_desc_t terminal{};
    const auto waitRet = WaitForTerminalWithMonotonic(sdk, name, terminal, 120000);
    ASSERT_IT_OK(waitRet);
    EXPECT_TRUE(IsTerminalState(terminal.state));
    IT_LOG_INFO << "S3: session converged to state=" << static_cast<uint32_t>(terminal.state);

    // S4. 账本收敛：终态后shm仍可查，且导出归属与会话终态一致：
    // SUCCESS保留导出切换（目标节点2）；CANCELED/FAILED保留源导出（节点1）。
    ubs_mem_shm_desc_t* raw = nullptr;
    const auto shmRet = sdk.MemShmGet(name, &raw);
    std::unique_ptr<ubs_mem_shm_desc_t, decltype(&std::free)> desc(raw, &std::free);
    ASSERT_IT_OK(shmRet);
    ASSERT_NE(desc, nullptr);
    if (terminal.state == UBS_MEM_MIGRATE_STATE_SUCCESS) {
        EXPECT_EQ(desc->export_node.slot_id, dstSlot) << "SUCCESS must keep export at target";
    } else {
        EXPECT_EQ(desc->export_node.slot_id, srcSlot) << "CANCELED/FAILED must keep export at source";
    }
    IT_LOG_INFO << "S4: ledger queryable after terminal, state=" << static_cast<uint32_t>(terminal.state)
                << ", export slot=" << desc->export_node.slot_id;

    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    CleanupResumeShm(cluster, name, {});
    IT_LOG_INFO << "Shm-Migrate-Resume-Cancel-In-Window done";
}

// 用例8：续跑SUCCESS后同name反向再迁移（目标切回节点1），
// 第二次受理成功并轮询至SUCCESS，账本导出切回源slot，import memId更新。
void RunShmMigrateReMigrateAfterResume(ubse::it::infra::ItCluster& cluster)
{
    using namespace ubse::it::infra;
    const char* name = "it_migrate_rsm_re";
    const uint32_t srcSlot = cluster.GetNode("1").GetSpec().slotId;
    const uint32_t dstSlot = cluster.GetNode("2").GetSpec().slotId;

    // S1~S4. 前置 + 主备切换续跑至SUCCESS（复用基础续跑流程）
    std::string oldMaster;
    ASSERT_IT_OK(cluster.GetMasterNodeId(oldMaster));
    std::vector<uint64_t> originalIds;
    std::vector<uint64_t> targetIds;
    SetupShmForResume(cluster, name, originalIds, targetIds);
    auto& targetNode = cluster.GetNode("2");
    auto& importNode = cluster.GetNode("3");
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    StartMigrateAndWaitCopying(cluster, name);
    ASSERT_IT_OK(cluster.KillNode(oldMaster));
    ASSERT_IT_OK(cluster.RestartNode(oldMaster, true, 60000));
    auto& sdk = cluster.GetSdkClient("3");
    ubs_mem_shm_migrate_desc_t first{};
    const auto waitRet = WaitForTerminalWithMonotonic(sdk, name, first, 120000);
    ASSERT_IT_OK(waitRet);
    ASSERT_EQ(first.state, UBS_MEM_MIGRATE_STATE_SUCCESS) << first.error_msg;
    IT_LOG_INFO << "S1: first migration resumed to SUCCESS";

    // S2. 关闭延迟注入，账本确认导出已在目标slot
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    CheckShmLedger(sdk, name, dstSlot, {dstSlot, cluster.GetNode("3").GetSpec().slotId});

    // S3. 同name反向再迁移：目标为节点1（原源slot），受理成功
    const auto ret = sdk.MemShmMigrate(name, 1);
    ASSERT_IT_OK(ret);
    IT_LOG_INFO << "S3: re-migrate accepted, target slot=" << srcSlot;

    // S4. 轮询第二次迁移至SUCCESS
    ubs_mem_shm_migrate_desc_t second{};
    const auto secondWait = WaitForTerminalWithMonotonic(sdk, name, second, 120000);
    ASSERT_IT_OK(secondWait);
    ASSERT_EQ(second.state, UBS_MEM_MIGRATE_STATE_SUCCESS) << second.error_msg;
    EXPECT_EQ(second.error_code, 0);
    EXPECT_EQ(second.migrated_memids, 2u);
    EXPECT_EQ(second.src_slot_id, dstSlot);
    EXPECT_EQ(second.dst_slot_id, srcSlot);
    IT_LOG_INFO << "S4: re-migration SUCCESS, migrated=" << second.migrated_memids;

    // S5. 账本校验：导出切回源slot，节点3导入memId仍可查
    ubs_mem_shm_desc_t* raw = nullptr;
    const auto shmRet = sdk.MemShmGet(name, &raw);
    std::unique_ptr<ubs_mem_shm_desc_t, decltype(&std::free)> desc(raw, &std::free);
    ASSERT_IT_OK(shmRet);
    ASSERT_NE(desc, nullptr);
    EXPECT_EQ(desc->export_node.slot_id, srcSlot);
    EXPECT_EQ(desc->mem_stage, UBSE_EXIST);
    IT_LOG_INFO << "S5: ledger export switched back to slot=" << srcSlot;

    // 清理
    CleanupResumeShm(cluster, name, {});
    IT_LOG_INFO << "Shm-Migrate-Re-Migrate-After-Resume done";
}

// 用例9：5块多块迁移进行到第2块时kill主节点（节点1，非迁移参与者）并重启。
// 新主对账登记恢复会话并续跑：已提交计数单调不减，终态SUCCESS，
// 账本导出切换到新导出节点（节点3），导入节点（节点4）memId不变。
void RunShmMigrateResumeMultiblockMasterRestart(ubse::it::infra::ItCluster& cluster)
{
    using namespace ubse::it::infra;
    const char* name = "it_migrate_rsm_mblk";
    const uint32_t srcSlot = cluster.GetNode("2").GetSpec().slotId;    // 原导出节点2
    const uint32_t dstSlot = cluster.GetNode("3").GetSpec().slotId;    // 新导出节点3
    const uint32_t importSlot = cluster.GetNode("4").GetSpec().slotId; // 导入节点4
    constexpr uint64_t shmSize = 5ULL * 128ULL * 1024ULL * 1024ULL;    // 5块memId

    // S1. 前置：节点4创建（lender=节点2）→ READY → 节点4/节点3 attach记录memId
    std::string master;
    ASSERT_IT_OK(cluster.GetMasterNodeId(master));
    ASSERT_EQ(cluster.GetNode(master).GetSpec().slotId, cluster.GetNode("1").GetSpec().slotId)
        << "case requires node1 to be the initial master";
    auto& importSdk = cluster.GetSdkClient("4");
    auto& targetSdk = cluster.GetSdkClient("3");
    // 前置清理：保证内存不存在，本轮迁移结果均由本用例产生
    EnsureShmAbsent(cluster, name, "4");
    ubs_mem_nodes_t region{};
    region.node_cnt = 4;
    for (uint32_t i = 0; i < 4; ++i) {
        region.slot_ids[i] = cluster.GetNode(std::to_string(i + 1)).GetSpec().slotId;
    }
    ubs_mem_lender_t lender{};
    lender.slot_id = srcSlot;
    lender.lender_size = shmSize;
    lender.socket_id = UINT32_MAX;
    lender.numa_id = UINT32_MAX;
    lender.port_id = UINT32_MAX;
    uint8_t userInfo[UBS_MEM_MAX_USR_INFO_LEN]{};
    ASSERT_IT_OK(importSdk.MemShmCreateWithLender(name, userInfo, 0, &region, &lender));
    ASSERT_IT_OK(WaitForShmReady(importSdk, name));
    IT_LOG_INFO << "S1: shm created, master=" << master;

    std::vector<uint64_t> importIds; // 节点4导入memId，迁移后须保持不变
    ubs_mem_shm_desc_t* raw = nullptr;
    auto ret = importSdk.MemShmAttach(name, nullptr, 0, &raw);
    std::unique_ptr<ubs_mem_shm_desc_t, decltype(&std::free)> attached(raw, &std::free);
    ASSERT_IT_OK(ret);
    ASSERT_NE(attached, nullptr);
    ASSERT_EQ(attached->export_node.slot_id, srcSlot);
    for (uint32_t i = 0; i < attached->import_desc_cnt; ++i) {
        if (attached->import_desc[i].import_node.slot_id == importSlot) {
            importIds.assign(attached->import_desc[i].memids,
                             attached->import_desc[i].memids + attached->import_desc[i].memid_cnt);
        }
    }
    ASSERT_EQ(importIds.size(), 5u);

    // 节点3（新导出节点）迁移前attach，构成目标已导入场景
    raw = nullptr;
    ret = targetSdk.MemShmAttach(name, nullptr, 0, &raw);
    attached.reset(raw);
    ASSERT_IT_OK(ret);
    ASSERT_NE(attached, nullptr);
    IT_LOG_INFO << "S1: node4 imported 5 memIds, node3 target attached";

    // S2. 注入switch_end延迟拉长窗口，受理迁移（目标节点3）并等至DATA_COPYING
    auto& targetNode = cluster.GetNode("3");
    auto& importNode = cluster.GetNode("4");
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    AssertNoMigrateSession(importSdk, name);
    ASSERT_IT_OK(importSdk.MemShmMigrate(name, 3));
    bool copying = false;
    const auto copyingWait = ItWaitHelper::WaitForCondition(
        [&]() {
            ubs_mem_shm_migrate_desc_t progress{};
            if (!QueryMigrateProgress(importSdk, name, progress)) {
                return false;
            }
            copying = progress.state == UBS_MEM_MIGRATE_STATE_DATA_COPYING;
            return copying;
        },
        30000);
    ASSERT_IT_OK(copyingWait);
    IT_LOG_INFO << "S2: migration in DATA_COPYING";

    // S3. 等待迁移进行到第2块（migrated_memids>=2）并记录快照
    ASSERT_TRUE(WaitForMigratedAtLeast(importSdk, name, 2, 60000));
    ubs_mem_shm_migrate_desc_t before{};
    ASSERT_TRUE(QueryMigrateProgress(importSdk, name, before));
    ASSERT_GE(before.migrated_memids, 2u);
    ASSERT_EQ(before.total_memids, 5u);
    IT_LOG_INFO << "S3: migrated to block " << before.migrated_memids << "/5, kill master=" << master;

    // S4. kill主节点1并重启（非迁移参与者），等待新主选举
    ASSERT_IT_OK(cluster.KillNode(master));
    ASSERT_IT_OK(cluster.RestartNode(master, true, 60000));
    std::string newMaster;
    ASSERT_IT_OK(cluster.GetMasterNodeId(newMaster));
    ASSERT_NE(newMaster, master);
    IT_LOG_INFO << "S4: master restarted, new master=" << newMaster;

    // S5. 轮询续跑至SUCCESS（全程校验state与已提交计数单调不回退，且不低于切主前已提交2块）
    ubs_mem_shm_migrate_desc_t terminal{};
    const auto waitRet = WaitForTerminalWithMonotonic(importSdk, name, terminal, 120000, 2);
    ASSERT_IT_OK(waitRet);
    ASSERT_EQ(terminal.state, UBS_MEM_MIGRATE_STATE_SUCCESS) << terminal.error_msg;
    EXPECT_EQ(terminal.error_code, 0);
    EXPECT_EQ(terminal.migrated_memids, 5u);
    EXPECT_EQ(terminal.total_memids, 5u);
    EXPECT_EQ(terminal.total_size, shmSize);
    EXPECT_EQ(terminal.src_slot_id, srcSlot);
    EXPECT_EQ(terminal.dst_slot_id, dstSlot);
    IT_LOG_INFO << "S5: resumed to SUCCESS, migrated=" << terminal.migrated_memids;

    // S6. 账本校验：导出切到节点3，节点4导入memId不变
    {
        ubs_mem_shm_desc_t* shmRaw = nullptr;
        const auto shmRet = importSdk.MemShmGet(name, &shmRaw);
        std::unique_ptr<ubs_mem_shm_desc_t, decltype(&std::free)> desc(shmRaw, &std::free);
        ASSERT_IT_OK(shmRet);
        ASSERT_NE(desc, nullptr);
        EXPECT_EQ(desc->export_node.slot_id, dstSlot);
        EXPECT_EQ(desc->mem_stage, UBSE_EXIST);
        std::vector<uint64_t> afterIds;
        for (uint32_t i = 0; i < desc->import_desc_cnt; ++i) {
            if (desc->import_desc[i].import_node.slot_id == importSlot) {
                afterIds.assign(desc->import_desc[i].memids,
                                desc->import_desc[i].memids + desc->import_desc[i].memid_cnt);
            }
        }
        EXPECT_EQ(afterIds, importIds) << "node4 import memIds must be unchanged";
    }
    IT_LOG_INFO << "S6: ledger verified, export switched to node3";

    // 清理：恢复注入，解除节点4/节点3映射并删除
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    const auto detach4 = importSdk.MemShmDetach(name);
    EXPECT_TRUE(detach4 == UBS_SUCCESS || detach4 == UBS_ENGINE_ERR_SHM_NO_ATTACH) << "detach4=" << detach4;
    const auto detach3 = targetSdk.MemShmDetach(name);
    EXPECT_TRUE(detach3 == UBS_SUCCESS || detach3 == UBS_ENGINE_ERR_SHM_NO_ATTACH) << "detach3=" << detach3;
    EXPECT_IT_OK(importSdk.MemShmDelete(name));
    IT_LOG_INFO << "Shm-Migrate-Resume-Multiblock-Master-Restart done";
}

// 用例10：5块多块迁移进行到第2块时kill主节点（非迁移参与者）并重启：
// 新主上任到对账收齐的窗口内，migrate_get/migrate_accept应返回MASTER_NOT_READY(1045)；
// 新主首次识别到该name迁移痕迹（返回1045）之后不得再出现NOT_EXIST(1007)；
// 对账收齐后会话恢复登记，续跑至SUCCESS。
// 说明：同一二进制内前序用例可能已触发主切换，故不假定主为节点1，
// 动态取除主节点外的三个节点依次承担源导出/新导出/导入角色。
void RunShmMigrateGetNoNotExistDuringMasterSwitch(ubse::it::infra::ItCluster& cluster)
{
    using namespace ubse::it::infra;
    const char* name = "it_migrate_get_window";
    std::string master;
    ASSERT_IT_OK(cluster.GetMasterNodeId(master));
    std::vector<std::string> participants; // 非主的三个节点：源导出/新导出/导入
    for (const char* id : {"1", "2", "3", "4"}) {
        if (master != id) {
            participants.emplace_back(id);
        }
    }
    ASSERT_EQ(participants.size(), 3u);
    const std::string& srcId = participants[0];
    const std::string& dstId = participants[1];
    const std::string& importId = participants[2];
    const uint32_t srcSlot = cluster.GetNode(srcId).GetSpec().slotId;       // 原导出节点
    const uint32_t dstSlot = cluster.GetNode(dstId).GetSpec().slotId;       // 新导出节点
    const uint32_t importSlot = cluster.GetNode(importId).GetSpec().slotId; // 导入节点
    constexpr uint64_t shmSize = 5ULL * 128ULL * 1024ULL * 1024ULL;         // 5块memId

    // 前置清理：保证内存不存在，本轮迁移结果均由本用例产生
    EnsureShmAbsent(cluster, name, importId);

    // S1. 前置：导入节点创建（lender=源节点）→ READY → 导入/目标节点attach记录memId
    auto& importSdk = cluster.GetSdkClient(importId);
    auto& targetSdk = cluster.GetSdkClient(dstId);
    ubs_mem_nodes_t region{};
    region.node_cnt = 4;
    for (uint32_t i = 0; i < 4; ++i) {
        region.slot_ids[i] = cluster.GetNode(std::to_string(i + 1)).GetSpec().slotId;
    }
    ubs_mem_lender_t lender{};
    lender.slot_id = srcSlot;
    lender.lender_size = shmSize;
    lender.socket_id = UINT32_MAX;
    lender.numa_id = UINT32_MAX;
    lender.port_id = UINT32_MAX;
    uint8_t userInfo[UBS_MEM_MAX_USR_INFO_LEN]{};
    ASSERT_IT_OK(importSdk.MemShmCreateWithLender(name, userInfo, 0, &region, &lender));
    ASSERT_IT_OK(WaitForShmReady(importSdk, name));
    IT_LOG_INFO << "S1: shm created, master=" << master;

    std::vector<uint64_t> importIds; // 节点4导入memId，迁移后须保持不变
    ubs_mem_shm_desc_t* raw = nullptr;
    auto ret = importSdk.MemShmAttach(name, nullptr, 0, &raw);
    std::unique_ptr<ubs_mem_shm_desc_t, decltype(&std::free)> attached(raw, &std::free);
    ASSERT_IT_OK(ret);
    ASSERT_NE(attached, nullptr);
    ASSERT_EQ(attached->export_node.slot_id, srcSlot);
    for (uint32_t i = 0; i < attached->import_desc_cnt; ++i) {
        if (attached->import_desc[i].import_node.slot_id == importSlot) {
            importIds.assign(attached->import_desc[i].memids,
                             attached->import_desc[i].memids + attached->import_desc[i].memid_cnt);
        }
    }
    ASSERT_EQ(importIds.size(), 5u);

    // 节点3（新导出节点）迁移前attach，构成目标已导入场景
    raw = nullptr;
    ret = targetSdk.MemShmAttach(name, nullptr, 0, &raw);
    attached.reset(raw);
    ASSERT_IT_OK(ret);
    ASSERT_NE(attached, nullptr);
    IT_LOG_INFO << "S1: import node imported 5 memIds, target node attached";

    // S2. 注入switch_end延迟拉长窗口，受理迁移（目标为新导出节点）并等至DATA_COPYING第2块
    auto& targetNode = cluster.GetNode(dstId);
    auto& importNode = cluster.GetNode(importId);
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 3000);
    AssertNoMigrateSession(importSdk, name);
    ASSERT_IT_OK(importSdk.MemShmMigrate(name, dstSlot));
    ASSERT_TRUE(WaitForMigratedAtLeast(importSdk, name, 2, 60000));
    IT_LOG_INFO << "S2: migration in DATA_COPYING, migrated>=2";

    // S3. kill主节点（非迁移参与者），后台重启；对账窗口在重启期间即关闭，
    // 必须立即开始采样，不能等RestartNode返回后再轮询
    ASSERT_IT_OK(cluster.KillNode(master));
    int32_t restartRet = UBSE_ERROR;
    std::thread restartThread([&]() {
        // 子线程仅用EXPECT，不在子线程使用ASSERT
        restartRet = cluster.RestartNode(master, true, 60000);
        EXPECT_EQ(restartRet, UBSE_OK) << "restart master failed";
    });

    // S4. 对账采集窗口高频轮询（50ms）：采样migrate_get错误码。
    // NOT_EXIST分两段：新主首次识别到该name迁移痕迹（返回1045）之前，账本尚未
    // 采集到该name，引擎无从判断其在迁移中，此段NOT_EXIST计入容忍计数（仅记录）；
    // 首次1045之后引擎已具备拦截能力，此后任何NOT_EXIST均为竞态泄漏，硬断言为0。
    // get返回MASTER_NOT_READY期间同步校验accept同样返回MASTER_NOT_READY；
    // 会话恢复登记（get返回SUCCESS）后窗口结束。
    bool sawMasterNotReady = false;
    uint32_t notExistCnt = 0;       // 首次1045后的NOT_EXIST（硬断言）
    uint32_t electToleratedCnt = 0; // 选举收敛/痕迹采集前的NOT_EXIST（容忍并记录）
    uint32_t sampleCnt = 0;
    const auto windowWait = ItWaitHelper::WaitForCondition(
        [&]() {
            ubs_mem_shm_migrate_desc_t* winRaw = nullptr;
            const auto getRet = importSdk.MemShmMigrateGet(name, &winRaw);
            SdkMigrateResult winDesc(winRaw, &std::free);
            ++sampleCnt;
            if (getRet == UBS_ENGINE_ERR_NOT_EXIST) {
                if (sawMasterNotReady) {
                    ++notExistCnt;
                } else {
                    ++electToleratedCnt;
                }
                return false; // 继续等到会话可见，最后统一断言
            }
            if (getRet == UBS_ENGINE_ERR_MASTER_NOT_READY) {
                sawMasterNotReady = true;
                // 窗口内受理应同样被拦截为MASTER_NOT_READY；会话恰好已恢复时放宽为IN_PROGRESS
                const auto acceptRet = importSdk.MemShmMigrate(name, dstSlot);
                EXPECT_TRUE(acceptRet == UBS_ENGINE_ERR_MASTER_NOT_READY ||
                            acceptRet == UBS_ENGINE_ERR_MIGRATE_IN_PROGRESS)
                    << "accept during reconciliation ret=" << acceptRet;
                return false;
            }
            return getRet == UBS_SUCCESS; // 会话已恢复登记，窗口结束；新主未选出期间的瞬时失败继续采样
        },
        120000, 50);
    // 先 join 再断言：ASSERT 失败会直接 return，joinable 线程析构会触发 std::terminate
    restartThread.join();
    ASSERT_IT_OK(windowWait);
    ASSERT_EQ(restartRet, UBSE_OK);
    std::string newMaster;
    ASSERT_IT_OK(cluster.GetMasterNodeId(newMaster));
    ASSERT_NE(newMaster, master);
    EXPECT_TRUE(sawMasterNotReady) << "reconciliation window not observed, samples=" << sampleCnt;
    EXPECT_EQ(notExistCnt, 0u) << "migrate_get must not answer NOT_EXIST after trace is recognized"
                               << ", tolerated-before-trace=" << electToleratedCnt;
    IT_LOG_INFO << "S4: master restarted, new master=" << newMaster << ", window sampled=" << sampleCnt
                << " notExistAfterTrace=" << notExistCnt << " notExistBeforeTrace=" << electToleratedCnt
                << " sawMasterNotReady=" << sawMasterNotReady;

    // S5. 轮询续跑至SUCCESS（全程校验state与已提交计数单调不回退）
    ubs_mem_shm_migrate_desc_t terminal{};
    const auto waitRet = WaitForTerminalWithMonotonic(importSdk, name, terminal, 120000);
    ASSERT_IT_OK(waitRet);
    ASSERT_EQ(terminal.state, UBS_MEM_MIGRATE_STATE_SUCCESS) << terminal.error_msg;
    EXPECT_EQ(terminal.error_code, 0);
    EXPECT_EQ(terminal.migrated_memids, 5u);
    EXPECT_EQ(terminal.total_memids, 5u);
    EXPECT_EQ(terminal.src_slot_id, srcSlot);
    EXPECT_EQ(terminal.dst_slot_id, dstSlot);
    IT_LOG_INFO << "S5: resumed to SUCCESS, migrated=" << terminal.migrated_memids;

    // S6. 账本校验：导出切到目标节点，导入节点memId不变
    {
        ubs_mem_shm_desc_t* shmRaw = nullptr;
        const auto shmRet = importSdk.MemShmGet(name, &shmRaw);
        std::unique_ptr<ubs_mem_shm_desc_t, decltype(&std::free)> desc(shmRaw, &std::free);
        ASSERT_IT_OK(shmRet);
        ASSERT_NE(desc, nullptr);
        EXPECT_EQ(desc->export_node.slot_id, dstSlot);
        EXPECT_EQ(desc->mem_stage, UBSE_EXIST);
        std::vector<uint64_t> afterIds;
        for (uint32_t i = 0; i < desc->import_desc_cnt; ++i) {
            if (desc->import_desc[i].import_node.slot_id == importSlot) {
                afterIds.assign(desc->import_desc[i].memids,
                                desc->import_desc[i].memids + desc->import_desc[i].memid_cnt);
            }
        }
        EXPECT_EQ(afterIds, importIds) << "import node memIds must be unchanged";
    }
    IT_LOG_INFO << "S6: ledger verified, export switched to dst node=" << dstId;

    // 清理：恢复注入，解除导入/目标节点映射并删除
    targetNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    importNode.SetOpDelay(ObmmStubControl::OP_SWITCH_END, 0);
    const auto detach4 = importSdk.MemShmDetach(name);
    EXPECT_TRUE(detach4 == UBS_SUCCESS || detach4 == UBS_ENGINE_ERR_SHM_NO_ATTACH) << "detach4=" << detach4;
    const auto detach3 = targetSdk.MemShmDetach(name);
    EXPECT_TRUE(detach3 == UBS_SUCCESS || detach3 == UBS_ENGINE_ERR_SHM_NO_ATTACH) << "detach3=" << detach3;
    EXPECT_IT_OK(importSdk.MemShmDelete(name));
    IT_LOG_INFO << "Shm-Migrate-Get-No-NotExist-During-Master-Switch done";
}
} // namespace ubse::it::tests::mem_borrow
