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

#include "sys_sentry_module.h"
#include <chrono>
#include <set>
#include <thread>
#include <unordered_map>
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_node_controller.h"
#include "ubse_os_util.h"
#include "ubse_str_util.h"
#include "ubse_thread_pool_module.h"
#include "ubse_timer.h"
#include "adapter_plugins/mti/ubse_mti_interface.h"
#include "adapter_plugins/mti/ubse_smbios.h"
#include "sentry_observer.h"
#include "src/adapter_plugins/mti/ubse_lcne_module.h"

namespace syssentry {
using namespace ubse::log;
using namespace ubse::adapter_plugins::mti;
using namespace ubse::adapter_plugins::smbios;
using namespace ubse::context;
using namespace ubse::common::def;
using namespace ubse::module;
using namespace ubse::task_executor;
CONDITION_DYNAMIC_CREATE(GetSceneType() == SceneType::COMMON, SysSentryModule);
UBSE_DEFINE_THIS_MODULE("ubse");

UbseResult SysSentryModule::Initialize()
{
    if (UbseSmbios::GetInstance().IsClosType()) {
        UBSE_LOG_INFO << "Clos type dected, sys sentry module will not be initialized";
        return UBSE_OK;
    }
    auto taskExecutor = UbseContext::GetInstance().GetModule<UbseTaskExecutorModule>();
    if (taskExecutor == nullptr) {
        return UBSE_ERROR_MODULE_LOAD_FAILED;
    }
    return taskExecutor->Create(UBSE_RAS_TASK_NAME, NO_1, NO_128);
}

void SysSentryModule::UnInitialize()
{
    if (UbseSmbios::GetInstance().IsClosType()) {
        UBSE_LOG_INFO << "Clos type dected, sys sentry module will not be uninitialized";
        return;
    }
    auto taskExecutor = UbseContext::GetInstance().GetModule<UbseTaskExecutorModule>();
    if (taskExecutor == nullptr) {
        UBSE_LOG_WARN << "TaskExecutorModule is null";
        return;
    }
    taskExecutor->Remove(UBSE_RAS_TASK_NAME);
}

UbseResult SysSentryModule::Start()
{
    if (UbseSmbios::GetInstance().IsClosType()) {
        UBSE_LOG_INFO << "Clos type dected, sys sentry module will not be started";
        return UBSE_OK;
    }
    // 注册定时器，每隔一段时间调用sentryctl命令查询sentry_msg_monitor 运行状态
    UbseRasObserver::GetInstance().RegQueryMsgMonitorTimer();
    // 配置下发首试异步执行：多节点并行启动时等待集群同步最长20s（见GetAllNodeCnas等待循环），
    // 同步执行会阻塞模块启动序列，拖垮多节点组网/选主超时；executor不可用时降级为同步
    auto taskModule = UbseContext::GetInstance().GetModule<UbseTaskExecutorModule>();
    UbseTaskExecutorPtr executor = taskModule != nullptr ? taskModule->Get(UBSE_RAS_TASK_NAME) : nullptr;
    auto configTask = []() {
        UbseRasObserver::GetInstance().UbseConfigSysSentryWithRetry();
    };
    if (executor != nullptr && executor->Execute(configTask)) {
        UBSE_LOG_INFO << "Config sysSentry task submitted asynchronously";
    } else {
        UBSE_LOG_WARN << "Executor unavailable, config sysSentry synchronously";
        // 不校验返回值，sysSentry未就绪时不影响ubse其它功能
        configTask();
    }
    auto ret = UbseRasObserver::GetInstance().Start();
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Start observer failed, " << FormatRetCode(ret);
        return ret;
    }
    return UBSE_OK;
}

void SysSentryModule::Stop()
{
    if (UbseSmbios::GetInstance().IsClosType()) {
        UBSE_LOG_INFO << "Clos type dected, sys sentry module will not be stopped";
        return;
    }
    UbseRasObserver::GetInstance().Stop();
}

void LinkStrings(std::string& result, const std::string linkSymbol, const std::vector<std::string> strings)
{
    for (const auto& item : strings) {
        if (!result.empty()) {
            result += linkSymbol;
        }
        result += item;
    }
}

std::vector<std::string> SplitString(const std::string& str, char delimiter)
{
    std::vector<std::string> result;
    std::istringstream iss(str);
    std::string token;

    while (std::getline(iss, token, delimiter)) {
        result.push_back(token);
    }

    return result;
}

UbseResult ProcessEids(const std::map<UbseMtiIouInfo, UbseMtiEidGroup>& allSocketComEid, const std::string& nodeId,
                       std::unordered_map<std::string, std::vector<std::string>>& eids,
                       std::vector<std::string>& eidGroup)
{
    for (const auto& info : allSocketComEid) {
        eids[info.first.slotId].emplace_back(info.second.primaryEid);
    }
    for (auto& e : eids[nodeId]) {
        eidGroup.emplace_back(e);
    }
    for (const auto& eidPair : eids) {
        for (size_t i = 0; i < eidPair.second.size(); i++) {
            if (eidPair.second[i].empty()) {
                continue;
            }
            if (std::find(eids[nodeId].begin(), eids[nodeId].end(), eidPair.second[i]) != eids[nodeId].end()) {
                continue;
            }
            if (i >= eidGroup.size()) {
                // 当前节点具有的eid数量与其它节点不同，记录警告日志并添加默认值
                UBSE_LOG_WARN << "Node eid count mismatch, adding default eid";
                eidGroup.emplace_back("");
            }
            if (!eidGroup[i].empty()) {
                eidGroup[i] += ",";
            }
            eidGroup[i] += eidPair.second[i];
        }
    }
    return UBSE_OK;
}

UbseResult GetEids(std::string& clientEid, std::string& serverEids)
{
    // CLOS组网下EID信息应从节点发现获得
    std::map<UbseMtiIouInfo, UbseMtiEidGroup> comUrmaInfoMap{};
    auto result = UbseMtiInterface::GetInstance().GetMtiComEid(comUrmaInfoMap);
    if (result != UBSE_OK) {
        UBSE_LOG_WARN << "Get all socket eid failed, " << ubse::log::FormatRetCode(result);
        return result;
    }
    UbseMtiNodeInfo localNodeInfo;
    result = UbseMtiInterface::GetInstance().GetLocalNodeInfo(localNodeInfo);
    if (result != UBSE_OK || localNodeInfo.nodeId.empty()) {
        UBSE_LOG_WARN << "Get local node info failed, " << ubse::log::FormatRetCode(result);
        return result;
    }

    std::unordered_map<std::string, std::vector<std::string>> eids{};
    std::vector<std::string> eidGroup;
    if (auto ret = ProcessEids(comUrmaInfoMap, localNodeInfo.nodeId, eids, eidGroup); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to process eids, local nodeId=" << localNodeInfo.nodeId;
        return ret;
    }
    LinkStrings(serverEids, ";", eidGroup);

    if (eids.find(localNodeInfo.nodeId) == eids.end()) {
        UBSE_LOG_ERROR << "Cannot find local node eid which nodeId=" << localNodeInfo.nodeId;
        return UBSE_ERROR_CONF_INVALID;
    }

    LinkStrings(clientEid, ";", eids[localNodeInfo.nodeId]);
    return UBSE_OK;
}

UbseResult GetCurNodeCna(std::vector<std::string>& busNodeCnas)
{
    UbseMtiCpuTopoInfoMap topo;
    auto ret = UbseMtiInterface::GetInstance().GetClusterCpuTopo(topo);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get cluster cpu topo";
        return ret;
    }
    UbseMtiNodeInfo localNodeInfo;
    ret = UbseMtiInterface::GetInstance().GetLocalNodeInfo(localNodeInfo);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get local node info";
        return ret;
    }
    for (auto& devCputopo : topo) {
        auto devName = devCputopo.first;
        std::string devNodeId{};
        std::string devSocketId{};
        if (devName.GetNodeIdAndChipId(devNodeId, devSocketId) != UBSE_OK) {
            UBSE_LOG_WARN << "Failed to split dev name=" << devName.devName;
            continue;
        }

        auto& cpuTopo = devCputopo.second;
        if (std::to_string(cpuTopo.nodeId) == localNodeInfo.nodeId) {
            UBSE_LOG_INFO << "Get local node cna=" << cpuTopo.busNodeCna << ", nodeId=" << cpuTopo.nodeId;
            busNodeCnas.push_back(std::to_string(cpuTopo.busNodeCna));
        }
    }
    if (busNodeCnas.empty()) {
        UBSE_LOG_ERROR << "Failed to get current node cna";
        return UBSE_ERROR_AGAIN;
    }
    return UBSE_OK;
}

// 集群同步等待参数：数据由agent按2s周期上报至主节点
// 检查间隔与其对齐，避免无效轮询；总等待约20s，覆盖慢节点采集重试+上报对齐的正常路径
constexpr int CNA_SYNC_CHECK_INTERVAL_SECONDS = 2;
constexpr int CNA_SYNC_MAX_RETRY_TIMES = 10;

UbseResult GetAllNodeCnas(std::vector<std::string>& allNodeCnas)
{
    std::vector<std::string> clusterIps;
    size_t expectNodeCount = 0;
    if (UbseMtiInterface::GetInstance().GetClusterIpList(clusterIps) == UBSE_OK) {
        expectNodeCount = clusterIps.size();
    }
    std::unordered_map<std::string, ubse::nodeController::UbseNodeInfo> nodes;
    std::set<std::string> cnaSet;
    for (int retryCnt = 0; retryCnt <= CNA_SYNC_MAX_RETRY_TIMES; retryCnt++) {
        nodes = ubse::nodeController::UbseNodeController::GetInstance().GetAllNodes();
        cnaSet.clear();
        for (const auto& nodeInfoPair : nodes) {
            for (const auto& cpuInfoPair : nodeInfoPair.second.cpuInfos) {
                cnaSet.insert(std::to_string(cpuInfoPair.second.busNodeCna));
            }
        }
        // ip为空时走urma通信,故障感知依赖eid故障事件订阅
        if (expectNodeCount == 0 || nodes.size() >= expectNodeCount) {
            break;
        }
        UBSE_LOG_WARN << "node info not fully synced, nodeCount=" << nodes.size()
                      << ", expectNodeCount=" << expectNodeCount << ", retryCnt=" << retryCnt << "/"
                      << CNA_SYNC_MAX_RETRY_TIMES;
        if (retryCnt < CNA_SYNC_MAX_RETRY_TIMES) {
            std::this_thread::sleep_for(std::chrono::seconds(CNA_SYNC_CHECK_INTERVAL_SECONDS));
        }
    }
    if (cnaSet.empty()) {
        UBSE_LOG_ERROR << "Failed to get any node cna";
        return UBSE_ERROR_AGAIN;
    }
    if (nodes.size() < expectNodeCount) {
        UBSE_LOG_WARN << "node info incomplete after retry, configure sentry with partial cnas, nodeCount="
                      << nodes.size() << ", expectNodeCount=" << expectNodeCount;
    }
    allNodeCnas.assign(cnaSet.begin(), cnaSet.end());
    std::string cnaList;
    LinkStrings(cnaList, ";", allNodeCnas);
    UBSE_LOG_INFO << "Get all node cnas success, nodeCount=" << nodes.size() << ", cnas=" << cnaList;
    return UBSE_OK;
}

UbseResult SetSysSentryFaultReporter()
{
    std::string clientEid;
    std::string serverEids;
    auto ret = GetEids(clientEid, serverEids);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get eids";
        return UBSE_ERROR;
    }

    if (std::find(clientEid.begin(), clientEid.end(), '\"') != clientEid.end() ||
        std::find(serverEids.begin(), serverEids.end(), '\"') != serverEids.end()) {
        UBSE_LOG_ERROR << "Input eid contains \", clientEid: " << clientEid << " serverEids" << serverEids;
        return UBSE_ERROR_INVAL;
    }

    std::vector<std::string> busNodeCnas;
    if (ret = GetCurNodeCna(busNodeCnas); ret != UBSE_OK || busNodeCnas.empty()) {
        UBSE_LOG_ERROR << "Failed to get current node cna"; // CNA是寻址身份，获取失败时不允许兜底假值
        return UBSE_RAS_ERROR_SET_SENTRY_REPORTER;
    }
    std::string cna = busNodeCnas[0];
    std::vector<std::string> allNodeCnas;
    if (ret = GetAllNodeCnas(allNodeCnas); ret != UBSE_OK || allNodeCnas.empty()) {
        UBSE_LOG_ERROR << "Failed to get all node cnas";
        return UBSE_RAS_ERROR_SET_SENTRY_REPORTER;
    }
    std::string serverCnas;
    LinkStrings(serverCnas, ";", allNodeCnas);

    std::string commandResult;
    std::string commandMonitorSetUid =
        "sentryctl set sentry_remote_reporter --eid=" + ubse::utils::ShellEscape(clientEid) + "  2>&1";
    std::string commandMonitorSetCna =
        "sentryctl set sentry_remote_reporter --cna=" + ubse::utils::ShellEscape(cna) + " 2>&1";
    std::string commandMonitorSetCommSwitch = "sentryctl set sentry_remote_reporter --uvb_comm=on --urma_comm=on 2>&1";
    std::string commandSetServerEid = "sentryctl set sentry_urma_comm --server_eid=" +
                                      ubse::utils::ShellEscape(serverEids) + " --client_jetty_id=1000 " + "  2>&1";
    std::string commandSetServerCna =
        "sentryctl set sentry_uvb_comm --server_cna " + ubse::utils::ShellEscape(serverCnas) + " 2>&1";
    using CommandDescList = std::vector<std::pair<std::string, std::string>>;
    CommandDescList tasks = {
        {commandMonitorSetUid, "commandMonitorSetUid"},
        {commandMonitorSetCna, "commandMonitorSetCna"},
        {commandMonitorSetCommSwitch, "commandMonitorSetCommSwitch"},
        {commandSetServerEid, "commandSetServerEid"},
        {commandSetServerCna, "commandSetServerCna"},
    };
    for (const auto& [command, desc] : tasks) {
        commandResult = "";
        auto result = ubse::utils::UbseOsUtil::Exec(command, commandResult);
        if (result != UBSE_OK) {
            UBSE_LOG_DEBUG << "Failed to execute: " << desc; // 防止日志中记录命令行信息
            return UBSE_RAS_ERROR_SET_SENTRY_REPORTER;
        }
    }
    return UBSE_OK;
}
} // namespace syssentry