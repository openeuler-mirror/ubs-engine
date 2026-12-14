/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * ubs-engine is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#include "ubse_mem_cabinet_ledger_agg.h"

#include <atomic>
#include <set>
#include <string>
#include <vector>

#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_logger_module.h"
#include "ubse_mem_cabinet_ledger_util.h"
#include "ubse_mem_controller_msg.h"
#include "ubse_node_controller.h"
#include "ubse_node_controller_util.h"
#include "message/ubse_mem_cabinet_ledger_serial.h"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");
using namespace ubse::context;
using namespace ubse::mem::serial;
using namespace ubse::serial;
using namespace ubse::nodeController;

namespace {
// 0x001A 单飞标志：同一时刻仅服务一条聚合查询，占用中立即回 BUSY
std::atomic<bool> g_cabinetAggInFlight{false};

// RAII 单飞守卫：BUSY/异常路径均保证归还
class AggSingleFlightGuard {
public:
    AggSingleFlightGuard() = default;
    ~AggSingleFlightGuard()
    {
        g_cabinetAggInFlight.store(false);
    }
    AggSingleFlightGuard(const AggSingleFlightGuard&) = delete;
    AggSingleFlightGuard& operator=(const AggSingleFlightGuard&) = delete;
};

// 一致观察：请求方柜主与选举拓扑不一致时仅打 WARN，不拦截
void ObserveRequesterConsistency(const UbseCabinetLedgerQueryReq& request)
{
    if (request.requesterMasterNodeId.empty()) {
        return;
    }
    election::HaTopologyInfo topology{};
    if (GetClosHaTopology(topology) != UBSE_OK) {
        return;
    }
    for (const auto& group : topology.groups) {
        if (group.groupId == std::to_string(request.requesterGroupId) &&
            group.groupMasterId != request.requesterMasterNodeId) {
            UBSE_LOG_WARN << "[CLOS_CAB] action=agg_query requester=" << request.requesterMasterNodeId
                          << " group=" << request.requesterGroupId << " topologyMaster=" << group.groupMasterId
                          << " result=requester_mismatch";
            return;
        }
    }
}

// 采集单个柜内节点并打三态标签：确认故障不采集、RPC 失败 SKIPPED、成功现拉后按请求柜过滤
UbseCabinetLedgerItem CollectOneMember(const std::string& nodeId, const std::set<std::string>& requesterPeers)
{
    UbseCabinetLedgerItem item{};
    item.nodeId = nodeId;
    const auto nodeInfo = UbseNodeController::GetInstance().GetNodeById(nodeId);
    if (nodeInfo.nodeId.empty()) {
        // 中心视图缺节点按不可达处理，SKIPPED 而非 CONFIRMED_FAULT：缺席才等于采集失败，不得当空账本
        item.status = UbseCollectStatus::SKIPPED;
        UBSE_LOG_WARN << "[CLOS_CAB] action=collect_node nodeId=" << nodeId << " result=node_not_in_view";
        return item;
    }
    if (IsConfirmedFaultClusterState(nodeInfo.clusterState)) {
        // FAULT/PRE_BMC/UNKNOWN 节点不采集，交由请求方按既有清理条件收敛
        item.status = UbseCollectStatus::CONFIRMED_FAULT;
        return item;
    }
    // INIT/SMOOTHING 等其余状态正常采集：能应答即账本完整；必须现拉节点账本，不读柜主副本
    NodeMemDebtInfo info{};
    if (CollectLedge(nodeId, info) != UBSE_OK) {
        item.status = UbseCollectStatus::SKIPPED;
        UBSE_LOG_WARN << "[CLOS_CAB] action=collect_node nodeId=" << nodeId << " result=collect_failed";
        return item;
    }
    item.debtInfo = FilterDebtInfoByPeerNodeIds(info, requesterPeers, PeerFilterMode::KEEP_IN_SET);
    item.status = UbseCollectStatus::SUCCESS;
    return item;
}

// 聚合应答主体：单飞闸门 + 柜内串行采集，逐成员产出条目
UbseResult CollectCabinetItems(const UbseCabinetLedgerQueryReq& request, std::vector<UbseCabinetLedgerItem>& items)
{
    if (!IsServingMasterRole()) {
        UBSE_LOG_ERROR << "[CLOS_CAB] action=agg_query result=not_cabinet_master";
        return UBSE_ERROR;
    }
    bool inFlight = false;
    if (!g_cabinetAggInFlight.compare_exchange_strong(inFlight, true)) {
        // 占用中立即回 BUSY，不排队、不阻塞 worker 线程；请求方该柜整体按 SKIPPED 处理
        UBSE_LOG_WARN << "[CLOS_CAB] action=agg_query requester=" << request.requesterMasterNodeId
                      << " result=cabinet_busy";
        return UBSE_MEMCONTROLLER_ERROR_CABINET_BUSY;
    }
    const AggSingleFlightGuard guard{};
    ObserveRequesterConsistency(request);
    const auto selfGroupId = UbseNodeController::GetInstance().GetCurNode().groupId;
    if (request.requesterGroupId == 0 || request.requesterGroupId == selfGroupId) {
        // 请求柜号为默认值 0（拓扑未就绪/倒换期）或等于本柜：禁止按错误柜投影出"成功但被裁剪"的账本，
        // 整体失败让请求方整柜遮蔽，宁慢勿误删
        UBSE_LOG_WARN << "[CLOS_CAB] action=agg_query requester=" << request.requesterMasterNodeId
                      << " group=" << request.requesterGroupId << " selfGroup=" << selfGroupId
                      << " result=invalid_requester_group";
        return UBSE_ERROR;
    }
    const auto requesterMembers = GetCabinetMemberNodeIds(request.requesterGroupId);
    if (requesterMembers.empty()) {
        // 请求柜成员未知时禁止按空集合过滤回"全空账本"：整体失败让请求方整柜遮蔽，宁慢勿误删
        UBSE_LOG_WARN << "[CLOS_CAB] action=agg_query group=" << request.requesterGroupId
                      << " result=requester_members_unknown";
        return UBSE_ERROR;
    }
    const std::set<std::string> requesterPeers(requesterMembers.begin(), requesterMembers.end());
    const auto members = GetCabinetMemberNodeIds(selfGroupId);
    if (members.empty()) {
        UBSE_LOG_WARN << "[CLOS_CAB] action=agg_query group=" << selfGroupId << " result=members_unknown";
        return UBSE_ERROR;
    }
    uint32_t skippedCnt = 0;
    uint32_t faultCnt = 0;
    for (const auto& nodeId : members) {
        if (g_globalStop.load()) {
            UBSE_LOG_WARN << "[CLOS_CAB] action=agg_query group=" << selfGroupId << " result=global_stop";
            return UBSE_ERROR;
        }
        auto item = CollectOneMember(nodeId, requesterPeers);
        skippedCnt += (item.status == UbseCollectStatus::SKIPPED) ? 1 : 0;
        faultCnt += (item.status == UbseCollectStatus::CONFIRMED_FAULT) ? 1 : 0;
        items.push_back(std::move(item));
    }
    UBSE_LOG_INFO << "[CLOS_CAB] action=agg_query group=" << selfGroupId
                  << " requester=" << request.requesterMasterNodeId << " items=" << items.size()
                  << " skipped=" << skippedCnt << " fault=" << faultCnt;
    return UBSE_OK;
}
} // namespace

UbseResult CabinetLedgerQueryHandler(const UbseByteBuffer& req, UbseByteBuffer& resp)
{
    UbseCabinetLedgerQueryResp result{};
    result.ret = UBSE_ERROR;
    result.cabinetMasterNodeId = UbseNodeController::GetInstance().GetCurrentNodeId();

    UbseCabinetLedgerQueryReq request{};
    const bool reqValid = (req.data != nullptr && req.len > 0);
    if (!reqValid) {
        UBSE_LOG_ERROR << "[CLOS_CAB] action=agg_query result=empty_request";
    } else {
        UbseDeSerialization in(req.data, static_cast<uint32_t>(req.len));
        if (!UbseCabinetLedgerQueryReqDeserialization(in, request)) {
            UBSE_LOG_ERROR << "[CLOS_CAB] action=agg_query result=deserialize_failed";
        } else {
            result.ret = CollectCabinetItems(request, result.items);
            if (result.ret != UBSE_OK) {
                // 失败不回半份账本：global_stop 等中断路径可能已部分填充，清空避免消费方误用被裁剪的数据
                result.items.clear();
            }
        }
    }

    UbseSerialization out;
    UbseCabinetLedgerQueryRespSerialization(out, result);
    return UbseCabinetRespBuffer(out, resp);
}
} // namespace ubse::mem::controller
