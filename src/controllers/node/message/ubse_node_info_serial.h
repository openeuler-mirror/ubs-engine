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

#ifndef UBSE_NODE_MESSAGE_INFO_SERIAL_H
#define UBSE_NODE_MESSAGE_INFO_SERIAL_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_node_controller.h"
#include "ubse_serial_util.h"

namespace ubse::nodeController {
// 反序列化防御上限：对端报文不可信，所有 array_len 先 capture 后校验，坏包一律 fail
constexpr size_t NODE_SERIAL_MAX_IP_NUM = 64;
constexpr size_t NODE_SERIAL_MAX_NUMA_NUM = 128;
constexpr size_t NODE_SERIAL_MAX_CPU_NUM = 128;
constexpr size_t NODE_SERIAL_MAX_PORT_NUM = 256;
constexpr size_t NODE_SERIAL_MAX_NODE_NUM = 4096;
// bondingEid/primaryEid 底层为 char[40]（含结束符），wire 侧按有界 string 承载
constexpr size_t NODE_SERIAL_MAX_EID_LEN = 40;
constexpr size_t NODE_SERIAL_IPV4_LEN = 4;
constexpr size_t NODE_SERIAL_IPV6_LEN = 16;

// key/value 类型别名（与 src/include 中结构体定义保持一致，避免冗长模板参数）
using UbseNumaInfoMap =
    std::unordered_map<UbseNumaLocation, UbseNumaInfo, UbseNumaLocation::Hash, UbseNumaLocation::Equal>;
using UbseCpuInfoMap = std::unordered_map<UbseCpuLocation, UbseCpuInfo, UbseCpuLocation::Hash, UbseCpuLocation::Equal>;

// 枚举上界校验：反序列化后的 int 必须落在枚举合法区间内。
// 前提：maxVal 必须是对应枚举的最后一个枚举项（已逐一核对：
// PortStatus::DOWN、UbseAllocator::BUDDY_HIGHMEM、UbseNodeLocalState::UBSE_NODE_READY、
// UbseNodeClusterState::UBSE_NODE_PRE_BMC、UbseNodeSysSentryState::UBSE_NODE_SYSSENTRY_UNKNOWN、
// UbseNodeObmmState::UBSE_NODE_OBMM_UNKNOWN、LinkStatus::unavailable 均为末项），
// 后续向枚举尾部新增值时必须同步更新这里的比较项，否则合法状态会被误判为非法。
template <typename E>
inline bool InRange(int val, E maxVal)
{
    return val >= 0 && val <= static_cast<int>(maxVal);
}

// ---- 元素级成对函数：Ser 短路写入（调用方以 out.Check() 判定），De 逐段校验返回 bool ----
void UbseNumaLocationSer(serial::UbseSerialization& out, const UbseNumaLocation& loc);
bool UbseNumaLocationDe(serial::UbseDeSerialization& in, UbseNumaLocation& loc);

void UbseIpAddrSer(serial::UbseSerialization& out, const UbseIpAddr& addr);
bool UbseIpAddrDe(serial::UbseDeSerialization& in, UbseIpAddr& addr);

void UbseNumaInfoSer(serial::UbseSerialization& out, const UbseNumaInfo& info);
bool UbseNumaInfoDe(serial::UbseDeSerialization& in, UbseNumaInfo& info);

void UbseCpuLocationSer(serial::UbseSerialization& out, const UbseCpuLocation& loc);
bool UbseCpuLocationDe(serial::UbseDeSerialization& in, UbseCpuLocation& loc);

void UbsePortInfoSer(serial::UbseSerialization& out, const UbsePortInfo& info);
bool UbsePortInfoDe(serial::UbseDeSerialization& in, UbsePortInfo& info);

void UbseCpuInfoSer(serial::UbseSerialization& out, const UbseCpuInfo& info);
bool UbseCpuInfoDe(serial::UbseDeSerialization& in, UbseCpuInfo& info);

// ---- 容器级成对函数（ipList/numaInfos/cpuInfos，array_len + 上限校验） ----
void UbseIpListSer(serial::UbseSerialization& out, const std::vector<UbseIpAddr>& ipList);
bool UbseIpListDe(serial::UbseDeSerialization& in, UbseNodeInfo& info);

void UbseNumaInfosSer(serial::UbseSerialization& out, const UbseNumaInfoMap& numaInfos);
bool UbseNumaInfosDe(serial::UbseDeSerialization& in, UbseNodeInfo& info);

void UbseCpuInfosSer(serial::UbseSerialization& out, const UbseCpuInfoMap& cpuInfos);
bool UbseCpuInfosDe(serial::UbseDeSerialization& in, UbseNodeInfo& info);

// ---- 外层成对函数（嵌套流原语，供 payload 与兼容壳 GetUbseNodeInfoOffset/ParseNodeInfo 复用） ----
void UbseNodeInfoSer(serial::UbseSerialization& out, const UbseNodeInfo& info);
bool UbseNodeInfoDe(serial::UbseDeSerialization& in, UbseNodeInfo& info);

// ---- 缓冲级成对函数（buffer 由 GetBuffer(true) 转移所有权，调用方负责 delete[]） ----
UbseResult UbseNodeInfoToBuffer(const UbseNodeInfo& info, uint8_t*& buffer, size_t& size);
UbseResult UbseNodeInfoFromBuffer(UbseNodeInfo& info, const uint8_t* buffer, size_t size);

UbseResult UbseNodeInfoListToBuffer(const std::vector<UbseNodeInfo>& infos, uint8_t*& buffer, size_t& size);
UbseResult UbseNodeInfoListFromBuffer(std::vector<UbseNodeInfo>& infos, const uint8_t* buffer, size_t size);
} // namespace ubse::nodeController

#endif // UBSE_NODE_MESSAGE_INFO_SERIAL_H
