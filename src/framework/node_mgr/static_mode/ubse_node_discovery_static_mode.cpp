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

#include "ubse_node_discovery_static_mode.h"

#include "ubse_conf_module.h"
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_lcne_module.h"
#include "ubse_logger_module.h"
#include "ubse_node_mgr_def.h"
#include "ubse_node_static_info_mgr.h"
#include "ubse_str_util.h"
#include "adapter_plugins/mti/ubse_mti_eid_interface.h"
#include "adapter_plugins/mti/ubse_mti_interface.h"
#include "adapter_plugins/mti/ubse_smbios.h"

UBSE_DEFINE_THIS_MODULE("ubse");
namespace ubse::nodeMgr {
using namespace ubse::adapter_plugins::smbios;
using namespace ubse::adapter_plugins::mti;
using namespace ubse::log;
using namespace ubse::context;
using namespace ubse::config;
using namespace ubse::common;
using namespace ubse::mti;
using namespace ubse::utils;

UbseResult UbseNodeDiscoveryStaticMode::Init()
{
    UbseResult ret = UBSE_OK;
    isClos_ = UbseNodeStaticInfoMgr::GetInstance().IsClos();
    podCapability_ = UbseNodeStaticInfoMgr::GetInstance().GetPodCapability();
    ret = GenerateClusterStaticInfo();
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "init cluster static info failed, " << FormatRetCode(ret);
    }
    return ret;
}

UbseResult UbseNodeDiscoveryStaticMode::GenerateClosStaticInfo(const UbseNodeStaticInfo& currentSuperNode,
                                                               uint32_t serverIdx, UbseNodeStaticInfo& info,
                                                               bool generatePortEid)
{
    uint32_t nodeId = serverIdx + 1;
    info.nodeId = std::to_string(nodeId);
    info.superPodId = currentSuperNode.superPodId;
    info.groupId = serverIdx / podCapability_ + 1;
    UbseResult ret = UBSE_OK;

    info.bonding0Eid = GenerateUrmaDevEid(0, nodeId, 0, 0);
    for (const auto& chip : currentSuperNode.feEidList) {
        UbseMtiEidGroup eidGroup{};
        eidGroup.entityId = chip.second.entityId;
        ret = OverwriteEid(serverIdx, chip.second.primaryEid, eidGroup.primaryEid);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "nodeId=" << nodeId << ", chipId=" << chip.first << " generate primary eid failed, "
                           << FormatRetCode(ret);
            return ret;
        }
        if (generatePortEid) {
            for (const auto& portEid : chip.second.portEids) {
                std::string eid;
                ret = OverwriteEid(serverIdx, portEid.second, eid);
                if (ret != UBSE_OK) {
                    UBSE_LOG_ERROR << "nodeId=" << nodeId << ", chipId=" << chip.first << ", portId=" << portEid.first
                                   << " generate port eid failed, " << FormatRetCode(ret);
                    return ret;
                }
                eidGroup.portEids[portEid.first] = eid;
            }
        }
        info.feEidList[chip.first] = eidGroup;
    }
    return UBSE_OK;
}

UbseResult UbseNodeDiscoveryStaticMode::GenerateClosClusterStaticInfo(bool generatePortEid)
{
    auto& nodeDiscovery = UbseNodeStaticInfoMgr::GetInstance();
    auto currentSuperNode = nodeDiscovery.GetCurrentNode();
    if (currentSuperNode.feEidList.empty()) {
        UBSE_LOG_ERROR << "current node fe eid is empty, cannot derive cluster static info.";
        return UBSE_ERROR;
    }

    UbseResult ret = UBSE_OK;
    std::vector<UbseNodeStaticInfo> ubseNodeInfos{};
    // 仿真环境（QEMU虚拟机）CLOS组网节点容量为8，真机为UBSE_CLOS_MAX_NODE_NUM
    const uint32_t closMaxNodeNum = UbseSmbios::GetInstance().IsQemuVm() ? UBSE_CLOS_SIM_MAX_NODE_NUM :
                                                                           UBSE_CLOS_MAX_NODE_NUM;
    for (size_t i = 0; i < closMaxNodeNum; ++i) {
        if (std::to_string(i + 1) == currentSuperNode.nodeId) {
            continue;
        }
        UbseNodeStaticInfo info{};
        ret = GenerateClosStaticInfo(currentSuperNode, i, info, generatePortEid);
        if (ret != UBSE_OK) {
            UBSE_LOG_WARN << "nodeId=" << (i + 1) << " generate topo failed, " << FormatRetCode(ret);
            return ret;
        }
        ubseNodeInfos.push_back(info);
    }
    nodeDiscovery.SetNodes(ubseNodeInfos);
    return UBSE_OK;
}

UbseResult UbseNodeDiscoveryStaticMode::GenerateClusterStaticInfo()
{
    if (!UbseNodeStaticInfoMgr::GetInstance().IsApplyUrmaDev()) {
        UBSE_LOG_WARN << "no module apply urma dev, will skip.";
        return UBSE_OK;
    }
    auto& nodeDiscovery = UbseNodeStaticInfoMgr::GetInstance();
    auto currentSuperNode = nodeDiscovery.GetCurrentNode();
    std::vector<UbseMtiNodeInfo> ubseNodeInfos;
    auto ret = UbseMtiInterface::GetInstance().GetClusterNodeInfoList(ubseNodeInfos);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Get all cluster node info failed, " << FormatRetCode(ret);
        return ret;
    }
    std::map<UbseMtiIouInfo, UbseMtiEidGroup> comUrmaInfoMap{};
    ret = UbseMtiInterface::GetInstance().GetMtiComEid(comUrmaInfoMap);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Get all socket eid failed, " << FormatRetCode(ret);
        return ret;
    }
    for (const auto& socketComEid : comUrmaInfoMap) {
        std::string nodeId = socketComEid.first.slotId;
        std::string ubpuId = socketComEid.first.ubpuId;
        const auto it = std::find_if(ubseNodeInfos.begin(), ubseNodeInfos.end(),
                                     [&nodeId](const UbseMtiNodeInfo& info) { return info.nodeId == nodeId; });
        if (it == ubseNodeInfos.end()) {
            UBSE_LOG_WARN << "nodeId=" << nodeId << ", ubpuId=" << ubpuId << ", not found in nodes info, will skip";
            continue;
        }
        UbseNodeStaticInfo info = nodeDiscovery.GetUbseNodeById(nodeId);
        if (info.nodeId.empty()) {
            info.nodeId = nodeId;
            info.superPodId = currentSuperNode.superPodId;
            info.groupId = currentSuperNode.groupId;
        }
        info.bonding0Eid = it->eid;
        info.feEidList[ubpuId] = socketComEid.second;
        nodeDiscovery.SetNodes({info});
        if (nodeId == currentSuperNode.nodeId) {
            nodeDiscovery.SetCurrentNode(info);
        }
    }
    // ssu 场景 lcne 接口不可用，mti 仅持有本节点 eid（仅 primary），推算集群其余节点；ssu 场景亦为 CLOS 组网，须先于 CLOS 通算分支判断
    auto lcneModule = UbseContext::GetInstance().GetModule<UbseLcneModule>();
    if (lcneModule != nullptr && lcneModule->IsSsuScenario()) {
        return GenerateClosClusterStaticInfo(false);
    }
    if (isClos_) {
        return GenerateClosClusterStaticInfo(true);
    }
    return UBSE_OK;
}

void UbseNodeDiscoveryStaticMode::UnInit() {}
} // namespace ubse::nodeMgr