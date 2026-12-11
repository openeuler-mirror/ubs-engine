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

#ifndef UBSE_MEM_SCHEDULER_EXT_ADAPTER_H
#define UBSE_MEM_SCHEDULER_EXT_ADAPTER_H

#include <string>
#include <vector>

#include "scheduler_cache/ubse_mem_scheduler_numa_info.h"
#include "scheduler_filter/ubse_mem_scheduler_filter.h"
#include "scheduler_score/ubse_mem_scheduler_score.h"

namespace ubse::mem::scheduler {

// 插件扩展回调适配为调度过滤器/评分器; 名称未在扩展注册表中注册时返回 nullptr
SchedulerFilter* FindExtFilter(const std::string& name);
SchedulerScore* FindExtScore(const std::string& name);
// 扩展评分器注册时声明的默认权重, 未注册返回 0
double GetExtScoreWeight(const std::string& name);
// 扩展 NUMA 评分器是否已注册(请求 opt-in 名称校验用)
bool IsExtNumaScoreRegistered(const std::string& name);

// 插件 NUMA 评分对 socket 内 NUMA 列表的重排结果
enum class ExtNumaSortResult
{
    kNone,
    kReordered,
    kError
};

// 按请求 opt-in 的 NUMA 评分器对 numaList 稳定重排(总代价升序, 同值按空闲降序);
// 无 NUMA 评分介入时返回 kNone 保持原序, 插件回调失败返回 kError
ExtNumaSortResult SortNumasByExtScore(const SchedulerNodeManager& nodeInfo, const NodeId& nodeId, SocketId socketId,
                                      const SchedulerRequest& request, std::vector<SchedulerNumaInfo*>& numaList);

} // namespace ubse::mem::scheduler

#endif // UBSE_MEM_SCHEDULER_EXT_ADAPTER_H
