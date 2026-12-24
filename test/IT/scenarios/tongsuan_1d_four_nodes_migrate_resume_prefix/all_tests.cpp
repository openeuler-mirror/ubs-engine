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

using ubse::it::infra::Tongsuan1dFullMeshFourNodesMigrateResumePrefixScenario;

// 部分提交续跑：migrated_memids=1后kill旧主，续跑不重拷贝、计数单调不减，终态SUCCESS
TEST_F(Tongsuan1dFullMeshFourNodesMigrateResumePrefixScenario, ShmMigrateResumeWithCommittedPrefix)
{
    ubse::it::tests::mem_borrow::RunShmMigrateResumeWithCommittedPrefix(Cluster());
}
