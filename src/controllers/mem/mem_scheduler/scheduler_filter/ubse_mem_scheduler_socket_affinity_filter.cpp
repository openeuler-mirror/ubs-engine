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

#include "ubse_mem_scheduler_socket_affinity_filter.h"
#include "../ubse_mem_types.h"

#include <set>
#include <utility>

namespace ubse::mem::scheduler {

UbseResult SocketAffinityFilter::FilterNodes(std::vector<NodeInfo>& nodes, const SchedulerNodeManager& nodeInfo,
                                             const SchedulerAccountManager& account, const SchedulerRequest& request)
{
    auto affinitySocketIdOpt = request.GetParamOpt<int>("affinitySocketId");
    if (!affinitySocketIdOpt.has_value() || affinitySocketIdOpt.value() == -1) {
        return UBSE_OK;
    }
    SocketId affinitySocketId = affinitySocketIdOpt.value();
    const auto& importNodeId = request.importNodeId_.empty() ? request.requestNodeId_ : request.importNodeId_;
    const bool isClosType = request.GetParamOpt<bool>("isClosType").value_or(false);
    std::set<std::pair<NodeId, SocketId>> peerSockets;
    std::set<PortId> borrowerPorts;
    if (isClosType) {
        auto* borrowerSocket = nodeInfo.GetSocketInfo(importNodeId, affinitySocketId);
        if (borrowerSocket != nullptr) {
            borrowerPorts = borrowerSocket->GetPorts();
        }
        if (borrowerPorts.empty()) {
            RecordReject(importNodeId,
                         std::string("No UP port on borrower affinity socket=") + std::to_string(affinitySocketId));
            nodes.clear();
            return UBSE_OK;
        }
    } else {
        peerSockets = nodeInfo.GetReachablePeers(importNodeId, affinitySocketId);
        peerSockets.insert({importNodeId, affinitySocketId});
    }

    for (auto& node : nodes) {
        EraseSocketsIf(node.socketInfos, [&](const SocketInfo& socket) {
            if (isClosType ? socket.socketId != affinitySocketId :
                             peerSockets.find({node.nodeId, socket.socketId}) == peerSockets.end()) {
                RecordReject(node.nodeId, std::string("socket=") + std::to_string(socket.socketId) +
                                              " not in same NUMA plane as importNode=" + importNodeId +
                                              ", affinitySocketId=" + std::to_string(affinitySocketId));
                return true;
            }
            if (isClosType && node.nodeId != importNodeId) {
                auto* remoteSocket = nodeInfo.GetSocketInfo(node.nodeId, socket.socketId);
                if (remoteSocket == nullptr || !HasCommonUpPort(borrowerPorts, remoteSocket->GetPorts())) {
                    RecordReject(node.nodeId, std::string("socket=") + std::to_string(socket.socketId) +
                                                  " has no common UP port with importNode=" + importNodeId);
                    return true;
                }
            }
            return false;
        });
    }

    RemoveEmptyNodes(nodes);

    return UBSE_OK;
}

} // namespace ubse::mem::scheduler
