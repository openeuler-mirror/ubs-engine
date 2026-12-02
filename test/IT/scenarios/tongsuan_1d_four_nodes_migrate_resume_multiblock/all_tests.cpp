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

#include "scenario.h"
#include "tests/mem_borrow/mem_borrow_cases.h"

using ubse::it::infra::Tongsuan1dFullMeshFourNodesMigrateResumeMultiblockScenario;

// 5块多块迁移进行到第2块时kill主节点（节点1，非迁移参与者）并重启：
// 新主续跑至SUCCESS，已提交计数不回退，账本导出切到新导出节点（节点3）
TEST_F(Tongsuan1dFullMeshFourNodesMigrateResumeMultiblockScenario, ShmMigrateResumeMultiblockMasterRestart)
{
    ubse::it::tests::mem_borrow::RunShmMigrateResumeMultiblockMasterRestart(Cluster());
}
