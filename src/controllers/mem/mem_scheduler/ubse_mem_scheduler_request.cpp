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
#include "ubse_mem_scheduler_request.h"

#include <algorithm>

#include "ubse_logger.h"
#include "ubse_math_util.h"
#include "ubse_mem_scheduler_ext.h"
#include "ubse_mem_scheduler_node_manager.h"

namespace ubse::mem::scheduler {
UBSE_DEFINE_THIS_MODULE("ubse_mem_scheduler");

namespace {
// 同平面优先评分权重: 从 wBalance 中分出, 保持权重总和不变
constexpr double AFFINITY_SCORE_WEIGHT = 0.1;

// 插件扩展名称的合法上界: 与 UBSE_SCHED_EXT_NAME_MAX 对齐, 避免无界字符串进 filter/score 链
constexpr size_t kMaxExtNameLen = UBSE_SCHED_EXT_NAME_MAX;
// 每类扩展名称数量上界: 数量压到个位数后 std::find 去重的 O(n²) 自然消失, 不再放大调度热点
constexpr size_t kMaxExtNamesPerKind = 8;

// 校验扩展名单: 数量上界 + 单名长度上界, 不合法返回 false(调用方拒绝请求)
bool ValidateExtNameList(const std::string& kind, const std::vector<std::string>& names)
{
    if (names.size() > kMaxExtNamesPerKind) {
        UBSE_LOG_ERROR << "extra " << kind << " count=" << names.size() << " exceeds limit " << kMaxExtNamesPerKind;
        return false;
    }
    for (const auto& name : names) {
        // 与注册侧同界: Register* 拒绝 len >= UBSE_SCHED_EXT_NAME_MAX, 超长名称进链也必然无法注册
        if (name.empty() || name.size() >= kMaxExtNameLen) {
            UBSE_LOG_ERROR << "extra " << kind << " name length invalid, len=" << name.size();
            return false;
        }
    }
    return true;
}

uint64_t AlignRequestSize(uint64_t size, uint32_t blockSizeMb)
{
    // blockSizeMb 为 0 表示未获取到对齐粒度，保持原始值；
    if (size == 0 || blockSizeMb == 0) {
        return size;
    }
    uint64_t blockBytes = 0;
    if (!ubse::utils::SizeMb2Byte(blockSizeMb, blockBytes)) {
        UBSE_LOG_WARN << "blockSizeMb=" << blockSizeMb << " overflow when converting to bytes, keep raw size=" << size;
        return size;
    }
    uint64_t aligned = 0;
    if (!ubse::utils::SafeAdd(size, blockBytes - 1, aligned)) {
        UBSE_LOG_WARN << "requestSize=" << size << " overflow when aligning to blockSize=" << blockSizeMb
                      << "MB, keep raw size";
        return size;
    }
    return (aligned / blockBytes) * blockBytes;
}

} // namespace

uint32_t SchedulerRequest::GetRequestNodeBlockSize(const NodeId& importNodeId, const NodeId& requestNodeId,
                                                   SchedulerNodeManager* info)
{
    if (info == nullptr) {
        return 0;
    }
    const auto& sizeNodeId = importNodeId.empty() ? requestNodeId : importNodeId;
    auto* reqNode = info->GetNodeInfo(sizeNodeId);
    if (reqNode == nullptr) {
        UBSE_LOG_WARN << "Failed to find node info for requestSize align, nodeId=" << sizeNodeId
                      << ", requestSize stays unaligned";
        return 0;
    }
    return reqNode->GetBlockSize();
}

SchedulerRequest SchedulerRequest::BuildFromFdBorrow(const adapter_plugins::mmi::UbseMemFdBorrowReq& req,
                                                     SchedulerNodeManager* info)
{
    SchedulerRequest schedulerReq;
    schedulerReq.name_ = req.name;
    schedulerReq.requestNodeId_ = req.requestNodeId;
    schedulerReq.importNodeId_ = req.importNodeId;
    schedulerReq.requestSize_ = AlignRequestSize(
        req.size, GetRequestNodeBlockSize(schedulerReq.importNodeId_, schedulerReq.requestNodeId_, info));

    schedulerReq.filterNames_ = {
        "ConfigConsistencyFilter", "RoleConflictFilter",     "LenderRoleFilter",   "GroupFilter",
        "ProviderFilter",          "NodeStateFilter",        "RadiusBorrowFilter", "RadiusLenderFilter",
        "LendCountFilter",         "TopoReachabilityFilter", "MaxLentSizeFilter",  "SharedPoolFilter",
        "FreeMemoryFilter"};
    if (!req.candidateNodeList.empty()) {
        schedulerReq.provideNodes_ = req.candidateNodeList;
        schedulerReq.filterNames_.emplace_back("RequestedProvidersFilter");
    }

    if (!req.lenderLocs.empty()) {
        std::vector<adapter_plugins::mmi::UbseMemLenderInfo> lenderInfos;
        for (size_t i = 0; i < req.lenderLocs.size(); ++i) {
            adapter_plugins::mmi::UbseMemLenderInfo info{};
            info.nodeId = req.lenderLocs[i].nodeId;
            info.numaId = req.lenderLocs[i].numaId;
            if (i >= req.lenderSizes.size()) {
                UBSE_LOG_WARN << "lenderSizes.size()=" << req.lenderSizes.size()
                              << " < lenderLocs.size()=" << req.lenderLocs.size() << ", lender[" << i
                              << "] has no size, defaulting to 0";
            }
            info.lender_size = (i < req.lenderSizes.size()) ? req.lenderSizes[i] : 0;
            lenderInfos.push_back(info);
        }
        schedulerReq.params_["lenderInfos"] = lenderInfos;
        schedulerReq.filterNames_.emplace_back("SpecifiedLenderFilter");
    }

    schedulerReq.requestMode_ = RequestMode::BORROW;

    return schedulerReq;
}

SchedulerRequest SchedulerRequest::BuildFromNumaBorrow(const adapter_plugins::mmi::UbseMemNumaBorrowReq& req,
                                                       SchedulerNodeManager* info)
{
    SchedulerRequest schedulerReq;
    schedulerReq.name_ = req.name;
    schedulerReq.importNodeId_ = req.importNodeId;
    schedulerReq.requestNodeId_ = req.requestNodeId;
    schedulerReq.requestSize_ = AlignRequestSize(
        req.size, GetRequestNodeBlockSize(schedulerReq.importNodeId_, schedulerReq.requestNodeId_, info));
    size_t highWatermark = req.highWatermark;
    if (highWatermark > MAX_PERCENT) {
        UBSE_LOG_WARN << "highWatermark=" << highWatermark << " exceeds MAX_PERCENT, capping to " << MAX_PERCENT;
        highWatermark = MAX_PERCENT;
    }
    schedulerReq.params_["highWatermark"] = highWatermark;

    schedulerReq.filterNames_ = {
        "ConfigConsistencyFilter", "RoleConflictFilter",     "LenderRoleFilter",   "GroupFilter",
        "ProviderFilter",          "NodeStateFilter",        "RadiusBorrowFilter", "RadiusLenderFilter",
        "LendCountFilter",         "TopoReachabilityFilter", "MaxLentSizeFilter",  "SharedPoolFilter",
        "FreeMemoryFilter"};

    if (req.linkInfo.lenderSocketId != -1) {
        schedulerReq.params_["linkInfo"] = req.linkInfo;
        schedulerReq.filterNames_.emplace_back("SpecifiedLinkFilter");
    }
    // port/socket 与 numa 可同时指定，两个约束需分别过滤，不能互斥
    if (!req.lenderLocs.empty()) {
        std::vector<adapter_plugins::mmi::UbseMemLenderInfo> lenderInfos;
        for (size_t i = 0; i < req.lenderLocs.size(); ++i) {
            adapter_plugins::mmi::UbseMemLenderInfo info{};
            info.nodeId = req.lenderLocs[i].nodeId;
            info.numaId = req.lenderLocs[i].numaId;
            if (i >= req.lenderSizes.size()) {
                UBSE_LOG_WARN << "lenderSizes.size()=" << req.lenderSizes.size()
                              << " < lenderLocs.size()=" << req.lenderLocs.size() << ", lender[" << i
                              << "] has no size, defaulting to 0";
            }
            info.lender_size = (i < req.lenderSizes.size()) ? req.lenderSizes[i] : 0;
            lenderInfos.push_back(info);
        }
        schedulerReq.params_["lenderInfos"] = lenderInfos;
        schedulerReq.filterNames_.emplace_back("SpecifiedLenderFilter");
    }
    if (!req.candidateNodeList.empty()) {
        schedulerReq.provideNodes_ = req.candidateNodeList;
        schedulerReq.filterNames_.emplace_back("RequestedProvidersFilter");
    }
    if (req.srcSocket != -1) {
        schedulerReq.params_["affinitySocketId"] = req.srcSocket;
        if (req.samePlanePrefer) {
            // 同平面优先: 评分加权而非严格过滤 (SetupFromNodeConf 据此挂载 SocketAffinityScore)
            schedulerReq.params_["samePlanePrefer"] = true;
        } else {
            schedulerReq.filterNames_.emplace_back("SocketAffinityFilter");
        }
    }
    // 进链前做数量/长度上界校验: 超量/超长名称直接拒绝请求, 避免把 filter/score 链放大成调度热点
    if (!ValidateExtNameList("filterNames", req.extraFilterNames) ||
        !ValidateExtNameList("scoreNames", req.extraScoreNames) ||
        !ValidateExtNameList("numaScoreNames", req.extraNumaScoreNames)) {
        return SchedulerRequest{};
    }
    // 插件自定义过滤器追加在默认链末尾; 与已有过滤器重名的(含内置名)跳过, 避免重复执行。
    // 内置名是否混入扩展名单由 ScheduleBorrow 校验拒绝(扩展名必须是插件命名空间)
    for (const auto& filterName : req.extraFilterNames) {
        if (std::find(schedulerReq.filterNames_.begin(), schedulerReq.filterNames_.end(), filterName) !=
            schedulerReq.filterNames_.end()) {
            UBSE_LOG_WARN << "extra filter name '" << filterName << "' duplicates default chain, skipped";
            continue;
        }
        schedulerReq.filterNames_.emplace_back(filterName);
    }
    // 原始扩展名单入参, 供 ScheduleBorrow 做扩展命名空间校验
    if (!req.extraFilterNames.empty()) {
        schedulerReq.params_["extraFilterNames"] = req.extraFilterNames;
    }
    if (!req.extraScoreNames.empty()) {
        schedulerReq.params_["extraScoreNames"] = req.extraScoreNames;
    }
    if (!req.extraNumaScoreNames.empty()) {
        schedulerReq.params_["extraNumaScoreNames"] = req.extraNumaScoreNames;
    }

    schedulerReq.requestMode_ = RequestMode::BORROW;

    return schedulerReq;
}

SchedulerRequest SchedulerRequest::BuildFromAddrBorrow(const adapter_plugins::mmi::UbseMemAddrBorrowReq& req)
{
    SchedulerRequest schedulerReq;
    schedulerReq.name_ = req.name;
    schedulerReq.requestNodeId_ = req.requestNodeId;
    schedulerReq.importNodeId_ = req.importNodeId;
    schedulerReq.requestSize_ = 0;
    for (const auto& addr : req.exportAddrList) {
        if (!ubse::utils::SafeAdd(schedulerReq.requestSize_, addr.size, schedulerReq.requestSize_)) {
            UBSE_LOG_ERROR << "requestSize overflow when summing exportAddrList";
            schedulerReq.requestSize_ = UINT64_MAX / 2;
            break;
        }
    }

    schedulerReq.filterNames_ = {"LenderRoleFilter", "NodeStateFilter", "RoleConflictFilter"};

    if (req.dstSocket != -1 && req.dstNuma != -1 && !req.exportAddrList.empty()) {
        std::vector<adapter_plugins::mmi::UbseMemLenderInfo> lenderInfos;
        adapter_plugins::mmi::UbseMemLenderInfo info{};
        info.nodeId = req.exportNodeId;
        info.socketId = static_cast<uint32_t>(req.dstSocket);
        info.numaId = static_cast<uint32_t>(req.dstNuma);
        lenderInfos.push_back(info);
        schedulerReq.params_["lenderInfos"] = lenderInfos;
        schedulerReq.filterNames_.emplace_back("SpecifiedLenderFilter");
    }

    schedulerReq.requestMode_ = RequestMode::BORROW;
    schedulerReq.params_["isAddr"] = true;

    return schedulerReq;
}

SchedulerRequest SchedulerRequest::BuildFromShareBorrow(const adapter_plugins::mmi::UbseMemShareBorrowReq& req,
                                                        SchedulerNodeManager* info)
{
    SchedulerRequest schedulerReq;
    schedulerReq.name_ = req.name;
    schedulerReq.requestNodeId_ = req.requestNodeId;
    schedulerReq.requestSize_ = AlignRequestSize(
        req.size, GetRequestNodeBlockSize(schedulerReq.importNodeId_, schedulerReq.requestNodeId_, info));
    schedulerReq.provideNodes_ = req.providerList;

    if (req.withAffinity.enableCreateWithAffinity) {
        schedulerReq.params_["affinitySocketId"] = static_cast<int>(req.withAffinity.affinitySocketId);
    }

    schedulerReq.filterNames_ = {"ConfigConsistencyFilter", "LenderRoleFilter", "ProviderFilter",
                                 "NodeStateFilter",         "LendCountFilter",  "TopoReachabilityFilter",
                                 "MaxLentSizeFilter",       "SharedPoolFilter", "FreeMemoryFilter"};
    if (!req.isMigrate) {
        schedulerReq.params_["shmRegion"] = req.shmRegion;
        schedulerReq.filterNames_.emplace_back("RegionFilter");
    }
    if (!req.providerList.empty()) {
        schedulerReq.filterNames_.emplace_back("RequestedProvidersFilter");
    }
    if (req.withAffinity.enableCreateWithAffinity) {
        schedulerReq.filterNames_.emplace_back("SocketAffinityFilter");
    }
    if (req.lenderInfo.lender_size != 0) {
        std::vector<adapter_plugins::mmi::UbseMemLenderInfo> lenderInfos;
        lenderInfos.push_back(req.lenderInfo);
        schedulerReq.params_["lenderInfos"] = lenderInfos;
        schedulerReq.filterNames_.emplace_back("SpecifiedLenderFilter");
    }

    schedulerReq.requestMode_ = RequestMode::SHARE;

    return schedulerReq;
}

SchedulerRequest SchedulerRequest::SetupFromNodeConf(SchedulerRequest&& req, SchedulerNodeManager* info)
{
    if (req.requestMode_ == RequestMode::SHARE) {
        req.scoreNames_ = {"LatencyScore", "RegionBalanceScore", "BalanceScore", "ShareReliabilityScore",
                           "DivideNumaScore"};
        req.weights_ = ScoreWeights::ForShare();
        return std::move(req);
    }
    auto mode = info->GetSchedulerMode();
    switch (mode) {
        case SchedulerMode::FreePriority:
            req.scoreNames_ = {"LatencyScore", "RegionBalanceScore", "BalanceScore", "BorrowReliabilityScore",
                               "DivideNumaScore"};
            req.weights_ = ScoreWeights::ForBorrow();
            break;
        case SchedulerMode::ReliabilityPriority:
            req.scoreNames_ = {"LatencyScore", "RegionBalanceScore", "BalanceScore", "ReliabilityBalanceScore",
                               "DivideNumaScore"};
            req.weights_ = ScoreWeights::ForLenderBalance();
            req.params_["lenderBalance"] = true;
            break;
        case SchedulerMode::PerformancePriority:
            req.scoreNames_ = {"LatencyScore",           "RegionBalanceScore",   "BalanceScore",
                               "BorrowReliabilityScore", "BorrowBandwidthScore", "DivideNumaScore"};
            req.weights_ = ScoreWeights::ForPerformancePriority();
            req.params_["schedulerMode"] = std::string("performance-priority");
            break;
        default:
            break;
    }
    // 同平面优先(非必须): 挂载同平面评分, 权重从主评分中分出
    if (req.params_.find("samePlanePrefer") != req.params_.end()) {
        req.scoreNames_.emplace_back("SocketAffinityScore");
        req.weights_.wAffinity = AFFINITY_SCORE_WEIGHT;
        req.weights_.wBalance -= AFFINITY_SCORE_WEIGHT;
    }
    // 插件自定义评分器追加在模式默认评分之后, 权重取注册时声明的默认值;
    // 与已有评分器重名的(含内置名)跳过, 避免双重加权
    auto extraScoreNames = req.GetParamOpt<std::vector<std::string>>("extraScoreNames");
    if (extraScoreNames.has_value()) {
        for (const auto& scoreName : *extraScoreNames) {
            if (std::find(req.scoreNames_.begin(), req.scoreNames_.end(), scoreName) != req.scoreNames_.end()) {
                UBSE_LOG_WARN << "extra score name '" << scoreName << "' duplicates default scores, skipped";
                continue;
            }
            req.scoreNames_.emplace_back(scoreName);
        }
    }
    return std::move(req);
}

} // namespace ubse::mem::scheduler
