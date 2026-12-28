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

using ubse::it::infra::Tongsuan1dFullMeshFourNodesMigrateResumeGetScenario;

// 恢复窗口轮询：kill旧主重启，窗口内高频轮询migrate_get校验状态/计数不回退，续跑至SUCCESS
TEST_F(Tongsuan1dFullMeshFourNodesMigrateResumeGetScenario, ShmMigrateResumeGetProgressDuringRecovery)
{
    ubse::it::tests::mem_borrow::RunShmMigrateResumeGetProgressDuringRecovery(Cluster());
}
