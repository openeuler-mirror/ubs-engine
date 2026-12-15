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

#include "ubse_election_comm_mgr.h"
#include <algorithm>
#include <future>
#include <shared_mutex>
#include "ubse_com_module.h"
#include "ubse_context.h"
#include "ubse_election_module.h"
#include "ubse_election_node_mgr.h"
#include "ubse_election_pkt_simpo.h"
#include "ubse_election_reply_pkt_simpo.h"
#include "ubse_election_utils.h"
#include "ubse_event_module.h"
#include "ubse_lcne_module.h"
#include "ubse_node_controller.h"
#include "ubse_node_mgr.h"
#include "adapter_plugins/urma/ubse_urma_uvs.h"
#include "engine/ubse_com_engine.h"
#include "role/ubse_election_role_mgr.h"
namespace ubse::election {
using namespace ubse::context;
using namespace ubse::com;
using namespace ubse::election::message;
using namespace ubse::log;
using namespace ubse::event;
using namespace ubse::election::utils;
using namespace ubse::urma;
using namespace ubse::nodeMgr;
using namespace ubse::module;
using namespace ubse::utils;
using namespace ubse::message;
using namespace ubse::common::def;
UBSE_DEFINE_THIS_MODULE("ubse");

uint32_t UbseElectionCommMgr::Connect(const UBSE_ID_TYPE& dstIp)
{
    {
        std::shared_lock<std::shared_mutex> lock(mtx_);
        std::string dstIdTemp;
        for (auto& connectedNodeId : connectedIntraGroupNodes_) {
            if (UbseElectionNodeMgr::GetInstance().GetNodeIdByIp(dstIp, dstIdTemp) == UBSE_OK &&
                connectedNodeId == dstIdTemp) {
                return UBSE_OK;
            }
        }
    }
    UbseContext& ctx = UbseContext::GetInstance();
    auto ubseComModule = ctx.GetModule<UbseComModule>();
    if (ubseComModule == nullptr) {
        UBSE_LOG_ERROR << "[ELECTION] get UbseComModule failed";
        return UBSE_ERROR;
    }
    ConnectOption option;
    option.nodeId = dstIp;
    option.ip = dstIp;
    option.channelType = UbseChannelType::NORMAL;
    option.port = TCP_LISTEN_PORT;
    std::string remoteId;
    auto retCode = ubseComModule->ConnectWithOption(option, remoteId);
    if (retCode != UBSE_OK) {
        UBSE_LOG_WARN << "[ELECTION] Connect failed: " << option.ip;
    } else {
        {
            std::unique_lock<std::shared_mutex> writeLock(mtx_);
            UBSE_LOG_INFO << "[ELECTION] Connect successfully, nodeId = " << remoteId;
            if (UbseElectionNodeMgr::GetInstance().UpdateNodeIdWithConnect(dstIp, remoteId) == UBSE_OK) {
                connectedIntraGroupNodes_.emplace_back(remoteId);
            }
        }
    }
    return UBSE_OK;
}

uint32_t UbseElectionCommMgr::ConnectMasterNode(const UBSE_ID_TYPE& dstId, const UBSE_ID_TYPE& dstIp)
{
    std::string groupId;
    UbseElectionNodeMgr::GetInstance().GetGroupIdByNodeId(dstId, groupId);
    {
        std::shared_lock<std::shared_mutex> lock(interMgmtMastersMtx_);
        auto it = connectedInterMgmtMasters_.find(groupId);
        if (it != connectedInterMgmtMasters_.end() && it->second == dstId) {
            return UBSE_OK;
        }
    }
    UbseContext& ctx = UbseContext::GetInstance();
    auto ubseComModule = ctx.GetModule<UbseComModule>();
    if (ubseComModule == nullptr) {
        UBSE_LOG_ERROR << "[ELECTION] get UbseComModule failed";
        return UBSE_ERROR;
    }
    UBSE_ID_TYPE oldMasterId;
    {
        std::shared_lock<std::shared_mutex> lock(interMgmtMastersMtx_);
        auto it = connectedInterMgmtMasters_.find(groupId);
        if (it != connectedInterMgmtMasters_.end()) {
            oldMasterId = it->second;
        }
    }
    if (!oldMasterId.empty() && oldMasterId != dstId) {
        ubseComModule->RemoveChannel(oldMasterId, UbseChannelType::NORMAL);
        UBSE_LOG_INFO << "[ELECTION] Master changed for group " << groupId << ": " << oldMasterId << " -> " << dstId;
    }
    ConnectOption option;
    option.nodeId = dstId;
    option.ip = dstIp;
    option.channelType = UbseChannelType::NORMAL;
    option.port = TCP_LISTEN_PORT;
    std::string remoteId;
    auto retCode = ubseComModule->ConnectWithOption(option, remoteId);
    if (retCode != UBSE_OK) {
        UBSE_LOG_WARN << "[ELECTION] Connect master node failed: " << option.ip;
        return UBSE_ERROR;
    }
    {
        std::unique_lock<std::shared_mutex> writeLock(interMgmtMastersMtx_);
        UBSE_LOG_INFO << "[ELECTION] Connect master node successfully, nodeId = " << remoteId;
        connectedInterMgmtMasters_[groupId] = remoteId;
    }
    return UBSE_OK;
}

uint32_t UbseElectionCommMgr::ConnectForGroupMaster(const UBSE_ID_TYPE& dstId, const UBSE_ID_TYPE& dstIp)
{
    std::string groupId;
    UbseElectionNodeMgr::GetInstance().GetGroupIdByNodeId(dstId, groupId);
    UBSE_ID_TYPE oldNodeId;
    {
        std::shared_lock<std::shared_mutex> lock(interMgmtGroupLinkMtx_);
        auto it = interMgmtGrpLinkMap_.find(groupId);
        if (it != interMgmtGrpLinkMap_.end()) {
            if (it->second == dstId) {
                return UBSE_OK;
            }
            oldNodeId = it->second;
        }
    }
    UbseContext& ctx = UbseContext::GetInstance();
    auto ubseComModule = ctx.GetModule<UbseComModule>();
    if (ubseComModule == nullptr) {
        UBSE_LOG_ERROR << "[ELECTION] get UbseComModule failed";
        return UBSE_ERROR;
    }
    ConnectOption option;
    option.nodeId = dstId;
    option.ip = dstIp;
    option.channelType = UbseChannelType::NORMAL;
    option.port = TCP_LISTEN_PORT;
    std::string remoteId;
    auto retCode = ubseComModule->ConnectWithOption(option, remoteId);
    if (retCode != UBSE_OK) {
        UBSE_LOG_WARN << "[ELECTION] Connect failed: " << option.ip;
        return UBSE_ERROR;
    }
    // 成功后再断链
    if (!oldNodeId.empty() && oldNodeId != dstId && oldNodeId != remoteId) {
        ubseComModule->RemoveChannel(oldNodeId, UbseChannelType::NORMAL);
        UBSE_LOG_INFO << "[ELECTION] Discovery target changed for group " << groupId << ": " << oldNodeId << " -> "
                      << dstId;
    }
    {
        std::unique_lock<std::shared_mutex> writeLock(interMgmtGroupLinkMtx_);
        UBSE_LOG_INFO << "[ELECTION] Connect successfully, nodeId = " << remoteId;
        interMgmtGrpLinkMap_[groupId] = dstId;
    }
    return UBSE_OK;
}

uint32_t UbseElectionCommMgr::DisConnect(const UBSE_ID_TYPE& dstId)
{
    {
        std::shared_lock<std::shared_mutex> lock(mtx_);
        if (std::find(connectedIntraGroupNodes_.begin(), connectedIntraGroupNodes_.end(), dstId) ==
            connectedIntraGroupNodes_.end()) {
            UBSE_LOG_DEBUG << "[ELECTION] The node is disconnected , node_id = " << dstId;
            return UBSE_OK;
        }
    }

    UbseContext& ctx = UbseContext::GetInstance();
    auto ubseComModule = ctx.GetModule<UbseComModule>();
    if (ubseComModule == nullptr) {
        UBSE_LOG_ERROR << "[ELECTION] get UbseComModule failed";
        return UBSE_ERROR;
    }
    auto retCode = ubseComModule->RemoveChannel(dstId, UbseChannelType::NORMAL);
    if (retCode != UBSE_OK) {
        UBSE_LOG_ERROR << "[ELECTION] RemoveChannel failed";
    } else {
        {
            std::unique_lock<std::shared_mutex> writeLock(mtx_);
            UBSE_LOG_INFO << "[ELECTION] Remove successfully, nodeId = " << dstId;
            connectedIntraGroupNodes_.erase(
                std::remove(connectedIntraGroupNodes_.begin(), connectedIntraGroupNodes_.end(), dstId),
                connectedIntraGroupNodes_.end());
        }
    }
    return UBSE_OK;
}

uint32_t UbseElectionCommMgr::SendElectionPkt(UBSE_ID_TYPE destID, const ElectionPkt& pkt, ElectionReplyPkt& reply)
{
    UbseContext& ubseContext = UbseContext::GetInstance();
    auto ubseComModule = ubseContext.GetModule<UbseComModule>();
    if (ubseComModule == nullptr) {
        UBSE_LOG_ERROR << "[ELECTION] get ubseComModule failed";
        return UBSE_ERROR;
    }
    ElectionPkt electionPkt{pkt};
    UbseBaseMessagePtr electionSimpoPtr = new (std::nothrow) UbseElectionPktSimpo(electionPkt);
    if (electionSimpoPtr == nullptr) {
        UBSE_LOG_ERROR << "[ELECTION] Newing UbseElectionPktSimpo failed.";
        return UBSE_ERROR_NULLPTR;
    }
    // 需要定义一下ModuleCode和OpCode
    ubse::com::SendParam sendParam(destID, static_cast<uint16_t>(UbseModuleCode::ELECTION),
                                   static_cast<uint16_t>(UbseElectionOpCode::ELECTION_PKT), UbseChannelType::NORMAL);
    UbseBaseMessagePtr electionReplySimpoPtr = new (std::nothrow) UbseElectionReplyPktSimpo(reply);
    if (electionReplySimpoPtr == nullptr) {
        UBSE_LOG_ERROR << "[ELECTION] Newing UbseElectionReplyPktSimpo failed.";
        return UBSE_ERROR_NULLPTR;
    }
    auto future = std::async(std::launch::async, [ubseComModule, sendParam, electionSimpoPtr, electionReplySimpoPtr]() {
                      return ubseComModule->RpcSend(sendParam, electionSimpoPtr, electionReplySimpoPtr);
                  }).share();
    auto status = future.wait_for(std::chrono::seconds(UbseElectionNodeMgr::GetInstance().GetHeartBeatTime()));
    if (status == std::future_status::ready) {
        auto ret = future.get();
        // 将响应对象从原始指针转换为UbseResourceRpcResponseSimpo类型
        auto response = UbseBaseMessage::DeConvert<UbseElectionReplyPktSimpo>(electionReplySimpoPtr);
        // 获取响应结果
        reply = response->GetElectionReplyPkt();
        return ret;
        // 处理 ret
    } else {
        UBSE_LOG_ERROR << "[ELECTION] RpcSend dispatch timeout when send pkt to " << destID;
        return UBSE_ERROR;
    }
}

std::vector<UBSE_ID_TYPE> UbseElectionCommMgr::GetConnectedNodes() const
{
    std::shared_lock<std::shared_mutex> lock(mtx_);
    return connectedIntraGroupNodes_;
}

std::vector<UBSE_ID_TYPE> UbseElectionCommMgr::GetConnectedMasterNodes() const
{
    std::vector<UBSE_ID_TYPE> result;
    std::shared_lock<std::shared_mutex> lock(interMgmtMastersMtx_);
    for (const auto& kv : connectedInterMgmtMasters_) {
        result.push_back(kv.second);
    }
    return result;
}

std::unordered_map<std::string, UBSE_ID_TYPE> UbseElectionCommMgr::GetInterManagementGroupLinkMap() const
{
    std::shared_lock<std::shared_mutex> lock(interMgmtGroupLinkMtx_);
    return interMgmtGrpLinkMap_;
}

void UbseElectionCommMgr::ElectionNodeDownNotify(const std::string& nodeId)
{
    UBSE_ID_TYPE currentNodeId = nodeMgr::GetCurrentNode().nodeId;
    if (currentNodeId.empty()) {
        UBSE_LOG_ERROR << "[ELECTION] Get myself nodeId failed";
        return;
    }
    UBSE_ID_TYPE masterId = RoleMgr::GetInstance().GetRole()->GetMasterNode();
    if (masterId == currentNodeId) {
        RoleMgr::GetInstance().GetRole()->SetNodeDownStatus(nodeId);
    }

    if (RoleMgr::GetInstance().GetGlobalRole() != nullptr) {
        UBSE_ID_TYPE globalMasterId = RoleMgr::GetInstance().GetGlobalRole()->GetGlobalMasterNode();
        if (globalMasterId == currentNodeId) {
            RoleMgr::GetInstance().GetGlobalRole()->SetNodeDownStatus(nodeId);
        }
    }
}

UbseResult UbseElectionCommMgr::ElectionResponseHandler(std::string& eventId, std::string& eventMessage)
{
    std::vector<UBSE_ID_TYPE> allNodeIds;
    auto nodes = GetAllNodes();
    if (nodes.empty()) {
        UBSE_LOG_ERROR << "[ELECTION] GetAllNode failed.";
        return UBSE_ERROR;
    }
    for (const auto& node : nodes) {
        allNodeIds.push_back(node.nodeId);
    }
    std::vector<NodeLinkInfo> nodeLinkList;
    nodeLinkList = ParseEventMessage(eventMessage);
    for (auto it : nodeLinkList) {
        // 判断 it.nodeId 是否存在于 lcneNodes 中
        auto itFound = std::find_if(allNodeIds.begin(), allNodeIds.end(),
                                    [&it](const UBSE_ID_TYPE& nodeId) { return nodeId == it.nodeId; });
        if (itFound != allNodeIds.end()) {
            if (it.ubseLinkState == 1 && it.changeChType == "Normal") {
                ElectionNodeDownNotify(it.nodeId);
                UBSE_LOG_INFO << "[ELECTION] Event disconnect to node id is: " << it.nodeId
                              << ", eventId is: " << eventId;
                {
                    std::unique_lock<std::shared_mutex> writeLock(mtx_);
                    connectedIntraGroupNodes_.erase(
                        std::remove(connectedIntraGroupNodes_.begin(), connectedIntraGroupNodes_.end(), it.nodeId),
                        connectedIntraGroupNodes_.end());
                }
                UBSE_ID_TYPE groupId;
                UbseElectionNodeMgr::GetInstance().GetGroupIdByNodeId(it.nodeId, groupId);
                {
                    std::unique_lock<std::shared_mutex> writeLock(interMgmtGroupLinkMtx_);
                    interMgmtGrpLinkMap_.erase(groupId);
                }
                {
                    std::unique_lock<std::shared_mutex> writeLock(interMgmtMastersMtx_);
                    for (auto itMap = connectedInterMgmtMasters_.begin(); itMap != connectedInterMgmtMasters_.end();
                         ++itMap) {
                        if (itMap->second == it.nodeId) {
                            connectedInterMgmtMasters_.erase(itMap);
                            break;
                        }
                    }
                }
            }
        }
    }
    return UBSE_OK;
}

UbseResult UbseElectionCommMgr::ElectionFaultHandler(std::string& eventId, std::string& eventMessage)
{
    std::string faultNodeId;
    std::string faultType;
    if (!parseFaultEventMsg(eventMessage, faultNodeId, faultType)) {
        UBSE_LOG_ERROR << "[ELECTION] parse FaultEventMsg failed.";
        return UBSE_ERROR;
    }
    UBSE_LOG_INFO << "[ELECTION] Fault Event disconnect to nodeId=" << faultNodeId << ", faultType=" << faultType
                  << ", eventId is: " << eventId;
    if (faultType == "1007") {
        if (DisConnect(faultNodeId) != UBSE_OK) {
            UBSE_LOG_ERROR << "[ELECTION] DisConnect failed, nodeId=" << faultNodeId;
            return UBSE_ERROR;
        }
        ElectionNodeDownNotify(faultNodeId);
    }
    return UBSE_OK;
}

UbseResult UbseElectionCommMgr::ElectionTopoChangeHandler(std::string& eventId, std::string& eventMessage)
{
    UBSE_LOG_INFO << "[ELECTION] start to exec TopoChangeHandler, eventId = " << eventId;
    UbseElectionNodeMgr::GetInstance().ParseAllNodesVector();
    return UBSE_OK;
}

UbseResult UbseElectionCommMgr::NewChannelCB(const std::string& remoteIp, const std::string& remoteNodeId)
{
    // remoteInfo为对端IP
    UBSE_LOG_DEBUG << "[ELECTION] start to NCCB.";
    std::unordered_map<std::string, UBSE_ID_TYPE> nodeIpMap;
    if (UbseElectionNodeMgr::GetInstance().GetNodeIpMap(nodeIpMap) != UBSE_OK) {
        UBSE_LOG_ERROR << "[ELECTION] Get nodeIpMap failed.";
        return UBSE_ERROR;
    }
    if (nodeIpMap.find(remoteIp) != nodeIpMap.end()) {
        UBSE_LOG_DEBUG << "[ELECTION] Updating for ip = " << remoteIp << " to id = " << remoteNodeId;
        UbseElectionNodeMgr::GetInstance().UpdateNodeIdWithConnect(remoteIp, remoteNodeId);
        return UBSE_OK;
    }
    UBSE_LOG_DEBUG << "[ELECTION] NCCB Ip Not Found.";
    return UBSE_ERROR;
}

UbseResult UbseElectionCommMgr::ElectionSubEvent()
{
    auto eventModule = UbseContext::GetInstance().GetModule<UbseEventModule>();
    if (eventModule == nullptr) {
        UBSE_LOG_ERROR << "[ELECTION] Failed to get UbseEventModule";
        return UBSE_ERROR;
    }
    auto ret = eventModule->UbseSubEvent(
        UBSE_EVENT_NODE_STATE,
        [this](std::string& eventId, std::string& eventMessage) -> u_int32_t {
            return ElectionResponseHandler(eventId, eventMessage);
        },
        HIGH);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "[ELECTION] Failed to SubEvent" << UBSE_EVENT_NODE_STATE << "," << FormatRetCode(ret);
        return ret;
    }
    std::string panicAndRebootFaultEventId = "UbsePanicAndRebootFaultEvent";
    ret = eventModule->UbseSubEvent(
        panicAndRebootFaultEventId,
        [this](std::string& eventId, std::string& eventMessage) -> u_int32_t {
            return ElectionFaultHandler(eventId, eventMessage);
        },
        HIGH);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "[ELECTION] Failed to SubEvent" << panicAndRebootFaultEventId << ", " << FormatRetCode(ret);
        return ret;
    }
    ret = eventModule->UbseSubEvent(
        UBSE_EVENT_NODE_TOPO_LINK_CHANGE,
        [this](std::string& eventId, std::string& eventMessage) -> u_int32_t {
            return ElectionTopoChangeHandler(eventId, eventMessage);
        },
        HIGH);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "[ELECTION] Failed to SubEvent" << UBSE_EVENT_NODE_TOPO_LINK_CHANGE << ", "
                       << FormatRetCode(ret);
        return ret;
    }
    return UBSE_OK;
}

std::vector<UbseUrmaUvsNodeInfo> GenerateUrmaUvsNodeInfo()
{
    std::vector<UbseUrmaUvsNodeInfo> allUrmaInfo{};
    const auto& clusterNodes = ubse::nodeMgr::GetAllNodes();
    for (const auto& nodeInfo : clusterNodes) {
        UbseUrmaUvsAggrDev agg{};
        agg.urmaDevEid = nodeInfo.bonding0Eid;
        for (const auto& eid : nodeInfo.feEidList) {
            UbseUrmaUvsFe fe{};
            fe.ubpuId = eid.first;
            fe.primaryEid = eid.second.primaryEid;
            fe.entityId = eid.second.entityId;
            fe.portEid = eid.second.portEids;
            agg.feList.push_back(fe);
        }
        UbseUrmaUvsNodeInfo info{nodeInfo.nodeId, {agg}};
        allUrmaInfo.push_back(info);
        UBSE_LOG_INFO << "nodeId=" << nodeInfo.nodeId << " bondEid=" << agg.urmaDevEid;
    }
    return allUrmaInfo;
}

UbseResult PushAndActiveStaticInfoToUvs()
{
    std::vector<PhysicalLink> allLinkInfo{};
    UbseResult ret = ubse::nodeMgr::GetCurPhysicalLinkInfo(allLinkInfo);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Get cluster physical linkInfo failed, " << FormatRetCode(ret);
        return ret;
    }
    auto curNode = ubse::nodeMgr::GetCurrentNode();
    std::vector<UbseUrmaUvsNodeInfo> hostUrmaInfos = GenerateUrmaUvsNodeInfo();
    if (hostUrmaInfos.empty()) {
        UBSE_LOG_ERROR << "get all com urma info failed.";
        return UBSE_ERROR_NULLPTR;
    }
    ret = UbsePushTopoAndBondingToUvs(curNode.nodeId, allLinkInfo, hostUrmaInfos);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "set urma_uvs failed.";
        return ret;
    }
    const std::string aggrDevName = "bonding_dev_0";
    ret = UbseActiveBonding(curNode.bonding0Eid, aggrDevName);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "activate urmaDevEid=" << curNode.bonding0Eid << " failed.";
    }
    return ret;
}

// HA模块消息验证回调：本节点为agent/standby时，仅允许来自主节点的消息
bool HaVerifyMsgCb(UbseComMessageCtx& msgCtx)
{
    ubse::election::UbseRoleInfo currentNode{};
    auto ret = UbseGetCurrentNodeInfo(currentNode);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "[ELECTION] Get current node info failed, allow message by default";
        return true;
    }
    if (currentNode.nodeRole != "agent" && currentNode.nodeRole != "standby") {
        return true;
    }
    auto electionModule = UbseContext::GetInstance().GetModule<UbseElectionModule>();
    if (electionModule == nullptr) {
        UBSE_LOG_WARN << "[ELECTION] Get election module failed, allow message by default";
        return true;
    }
    Node masterNode{};
    ret = electionModule->GetLocalMasterNode(masterNode);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "[ELECTION] Get local master node failed, allow message by default";
        return true;
    }
    auto* engine = UbseComEngineManager::GetEngine(msgCtx.GetEngineName());
    if (engine == nullptr) {
        UBSE_LOG_ERROR << "[ELECTION] Get engine " << msgCtx.GetEngineName() << " failed, reject message";
        return false;
    }
    UbseComChannelInfo channelInfo;
    ret = engine->GetChannelById(msgCtx.GetChannelId(), channelInfo);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "[ELECTION] Get channel " << msgCtx.GetChannelId() << " failed, reject message";
        return false;
    }
    if (channelInfo.GetConnectInfo().GetRemoteNodeId() != masterNode.id) {
        UBSE_LOG_ERROR << "[ELECTION] Message not from master node " << masterNode.id << ", reject";
        return false;
    }
    return true;
}

UbseResult UbseElectionCommMgr::Start()
{
    if (ubse::nodeMgr::IsUrma()) {
        while (!g_globalStop.load()) {
            if (PushAndActiveStaticInfoToUvs() == UBSE_OK) {
                UBSE_LOG_INFO << "set urma uvs successfully";
                break;
            }
            UBSE_LOG_ERROR << "set urma uvs_set_topo_info failed, will retry 3s later";
            if (WaitRetryOrStop(NO_3)) {
                break;
            }
        }
    }
    if (g_globalStop.load()) {
        UBSE_LOG_INFO << "[ELECTION] Stop requested during communication startup.";
        return UBSE_ERROR;
    }
    if (ElectionSubEvent() != UBSE_OK) {
        return UBSE_ERROR;
    }
    if (UbseElectionNodeMgr::GetInstance().ElectionSubNodeDiscoveryEvent() != UBSE_OK) {
        return UBSE_ERROR;
    }
    Node currentNode;
    if (UbseElectionNodeMgr::GetInstance().GetMyselfNode(currentNode) != UBSE_OK) {
        UBSE_LOG_ERROR << "[ELECTION] Get myself node failed";
        return UBSE_ERROR;
    }
    auto ubseComModule = UbseContext::GetInstance().GetModule<UbseComModule>();
    if (ubseComModule == nullptr) {
        return UBSE_ERROR_MODULE_LOAD_FAILED;
    }
    auto retStartComService = ubseComModule->StartComService(
        currentNode.id, currentNode.ip,
        [this](const std::string& remoteIp, const std::string& remoteNodeId) {
            return NewChannelCB(remoteIp, remoteNodeId);
        },
        nullptr);
    if (retStartComService != UBSE_OK) {
        UBSE_LOG_ERROR << "[ELECTION] StartComService failed";
        return UBSE_ERROR;
    }

    // HA向COM模块注册消息验证回调，解耦COM引擎与选举模块
    ubseComModule->RegisterVerifyMsgCb(HaVerifyMsgCb);
    return UBSE_OK;
}
} // namespace ubse::election
