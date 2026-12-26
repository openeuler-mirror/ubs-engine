/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * ubs-engine is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#ifndef UBSE_MANAGER_UBSE_NET_UTIL_H
#define UBSE_MANAGER_UBSE_NET_UTIL_H
#include <vector>
#include "ubse_common_def.h"
#include "ubse_node_controller.h"

namespace ubse::utils {

class UbseNetUtil {
public:
    static bool IsPortVaLid(const uint32_t port);

    static bool ValidIpv4Addr(const std::string& ip);

    static bool ValidIpv6Addr(const std::string& ip);

    static uint32_t IpV4ToInt(const std::string& ip, uint32_t& intIp);

    static std::string IntToIpV4(uint32_t ip_int);

    static void ParseIpRangeToList(const std::string& range, std::vector<std::string>& ips);

    static bool Ipv4StringToArr(const std::string& ip, uint8_t* arr);

    static std::string Ipv4ArrToString(const uint8_t* arr);

    static std::string Ipv6ArrToString(const uint8_t* arr);

    static bool IsSpecialIP(const std::string& ip);

    // 判断是否为容器/虚拟网卡接口（docker网桥、cni、kube-ipvs0、tun等标准命名的桥与隧道设备），这类接口上的IP不代表节点自身
    static bool IsVirtualInterface(const std::string& ifName);

    // 按接口类型判断是否为veth/macvlan等有对端或父设备的虚拟接口（sysfs中iflink != ifindex），不依赖接口命名；
    // vlan子接口的iflink同样指向父设备，按uevent中的DEVTYPE排除；读取sysfs失败时返回false，避免误杀真实业务网卡
    static bool IsPeerVirtualInterface(const std::string& ifName);

    // IsPeerVirtualInterface的实现，sysNetDir为以'/'结尾的sysfs网卡目录，供UT注入临时目录使用
    static bool IsPeerVirtualInterfaceByPath(const std::string& sysNetDir, const std::string& ifName);

    static uint32_t GetIpInfo(std::vector<std::string>& ipInfos);

    // 日志脱敏：隐藏网段，仅保留 IP 末端（主机段），避免日志泄露私有 IP 网段信息
    static std::string MaskIp(const std::string& ip);
};

// 辅助函数：解析字符串IP为UbseIpAddr结构
bool parseIpString(const std::string& ipStr, ubse::nodeController::UbseIpAddr& out);
} // namespace ubse::utils

#endif // UBSE_MANAGER_UBSE_NET_UTIL_H
