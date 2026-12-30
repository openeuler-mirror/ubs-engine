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

#include "it_scenario_fixture.h"

// 通算1D双节点全互联场景（blockSize=512MiB）：同 tongsuan_1d_two_nodes，但通过
// ubse 配置项 obmm.memory.block.size=512(MB) 固定导出块大小为 512MiB。
// 用于验证 UMMU TID/ATE 容量模型对 blockSize 的依赖：blockSize 越大，同尺寸借用
// 的导出次数（TID 占用）越少，而 ATE 段占用（size/granuleSize）不变——256GiB 借用
// 在 512MiB 块下仅导出 512 次（TID 余 512），但 ate 段占满 128K（granule=0 → 2MiB/段）。
IT_DEFINE_SCENARIO(Tongsuan1dTwoNodesBlock512Scenario, MakeBuilder()
                                                           .Tongsuan()
                                                           .TwoNode()
                                                           .WithCerts()
                                                           .WithConfig("ubse.memory", "obmm.memory.block.size", "512")
                                                           .WithNodeConfig("1", "ubse.log", "log.level", "DEBUG")
                                                           .WithNodeConfig("2", "ubse.log", "log.level", "DEBUG")
                                                           .Start(cluster_))
