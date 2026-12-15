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

#ifndef UBSE_TOPOLOGY_MODULE_H
#define UBSE_TOPOLOGY_MODULE_H

#include <sys/epoll.h>
#include <atomic>
#include <mutex>
#include <shared_mutex>
#include <vector>

#include "ubse_error.h"
#include "ubse_lcne_topology.h"
#include "ubse_logger.h"
#include "ubse_module.h"
#include "adapter_plugins/mti/ubse_mti_def.h"
#include "adapter_plugins/mti/ubse_topology_interface.h"
#include "src/framework/context/ubse_context.h"

namespace ubse::mti {
using ubse::module::UbseModule;
using namespace ubse::adapter_plugins::mti;

class UbseLcneModule : public UbseModule {
public:
    static constexpr const char* kModuleName = "UbseLcneModule";
    std::string Name() const override
    {
        return kModuleName;
    }

    UbseResult Initialize() override;

    void UnInitialize() override;

    UbseResult Start() override;

    void Stop() override;

    /* *
     * @brief 获取LCNE提供的本节点信息
     * @param[out] ubseNodeInfo: 当前节点信息
     * @return 成功返回0, 失败返回非0
     */
    UbseResult UbseGetLocalNodeInfo(UbseMtiNodeInfo& ubseNodeInfo);

    /* *
     * @brief 获取LCNE感知的集群节点信息
     * @param[out] ubseNodeInfos: 整个集群节点信息
     * @return 成功返回0, 失败返回非0
     */
    UbseResult UbseGetAllNodeInfos(std::vector<UbseMtiNodeInfo>& ubseNodeInfos);

    UbseResult UbseGetDevTopology(adapter_plugins::mti::UbseDevTopology& devTopology);

    UbseLcneOSInfo GetUbseLcneOSInfo();

    std::string GetCurSlotId();

    UbseResult RefreshComUrmaInfo();

    void GetCpuTopoInputs(std::map<UbseMtiIouInfo, UbseMtiEidGroup>& eids,
                          std::map<UbseMtiIouInfo, UbseLcneIODieInfo>& ioInfo);

    const std::map<adapter_plugins::mti::UbseMtiIouInfo, adapter_plugins::mti::UbseMtiEidGroup> GetMtiComEid();
    const std::map<adapter_plugins::mti::UbseMtiIouInfo, UbseLcneIODieInfo> GetLocalBoardIOInfo();

    std::vector<std::string> GetClusterIpList();

    std::string GetClusterLocalIp();

    // 是否为 ssu 场景，Initialize 时确定
    bool IsSsuScenario() const
    {
        return isSsuScenario_.load(std::memory_order_acquire);
    }

private:
    // 内部功能函数
    UbseResult GetLcneConf();
    UbseResult ConvertPortConfStrToInt(const std::string& portStr, int& port);

    struct ComUrmaSnapshot {
        UbseLcneBusInstanceInfo bus{};
        std::map<UbseMtiIouInfo, UbseLcneIODieInfo> ioInfo;
        UbseLcneOSInfo hostInfo{};
        std::map<UbseMtiIouInfo, UbseMtiEidGroup> eids;
        UbseMtiNodeInfo localNode{};
        std::vector<UbseMtiNodeInfo> nodes;
    };

    UbseResult GetLcneData(ComUrmaSnapshot& data);
    static UbseResult QueryComUrmaInfo(ComUrmaSnapshot& data);
    static UbseResult GetComUrmaEid(ComUrmaSnapshot& data);
    static UbseResult BuildNodeComInfo(ComUrmaSnapshot& data);
    void PublishComUrmaInfo(ComUrmaSnapshot&& data, bool isSsuScenario);

    // ssu 场景下 lcne 接口不可用，仅从 urma_admin show 解析获取本节点 eid 数据
    static UbseResult GetLocalUrmaEidByUrmaAdmin(ComUrmaSnapshot& data);

    // 判断是否为 ssu 场景：clos 组网，ubse_plugin_admission.conf 配置了 ssu_plugin 且对应动态库存在
    bool CheckSsuScenario();

    // 判断插件是否已部署：admission 配置存在且动态库存在
    bool CheckPluginDeployed(const std::string& pluginName, const std::string& soPath);

    void UpdateClusterIpListAndLocalIp();

    // lcne获取的本节点拓扑信息（物理意义）
    UbseLcneTopology ubseLcneTopology;
    // 查询全量规划的urma通信EID（物理意义）
    std::map<adapter_plugins::mti::UbseMtiIouInfo, adapter_plugins::mti::UbseMtiEidGroup> allSocketComEid;
    // 查询节点信息（物理意义）
    std::map<adapter_plugins::mti::UbseMtiIouInfo, UbseLcneIODieInfo> localBoardIOInfo;

    // 查询Host信息（逻辑意义）
    UbseLcneOSInfo localBoardHostInfo{};
    // 查询节点物理上bus instance信息（物理主机与逻辑）
    UbseLcneBusInstanceInfo ubseLcneBusInstanceInfo;

    UbseMtiNodeInfo ubseNodeInfo_;               // 从lcne获取的本节点信息
    std::vector<UbseMtiNodeInfo> ubseNodeInfos_; // fullmesh从lcne获取的集群节点信息,clos组网仅本节点信息
    std::string localIp;
    std::vector<std::string> clusterIpList;
    std::mutex refreshMutex_;
    std::shared_mutex rw_mutex;
    std::atomic<bool> isSsuScenario_{false}; // ssu 场景标识，Initialize 时确定， ssu 场景下 eid 数据从 urma_admin 获取
};
} // namespace ubse::mti

#endif // UBSE_TOPOLOGY_MODULE_H
