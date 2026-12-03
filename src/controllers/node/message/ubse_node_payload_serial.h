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

#ifndef UBSE_NODE_MESSAGE_PAYLOAD_SERIAL_H
#define UBSE_NODE_MESSAGE_PAYLOAD_SERIAL_H

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_node_controller.h"
#include "ubse_node_info_serial.h"
#include "ubse_serial_util.h"

namespace ubse::nodeController {
// cluster info 展示条目：每节点四个字符串（与 CLI 表格列语义保持一致）
struct ClusterInfoEntry {
    std::string hostSlotId; // "hostName(slotId)"，离线或主机名为空时为 "-"
    std::string role;       // master/standby/agent，CLOS 组网或离线时为 "-"
    std::string bondingEid; // bondingEid，CLOS 组网时为 "-"
    std::string guid;       // guid，离线或为空时为 "-"
};

// NODE_INFO_SYNC 单点推送负载：syncSeq + faultUpdateTimeMs + 节点信息
UbseResult NodeInfoSyncPayloadSer(uint64_t syncSeq, uint64_t faultUpdateTimeMs, const UbseNodeInfo& nodeInfo,
                                  uint8_t*& buffer, size_t& size);
UbseResult NodeInfoSyncPayloadDe(const uint8_t* data, size_t size, uint64_t& syncSeq, uint64_t& faultUpdateTimeMs,
                                 UbseNodeInfo& nodeInfo);

// NODE_INFO_SYNC_FULL 全量快照负载：syncSeq + 节点列表 + FAULT保护登记时刻map
UbseResult NodeInfoSyncFullPayloadSer(uint64_t syncSeq, const std::vector<UbseNodeInfo>& nodeList,
                                      const std::map<std::string, uint64_t>& faultProtectMap, uint8_t*& buffer,
                                      size_t& size);
UbseResult NodeInfoSyncFullPayloadDe(const uint8_t* data, size_t size, uint64_t& syncSeq,
                                     std::vector<UbseNodeInfo>& nodeList,
                                     std::map<std::string, uint64_t>& faultProtectMap,
                                     size_t maxNodeNum = NODE_SERIAL_MAX_NODE_NUM);

// NODE_CHANGE 通知负载：nodeId + action
UbseResult NodeChangeNotifyPayloadSer(const std::string& nodeId, const std::string& action, uint8_t*& buffer,
                                      size_t& size);
UbseResult NodeChangeNotifyPayloadDe(const uint8_t* data, size_t size, std::string& nodeId, std::string& action);

// NODE_INFO_SYNC_REQ 拉取请求负载：请求方 nodeId
UbseResult NodeInfoSyncReqPayloadSer(const std::string& requestorId, uint8_t*& buffer, size_t& size);
UbseResult NodeInfoSyncReqPayloadDe(const uint8_t* data, size_t size, std::string& requestorId);

// cluster info 查询响应负载：每节点 host/role/bondingEid/guid 四串
UbseResult ClusterInfoPayloadSer(const std::vector<ClusterInfoEntry>& entries, uint8_t*& buffer, size_t& size);
UbseResult ClusterInfoPayloadDe(const uint8_t* data, size_t size, std::vector<ClusterInfoEntry>& entries);
} // namespace ubse::nodeController

#endif // UBSE_NODE_MESSAGE_PAYLOAD_SERIAL_H
