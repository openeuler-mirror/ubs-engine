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

#ifndef UBSE_MTI_UTIL_H
#define UBSE_MTI_UTIL_H
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
namespace ubse::mti {
// GUID/EID 二进制表示固定为16字节
inline constexpr size_t UBSE_MTI_GUID_EID_SIZE = 16;
using UbseMtiGuidEidArray = std::array<uint8_t, UBSE_MTI_GUID_EID_SIZE>;
bool EidStrToArray(const std::string& eidStr, std::array<uint8_t, UBSE_MTI_GUID_EID_SIZE>& eid);

bool EidArrayToStr(const std::array<uint8_t, UBSE_MTI_GUID_EID_SIZE>& eid, std::string& eidStr);

std::map<UbseMtiGuidEidArray, UbseMtiGuidEidArray> BuildGuidToEidMap();

bool GuidStrToArray(const std::string& guidStr, std::array<uint8_t, UBSE_MTI_GUID_EID_SIZE>& guid);

bool UpiStrToUint16(const std::string& upiStr, uint16_t& upi);

std::string UpiUint16ToStr(uint16_t upi);

inline const std::string UB_DEVICES_PATH = "/sys/bus/ub/devices/";
} // namespace ubse::mti
#endif // UBSE_MTI_UTIL_H
