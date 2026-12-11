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

#include "ubse_mem_scheduler_ext_adapter.h"

#include <algorithm>
#include <any>
#include <array>
#include <cmath>
#include <cstring>
#include <deque>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_mem_scheduler_ext.h"
#include "ubse_mem_scheduler_node_manager.h"
#include "ubse_sched_ext_registry.h"

namespace ubse::mem::scheduler {

UBSE_DEFINE_THIS_MODULE("ubse_mem_scheduler");

namespace {

// 请求参数视图的底层存储: params 数组与其引用的字符串都指向这里, 调用方须持有到回调结束
struct RequestViewStorage {
    std::deque<std::string> strings; // deque 增删不改已有元素地址, 保证字符串引用稳定
    std::vector<UbseSchedExtParam> params;
};

// 扁平编码分隔符: 结构体字段以 '\t' 分隔, 多条记录以 '\n' 分隔。
// 分隔符一旦出现在 ID(来自跨节点 RPC, 未经字符集校验)中, 插件侧按分隔符切分就会产生
// 记录数/字段数错位歧义, 必须在编码前 fail-closed 拒绝, 而不是让插件去猜
constexpr char kFieldSep = '\t';
constexpr char kRecordSep = '\n';

// 返回 true 表示 value 含结构分隔符, 不能安全拼入扁平编码
bool HasDelimiter(const std::string& value)
{
    return value.find(kFieldSep) != std::string::npos || value.find(kRecordSep) != std::string::npos;
}

std::string EncodeUint32Field(uint32_t value, uint32_t invalid)
{
    return value == invalid ? "" : std::to_string(value);
}

std::string EncodeIntField(int value, int invalid)
{
    return value == invalid ? "" : std::to_string(value);
}

// 返回 false 表示 values 含无法安全编码的元素, 调用方应拒绝该调度请求
bool JoinStrings(const std::vector<std::string>& values, std::string& joined)
{
    for (size_t i = 0; i < values.size(); ++i) {
        if (HasDelimiter(values[i])) {
            UBSE_LOG_ERROR << "ext param element contains '\\t' or '\\n', refuse to build ext view";
            return false;
        }
        if (i > 0) {
            joined += kRecordSep;
        }
        joined += values[i];
    }
    return true;
}

// 返回 false 表示含无法安全编码的 ID, 调用方应拒绝该调度请求
bool EncodeLenderInfos(const std::vector<adapter_plugins::mmi::UbseMemLenderInfo>& infos, std::string& encoded)
{
    for (size_t i = 0; i < infos.size(); ++i) {
        if (i > 0) {
            encoded += kRecordSep;
        }
        const auto& info = infos[i];
        if (HasDelimiter(info.nodeId)) {
            UBSE_LOG_ERROR << "lenderInfo nodeId contains '\\t' or '\\n', refuse to build ext view";
            return false;
        }
        encoded += info.nodeId;
        encoded += kFieldSep;
        encoded += EncodeUint32Field(info.socketId, UINT32_MAX);
        encoded += kFieldSep;
        encoded += EncodeUint32Field(info.numaId, UINT32_MAX);
        encoded += kFieldSep;
        encoded += EncodeUint32Field(info.portId, UINT32_MAX);
        encoded += kFieldSep;
        encoded += std::to_string(info.lender_size);
    }
    return true;
}

// 返回 false 表示含无法安全编码的 ID, 调用方应拒绝该调度请求
bool EncodeLinkInfo(const adapter_plugins::mmi::UbseMemLenderLinkInfo& info, std::string& encoded)
{
    if (HasDelimiter(info.lenderNode)) {
        UBSE_LOG_ERROR << "linkInfo lenderNode contains '\\t' or '\\n', refuse to build ext view";
        return false;
    }
    encoded = info.lenderNode;
    encoded += kFieldSep;
    encoded += EncodeIntField(info.lenderSocketId, adapter_plugins::mmi::INVALID_SOCKET_ID);
    encoded += kFieldSep;
    encoded += EncodeIntField(info.lenderPort, adapter_plugins::mmi::INVALID_PORT_ID);
    return true;
}

// 一条待落盘参数(按键升序排好后统一入池, 保证回调视角顺序确定)
struct ParamEntry {
    std::string key;
    int type;
    std::string value;
};

// 返回 false 表示请求含无法安全扁平编码的 ID(含 '\t'/'\\n' 分隔符), 调用方应拒绝该调度请求
bool ProjectRequestParams(const SchedulerRequest& request, RequestViewStorage& storage)
{
    std::vector<ParamEntry> entries;
    for (const auto& [key, value] : request.params_) {
        // highWatermark 已暴露在 requestView.highWatermark 标量字段, 避免重复键
        if (key == "highWatermark") {
            continue;
        }
        if (const auto* v = std::any_cast<size_t>(&value)) {
            entries.push_back({key, UBSE_SCHED_EXT_PARAM_UINT64, std::to_string(*v)});
        } else if (const auto* v = std::any_cast<int>(&value)) {
            entries.push_back({key, UBSE_SCHED_EXT_PARAM_INT, std::to_string(*v)});
        } else if (const auto* v = std::any_cast<bool>(&value)) {
            entries.push_back({key, UBSE_SCHED_EXT_PARAM_BOOL, *v ? "1" : "0"});
        } else if (const auto* v = std::any_cast<std::string>(&value)) {
            entries.push_back({key, UBSE_SCHED_EXT_PARAM_STR, *v});
        } else if (const auto* v = std::any_cast<std::vector<std::string>>(&value)) {
            std::string joined;
            if (!JoinStrings(*v, joined)) {
                return false;
            }
            entries.push_back({key, UBSE_SCHED_EXT_PARAM_STR_LIST, std::move(joined)});
        } else if (const auto* v = std::any_cast<std::vector<adapter_plugins::mmi::UbseMemLenderInfo>>(&value)) {
            std::string encoded;
            if (!EncodeLenderInfos(*v, encoded)) {
                return false;
            }
            entries.push_back({key, UBSE_SCHED_EXT_PARAM_LENDER_INFO_LIST, std::move(encoded)});
        } else if (const auto* v = std::any_cast<adapter_plugins::mmi::UbseMemLenderLinkInfo>(&value)) {
            std::string encoded;
            if (!EncodeLinkInfo(*v, encoded)) {
                return false;
            }
            entries.push_back({key, UBSE_SCHED_EXT_PARAM_LINK_INFO, std::move(encoded)});
        } else if (const auto* v = std::any_cast<adapter_plugins::mmi::UbseShmRegionDesc>(&value)) {
            // shmRegion 仅暴露共享域节点数摘要, 节点明细不进视图
            entries.push_back({key, UBSE_SCHED_EXT_PARAM_UINT64, std::to_string(v->nodeNum)});
        } else {
            UBSE_LOG_WARN << "ext request param '" << key << "' has unsupported type, skipped";
        }
    }
    // 合成键: 非 params_ 成员, 但属决策相关请求信息
    if (!request.provideNodes_.empty()) {
        std::string joined;
        if (!JoinStrings(request.provideNodes_, joined)) {
            return false;
        }
        entries.push_back({"candidateNodeList", UBSE_SCHED_EXT_PARAM_STR_LIST, std::move(joined)});
    }
    if (request.checkMode_) {
        entries.push_back({"checkMode", UBSE_SCHED_EXT_PARAM_BOOL, "1"});
    }
    std::sort(entries.begin(), entries.end(), [](const ParamEntry& a, const ParamEntry& b) { return a.key < b.key; });
    storage.params.reserve(entries.size());
    for (auto& entry : entries) {
        storage.strings.push_back(std::move(entry.key));
        const std::string& keyRef = storage.strings.back();
        storage.strings.push_back(std::move(entry.value));
        const std::string& valRef = storage.strings.back();
        storage.params.push_back({keyRef.c_str(), entry.type, valRef.c_str(), valRef.size()});
    }
    return true;
}

std::optional<UbseSchedExtRequestView> MakeRequestView(const SchedulerRequest& request, RequestViewStorage& storage)
{
    if (!ProjectRequestParams(request, storage)) {
        return std::nullopt;
    }
    UbseSchedExtRequestView view{};
    view.requestMode = (request.requestMode_ == RequestMode::SHARE) ? 1 : 0;
    view.requestNodeId = request.requestNodeId_.c_str();
    view.importNodeId = request.importNodeId_.c_str();
    view.requestSize = request.requestSize_;
    view.highWatermark = request.GetParamOpt<size_t>("highWatermark").value_or(MAX_PERCENT);
    view.params = storage.params.empty() ? nullptr : storage.params.data();
    view.paramCount = storage.params.size();
    return view;
}

// 回调视图的底层存储: 视图内的指针都指向这里, 必须由调用方持有到回调结束
struct SocketViewStorage {
    std::vector<UbseSchedExtNumaView> numas;
    std::vector<UbseSchedExtNumaMetric> metrics;
    std::string payloads;
    UbseSchedExtSocketView view{};
};

// 返回 false 表示调度缓存中缺少该 socket 数据: 三处使用点统一按"跳过该 socket 的扩展评估"处理,
// 不因单个 socket 缓存缺失而否决整次调度请求
bool BuildSocketView(const SchedulerNodeManager& nodeInfo, const NodeId& nodeId, SocketId socketId,
                     SocketViewStorage& storage)
{
    auto* nodeData = nodeInfo.GetNodeInfo(nodeId);
    if (nodeData == nullptr) {
        return false;
    }
    auto* socketData = nodeData->GetSocketInfo(socketId);
    if (socketData == nullptr) {
        return false;
    }
    const auto& numaInfos = socketData->GetAllNumaInfos();
    // 指标与载荷平铺到自有缓冲, 全部填充完再回填指针, 避免扩容导致悬垂
    std::vector<size_t> metricStarts;
    std::vector<size_t> payloadOffsets;
    storage.numas.reserve(numaInfos.size());
    metricStarts.reserve(numaInfos.size());
    for (const auto& [numaId, numaInfo] : numaInfos) {
        UbseSchedExtNumaView numaView{};
        numaView.numaId = numaInfo->GetNumaId();
        numaView.memTotal = numaInfo->GetMemTotalSize();
        numaView.memUsed = numaInfo->GetMemUsedSize();
        numaView.memFree = numaInfo->GetMemFreeSize();
        numaView.memLent = numaInfo->GetMemLentSize();
        numaView.memShared = numaInfo->GetMemSharedSize();
        metricStarts.push_back(storage.metrics.size());
        for (const auto& [moduleCode, payload] : numaInfo->GetExtMetrics()) {
            storage.metrics.push_back({moduleCode, nullptr, payload.size()});
            payloadOffsets.push_back(storage.payloads.size());
            storage.payloads.append(payload);
        }
        storage.numas.push_back(numaView);
    }
    for (size_t i = 0; i < storage.metrics.size(); ++i) {
        if (storage.metrics[i].payloadLen != 0) {
            storage.metrics[i].payload = storage.payloads.data() + payloadOffsets[i];
        }
    }
    for (size_t i = 0; i < storage.numas.size(); ++i) {
        size_t end = (i + 1 < metricStarts.size()) ? metricStarts[i + 1] : storage.metrics.size();
        storage.numas[i].metricCount = end - metricStarts[i];
        storage.numas[i].metrics = storage.numas[i].metricCount == 0 ? nullptr :
                                                                       storage.metrics.data() + metricStarts[i];
    }

    storage.view.nodeId = nodeId.c_str();
    storage.view.socketId = socketId;
    storage.view.maxLentSize = socketData->GetMaxLentSize();
    storage.view.lentCount = socketData->GetLentCount();
    storage.view.maxExportTimes = socketData->GetMaxExportTimes();
    storage.view.numas = storage.numas.data();
    storage.view.numaCount = storage.numas.size();
    return true;
}

// 回调执行结果: kRan=已执行, kInactive=条目已注销(active=false), kFailed=回调返回失败
enum class ExtInvokeResult
{
    kRan,
    kInactive,
    kFailed
};

// 返回 kRan 表示保留; active 已置 false(插件注销竞态窗口)时返回 kInactive, 按保留处理
ExtInvokeResult InvokeFilter(const std::shared_ptr<sched_ext::ExtFilterEntry>& entry,
                             const UbseSchedExtRequestView& request, const UbseSchedExtSocketView& socket,
                             std::string& reason)
{
    std::shared_lock<std::shared_mutex> callLock(entry->callMutex);
    if (!entry->active.load()) {
        return ExtInvokeResult::kInactive;
    }
    std::array<char, UBSE_SCHED_EXT_REASON_MAX> buf{};
    int ret = entry->fn(entry->ctx, &request, &socket, buf.data(), buf.size());
    // 插件回调契约未强制 NUL 终止, 按有界长度读取避免越界
    reason.assign(buf.data(), strnlen(buf.data(), buf.size()));
    return ret == 0 ? ExtInvokeResult::kRan : ExtInvokeResult::kFailed;
}

// 返回 kRan 表示已写入 cost; kInactive(插件注销竞态窗口)时调用方应跳过该评分器, 不得把初值当最优
ExtInvokeResult InvokeScore(const std::shared_ptr<sched_ext::ExtScoreEntry>& entry,
                            const UbseSchedExtRequestView& request, const UbseSchedExtSocketView& socket, double& cost,
                            std::string& reason)
{
    std::shared_lock<std::shared_mutex> callLock(entry->callMutex);
    if (!entry->active.load()) {
        return ExtInvokeResult::kInactive;
    }
    std::array<char, UBSE_SCHED_EXT_REASON_MAX> buf{};
    int ret = entry->fn(entry->ctx, &request, &socket, &cost, buf.data(), buf.size());
    // 插件回调契约未强制 NUL 终止, 按有界长度读取避免越界
    reason.assign(buf.data(), strnlen(buf.data(), buf.size()));
    return ret == 0 ? ExtInvokeResult::kRan : ExtInvokeResult::kFailed;
}

ExtInvokeResult InvokeNumaScore(const std::shared_ptr<sched_ext::ExtNumaScoreEntry>& entry,
                                const UbseSchedExtRequestView& request, const UbseSchedExtSocketView& socket,
                                const UbseSchedExtNumaView& numa, double& cost, std::string& reason)
{
    std::shared_lock<std::shared_mutex> callLock(entry->callMutex);
    if (!entry->active.load()) {
        return ExtInvokeResult::kInactive;
    }
    std::array<char, UBSE_SCHED_EXT_REASON_MAX> buf{};
    int ret = entry->fn(entry->ctx, &request, &socket, &numa, &cost, buf.data(), buf.size());
    // 插件回调契约未强制 NUL 终止, 按有界长度读取避免越界
    reason.assign(buf.data(), strnlen(buf.data(), buf.size()));
    return ret == 0 ? ExtInvokeResult::kRan : ExtInvokeResult::kFailed;
}

class ExtSchedulerFilter : public SchedulerFilter {
public:
    explicit ExtSchedulerFilter(std::string name) : name_(std::move(name)) {}

    UbseResult FilterNodes(std::vector<NodeInfo>& nodes, const SchedulerNodeManager& nodeInfo,
                           const SchedulerAccountManager& /*account*/, const SchedulerRequest& request) override
    {
        auto entry = sched_ext::SchedExtRegistry::GetInstance().FindFilter(name_);
        if (entry == nullptr) {
            RecordWarning("ext filter '" + name_ + "' not registered, skipped");
            return UBSE_OK;
        }
        RequestViewStorage requestStorage;
        auto requestViewOpt = MakeRequestView(request, requestStorage);
        if (!requestViewOpt.has_value()) {
            RecordError("ext filter '" + name_ + "' request view build failed (ID contains delimiter)");
            return UBSE_SCHEDULER_ERROR_INVAL;
        }
        const auto& requestView = *requestViewOpt;
        for (auto& node : nodes) {
            std::vector<SocketInfo> kept;
            kept.reserve(node.socketInfos.size());
            for (const auto& socket : node.socketInfos) {
                SocketViewStorage storage;
                if (!BuildSocketView(nodeInfo, node.nodeId, socket.socketId, storage)) {
                    RecordWarning("ext filter '" + name_ + "' missing socket cache, keep candidate nodeId=" +
                                  node.nodeId + ", socketId=" + std::to_string(socket.socketId));
                    kept.push_back(socket);
                    continue;
                }
                std::string reason;
                bool keep = false;
                try {
                    keep = InvokeFilter(entry, requestView, storage.view, reason) != ExtInvokeResult::kFailed;
                } catch (const std::exception& e) {
                    RecordError("ext filter '" + name_ + "' exception: " + e.what());
                    return UBSE_SCHEDULER_ERROR_INVAL;
                } catch (...) {
                    RecordError("ext filter '" + name_ + "' unknown exception");
                    return UBSE_SCHEDULER_ERROR_INVAL;
                }
                if (keep) {
                    kept.push_back(socket);
                    continue;
                }
                RecordReject(node.nodeId, reason.empty() ? ("rejected by " + name_) : reason);
            }
            node.socketInfos = std::move(kept);
        }
        RemoveEmptyNodes(nodes);
        return UBSE_OK;
    }

    [[nodiscard]] std::string GetName() const override
    {
        return name_;
    }

private:
    std::string name_;
};

class ExtSchedulerScore : public SchedulerScore {
public:
    explicit ExtSchedulerScore(std::string name) : name_(std::move(name)) {}

    UbseResult ScoreNodes(const std::vector<NodeInfo>& nodes, const SchedulerNodeManager& nodeInfo,
                          const SchedulerAccountManager& /*account*/, const SchedulerRequest& request,
                          std::vector<double>& scores) override
    {
        auto entry = sched_ext::SchedExtRegistry::GetInstance().FindScore(name_);
        if (entry == nullptr) {
            RecordWarning("ext score '" + name_ + "' not registered, skipped");
            return UBSE_OK;
        }
        RequestViewStorage requestStorage;
        auto requestViewOpt = MakeRequestView(request, requestStorage);
        if (!requestViewOpt.has_value()) {
            RecordError("ext score '" + name_ + "' request view build failed (ID contains delimiter)");
            return UBSE_ERROR;
        }
        const auto& requestView = *requestViewOpt;
        size_t idx = 0;
        for (const auto& node : nodes) {
            for (const auto& socket : node.socketInfos) {
                if (idx >= scores.size()) {
                    RecordError("ext score '" + name_ + "' index out of range");
                    return UBSE_ERROR;
                }
                SocketViewStorage storage;
                if (!BuildSocketView(nodeInfo, node.nodeId, socket.socketId, storage)) {
                    RecordWarning("ext score '" + name_ + "' missing socket cache, skip nodeId=" + node.nodeId +
                                  ", socketId=" + std::to_string(socket.socketId));
                    ++idx;
                    continue;
                }
                double cost = 0.0;
                std::string reason;
                ExtInvokeResult result = ExtInvokeResult::kInactive;
                try {
                    result = InvokeScore(entry, requestView, storage.view, cost, reason);
                } catch (const std::exception& e) {
                    RecordError("ext score '" + name_ + "' exception: " + e.what());
                    return UBSE_ERROR;
                } catch (...) {
                    RecordError("ext score '" + name_ + "' unknown exception");
                    return UBSE_ERROR;
                }
                if (result == ExtInvokeResult::kInactive) {
                    // 注销竞态窗口: 跳过该评分器, 不得把 cost 初值当"最优"写入
                    ++idx;
                    continue;
                }
                if (result == ExtInvokeResult::kFailed) {
                    RecordError("ext score '" + name_ + "' failed" + (reason.empty() ? "" : ": " + reason));
                    return UBSE_ERROR;
                }
                if (!std::isfinite(cost)) {
                    RecordError("ext score '" + name_ + "' non-finite cost: " + std::to_string(cost));
                    return UBSE_ERROR;
                }
                if (cost < 0.0 || cost > 1.0) {
                    UBSE_LOG_WARN << "ext score '" << name_ << "' cost out of [0,1]: " << cost << ", clamped to "
                                  << std::clamp(cost, 0.0, 1.0);
                }
                scores[idx] = std::clamp(cost, 0.0, 1.0);
                RecordScore(node.nodeId,
                            "socket=" + std::to_string(socket.socketId) + ", cost=" + std::to_string(cost));
                ++idx;
            }
        }
        return UBSE_OK;
    }

    [[nodiscard]] std::string GetName() const override
    {
        return name_;
    }

private:
    std::string name_;
};

// 适配器常驻进程生命周期: 注销只影响回调 active 状态, 已分发的裸指针始终有效
std::mutex g_extAdapterMutex;
std::unordered_map<std::string, std::unique_ptr<ExtSchedulerFilter>> g_extFilters;
std::unordered_map<std::string, std::unique_ptr<ExtSchedulerScore>> g_extScores;

} // namespace

SchedulerFilter* FindExtFilter(const std::string& name)
{
    if (sched_ext::SchedExtRegistry::GetInstance().FindFilter(name) == nullptr) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(g_extAdapterMutex);
    auto& adapter = g_extFilters[name];
    if (adapter == nullptr) {
        adapter = std::make_unique<ExtSchedulerFilter>(name);
    }
    return adapter.get();
}

SchedulerScore* FindExtScore(const std::string& name)
{
    if (sched_ext::SchedExtRegistry::GetInstance().FindScore(name) == nullptr) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(g_extAdapterMutex);
    auto& adapter = g_extScores[name];
    if (adapter == nullptr) {
        adapter = std::make_unique<ExtSchedulerScore>(name);
    }
    return adapter.get();
}

double GetExtScoreWeight(const std::string& name)
{
    auto entry = sched_ext::SchedExtRegistry::GetInstance().FindScore(name);
    return (entry != nullptr) ? entry->defaultWeight : 0.0;
}

bool IsExtNumaScoreRegistered(const std::string& name)
{
    return sched_ext::SchedExtRegistry::GetInstance().FindNumaScore(name) != nullptr;
}

ExtNumaSortResult SortNumasByExtScore(const SchedulerNodeManager& nodeInfo, const NodeId& nodeId, SocketId socketId,
                                      const SchedulerRequest& request, std::vector<SchedulerNumaInfo*>& numaList)
{
    auto namesOpt = request.GetParamOpt<std::vector<std::string>>("extraNumaScoreNames");
    if (!namesOpt.has_value() || namesOpt->empty()) {
        return ExtNumaSortResult::kNone;
    }
    SocketViewStorage storage;
    if (!BuildSocketView(nodeInfo, nodeId, socketId, storage)) {
        UBSE_LOG_WARN << "ext numa score missing socket cache, skip nodeId=" << nodeId << ", socketId=" << socketId;
        return ExtNumaSortResult::kNone;
    }
    RequestViewStorage requestStorage;
    auto requestViewOpt = MakeRequestView(request, requestStorage);
    if (!requestViewOpt.has_value()) {
        UBSE_LOG_ERROR << "ext numa score request view build failed (ID contains delimiter), nodeId=" << nodeId;
        return ExtNumaSortResult::kError;
    }
    const auto& requestView = *requestViewOpt;
    // numaId -> 加权总代价; 未评分的 NUMA 视为代价无穷大排最后
    std::unordered_map<uint32_t, double> totalCost;
    // 同名评分器只执行一次, 避免重复累加 defaultWeight 导致权重翻倍
    std::unordered_set<std::string> seenNames;
    for (const auto& name : *namesOpt) {
        if (!seenNames.insert(name).second) {
            UBSE_LOG_WARN << "ext numa score '" << name << "' duplicated in extraNumaScoreNames, skipped";
            continue;
        }
        auto entry = sched_ext::SchedExtRegistry::GetInstance().FindNumaScore(name);
        if (entry == nullptr) {
            UBSE_LOG_WARN << "ext numa score '" << name << "' not registered, skipped";
            continue;
        }
        for (size_t i = 0; i < storage.view.numaCount; ++i) {
            const auto& numaView = storage.view.numas[i];
            double cost = 0.0;
            std::string reason;
            ExtInvokeResult result = ExtInvokeResult::kInactive;
            try {
                result = InvokeNumaScore(entry, requestView, storage.view, numaView, cost, reason);
            } catch (const std::exception& e) {
                UBSE_LOG_ERROR << "ext numa score '" << name << "' exception: " << e.what();
                return ExtNumaSortResult::kError;
            } catch (...) {
                UBSE_LOG_ERROR << "ext numa score '" << name << "' unknown exception";
                return ExtNumaSortResult::kError;
            }
            if (result == ExtInvokeResult::kInactive) {
                // 注销竞态窗口: 该 NUMA 不计入本评分器代价
                continue;
            }
            if (result == ExtInvokeResult::kFailed) {
                UBSE_LOG_ERROR << "ext numa score '" << name << "' failed" << (reason.empty() ? "" : ": " + reason);
                return ExtNumaSortResult::kError;
            }
            if (!std::isfinite(cost) || !std::isfinite(entry->defaultWeight)) {
                UBSE_LOG_ERROR << "ext numa score '" << name << "' non-finite cost/weight, cost=" << cost
                               << ", defaultWeight=" << entry->defaultWeight;
                return ExtNumaSortResult::kError;
            }
            if (cost < 0.0 || cost > 1.0) {
                UBSE_LOG_WARN << "ext numa score '" << name << "' cost out of [0,1]: " << cost << ", clamped to "
                              << std::clamp(cost, 0.0, 1.0);
            }
            totalCost[numaView.numaId] += entry->defaultWeight * std::clamp(cost, 0.0, 1.0);
        }
    }
    if (totalCost.empty()) {
        return ExtNumaSortResult::kNone;
    }
    constexpr double kMaxCost = std::numeric_limits<double>::max();
    std::stable_sort(numaList.begin(), numaList.end(),
                     [&totalCost](const SchedulerNumaInfo* a, const SchedulerNumaInfo* b) {
                         auto aIt = totalCost.find(a->GetNumaId());
                         auto bIt = totalCost.find(b->GetNumaId());
                         double aCost = (aIt != totalCost.end()) ? aIt->second : kMaxCost;
                         double bCost = (bIt != totalCost.end()) ? bIt->second : kMaxCost;
                         if (aCost != bCost) {
                             return aCost < bCost;
                         }
                         return a->GetMemFreeSize() > b->GetMemFreeSize();
                     });
    return ExtNumaSortResult::kReordered;
}

} // namespace ubse::mem::scheduler
