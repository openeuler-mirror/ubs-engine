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
#include "ubse_npu_resource_collection.h"
#include <algorithm>
#include <cctype>
#include <mutex>
#include <set>
#include <utility>

#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_os_util.h"
#include "ubse_str_util.h"
#include "adapter_plugins/mti/ubse_mti_1825.h"
#include "adapter_plugins/mti/ubse_mti_bus_instance.h"
#include "adapter_plugins/mti/ubse_mti_urma.h"
#include "out_of_band/ubse_mti_util.h"
namespace ubse::npu::controller {
UBSE_DEFINE_THIS_MODULE("ubse");
using namespace ubse::mti::urma;
using namespace ubse::mti::_1825;
using namespace ubse::common::def;
using namespace ubse::utils;
ResourceCollection::ResourceCollection()
    : devIdToDevice_(DeviceTypeToUint8(CollectionDeviceType::COLLECTION_DEVICE_TYPE_COUNT)),
      state_(CollectionState::WAIT_INIT)
{
}

ResourceCollection& ResourceCollection::GetInstance()
{
    static ResourceCollection instance;
    return instance;
}

CollectionState ResourceCollection::GetState() const
{
    return state_.load();
}

CollectionDevId CollectionStringUtil::GuidToStr(const UbseMtiGuid& guid)
{
    // UbseMtiGuid内存布局位小端序，与字符串表示相反，字符串用大端序存储
    UbseMtiGuid reversed{};
    size_t reversedSize = guid.size() - 1;
    for (size_t i = 0; i < guid.size(); i++) {
        reversed.at(i) = guid.at(reversedSize - i);
    }
    std::ostringstream oss;
    oss << std::hex << std::nouppercase << std::setfill('0'); // 确保小写字母，填充‘0’
    for (uint8_t byte : reversed) {
        oss << std::setw(NO_2) << static_cast<int>(byte); // 强制按 2 字符输出
    }
    return oss.str();
}

void ResourceCollection::ClearAllDevices()
{
    std::lock_guard<std::shared_mutex> guard(mutex_);
    for (auto& devVec : devIdToDevice_) {
        devVec.clear();
    }
    guidToDevice_.clear();
    state_ = CollectionState::WAIT_INIT;
    {
        std::lock_guard<std::mutex> ptLock(productTypeMutex_);
        productTypeCached_ = false;
    }
    {
        std::lock_guard<std::mutex> omLock(optModuleTypeMutex_);
        optModuleTypeCached_ = false;
    }
}

bool ValidateGuid(const std::string& guid)
{
    // guid 是长度32位, 只允许-和16进制数的字符串
    return guid.size() == NO_32 && IsValidHexString(guid, true);
}

UbseResult SetDeviceWithDevId(std::shared_ptr<CollectionDevice>& dev, CollectionDevIdToDevice& devIdToDeviceMap)
{
    if (dev->GetType() >= CollectionDeviceType::COLLECTION_DEVICE_TYPE_COUNT) {
        UBSE_LOG_ERROR << "Invalid device type, devId: " << dev->GetIdStr();
        return UBSE_ERROR;
    }
    auto exist = devIdToDeviceMap.find(dev->GetIdStr()) != devIdToDeviceMap.end();
    if (exist) {
        UBSE_LOG_WARN << "Device: " << dev->GetIdStr() << " has already existed";
        dev = devIdToDeviceMap[dev->GetIdStr()];
    } else {
        UBSE_LOG_INFO << "Success to add device, devId: " << dev->GetIdStr()
                      << ", type: " << static_cast<uint8_t>(dev->GetType());
        devIdToDeviceMap[dev->GetIdStr()] = dev;
    }
    return UBSE_OK;
}

UbseResult SetDeviceWithGuid(std::shared_ptr<CollectionDevice>& dev, CollectionGuidToDevice& guidToDevice_)
{
    if (!ValidateGuid(dev->GetGuid())) {
        UBSE_LOG_WARN << "Guid is invalid, guid: " << dev->GetGuid();
        return UBSE_ERROR;
    }
    auto type = dev->GetType();
    if (type >= CollectionDeviceType::COLLECTION_DEVICE_TYPE_COUNT) {
        UBSE_LOG_ERROR << "Invalid device type, guid: " << dev->GetGuid();
        return UBSE_ERROR;
    }
    if (type == CollectionDeviceType::HOST_BUSINSTANCE || type == CollectionDeviceType::VM_BUSINSTANCE ||
        type == CollectionDeviceType::NIC_PFE || type == CollectionDeviceType::NIC_VFE) {
        auto exist = guidToDevice_.find(dev->GetGuid()) != guidToDevice_.end();
        if (exist) {
            UBSE_LOG_WARN << "Device: " << dev->GetGuid() << " has already existed";
        } else {
            guidToDevice_[dev->GetGuid()] = dev;
        }
    }
    return UBSE_OK;
}

UbseResult ResourceCollection::ValidateDevice(const std::shared_ptr<CollectionDevice>& dev)
{
    if (dev == nullptr) {
        UBSE_LOG_ERROR << "Device is nullptr";
        return UBSE_ERROR_INVAL;
    }
    auto type = dev->GetType();
    if (type >= CollectionDeviceType::COLLECTION_DEVICE_TYPE_COUNT) {
        UBSE_LOG_ERROR << "Invalid device type, devId or guid: " << dev->GetIdStr();
        return UBSE_ERROR;
    }
    return UBSE_OK;
}
UbseResult ResourceCollection::SetDevice(std::shared_ptr<CollectionDevice>& dev)
{
    if (auto ret = ValidateDevice(dev); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Validate device failed";
        return ret;
    }
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto type = dev->GetType();
    auto& devIdToDeviceMap = devIdToDevice_[DeviceTypeToUint8(type)];
    if (auto ret = SetDeviceWithDevId(dev, devIdToDeviceMap); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to add device to devId map";
        return ret;
    }
    if (type == CollectionDeviceType::P_IDEV || type == CollectionDeviceType::V_IDEV || !ValidateGuid(dev->GetGuid())) {
        UBSE_LOG_WARN << "No need to add device or guid is invalid, devId: " << dev->GetIdStr()
                      << ", guid: " << dev->GetGuid();
        return UBSE_OK;
    }
    if (auto ret = SetDeviceWithGuid(dev, guidToDevice_); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to add device to guid map";
        return ret;
    }
    UBSE_LOG_DEBUG << "Add device: " << dev->GetGuid() << " to guid map successful";
    return UBSE_OK;
}

bool IsBusInstanceType(const std::shared_ptr<CollectionDevice>& dev)
{
    return dev->GetType() == CollectionDeviceType::HOST_BUSINSTANCE ||
           dev->GetType() == CollectionDeviceType::VM_BUSINSTANCE;
}

bool IsIdevFeType(const std::shared_ptr<CollectionDevice>& dev)
{
    return dev->GetType() == CollectionDeviceType::P_IDEV || dev->GetType() == CollectionDeviceType::V_IDEV;
}

enum BindDevType : uint8_t
{
    BUSI_VFE = 0,
    BUSI_NIC_PFE = 1,
    BUSI_NIC_VFE = 2,
    IDEV_DAVID = 3,
    ERROR_TYPE = 4
};

BindDevType GetBindDevType(const std::shared_ptr<CollectionDevice>& dev1, const std::shared_ptr<CollectionDevice>& dev2)
{
    if ((IsBusInstanceType(dev1) && dev2->GetType() == CollectionDeviceType::V_IDEV) ||
        (IsBusInstanceType(dev2) && dev1->GetType() == CollectionDeviceType::V_IDEV)) {
        return BindDevType::BUSI_VFE;
    }
    if ((IsBusInstanceType(dev1) && dev2->GetType() == CollectionDeviceType::NIC_PFE) ||
        (IsBusInstanceType(dev2) && dev1->GetType() == CollectionDeviceType::NIC_PFE)) {
        return BindDevType::BUSI_NIC_PFE;
    }
    if ((IsBusInstanceType(dev1) && dev2->GetType() == CollectionDeviceType::NIC_VFE) ||
        (IsBusInstanceType(dev2) && dev1->GetType() == CollectionDeviceType::NIC_VFE)) {
        return BindDevType::BUSI_NIC_VFE;
    }
    if ((IsIdevFeType(dev1) && dev2->GetType() == CollectionDeviceType::NPU) ||
        (IsIdevFeType(dev2) && dev1->GetType() == CollectionDeviceType::NPU)) {
        return BindDevType::IDEV_DAVID;
    }
    return BindDevType::ERROR_TYPE;
}

std::shared_ptr<CollectionDevice> GetSpecifyTypeDevFromTwoDev(const std::shared_ptr<CollectionDevice>& dev1,
                                                              const std::shared_ptr<CollectionDevice>& dev2,
                                                              CollectionDeviceType type)
{
    if (dev1->GetType() == type) {
        return CollectionDevice::CollectionToDerived<CollectionDevice>(dev1);
    } else if (dev2->GetType() == type) {
        return CollectionDevice::CollectionToDerived<CollectionDevice>(dev2);
    }
    UBSE_LOG_WARN << "No the type among the device, dev1: " << dev1->GetIdStr() << ", dev2: " << dev2->GetIdStr()
                  << ", type: " << static_cast<uint8_t>(type);
    return nullptr;
}

UbseResult RemovePreviousBondingBusiFromVfe(const std::shared_ptr<CollectionDeviceIdevVfe>& devVfe)
{
    // vfebusi
    auto preBusiVec = devVfe->GetBondingDevBusi();
    if (preBusiVec.size() > 1) { // vfebusi
        UBSE_LOG_ERROR << "More than one busi found for the vfe. Expected at most one busi, but found "
                       << preBusiVec.size() << " busis."
                       << ", vfe: " << devVfe->GetIdStr();
        return UBSE_ERROR;
    }
    if (!preBusiVec.empty()) {
        const auto& preBusi = preBusiVec[0];
        if (preBusi == nullptr) {
            UBSE_LOG_ERROR << "The previous busi is null";
            return UBSE_ERROR;
        }
        preBusi->RemoveSubDevIdev(devVfe);
    }
    return UBSE_OK;
}

UbseResult ManageBusiAndVfeBinding(const std::shared_ptr<CollectionDevice>& dev1,
                                   const std::shared_ptr<CollectionDevice>& dev2, bool isBinding)
{
    auto devBusiBase = GetSpecifyTypeDevFromTwoDev(dev1, dev2, CollectionDeviceType::VM_BUSINSTANCE);
    auto devVfeBase = GetSpecifyTypeDevFromTwoDev(dev1, dev2, CollectionDeviceType::V_IDEV);
    auto devBusi = CollectionDevice::CollectionToDerived<CollectionDeviceBusi>(devBusiBase);
    auto devVfe = CollectionDevice::CollectionToDerived<CollectionDeviceIdevVfe>(devVfeBase);
    if (devBusi == nullptr || devVfe == nullptr) {
        UBSE_LOG_ERROR << "Device not found, busi: " << static_cast<int>(devBusi == nullptr)
                       << ", vfe: " << static_cast<int>(devVfe == nullptr);
        return UBSE_ERROR;
    }

    if (isBinding) {
        if (!devVfe->GetIsComSharedFe()) {
            // vfebusi
            RemovePreviousBondingBusiFromVfe(devVfe);
        }
        devBusi->SetSubDevIdev(devVfe);
        devVfe->SetBondingDevBusi(devBusi);
    } else {
        devBusi->RemoveSubDevIdev(devVfe);
        devVfe->RemoveBondingDevBusi(devBusi);
    }
    return UBSE_OK;
}

UbseResult ManageBusiAndNicPfeBinding(const std::shared_ptr<CollectionDevice>& dev1,
                                      const std::shared_ptr<CollectionDevice>& dev2, bool isBinding)
{
    auto devBusiBase = GetSpecifyTypeDevFromTwoDev(dev1, dev2, CollectionDeviceType::VM_BUSINSTANCE);
    if (devBusiBase == nullptr) {
        devBusiBase = GetSpecifyTypeDevFromTwoDev(dev1, dev2, CollectionDeviceType::HOST_BUSINSTANCE);
    }
    auto devNicBase = GetSpecifyTypeDevFromTwoDev(dev1, dev2, CollectionDeviceType::NIC_PFE);
    auto devBusi = CollectionDevice::CollectionToDerived<CollectionDeviceBusi>(devBusiBase);
    auto devNic = CollectionDevice::CollectionToDerived<CollectionDeviceNicPfe>(devNicBase);
    if (devBusi == nullptr || devNic == nullptr) {
        UBSE_LOG_ERROR << "Device not found, busi: " << static_cast<int>(devBusi == nullptr)
                       << ", nic: " << static_cast<int>(devNic == nullptr);
        return UBSE_ERROR;
    }

    if (isBinding) {
        // nicbusi
        auto preBusi = devNic->GetBondingDevBusi();
        if (preBusi != nullptr) {
            preBusi->RemoveSubDevNicPfe(devNic);
        }
        devBusi->SetSubDevNicPfe(devNic);
        devNic->SetBondingDevBusi(devBusi);
    } else {
        devNic->RemoveBondingDevBusi();
        devBusi->RemoveSubDevNicPfe(devNic);
    }
    return UBSE_OK;
}

UbseResult ManageBusiAndNicVfeBinding(const std::shared_ptr<CollectionDevice>& dev1,
                                      const std::shared_ptr<CollectionDevice>& dev2, bool isBinding)
{
    auto devBusiBase = GetSpecifyTypeDevFromTwoDev(dev1, dev2, CollectionDeviceType::VM_BUSINSTANCE);
    if (devBusiBase == nullptr) {
        devBusiBase = GetSpecifyTypeDevFromTwoDev(dev1, dev2, CollectionDeviceType::HOST_BUSINSTANCE);
    }
    auto devNicBase = GetSpecifyTypeDevFromTwoDev(dev1, dev2, CollectionDeviceType::NIC_VFE);
    auto devBusi = CollectionDevice::CollectionToDerived<CollectionDeviceBusi>(devBusiBase);
    auto devNic = CollectionDevice::CollectionToDerived<CollectionDeviceNicVfe>(devNicBase);
    if (devBusi == nullptr || devNic == nullptr) {
        UBSE_LOG_ERROR << "Device not found, busi: " << static_cast<int>(devBusi == nullptr)
                       << ", nic: " << static_cast<int>(devNic == nullptr);
        return UBSE_ERROR;
    }

    if (isBinding) {
        auto preBusi = devNic->GetBondingDevBusi();
        if (preBusi != nullptr) {
            preBusi->RemoveSubDevNicVfe(devNic);
        }
        devBusi->SetSubDevNicVfe(devNic);
        devNic->SetBondingDevBusi(devBusi);
    } else {
        devNic->RemoveBondingDevBusi();
        devBusi->RemoveSubDevNicVfe(devNic);
    }
    return UBSE_OK;
}

UbseResult ManageIdevAndDavidBinding(const std::shared_ptr<CollectionDevice>& dev1,
                                     const std::shared_ptr<CollectionDevice>& dev2, bool isBinding)
{
    auto devIdevBase = GetSpecifyTypeDevFromTwoDev(dev1, dev2, CollectionDeviceType::P_IDEV);
    if (devIdevBase == nullptr) {
        devIdevBase = GetSpecifyTypeDevFromTwoDev(dev1, dev2, CollectionDeviceType::V_IDEV);
    }
    auto devDavidBase = GetSpecifyTypeDevFromTwoDev(dev1, dev2, CollectionDeviceType::NPU);
    auto devIdev = CollectionDevice::CollectionToDerived<CollectionDeviceIdev>(devIdevBase);
    auto devDavid = CollectionDevice::CollectionToDerived<CollectionDeviceDavid>(devDavidBase);
    if (devDavid == nullptr || devIdev == nullptr) {
        UBSE_LOG_ERROR << "Device not found, david: " << static_cast<int>(devDavid == nullptr)
                       << ", idev: " << static_cast<int>(devIdev == nullptr);
        return UBSE_ERROR;
    }
    if (isBinding) {
        // idevdavid
        auto preIdevBase = devDavid->GetBondingIdev();
        auto preIdev = CollectionDevice::CollectionToDerived<CollectionDeviceIdev>(preIdevBase);
        if (preIdev != nullptr) {
            preIdev->RemoveBondingDevDavid();
        }
        // davididev
        auto preDavid = devIdev->GetBondingDevDavid();
        if (preDavid != nullptr) {
            preDavid->RemoveBondingIdev();
        }
        devIdev->SetBondingDevDavid(devDavid);
        devDavid->SetBondingIdev(devIdev);
    } else {
        devIdev->RemoveBondingDevDavid();
        devDavid->RemoveBondingIdev();
    }
    return UBSE_OK;
}
UbseResult ResourceCollection::BindDevice(const std::shared_ptr<CollectionDevice>& dev1,
                                          const std::shared_ptr<CollectionDevice>& dev2)
{
    if (dev1 == nullptr || dev2 == nullptr) {
        UBSE_LOG_ERROR << "Failed to bind nullptr device, " << (dev1 == nullptr) << " " << (dev2 == nullptr);
        return UBSE_ERROR_INVAL;
    }
    auto bindDevType = GetBindDevType(dev1, dev2);
    if (bindDevType == BindDevType::ERROR_TYPE) {
        UBSE_LOG_ERROR << "Device type to be bind is not allowed";
        return UBSE_ERROR_INVAL;
    }
    if (bindDevType == BindDevType::BUSI_VFE) {
        if (auto ret = ManageBusiAndVfeBinding(dev1, dev2, true); ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to bind bus instance and vfe, dev1: " << dev1->GetIdStr()
                           << ", dev2: " << dev2->GetIdStr();
            return ret;
        }
    } else if (bindDevType == BindDevType::BUSI_NIC_PFE) {
        if (auto ret = ManageBusiAndNicPfeBinding(dev1, dev2, true); ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to bind bus instance and 1825 pfe, dev1: " << dev1->GetIdStr()
                           << ", dev2: " << dev2->GetIdStr();
            return ret;
        }
    } else if (bindDevType == BindDevType::BUSI_NIC_VFE) {
        if (auto ret = ManageBusiAndNicVfeBinding(dev1, dev2, true); ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to bind bus instance and 1825 vfe, dev1: " << dev1->GetIdStr()
                           << ", dev2: " << dev2->GetIdStr();
            return ret;
        }
    } else {
        if (auto ret = ManageIdevAndDavidBinding(dev1, dev2, true); ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to bind idev and david, dev1: " << dev1->GetIdStr()
                           << ", dev2: " << dev2->GetIdStr();
            return ret;
        }
    }
    UBSE_LOG_INFO << "Success to bind two device, guid1: " << dev1->GetGuid() << " guid2: " << dev2->GetGuid();
    return UBSE_OK;
}

UbseResult ResourceCollection::UnbindDevice(const std::shared_ptr<CollectionDevice>& dev1,
                                            const std::shared_ptr<CollectionDevice>& dev2)
{
    if (dev1 == nullptr || dev2 == nullptr) {
        UBSE_LOG_ERROR << "Failed to unbind nullptr device";
        return UBSE_ERROR_INVAL;
    }
    auto unbindDevType = GetBindDevType(dev1, dev2);
    if (unbindDevType == BindDevType::ERROR_TYPE) {
        UBSE_LOG_ERROR << "Device type to be unbind is not allowed";
        return UBSE_ERROR_INVAL;
    }
    if (unbindDevType == BindDevType::BUSI_VFE) {
        if (auto ret = ManageBusiAndVfeBinding(dev1, dev2, false); ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to unbind bus instance and vfe";
            return ret;
        }
    } else if (unbindDevType == BindDevType::BUSI_NIC_PFE) {
        if (auto ret = ManageBusiAndNicPfeBinding(dev1, dev2, false); ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to unbind bus instance and 1825 pfe";
            return ret;
        }
    } else if (unbindDevType == BindDevType::BUSI_NIC_VFE) {
        if (auto ret = ManageBusiAndNicVfeBinding(dev1, dev2, false); ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to unbind bus instance and 1825 vfe";
            return ret;
        }
    } else {
        if (auto ret = ManageIdevAndDavidBinding(dev1, dev2, false); ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to unbind idev and david";
            return ret;
        }
    }
    UBSE_LOG_INFO << "Success to unbind two device, guid1: " << dev1->GetGuid() << " guid2: " << dev2->GetGuid();
    return UBSE_OK;
}

UbseResult ResourceCollection::CollectStaticResource()
{
    UBSE_LOG_INFO << "Start to collect static resource";
    {
        std::lock_guard<std::shared_mutex> guard(mutex_);
        if (state_ != CollectionState::WAIT_INIT) {
            UBSE_LOG_ERROR << "Collection has been already started, state_: " << static_cast<uint8_t>(state_.load());
            return UBSE_ERROR;
        }
        state_ = CollectionState::RUNNING;
    }
    UBSE_LOG_INFO << "Set state to Running, begin collection";
    if (auto ret = CollectUbCtrlIdev(); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to query idev device among 1650";
        ClearAllDevices();
        return ret;
    }
    if (auto ret = CollectIdevPfeDavid(); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to query npu device and the relationship with idev among 1650";
        ClearAllDevices();
        return ret;
    }
    if (auto ret = CollectNic(); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to query 1825 fe";
        ClearAllDevices();
        return ret;
    }
    if (auto ret = CollectBusInstance(); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to query existed bus instances and the sub device";
        ClearAllDevices();
        return ret;
    }
    // vfe npu-> upi
    if (auto ret = BindVfeToNpu(); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to bind vfe to npu";
        ClearAllDevices();
        return ret;
    }
    if (auto ret = CollectDavidAffinityNic(); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to query david affinity with 1825";
        ClearAllDevices();
        return ret;
    }
    state_ = CollectionState::FINISH;
    UBSE_LOG_INFO << "Collect static resource successfully";
    return UBSE_OK;
}

bool IsBusInstanceType(const CollectionDeviceType& type)
{
    return type == CollectionDeviceType::VM_BUSINSTANCE || type == CollectionDeviceType::HOST_BUSINSTANCE;
}
UbseResult ResourceCollection::BindVfeToNpu()
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    // 遍历businstance
    for (auto& [devId, device] : guidToDevice_) {
        if (!IsBusInstanceType(device->GetType())) {
            continue;
        }
        auto busi = CollectionDevice::CollectionToDerived<CollectionDeviceBusi>(device);
        if (busi == nullptr) {
            UBSE_LOG_ERROR << "Failed to convert to CollectionDeviceBusi";
            continue;
        }
        // 获取businstance绑定的vfe;
        auto subIdevs = busi->GetSubDevIdev();
        for (auto& vfeIdev : subIdevs) {
            if (vfeIdev == nullptr) {
                UBSE_LOG_WARN << "Skip null vfe idev when binding vfe to npu";
                continue;
            }
            // vfe-pfe
            auto pfeIdev = vfeIdev->GetParentPfe();
            if (pfeIdev == nullptr) {
                UBSE_LOG_WARN << "Parent pfe is null, vfe: " << vfeIdev->GetIdStr();
                continue;
            }
            // pfe-david;
            auto npu = pfeIdev->GetBondingDevDavid();
            if (npu == nullptr) {
                UBSE_LOG_WARN << "Bonding david null, vfe: " << vfeIdev->GetIdStr();
                continue;
            }
            auto ret = BindDevice(npu, vfeIdev);
            if (ret != UBSE_OK) {
                UBSE_LOG_ERROR << "Failed to bind vfe to npu, npu: " << npu->GetIdStr()
                               << ", vfe: " << vfeIdev->GetIdStr();
            }
        }
    }
    return UBSE_OK;
}

std::shared_ptr<CollectionDevice> ResourceCollection::GetDeviceByDevId(const CollectionDevId& devId,
                                                                       const CollectionDeviceType& type)
{
    if (devId.empty() || type >= CollectionDeviceType::COLLECTION_DEVICE_TYPE_COUNT) {
        UBSE_LOG_ERROR << "devId is empty or invalid device type, devId: " << devId
                       << " type: " << static_cast<uint8_t>(type);
        return nullptr;
    }
    std::shared_lock<std::shared_mutex> lock(mutex_);
    if (devIdToDevice_.size() != static_cast<uint32_t>(CollectionDeviceType::COLLECTION_DEVICE_TYPE_COUNT)) {
        UBSE_LOG_ERROR << "devIdToDevice_ map is incomplete";
        return nullptr;
    }
    auto& devIdToDeviceMap = devIdToDevice_[DeviceTypeToUint8(type)];
    if (devIdToDeviceMap.find(devId) == devIdToDeviceMap.end()) {
        UBSE_LOG_ERROR << "Can not find device by devId";
        return nullptr;
    }
    return devIdToDeviceMap[devId];
}

std::shared_ptr<CollectionDevice> ResourceCollection::GetDeviceByGuid(const CollectionGuid& guid)
{
    if (!ValidateGuid(guid)) {
        UBSE_LOG_ERROR << "Guid is invalid, guid: " << guid;
        return nullptr;
    }
    std::shared_lock<std::shared_mutex> lock(mutex_);
    if (guidToDevice_.find(guid) == guidToDevice_.end()) {
        UBSE_LOG_WARN << "Can not find device by guid, guid: " << guid;
        return nullptr;
    }
    return guidToDevice_[guid];
}

UbseResult ResourceCollection::GetDevicesByType(const CollectionDeviceType& type, CollectionDevIdToDevice& sameTypeDevs)
{
    if (type >= CollectionDeviceType::COLLECTION_DEVICE_TYPE_COUNT) {
        UBSE_LOG_ERROR << "Type is invalid";
        return UBSE_ERROR_INVAL;
    }
    std::shared_lock<std::shared_mutex> lock(mutex_);
    sameTypeDevs = devIdToDevice_[static_cast<uint8_t>(type)];
    return UBSE_OK;
}

std::shared_ptr<CollectionDeviceBusi> ResourceCollection::GetDeviceHostBusInstance()
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    if (devIdToDevice_.size() < static_cast<uint32_t>(CollectionDeviceType::COLLECTION_DEVICE_TYPE_COUNT)) {
        UBSE_LOG_ERROR << "devIdToDevice_ map is incomplete";
        return nullptr;
    }
    // host businstance
    if (devIdToDevice_[static_cast<uint8_t>(CollectionDeviceType::HOST_BUSINSTANCE)].empty()) {
        UBSE_LOG_ERROR << "Host bus instance not exist";
        return nullptr;
    }
    auto first = devIdToDevice_[static_cast<uint8_t>(CollectionDeviceType::HOST_BUSINSTANCE)].begin();
    return CollectionDevice::CollectionToDerived<CollectionDeviceBusi>(first->second);
}

std::vector<std::shared_ptr<CollectionDeviceIdevVfe>> ResourceCollection::GetDeviceAllComSharedIdevVfe()
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    std::vector<std::shared_ptr<CollectionDeviceIdevVfe>> devComSharedIdevVfes{};
    for (auto& kv : devIdToDevice_[static_cast<uint8_t>(CollectionDeviceType::V_IDEV)]) {
        auto devVfeBase = kv.second;
        auto devVfe = CollectionDevice::CollectionToDerived<CollectionDeviceIdevVfe>(devVfeBase);
        if (devVfe != nullptr && devVfe->GetIsComSharedFe()) {
            UBSE_LOG_INFO << "Get com shared vfe, id: " << devVfe->GetIdStr();
            devComSharedIdevVfes.push_back(devVfe);
        }
    }
    return devComSharedIdevVfes;
}
UbseResult ResourceCollection::RemoveDeviceEmptyVmBusi(const std::shared_ptr<CollectionDevice>& baseDev)
{
    auto dev = CollectionDevice::CollectionToDerived<CollectionDeviceBusi>(std::move(baseDev));
    if (dev == nullptr) {
        UBSE_LOG_ERROR << "dev is nullptr";
        return UBSE_ERROR_INVAL;
    }
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto subDevNicPfes = dev->GetSubDevNicPfe();
    if (!subDevNicPfes.empty()) {
        UBSE_LOG_ERROR << "Sub nic pfe device is not empty";
        return UBSE_ERROR;
    }
    auto subDevNicVfes = dev->GetSubDevNicVfe();
    if (!subDevNicVfes.empty()) {
        UBSE_LOG_ERROR << "Sub nic vfe device is not empty";
        return UBSE_ERROR;
    }
    auto subDevIdevs = dev->GetSubDevIdev();
    if (!subDevIdevs.empty()) {
        UBSE_LOG_ERROR << "Sub idev device is not empty";
        return UBSE_ERROR;
    }
    guidToDevice_.erase(dev->GetGuid());
    auto& allVmBusi = devIdToDevice_[DeviceTypeToUint8(CollectionDeviceType::VM_BUSINSTANCE)];
    if (allVmBusi.find(dev->GetGuid()) == allVmBusi.end()) {
        UBSE_LOG_ERROR << "No such device in devIdToDevice_ map, guid: " << dev->GetGuid();
        return UBSE_ERROR;
    }
    allVmBusi.erase(dev->GetGuid());
    return UBSE_OK;
}
UbseResult ResourceCollection::AddDevIdevPfe(const std::shared_ptr<CollectionDeviceUbCtrl>& ubCtrlDev,
                                             const std::shared_ptr<CollectionDeviceIdevPfe>& pfeDev)
{
    auto device = CollectionDevice::CollectionToBase(pfeDev);
    auto ret = SetDevice(device);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to add idev pfe";
        return ret;
    }
    auto actualPfeDev = CollectionDevice::CollectionToDerived<CollectionDeviceIdevPfe>(device);
    ubCtrlDev->SetSubDevIdev(actualPfeDev);
    actualPfeDev->SetParentUbCtl(ubCtrlDev);
    return ret;
}

UbseResult ResourceCollection::AddDevIdevVfe(const std::shared_ptr<CollectionDeviceIdevPfe>& pfeDev,
                                             const std::shared_ptr<CollectionDeviceIdevVfe>& vfeDev)
{
    auto device = CollectionDevice::CollectionToBase(vfeDev);
    auto ret = SetDevice(device);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to add idev vfe";
        return ret;
    }
    auto actualVfeDev = CollectionDevice::CollectionToDerived<CollectionDeviceIdevVfe>(device);
    pfeDev->SetSubDevIdev(actualVfeDev);
    actualVfeDev->SetParentPfe(pfeDev);
    return ret;
}
std::shared_ptr<CollectionDeviceUbCtrl> ConstructUbCtrlObject(const UbseMtiUbController& ubController)
{
    CollectDeviceLoc devLoc;
    devLoc.chipId = ubController.chipId;
    devLoc.dieId = ubController.dieId;
    return std::make_shared<CollectionDeviceUbCtrl>(devLoc);
}
std::shared_ptr<CollectionDeviceIdevPfe> ConstructIdevPfe(const UbseMtiIdevPfe& idevPfe)
{
    CollectDeviceLoc devLoc;
    devLoc.chipId = idevPfe.ubController.chipId;
    devLoc.dieId = idevPfe.ubController.dieId;
    devLoc.pfeId = idevPfe.pfeId;
    devLoc.eid = idevPfe.eid; // pfe idevice的eid，由guid反查获得
    devLoc.guid = CollectionStringUtil::GuidToStr(idevPfe.guid);
    return std::make_shared<CollectionDeviceIdevPfe>(devLoc);
}
std::shared_ptr<CollectionDeviceIdevVfe> ConstructIdevVfe(const UbseMtiIdevVfe& idevVfe)
{
    CollectDeviceLoc devLoc;
    devLoc.chipId = idevVfe.ubController.chipId;
    devLoc.dieId = idevVfe.ubController.dieId;
    devLoc.pfeId = idevVfe.pfeId;
    devLoc.vfeId = idevVfe.vfeId;
    devLoc.guid = CollectionStringUtil::GuidToStr(idevVfe.guid);
    return std::make_shared<CollectionDeviceIdevVfe>(devLoc);
}
UbseResult ResourceCollection::CollectUbCtrlIdev()
{
    UBSE_LOG_INFO << "Start to collect ubctrl and idev";
    std::vector<UbseMtiIdevPfe> feList{};
    // 调用GetIdevFeList 来获取pfeList
    if (const UbseResult ret = UbseMtiUrma::GetInstance().GetIdevFeList(feList); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get fe list, " << FormatRetCode(ret);
        return ret;
    }
    // 遍历 pfeList
    for (const auto& idevPfe : feList) {
        auto ubCtrlDevPtr = ConstructUbCtrlObject(idevPfe.ubController);
        auto device = CollectionDevice::CollectionToBase(ubCtrlDevPtr);
        if (auto ret = SetDevice(device); ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to add ub controller";
            return ret;
        }
        ubCtrlDevPtr = CollectionDevice::CollectionToDerived<CollectionDeviceUbCtrl>(device);
        auto idevPfePtr = ConstructIdevPfe(idevPfe);
        auto ret = AddDevIdevPfe(ubCtrlDevPtr, idevPfePtr);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to add idev pfe";
            return ret;
        }
        idevPfePtr = CollectionDevice::CollectionToDerived<CollectionDeviceIdevPfe>(
            GetDeviceByDevId(idevPfePtr->GetIdStr(), idevPfePtr->GetType()));
        for (const auto& idevVfe : idevPfe.vfeList) {
            auto idevVfePtr = ConstructIdevVfe(idevVfe);
            if (ret = AddDevIdevVfe(idevPfePtr, idevVfePtr); ret != UBSE_OK) {
                UBSE_LOG_ERROR << "Failed to add idev vfe";
                return ret;
            }
        }
    }
    UBSE_LOG_INFO << "Success to collect ubctrl and idev";
    return UBSE_OK;
}

void GetDavidPfeLoc(const UbseMtiDavid& david, const UbseMtiIdevPfe& idevPfe, CollectDeviceLoc& davidDevLoc,
                    CollectDeviceLoc& pfeDevLoc)
{
    davidDevLoc.slotId = david.slotId;
    davidDevLoc.chipId = david.chipId;
    pfeDevLoc.chipId = idevPfe.ubController.chipId;
    pfeDevLoc.dieId = idevPfe.ubController.dieId;
    pfeDevLoc.pfeId = idevPfe.pfeId;
}

UbseResult ResourceCollection::AddDavidAndBindToIdevPfe(CollectDeviceLoc& davidDevLoc, CollectDeviceLoc& pfeDevLoc)
{
    auto davidDev = std::make_shared<CollectionDeviceDavid>(davidDevLoc);
    // 1650pfevfepfe
    auto pfeDevId = CollectionDevice::GetDevIdByDevLoc(pfeDevLoc, CollectionDeviceType::P_IDEV);
    auto existPfeBase = GetDeviceByDevId(pfeDevId, CollectionDeviceType::P_IDEV);
    if (existPfeBase == nullptr) {
        UBSE_LOG_ERROR << "Pfe device is not exist, devId: " << pfeDevId;
        return UBSE_ERROR;
    }
    auto existPfe = CollectionDevice::CollectionToDerived<CollectionDeviceIdevPfe>(existPfeBase);
    if (existPfe == nullptr) {
        UBSE_LOG_ERROR << "Pfe is nullptr";
        return UBSE_ERROR;
    }
    // slotId chipId 0xff, pfe
    if (davidDevLoc.slotId == SPECIAL_FE_VAL && davidDevLoc.chipId == SPECIAL_FE_VAL) {
        // pfe
        existPfe->SetIsComSharedFe(true);
        for (const auto& vfe : existPfe->GetSubDevVfe()) {
            if (vfe == nullptr) {
                UBSE_LOG_ERROR << "Vfe is null";
                continue;
            }
            vfe->SetIsComSharedFe(true);
        }
    } else {
        auto device = CollectionDevice::CollectionToBase(davidDev);
        if (auto ret = SetDevice(device); ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to add david device";
            return ret;
        }
        davidDev = CollectionDevice::CollectionToDerived<CollectionDeviceDavid>(device);
        if (auto ret = BindDevice(davidDev, existPfe); ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to bind david and idev pfe, ret: " << ret;
            return ret;
        }
    }
    return UBSE_OK;
}

UbseResult ResourceCollection::CollectIdevPfeDavid()
{
    UBSE_LOG_INFO << "Start to collect david and bind idev with david";
    UbseMtiIdevFeDavidMapping davidDevMapping{};
    if (const auto ret = UbseMtiUrma::GetInstance().GetIdevFeDavidMapping(davidDevMapping); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get david mapping, " << FormatRetCode(ret);
        return ret;
    }
    for (const auto& [david, idevPfe] : davidDevMapping) {
        CollectDeviceLoc davidDevLoc;
        CollectDeviceLoc pfeDevLoc;
        GetDavidPfeLoc(david, idevPfe, davidDevLoc, pfeDevLoc);
        if (auto ret = AddDavidAndBindToIdevPfe(davidDevLoc, pfeDevLoc); ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to add david and bind pfe";
            return ret;
        }
    }
    UBSE_LOG_INFO << "Success to collect david and bind idev with david";
    return UBSE_OK;
}

void GetNicVfeLoc(const UbseMti1825Vf& mti1825Vf, CollectDeviceLoc& nicFeLoc)
{
    nicFeLoc.slotId = mti1825Vf.slotId;
    nicFeLoc.chipId = mti1825Vf.chipId;
    nicFeLoc.dieId = mti1825Vf.dieId;
    nicFeLoc.pfeId = mti1825Vf.pfId;
    nicFeLoc.vfeId = mti1825Vf.vfId;
    nicFeLoc.guid = CollectionStringUtil::GuidToStr(mti1825Vf.guid);
}

void GetNicPfeLoc(const UbseMti1825Pf& mti1825Pf, CollectDeviceLoc& nicFeLoc)
{
    nicFeLoc.slotId = mti1825Pf.slotId;
    nicFeLoc.chipId = mti1825Pf.chipId;
    nicFeLoc.dieId = mti1825Pf.dieId;
    nicFeLoc.pfeId = mti1825Pf.pfId;
    nicFeLoc.eid = mti1825Pf.eid;
    nicFeLoc.guid = CollectionStringUtil::GuidToStr(mti1825Pf.guid);
}

UbseResult ResourceCollection::AddNicFe(const UbseMti1825Pf& mti1825Pf)
{
    CollectDeviceLoc nicPfeLoc;
    GetNicPfeLoc(mti1825Pf, nicPfeLoc);
    auto devNicPfe = std::make_shared<CollectionDeviceNicPfe>(nicPfeLoc);
    if (!ValidateGuid(nicPfeLoc.guid)) {
        UBSE_LOG_ERROR << "Failed to transfer guid from array to string";
        return UBSE_ERROR;
    }
    auto device = CollectionDevice::CollectionToBase(devNicPfe);
    auto ret = SetDevice(device);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to add nic pfe: {" << mti1825Pf.slotId << ", " << mti1825Pf.chipId << ", "
                       << mti1825Pf.dieId << ", " << mti1825Pf.pfId << "}";
        return ret;
    }
    devNicPfe = CollectionDevice::CollectionToDerived<CollectionDeviceNicPfe>(device);
    for (auto mti1825Vf : mti1825Pf.vfList) {
        CollectDeviceLoc nicVfeLoc;
        GetNicVfeLoc(mti1825Vf, nicVfeLoc);
        auto devNicVfe = std::make_shared<CollectionDeviceNicVfe>(nicVfeLoc);
        if (!ValidateGuid(nicVfeLoc.guid)) {
            UBSE_LOG_ERROR << "Failed to transfer guid from array to string";
            return UBSE_ERROR;
        }
        device = CollectionDevice::CollectionToBase(devNicVfe);
        ret = SetDevice(device);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to add nic vfe: {" << mti1825Vf.slotId << ", " << mti1825Vf.chipId << ", "
                           << mti1825Vf.dieId << ", " << mti1825Vf.pfId << ", " << mti1825Vf.vfId << "}";
            return ret;
        }
        devNicVfe = CollectionDevice::CollectionToDerived<CollectionDeviceNicVfe>(device);
        devNicPfe->SetSubNicVfe(devNicVfe);
        devNicVfe->SetParentNicPfe(devNicPfe);
    }
    return UBSE_OK;
}

UbseResult ResourceCollection::CollectNic()
{
    std::vector<UbseMti1825Pf> pfList{};
    auto ret = UbseMti1825::GetInstance().Get1825FeList(pfList);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get list of nfe fe operations";
        return ret;
    }
    for (auto& feInfo : pfList) {
        if (ret = AddNicFe(feInfo); ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to add nic fe";
            return ret;
        }
    }
    return UBSE_OK;
}

UbseResult ResourceCollection::GetDavidSlotId(uint8_t& slotId)
{
    CollectionDevIdToDevice davidMap;
    auto ret = GetDevicesByType(CollectionDeviceType::NPU, davidMap);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get david device";
        return ret;
    }
    for (auto& davidInfo : davidMap) {
        auto deviceDavid = CollectionDevice::CollectionToDerived<CollectionDeviceDavid>(davidInfo.second);
        if (deviceDavid != nullptr) {
            slotId = deviceDavid->GetDeviceLoc().slotId;
            return UBSE_OK;
        }
    }
    return UBSE_ERROR;
}
std::shared_ptr<CollectionDeviceIdevVfe> ResourceCollection::GetIdevVfeByGuid(const std::string& guid)
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    for (auto& kv : devIdToDevice_[static_cast<uint8_t>(CollectionDeviceType::V_IDEV)]) {
        auto& vfe = kv.second;
        if (vfe->GetGuid() == guid) {
            return CollectionDevice::CollectionToDerived<CollectionDeviceIdevVfe>(vfe);
        }
    }
    UBSE_LOG_WARN << "Can not find vfe by guid: " << guid;
    return nullptr;
}

UbseResult ResourceCollection::QueryBusiSubDevices(const std::vector<UbseMtiBusInstSubDevice>& subDevices,
                                                   std::shared_ptr<CollectionDeviceBusi>& devBusi)
{
    for (const auto& subDevice : subDevices) {
        CollectionGuid guid = CollectionStringUtil::GuidToStr(subDevice.guid);
        if (!ValidateGuid(guid)) {
            UBSE_LOG_ERROR << "Invalid guid: " << guid;
            return UBSE_ERROR;
        }
        // 1825
        if (auto devNicBase = GetDeviceByGuid(guid);
            devNicBase != nullptr && (devNicBase->GetType() == CollectionDeviceType::NIC_PFE ||
                                      devNicBase->GetType() == CollectionDeviceType::NIC_VFE)) {
            const mti::bus_instance::UbseMtiEid zeroEid{};
            if (subDevice.eid != zeroEid) {
                devNicBase->SetEid(subDevice.eid);
            } else {
                UBSE_LOG_DEBUG << "Skip empty sub devices eid, guid: " << guid;
            }
            BindDevice(devBusi, devNicBase);
        } else if (auto devVfe = GetIdevVfeByGuid(guid);
                   devVfe != nullptr && devVfe->GetType() == CollectionDeviceType::V_IDEV) {
            if (devBusi->GetType() != CollectionDeviceType::VM_BUSINSTANCE) {
                continue; // VM bus instance vfe
            }
            BindDevice(devBusi, devVfe);
        } else {
            UBSE_LOG_WARN << "Device not found via guid: " << guid;
        }
    }
    return UBSE_OK;
}

UbseResult ResourceCollection::CollectBusInstance()
{
    std::vector<UbseMtiBusInst> busInstanceList{};
    auto ret = UbseMtiBusInstance::GetInstance().GetBusInstanceList(busInstanceList);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "GetBusInstanceList failed, " << FormatRetCode(ret);
        return ret;
    }
    for (const auto& busInstanceInfo : busInstanceList) {
        std::shared_ptr<CollectionDeviceBusi> devBusi;
        CollectionGuid guid = CollectionStringUtil::GuidToStr(busInstanceInfo.guid);
        if (auto baseDev = GetDeviceByGuid(guid); baseDev != nullptr) {
            devBusi = CollectionDevice::CollectionToDerived<CollectionDeviceBusi>(baseDev);
        } else {
            devBusi = std::make_shared<CollectionDeviceBusi>(
                guid, busInstanceInfo.eid, std::to_string(busInstanceInfo.upi),
                busInstanceInfo.type == UbseMtiBusInstanceType::HOST ? CollectionDeviceType::HOST_BUSINSTANCE :
                                                                       CollectionDeviceType::VM_BUSINSTANCE);
            auto devBusiBase = CollectionDevice::CollectionToBase(devBusi);
            if (devBusiBase == nullptr) {
                UBSE_LOG_ERROR << "Failed to convert to base device";
                return UBSE_ERROR;
            }

            if (ret = SetDevice(devBusiBase); ret != UBSE_OK) {
                UBSE_LOG_ERROR << "Cannot add bus instance, guid: " << devBusiBase->GetGuid();
                return ret;
            }
            devBusi = CollectionDevice::CollectionToDerived<CollectionDeviceBusi>(devBusiBase);
        }
        if (devBusi == nullptr) {
            UBSE_LOG_ERROR << "Bus instance is null";
            return UBSE_ERROR;
        }
        if (ret = QueryBusiSubDevices(busInstanceInfo.subDevices, devBusi); ret != UBSE_OK) {
            return ret;
        }
    }
    UBSE_LOG_INFO << "Success to get bus instance and sub devices from sysfs";
    return UBSE_OK;
}

UbseResult ResourceCollection::CollectDavidAffinityNic()
{
    UBSE_LOG_INFO << "Start to collect david and nic affinity";
    ProductType productType;
    auto ret = GetProductType(productType);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "GetProductType failed, " << FormatRetCode(ret);
        return ret;
    }
    CollectionDavidDevIdTo1825DevId davidDevIdTo1825DevId{};
    ret = GenerateDavidNicMap(productType, davidDevIdTo1825DevId);
    if (ret != UBSE_OK) {
        return ret;
    }
    return SetDavidAffinityNic(davidDevIdTo1825DevId);
}

UbseResult ResourceCollection::GenerateDavidNicMap(ProductType productType,
                                                   CollectionDavidDevIdTo1825DevId& davidDevIdTo1825DevId)
{
    uint8_t davidSlotId = 0;
    auto ret = GetDavidSlotId(davidSlotId);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "GetDavidSlotId failed, " << FormatRetCode(ret);
        return ret;
    }
    if (productType == ProductType::SERVER) {
        for (const auto& [davidChip, nicSlot, nicChip, nicPf] : SERVER_DAVID_NIC_MAPPING) {
            davidDevIdTo1825DevId.insert(
                {CollectionStringUtil::CollectionJoinStr(static_cast<uint8_t>(CollectionDeviceType::NPU), davidSlotId,
                                                         davidChip),
                 CollectionStringUtil::CollectionJoinStr(static_cast<uint8_t>(CollectionDeviceType::NIC_PFE), nicSlot,
                                                         nicChip, nicPf)});
        }
        return UBSE_OK;
    }

    // POD类型需要区分1825网卡光模块类型：2*400G对应默认映射，4*200G对应专用映射
    // hinicadm5查询失败或解析失败时，保守退回默认2*400G映射，避免阻塞资源采集
    NicOptModuleType optModuleType = NicOptModuleType::M_2X400G;
    ret = GetNicOptModuleType(optModuleType);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "GetNicOptModuleType failed, " << FormatRetCode(ret) << ", fallback to default 2*400G";
        optModuleType = NicOptModuleType::M_2X400G;
    }
    const bool is4X200G = (optModuleType == NicOptModuleType::M_4X200G);
    const std::vector<std::tuple<uint8_t, uint8_t, uint8_t, uint8_t, uint8_t>>* selectMapping = nullptr;
    if (productType == ProductType::POD_16_1825) {
        selectMapping = is4X200G ? &POD_16_1825_DAVID_NIC_MAPPING_4_200G : &POD_16_1825_DAVID_NIC_MAPPING;
    } else {
        selectMapping = is4X200G ? &POD_32_1825_DAVID_NIC_MAPPING_4_200G : &POD_32_1825_DAVID_NIC_MAPPING;
    }
    for (const auto& [davidSlot, davidChip, nicSlot, nicChip, nicPf] : *selectMapping) {
        if (davidSlot == davidSlotId) {
            davidDevIdTo1825DevId.insert(
                {CollectionStringUtil::CollectionJoinStr(static_cast<uint8_t>(CollectionDeviceType::NPU), davidSlot,
                                                         davidChip),
                 CollectionStringUtil::CollectionJoinStr(static_cast<uint8_t>(CollectionDeviceType::NIC_PFE), nicSlot,
                                                         nicChip, nicPf)});
        }
    }
    return UBSE_OK;
}

UbseResult ResourceCollection::GetNicOptModuleType(NicOptModuleType& optModuleType)
{
    // 光模块类型为静态硬件属性，成功检测后缓存，避免每次采集刷新重复执行hinicadm5命令
    {
        std::lock_guard<std::mutex> lock(optModuleTypeMutex_);
        if (optModuleTypeCached_) {
            optModuleType = optModuleTypeCache_;
            return UBSE_OK;
        }
    }
    // 第一步：通过hinicadm5 info获取卡片名称，输出格式示例：|----hinic0(CAL_2X400G_POD)
    constexpr char realCmd[] = "hinicadm5 info";
    std::string result;
    UbseResult ret = ubse::utils::UbseOsUtil::Exec(realCmd, result);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "GetNicOptModuleType failed, " << FormatRetCode(ret) << " ,output: " << result;
        return ret;
    }
    UBSE_LOG_DEBUG << "hinicadm5 info output: " << result;
    std::string cardName;
    for (const auto& line : SplitLines(result)) {
        // 卡片行形如 |----hinic0(....),PF信息行形如 |--------0000f(NIC:....)，需要跳过PF行
        size_t pos = line.find("----");
        if (pos == std::string::npos) {
            continue;
        }
        size_t nameStart = pos + 4;
        if (nameStart >= line.size() || line[nameStart] == '-') {
            continue;
        }
        size_t nameEnd = line.find('(', nameStart);
        if (nameEnd == std::string::npos) {
            continue;
        }
        cardName = line.substr(nameStart, nameEnd - nameStart);
        if (!cardName.empty()) {
            break;
        }
    }
    if (cardName.empty()) {
        UBSE_LOG_WARN << "Failed to get card name from hinicadm5 info, output: " << result;
        return UBSE_ERROR;
    }
    // 卡名来自子进程输出且需拼接进shell命令，仅允许字母数字字符，防止命令注入
    if (std::any_of(cardName.begin(), cardName.end(),
                    [](char c) { return std::isalnum(static_cast<unsigned char>(c)) == 0; })) {
        UBSE_LOG_WARN << "Invalid card name from hinicadm5 info: " << cardName;
        return UBSE_ERROR;
    }
    // 第二步：通过hinicadm5 info -i <cardName>获取该卡的port num和port speed
    std::string cardCmd = std::string(realCmd) + " -i " + cardName;
    std::string cardResult;
    ret = ubse::utils::UbseOsUtil::Exec(cardCmd, cardResult);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << cardCmd << " failed, " << FormatRetCode(ret) << " ,output: " << cardResult;
        return UBSE_ERROR;
    }
    UBSE_LOG_DEBUG << cardCmd << " output: " << cardResult;
    optModuleType = ParseNicOptModuleType(cardResult);
    if (optModuleType == NicOptModuleType::UNKNOWN) {
        UBSE_LOG_WARN << "Failed to parse nic optical module type, output: " << cardResult;
        // 解析失败不缓存，由调用方保守回退默认2*400G映射，下次采集可重试
        return UBSE_ERROR;
    }
    CacheNicOptModuleType(optModuleType);
    return UBSE_OK;
}

NicOptModuleType ResourceCollection::ParseNicOptModuleType(const std::string& cmdOutput)
{
    // hinicadm5 info -i <cardName>输出中包含port num和port speed，用于区分光模块类型：
    // port num==4且port speed==200Gbps为4*200G,port num==2且port speed==400Gbps为2*400G
    std::string portNum;
    std::string portSpeed;
    for (const auto& line : SplitLines(cmdOutput)) {
        size_t colonPos = line.find(':');
        if (colonPos == std::string::npos) {
            continue;
        }
        if (line.find("port num") != std::string::npos) {
            portNum = Trim(line.substr(colonPos + 1));
        } else if (line.find("port speed") != std::string::npos) {
            portSpeed = Trim(line.substr(colonPos + 1));
        }
    }
    if (portNum == "4" && portSpeed == "200Gbps") {
        return NicOptModuleType::M_4X200G;
    }
    if (portNum == "2" && portSpeed == "400Gbps") {
        return NicOptModuleType::M_2X400G;
    }
    return NicOptModuleType::UNKNOWN;
}

UbseResult ResourceCollection::SetDavidAffinityNic(const CollectionDavidDevIdTo1825DevId& davidDevIdTo1825DevId)
{
    CollectionDevIdToDevice davidMap;
    auto ret = GetDevicesByType(CollectionDeviceType::NPU, davidMap);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get david device";
        return ret;
    }
    CollectionDevIdToDevice nicMap;
    ret = GetDevicesByType(CollectionDeviceType::NIC_PFE, nicMap);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get 1825 device";
        return ret;
    }
    for (auto& davidKv : davidMap) {
        CollectionDavidDevId davidDevId = davidKv.first;
        auto it = davidDevIdTo1825DevId.find(davidDevId);
        if (it == davidDevIdTo1825DevId.end()) {
            UBSE_LOG_WARN << "Cannot find david affinity 1825 , david id: " << davidDevId;
            continue;
        }

        auto nicId = it->second;
        auto itNic = nicMap.find(nicId);
        if (itNic == nicMap.end()) {
            UBSE_LOG_WARN << "Failed to get 1825 device, nic id: " << nicId;
            continue;
        }

        auto deviceDavid = CollectionDevice::CollectionToDerived<CollectionDeviceDavid>(davidKv.second);
        if (deviceDavid == nullptr) {
            UBSE_LOG_ERROR << "Failed to get david device";
            return UBSE_ERROR;
        }
        auto deviceNic = CollectionDevice::CollectionToDerived<CollectionDeviceNicPfe>(itNic->second);
        if (deviceNic == nullptr) {
            UBSE_LOG_ERROR << "Failed to get 1825 device";
            return UBSE_ERROR;
        }
        deviceDavid->SetAffinityDevNicPfe(deviceNic);
        deviceNic->SetAffinityDevDavid(deviceDavid);
        if (!deviceNic->GetSubNicVfe().empty() && deviceNic->GetSubNicVfe()[0] != nullptr) {
            deviceDavid->SetAffinityDevNicVfe(deviceNic->GetSubNicVfe()[0]);
            deviceNic->GetSubNicVfe()[0]->SetAffinityDevDavid(deviceDavid);
        }
    }
    return UBSE_OK;
}

std::vector<std::string> ResourceCollection::SplitLines(std::string result)
{
    std::istringstream iss(result);
    std::string line;
    std::vector<std::string> lines;
    while (std::getline(iss, line)) {
        line = Trim(line);
        if (!line.empty()) {
            lines.push_back(line);
        }
    }
    return lines;
}

std::vector<std::string> ResourceCollection::SplitFields(std::vector<std::string> lines)
{
    std::vector<std::string> fields;
    if (lines.empty()) {
        UBSE_LOG_ERROR << "lines is empty";
        return fields;
    }

    std::string firstLine = lines[0];
    size_t start = 0;
    size_t end = firstLine.find(' ');
    while (end != std::string::npos) {
        fields.push_back(firstLine.substr(start, end - start));
        start = end + 1;
        end = firstLine.find(' ', start);
    }
    fields.push_back(firstLine.substr(start));
    return fields;
}

/**
 * @brief 查询产品类型
 * 使用ipmitool命令获取产品类型，如果命令输出的第一行的第十一个字段为ff，则当前环境是server环境；如果为00则为POD环境；否则返回失败。
 * 若当前为POD环境，查看此命令输出的第二行的第一个字段，如果值为10，则当前环境为POD 16 1825环境；如果值为20，则当前环境为POD 32 1825环境；
 * 否则返回失败。
 * @param [in/out] productType: 产品类型
 * @return 成功返回0, 失败返回非0
 */
UbseResult ResourceCollection::GetProductType(ProductType& productType)
{
    // 产品类型在单次运行期间不会变化，成功查询后缓存结果，避免重复执行ipmitool命令
    {
        std::lock_guard<std::mutex> lock(productTypeMutex_);
        if (productTypeCached_) {
            productType = productTypeCache_;
            return UBSE_OK;
        }
    }
    constexpr char realCmd[] = "ipmitool raw 0x30 0x94 0xdb 0x07 0x00 0x6a 0x08 0x00 0x00 0x00 0xff";
    std::string result;
    UbseResult ret = ubse::utils::UbseOsUtil::Exec(realCmd, result);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "impitool query product type failed, " << FormatRetCode(ret) << " ,output: " << result;
        return UBSE_ERROR;
    }
    UBSE_LOG_INFO << "Impitool query product type successfully, output: " << result;
    std::vector<std::string> lines = SplitLines(result);
    if (lines.empty()) {
        return UBSE_ERROR;
    }
    std::vector<std::string> fields = SplitFields(lines);
    if (fields.size() < 11) { // 11:第一行不能少于11个字段，第11个字段用来区分产品类型
        UBSE_LOG_ERROR << "Invalid output format: not enough fields";
        return UBSE_ERROR;
    }
    const std::string eleventhField = fields[10];
    if (eleventhField == "ff") {
        productType = ProductType::SERVER;
        CacheProductType(productType);
        return UBSE_OK;
    } else if (eleventhField == "00") {
        if (lines.size() < 2) { // 2: pod类型此命令两行输出
            UBSE_LOG_ERROR << "Invalid output format: wrong number of lines";
            return UBSE_ERROR;
        }
        std::string field1 = lines[1].substr(0, 2);
        if (field1 == "10") {
            productType = ProductType::POD_16_1825;
        } else if (field1 == "20") {
            productType = ProductType::POD_32_1825;
        } else {
            UBSE_LOG_ERROR << "Unknown product type";
            return UBSE_ERROR;
        }
    } else {
        UBSE_LOG_ERROR << "Unknown product type";
        return UBSE_ERROR;
    }
    CacheProductType(productType);
    return UBSE_OK;
}

void ResourceCollection::CacheProductType(ProductType productType)
{
    std::lock_guard<std::mutex> lock(productTypeMutex_);
    productTypeCache_ = productType;
    productTypeCached_ = true;
}

void ResourceCollection::CacheNicOptModuleType(NicOptModuleType optModuleType)
{
    std::lock_guard<std::mutex> lock(optModuleTypeMutex_);
    optModuleTypeCache_ = optModuleType;
    optModuleTypeCached_ = true;
}

void ResourceCollection::RefreshPfeEid()
{
    const mti::bus_instance::UbseMtiEid zeroEid{};
    std::map<CollectionGuid, mti::bus_instance::UbseMtiEid> guidToEid;
    for (const auto& [guid, eid] : mti::BuildGuidToEidMap()) {
        if (eid == zeroEid) {
            continue;
        }
        guidToEid[CollectionStringUtil::GuidToStr(guid)] = eid;
    }
    std::unique_lock<std::shared_mutex> lock(mutex_);
    for (auto& devMap : devIdToDevice_) {
        for (auto& [devId, dev] : devMap) {
            if (dev == nullptr) {
                continue;
            }
            const auto type = dev->GetType();
            if (type != CollectionDeviceType::P_IDEV && type != CollectionDeviceType::NIC_PFE) {
                continue;
            }
            const auto it = guidToEid.find(dev->GetGuid());
            if (it == guidToEid.end() || it->second == dev->GetEid()) {
                continue;
            }
            dev->SetEid(it->second);
            UBSE_LOG_DEBUG << "Refresh pfe eid, type: " << static_cast<uint8_t>(type) << ", devId: " << dev->GetIdStr()
                           << ", guid: " << dev->GetGuid();
        }
    }
}

UbseResult ResourceCollection::ValidateAndRefreshNic()
{
    UBSE_LOG_DEBUG << "Start to validate and refresh nic devices";

    // 1. 查ctrlq最新1825 fe list（锁外执行IO）
    std::vector<UbseMti1825Pf> latestPfList;
    auto ret = UbseMti1825::GetInstance().Get1825FeList(latestPfList);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Failed to get latest 1825 fe list, " << FormatRetCode(ret);
        return ret; // 透传真实错误码：非致命策略由调用方落实（记WARN后沿用本地数据）
    }

    // 2. 差异分析：找出ctrlq有而本地未采集的nic设备
    auto missingGuids = DiffMissingNicGuids(latestPfList);
    if (missingGuids.empty()) {
        UBSE_LOG_DEBUG << "No missing nic devices, refresh skipped";
        return UBSE_OK;
    }

    UBSE_LOG_INFO << "Found " << missingGuids.size() << " missing nic devices, refreshing...";

    // 3. 增量合并新增设备并重跑依赖绑定（幂等安全，失败仅记WARN不阻断）
    MergeMissingNicDevices(latestPfList);

    UBSE_LOG_DEBUG << "Validate and refresh nic devices completed";
    return UBSE_OK;
}

std::vector<std::string> ResourceCollection::DiffMissingNicGuids(const std::vector<UbseMti1825Pf>& latestPfList)
{
    // 提取ctrlq最新nic guid集合（pf+vf）
    std::set<std::string> latestGuids;
    for (const auto& pf : latestPfList) {
        latestGuids.insert(CollectionStringUtil::GuidToStr(pf.guid));
        for (const auto& vf : pf.vfList) {
            latestGuids.insert(CollectionStringUtil::GuidToStr(vf.guid));
        }
    }

    // 获取本地已采集的NIC_PFE/VFE guid集合（读锁，直接访问容器避免与GetDevicesByType锁重入）
    std::set<std::string> collectedGuids;
    {
        std::shared_lock<std::shared_mutex> lock(mutex_);
        const auto& nicPfeMap = devIdToDevice_[DeviceTypeToUint8(CollectionDeviceType::NIC_PFE)];
        for (const auto& [id, dev] : nicPfeMap) {
            collectedGuids.insert(dev->GetGuid());
        }
        const auto& nicVfeMap = devIdToDevice_[DeviceTypeToUint8(CollectionDeviceType::NIC_VFE)];
        for (const auto& [id, dev] : nicVfeMap) {
            collectedGuids.insert(dev->GetGuid());
        }
    }

    // 差集：只处理新增设备（不删除，避免影响已分配资源）
    std::vector<std::string> missingGuids;
    std::set_difference(latestGuids.begin(), latestGuids.end(), collectedGuids.begin(), collectedGuids.end(),
                        std::back_inserter(missingGuids));
    return missingGuids;
}

void ResourceCollection::MergeMissingNicDevices(const std::vector<UbseMti1825Pf>& latestPfList)
{
    // 增量合并新增设备（全量调用AddNicFe，幂等：已存在的设备会复用）
    for (const auto& pf : latestPfList) {
        if (auto ret = AddNicFe(pf); ret != UBSE_OK) {
            UBSE_LOG_WARN << "Failed to add nic fe during refresh, guid: " << CollectionStringUtil::GuidToStr(pf.guid);
            // 不中断，继续处理其他设备
        }
    }

    // 重跑依赖绑定逻辑（幂等安全：已存在的busi只做Set，不会清空重建）
    if (auto ret = CollectBusInstance(); ret != UBSE_OK) {
        UBSE_LOG_WARN << "Failed to refresh bus instance bindings, " << FormatRetCode(ret);
    }
    if (auto ret = CollectDavidAffinityNic(); ret != UBSE_OK) {
        UBSE_LOG_WARN << "Failed to refresh david affinity nic, " << FormatRetCode(ret);
    }
}
} // namespace ubse::npu::controller
