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

using ubse::it::infra::Tongsuan1dFullMeshFourNodesMigrateResumeDeferredScenario;

// 参与者离线延期：kill旧主（源导出节点1）不重启，恢复延期不登记会话（migrate_get返回MASTER_NOT_READY）；
// 节点1回归后自动续跑至SUCCESS
TEST_F(Tongsuan1dFullMeshFourNodesMigrateResumeDeferredScenario, ShmMigrateResumeDeferredWhenParticipantOffline)
{
    ubse::it::tests::mem_borrow::RunShmMigrateResumeDeferredWhenParticipantOffline(Cluster());
}

// 对账窗口禁止NOT_EXIST：迁移中kill主节点（非参与者）重启，新主对账窗口内高频轮询
// migrate_get/migrate_accept，全程不得返回NOT_EXIST(1007)，应答MASTER_NOT_READY(1045)；
// 对账收齐后会话恢复登记，续跑至SUCCESS
TEST_F(Tongsuan1dFullMeshFourNodesMigrateResumeDeferredScenario, ShmMigrateGetNoNotExistDuringMasterSwitch)
{
    ubse::it::tests::mem_borrow::RunShmMigrateGetNoNotExistDuringMasterSwitch(Cluster());
}
