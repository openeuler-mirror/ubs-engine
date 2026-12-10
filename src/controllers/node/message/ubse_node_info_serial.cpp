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

#include "ubse_node_info_serial.h"

#include <cstring>

#include "securec.h"

UBSE_DEFINE_THIS_MODULE("ubse");

namespace ubse::nodeController {
void UbseNumaLocationSer(serial::UbseSerialization& out, const UbseNumaLocation& loc)
{
    out << loc.nodeId << loc.numaId;
}

bool UbseNumaLocationDe(serial::UbseDeSerialization& in, UbseNumaLocation& loc)
{
    in >> loc.nodeId >> loc.numaId;
    return in.Check();
}

void UbseIpAddrSer(serial::UbseSerialization& out, const UbseIpAddr& addr)
{
    out << serial::enum_v(addr.type);
    if (addr.type == UbseIpType::UBSE_IP_V4) {
        out << serial::addr_len<uint8_t>(const_cast<uint8_t*>(addr.ipv4.addr), NODE_SERIAL_IPV4_LEN);
    } else {
        out << serial::addr_len<uint8_t>(const_cast<uint8_t*>(addr.ipv6.addr), NODE_SERIAL_IPV6_LEN);
    }
}

bool UbseIpAddrDe(serial::UbseDeSerialization& in, UbseIpAddr& addr)
{
    in >> serial::enum_v(addr.type);
    if (!in.Check()) {
        return false;
    }
    if (addr.type == UbseIpType::UBSE_IP_V4) {
        in >> serial::addr_len<uint8_t>(addr.ipv4.addr, NODE_SERIAL_IPV4_LEN);
    } else if (addr.type == UbseIpType::UBSE_IP_V6) {
        in >> serial::addr_len<uint8_t>(addr.ipv6.addr, NODE_SERIAL_IPV6_LEN);
    } else {
        UBSE_LOG_ERROR << "[node_serial] invalid ip type, type=" << static_cast<int>(addr.type);
        return false;
    }
    return in.Check();
}

// 节点信息报文逐 NUMA 记录尾部新增 extMetrics(模块扩展指标)为结构性变更, 无版本门控,
// 旧 reader 会错位解析后续 NUMA; 要求全集群同版本切换, 不支持新老混跑(见 UbseNumaInfoSer)。
void UbseNumaInfoSer(serial::UbseSerialization& out, const UbseNumaInfo& info)
{
    UbseNumaLocationSer(out, info.location);
    out << info.socketId << info.bindCore << info.size << info.freeSize << info.nr_hugepages_2M
        << info.free_hugepages_2M << info.nr_hugepages_512M << info.free_hugepages_512M << info.nr_hugepages_1G
        << info.free_hugepages_1G << info.hugepage_pool_bytes << info.mempool_total << info.mempool_used
        << info.mempool_available_cleared << info.mempool_available_uncleared << info.timestamp << info.extMetrics;
}

bool UbseNumaInfoDe(serial::UbseDeSerialization& in, UbseNumaInfo& info)
{
    if (!UbseNumaLocationDe(in, info.location)) {
        return false;
    }
    in >> info.socketId >> info.bindCore >> info.size >> info.freeSize >> info.nr_hugepages_2M >>
        info.free_hugepages_2M >> info.nr_hugepages_512M >> info.free_hugepages_512M >> info.nr_hugepages_1G >>
        info.free_hugepages_1G >> info.hugepage_pool_bytes >> info.mempool_total >> info.mempool_used >>
        info.mempool_available_cleared >> info.mempool_available_uncleared >> info.timestamp >> info.extMetrics;
    return in.Check();
}

void UbseCpuLocationSer(serial::UbseSerialization& out, const UbseCpuLocation& loc)
{
    out << loc.nodeId << loc.chipId;
}

bool UbseCpuLocationDe(serial::UbseDeSerialization& in, UbseCpuLocation& loc)
{
    in >> loc.nodeId >> loc.chipId;
    return in.Check();
}

void UbsePortInfoSer(serial::UbseSerialization& out, const UbsePortInfo& info)
{
    out << info.portId << info.ifName << info.portRole << serial::enum_v(info.portStatus) << info.portCna
        << info.urmaEid << info.remoteSlotId << info.remoteChipId << info.remoteDieId << info.remoteIfName
        << info.remotePortId;
}

bool UbsePortInfoDe(serial::UbseDeSerialization& in, UbsePortInfo& info)
{
    in >> info.portId >> info.ifName >> info.portRole >> serial::enum_v(info.portStatus) >> info.portCna >>
        info.urmaEid >> info.remoteSlotId >> info.remoteChipId >> info.remoteDieId >> info.remoteIfName >>
        info.remotePortId;
    return in.Check() && InRange(static_cast<int>(info.portStatus), PortStatus::DOWN);
}

void UbseCpuInfoSer(serial::UbseSerialization& out, const UbseCpuInfo& info)
{
    // char[] 可能写满无结束符，用 strnlen 有界构造，避免越界读（libboundscheck 未提供 strnlen_s）
    out << info.slotId << info.socketId
        << std::string(info.primaryEid, strnlen(info.primaryEid, sizeof(info.primaryEid))) << info.chipId << info.dieId
        << info.eid << info.guid << info.busNodeCna;
    out << serial::array_len_insert(info.portInfos.size());
    for (const auto& entry : info.portInfos) {
        out << entry.first;
        UbsePortInfoSer(out, entry.second);
    }
}

bool UbseCpuInfoDe(serial::UbseDeSerialization& in, UbseCpuInfo& info)
{
    in >> info.slotId >> info.socketId;
    std::string primaryEid;
    in >> primaryEid;
    in >> info.chipId >> info.dieId >> info.eid >> info.guid >> info.busNodeCna;
    if (!in.Check() || primaryEid.size() >= NODE_SERIAL_MAX_EID_LEN) {
        return false;
    }
    if (strcpy_s(info.primaryEid, sizeof(info.primaryEid), primaryEid.c_str()) != EOK) {
        UBSE_LOG_ERROR << "[node_serial] copy primary eid failed";
        return false;
    }
    serial::common_len portNum = 0;
    in >> serial::array_len_capture(portNum);
    if (!in.Check() || portNum > NODE_SERIAL_MAX_PORT_NUM) {
        return false;
    }
    for (serial::common_len i = 0; i < portNum; i++) {
        std::string portId;
        UbsePortInfo port{};
        in >> portId;
        if (!in.Check() || !UbsePortInfoDe(in, port)) {
            return false;
        }
        port.portId = portId;
        info.portInfos[portId] = port;
    }
    return in.Check();
}

void UbseIpListSer(serial::UbseSerialization& out, const std::vector<UbseIpAddr>& ipList)
{
    out << serial::array_len_insert(ipList.size());
    for (const auto& addr : ipList) {
        UbseIpAddrSer(out, addr);
    }
}

bool UbseIpListDe(serial::UbseDeSerialization& in, UbseNodeInfo& info)
{
    serial::common_len num = 0;
    in >> serial::array_len_capture(num);
    if (!in.Check() || num > NODE_SERIAL_MAX_IP_NUM) {
        return false;
    }
    info.ipList.clear(); // 出参复用调用方对象，先清空避免重复反序列化时累积
    info.ipList.reserve(num);
    for (serial::common_len i = 0; i < num; i++) {
        UbseIpAddr addr{};
        if (!UbseIpAddrDe(in, addr)) {
            return false;
        }
        info.ipList.push_back(addr);
    }
    return true;
}

void UbseNumaInfosSer(serial::UbseSerialization& out, const UbseNumaInfoMap& numaInfos)
{
    out << serial::array_len_insert(numaInfos.size());
    for (const auto& entry : numaInfos) {
        UbseNumaInfoSer(out, entry.second);
    }
}

bool UbseNumaInfosDe(serial::UbseDeSerialization& in, UbseNodeInfo& info)
{
    serial::common_len num = 0;
    in >> serial::array_len_capture(num);
    if (!in.Check() || num > NODE_SERIAL_MAX_NUMA_NUM) {
        return false;
    }
    info.numaInfos.clear(); // 出参复用调用方对象，先清空避免残留脏数据
    for (serial::common_len i = 0; i < num; i++) {
        UbseNumaInfo numa{};
        if (!UbseNumaInfoDe(in, numa)) {
            return false;
        }
        info.numaInfos[numa.location] = numa;
    }
    return true;
}

void UbseCpuInfosSer(serial::UbseSerialization& out, const UbseCpuInfoMap& cpuInfos)
{
    out << serial::array_len_insert(cpuInfos.size());
    for (const auto& entry : cpuInfos) {
        UbseCpuLocationSer(out, entry.first);
        UbseCpuInfoSer(out, entry.second);
    }
}

bool UbseCpuInfosDe(serial::UbseDeSerialization& in, UbseNodeInfo& info)
{
    serial::common_len num = 0;
    in >> serial::array_len_capture(num);
    if (!in.Check() || num > NODE_SERIAL_MAX_CPU_NUM) {
        return false;
    }
    info.cpuInfos.clear(); // 出参复用调用方对象，先清空避免残留脏数据
    for (serial::common_len i = 0; i < num; i++) {
        UbseCpuLocation loc{};
        UbseCpuInfo cpu{};
        if (!UbseCpuLocationDe(in, loc) || !UbseCpuInfoDe(in, cpu)) {
            return false;
        }
        info.cpuInfos[loc] = cpu;
    }
    return true;
}

void UbseNodeInfoSer(serial::UbseSerialization& out, const UbseNodeInfo& info)
{
    // char[] 可能写满无结束符，用 strnlen 有界构造，避免越界读
    out << info.nodeId << info.slotId << std::string(info.bondingEid, strnlen(info.bondingEid, sizeof(info.bondingEid)))
        << info.guid << info.hostName << info.comIp;
    out << serial::enum_v(info.allocator) << info.pmdMapping << info.blockSize << info.nodeMaxLendGb
        << info.exportTotalTimes;
    UbseIpListSer(out, info.ipList);
    UbseNumaInfosSer(out, info.numaInfos);
    UbseCpuInfosSer(out, info.cpuInfos);
    out << serial::enum_v(info.localState) << serial::enum_v(info.clusterState) << info.eventMessage << info.isLender
        << serial::enum_v(info.sysSentryState) << serial::enum_v(info.obmmState);
}

bool UbseNodeInfoDe(serial::UbseDeSerialization& in, UbseNodeInfo& info)
{
    in >> info.nodeId >> info.slotId;
    std::string bondingEid;
    in >> bondingEid;
    in >> info.guid >> info.hostName >> info.comIp;
    in >> serial::enum_v(info.allocator) >> info.pmdMapping >> info.blockSize >> info.nodeMaxLendGb >>
        info.exportTotalTimes;
    if (!in.Check() || bondingEid.size() >= NODE_SERIAL_MAX_EID_LEN ||
        !InRange(static_cast<int>(info.allocator), UbseAllocator::BUDDY_HIGHMEM)) {
        return false;
    }
    if (strcpy_s(info.bondingEid, sizeof(info.bondingEid), bondingEid.c_str()) != EOK) {
        UBSE_LOG_ERROR << "[node_serial] copy bonding eid failed";
        return false;
    }
    if (!UbseIpListDe(in, info) || !UbseNumaInfosDe(in, info) || !UbseCpuInfosDe(in, info)) {
        return false;
    }
    in >> serial::enum_v(info.localState) >> serial::enum_v(info.clusterState) >> info.eventMessage >> info.isLender >>
        serial::enum_v(info.sysSentryState) >> serial::enum_v(info.obmmState);
    return in.Check() && InRange(static_cast<int>(info.localState), UbseNodeLocalState::UBSE_NODE_READY) &&
           InRange(static_cast<int>(info.clusterState), UbseNodeClusterState::UBSE_NODE_PRE_BMC) &&
           InRange(static_cast<int>(info.sysSentryState), UbseNodeSysSentryState::UBSE_NODE_SYSSENTRY_UNKNOWN) &&
           InRange(static_cast<int>(info.obmmState), UbseNodeObmmState::UBSE_NODE_OBMM_UNKNOWN);
}

UbseResult UbseNodeInfoToBuffer(const UbseNodeInfo& info, uint8_t*& buffer, size_t& size)
{
    buffer = nullptr;
    size = 0;
    serial::UbseSerialization out;
    UbseNodeInfoSer(out, info);
    if (!out.Check()) {
        // 字段级失败框架层无法区分，这里补充数据规模便于定位异常大的容器
        UBSE_LOG_ERROR << "[node_serial] serialize node info failed, nodeId=" << info.nodeId
                       << ", serializedLen=" << out.GetLength() << ", ipCount=" << info.ipList.size()
                       << ", numaCount=" << info.numaInfos.size() << ", cpuCount=" << info.cpuInfos.size();
        return UBSE_ERROR;
    }
    size = out.GetLength();
    buffer = out.GetBuffer(true);
    return UBSE_OK;
}

UbseResult UbseNodeInfoFromBuffer(UbseNodeInfo& info, const uint8_t* buffer, size_t size)
{
    if (buffer == nullptr || size == 0) {
        return UBSE_ERROR;
    }
    serial::UbseDeSerialization in(buffer, size);
    if (!UbseNodeInfoDe(in, info)) {
        // 字段级失败框架层无法区分，这里补充数据规模便于定位异常大的容器
        UBSE_LOG_ERROR << "[node_serial] deserialize node info failed, size=" << size
                       << ", parsedIpCount=" << info.ipList.size() << ", parsedNumaCount=" << info.numaInfos.size()
                       << ", parsedCpuCount=" << info.cpuInfos.size();
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

UbseResult UbseNodeInfoListToBuffer(const std::vector<UbseNodeInfo>& infos, uint8_t*& buffer, size_t& size)
{
    buffer = nullptr;
    size = 0;
    serial::UbseSerialization out;
    out << serial::array_len_insert(infos.size());
    for (size_t i = 0; i < infos.size(); i++) {
        UbseNodeInfoSer(out, infos[i]);
        if (!out.Check()) {
            UBSE_LOG_ERROR << "[node_serial] serialize node info list failed, index=" << i;
            return UBSE_ERROR;
        }
    }
    size = out.GetLength();
    buffer = out.GetBuffer(true);
    return UBSE_OK;
}

UbseResult UbseNodeInfoListFromBuffer(std::vector<UbseNodeInfo>& infos, const uint8_t* buffer, size_t size)
{
    infos.clear();
    if (buffer == nullptr || size == 0) {
        return UBSE_ERROR;
    }
    serial::UbseDeSerialization in(buffer, size);
    serial::common_len num = 0;
    in >> serial::array_len_capture(num);
    if (!in.Check() || num > NODE_SERIAL_MAX_NODE_NUM) {
        return UBSE_ERROR;
    }
    infos.reserve(num);
    for (serial::common_len i = 0; i < num; i++) {
        UbseNodeInfo info{};
        if (!UbseNodeInfoDe(in, info)) {
            UBSE_LOG_ERROR << "[node_serial] deserialize node info list failed, index=" << i;
            return UBSE_ERROR;
        }
        infos.push_back(info);
    }
    return in.Check() ? UBSE_OK : UBSE_ERROR;
}
} // namespace ubse::nodeController
