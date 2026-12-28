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

#ifndef UBSE_NODE_MESSAGE_PHYSICAL_LINK_SERIAL_H
#define UBSE_NODE_MESSAGE_PHYSICAL_LINK_SERIAL_H

#include <map>
#include <string>
#include <vector>

#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_node_controller.h"
#include "ubse_node_info_serial.h"
#include "ubse_serial_util.h"

namespace ubse::nodeController {
// 反序列化防御上限（链路条目数）
constexpr size_t NODE_SERIAL_MAX_LINK_NUM = 4096;

// ---- PhysicalLink 元素级成对函数 ----
void PhysicalLinkSer(serial::UbseSerialization& out, const PhysicalLink& link);
bool PhysicalLinkDe(serial::UbseDeSerialization& in, PhysicalLink& link);

// ---- DevDirConnect（linkId -> PhysicalLink）成对函数（兼容壳 Serialize/DeSerializeDevDirConnectInfo 委托目标） ----
void DevDirConnectMapSer(serial::UbseSerialization& out, const std::map<std::string, PhysicalLink>& links);
bool DevDirConnectMapDe(serial::UbseDeSerialization& in, std::map<std::string, PhysicalLink>& links);

UbseResult DevDirConnectMapToBuffer(const std::map<std::string, PhysicalLink>& links, uint8_t*& buffer, size_t& size);
UbseResult DevDirConnectMapFromBuffer(std::map<std::string, PhysicalLink>& links, const uint8_t* buffer, size_t size);

// ---- CliPhysicalLink 成对函数（CLI 物理链路展示条目，9 个 string 字段） ----
void CliPhysicalLinkSer(serial::UbseSerialization& out, const CliPhysicalLink& link);
bool CliPhysicalLinkDe(serial::UbseDeSerialization& in, CliPhysicalLink& link);

UbseResult CliPhysicalLinkListToBuffer(const std::vector<CliPhysicalLink>& links, uint8_t*& buffer, size_t& size);
UbseResult CliPhysicalLinkListFromBuffer(std::vector<CliPhysicalLink>& links, const uint8_t* buffer, size_t size);
} // namespace ubse::nodeController

#endif // UBSE_NODE_MESSAGE_PHYSICAL_LINK_SERIAL_H
