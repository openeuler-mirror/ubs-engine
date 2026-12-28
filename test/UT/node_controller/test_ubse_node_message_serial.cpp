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

#include <gtest/gtest.h>

#include <cstring>
#include <memory>
#include <string>

#include "ubse_node_payload_serial.h"
#include "ubse_physical_link_serial.h"
#include "ubse_serial_util.h"
#include "securec.h"

namespace {
using namespace ubse::nodeController;
namespace serial = ubse::serial;
using serial::UbseDeSerialization;
using serial::UbseSerialization;

// 缓冲级封装配套守卫：buffer 由 GetBuffer(true) 转移所有权，new[] 分配 delete[] 释放
struct SerialBuffer {
    uint8_t* data = nullptr;
    size_t size = 0;
    std::unique_ptr<uint8_t[]> guard;

    SerialBuffer() = default;
    ~SerialBuffer()
    {
        if (guard == nullptr && data != nullptr) {
            delete[] data;
        }
    }
    SerialBuffer(const SerialBuffer&) = delete;
    SerialBuffer& operator=(const SerialBuffer&) = delete;

    void Take(uint8_t* buf, size_t len)
    {
        data = buf;
        size = len;
        guard.reset(buf);
    }
};

// 构造全嵌套字段填充的节点信息（覆盖全部字段与容器）
UbseNodeInfo BuildFullTestNode(const std::string& nodeId)
{
    UbseNodeInfo node{};
    node.nodeId = nodeId;
    node.slotId = 16;
    errno_t ret = strcpy_s(node.bondingEid, sizeof(node.bondingEid), "bonding-eid-0001");
    EXPECT_EQ(EOK, ret);
    node.guid = "guid-" + nodeId;
    node.hostName = "host-" + nodeId;
    node.comIp = "192.168.0.1";
    node.allocator = UbseAllocator::HUGETLB_PMD;
    node.pmdMapping = 100;
    node.blockSize = 128;
    node.nodeMaxLendGb = 1024;
    node.exportTotalTimes = 2048;

    UbseIpAddr ipv4{};
    ipv4.type = UbseIpType::UBSE_IP_V4;
    ipv4.ipv4.addr[0] = 192;
    ipv4.ipv4.addr[1] = 168;
    ipv4.ipv4.addr[2] = 1;
    ipv4.ipv4.addr[3] = 100;
    UbseIpAddr ipv6{};
    ipv6.type = UbseIpType::UBSE_IP_V6;
    ipv6.ipv6.addr[0] = 0xfd;
    ipv6.ipv6.addr[15] = 1;
    node.ipList = {ipv4, ipv6};

    UbseNumaLocation numaLoc{nodeId, 0};
    UbseNumaInfo numa{};
    numa.location = numaLoc;
    numa.socketId = 0;
    numa.bindCore = {0, 1, 2};
    numa.size = 1000;
    numa.freeSize = 500;
    numa.nr_hugepages_2M = 10;
    numa.free_hugepages_2M = 8;
    numa.nr_hugepages_512M = 1;
    numa.free_hugepages_512M = 1;
    numa.nr_hugepages_1G = 2;
    numa.free_hugepages_1G = 2;
    numa.hugepage_pool_bytes = 3ULL * 1024 * 1024 * 1024;
    numa.mempool_total = 65536;
    numa.mempool_used = 1024;
    numa.mempool_available_cleared = 2048;
    numa.mempool_available_uncleared = 4096;
    numa.timestamp = 123456789;
    node.numaInfos[numaLoc] = numa;

    UbseCpuLocation cpuLoc{nodeId, 1};
    UbseCpuInfo cpu{};
    cpu.slotId = 16;
    cpu.socketId = 0;
    ret = strcpy_s(cpu.primaryEid, sizeof(cpu.primaryEid), "primary-eid-0001");
    EXPECT_EQ(EOK, ret);
    cpu.chipId = "1";
    cpu.dieId = "2";
    cpu.eid = "eid-1";
    cpu.guid = "cpu-guid";
    cpu.busNodeCna = 7;
    UbsePortInfo port{};
    port.portId = "3";
    port.ifName = "eth0";
    port.portRole = "outside";
    port.portStatus = PortStatus::UP;
    port.urmaEid = "urma-eid";
    port.portCna = 9;
    port.remoteSlotId = "17";
    port.remoteChipId = "1";
    port.remoteDieId = "1";
    port.remoteIfName = "r-eth0";
    port.remotePortId = "4";
    cpu.portInfos["3"] = port;
    node.cpuInfos[cpuLoc] = cpu;

    node.localState = UbseNodeLocalState::UBSE_NODE_READY;
    node.clusterState = UbseNodeClusterState::UBSE_NODE_WORKING;
    node.eventMessage = "event-msg";
    node.isLender = false;
    node.sysSentryState = UbseNodeSysSentryState::UBSE_NODE_SYSSENTRY_OK;
    node.obmmState = UbseNodeObmmState::UBSE_NODE_OBMM_INSERTED;
    return node;
}

void ExpectNodeEqual(const UbseNodeInfo& expect, const UbseNodeInfo& actual)
{
    EXPECT_EQ(expect.nodeId, actual.nodeId);
    EXPECT_EQ(expect.slotId, actual.slotId);
    EXPECT_STREQ(expect.bondingEid, actual.bondingEid);
    EXPECT_EQ(expect.guid, actual.guid);
    EXPECT_EQ(expect.hostName, actual.hostName);
    EXPECT_EQ(expect.comIp, actual.comIp);
    EXPECT_EQ(expect.allocator, actual.allocator);
    EXPECT_EQ(expect.pmdMapping, actual.pmdMapping);
    EXPECT_EQ(expect.blockSize, actual.blockSize);
    EXPECT_EQ(expect.nodeMaxLendGb, actual.nodeMaxLendGb);
    EXPECT_EQ(expect.exportTotalTimes, actual.exportTotalTimes);
    ASSERT_EQ(expect.ipList.size(), actual.ipList.size());
    for (size_t i = 0; i < expect.ipList.size(); i++) {
        EXPECT_EQ(expect.ipList[i].type, actual.ipList[i].type);
        // union 存储区整体比对（ipv6 16 字节为最大成员，v4 仅前 4 字节有效且两侧一致）
        EXPECT_EQ(0, memcmp(&expect.ipList[i].ipv4, &actual.ipList[i].ipv4, sizeof(UbseIpV6Addr)));
    }
    ASSERT_EQ(expect.numaInfos.size(), actual.numaInfos.size());
    for (const auto& [loc, info] : expect.numaInfos) {
        ASSERT_NE(actual.numaInfos.find(loc), actual.numaInfos.end());
        EXPECT_EQ(info.socketId, actual.numaInfos.at(loc).socketId);
        EXPECT_EQ(info.bindCore, actual.numaInfos.at(loc).bindCore);
        EXPECT_EQ(info.size, actual.numaInfos.at(loc).size);
        EXPECT_EQ(info.freeSize, actual.numaInfos.at(loc).freeSize);
        EXPECT_EQ(info.hugepage_pool_bytes, actual.numaInfos.at(loc).hugepage_pool_bytes);
        EXPECT_EQ(info.mempool_total, actual.numaInfos.at(loc).mempool_total);
        EXPECT_EQ(info.timestamp, actual.numaInfos.at(loc).timestamp);
    }
    ASSERT_EQ(expect.cpuInfos.size(), actual.cpuInfos.size());
    for (const auto& [loc, info] : expect.cpuInfos) {
        ASSERT_NE(actual.cpuInfos.find(loc), actual.cpuInfos.end());
        const auto& cpu = actual.cpuInfos.at(loc);
        EXPECT_EQ(info.slotId, cpu.slotId);
        EXPECT_STREQ(info.primaryEid, cpu.primaryEid);
        EXPECT_EQ(info.chipId, cpu.chipId);
        EXPECT_EQ(info.dieId, cpu.dieId);
        EXPECT_EQ(info.eid, cpu.eid);
        EXPECT_EQ(info.guid, cpu.guid);
        EXPECT_EQ(info.busNodeCna, cpu.busNodeCna);
        ASSERT_EQ(info.portInfos.size(), cpu.portInfos.size());
        for (const auto& [portId, port] : info.portInfos) {
            ASSERT_NE(cpu.portInfos.find(portId), cpu.portInfos.end());
            EXPECT_EQ(port.ifName, cpu.portInfos.at(portId).ifName);
            EXPECT_EQ(port.portRole, cpu.portInfos.at(portId).portRole);
            EXPECT_EQ(port.portStatus, cpu.portInfos.at(portId).portStatus);
            EXPECT_EQ(port.urmaEid, cpu.portInfos.at(portId).urmaEid);
            EXPECT_EQ(port.portCna, cpu.portInfos.at(portId).portCna);
            EXPECT_EQ(port.remoteSlotId, cpu.portInfos.at(portId).remoteSlotId);
            EXPECT_EQ(port.remoteIfName, cpu.portInfos.at(portId).remoteIfName);
            EXPECT_EQ(port.remotePortId, cpu.portInfos.at(portId).remotePortId);
        }
    }
    EXPECT_EQ(expect.localState, actual.localState);
    EXPECT_EQ(expect.clusterState, actual.clusterState);
    EXPECT_EQ(expect.eventMessage, actual.eventMessage);
    EXPECT_EQ(expect.isLender, actual.isLender);
    EXPECT_EQ(expect.sysSentryState, actual.sysSentryState);
    EXPECT_EQ(expect.obmmState, actual.obmmState);
}
} // namespace

TEST(NodeMessageSerial, NodeInfoRoundTrip)
{
    UbseNodeInfo node = BuildFullTestNode("16");
    SerialBuffer buf;
    ASSERT_EQ(UBSE_OK, UbseNodeInfoToBuffer(node, buf.data, buf.size));
    buf.Take(buf.data, buf.size);

    UbseNodeInfo out{};
    EXPECT_EQ(UBSE_OK, UbseNodeInfoFromBuffer(out, buf.data, buf.size));
    ExpectNodeEqual(node, out);
}

TEST(NodeMessageSerial, NodeInfoEmptyContainersRoundTrip)
{
    UbseNodeInfo node = BuildFullTestNode("17");
    node.ipList.clear();
    node.numaInfos.clear();
    node.cpuInfos.clear();
    SerialBuffer buf;
    ASSERT_EQ(UBSE_OK, UbseNodeInfoToBuffer(node, buf.data, buf.size));
    buf.Take(buf.data, buf.size);

    UbseNodeInfo out{};
    EXPECT_EQ(UBSE_OK, UbseNodeInfoFromBuffer(out, buf.data, buf.size));
    EXPECT_TRUE(out.ipList.empty());
    EXPECT_TRUE(out.numaInfos.empty());
    EXPECT_TRUE(out.cpuInfos.empty());
    EXPECT_EQ(node.nodeId, out.nodeId);
    EXPECT_EQ(node.exportTotalTimes, out.exportTotalTimes);
}

TEST(NodeMessageSerial, NodeInfoDeReuseObjectClearsContainers)
{
    UbseNodeInfo node = BuildFullTestNode("16");
    SerialBuffer buf;
    ASSERT_EQ(UBSE_OK, UbseNodeInfoToBuffer(node, buf.data, buf.size));
    buf.Take(buf.data, buf.size);

    // 复用对象预置残留脏数据（多一条 IP / 多余 numa/cpu key），反序列化后应被清空而非累积
    UbseNodeInfo out{};
    UbseIpAddr dirtyIp{};
    dirtyIp.type = UbseIpType::UBSE_IP_V4;
    out.ipList.push_back(dirtyIp);
    out.numaInfos[UbseNumaLocation{"dirty", 9}] = UbseNumaInfo{};
    out.cpuInfos[UbseCpuLocation{"dirty", 9}] = UbseCpuInfo{};
    EXPECT_EQ(UBSE_OK, UbseNodeInfoFromBuffer(out, buf.data, buf.size));
    ExpectNodeEqual(node, out);
}

TEST(NodeMessageSerial, NodeInfoListRoundTrip)
{
    std::vector<UbseNodeInfo> nodes = {BuildFullTestNode("1"), BuildFullTestNode("2"), UbseNodeInfo{}};
    SerialBuffer buf;
    ASSERT_EQ(UBSE_OK, UbseNodeInfoListToBuffer(nodes, buf.data, buf.size));
    buf.Take(buf.data, buf.size);

    std::vector<UbseNodeInfo> out;
    EXPECT_EQ(UBSE_OK, UbseNodeInfoListFromBuffer(out, buf.data, buf.size));
    ASSERT_EQ(nodes.size(), out.size());
    ExpectNodeEqual(nodes[0], out[0]);
    ExpectNodeEqual(nodes[1], out[1]);
    EXPECT_EQ(UBSE_OK, UbseNodeInfoListFromBuffer(out, buf.data, buf.size));
}

TEST(NodeMessageSerial, DevDirConnectMapRoundTrip)
{
    std::map<std::string, PhysicalLink> links;
    PhysicalLink link{1, 2, 3, "eth0", 4, 5, 6, "r-eth0", LinkStatus::available};
    links["1:2:3"] = link;
    links["7:8:9"] = PhysicalLink{7, 8, 9, "eth1", 10, 11, 12, "r-eth1", LinkStatus::conflict};

    SerialBuffer buf;
    ASSERT_EQ(UBSE_OK, DevDirConnectMapToBuffer(links, buf.data, buf.size));
    buf.Take(buf.data, buf.size);

    std::map<std::string, PhysicalLink> out;
    EXPECT_EQ(UBSE_OK, DevDirConnectMapFromBuffer(out, buf.data, buf.size));
    ASSERT_EQ(links.size(), out.size());
    EXPECT_EQ(links["1:2:3"], out["1:2:3"]);
    EXPECT_EQ(links["7:8:9"], out["7:8:9"]);
}

TEST(NodeMessageSerial, CliPhysicalLinkListRoundTrip)
{
    std::vector<CliPhysicalLink> links = {CliPhysicalLink("n1", "0", "3", "eth0", "n2", "0", "4", "r-eth0", "link-1"),
                                          CliPhysicalLink("n2", "0", "4", "r-eth0", "n1", "0", "3", "eth0", "link-1")};

    SerialBuffer buf;
    ASSERT_EQ(UBSE_OK, CliPhysicalLinkListToBuffer(links, buf.data, buf.size));
    buf.Take(buf.data, buf.size);

    std::vector<CliPhysicalLink> out;
    EXPECT_EQ(UBSE_OK, CliPhysicalLinkListFromBuffer(out, buf.data, buf.size));
    ASSERT_EQ(links.size(), out.size());
    for (size_t i = 0; i < links.size(); i++) {
        EXPECT_EQ(links[i].node, out[i].node);
        EXPECT_EQ(links[i].linkId, out[i].linkId);
        EXPECT_EQ(links[i].peerInterfaceName, out[i].peerInterfaceName);
    }
}

TEST(NodeMessageSerial, NodeInfoSyncPayloadRoundTrip)
{
    UbseNodeInfo node = BuildFullTestNode("16");
    SerialBuffer buf;
    ASSERT_EQ(UBSE_OK, NodeInfoSyncPayloadSer(100, 123456, node, buf.data, buf.size));
    buf.Take(buf.data, buf.size);

    uint64_t syncSeq = 0;
    uint64_t faultTime = 0;
    UbseNodeInfo out{};
    EXPECT_EQ(UBSE_OK, NodeInfoSyncPayloadDe(buf.data, buf.size, syncSeq, faultTime, out));
    EXPECT_EQ(100, syncSeq);
    EXPECT_EQ(123456, faultTime);
    ExpectNodeEqual(node, out);
}

TEST(NodeMessageSerial, NodeInfoSyncFullPayloadRoundTrip)
{
    std::vector<UbseNodeInfo> nodes = {BuildFullTestNode("1"), BuildFullTestNode("2")};
    std::map<std::string, uint64_t> faultMap{{"1", 111}, {"2", 222}};

    SerialBuffer buf;
    ASSERT_EQ(UBSE_OK, NodeInfoSyncFullPayloadSer(7, nodes, faultMap, buf.data, buf.size));
    buf.Take(buf.data, buf.size);

    uint64_t syncSeq = 0;
    std::vector<UbseNodeInfo> outNodes;
    std::map<std::string, uint64_t> outFaultMap;
    EXPECT_EQ(UBSE_OK, NodeInfoSyncFullPayloadDe(buf.data, buf.size, syncSeq, outNodes, outFaultMap));
    EXPECT_EQ(7, syncSeq);
    ASSERT_EQ(nodes.size(), outNodes.size());
    ExpectNodeEqual(nodes[0], outNodes[0]);
    ExpectNodeEqual(nodes[1], outNodes[1]);
    EXPECT_EQ(faultMap, outFaultMap);
}

TEST(NodeMessageSerial, NodeChangeNotifyAndSyncReqPayloadRoundTrip)
{
    SerialBuffer buf;
    ASSERT_EQ(UBSE_OK, NodeChangeNotifyPayloadSer("16", "NODE_JOIN", buf.data, buf.size));
    buf.Take(buf.data, buf.size);
    std::string nodeId;
    std::string action;
    EXPECT_EQ(UBSE_OK, NodeChangeNotifyPayloadDe(buf.data, buf.size, nodeId, action));
    EXPECT_EQ("16", nodeId);
    EXPECT_EQ("NODE_JOIN", action);

    SerialBuffer reqBuf;
    ASSERT_EQ(UBSE_OK, NodeInfoSyncReqPayloadSer("17", reqBuf.data, reqBuf.size));
    reqBuf.Take(reqBuf.data, reqBuf.size);
    std::string requestor;
    EXPECT_EQ(UBSE_OK, NodeInfoSyncReqPayloadDe(reqBuf.data, reqBuf.size, requestor));
    EXPECT_EQ("17", requestor);
}

TEST(NodeMessageSerial, ClusterInfoPayloadRoundTrip)
{
    std::vector<ClusterInfoEntry> entries = {{"host-1(1)", "master", "eid-1", "guid-1"}, {"-", "-", "-", "-"}};

    SerialBuffer buf;
    ASSERT_EQ(UBSE_OK, ClusterInfoPayloadSer(entries, buf.data, buf.size));
    buf.Take(buf.data, buf.size);

    std::vector<ClusterInfoEntry> out;
    EXPECT_EQ(UBSE_OK, ClusterInfoPayloadDe(buf.data, buf.size, out));
    ASSERT_EQ(entries.size(), out.size());
    EXPECT_EQ(entries[0].hostSlotId, out[0].hostSlotId);
    EXPECT_EQ(entries[0].role, out[0].role);
    EXPECT_EQ(entries[0].bondingEid, out[0].bondingEid);
    EXPECT_EQ(entries[0].guid, out[0].guid);
    EXPECT_EQ("-", out[1].hostSlotId);
}

TEST(NodeMessageSerial, NullAndTruncatedBufferDefense)
{
    UbseNodeInfo node = BuildFullTestNode("16");
    SerialBuffer buf;
    ASSERT_EQ(UBSE_OK, UbseNodeInfoToBuffer(node, buf.data, buf.size));
    buf.Take(buf.data, buf.size);

    UbseNodeInfo out{};
    EXPECT_NE(UBSE_OK, UbseNodeInfoFromBuffer(out, nullptr, 0));
    EXPECT_NE(UBSE_OK, UbseNodeInfoFromBuffer(out, buf.data, 0));
    EXPECT_NE(UBSE_OK, UbseNodeInfoFromBuffer(out, buf.data, buf.size - 1));
    EXPECT_NE(UBSE_OK, UbseNodeInfoFromBuffer(out, buf.data + 1, buf.size - 1));

    std::vector<UbseNodeInfo> outList;
    EXPECT_NE(UBSE_OK, UbseNodeInfoListFromBuffer(outList, nullptr, buf.size));
    std::map<std::string, PhysicalLink> outLinks;
    EXPECT_NE(UBSE_OK, DevDirConnectMapFromBuffer(outLinks, nullptr, buf.size));
    std::vector<CliPhysicalLink> outCliLinks;
    EXPECT_NE(UBSE_OK, CliPhysicalLinkListFromBuffer(outCliLinks, nullptr, buf.size));
    uint64_t syncSeq = 0;
    uint64_t faultTime = 0;
    EXPECT_NE(UBSE_OK, NodeInfoSyncPayloadDe(nullptr, buf.size, syncSeq, faultTime, out));
    std::string requestor;
    EXPECT_NE(UBSE_OK, NodeInfoSyncReqPayloadDe(nullptr, buf.size, requestor));
    std::string changeId;
    std::string changeAction;
    EXPECT_NE(UBSE_OK, NodeChangeNotifyPayloadDe(nullptr, buf.size, changeId, changeAction));
    std::vector<ClusterInfoEntry> outEntries;
    EXPECT_NE(UBSE_OK, ClusterInfoPayloadDe(nullptr, buf.size, outEntries));
}

TEST(NodeMessageSerial, OversizedArrayLenDefense)
{
    SerialBuffer buf;
    UbseNodeInfo info{};

    // ipList 声明长度超上限
    UbseSerialization outIp;
    outIp << serial::array_len_insert(static_cast<serial::common_len>(NODE_SERIAL_MAX_IP_NUM) + 1);
    buf.Take(outIp.GetBuffer(true), outIp.GetLength());
    UbseDeSerialization inIp(buf.data, buf.size);
    EXPECT_FALSE(UbseIpListDe(inIp, info));

    // numa/cpu/port 声明长度超上限
    UbseSerialization outNuma;
    outNuma << serial::array_len_insert(static_cast<serial::common_len>(NODE_SERIAL_MAX_NUMA_NUM) + 1);
    buf.Take(outNuma.GetBuffer(true), outNuma.GetLength());
    UbseDeSerialization inNuma(buf.data, buf.size);
    EXPECT_FALSE(UbseNumaInfosDe(inNuma, info));

    UbseSerialization outCpu;
    outCpu << serial::array_len_insert(static_cast<serial::common_len>(NODE_SERIAL_MAX_CPU_NUM) + 1);
    buf.Take(outCpu.GetBuffer(true), outCpu.GetLength());
    UbseDeSerialization inCpu(buf.data, buf.size);
    EXPECT_FALSE(UbseCpuInfosDe(inCpu, info));

    UbseSerialization outPort;
    outPort << serial::array_len_insert(static_cast<serial::common_len>(NODE_SERIAL_MAX_PORT_NUM) + 1);
    buf.Take(outPort.GetBuffer(true), outPort.GetLength());
    UbseDeSerialization inPort(buf.data, buf.size);
    UbseCpuInfo cpu{};
    EXPECT_FALSE(UbseCpuInfoDe(inPort, cpu));

    // 全量快照节点数超上限
    UbseSerialization outFull;
    outFull << serial::right_v<uint64_t>(1);
    outFull << serial::array_len_insert(static_cast<serial::common_len>(NODE_SERIAL_MAX_NODE_NUM) + 1);
    buf.Take(outFull.GetBuffer(true), outFull.GetLength());
    uint64_t syncSeq = 0;
    std::vector<UbseNodeInfo> outNodes;
    std::map<std::string, uint64_t> outFaultMap;
    EXPECT_NE(UBSE_OK, NodeInfoSyncFullPayloadDe(buf.data, buf.size, syncSeq, outNodes, outFaultMap));
}

TEST(NodeMessageSerial, SyncFullMaxNodeNumLimitDefense)
{
    std::vector<UbseNodeInfo> nodes = {BuildFullTestNode("1"), BuildFullTestNode("2")};
    SerialBuffer buf;
    ASSERT_EQ(UBSE_OK, NodeInfoSyncFullPayloadSer(7, nodes, {}, buf.data, buf.size));
    buf.Take(buf.data, buf.size);

    uint64_t syncSeq = 0;
    std::vector<UbseNodeInfo> outNodes;
    std::map<std::string, uint64_t> outFaultMap;
    // 业务上限（如 MAX_MIRROR_NODE_NUM）前置到 De 内部：声明节点数超业务上限即拒绝，不再分配解析
    EXPECT_NE(UBSE_OK, NodeInfoSyncFullPayloadDe(buf.data, buf.size, syncSeq, outNodes, outFaultMap, 1));
    EXPECT_TRUE(outNodes.empty());
    // 默认上限（NODE_SERIAL_MAX_NODE_NUM）下正常通过
    EXPECT_EQ(UBSE_OK, NodeInfoSyncFullPayloadDe(buf.data, buf.size, syncSeq, outNodes, outFaultMap));
    EXPECT_EQ(nodes.size(), outNodes.size());

    // 节点列表为空，单独验证故障保护表的条数上限。
    SerialBuffer faults;
    ASSERT_EQ(UBSE_OK, NodeInfoSyncFullPayloadSer(7, {}, {{"1", 1}, {"2", 2}}, faults.data, faults.size));
    EXPECT_NE(UBSE_OK, NodeInfoSyncFullPayloadDe(faults.data, faults.size, syncSeq, outNodes, outFaultMap, 1));
    EXPECT_TRUE(outFaultMap.empty());
    EXPECT_EQ(UBSE_OK, NodeInfoSyncFullPayloadDe(faults.data, faults.size, syncSeq, outNodes, outFaultMap, 2));
}

TEST(NodeMessageSerial, InvalidEnumAndOversizedEidDefense)
{
    // 非法 ip type
    UbseSerialization out;
    out << serial::enum_v(static_cast<UbseIpType>(99));
    SerialBuffer buf;
    buf.Take(out.GetBuffer(true), out.GetLength());
    UbseDeSerialization in(buf.data, buf.size);
    UbseIpAddr addr{};
    EXPECT_FALSE(UbseIpAddrDe(in, addr));

    // 非法 clusterState：序列化侧写入非法值，反序列化必须拒绝
    UbseNodeInfo badNode = BuildFullTestNode("16");
    badNode.clusterState = static_cast<UbseNodeClusterState>(99);
    SerialBuffer badBuf;
    ASSERT_EQ(UBSE_OK, UbseNodeInfoToBuffer(badNode, badBuf.data, badBuf.size));
    badBuf.Take(badBuf.data, badBuf.size);
    UbseNodeInfo outNode{};
    EXPECT_NE(UBSE_OK, UbseNodeInfoFromBuffer(outNode, badBuf.data, badBuf.size));

    // 非法 linkStatus
    UbseSerialization linkOut;
    linkOut << serial::right_v<uint32_t>(1) << serial::right_v<uint32_t>(2) << serial::right_v<uint32_t>(3)
            << std::string("eth0") << serial::right_v<uint32_t>(4) << serial::right_v<uint32_t>(5)
            << serial::right_v<uint32_t>(6) << std::string("r-eth0") << serial::enum_v(static_cast<LinkStatus>(99));
    buf.Take(linkOut.GetBuffer(true), linkOut.GetLength());
    UbseDeSerialization inLink(buf.data, buf.size);
    PhysicalLink link{};
    EXPECT_FALSE(PhysicalLinkDe(inLink, link));

    // bondingEid 超长（>= char[40] 容量）：手工构造头部字段合法但 eid 超界的 wire，反序列化必须拒绝
    std::string longEid(NODE_SERIAL_MAX_EID_LEN, 'x');
    UbseSerialization eidOut;
    eidOut << std::string("16") << serial::right_v<uint32_t>(16) << longEid << std::string("guid")
           << std::string("host") << std::string("ip");
    eidOut << serial::enum_v(UbseAllocator::HUGETLB_PMD) << serial::right_v<uint32_t>(100)
           << serial::right_v<uint32_t>(128) << serial::right_v<uint32_t>(0) << serial::right_v<uint32_t>(1024);
    buf.Take(eidOut.GetBuffer(true), eidOut.GetLength());
    UbseDeSerialization inEid(buf.data, buf.size);
    UbseNodeInfo eidOutNode{};
    EXPECT_FALSE(UbseNodeInfoDe(inEid, eidOutNode));
}
