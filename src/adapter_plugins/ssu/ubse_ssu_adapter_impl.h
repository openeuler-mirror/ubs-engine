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

#ifndef UBSE_SSU_ADAPTER_IMPL_H
#define UBSE_SSU_ADAPTER_IMPL_H

#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "ubse_common_def.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_ssu_adapter_interface.h"
#include "framework/misc/ubse_dl_manager.h"

namespace ubse::adapter_plugins::ssu::def {
using namespace ubse::common::def;
using ubse::utils::UbseDlManager;

constexpr int EID_SIZE = 16;
constexpr int MAX_NAMESPACES_PER_CTRL = 64;
constexpr uint32_t DEV_PATH_SIZE = 128;
constexpr uint32_t DEV_IP_SIZE = 46; // 同 INET6_ADDRSTRLEN，IPv6 文本最长 45 + NUL
constexpr uint32_t SUBNQN_SIZE = 69;
constexpr uint32_t GUID_SIZE = 16;
constexpr uint32_t UUID_SIZE = 16;
constexpr uint32_t USER_DATA_SIZE = 1024;
constexpr uint32_t DEV_NAME_SIZE = 69;
constexpr uint32_t SN_SIZE = 21;
constexpr uint32_t MN_SIZE = 41;

// SSU 库错误码（与 lib_ssu.h 保持一致），用于将 libssu 返回值映射为 UBSE 错误码
constexpr int SSU_OK = 0;
constexpr int SSU_ERR_INVALID_ARG = -1;
constexpr int SSU_ERR_NO_SERVER = -2;
constexpr int SSU_ERR_NETWORK = -3;
constexpr int SSU_ERR_HTTP = -4;
constexpr int SSU_ERR_JSON = -5;
constexpr int SSU_ERR_SERVER = -6;
constexpr int SSU_ERR_UNAUTHORIZED = -7;

typedef struct {
    uint8_t raw[EID_SIZE];
} DevEidT;

enum class DevStatusT : int
{
    DEV_ONLINE = 0,
    DEV_CONNECT_ERROR,
    DEV_DISCOVER_ERROR,
    DEV_IDENTIFY_ERROR,
};

typedef struct {
    DevEidT srcEid;
    DevEidT tgtEid;
    char devIp[DEV_IP_SIZE];
    bool useUb;
    char subNqn[SUBNQN_SIZE];
    uint32_t jettyId;
} DevAddrT;

typedef struct {
    uint64_t ncap;
    uint64_t nsze;
    uint32_t flbas;
    uint8_t dps;
    uint32_t anagrpid;
    uint16_t nvmsetid;
    bool nmic;
} NamespaceBaseAttrT;

typedef struct {
    uint32_t namespaceId;
    uint64_t usedBytes; // 已用容量（字节）
    char devPath[DEV_PATH_SIZE];
    unsigned char guid[GUID_SIZE];
    unsigned char uuid[UUID_SIZE];
    uint8_t userData[USER_DATA_SIZE];
    DevAddrT devAddr;
    NamespaceBaseAttrT baseAttr;
    DevStatusT state;
} DevNamespaceInfoT;

typedef struct {
    uint64_t tnvmcap;
    uint64_t unvmcap;
    bool sgls;
    uint32_t nsCount;
    uint16_t cntlId;
    char name[DEV_NAME_SIZE];
    char devPath[DEV_PATH_SIZE];
    char sn[SN_SIZE];
    char mn[MN_SIZE];
    DevAddrT devAddr;
    DevNamespaceInfoT namespaces[MAX_NAMESPACES_PER_CTRL];
    DevStatusT state;
} DevInfoT;

class UbseSsuAdapterImpl : public UbseSsuAdapterInterface {
public:
    ~UbseSsuAdapterImpl();

    uint32_t GetDevList(std::vector<UbseSsuDevInfo>& ssuInfoList) override;

    uint32_t CreateDevNameSpace(UbseSsuDevNameSpace& nameSpace) override;

    uint32_t DeleteDevNameSpace(const UbseSsuDevNameSpace& nameSpace) override;

    uint32_t AttachDevNameSpace(const std::string& hostNqn, const UbseSsuDevNameSpace& nameSpace) override;

    uint32_t DetachDevNameSpace(const std::string& hostNqn, const UbseSsuDevNameSpace& nameSpace) override;

    uint32_t AddNameSpaceAllowHost(const UbseSsuDevNameSpace& nameSpace, const std::string& hostNqn) override;

    uint32_t RemoveNameSpaceAllowHost(const UbseSsuDevNameSpace& nameSpace, const std::string& hostNqn) override;

    uint32_t GetNameSpaceAllowHostList(const UbseSsuDevNameSpace& nameSpace,
                                       std::vector<std::string>& allowHostList) override;

    uint32_t CreateBlockDevice(const std::string& deviceName, const std::vector<std::string>& devicePathList,
                               const UbseCreateBlockDeviceOptions& options, std::string& devicePath) override;

    int ProbeBlockDevice(const std::string& deviceName, UbseSsuAddressingType addressingType) override;

    uint32_t AssembleBlockDevice(const std::string& deviceName, const std::vector<std::string>& devicePathList,
                                 std::string& devicePath, UbseSsuAddressingType addressingType) override;

    uint32_t StopBlockDevice(const std::string& deviceName) override;

    uint32_t DeleteBlockDevice(const std::string& deviceName) override;

    static UbseSsuAdapterImpl& GetInstance();

    UbseSsuAdapterImpl(const UbseSsuAdapterImpl& other) = delete;
    UbseSsuAdapterImpl(UbseSsuAdapterImpl&& other) = delete;
    UbseSsuAdapterImpl& operator=(const UbseSsuAdapterImpl& other) = delete;
    UbseSsuAdapterImpl& operator=(UbseSsuAdapterImpl&& other) noexcept = delete;

private:
    using AcquireDevInfoFunc = int (*)(const char*, const DevAddrT*, const int, DevInfoT*);
    using AcquireAllDevInfoFunc = int (*)(const char*, int*, DevInfoT**);
    using FreeAllDevInfoListMemFunc = void (*)(DevInfoT*);
    using CreateNamespaceFunc = int (*)(const char*, DevNamespaceInfoT*);
    using DeleteNamespaceFunc = int (*)(const char*, DevNamespaceInfoT*);
    using AttachNamespaceFunc = int (*)(const char*, DevNamespaceInfoT*);
    using DetachNamespaceFunc = int (*)(const char*, DevNamespaceInfoT*);
    using AddNamespaceAllowHostFunc = int (*)(const char*, DevNamespaceInfoT*, const char*);
    using RemoveNamespaceAllowHostFunc = int (*)(const char*, DevNamespaceInfoT*, const char*);
    using GetNamespaceAllowHostsFunc = int (*)(const char*, DevNamespaceInfoT*, char***, uint32_t*);
    using FreeAllowHostsMemFunc = void (*)(char**, uint32_t);

    UbseSsuAdapterImpl();

    static constexpr auto SSU_PATH = "libssu.so";

    UbseResult DlOpenLib();

    uint32_t BuildDevAddrList(const std::vector<UbseSsuDevInfo>& ssuInfoList, std::vector<DevAddrT>& devList);

    void ConvertDevInfo(const DevInfoT& devInfo, UbseSsuDevInfo& info);

    // 获取本节点srcEid（mti自证）：失败时srcEid保持全零并返回具体错误码，
    // 由调用方决定降级（尽力而为，不阻断主流程）或中止
    uint32_t GetSrcEid(DevEidT& srcEid);

    // GetDevList 成功时缓存 server 响应回填的 eid → (devIp, jettyId)；
    // devIp 或 jettyId 为空的条目不缓存
    void UpdateDevAddrCache(const DevInfoT& devInfo);

    // 从缓存查找 eid 对应的 server 地址（寻址兜底：显式携带 > 缓存）
    bool GetDevAddrFromCache(const std::string& eid, char devIp[DEV_IP_SIZE], uint32_t& jettyId);

    // 缓存未命中时触发一次全量查询（acquire_all）刷新缓存后重查，用于从未做过全量查询的
    // 进程（如 HA 非主节点）冷启动自愈；刷新失败或仍查不到返回 false
    bool EnsureDevAddrFromCache(const std::string& eid, char devIp[DEV_IP_SIZE], uint32_t& jettyId);

    uint32_t BuildNamespaceInfoForCreate(const UbseSsuDevNameSpace& nameSpace, DevNamespaceInfoT& nsInfo);
    uint32_t BuildNamespaceInfoForBasic(const UbseSsuDevNameSpace& nameSpace, DevNamespaceInfoT& nsInfo);

    // 校验 nameSpace.uuid 与设备上实际 NS 的 UUID 是否一致。返回 UBSE_OK 表示一致；
    // 否则返回具体错误码。
    uint32_t VerifyNamespaceUuid(const UbseSsuDevNameSpace& nameSpace);

    uint32_t ValidatePersistentPaths(const std::vector<std::string>& devicePathList);

    uint32_t CreateLinearBlockDevice(const std::string& deviceName, const std::vector<std::string>& devicePathList,
                                     std::string& devicePath);

    uint32_t CreateStripedBlockDevice(const std::string& deviceName, const std::vector<std::string>& devicePathList,
                                      const UbseCreateBlockDeviceOptions& options, std::string& devicePath);

    uint32_t DeleteLvmBlockDevice(const std::string& deviceName, const std::string& vgName);

    uint32_t DeleteMdBlockDevice(const std::string& deviceName, const std::string& mdDevicePath);

    // Stop（保留元数据）：仅 lvchange -an，不 lvremove/vgremove/pvremove
    uint32_t StopLvmBlockDevice(const std::string& deviceName, const std::string& vgName);

    // Stop（保留元数据）：仅 mdadm --stop，不 --zero-superblock
    uint32_t StopMdBlockDevice(const std::string& deviceName, const std::string& mdDevicePath);

    // Assemble（复用元数据）：vgchange -ay
    uint32_t AssembleLvmBlockDevice(const std::string& deviceName, const std::string& vgName, std::string& devicePath);

    // Assemble（复用元数据）：mdadm --assemble /dev/md/{name} dev1 dev2 ...
    uint32_t AssembleMdBlockDevice(const std::string& deviceName, const std::string& mdDevicePath,
                                   const std::vector<std::string>& devicePathList, std::string& devicePath);

    // 查询底层 LVM 设备是否存在（/dev/mapper 或 /dev/{vg}/ 双路径）
    bool LvmDeviceExists(const std::string& deviceName, const std::string& vgName);

    // 查询底层 md 设备是否存在
    bool MdDeviceExists(const std::string& deviceName, const std::string& mdDevicePath);

    // 查询成员盘上是否残留 LVM PV 元数据（VG 名匹配 deviceName+\"_vg\"）
    int LvmMetadataResidual(const std::string& vgName);

    // 查询成员盘上是否残留 md superblock（name 匹配 deviceName）
    int MdMetadataResidual(const std::string& deviceName);

    UbseDlManager dlManager_;
    std::mutex mutex_;

    // eid → (devIp, jettyId) 地址缓存，GetDevList 时由 server 响应回填；
    // 用于显式携带寻址缺失时（如旧记录回放）的回退寻址
    std::unordered_map<std::string, std::pair<std::string, uint32_t>> devAddrCache_;
    std::mutex devAddrCacheMutex_;

    // 缓存未命中时的全量刷新串行化锁：并发未命中请求排队，锁内二次查缓存命中即返回， 避免并行发起多份全量扫描。
    std::mutex refreshMutex_;

    AcquireDevInfoFunc acquireDevInfo_{};
    AcquireAllDevInfoFunc acquireAllDevInfo_{};
    FreeAllDevInfoListMemFunc freeAllDevInfoListMem_{};
    CreateNamespaceFunc createNamespace_{};
    DeleteNamespaceFunc deleteNamespace_{};
    AttachNamespaceFunc attachNamespace_{};
    DetachNamespaceFunc detachNamespace_{};
    AddNamespaceAllowHostFunc addNamespaceAllowHost_{};
    RemoveNamespaceAllowHostFunc removeNamespaceAllowHost_{};
    GetNamespaceAllowHostsFunc getNamespaceAllowHosts_{};
    FreeAllowHostsMemFunc freeAllowHostsMem_{};
};
} // namespace ubse::adapter_plugins::ssu::def

#endif // UBSE_SSU_ADAPTER_IMPL_H
