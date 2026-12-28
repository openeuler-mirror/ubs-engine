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

#ifndef UBS_ENGINE_UBSE_MEM_SCHEDULER_DATA_H
#define UBS_ENGINE_UBSE_MEM_SCHEDULER_DATA_H

#include <map>
#include <memory>
#include <string>

#include "ubse_logger.h"
#include "ubse_math_util.h"
#include "ubse_mem_scheduler_socket_info.h"
#include "ubse_node_controller.h"
#include "../ubse_mem_types.h"

namespace ubse::mem::scheduler {

class SchedulerNodeInfo {
public:
    explicit SchedulerNodeInfo(const UbseNodeInfo& nodeInfo);
    [[nodiscard]] NodeInfo GetNodeInfo() const;

    [[nodiscard]] SchedulerSocketInfo* GetSocketInfo(SocketId socketId) const;
    [[nodiscard]] SchedulerNumaInfo* GetNumaInfo(SocketId socketId, NumaId numaId) const;
    [[nodiscard]] const std::map<SocketId, std::unique_ptr<SchedulerSocketInfo>>& GetAllSocketInfo() const
    {
        return socketInfoMap_;
    }

    void UpdateNodeClusterState(const UbseNodeClusterState clusterState)
    {
        clusterState_ = clusterState;
    }

    void UpdateHostName(const std::string& hostName)
    {
        hostName_ = hostName;
    }

    void UpdateIsLender(bool isLender)
    {
        isLender_ = isLender;
    }

    ~SchedulerNodeInfo() = default;

    [[nodiscard]] bool IsLender() const
    {
        return isLender_;
    }
    [[nodiscard]] UbseNodeClusterState GetClusterState() const
    {
        return clusterState_;
    }
    // 节点是否可参与调度决策：WORKING 可直接参与；SMOOTHING 需已完成初始化对账（外部对账状态查询封装在此）。
    // SMOOTHING 且不可调度即表示尚在等待初始化对账。
    [[nodiscard]] bool IsReadyForScheduling() const;
    [[nodiscard]] UbseAllocator GetAllocator() const
    {
        return allocator_;
    }
    [[nodiscard]] uint32_t GetBlockSize() const
    {
        return blockSize_;
    }
    [[nodiscard]] uint64_t GetBorrowSize() const
    {
        uint64_t borrowSize = 0;
        for (const auto& [_, socketInfo] : socketInfoMap_) {
            for (const auto& [__, numaInfo] : socketInfo->GetAllNumaInfos()) {
                uint64_t result = 0;
                if (ubse::utils::SafeAdd(borrowSize, numaInfo->GetMemBorrowSize(), result)) {
                    borrowSize = result;
                }
            }
        }
        return borrowSize;
    }
    [[nodiscard]] uint64_t GetLentSize() const
    {
        // 借出总量含共享借出(node_lending_limit 口径), 与 socket 级 GetLentSize() 保持一致;
        // 角色冲突判定不含共享借出, 使用 GetLentSizeExcludingShared()
        uint64_t lentSize = 0;
        for (const auto& [_, socketInfo] : socketInfoMap_) {
            uint64_t result = 0;
            if (ubse::utils::SafeAdd(lentSize, socketInfo->GetLentSize(), result)) {
                lentSize = result;
            }
        }
        return lentSize;
    }
    [[nodiscard]] uint64_t GetLentSizeExcludingShared() const
    {
        // 与重构前 CheckBorrowNodeHasLent 跳过 SHM 账本的口径一致: 共享借出不构成借入/借出角色冲突
        uint64_t lentSize = 0;
        for (const auto& [_, socketInfo] : socketInfoMap_) {
            for (const auto& [__, numaInfo] : socketInfo->GetAllNumaInfos()) {
                uint64_t result = 0;
                if (ubse::utils::SafeAdd(lentSize, numaInfo->GetMemLentSize(), result)) {
                    lentSize = result;
                }
            }
        }
        return lentSize;
    }
    [[nodiscard]] const NodeId& GetNodeId() const
    {
        return nodeId_;
    }
    [[nodiscard]] uint32_t GetNodeMaxLendGb() const
    {
        return nodeMaxLendGb_;
    }

private:
    NodeId nodeId_;
    std::string hostName_;
    UbseAllocator allocator_{UbseAllocator::BUDDY_HIGHMEM};
    uint32_t pmdMapping_{100};
    uint32_t blockSize_{128};
    uint32_t nodeMaxLendGb_{0};
    bool isLender_{true};
    UbseNodeClusterState clusterState_{UbseNodeClusterState::UBSE_NODE_INIT};
    std::map<SocketId, std::unique_ptr<SchedulerSocketInfo>> socketInfoMap_;
};

} // namespace ubse::mem::scheduler

#endif //UBS_ENGINE_UBSE_MEM_SCHEDULER_DATA_H
