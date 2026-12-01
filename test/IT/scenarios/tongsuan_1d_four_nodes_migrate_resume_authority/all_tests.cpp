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

using ubse::it::infra::Tongsuan1dFullMeshFourNodesMigrateResumeAuthorityScenario;

// 迁移主备切换续跑：迁移进行中kill旧主，新主对账完成后登记恢复会话并续跑至SUCCESS；
// 旧主回归standby后migrate_get返回唯一权威进度，重复迁移到当前导出节点被拒
TEST_F(Tongsuan1dFullMeshFourNodesMigrateResumeAuthorityScenario, ShmMigrateResumeAfterMasterSwitch)
{
    ubse::it::tests::mem_borrow::RunShmMigrateResumeAfterMasterSwitch(Cluster());
}
