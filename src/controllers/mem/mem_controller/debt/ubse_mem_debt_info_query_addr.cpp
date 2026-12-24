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

#include "ubse_election.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_mem_agent_task_manager.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_controller_msg.h"
#include "ubse_mem_controller_query_api.h"
#include "ubse_mem_debt_info_query.h"
#include "ubse_node_controller_query_api.h"
#include "ubse_str_util.h"
#include "ubs_engine_topo.h"

namespace ubse::mem::controller::debt {
UBSE_DEFINE_THIS_MODULE("ubse");

using namespace ubse::election;
using namespace ubse::log;
uint32_t UbseMemAddrGet(const UbseMemDebtQueryRequest& request, UbseMemAddrDesc& desc)
{
    // 获取当前节点
    UbseRoleInfo currentRoleInfo{};
    if (auto ret = UbseGetCurrentNodeInfo(currentRoleInfo); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get current node info, " << FormatRetCode(ret);
        return ret;
    }
    if (currentRoleInfo.nodeRole != ELECTION_ROLE_MASTER) {
        UBSE_LOG_ERROR << "current role is not master. nodeId: " << currentRoleInfo.nodeId;
        return UBSE_ERR_INTERNAL;
    }
    const std::string name = request.name;
    const std::string importNodeId = request.importNodeId;
    const UbseUdsInfo udsInfo = request.udsInfo;

    const bool useSummary = UseClosGlobalSummaryQuery();
    auto fillDesc = [&](const auto& metadata, const std::string& exportNodeId, int64_t numaId,
                        const auto& exportInfos) -> uint32_t {
        if (numaId < 0 || utils::ConvertStrToUint32(exportNodeId, desc.lender.slotId) != UBSE_OK) {
            return UBSE_ERROR;
        }
        desc.name = name;
        desc.numaId = numaId;
        nodeController::def::UbseNode node{};
        if (!useSummary) {
            nodeController::UbseNodeGetByNodeId(importNodeId, node);
        } else {
            nodeController::UbseNodeGetByNodeIdInMaster(importNodeId, node);
        }
        desc.importNode.slotId = node.slotId;
        desc.importNode.hostName = node.hostName;
        desc.importNode.socketIdList.clear();
        for (int i = 0; i < UBS_TOPO_SOCKET_NUM; ++i) {
            desc.importNode.socketIdList.push_back(static_cast<int16_t>(node.socketId[i]));
        }
        desc.lender.pid = metadata.exportPid;
        desc.lender.socketId = metadata.dstSocket;
        desc.lender.vaLists.clear();
        for (const auto& val : metadata.exportAddrList) {
            desc.lender.vaLists.push_back({val.addr, val.size});
        }
        desc.size = 0;
        for (const auto& val : exportInfos) {
            desc.size += val.size;
        }
        return UBSE_OK;
    };
    auto fillFromObj = [&](const UbseMemAddrBorrowImportObj& obj) -> uint32_t {
        if (obj.status.importResults.empty()) {
            return UBSE_ERROR;
        }
        return fillDesc(obj.req, obj.req.exportNodeId, obj.status.importResults.front().numaId,
                        obj.algoResult.exportNumaInfos);
    };
    if (!useSummary) {
        auto importObjPtr =
            UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().GetResource(importNodeId, name);
        if (!importObjPtr) {
            UBSE_LOG_ERROR << "Failed to find no delete debt, name: " << name << ", related node id: " << importNodeId;
            return UBSE_ERR_NOT_EXIST;
        }
        if (!importObjPtr->req.udsInfo.CheckPermission(udsInfo)) {
            UBSE_LOG_ERROR << "Permission denied, name=" << name << ", importNodeId=" << importNodeId;
            return UBSE_ERR_AUTH_FAILED;
        }
        return fillFromObj(*importObjPtr);
    }
    UbseGlobalLedgerSummaryItem summary{};
    if (UbseGlobalLedgerSummaryStore::GetInstance().GetAddrImportItem(name, importNodeId, summary) != UBSE_OK ||
        IsDestroyedSummaryState(summary.state)) {
        UBSE_LOG_ERROR << "Failed to find import summary, name: " << name << ", importNodeId: " << importNodeId;
        return UBSE_ERR_NOT_EXIST;
    }
    if (!summary.userInfo.CheckPermission(udsInfo)) {
        UBSE_LOG_ERROR << "Permission denied, name=" << name << ", importNodeId=" << importNodeId;
        return UBSE_ERR_AUTH_FAILED;
    }
    if (GetStageByImportSummaryState(summary.state, false) == UbseMemStage::UBSE_CREATING) {
        UBSE_LOG_WARN << "ADDR import summary is creating, name: " << name << ", importNodeId: " << importNodeId
                      << ", state: " << summary.state;
        return UBSE_ERROR;
    }
    if (summary.exportAddrList.empty()) {
        UBSE_LOG_WARN << "Missing ADDR metadata, querying cascade master, name=" << name << ", node=" << importNodeId;
        UbseMemAddrBorrowImportObj fullImportObj{};
        auto ret = QueryAddrImport(request, fullImportObj, true);
        if (ret != UBSE_OK) {
            return ret;
        }
        if (fullImportObj.req.name.empty() || IsDestroyedSummaryState(fullImportObj.status.state)) {
            UBSE_LOG_ERROR << "Failed to find ADDR import, name: " << name << ", importNodeId: " << importNodeId;
            return UBSE_ERR_NOT_EXIST;
        }
        if (!fullImportObj.req.udsInfo.CheckPermission(udsInfo)) {
            UBSE_LOG_ERROR << "Permission denied, name=" << name << ", importNodeId=" << importNodeId;
            return UBSE_ERR_AUTH_FAILED;
        }
        return fillFromObj(fullImportObj);
    }
    if (summary.exportNumaInfos.empty()) {
        return UBSE_ERROR;
    }
    return fillDesc(summary, summary.exportNumaInfos.front().nodeId, summary.importNumaId, summary.exportNumaInfos);
}

UbseMemResult GetAddrStageByObj(const std::string& name, const std::string& importNodeId)
{
    return GetStageByObj<UbseMemAddrBorrowImportObj, UbseMemAddrBorrowExportObj,
                         &UbseGlobalLedgerSummaryStore::GetAddrExportItem,
                         &UbseGlobalLedgerSummaryStore::GetAddrImportItem>(name, importNodeId);
}

UbseMemAddrBorrowExportObj UbseAddrExportObjGet(const std::string& nodeId, const std::string& name,
                                                const std::string& importNodeId, const bool isFromTaskManager)
{
    if (isFromTaskManager) {
        UbseMemAddrBorrowExportObj obj{};
        const auto ret = UbseMemAgentTaskManager::GetTaskObj(name, importNodeId, obj);
        if (ret != UBSE_OK) {
            UBSE_LOG_WARN << "name=" << name << ", importNodeId=" << importNodeId << " is not in task manager.";
        } else {
            return obj;
        }
    }

    const auto exportKey = GenerateExportObjKey(name, importNodeId);
    auto exportObjPtr =
        UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().GetExportResourceByResId(exportKey);
    if (!exportObjPtr) {
        UBSE_LOG_WARN << "name=" << name << ", importNodeId=" << importNodeId << " is not in debt.";
        return {};
    }
    return *exportObjPtr;
}

UbseMemAddrBorrowImportObj UbseAddrImportObjGet(const std::string& nodeId, const std::string& name,
                                                const bool isFromTaskManager)
{
    if (isFromTaskManager) {
        UbseMemAddrBorrowImportObj obj{};
        const auto ret = UbseMemAgentTaskManager::GetTaskObj(name, "", obj);
        if (ret != UBSE_OK) {
            UBSE_LOG_WARN << "name=" << name << " is not in task manager.";
        } else {
            return obj;
        }
    }

    auto importObjPtr =
        UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().GetResource(nodeId, name);
    if (!importObjPtr) {
        UBSE_LOG_WARN << "name=" << name << " is not in debt.";
        return {};
    }
    return *importObjPtr;
}
} // namespace ubse::mem::controller::debt
