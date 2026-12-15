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

#include "ubse_lcne_module.h"
#include <dlfcn.h>
#include <unistd.h>
#include <cstdint>
#include <shared_mutex>
#include <unordered_set>
#include <utility>
#include "securec.h"

#include "ubse_conf.h"
#include "ubse_conf_module.h"
#include "ubse_event_module.h"
#include "ubse_http_module.h"
#include "ubse_logger_module.h"
#include "ubse_mti_eid_interface.h"
#include "ubse_net_util.h"
#include "ubse_smbios.h"
#include "ubse_str_util.h"
#include "ubse_thread_pool_module.h"
#include "src/adapter_plugins/mti/lcne/ubse_lcne_busInstance.h"
#include "src/adapter_plugins/mti/lcne/ubse_lcne_fe_eid.h"
#include "src/adapter_plugins/mti/lcne/ubse_lcne_host_info.h"
#include "src/adapter_plugins/mti/lcne/ubse_lcne_node_info.h"
#include "src/adapter_plugins/mti/lcne/ubse_lcne_urma_eid.h"

namespace ubse::mti {
using namespace ubse::module;
using namespace ubse::context;
using namespace ubse::config;
using namespace ubse::task_executor;
using namespace ubse::event;
using namespace ubse::http;
using namespace ubse::lcne;
using namespace ubse::utils;
using namespace ubse::log;
using namespace adapter_plugins::mti;
using namespace ubse::common::def;
using namespace ubse::adapter_plugins::smbios;
OPTIONAL_MODULE_IMPL(UbseLcneModule, UbseHttpModule);
UBSE_DEFINE_THIS_MODULE("ubse");

using UvsSetTopoInfo = uint32_t (*)(void* topo, uint32_t topNum);

constexpr auto UBSE_ADMISSION_CONFIG_SECTION_NAME = "ubse_plugin_admission";
constexpr auto SSU_PLUGIN_NAME = "ssu_plugin";
const std::string SSU_PLUGIN_SO_PATH = "/usr/lib64/ubse_plugin/libssu_plugin.so";

UbseResult UbseLcneModule::GetLcneConf()
{
    // 读取lcne监听端口
    auto module = UbseContext::GetInstance().GetModule<UbseConfModule>();
    if (module == nullptr) {
        UBSE_LOG_ERROR << "Failed to get config module";
        return UBSE_ERROR_MODULE_LOAD_FAILED;
    }
    uint32_t intCid;
    if (auto ret = module->GetConf<uint32_t>("ubse.ubfm", "ubm.server.cid", intCid); ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to get the configuration for server.cid. Uds protocol will be used.";
        LcneServer::isTcpServer = false;
        return UBSE_OK;
    }
    // 真实lcne端口
    std::string realLcnePortStr{realUbfmDefaultPort}; // 默认为34256
    auto ret = module->GetConf<std::string>("ubse.ubfm", "ubm.server.port", realLcnePortStr);
    if (ret != UBSE_OK) {
        LcneServer::realPort = DEFAULT_UBM_SERVER_PORT;
        UBSE_LOG_WARN << "The default value for port will be used.";
    } else if (ConvertPortConfStrToInt(realLcnePortStr, LcneServer::realPort) != UBSE_OK) {
        LcneServer::realPort = DEFAULT_UBM_SERVER_PORT;
        UBSE_LOG_WARN << "The default value for port will be used.";
    };
    LcneServer::isTcpServer = true;
    return UBSE_OK;
}

UbseResult UbseLcneModule::ConvertPortConfStrToInt(const std::string& portStr, int& port)
{
    if (ConvertStrToInt(portStr, port) != UBSE_OK) {
        UBSE_LOG_ERROR << "The value of portStr " << portStr << " can not convert to int.";
        return UBSE_ERROR;
    };
    if (port < 1024 || port > 65535) { // 配置校验，要求限定范围在[1024.65535]
        UBSE_LOG_ERROR << "The value of port " << port << " is out of range.";
        return UBSE_ERROR;
    }
    UBSE_LOG_DEBUG << "Now the port used by the ubse is " << port;
    return UBSE_OK;
}

void UbseLcneModule::UpdateClusterIpListAndLocalIp()
{
    auto ubseConfModule = UbseContext::GetInstance().GetModule<UbseConfModule>();
    if (ubseConfModule == nullptr) {
        UBSE_LOG_ERROR << "Get config info failed";
        return;
    }
    std::string defaultVal;
    auto ret = ubseConfModule->GetConf<std::string>("ubse.rpc", "cluster.ipList", defaultVal);
    if (ret != UBSE_OK || defaultVal.empty()) {
        UBSE_LOG_WARN << "Unable to get cluster.ipList config, " << FormatRetCode(ret) << ", use default tcp.";
        return;
    }
    std::vector<std::string> ipRangeVec;
    std::vector<std::string> ips;
    Split(defaultVal, ",", ipRangeVec);
    for (auto& range : ipRangeVec) {
        if (range.find('-') != std::string::npos) {
            UbseNetUtil::ParseIpRangeToList(range, ips);
        } else if (UbseNetUtil::ValidIpv4Addr(range) || UbseNetUtil::ValidIpv6Addr(range)) {
            ips.emplace_back(range);
        } else {
            UBSE_LOG_WARN << "Invalid ip range=" << range;
        }
    }
    std::sort(ips.begin(), ips.end());
    std::vector<std::string> localIps{};
    ret = UbseNetUtil::GetIpInfo(localIps);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Collect ip list failed, " << FormatRetCode(ret);
        return;
    }
    std::string matchedIp;
    for (auto& ip : localIps) {
        if (auto it = std::find(ips.begin(), ips.end(), ip); it != ips.end()) {
            matchedIp = *it;
        }
    }
    if (matchedIp.empty()) {
        UBSE_LOG_ERROR << "Get local ip failed.";
        return;
    }
    std::unique_lock<std::shared_mutex> lock(rw_mutex);
    localIp.swap(matchedIp);
    clusterIpList.swap(ips);
}

bool UbseLcneModule::CheckPluginDeployed(const std::string& pluginName, const std::string& soPath)
{
    std::string pluginCode;
    if (UbseGetStr(UBSE_ADMISSION_CONFIG_SECTION_NAME, pluginName, pluginCode) != UBSE_OK) {
        return false;
    }
    if (access(soPath.c_str(), F_OK) != 0) {
        UBSE_LOG_WARN << "[MTI] " << pluginName << " configured but " << soPath << " not exist.";
        return false;
    }
    return true;
}

bool UbseLcneModule::CheckSsuScenario()
{
    // ssu 场景：clos 组网，ubse_plugin_admission.conf 配置了 ssu_plugin，且动态库存在
    return UbseSmbios::GetInstance().IsClosType() && CheckPluginDeployed(SSU_PLUGIN_NAME, SSU_PLUGIN_SO_PATH);
}

UbseResult UbseLcneModule::Initialize()
{
    // Init阶段，向lcne设备模块获取信息
    auto ret = GetLcneConf();
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "[MTI] Failed to get LCNE configuration, " << FormatRetCode(ret);
        return ret;
    }
    isSsuScenario_.store(CheckSsuScenario(), std::memory_order_release);
    const bool isSsuScenario = isSsuScenario_.load(std::memory_order_acquire);
    UBSE_LOG_INFO << "[MTI] Ssu scenario=" << (isSsuScenario ? "true" : "false");
    while (!g_globalStop.load()) {
        ComUrmaSnapshot data;
        std::unique_lock<std::mutex> refreshLock(refreshMutex_);
        // ssu 场景下无法调用 lcne 接口，仅从 urma_admin show 获取本节点 eid 数据，其他数据获取不到
        ret = isSsuScenario ? GetLocalUrmaEidByUrmaAdmin(data) : GetLcneData(data);
        if (ret != UBSE_OK) {
            refreshLock.unlock();
            UBSE_LOG_WARN << "[MTI] Failed to get device info, will retry in 3s, " << FormatRetCode(ret);
            if (WaitRetryOrStop(NO_3)) {
                break;
            }
            continue;
        }
        ret = BuildNodeComInfo(data);
        if (ret != UBSE_OK) {
            return ret;
        }
        PublishComUrmaInfo(std::move(data), isSsuScenario);
        refreshLock.unlock();
        UBSE_LOG_INFO << "[MTI] get device info succeed.";
        UpdateClusterIpListAndLocalIp();
        return UBSE_OK;
    }
    UBSE_LOG_INFO << "[MTI] Stop requested during LCNE initialization.";
    return UBSE_ERROR;
}

UbseResult UbseLcneModule::GetLcneData(ComUrmaSnapshot& data)
{
    auto ret = ubseLcneTopology.RegHttpHandler();
    if (ret != UBSE_OK) {
        return ret;
    }
    ret = ubseLcneTopology.Start();
    if (ret != UBSE_OK) {
        return ret;
    }
    return QueryComUrmaInfo(data);
}

UbseResult UbseLcneModule::QueryComUrmaInfo(ComUrmaSnapshot& data)
{
    auto ret = UbseLcneBusInstance::GetInstance().QueryBusinstance(data.bus);
    if (ret != UBSE_OK) {
        return ret;
    }
    ret = UbseLcneNodeInfo::GetGetInstance().QueryAllLcneIODieInfo(data.ioInfo);
    if (ret != UBSE_OK) {
        return ret;
    }
    ret = UbseLcneHostInfo::GetGetInstance().QueryLcneHostInfo(data.hostInfo);
    if (ret != UBSE_OK) {
        return ret;
    }
    return GetComUrmaEid(data);
}

UbseResult UbseLcneModule::RefreshComUrmaInfo()
{
    std::lock_guard<std::mutex> refreshLock(refreshMutex_);
    ComUrmaSnapshot data;
    const bool isSsuScenario = isSsuScenario_.load(std::memory_order_acquire);
    auto ret = isSsuScenario ? GetLocalUrmaEidByUrmaAdmin(data) : QueryComUrmaInfo(data);
    if (ret != UBSE_OK) {
        return ret;
    }
    ret = BuildNodeComInfo(data);
    if (ret != UBSE_OK) {
        return ret;
    }
    PublishComUrmaInfo(std::move(data), isSsuScenario);
    return UBSE_OK;
}

void UbseLcneModule::PublishComUrmaInfo(ComUrmaSnapshot&& data, bool isSsuScenario)
{
    std::unique_lock<std::shared_mutex> lock(rw_mutex);
    if (!isSsuScenario) {
        std::swap(ubseLcneBusInstanceInfo, data.bus);
        localBoardIOInfo.swap(data.ioInfo);
        std::swap(localBoardHostInfo, data.hostInfo);
    }
    allSocketComEid.swap(data.eids);
    std::swap(ubseNodeInfo_, data.localNode);
    ubseNodeInfos_.swap(data.nodes);
}

void UbseLcneModule::UnInitialize() {}

UbseResult UbseLcneModule::Start()
{
    return UBSE_OK;
}

void UbseLcneModule::Stop() {}

UbseResult UbseLcneModule::GetLocalUrmaEidByUrmaAdmin(ComUrmaSnapshot& data)
{
    // ssu 场景下 lcne 接口不可用，执行一次 urma_admin show 解析本板所有 iou 的 eid
    auto ret = UbseLcneFeEid::GetInstance().GetAllComUrmaEidByUrmaAdmin(data.eids);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "[MTI] Failed to get UrmaEid from urma_admin, " << FormatRetCode(ret);
        return ret;
    }
    UbseLcneUrmaEid::GetInstance().OutPutUrmaEidResultToLog(data.eids);
    return UBSE_OK;
}

UbseResult UbseLcneModule::GetComUrmaEid(ComUrmaSnapshot& data)
{
    if (!UbseSmbios::GetInstance().IsClosType()) {
        auto ret = UbseLcneUrmaEid::GetInstance().GetUrmaEid(data.eids);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "[MTI] Failed to get UrmaEid from static, " << FormatRetCode(ret);
        }
        return ret;
    }
    if (data.ioInfo.size() != NO_2) {
        UBSE_LOG_ERROR << "[MTI] Failed to get iou info, iou size=" << data.ioInfo.size();
        return UBSE_ERROR;
    }
    for (const auto& [dev, info] : data.ioInfo) {
        UbseMtiIouInfo iou(data.bus.localSlotId, dev.ubpuId, dev.iouId);
        UbseMtiEidGroup fe;
        auto ret = UbseLcneFeEid::GetInstance().GetComUrmaEidClos(iou, fe);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "[MTI] Failed to get UrmaEid from local board, " << FormatRetCode(ret);
            return ret;
        }
        data.eids.emplace(dev, std::move(fe));
    }
    UbseLcneUrmaEid::GetInstance().OutPutUrmaEidResultToLog(data.eids);
    return UBSE_OK;
}

UbseResult UbseLcneModule::BuildNodeComInfo(ComUrmaSnapshot& data)
{
    if (UbseSmbios::GetInstance().IsClosType()) {
        uint32_t serverIdx = 0;
        auto ret = UbseSmbios::GetInstance().GetServerIdx(serverIdx);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "[MTI] Failed to get super node basic info, " << FormatRetCode(ret);
            return ret;
        }
        data.localNode = {std::to_string(serverIdx + 1), utils::GenerateUrmaDevEid(0, serverIdx + 1, 0, 0)};
        data.nodes.push_back(data.localNode);
        return UBSE_OK;
    }

    std::unordered_set<std::string> seen;
    for (const auto& [iou, socketComEid] : data.eids) {
        if (!seen.insert(iou.slotId).second) {
            continue;
        }
        uint32_t slotId = 0;
        auto ret = ConvertStrToUint32(iou.slotId, slotId);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "[MTI] Convert slotId=" << iou.slotId << " failed, " << FormatRetCode(ret);
            return ret;
        }
        UbseMtiNodeInfo node{iou.slotId, utils::GenerateUrmaDevEid(0, slotId, 0, 0)};
        if (iou.slotId == data.bus.localNodeId) {
            data.localNode = node;
            data.nodes.insert(data.nodes.begin(), std::move(node));
        } else {
            data.nodes.push_back(std::move(node));
        }
    }
    // 静态 EID 查询可能成功但不含本节点，不能用不完整的数据覆盖当前快照。
    if (data.localNode.nodeId.empty()) {
        UBSE_LOG_ERROR << "[MTI] No communication EID for local node " << data.bus.localNodeId;
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

void UbseLcneModule::GetCpuTopoInputs(std::map<UbseMtiIouInfo, UbseMtiEidGroup>& eids,
                                      std::map<UbseMtiIouInfo, UbseLcneIODieInfo>& ioInfo)
{
    std::shared_lock<std::shared_mutex> lock(rw_mutex);
    eids = allSocketComEid;
    ioInfo = localBoardIOInfo;
}

const std::map<UbseMtiIouInfo, UbseMtiEidGroup> UbseLcneModule::GetMtiComEid()
{
    std::shared_lock<std::shared_mutex> lock(rw_mutex);
    return allSocketComEid;
}

const std::map<UbseMtiIouInfo, UbseLcneIODieInfo> UbseLcneModule::GetLocalBoardIOInfo()
{
    std::shared_lock<std::shared_mutex> lock(rw_mutex);
    return localBoardIOInfo;
}

UbseResult UbseLcneModule::UbseGetLocalNodeInfo(UbseMtiNodeInfo& ubseNodeInfo)
{
    std::shared_lock<std::shared_mutex> lock(rw_mutex);
    ubseNodeInfo = ubseNodeInfo_;
    return UBSE_OK;
}

UbseResult UbseLcneModule::UbseGetAllNodeInfos(std::vector<UbseMtiNodeInfo>& ubseNodeInfos)
{
    std::shared_lock<std::shared_mutex> lock(rw_mutex);
    ubseNodeInfos = ubseNodeInfos_;
    return UBSE_OK;
}

UbseResult UbseLcneModule::UbseGetDevTopology(UbseDevTopology& devTopology)
{
    return ubseLcneTopology.UbseGetDevTopology(devTopology);
}

UbseLcneOSInfo UbseLcneModule::GetUbseLcneOSInfo()
{
    std::shared_lock<std::shared_mutex> lock(rw_mutex);
    return localBoardHostInfo;
}

std::vector<std::string> UbseLcneModule::GetClusterIpList()
{
    std::shared_lock<std::shared_mutex> lock(rw_mutex);
    return clusterIpList;
}

std::string UbseLcneModule::GetClusterLocalIp()
{
    std::shared_lock<std::shared_mutex> lock(rw_mutex);
    return localIp;
}

std::string UbseLcneModule::GetCurSlotId()
{
    std::shared_lock<std::shared_mutex> lock(rw_mutex);
    return ubseLcneBusInstanceInfo.localSlotId;
}
} // namespace ubse::mti
