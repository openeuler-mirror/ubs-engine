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
#include <algorithm>

#include "ubse_math_util.h"
#include "ubse_mem_scheduler_ext_adapter.h"
#include "ubse_mem_scheduler_impl.h"
#include "ubse_node_controller.h"

namespace ubse::mem::scheduler {

UBSE_DEFINE_THIS_MODULE("ubse_mem_scheduler");

using ubse::common::def::UbseResult;

// 与头文件 extern 声明对齐的唯一定义点; 不能放匿名命名空间, 否则与命名空间作用域声明在 TU 内形成二义
thread_local bool g_inSchedulerCallback = false;

namespace {

using NumaInfoPtr = SchedulerNumaInfo*;

constexpr uint64_t BYTES_PER_GB = 1024 * 1024 * 1024;

void FillFromNumaList(const std::vector<NumaInfoPtr>& numaList, const ScoredNode& node, const SchedulerRequest& request,
                      adapter_plugins::mmi::UbseMemAlgoResult& algoResult, uint64_t& remaining)
{
    uint64_t blockSize = 0;
    if (!ubse::utils::SizeMb2Byte(algoResult.blockSize, blockSize)) {
        blockSize = 1; // 转换溢出时退化为不按块对齐
    }
    auto highWatermarkOpt = request.GetParamOpt<size_t>("highWatermark");
    uint64_t waterLine = static_cast<uint64_t>(highWatermarkOpt.value_or(MAX_PERCENT));
    for (const auto& numaInfo : numaList) {
        if (remaining == 0) {
            break;
        }
        uint64_t available = (numaInfo->GetAvailableLendSize(waterLine) / blockSize) * blockSize;
        if (available < blockSize) {
            continue;
        }
        // requestSize_(remaining) 已按 blockSize 对齐，min 结果天然块对齐
        uint64_t borrowSize = std::min(available, remaining);
        UBSE_LOG_INFO << "Add algoResult export numaInfo, nodeId=" << node.nodeId << ", socketId=" << node.socketId
                      << ", numaId=" << numaInfo->GetNumaId() << ", borrowSize=" << borrowSize;

        algoResult.exportNumaInfos.push_back({.nodeId = node.nodeId,
                                              .socketId = static_cast<int>(node.socketId),
                                              .numaId = static_cast<int64_t>(numaInfo->GetNumaId()),
                                              .size = borrowSize});

        if (request.requestMode_ == RequestMode::BORROW) {
            UBSE_LOG_INFO << "Add algoResult import numaInfo, nodeId=" << request.importNodeId_
                          << ", socketId=" << node.socketId << ", borrowSize=" << borrowSize;
            algoResult.importNumaInfos.push_back({.nodeId = request.importNodeId_,
                                                  .socketId = static_cast<int>(node.socketId),
                                                  .numaId = static_cast<int64_t>(numaInfo->GetNumaId()),
                                                  .size = borrowSize});
        }
        remaining = (remaining >= borrowSize) ? (remaining - borrowSize) : 0;
    }
}

std::vector<NumaInfoPtr> GetSortedNumaList(SchedulerNodeManager* nodeInfo, const NodeId& nodeId, SocketId socketId)
{
    auto socketInfo = nodeInfo->GetSocketInfo(nodeId, socketId);
    if (socketInfo == nullptr) {
        return {};
    }
    std::vector<NumaInfoPtr> numaList;
    for (const auto& numaEntry : socketInfo->GetAllNumaInfos()) {
        numaList.push_back(numaEntry.second.get());
    }
    std::sort(numaList.begin(), numaList.end(),
              [](NumaInfoPtr a, NumaInfoPtr b) { return a->GetMemFreeSize() > b->GetMemFreeSize(); });
    return numaList;
}

} // namespace

SchedulerImpl::SchedulerImpl()
    : nodeInfo_(std::make_unique<SchedulerNodeManager>()),
      account_(std::make_unique<SchedulerAccountManager>())
{
    nodeInfo_->SetAccountManager(account_.get());
    account_->SetNodeManager(nodeInfo_.get());
    filterManager_ = std::make_unique<SchedulerFilterManager>(nodeInfo_.get(), account_.get());
    scoreManager_ = std::make_unique<SchedulerScoreManager>(nodeInfo_.get(), account_.get());
}

SchedulerImpl::~SchedulerImpl() = default;

UbseResult SchedulerImpl::Init()
{
    {
        std::lock_guard<std::mutex> lock{lock_};
        if (initialized_) {
            UBSE_LOG_INFO << "Mem-scheduler already initialized";
            return UBSE_OK;
        }
    }
    using ubse::nodeController::UbseNodeController;
    // Lambda 延迟获取单例引用是安全的：GetInstance() 基于 magic static，
    // C++11 保证线程安全构造；每次回调时获取引用确保不会使用悬挂引用。
    auto ret = UbseNodeController::GetInstance().RegClusterStateNotifyHandler(
        [](const ubse::nodeController::UbseNodeInfo& nodeInfo) {
            return SchedulerImpl::GetInstance().NodeObjChangeHandler(nodeInfo);
        });
    if (ret != UBSE_OK) {
        return ret;
    }
    std::lock_guard<std::mutex> lock{lock_};
    if (initialized_) {
        return UBSE_OK;
    }
    filterManager_->Init();
    scoreManager_->Init();
    nodeInfo_->InitPageSize();
    nodeInfo_->InitRadiusConfig();
    nodeInfo_->InitSchedulerMode();
    initialized_ = true;
    UBSE_LOG_INFO << "Mem-scheduler inits successfully";
    return UBSE_OK;
}

void SchedulerImpl::ClearCache()
{
    std::lock_guard<std::mutex> lock{lock_};
    nodeInfo_->Clear();
    account_->Clear();
    UBSE_LOG_INFO << "Clear cache done";
}

UbseResult SchedulerImpl::NodeObjChangeHandler(const UbseNodeInfo& nodeInfo)
{
    if (g_inSchedulerCallback) {
        UBSE_LOG_ERROR << "reentrant node update call detected, skip to avoid self-deadlock";
        return UBSE_SCHEDULER_ERROR_REENTRANT;
    }
    SchedulerCallbackGuard cbGuard;
    std::lock_guard<std::mutex> lock{lock_};
    auto ret = nodeInfo_->UpdateNodeInfo(nodeInfo);
    return ret;
}

bool SchedulerImpl::HasNodeCache(const NodeId& nodeId)
{
    std::lock_guard<std::mutex> lock{lock_};
    return nodeInfo_->GetNodeInfo(nodeId) != nullptr;
}

UbseResult SchedulerImpl::ScheduleBorrow(const SchedulerRequest& request,
                                         adapter_plugins::mmi::UbseMemAlgoResult& algoResult)
{
    UBSE_LOG_INFO << "Schedule borrow request begin, name=" << request.name_
                  << ", requestNodeId=" << request.requestNodeId_;
    // 防御: Build* 校验失败返回的空请求不得进入调度, 空 filter 链会无条件放行所有候选节点
    if (request.filterNames_.empty()) {
        UBSE_LOG_ERROR << "borrow request filter chain is empty, reject";
        return UBSE_SCHEDULER_ERROR_INVAL;
    }
    // 请求侧 opt-in 校验: 扩展名既非内置也非插件注册时 fail-fast,
    // 避免"拼错/插件未加载却静默按默认链执行"的隐性降级
    for (const auto& name : request.filterNames_) {
        if (!filterManager_->IsBuiltinFilter(name) && FindExtFilter(name) == nullptr) {
            UBSE_LOG_ERROR << "Request filter name '" << name << "' not builtin and not registered, reject request";
            return UBSE_SCHEDULER_ERROR_INVAL;
        }
    }
    for (const auto& name : request.scoreNames_) {
        if (!scoreManager_->IsBuiltinScore(name) && FindExtScore(name) == nullptr) {
            UBSE_LOG_ERROR << "Request score name '" << name << "' not builtin and not registered, reject request";
            return UBSE_SCHEDULER_ERROR_INVAL;
        }
    }
    auto numaScoreNames = request.GetParamOpt<std::vector<std::string>>("extraNumaScoreNames");
    if (numaScoreNames.has_value()) {
        for (const auto& name : *numaScoreNames) {
            if (!IsExtNumaScoreRegistered(name)) {
                UBSE_LOG_ERROR << "Request numa score name '" << name << "' not registered, reject request";
                return UBSE_SCHEDULER_ERROR_INVAL;
            }
        }
    }
    // 扩展名单必须是插件命名空间: 内置名只能由请求字段/默认链启用, 混入 extras 视为配置错误拒绝。
    // 注册器已预留内置名(ReserveFilterName/ReserveScoreName), 插件不可能注册到内置名, 拒绝是安全的
    auto extraFilterNames = request.GetParamOpt<std::vector<std::string>>("extraFilterNames");
    if (extraFilterNames.has_value()) {
        for (const auto& name : *extraFilterNames) {
            if (filterManager_->IsBuiltinFilter(name)) {
                UBSE_LOG_ERROR << "Extra filter name '" << name << "' is a builtin filter, reject request";
                return UBSE_SCHEDULER_ERROR_INVAL;
            }
        }
    }
    auto extraScoreNames = request.GetParamOpt<std::vector<std::string>>("extraScoreNames");
    if (extraScoreNames.has_value()) {
        for (const auto& name : *extraScoreNames) {
            if (scoreManager_->IsBuiltinScore(name)) {
                UBSE_LOG_ERROR << "Extra score name '" << name << "' is a builtin score, reject request";
                return UBSE_SCHEDULER_ERROR_INVAL;
            }
        }
    }
    auto nodeMap = nodeController::UbseNodeController::GetInstance().GetAllNodes();
    auto ret = nodeInfo_->UpdateAllNumaMemInfo(nodeMap);
    if (ret != UBSE_OK) {
        return ret;
    }
    ret = nodeInfo_->UpdateAllLinkInfo(nodeMap);
    if (ret != UBSE_OK) {
        return ret;
    }
    auto nodes = nodeInfo_->GetAllNodes();

    ret = filterManager_->FilterNodes(nodes, request);
    if (ret != UBSE_OK) {
        return ret;
    }
    if (nodes.empty()) {
        // 只要还有节点未完成初始化对账，就保守地返回 RECONCILE，
        // 若该节点长期无法完成初始化对账，上层会持续收到可重试错误。
        auto allNodes = nodeInfo_->GetAllNodes();
        for (const auto& node : allNodes) {
            auto nodePtr = nodeInfo_->GetNodeInfo(node.nodeId);
            if (nodePtr && nodePtr->GetClusterState() == UbseNodeClusterState::UBSE_NODE_SMOOTHING &&
                !nodePtr->IsReadyForScheduling()) {
                UBSE_LOG_INFO << "Node " << node.nodeId
                              << " is in SMOOTHING state and initial ledger is not complete, will retry";
                return UBSE_SCHEDULER_ERROR_NODE_RECONCILE;
            }
        }
        // 区分 801/803: 以最小合法请求(import 节点 1 个 blockSize, 真实请求按其向上对齐, 与上层
        // 拆分下限同源)对全量节点重放完整 filter 链, 直接复用真实 filter 实例与判据(谓词零复制,
        // filter 链演进自动纳入, 借入节点/角色冲突等结构排除由链自身处理)。探针链仍剩节点 →
        // 最小块有处安放, 拆小可救 → 803(上层拆分 fallback); 探针链也剔光 → 连最小合法请求
        // 都无处安放, 拆小无益 → 801
        uint64_t probeSize = ONE_M; // import 节点 blockSize 不可得时回退 1MB(仍 ≤ 合法块下限, 不会误 801)
        uint64_t probeBlockBytes = 0;
        uint32_t probeBlockMb =
            SchedulerRequest::GetRequestNodeBlockSize(request.importNodeId_, request.requestNodeId_, nodeInfo_.get());
        if (probeBlockMb != 0 && ubse::utils::SizeMb2Byte(probeBlockMb, probeBlockBytes)) {
            probeSize = probeBlockBytes;
        }
        SchedulerRequest probeRequest = request;
        probeRequest.requestSize_ = probeSize;
        probeRequest.SetParam(kSilentReplayParam, true);
        auto probeNodes = nodeInfo_->GetAllNodes();
        filterManager_->FilterNodes(probeNodes, probeRequest);
        if (probeNodes.empty()) {
            UBSE_LOG_ERROR << "All nodes filtered out, can not schedule borrow request";
            return UBSE_SCHEDULER_ERROR_NO_NODE_CAN_LEND;
        }
        UBSE_LOG_ERROR << "No socket can hold request size=" << request.requestSize_
                       << ", but probe(min 1 blockSize) chain keeps " << probeNodes.size()
                       << " node(s), smaller request feasible, can not schedule borrow request";
        return UBSE_SCHEDULER_ERROR_SIZE_EXCEED_LEND;
    }
    std::vector<ScoredNode> results;
    ret = scoreManager_->ScoreAndRank(nodes, request, results, 1);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Score and rank nodes failed, ret=" << ret;
        return ret;
    }
    if (results.empty()) {
        UBSE_LOG_ERROR << "Score and rank nodes failed, no valid nodes";
        return UBSE_ERROR;
    }
    return FillAlgoResult(request, results[0], algoResult);
}

UbseResult SchedulerImpl::SelectNumaForAddr(const SchedulerRequest& request,
                                            const adapter_plugins::mmi::UbseMemLenderInfo& lenderInfo,
                                            adapter_plugins::mmi::UbseMemAlgoResult& algoResult)
{
    const NodeId importNodeId = request.importNodeId_;

    // ADDR 借用：精确大小，不需要 blockSize 对齐；不需要检查内存容量
    uint64_t borrowSize = request.requestSize_;

    UBSE_LOG_INFO << "Add addr borrow algoResult export numaInfo, nodeId=" << lenderInfo.nodeId
                  << ", socketId=" << algoResult.attachSocketId << ", numaId=" << lenderInfo.numaId
                  << ", borrowSize=" << borrowSize;

    algoResult.exportNumaInfos.push_back({.nodeId = lenderInfo.nodeId,
                                          .socketId = static_cast<int>(algoResult.attachSocketId),
                                          .numaId = static_cast<int64_t>(lenderInfo.numaId),
                                          .size = borrowSize});
    if (request.requestMode_ == RequestMode::BORROW) {
        algoResult.importNumaInfos.push_back({.nodeId = importNodeId,
                                              .socketId = static_cast<int>(algoResult.attachSocketId),
                                              .numaId = static_cast<int64_t>(lenderInfo.numaId),
                                              .size = borrowSize});
    }
    return UBSE_OK;
}

UbseResult SchedulerImpl::SelectNumaByLenderInfo(const SchedulerRequest& request,
                                                 const adapter_plugins::mmi::UbseMemLenderInfo& lenderInfo,
                                                 adapter_plugins::mmi::UbseMemAlgoResult& algoResult)
{
    const NodeId importNodeId = request.importNodeId_;

    uint64_t blockSize = 0;
    if (!ubse::utils::SizeMb2Byte(algoResult.blockSize, blockSize)) {
        blockSize = 1; // 转换溢出时退化为不按块对齐
    }
    uint64_t borrowSize = ((lenderInfo.lender_size + blockSize - 1) / blockSize) * blockSize;
    UBSE_LOG_INFO << "Add algoResult export numaInfo, nodeId=" << lenderInfo.nodeId
                  << ", socketId=" << algoResult.attachSocketId << ", numaId=" << lenderInfo.numaId
                  << ", borrowSize=" << borrowSize;

    algoResult.exportNumaInfos.push_back({.nodeId = lenderInfo.nodeId,
                                          .socketId = static_cast<int>(algoResult.attachSocketId),
                                          .numaId = static_cast<int64_t>(lenderInfo.numaId),
                                          .size = borrowSize});
    if (request.requestMode_ == RequestMode::BORROW) {
        UBSE_LOG_INFO << "Add algoResult import numaInfo, nodeId=" << importNodeId
                      << ", socketId=" << algoResult.attachSocketId << ", borrowSize=" << borrowSize;
        algoResult.importNumaInfos.push_back({.nodeId = importNodeId,
                                              .socketId = static_cast<int>(algoResult.attachSocketId),
                                              .numaId = static_cast<int64_t>(lenderInfo.numaId),
                                              .size = borrowSize});
    }
    return UBSE_OK;
}

UbseResult SchedulerImpl::SelectNumaByFreeMemory(const SchedulerRequest& request, const ScoredNode& node,
                                                 adapter_plugins::mmi::UbseMemAlgoResult& algoResult)
{
    auto numaList = GetSortedNumaList(nodeInfo_.get(), node.nodeId, node.socketId);
    if (numaList.empty()) {
        return UBSE_ERROR;
    }
    // 插件 NUMA 评分 opt-in 后重排 socket 内 NUMA 选择顺序; 失败视为请求失败, 与 socket score 一致
    auto extRet = SortNumasByExtScore(*nodeInfo_, node.nodeId, node.socketId, request, numaList);
    if (extRet == ExtNumaSortResult::kError) {
        UBSE_LOG_ERROR << "Sort numas by ext score failed, nodeId=" << node.nodeId << ", socketId=" << node.socketId;
        return UBSE_ERROR;
    }

    uint64_t remaining = request.requestSize_;
    FillFromNumaList(numaList, node, request, algoResult, remaining);
    if (remaining > 0) {
        UBSE_LOG_ERROR << "SelectNumaByFreeMemory insufficient, remaining=" << remaining;
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

UbseResult SchedulerImpl::SelectNumaByReliable(const SchedulerRequest& request, const ScoredNode& node,
                                               adapter_plugins::mmi::UbseMemAlgoResult& algoResult)
{
    auto allNumas = GetSortedNumaList(nodeInfo_.get(), node.nodeId, node.socketId);
    if (allNumas.empty()) {
        return UBSE_ERROR;
    }

    auto borrowInfo = account_->GetNumaBorrowInfo(node.nodeId, node.socketId, request.importNodeId_);

    auto sortByBorrowerCount = [&](NumaInfoPtr a, NumaInfoPtr b) {
        auto aIt = borrowInfo.borrowerCount.find(a->GetNumaId());
        auto bIt = borrowInfo.borrowerCount.find(b->GetNumaId());
        uint32_t aCount = (aIt != borrowInfo.borrowerCount.end()) ? aIt->second : 0;
        uint32_t bCount = (bIt != borrowInfo.borrowerCount.end()) ? bIt->second : 0;
        if (aCount != bCount) {
            return aCount < bCount;
        }
        return a->GetMemFreeSize() > b->GetMemFreeSize();
    };

    std::vector<NumaInfoPtr> providedNumas;
    std::vector<NumaInfoPtr> notProvidedNumas;
    for (const auto& numa : allNumas) {
        if (borrowInfo.borrowedByRequestor.count(numa->GetNumaId())) {
            providedNumas.push_back(numa);
        } else {
            notProvidedNumas.push_back(numa);
        }
    }
    std::sort(providedNumas.begin(), providedNumas.end(), sortByBorrowerCount);
    std::sort(notProvidedNumas.begin(), notProvidedNumas.end(), sortByBorrowerCount);

    // 插件 NUMA 评分 opt-in 后重排两组内 NUMA 选择顺序; 失败视为请求失败, 与 SelectNumaByFreeMemory 一致
    auto reorderByExtScore = [&](std::vector<SchedulerNumaInfo*>& numaList) {
        auto extRet = SortNumasByExtScore(*nodeInfo_, node.nodeId, node.socketId, request, numaList);
        return extRet != ExtNumaSortResult::kError;
    };
    if (!reorderByExtScore(providedNumas) || !reorderByExtScore(notProvidedNumas)) {
        UBSE_LOG_ERROR << "Sort numas by ext score failed, nodeId=" << node.nodeId << ", socketId=" << node.socketId;
        return UBSE_ERROR;
    }

    uint64_t remaining = request.requestSize_;
    FillFromNumaList(providedNumas, node, request, algoResult, remaining);
    FillFromNumaList(notProvidedNumas, node, request, algoResult, remaining);

    if (remaining > 0) {
        UBSE_LOG_ERROR << "SelectNumaByReliable failed, remaining=" << remaining;
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

UbseResult SchedulerImpl::FillAlgoResult(const SchedulerRequest& request, const ScoredNode& node,
                                         adapter_plugins::mmi::UbseMemAlgoResult& algoResult)
{
    auto nodeInfo = nodeInfo_->GetNodeInfo(node.nodeId);
    if (nodeInfo == nullptr) {
        return UBSE_ERROR;
    }
    algoResult.blockSize = nodeInfo->GetBlockSize();
    if (algoResult.blockSize == 0) {
        UBSE_LOG_ERROR << "Algo result block size is 0, nodeId=" << node.nodeId;
        return UBSE_ERROR;
    }
    algoResult.attachSocketId = node.socketId;
    UBSE_LOG_INFO << "Add algoResult, attachSocketId=" << algoResult.attachSocketId
                  << ", blockSize=" << algoResult.blockSize;

    auto lenderInfosOpt = request.GetParamOpt<std::vector<adapter_plugins::mmi::UbseMemLenderInfo>>("lenderInfos");
    if (lenderInfosOpt.has_value() && !lenderInfosOpt->empty() && (*lenderInfosOpt)[0].numaId != UINT32_MAX) {
        const auto& lenderInfos = *lenderInfosOpt;
        // ADDR 借用走专用路径：不检查内存容量，不走 blockSize 对齐
        if (request.GetParamOpt<bool>("isAddr").value_or(false)) {
            return SelectNumaForAddr(request, lenderInfos[0], algoResult);
        }
        // 同一 (nodeId, numaId) 的多个 lender 聚合为单个导出：逐 lender 生成会重复对齐
        // blockSize 放大总容量，且超出 MMI 单次借用支持的导出数量上限(exportNumaInfos<=2)
        std::vector<adapter_plugins::mmi::UbseMemLenderInfo> mergedLenders;
        for (const auto& li : lenderInfos) {
            if (li.numaId == UINT32_MAX) {
                continue;
            }
            auto it = std::find_if(mergedLenders.begin(), mergedLenders.end(),
                                   [&li](const auto& m) { return m.nodeId == li.nodeId && m.numaId == li.numaId; });
            if (it != mergedLenders.end()) {
                if (!ubse::utils::SafeAdd(it->lender_size, li.lender_size, it->lender_size)) {
                    UBSE_LOG_ERROR << "lender_size overflow when merging identical lenders";
                    return UBSE_ERROR;
                }
            } else {
                mergedLenders.push_back(li);
            }
        }
        for (const auto& li : mergedLenders) {
            auto ret = SelectNumaByLenderInfo(request, li, algoResult);
            if (ret != UBSE_OK) {
                return ret;
            }
        }
        return UBSE_OK;
    }

    auto lenderBalanceOpt = request.GetParamOpt<bool>("lenderBalance");
    if (lenderBalanceOpt.has_value() && lenderBalanceOpt.value() && request.requestMode_ == RequestMode::BORROW) {
        return SelectNumaByReliable(request, node, algoResult);
    }

    return SelectNumaByFreeMemory(request, node, algoResult);
}

} // namespace ubse::mem::scheduler
