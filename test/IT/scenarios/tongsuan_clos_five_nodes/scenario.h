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

// 通算CLOS五节点场景：启动五节点CLOS集群，验证CLOS组网下FD/NUMA借用归还
// 1借入 + 4借出，每节点2chip(由socket_id 36/236区分)，每chip 2个NUMA×512GiB（共2TiB/节点），
// 所有节点 slotId 固定为 1（CLOS 不使用 slotId），lender 按 nodeId 解析
// cluster.pod.capability=2 → 5节点分3个逻辑机柜({1,2}/{3,4}/{5})，触发分层选举选出全局主，
// 借用请求才能走上转全局主的 CLOS 路径（UbseCheckWithoutGlobalMasterNodeId 返回 false）
// obmm.memory.block.size=1024(MB)：固定 1GiB block，cc 表项(4GiB)恰容纳 4 个 block，
// 2TiB/表 × 2 表/chip = 4TiB，小于4个借出节点总可借容量(8TiB)，可把表填满且容量仍有余
IT_DEFINE_SCENARIO(TongsuanClosFiveNodesScenario,
                   MakeBuilder()
                       .Tongsuan()
                       .Nodes({NodeSpec{"1", "127.0.0.2", 8082, 1}, NodeSpec{"2", "127.0.0.3", 8083, 1},
                               NodeSpec{"3", "127.0.0.4", 8084, 1}, NodeSpec{"4", "127.0.0.5", 8085, 1},
                               NodeSpec{"5", "127.0.0.6", 8086, 1}})
                       .MeshType(0x81)
                       .WithConfig("ubse.rpc", "cluster.pod.capability", "2")
                       .WithConfig("ubse.memory", "obmm.memory.block.size", "1024")
                       .Start(cluster_))
