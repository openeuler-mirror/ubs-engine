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
#include "ubse_mem_debt_info.h"
#include "ubse_mem_debt_info_query.h"
#include "ubse_node_controller_query_api.h"
#include "src/controllers/mem/mem_controller/ubse_mem_controller_query_api.h"
namespace ubse::mem::controller::debt {
UBSE_DEFINE_THIS_MODULE("ubse");
constexpr uint64_t MB_TO_BYTE = 1024 * 1024;

using namespace ubse::election;
using namespace ubse::log;
// 填充 fdDesc
uint32_t FillFdDesc(UbseMemFdDesc& fdDesc, const UbseMemDebtQueryRequest& request,
                    const UbseMemFdBorrowImportObj& importObj)
{
    fdDesc.name = request.name;
    fdDesc.memIds.clear();
    for (const auto& obmmInfo : importObj.status.importResults) {
        fdDesc.memIds.push_back(obmmInfo.memId);
    }
    fdDesc.totalMemSize = importObj.req.size;
    fdDesc.unitSize = static_cast<uint64_t>(importObj.algoResult.blockSize) * MB_TO_BYTE;
    // 填充导入信息
    ubse::nodeController::UbseNodeGetByNodeIdInMaster(request.importNodeId, fdDesc.importNode);
    // 填充导出信息
    if (!importObj.algoResult.exportNumaInfos.empty()) {
        ubse::nodeController::UbseNodeGetByNodeIdInMaster(importObj.algoResult.exportNumaInfos[0].nodeId,
                                                          fdDesc.exportNode);
    }
    UbseMemResult memResult = GetFdStageByObj(request.name, request.importNodeId);
    fdDesc.state = memResult.stage;
    return UBSE_OK;
}

static uint32_t FillFdDescByImportSummary(UbseMemFdDesc& fdDesc, const std::string& name,
                                          const std::string& importNodeId,
                                          const UbseGlobalLedgerSummaryItem& importSummary)
{
    fdDesc.name = name;
    fdDesc.memIds.assign(importSummary.memids.begin(), importSummary.memids.end());
    fdDesc.unitSize = static_cast<uint64_t>(importSummary.blockSize) * MB_TO_BYTE;
    fdDesc.totalMemSize = importSummary.memids.empty() ? SumSummaryExportSize(importSummary) :
                                                         importSummary.memids.size() * fdDesc.unitSize;
    // 填充导入信息
    ubse::nodeController::UbseNodeGetByNodeIdInMaster(importNodeId, fdDesc.importNode);
    // 填充导出信息
    if (!importSummary.exportNumaInfos.empty()) {
        ubse::nodeController::UbseNodeGetByNodeIdInMaster(importSummary.exportNumaInfos[0].nodeId, fdDesc.exportNode);
    }
    bool exportExists = false;
    if (importSummary.state == UBSE_MEM_IMPORT_SUCCESS || importSummary.state == UBSE_MEM_IMPORT_DESTROYED) {
        const auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
        const std::string emptyNodeId;
        const auto& exportHint = importSummary.exportNumaInfos.empty() ? emptyNodeId :
                                                                         importSummary.exportNumaInfos.front().nodeId;
        exportExists = store.HasFdExportItem(importSummary.name, importNodeId, exportHint);
    }
    fdDesc.state = GetStageByImportSummaryState(importSummary.state, exportExists);
    return UBSE_OK;
}

uint32_t UbseMemFdGet(const UbseMemDebtQueryRequest& request, UbseMemFdDesc& fdDesc)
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
    const UbseUdsInfo udsInfo = request.udsInfo;
    const std::string importNodeId = request.importNodeId;

    if (UseClosGlobalSummaryQuery()) {
        UbseGlobalLedgerSummaryItem importSummary{};
        if (UbseGlobalLedgerSummaryStore::GetInstance().GetFdImportItem(name, importNodeId, importSummary) != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to find import summary, name: " << name << ", importNodeId: " << importNodeId;
            return UBSE_ERR_NOT_EXIST;
        }
        // 校验权限
        if (!importSummary.userInfo.CheckPermission(udsInfo)) {
            UBSE_LOG_ERROR << "src udsInfo: username: " << udsInfo.username << ", uid: " << udsInfo.uid
                           << ", dst udsInfo: username: " << importSummary.userInfo.username
                           << ", uid: " << importSummary.userInfo.uid;
            UBSE_LOG_ERROR << "Permission denied. related name: " << name;
            return UBSE_ERR_AUTH_FAILED;
        }
        return FillFdDescByImportSummary(fdDesc, name, importNodeId, importSummary);
    }
    auto importObjPtr =
        UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowImportObj>().GetResource(importNodeId, name);
    if (!importObjPtr) {
        UBSE_LOG_ERROR << "Failed to find no delete debt, name: " << name << "related node id: " << importNodeId;
        return UBSE_ERR_NOT_EXIST;
    }

    if (!importObjPtr->req.udsInfo.CheckPermission(udsInfo)) {
        UBSE_LOG_ERROR << "src udsInfo: username: " << udsInfo.username << ", uid: " << udsInfo.uid
                       << "dst udsInfo: username: " << importObjPtr->req.udsInfo.username
                       << ", uid: " << importObjPtr->req.udsInfo.uid;
        UBSE_LOG_ERROR << "Permission denied. related name: " << name;
        return UBSE_ERR_AUTH_FAILED;
    }
    FillFdDesc(fdDesc, request, *importObjPtr);
    return UBSE_OK;
}

uint32_t UbseMemFdList(const UbseMemDebtQueryRequest& request, std::vector<UbseMemFdDesc>& fdDescs)
{
    UbseRoleInfo currentRoleInfo{};
    if (auto ret = UbseGetCurrentNodeInfo(currentRoleInfo); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get current node info, " << FormatRetCode(ret);
        return ret;
    }
    if (currentRoleInfo.nodeRole != ELECTION_ROLE_MASTER) {
        UBSE_LOG_ERROR << "current role is not master. nodeId: " << currentRoleInfo.nodeId;
        return UBSE_ERR_INTERNAL;
    }
    const UbseUdsInfo udsInfo = request.udsInfo;
    fdDescs.clear();

    if (UseClosGlobalSummaryQuery()) {
        UbseGlobalNodeLedgerSummary node{};
        auto ret = UbseGlobalLedgerSummaryStore::GetInstance().GetNodeSummary(request.importNodeId, node);
        if (ret != UBSE_OK) {
            return ret == UBSE_ERR_NODE_NOT_EXIST ? UBSE_OK : ret;
        }
        fdDescs.reserve(node.fdSummary.importItems.size());
        for (const auto& [_, item] : node.fdSummary.importItems) {
            if (IsDestroyedSummaryState(item.state) || !item.userInfo.CheckPermission(udsInfo)) {
                continue;
            }
            UbseMemFdDesc desc{};
            FillFdDescByImportSummary(desc, item.name, request.importNodeId, item);
            fdDescs.push_back(std::move(desc));
        }
        return UBSE_OK;
    }
    auto nodeImportMap =
        UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowImportObj>().FindNodeMap(request.importNodeId);
    if (!nodeImportMap) {
        UBSE_LOG_INFO << "Failed to find import debt, import node id: " << request.importNodeId;
        return UBSE_OK;
    }

    for (const auto& [name, importObjPtr] : nodeImportMap->GetAll()) {
        if (!importObjPtr->req.udsInfo.CheckPermission(udsInfo)) {
            continue;
        }
        def::UbseMemFdDesc fdDesc{};
        fdDesc.name = name;
        fdDesc.memIds.clear();
        for (const auto& obmmInfo : importObjPtr->status.importResults) {
            fdDesc.memIds.push_back(obmmInfo.memId);
        }
        fdDesc.totalMemSize = importObjPtr->req.size;
        fdDesc.unitSize = static_cast<uint64_t>(importObjPtr->algoResult.blockSize) * MB_TO_BYTE;
        ubse::nodeController::UbseNodeGetByNodeIdInMaster(request.importNodeId, fdDesc.importNode);
        if (!importObjPtr->algoResult.exportNumaInfos.empty()) {
            ubse::nodeController::UbseNodeGetByNodeIdInMaster(importObjPtr->algoResult.exportNumaInfos[0].nodeId,
                                                              fdDesc.exportNode);
        }
        UbseMemResult memResult = GetFdStageByObj(name, request.importNodeId);
        fdDesc.state = memResult.stage;
        fdDescs.push_back(fdDesc);
    }
    return UBSE_OK;
}

UbseMemResult GetFdStageByObj(const std::string& name, const std::string& importNodeId)
{
    return GetStageByObj<UbseMemFdBorrowImportObj, UbseMemFdBorrowExportObj,
                         &UbseGlobalLedgerSummaryStore::GetFdExportItem,
                         &UbseGlobalLedgerSummaryStore::GetFdImportItem>(name, importNodeId);
}

UbseMemFdBorrowExportObj UbseFdExportObjGet(const std::string& nodeId, const std::string& name,
                                            const std::string& importNodeId, const bool isFromTaskManager)
{
    // 首先从TaskManger中获取
    if (isFromTaskManager) {
        UbseMemFdBorrowExportObj obj{};
        const auto ret = UbseMemAgentTaskManager::GetTaskObj(name, importNodeId, obj);
        if (ret != UBSE_OK) {
            UBSE_LOG_WARN << "name=" << name << ", importNodeId=" << importNodeId << " is not in task manager.";
        } else {
            return obj;
        }
    }

    const auto exportKey = GenerateExportObjKey(name, importNodeId);
    auto exportObjPtr =
        UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowExportObj>().GetExportResourceByResId(exportKey);
    if (!exportObjPtr) {
        UBSE_LOG_WARN << "name=" << name << ", importNodeId=" << importNodeId << " is not in debt.";
        return {};
    }
    return *exportObjPtr;
}

UbseMemFdBorrowImportObj UbseFdImportObjGet(const std::string& nodeId, const std::string& name,
                                            const bool isFromTaskManager)
{
    // 首先从TaskManger中获取
    UbseMemFdBorrowImportObj obj{};
    if (isFromTaskManager) {
        const auto ret = UbseMemAgentTaskManager::GetTaskObj(name, "", obj);
        if (ret != UBSE_OK) {
            UBSE_LOG_WARN << "name=" << name << " is not in task manager.";
        } else {
            return obj;
        }
    }

    auto importObjPtr =
        UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowImportObj>().GetResource(nodeId, name);
    if (!importObjPtr) {
        UBSE_LOG_WARN << "name=" << name << " is not in debt.";
        return {};
    }
    return *importObjPtr;
}
} // namespace ubse::mem::controller::debt
