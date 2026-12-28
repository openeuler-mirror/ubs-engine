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

#include "ubse_node_payload_serial.h"

UBSE_DEFINE_THIS_MODULE("ubse");

namespace ubse::nodeController {
UbseResult NodeInfoSyncPayloadSer(uint64_t syncSeq, uint64_t faultUpdateTimeMs, const UbseNodeInfo& nodeInfo,
                                  uint8_t*& buffer, size_t& size)
{
    buffer = nullptr;
    size = 0;
    serial::UbseSerialization out;
    out << syncSeq << faultUpdateTimeMs;
    UbseNodeInfoSer(out, nodeInfo);
    if (!out.Check()) {
        UBSE_LOG_ERROR << "[node_serial] node info sync payload serialize failed, nodeId=" << nodeInfo.nodeId;
        return UBSE_ERROR;
    }
    size = out.GetLength();
    buffer = out.GetBuffer(true);
    return UBSE_OK;
}

UbseResult NodeInfoSyncPayloadDe(const uint8_t* data, size_t size, uint64_t& syncSeq, uint64_t& faultUpdateTimeMs,
                                 UbseNodeInfo& nodeInfo)
{
    if (data == nullptr || size == 0) {
        return UBSE_ERROR;
    }
    serial::UbseDeSerialization in(data, size);
    in >> syncSeq >> faultUpdateTimeMs;
    if (!in.Check() || !UbseNodeInfoDe(in, nodeInfo)) {
        UBSE_LOG_ERROR << "[node_serial] node info sync payload deserialize failed, size=" << size;
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

UbseResult NodeInfoSyncFullPayloadSer(uint64_t syncSeq, const std::vector<UbseNodeInfo>& nodeList,
                                      const std::map<std::string, uint64_t>& faultProtectMap, uint8_t*& buffer,
                                      size_t& size)
{
    buffer = nullptr;
    size = 0;
    serial::UbseSerialization out;
    out << syncSeq << serial::array_len_insert(nodeList.size());
    for (const auto& node : nodeList) {
        UbseNodeInfoSer(out, node);
        if (!out.Check()) {
            UBSE_LOG_ERROR << "[node_serial] node info sync full item serialize failed, nodeId=" << node.nodeId;
            return UBSE_ERROR;
        }
    }
    out << faultProtectMap;
    if (!out.Check()) {
        UBSE_LOG_ERROR << "[node_serial] node info sync full payload serialize failed";
        return UBSE_ERROR;
    }
    size = out.GetLength();
    buffer = out.GetBuffer(true);
    return UBSE_OK;
}

UbseResult NodeInfoSyncFullPayloadDe(const uint8_t* data, size_t size, uint64_t& syncSeq,
                                     std::vector<UbseNodeInfo>& nodeList,
                                     std::map<std::string, uint64_t>& faultProtectMap, size_t maxNodeNum)
{
    nodeList.clear();
    faultProtectMap.clear();
    if (data == nullptr || size == 0) {
        return UBSE_ERROR;
    }
    serial::UbseDeSerialization in(data, size);
    serial::common_len num = 0;
    // maxNodeNum 由调用方按业务上限传入（如 MAX_MIRROR_NODE_NUM），须在 reserve/循环前拒绝，限制畸形报文的内存放大
    in >> syncSeq >> serial::array_len_capture(num);
    if (!in.Check() || num > maxNodeNum) {
        UBSE_LOG_ERROR << "[node_serial] node info sync full head deserialize failed, num=" << num;
        return UBSE_ERROR;
    }
    nodeList.reserve(num);
    for (serial::common_len i = 0; i < num; i++) {
        UbseNodeInfo info{};
        if (!UbseNodeInfoDe(in, info)) {
            UBSE_LOG_ERROR << "[node_serial] node info sync full item deserialize failed, index=" << i;
            return UBSE_ERROR;
        }
        nodeList.push_back(info);
    }
    in.ReadMap(faultProtectMap, maxNodeNum);
    if (!in.Check()) {
        UBSE_LOG_ERROR << "[node_serial] node info sync full fault map deserialize failed";
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

UbseResult NodeChangeNotifyPayloadSer(const std::string& nodeId, const std::string& action, uint8_t*& buffer,
                                      size_t& size)
{
    buffer = nullptr;
    size = 0;
    serial::UbseSerialization out;
    out << nodeId << action;
    if (!out.Check()) {
        UBSE_LOG_ERROR << "[node_serial] node change notify payload serialize failed, nodeId=" << nodeId;
        return UBSE_ERROR;
    }
    size = out.GetLength();
    buffer = out.GetBuffer(true);
    return UBSE_OK;
}

UbseResult NodeChangeNotifyPayloadDe(const uint8_t* data, size_t size, std::string& nodeId, std::string& action)
{
    if (data == nullptr || size == 0) {
        return UBSE_ERROR;
    }
    serial::UbseDeSerialization in(data, size);
    in >> nodeId >> action;
    if (!in.Check()) {
        UBSE_LOG_ERROR << "[node_serial] node change notify payload deserialize failed, size=" << size;
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

UbseResult NodeInfoSyncReqPayloadSer(const std::string& requestorId, uint8_t*& buffer, size_t& size)
{
    buffer = nullptr;
    size = 0;
    serial::UbseSerialization out;
    out << requestorId;
    if (!out.Check()) {
        UBSE_LOG_ERROR << "[node_serial] node info sync req payload serialize failed";
        return UBSE_ERROR;
    }
    size = out.GetLength();
    buffer = out.GetBuffer(true);
    return UBSE_OK;
}

UbseResult NodeInfoSyncReqPayloadDe(const uint8_t* data, size_t size, std::string& requestorId)
{
    if (data == nullptr || size == 0) {
        return UBSE_ERROR;
    }
    serial::UbseDeSerialization in(data, size);
    in >> requestorId;
    if (!in.Check()) {
        UBSE_LOG_ERROR << "[node_serial] node info sync req payload deserialize failed, size=" << size;
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

UbseResult ClusterInfoPayloadSer(const std::vector<ClusterInfoEntry>& entries, uint8_t*& buffer, size_t& size)
{
    buffer = nullptr;
    size = 0;
    serial::UbseSerialization out;
    out << serial::array_len_insert(entries.size());
    for (const auto& entry : entries) {
        out << entry.hostSlotId << entry.role << entry.bondingEid << entry.guid;
    }
    if (!out.Check()) {
        UBSE_LOG_ERROR << "[node_serial] cluster info payload serialize failed";
        return UBSE_ERROR;
    }
    size = out.GetLength();
    buffer = out.GetBuffer(true);
    return UBSE_OK;
}

UbseResult ClusterInfoPayloadDe(const uint8_t* data, size_t size, std::vector<ClusterInfoEntry>& entries)
{
    entries.clear();
    if (data == nullptr || size == 0) {
        return UBSE_ERROR;
    }
    serial::UbseDeSerialization in(data, size);
    serial::common_len num = 0;
    in >> serial::array_len_capture(num);
    if (!in.Check() || num > NODE_SERIAL_MAX_NODE_NUM) {
        return UBSE_ERROR;
    }
    entries.reserve(num);
    for (serial::common_len i = 0; i < num; i++) {
        ClusterInfoEntry entry{};
        in >> entry.hostSlotId >> entry.role >> entry.bondingEid >> entry.guid;
        if (!in.Check()) {
            UBSE_LOG_ERROR << "[node_serial] cluster info payload deserialize failed, index=" << i;
            return UBSE_ERROR;
        }
        entries.push_back(entry);
    }
    return UBSE_OK;
}
} // namespace ubse::nodeController
