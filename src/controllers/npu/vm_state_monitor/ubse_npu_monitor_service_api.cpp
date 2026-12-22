/*
* Copyright (c) Huawei Technologies Co., Ltd. 2026-2026. All rights reserved.
 * UbseEngine is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#include "ubse_npu_monitor_service_api.h"

#include <securec.h>
#include <mutex>
#include <optional>
#include <unordered_set>
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_npu_resource_collection.h"
#include "ubse_os_util.h"
#include "ubse_pointer_process.h"
#include "ubse_xml.h"

namespace ubse::npu::vm_monitor {
using namespace ubse::log;
using namespace ubse::common::def;
using namespace ubse::npu::controller;
using namespace ubse::utils;
UBSE_DEFINE_THIS_MODULE("ubse");

static LibvirtMonitor g_monitor("qemu:///system");
constexpr char NPU_RESET_CMDS[] =
    "ipmitool raw 0x30 0x93 0xdb 0x07 0x00 0x8f 0x5c 0x00 0x00 0x80 0xff 0x%02x 0x00 0x00 0xc0 "
    "0x00 0x00 0x00 0x01 0x%02x";

// 判断产品类型是否为 POD 形态：显式枚举 POD 类型，新增产品类型不会被隐式按 POD 处理
bool IsPodProductType(ProductType productType)
{
    return productType == ProductType::POD_16_1825 || productType == ProductType::POD_32_1825;
}

UbseResult ResetNpu(const uint8_t& chipId, bool hotReset)
{
    char realCmd[128]; // 128:数组长度
    static_assert(sizeof(NPU_RESET_CMDS) <= sizeof(realCmd) - 1);
    const uint8_t resetType = hotReset ? 0x01 : 0xff; // 1:热复位；0xff:冷复位
    // POD 场景下复位命令中的 chipId 需减 1，SERVER 场景保持不变
    uint8_t resetChipId = chipId;
    ProductType productType;
    const auto productRet = ResourceCollection::GetInstance().GetProductType(productType);
    if (productRet != UBSE_OK) {
        // 产品类型未知时无法确定 chipId 语义，拒绝复位避免误伤其他芯片
        UBSE_LOG_ERROR << "GetProductType failed, reject reset, " << FormatRetCode(productRet);
        return UBSE_ERROR;
    }
    if (IsPodProductType(productType)) {
        // POD 场景 chipId 为 1 基，需减 1 转 0 基；chipId 为 0 时减 1 会下溢，直接返回错误
        if (chipId == 0) {
            UBSE_LOG_ERROR << "Invalid chipId: 0 for POD reset.";
            return UBSE_ERROR;
        }
        resetChipId = static_cast<uint8_t>(chipId - 1);
    }
    if (sprintf_s(realCmd, sizeof(realCmd), NPU_RESET_CMDS, resetChipId, resetType) == -1) {
        UBSE_LOG_ERROR << "Failed to generate ipmi command.";
        return UBSE_ERROR;
    }
    std::string result;
    UbseResult ret = UbseOsUtil::Exec(realCmd, result);
    UBSE_LOG_INFO << "ipmi reset npu, chipId: " << static_cast<uint32_t>(chipId)
                  << ", resetChipId: " << static_cast<uint32_t>(resetChipId)
                  << ", hotReset: " << (hotReset ? "true" : "false") << ", ret: " << ret << " ,output: " << result;
    return ret;
}

bool QueryAndReset(const std::string& busInstance)
{
    auto devPtr = ResourceCollection::GetInstance().GetDeviceByGuid(busInstance);
    if (devPtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to get device resource:" << busInstance;
        return false;
    }
    auto devBusiPtr = CollectionDevice::CollectionToDerived<CollectionDeviceBusi>(devPtr);
    if (devBusiPtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to find bus instance: " << busInstance;
        return false;
    }
    auto subIDevs = devBusiPtr->GetSubDevIdev();
    if (subIDevs.empty()) {
        UBSE_LOG_ERROR << "No sub vfe found for businstance: " << busInstance;
        return false;
    }
    for (auto& idev : subIDevs) {
        if (idev == nullptr) {
            continue;
        }
        auto david = idev->GetBondingDevDavid();
        if (david == nullptr) {
            UBSE_LOG_WARN << "Failed to get david device of vfe:" << idev->GetIdStr()
                          << ", businstance: " << busInstance;
            continue;
        }
        auto loc = david->GetDeviceLoc();
        ResetNpu(loc.chipId);
    }
    return true;
}

std::string GetBusInstance(std::string_view xmlStr)
{
    std::string guid;
    auto ubseXml = UbseXml::Create(xmlStr.data());
    if (!ubseXml) {
        UBSE_LOG_ERROR << "Failed to create ubse xml.";
        return guid;
    }
    if (ubseXml->Parse() != UbseXmlError::OK) {
        UBSE_LOG_ERROR << "Failed to parse ubse xml.";
        return guid;
    }
    ubseXml = ubseXml->Child("devices");
    if (!ubseXml->IsValid()) {
        UBSE_LOG_ERROR << "Failed to get devices.";
        return guid;
    }
    int ubIdx = -1;
    constexpr int MAX_CONTROLLER_COUNT = 256;
    for (int num = 0; num < MAX_CONTROLLER_COUNT; num++) {
        ubseXml->Back();
        ubseXml = ubseXml->Child("devices")->Child("controller", num);
        if (!ubseXml->IsValid()) {
            break;
        }
        if (ubseXml->Attr("type") == "ub") {
            ubIdx = num;
            break;
        }
    }
    if (ubIdx < 0) {
        UBSE_LOG_ERROR << "Failed to get ub controller.";
        return guid;
    }
    ubseXml->Back();
    ubseXml = ubseXml->Child("devices")->Child("controller", ubIdx)->Child("source");
    if (!ubseXml->IsValid()) {
        UBSE_LOG_ERROR << "Failed to get source.";
        return guid;
    }
    ubseXml = ubseXml->Child("businstance");
    if (!ubseXml->IsValid()) {
        UBSE_LOG_ERROR << "Failed to get businstance.";
        return guid;
    }
    guid = ubseXml->Attr("guid");
    if (guid.empty()) {
        UBSE_LOG_ERROR << "Failed to get guid.";
    }
    return guid;
}

static void VmStateCallback(std::string_view name, VirDomainEventType event, const std::shared_ptr<char>& xmlPtr)
{
    if (xmlPtr == nullptr) {
        UBSE_LOG_ERROR << "xmlPtr is nullptr.";
        return;
    }
    auto guid_str = GetBusInstance(xmlPtr.get());
    if (guid_str.empty()) {
        UBSE_LOG_ERROR << "guid is empty";
        return;
    }
    guid_str.erase(std::remove_if(guid_str.begin(), guid_str.end(), [](char c) { return c == '-'; }), guid_str.end());
    ResetNpuOfBusInstance(guid_str, event);
}

UbseResult StartVMMonitor()
{
    g_monitor.SetCallBack(VmStateCallback);
    if (!g_monitor.Start()) {
        UBSE_LOG_ERROR << "Failed to start VM monitor.";
        return UBSE_ERROR;
    }
    UBSE_LOG_INFO << "Libvirt monitor running";
    return UBSE_OK;
}

void ResetNpuOfBusInstance(const std::string& busInstance, VirDomainEventType event)
{
    static const std::unordered_set handleEvents = {VirDomainEventType::VIR_DOMAIN_EVENT_STOPPED,
                                                    VirDomainEventType::VIR_DOMAIN_EVENT_REBOOT};
    if (handleEvents.find(event) == handleEvents.end()) {
        return;
    }
    QueryAndReset(busInstance);
}
} // namespace ubse::npu::vm_monitor