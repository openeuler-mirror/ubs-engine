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

using ubse::it::infra::Tongsuan1dFullMeshFourNodesMigrateResumeFailScenario;

// 续跑失败保留：恢复窗口注入目标switch_end失败，续跑收敛FAILED且已提交块保留不回退、账本ABNORMAL、重建要求生效
TEST_F(Tongsuan1dFullMeshFourNodesMigrateResumeFailScenario, ShmMigrateResumeFailRollback)
{
    ubse::it::tests::mem_borrow::RunShmMigrateResumeFailRollback(Cluster());
}
