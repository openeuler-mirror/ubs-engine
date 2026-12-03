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

#include "it_scenario_fixture.h"

// 通算1D四节点场景：迁移主备切换续跑——旧主回归standby后权威进度校验。
// 迁移续跑用例含kill/重启节点与故障注入，独立成场景（独立集群生命周期）避免用例间状态污染。
IT_DEFINE_SCENARIO(Tongsuan1dFullMeshFourNodesMigrateResumeAuthorityScenario,
                   MakeBuilder().Tongsuan().FourNode().Start(cluster_))
