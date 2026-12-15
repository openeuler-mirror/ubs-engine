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

#ifndef UBS_ENGINE_UBSE_NODE_CONTROLLER_AGENT_H
#define UBS_ENGINE_UBSE_NODE_CONTROLLER_AGENT_H

#include <atomic>
#include "ubse_com_module.h"
#include "ubse_common_def.h"
#include "ubse_election_def.h"
#include "ubse_node_controller.h"
#include "ubse_thread_pool.h"

namespace ubse::nodeController {
using ubse::common::def::UbseResult;
using ubse::task_executor::UbseTaskExecutorPtr;

// 备侧主备数据同步角色：柜内备只同步本机柜数据，全局备同步所有机柜数据
enum class UbseSyncStandbyRole
{
    NONE,
    CABINET_STANDBY,
    GLOBAL_STANDBY,
};

class UbseNodeControllerAgent {
public:
    static UbseNodeControllerAgent& GetInstance()
    {
        static UbseNodeControllerAgent instance;
        return instance;
    }

    UbseResult Initialize();

    void UnInitialize();

    UbseResult Start();

    void Stop();

    // ====== 主备数据同步（备侧）======
    // 判定当前节点的备同步角色（非备返回NONE）
    UbseSyncStandbyRole GetSyncStandbyRole() const;

    // 升主/降从时清理镜像与同步序号
    void ClearMirror();

    // 移除镜像中单个节点条目（升主按范围消费时使用），镜像为空时整体清理并复位 lastSyncSeq_
    void RemoveMirrorNode(const std::string& nodeId);

    // 导出镜像快照（供升主消费继承）
    void GetMirrorSnapshot(std::unordered_map<std::string, UbseNodeInfo>& mirror,
                           std::unordered_map<std::string, uint64_t>& faultProtect);

    // 主→备 单点节点信息增量同步处理
    UbseResult HandleNodeInfoSync(const UbseByteBuffer& req, UbseByteBuffer& resp);

    // 主→备 全量节点信息快照同步处理
    UbseResult HandleNodeInfoSyncFull(const UbseByteBuffer& req, UbseByteBuffer& resp);

    // 解析并应用全量快照（收包与主动拉取响应共用）
    // @param isPullReply true=升备主动拉取回包（跳过乱序过滤无条件应用）；false=主周期/单点推送收包
    UbseResult ProcessNodeInfoSyncFull(const uint8_t* data, uint32_t len, bool isPullReply);

    // 升备时向主节点主动拉取全量快照
    void PullNodeInfoFromMaster();

private:
    /**
    * 周期采集上报节点内存&拓扑回调
    */
    UbseResult UbseNodeInfoReportTimerHandler();

    UbseResult UbseCabinetInfoReportTimerHandler();

    UbseResult UbseGlobalInfoReportTimerHandler();

    /**
     * 监听LCNE拓扑变更，采集上报节点内存&拓扑
     * @param eventId
     * @param eventMessage
     * @return
     */
    static UbseResult UbseNodeInfoLcneNotifyHandler(std::string& eventId, std::string& eventMessage);

    void StartExec();

    // 当前节点是否为备节点（全局备或柜内备，非备角色忽略同步消息）
    bool IsStandbyNode() const;

    // 备节点对应的主节点（全局备取全局主，柜内备取本机柜主）
    bool GetMasterNodeForStandby(ubse::election::Node& masterNode) const;

    // 是否将该节点写入镜像（柜内备仅保留本机柜节点，全局备保留全部）
    bool ShouldKeepNodeInMirror(const UbseNodeInfo& info) const;

    UbseResult ReportSingleNodeToPrev(const UbseNodeInfo& info);

    UbseResult ReportCabinetFullInfo();

    UbseResult ForwardSingleNodeToPrev(const UbseNodeInfo& info);

    UbseResult ForwardCabinetFullToPrev();

    std::atomic<bool> stopRequested_{false};
    UbseTaskExecutorPtr taskExecutor_{};

    // 备节点镜像：主节点除"主/备自身"外的存量节点快照
    std::unordered_map<std::string, UbseNodeInfo> nodeInfoMirror_;
    // FAULT节点保护窗口登记时刻(system_clock epoch ms)
    std::unordered_map<std::string, uint64_t> faultProtectMirror_;
    // 已应用的最大同步序号（乱序过滤）
    uint64_t lastSyncSeq_{0};
    std::shared_mutex mirrorMutex_;
};

/**
 * Agent向Master查询全量节点列表
 * @param nodeId 目标Master节点ID
 * @param infos 输出参数，全量节点信息列表
 * @return UbseResult 操作结果
 */
UbseResult GetAllNodeInfoFromRemote(const std::string& nodeId, std::vector<UbseNodeInfo>& infos);

/**
 * Agent向Master查询全量链路信息
 * @param nodeId 目标Master节点ID
 * @param devDirConnectInfoRemote 输出参数，全量链路信息映射表
 * @return UbseResult 操作结果
 */
UbseResult UbseGetDirConnectInfoFromRemote(const std::string& nodeId,
                                           std::map<std::string, PhysicalLink>& devDirConnectInfoRemote);

/**
* 注册Agent端消息处理器
*/
UbseResult RegAgentMsgHandler();

/**
 * Agent处理Master的采集请求
 * @param req 请求数据，包含序列化的采集参数
 * @param resp 响应数据，返回当前节点的序列化信息
 * @return UbseResult 处理结果
 */
UbseResult CollectNodeInfoHandler(const UbseByteBuffer& req, UbseByteBuffer& resp);

// 主→备 单点增量收包（0x0011）
UbseResult NodeInfoSyncHandler(const UbseByteBuffer& req, UbseByteBuffer& resp);

// 主→备 全量快照收包（0x0012）
UbseResult NodeInfoSyncFullHandler(const UbseByteBuffer& req, UbseByteBuffer& resp);

/**
 * Agent向Master周期上报节点信息
 * @param nodeId 目标Master节点ID
 * @param info 要上报的节点信息
 * @return UbseResult 发送结果
 */
UbseResult UbseNodeReportNodeInfo(const std::string& nodeId, const UbseNodeInfo& info);

/**
 * Agent向Master上报LCNE拓扑变化
 * @param nodeId 目标Master节点ID
 * @param info 包含拓扑变化的节点信息
 * @return UbseResult 发送结果
 */
UbseResult LcneChangeReportNodeInfo(const std::string& nodeId, const UbseNodeInfo& info);

/**
* 向上级节点上报单节点变化信息
*/
UbseResult UbseCabinetReportSingleNode(const std::string& nodeId, const UbseNodeInfo& info);

/**
 * 向上级节点上报cascade下线信息
 */
UbseResult UbseReportCasCadeNodeDown(const std::string& nodeId, const UbseNodeInfo& info);

/**
* 向上级节点上报当前节点掌握的全量节点信息
*/
UbseResult UbseCabinetReportFullInfo(const std::string& nodeId, const std::vector<UbseNodeInfo>& infos);

/**
* PD主向全局主上报单节点变化信息
*/
UbseResult UbseGlobalReportSingleNode(const std::string& nodeId, const UbseNodeInfo& info);

/**
* PD主向全局主上报当前掌握的全量节点信息
*/
UbseResult UbseGlobalReportFullInfo(const std::string& nodeId, const std::vector<UbseNodeInfo>& infos);

/**
 * Master从Agent采集节点信息
 * @param nodeId 目标Agent节点ID
 * @param info 输出参数，采集到的节点信息
 * @return UbseResult 采集结果
 */
UbseResult CollectRemoteNodeInfo(const std::string& nodeId, UbseNodeInfo& info);

/**
* Agent下发本节点urma topo
* @param isBeforeElection 是否在选举完成前下发，默认为false
* @return UbseResult 下发结果
*/
UbseResult SetUrmaUvs();

/**
 * Agent发布 urma变化事件给 urmactl
 * @param nodeId 目标Agent节点ID
 * @param action 变化的动作
 * @return UbseResult 发布结果
 */
UbseResult PubNodeUrmaChange(std::string& nodeId, std::string action);

/**
 * Agent处理主节点发送的节点变更通知
 * @param req 请求数据，包含序列化的拓扑变更信息
 * @param resp 响应数据，返回处理结果
 * @return UbseResult 处理结果
 */
UbseResult nodeChangeHandler(const UbseByteBuffer& req, UbseByteBuffer& resp);

} // namespace ubse::nodeController

#endif // UBS_ENGINE_UBSE_NODE_CONTROLLER_AGENT_H