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

using ubse::it::infra::Tongsuan1dFullMeshFourNodesMigrateResumeSourceScenario;

// 源节点故障续跑：DATA_COPYING中kill源导出节点并重启，新主对账后续跑至SUCCESS
TEST_F(Tongsuan1dFullMeshFourNodesMigrateResumeSourceScenario, ShmMigrateResumeAfterKillSourceNode)
{
    ubse::it::tests::mem_borrow::RunShmMigrateResumeAfterKillSourceNode(Cluster());
}
