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

#include "ubse_physical_link_serial.h"

UBSE_DEFINE_THIS_MODULE("ubse");

namespace ubse::nodeController {
void PhysicalLinkSer(serial::UbseSerialization& out, const PhysicalLink& link)
{
    out << link.slotId << link.chipId << link.portId << link.interfaceName << link.peerSlotId << link.peerChipId
        << link.peerPortId << link.peerInterfaceName << serial::enum_v(link.linkStatus);
}

bool PhysicalLinkDe(serial::UbseDeSerialization& in, PhysicalLink& link)
{
    in >> link.slotId >> link.chipId >> link.portId >> link.interfaceName >> link.peerSlotId >> link.peerChipId >>
        link.peerPortId >> link.peerInterfaceName >> serial::enum_v(link.linkStatus);
    return in.Check() && InRange(static_cast<int>(link.linkStatus), LinkStatus::unavailable);
}

void DevDirConnectMapSer(serial::UbseSerialization& out, const std::map<std::string, PhysicalLink>& links)
{
    out << serial::array_len_insert(links.size());
    for (const auto& entry : links) {
        out << entry.first;
        PhysicalLinkSer(out, entry.second);
    }
}

bool DevDirConnectMapDe(serial::UbseDeSerialization& in, std::map<std::string, PhysicalLink>& links)
{
    serial::common_len num = 0;
    in >> serial::array_len_capture(num);
    if (!in.Check() || num > NODE_SERIAL_MAX_LINK_NUM) {
        return false;
    }
    links.clear();
    for (serial::common_len i = 0; i < num; i++) {
        std::string linkId;
        PhysicalLink link{};
        in >> linkId;
        if (!in.Check() || !PhysicalLinkDe(in, link)) {
            return false;
        }
        links[linkId] = link;
    }
    return in.Check();
}

UbseResult DevDirConnectMapToBuffer(const std::map<std::string, PhysicalLink>& links, uint8_t*& buffer, size_t& size)
{
    buffer = nullptr;
    size = 0;
    serial::UbseSerialization out;
    DevDirConnectMapSer(out, links);
    if (!out.Check()) {
        UBSE_LOG_ERROR << "[node_serial] serialize dev dir connect map failed";
        return UBSE_ERROR;
    }
    size = out.GetLength();
    buffer = out.GetBuffer(true);
    return UBSE_OK;
}

UbseResult DevDirConnectMapFromBuffer(std::map<std::string, PhysicalLink>& links, const uint8_t* buffer, size_t size)
{
    links.clear();
    if (buffer == nullptr || size == 0) {
        return UBSE_ERROR;
    }
    serial::UbseDeSerialization in(buffer, size);
    if (!DevDirConnectMapDe(in, links)) {
        UBSE_LOG_ERROR << "[node_serial] deserialize dev dir connect map failed, size=" << size;
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

void CliPhysicalLinkSer(serial::UbseSerialization& out, const CliPhysicalLink& link)
{
    out << link.node << link.socketId << link.portId << link.interfaceName << link.peerNode << link.peerSocketId
        << link.peerPortId << link.peerInterfaceName << link.linkId;
}

bool CliPhysicalLinkDe(serial::UbseDeSerialization& in, CliPhysicalLink& link)
{
    in >> link.node >> link.socketId >> link.portId >> link.interfaceName >> link.peerNode >> link.peerSocketId >>
        link.peerPortId >> link.peerInterfaceName >> link.linkId;
    return in.Check();
}

UbseResult CliPhysicalLinkListToBuffer(const std::vector<CliPhysicalLink>& links, uint8_t*& buffer, size_t& size)
{
    buffer = nullptr;
    size = 0;
    serial::UbseSerialization out;
    out << serial::array_len_insert(links.size());
    for (const auto& link : links) {
        CliPhysicalLinkSer(out, link);
        if (!out.Check()) {
            UBSE_LOG_ERROR << "[node_serial] serialize cli physical link list failed";
            return UBSE_ERROR;
        }
    }
    size = out.GetLength();
    buffer = out.GetBuffer(true);
    return UBSE_OK;
}

UbseResult CliPhysicalLinkListFromBuffer(std::vector<CliPhysicalLink>& links, const uint8_t* buffer, size_t size)
{
    links.clear();
    if (buffer == nullptr || size == 0) {
        return UBSE_ERROR;
    }
    serial::UbseDeSerialization in(buffer, size);
    serial::common_len num = 0;
    in >> serial::array_len_capture(num);
    if (!in.Check() || num > NODE_SERIAL_MAX_LINK_NUM) {
        return UBSE_ERROR;
    }
    links.reserve(num);
    for (serial::common_len i = 0; i < num; i++) {
        CliPhysicalLink link{};
        if (!CliPhysicalLinkDe(in, link)) {
            UBSE_LOG_ERROR << "[node_serial] deserialize cli physical link list failed, index=" << i;
            return UBSE_ERROR;
        }
        links.push_back(link);
    }
    return in.Check() ? UBSE_OK : UBSE_ERROR;
}
} // namespace ubse::nodeController
