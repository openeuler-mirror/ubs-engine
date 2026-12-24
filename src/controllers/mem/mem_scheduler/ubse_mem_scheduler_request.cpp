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

#include "ubse_conf_module.h"
#include "ubse_context.h"
#include "ubse_logger.h"
#include "ubse_math_util.h"
#include "ubse_mem_scheduler_sub_health_mode.h"
#include "adapter_plugins/mti/ubse_smbios.h"

namespace ubse::mem::scheduler {
UBSE_DEFINE_THIS_MODULE("ubse_mem_scheduler");

namespace {

constexpr char CONF_MEM_SECTION[] = "ubse.memory";
constexpr char CONF_LENDER_BALANCE[] = "lender.balance";

bool IsLenderBalanceEnabled()
{
    auto confModule = context::UbseContext::GetInstance().GetModule<config::UbseConfModule>();
    if (confModule == nullptr) {
        return false;
    }
    bool lenderBalance = false;
    confModule->GetConf<bool>(CONF_MEM_SECTION, CONF_LENDER_BALANCE, lenderBalance);
    return lenderBalance;
}

// FD/NUMA 借用均需检查分组，按组网类型选择链路过滤器。
void SetBorrowFilters(SchedulerRequest& req, bool isClosType)
{
    req.params_["isClosType"] = isClosType;
    auto& filters = req.filterNames_;
    filters = {"ConfigConsistencyFilter", "RoleConflictFilter", "LenderRoleFilter",   "GroupFilter",
               "ProviderFilter",          "NodeStateFilter",    "RadiusBorrowFilter", "RadiusLenderFilter",
               "LendCountFilter"};
    filters.emplace_back(isClosType ? "LocalPortDownFilter" : "TopoReachabilityFilter");
    filters.insert(filters.end(), {"MaxLentSizeFilter", "FreeMemoryFilter"});
}

// 根据派生模式注入亚健康插件：EXCLUDE 追加 SubHealthFilter；WEIGHT 追加 SubHealthScore
// 且在非 lenderBalance 模式下切换为 WEIGHT 权重。lenderBalance 模式下保留权重，SubHealthScore 以 0 权重运行。
void ApplySubHealth(SchedulerRequest& req, bool lenderBalance)
{
    auto mode = ResolveSubHealthModeFromConfig();
    if (mode == SubHealthMode::DISABLED) {
        return;
    }
    if (mode == SubHealthMode::EXCLUDE) {
        req.filterNames_.emplace_back("SubHealthFilter");
        return;
    }
    // WEIGHT
    req.scoreNames_.emplace_back("SubHealthScore");
    if (!lenderBalance) {
        req.weights_ = ScoreWeights::ForBorrow(SubHealthMode::WEIGHT);
    }
}

} // namespace

SchedulerRequest SchedulerRequest::FromFdBorrowReq(const adapter_plugins::mmi::UbseMemFdBorrowReq& req)
{
    SchedulerRequest schedulerReq;
    schedulerReq.name_ = req.name;
    schedulerReq.requestNodeId_ = req.requestNodeId;
    schedulerReq.importNodeId_ = req.importNodeId;
    schedulerReq.requestSize_ = req.size;

    const bool isClosType = ubse::adapter_plugins::smbios::UbseSmbios::GetInstance().IsClosType();
    SetBorrowFilters(schedulerReq, isClosType);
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

    schedulerReq.scoreNames_ = {
        "LatencyScore", "RegionBalanceScore", "BalanceScore", "BorrowReliabilityScore", "DivideNumaScore",
    };
    bool lenderBalance = IsLenderBalanceEnabled();
    if (lenderBalance) {
        schedulerReq.scoreNames_[3] = "ReliabilityBalanceScore";
        schedulerReq.weights_ = ScoreWeights::ForLenderBalance();
    } else {
        schedulerReq.weights_ = ScoreWeights::ForBorrow();
    }
    ApplySubHealth(schedulerReq, lenderBalance);
    schedulerReq.requestMode_ = RequestMode::BORROW;

    return schedulerReq;
}

SchedulerRequest SchedulerRequest::FromNumaBorrowReq(const adapter_plugins::mmi::UbseMemNumaBorrowReq& req)
{
    SchedulerRequest schedulerReq;
    schedulerReq.name_ = req.name;
    schedulerReq.importNodeId_ = req.importNodeId;
    schedulerReq.requestNodeId_ = req.requestNodeId;
    schedulerReq.requestSize_ = req.size;
    // srcSocket=-1 表示无效，转成 SocketId 类型的无效值（与 SchedulerRequest 默认值一致）
    schedulerReq.importSocketId_ = req.srcSocket >= 0 ? static_cast<SocketId>(req.srcSocket) :
                                                        static_cast<SocketId>(-1);
    size_t highWatermark = req.highWatermark;
    if (highWatermark > MAX_PERCENT) {
        UBSE_LOG_WARN << "highWatermark=" << highWatermark << " exceeds MAX_PERCENT, capping to " << MAX_PERCENT;
        highWatermark = MAX_PERCENT;
    }
    schedulerReq.params_["highWatermark"] = highWatermark;

    const bool isClosType = ubse::adapter_plugins::smbios::UbseSmbios::GetInstance().IsClosType();
    SetBorrowFilters(schedulerReq, isClosType);

    if (req.linkInfo.lenderSocketId != -1) {
        schedulerReq.params_["linkInfo"] = req.linkInfo;
        schedulerReq.filterNames_.emplace_back("SpecifiedLinkFilter");
    } else if (!req.lenderLocs.empty()) {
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
        schedulerReq.filterNames_.emplace_back("SocketAffinityFilter");
        schedulerReq.params_["affinitySocketId"] = req.srcSocket;
    }

    schedulerReq.scoreNames_ = {
        "LatencyScore", "RegionBalanceScore", "BalanceScore", "BorrowReliabilityScore", "DivideNumaScore",
    };
    bool lenderBalance = IsLenderBalanceEnabled();
    if (lenderBalance) {
        schedulerReq.scoreNames_[3] = "ReliabilityBalanceScore";
        schedulerReq.weights_ = ScoreWeights::ForLenderBalance();
    } else {
        schedulerReq.weights_ = ScoreWeights::ForBorrow();
    }
    ApplySubHealth(schedulerReq, lenderBalance);
    schedulerReq.requestMode_ = RequestMode::BORROW;

    return schedulerReq;
}

SchedulerRequest SchedulerRequest::FromAddrBorrowReq(const adapter_plugins::mmi::UbseMemAddrBorrowReq& req)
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
    const bool isClosType = ubse::adapter_plugins::smbios::UbseSmbios::GetInstance().IsClosType();
    schedulerReq.params_["isClosType"] = isClosType;
    if (isClosType) {
        schedulerReq.filterNames_.emplace_back("LocalPortDownFilter");
        if (req.srcSocket >= 0) {
            schedulerReq.params_["affinitySocketId"] = req.srcSocket;
            schedulerReq.filterNames_.emplace_back("SocketAffinityFilter");
        }
    }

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

    schedulerReq.scoreNames_ = {
        "LatencyScore", "RegionBalanceScore", "BalanceScore", "BorrowReliabilityScore", "DivideNumaScore",
    };
    bool lenderBalance = IsLenderBalanceEnabled();
    if (lenderBalance) {
        schedulerReq.scoreNames_[3] = "ReliabilityBalanceScore";
        schedulerReq.weights_ = ScoreWeights::ForLenderBalance();
    } else {
        schedulerReq.weights_ = ScoreWeights::ForBorrow();
    }
    ApplySubHealth(schedulerReq, lenderBalance);
    schedulerReq.requestMode_ = RequestMode::BORROW;
    schedulerReq.params_["isAddr"] = true;

    return schedulerReq;
}

SchedulerRequest SchedulerRequest::FromShareBorrowReq(const adapter_plugins::mmi::UbseMemShareBorrowReq& req)
{
    SchedulerRequest schedulerReq;
    schedulerReq.name_ = req.name;
    schedulerReq.requestNodeId_ = req.requestNodeId;
    schedulerReq.requestSize_ = req.size;
    schedulerReq.provideNodes_ = req.providerList;
    schedulerReq.params_["shmRegion"] = req.shmRegion;

    if (req.withAffinity.enableCreateWithAffinity) {
        schedulerReq.params_["affinitySocketId"] = static_cast<int>(req.withAffinity.affinitySocketId);
    }

    const bool isClosType = ubse::adapter_plugins::smbios::UbseSmbios::GetInstance().IsClosType();
    schedulerReq.params_["isClosType"] = isClosType;
    auto& filters = schedulerReq.filterNames_;
    filters = {"ConfigConsistencyFilter", "LenderRoleFilter", "ProviderFilter",
               "NodeStateFilter",         "RegionFilter",     "LendCountFilter"};
    filters.emplace_back(isClosType ? "LocalPortDownFilter" : "TopoReachabilityFilter");
    filters.insert(filters.end(), {"MaxLentSizeFilter", "FreeMemoryFilter"});
    if (!req.providerList.empty()) {
        filters.emplace_back("RequestedProvidersFilter");
    }
    if (req.withAffinity.enableCreateWithAffinity) {
        filters.emplace_back("SocketAffinityFilter");
    }
    if (req.lenderInfo.lender_size != 0) {
        std::vector<adapter_plugins::mmi::UbseMemLenderInfo> lenderInfos;
        lenderInfos.push_back(req.lenderInfo);
        schedulerReq.params_["lenderInfos"] = lenderInfos;
        filters.emplace_back("SpecifiedLenderFilter");
    }

    schedulerReq.scoreNames_ = {
        "LatencyScore", "RegionBalanceScore", "BalanceScore", "ShareReliabilityScore", "DivideNumaScore",
    };
    schedulerReq.requestMode_ = RequestMode::SHARE;
    schedulerReq.weights_ = ScoreWeights::ForShare();

    return schedulerReq;
}

} // namespace ubse::mem::scheduler
