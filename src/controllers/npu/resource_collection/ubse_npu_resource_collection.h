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
#ifndef UBSE_NPU_RESOURCE_COLLECTION_H
#define UBSE_NPU_RESOURCE_COLLECTION_H
#include <atomic>
#include <map>
#include <regex>
#include <shared_mutex>
#include <unordered_map>
#include "ubse_common_def.h"
#include "ubse_npu_resource_collection_def.h"
#include "adapter_plugins/mti/ubse_mti_1825.h"
#include "adapter_plugins/mti/ubse_mti_bus_instance.h"
namespace ubse::npu::controller {
using CollectionDevIdToDevice = std::map<CollectionDevId, std::shared_ptr<CollectionDevice>>;
using CollectionGuidToDevice = CollectionDevIdToDevice;
using CollectionDavidDevId = std::string;
using Collection1825DevId = std::string;
using CollectionDavidDevIdTo1825DevId = std::unordered_map<CollectionDavidDevId, Collection1825DevId>;
class ResourceCollection {
public:
    static ResourceCollection& GetInstance();
    /**
     * 静态资源采集
     * @return 采集结果， UBSE_OK代表采集成功，其它代表采集失败
     */
    UbseResult CollectStaticResource();

    /**
     * 查询采集状态，FINISH代表采集完成，可进行使能/去使能等操作
     */
    CollectionState GetState() const;

    // 数据查询
    /**
     * 通过devId和type来获取对应类型的设备
     * @param devId devId
     * @param type 设备类型
     * @return 类型对应的设备
     */
    std::shared_ptr<CollectionDevice> GetDeviceByDevId(const CollectionDevId& devId, const CollectionDeviceType& type);
    /**
     * 通过guid查询对应设备
     * @param guid guid
     * @return guid对应设备
     */
    std::shared_ptr<CollectionDevice> GetDeviceByGuid(const CollectionGuid& guid);

    /**
     * 通过type查询一类设备
     * @param type 设备类型
     * @param devices 一类设备集合
     * @return 查询结果， UBSE_OK代表采集成功，其它代表采集失败
     */
    UbseResult GetDevicesByType(const CollectionDeviceType& type, CollectionDevIdToDevice& devices);
    std::shared_ptr<CollectionDeviceBusi> GetDeviceHostBusInstance();
    std::vector<std::shared_ptr<CollectionDeviceIdevVfe>> GetDeviceAllComSharedIdevVfe();
    /**
     * NIC数据校验与实时刷新：查ctrlq最新1825设备列表，增量合并到本地容器
     * 重跑bus instance和david affinity绑定（幂等安全）
     * @return 获取1825列表失败时透传相应错误码（由调用方按非致命处理，沿用本地已有数据）；
     *         其余失败仅记日志并返回UBSE_OK
     */
    UbseResult ValidateAndRefreshNic();

    /**
     * 实时刷新pfe eid：遍历本地已采集的P_IDEV、NIC_PFE设备，按guid从/sys/bus/ub/device反查eid并更新
     * 用于规避1825 pfe eid在bus instance中暂未可见导致H2N检查失败的问题
     */
    void RefreshPfeEid();

    UbseResult SetDevice(std::shared_ptr<CollectionDevice>& dev);
    UbseResult RemoveDeviceEmptyVmBusi(const std::shared_ptr<CollectionDevice>& device);
    /**
     * 设备相互绑定(内存概念)
     * @param dev1 需绑定设备1
     * @param dev2 需绑定设备2
     * @return 绑定结果
     */
    static UbseResult BindDevice(const std::shared_ptr<CollectionDevice>& dev1,
                                 const std::shared_ptr<CollectionDevice>& dev2);
    /**
     * 设备相互解绑(内存概念)
     * @param dev1 需解绑设备1
     * @param dev2 需解绑设备2
     * @return 解绑结果
     */
    static UbseResult UnbindDevice(const std::shared_ptr<CollectionDevice>& dev1,
                                   const std::shared_ptr<CollectionDevice>& dev2);

    UbseResult GetProductType(ProductType& productType);

private:
    UbseResult ValidateDevice(const std::shared_ptr<CollectionDevice>& dev);
    ResourceCollection();
    UbseResult AddDevIdevPfe(const std::shared_ptr<CollectionDeviceUbCtrl>& ubCtrlDev,
                             const std::shared_ptr<CollectionDeviceIdevPfe>& pfeDev);
    UbseResult AddDevIdevVfe(const std::shared_ptr<CollectionDeviceIdevPfe>& pfeDev,
                             const std::shared_ptr<CollectionDeviceIdevVfe>& vfeDev);
    UbseResult AddDavidAndBindToIdevPfe(CollectDeviceLoc& davidDevLoc, CollectDeviceLoc& pfeDevLoc);
    UbseResult AddNicFe(const mti::_1825::UbseMti1825Pf& mti1825Pf);
    UbseResult CollectUbCtrlIdev();
    UbseResult CollectIdevPfeDavid();
    UbseResult CollectNic();
    std::shared_ptr<CollectionDeviceIdevVfe> GetIdevVfeByGuid(const std::string& guid);
    UbseResult QueryBusiSubDevices(const std::vector<mti::bus_instance::UbseMtiBusInstSubDevice>& subDevices,
                                   std::shared_ptr<CollectionDeviceBusi>& devBusi);
    UbseResult CollectBusInstance();
    void ClearAllDevices();
    UbseResult BindVfeToNpu();

    UbseResult CollectDavidAffinityNic();

    std::vector<std::string> DiffMissingNicGuids(const std::vector<mti::_1825::UbseMti1825Pf>& latestPfList);

    void MergeMissingNicDevices(const std::vector<mti::_1825::UbseMti1825Pf>& latestPfList);

    UbseResult GenerateDavidNicMap(ProductType productType, CollectionDavidDevIdTo1825DevId& davidDevIdTo1825DevId);

    UbseResult SetDavidAffinityNic(const CollectionDavidDevIdTo1825DevId& davidDevIdTo1825DevId);

    UbseResult GetNicOptModuleType(NicOptModuleType& optModuleType);

    NicOptModuleType ParseNicOptModuleType(const std::string& cmdOutput);

    std::vector<std::string> SplitLines(std::string result);

    std::vector<std::string> SplitFields(std::vector<std::string> lines);

    UbseResult GetDavidSlotId(uint8_t& slotId);

private:
    void CacheProductType(ProductType productType);

    void CacheNicOptModuleType(NicOptModuleType optModuleType);

    std::vector<CollectionDevIdToDevice> devIdToDevice_;
    CollectionGuidToDevice guidToDevice_;
    // 读写锁保护设备容器：查询线程(IPC线程池)并发读、采集/分配/释放线程写
    std::shared_mutex mutex_;
    // 采集状态：StartCollect线程写、请求线程读，用atomic保证无锁并发安全
    std::atomic<CollectionState> state_;
    mutable std::mutex productTypeMutex_;
    ProductType productTypeCache_ = ProductType::SERVER;
    bool productTypeCached_ = false;
    // 光模块类型为静态硬件属性，成功检测后缓存，避免每次采集刷新重复执行hinicadm5命令
    mutable std::mutex optModuleTypeMutex_;
    NicOptModuleType optModuleTypeCache_ = NicOptModuleType::M_2X400G;
    bool optModuleTypeCached_ = false;
};

} // namespace ubse::npu::controller
#endif // UBSE_NPU_RESOURCE_COLLECTION_H
