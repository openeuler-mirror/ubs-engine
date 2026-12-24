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

#include "ubse_mem_debt_info_query.h"
#include <cstdint>
#include <string>

#include "ubse_election.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_controller_helper.h"
#include "ubse_mem_controller_msg.h"
#include "ubse_mem_debt_ledger.h"
#include "ubse_mem_share_store.h"
#include "ubse_node_controller.h"
#include "ubse_smbios.h"
#include "ubse_str_util.h"

namespace ubse::mem::controller::debt {
UBSE_DEFINE_THIS_MODULE("ubse");
using namespace ubse::log;
using namespace ubse::election;
using namespace ubse::utils;
using namespace ubse::adapter_plugins::smbios;

bool UseClosGlobalSummaryQuery()
{
    return UbseSmbios::GetInstance().IsClosType() &&
           ubse::nodeController::UbseNodeController::GetInstance().IsHierarchical();
}

inline uint64_t BytesToMB(uint64_t bytes)
{
    constexpr uint64_t BYTE_TO_MB = 1024ULL * 1024ULL;
    return bytes / (BYTE_TO_MB);
}

template <typename ImportT, typename ExportT>
struct DebtTypeTraits {
    using ImportType = ImportT;
    using ExportType = ExportT;
};

using FdDebtTraits = DebtTypeTraits<UbseMemFdBorrowImportObj, UbseMemFdBorrowExportObj>;
using NumaDebtTraits = DebtTypeTraits<UbseMemNumaBorrowImportObj, UbseMemNumaBorrowExportObj>;
using AddrDebtTraits = DebtTypeTraits<UbseMemAddrBorrowImportObj, UbseMemAddrBorrowExportObj>;

/**
 * 通用模板：按 Export 遍历并匹配 Import，累加 size 到 nodeBorrows
 * @tparam Policy 定义所有类型差异
 * @param debtInfoMap 全量账本
 * @param nodeBorrows 统计借用数据
 */
template <typename Traits>
void CollectGenericImportSize(std::unordered_map<std::string, std::unordered_map<std::string, uint64_t>>& nodeBorrows)
{
    auto& ledger = UbseMemDebtLedger::GetInstance();
    auto& exportMap = ledger.GetDebtMap<typename Traits::ExportType>();
    auto& importMap = ledger.GetDebtMap<typename Traits::ImportType>();
    UBSE_LOG_DEBUG << "CollectGenericImportSize start";

    for (const auto& [exportNodeId, nodeExportMap] : exportMap.GetAllNodeMaps()) {
        if (!nodeExportMap) {
            continue;
        }
        for (const auto& [resId, exportObjPtr] : nodeExportMap->GetAll()) {
            if (!exportObjPtr) {
                continue;
            }
            if (exportObjPtr->status.state != UBSE_MEM_EXPORT_SUCCESS) {
                continue;
            }
            const auto& importNodeId = exportObjPtr->req.importNodeId;
            auto importObjPtr = importMap.GetResource(importNodeId, exportObjPtr->req.name);
            if (!importObjPtr) {
                UBSE_LOG_DEBUG << "Import resource not found, exportNodeId: " << exportNodeId
                               << ", importNodeId: " << importNodeId << ", name: " << exportObjPtr->req.name;
                continue;
            }
            if (importObjPtr->status.state != UBSE_MEM_IMPORT_SUCCESS) {
                continue;
            }
            uint64_t size = 0;
            for (const auto& numaInfo : importObjPtr->algoResult.exportNumaInfos) {
                size += numaInfo.size;
            }
            nodeBorrows[exportNodeId][importNodeId] += BytesToMB(size);
        }
    }
}

using NodeBorrowSizes = std::unordered_map<std::string, std::unordered_map<std::string, uint64_t>>;

static void CollectSummaryImportSize(const UbseGlobalNodeLedgerSummaryTable& summaries,
                                     UbseGlobalLedgerSummary UbseGlobalNodeLedgerSummary::*ledger,
                                     NodeBorrowSizes& sizes)
{
    for (const auto& [exportNodeId, node] : summaries) {
        for (const auto& [key, item] : (node.*ledger).exportItems) {
            if (item.state != UBSE_MEM_EXPORT_SUCCESS) {
                continue;
            }
            auto peer = summaries.find(item.importNodeId);
            if (peer == summaries.end()) {
                continue;
            }
            const auto& imports = (peer->second.*ledger).importItems;
            auto it = imports.find(key);
            if (it == imports.end() || it->second.state != UBSE_MEM_IMPORT_SUCCESS) {
                continue;
            }
            const auto& sizeSource = it->second.exportNumaInfos.empty() ? item : it->second;
            sizes[exportNodeId][item.importNodeId] += BytesToMB(SumSummaryExportSize(sizeSource));
        }
    }
}

uint32_t UbseMemNodeBorrowQuery(std::vector<UbseNodeBorrowInfo>& nodeBorrowInfo)
{
    // 获取当前节点
    UbseRoleInfo currentRoleInfo{};
    if (auto ret = UbseGetCurrentNodeInfo(currentRoleInfo); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get current node info, " << FormatRetCode(ret);
        return ret;
    }
    if (currentRoleInfo.nodeRole != ELECTION_ROLE_MASTER) {
        UBSE_LOG_ERROR << "current role is not master. nodeId: " << currentRoleInfo.nodeId;
        return UBSE_ERROR;
    }
    // 聚集fd numa addr类型借用size
    NodeBorrowSizes nodeBorrowSizeMap;
    if (UseClosGlobalSummaryQuery()) {
        UbseGlobalNodeLedgerSummaryTable summaries;
        UbseGlobalLedgerSummaryStore::GetInstance().GetAllNodeSummaries(summaries);
        CollectSummaryImportSize(summaries, &UbseGlobalNodeLedgerSummary::fdSummary, nodeBorrowSizeMap);
        CollectSummaryImportSize(summaries, &UbseGlobalNodeLedgerSummary::numaSummary, nodeBorrowSizeMap);
        CollectSummaryImportSize(summaries, &UbseGlobalNodeLedgerSummary::addrSummary, nodeBorrowSizeMap);
    } else {
        CollectGenericImportSize<FdDebtTraits>(nodeBorrowSizeMap);
        CollectGenericImportSize<NumaDebtTraits>(nodeBorrowSizeMap);
        CollectGenericImportSize<AddrDebtTraits>(nodeBorrowSizeMap);
    }
    // build resp
    auto nodeInfos = nodeController::UbseNodeController::GetInstance().GetAllNodes();
    for (const auto& [exportNodeId, importNodeInfo] : nodeBorrowSizeMap) {
        for (const auto& [importNodeId, size] : importNodeInfo) {
            if (nodeInfos.find(importNodeId) == nodeInfos.end() || nodeInfos.find(exportNodeId) == nodeInfos.end()) {
                UBSE_LOG_WARN << "The importNode or exportNode does not exist, importNodeId=" << importNodeId
                              << " , exportNodeId=" << exportNodeId;
                continue;
            }
            nodeBorrowInfo.push_back({nodeInfos[importNodeId].slotId, nodeInfos[importNodeId].hostName,
                                      nodeInfos[exportNodeId].slotId, nodeInfos[exportNodeId].hostName, size});
        }
    }
    return UBSE_OK;
}

template <typename T>
struct ImportObjTraits;

template <>
struct ImportObjTraits<UbseMemNumaBorrowImportObj> {
    static constexpr auto name = "numa";
    static constexpr bool isNumaType = true;
};

template <>
struct ImportObjTraits<UbseMemFdBorrowImportObj> {
    static constexpr auto name = "fd";
    static constexpr bool isNumaType = false;
};

template <>
struct ImportObjTraits<UbseMemShareBorrowImportObj> {
    static constexpr auto name = "share";
    static constexpr bool isNumaType = false;
};

template <typename ImportObjType>
bool ShouldSkipImportObj(const std::string& name, const ImportObjType& importObj, const std::string& exportNodeId)
{
    constexpr auto importType = ImportObjTraits<ImportObjType>::name;
    if (importObj.status.state != UBSE_MEM_IMPORT_SUCCESS && importObj.status.state != UBSE_MEM_IMPORT_RUNNING) {
        UBSE_LOG_INFO << "[MEM_CONTROLLER] [" << importType << "] Skip " << name
                      << ", state=" << static_cast<uint32_t>(importObj.status.state)
                      << ", expect UBSE_MEM_IMPORT_SUCCESS or UBSE_MEM_IMPORT_RUNNING.";
        return true;
    }
    if (importObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_WARN << "[MEM_CONTROLLER] [" << importType << "] Skip " << name
                      << ", exportNumaInfos is empty, importResultsSize=" << importObj.status.importResults.size()
                      << ".";
        return true;
    }
    if (const auto& exportNodeInfo = importObj.algoResult.exportNumaInfos[0]; exportNodeInfo.nodeId != exportNodeId) {
        UBSE_LOG_INFO << "[MEM_CONTROLLER] [" << importType << "] Skip " << name
                      << ", exportNodeId=" << exportNodeInfo.nodeId << ", expect=" << exportNodeId << ".";
        return true;
    }
    return false;
}

template <typename ImportObjType, typename HandleInfoVec>
void BuildHandleInfo(const std::string& name, const ImportObjType& importObj, const std::string& exportNodeId,
                     HandleInfoVec& importHandleInfo)
{
    constexpr auto importType = ImportObjTraits<ImportObjType>::name;
    if constexpr (ImportObjTraits<ImportObjType>::isNumaType) {
        std::unordered_set<int64_t> numaIds;
        for (const auto& result : importObj.status.importResults) {
            numaIds.insert(result.numaId);
        }
        UBSE_LOG_INFO << "[MEM_CONTROLLER] [" << importType << "] Collected handle, name=" << name
                      << ", exportNodeId=" << exportNodeId << ", numaIdsSize=" << numaIds.size() << ".";
        importHandleInfo.push_back({name, std::move(numaIds), importObj.req.udsInfo});
    } else {
        std::unordered_set<uint64_t> memIds;
        for (const auto& result : importObj.status.importResults) {
            memIds.insert(result.memId);
        }
        UBSE_LOG_INFO << "[MEM_CONTROLLER] [" << importType << "] Collected handle, name=" << name
                      << ", exportNodeId=" << exportNodeId << ", memIdsSize=" << memIds.size() << ".";
        importHandleInfo.push_back({name, std::move(memIds), importObj.req.udsInfo});
    }
}

template <typename ImportObjType, typename HandleInfoVec>
void CollectImportHandleDebtInfo(const UbseSharedPtrMap<ImportObjType>& importObjMap, const std::string& exportNodeId,
                                 HandleInfoVec& importHandleInfo)
{
    constexpr auto importType = ImportObjTraits<ImportObjType>::name;
    for (const auto& [name, importObjPtr] : importObjMap) {
        if (!importObjPtr) {
            UBSE_LOG_INFO << "[MEM_CONTROLLER] [" << importType << "] Skip " << name << ", importObjPtr is null.";
            continue;
        }
        if (ShouldSkipImportObj(name, *importObjPtr, exportNodeId)) {
            continue;
        }
        BuildHandleInfo(name, *importObjPtr, exportNodeId, importHandleInfo);
    }
    UBSE_LOG_INFO << "[MEM_CONTROLLER] [" << importType
                  << "] CollectImportHandleDebtInfo done, exportNodeId=" << exportNodeId
                  << ", total=" << importObjMap.size() << ", collected=" << importHandleInfo.size() << ".";
}

template <typename ImportObjType, typename HandleInfoVec>
UbseResult UbseQueryImportHandleByExportNodeId(const std::string& importNodeId, const std::string& exportNodeId,
                                               HandleInfoVec& importHandleInfo)
{
    importHandleInfo.clear();
    if (importNodeId.empty() || exportNodeId.empty()) {
        UBSE_LOG_ERROR << "[MEM_CONTROLLER] importNodeId or exportNodeId is empty";
        return UBSE_ERROR_INVAL;
    }
    auto& ledger = UbseMemDebtLedger::GetInstance();
    auto nodeMap = ledger.GetDebtMap<ImportObjType>().FindNodeMap(importNodeId);
    if (!nodeMap) {
        UBSE_LOG_INFO << "[MEM_CONTROLLER] Import node " << importNodeId << " has no import debt info";
        return UBSE_OK;
    }
    CollectImportHandleDebtInfo(nodeMap->GetAll(), exportNodeId, importHandleInfo);
    return UBSE_OK;
}

UbseResult UbseQueryShareImportHandleByExportNodeId(const std::string& importNodeId, const std::string& exportNodeId,
                                                    ShareHandleInfoVec& importHandleInfo)
{
    return UbseQueryImportHandleByExportNodeId<UbseMemShareBorrowImportObj>(importNodeId, exportNodeId,
                                                                            importHandleInfo);
}

UbseResult UbseQueryFdImportHandleByExportNodeId(const std::string& importNodeId, const std::string& exportNodeId,
                                                 FdHandleInfoVec& importHandleInfo)
{
    return UbseQueryImportHandleByExportNodeId<UbseMemFdBorrowImportObj>(importNodeId, exportNodeId, importHandleInfo);
}

UbseResult UbseQueryNumaImportHandleByExportNodeId(const std::string& importNodeId, const std::string& exportNodeId,
                                                   NumaHandleInfoVec& importHandleInfo)
{
    return UbseQueryImportHandleByExportNodeId<UbseMemNumaBorrowImportObj>(importNodeId, exportNodeId,
                                                                           importHandleInfo);
}

template <typename ImportObjType>
static bool IsValidImportObj(const std::shared_ptr<const ImportObjType>& importObjPtr, const std::string& name,
                             const std::string& nodeId, const std::string& typeStr)
{
    if (!importObjPtr) {
        UBSE_LOG_WARN << "[MEM_CONTROLLER] " << typeStr << " import obj is null, name=" << name;
        return false;
    }
    if (importObjPtr->status.state != UBSE_MEM_IMPORT_SUCCESS &&
        importObjPtr->status.state != UBSE_MEM_IMPORT_RUNNING) {
        UBSE_LOG_INFO << "[MEM_CONTROLLER] " << typeStr << " import obj state not SUCCESS/RUNNING, name=" << name
                      << ", state=" << static_cast<uint32_t>(importObjPtr->status.state);
        return false;
    }
    return true;
}

template <typename ImportObjType>
static bool HasFaultPort(const std::shared_ptr<const ImportObjType>& importObjPtr, const std::string& name,
                         const std::string& targetNodeId, uint32_t targetChipId, uint32_t targetPortId)
{
    for (const auto& numaInfo : importObjPtr->algoResult.importNumaInfos) {
        UBSE_LOG_INFO << "[MEM_CONTROLLER] objname=" << name << ", import-nodeId=" << numaInfo.nodeId
                      << ", import-chipId=" << numaInfo.chipId << ", import-portId=" << numaInfo.portId;
        if (numaInfo.nodeId != targetNodeId) {
            continue;
        }
        if (numaInfo.chipId != targetChipId) {
            continue;
        }
        if (numaInfo.portId == targetPortId) {
            UBSE_LOG_INFO << "[MEM_CONTROLLER] import obj hit down port, name=" << name << ", nodeId=" << targetNodeId
                          << ", chipId=" << targetChipId << ", portId=" << targetPortId;
            return true;
        }
    }
    return false;
}

template <typename ImportObjType, typename HandleInfo>
static void FillHandleInfoFromImportObj(const std::string& name,
                                        const std::shared_ptr<const ImportObjType>& importObjPtr, HandleInfo& info)
{
    info.name = name;
    info.udsInfo = importObjPtr->req.udsInfo;
    if constexpr (ImportObjTraits<ImportObjType>::isNumaType) {
        for (const auto& result : importObjPtr->status.importResults) {
            info.numaIds.insert(result.numaId);
        }
        UBSE_LOG_INFO << "[MEM_CONTROLLER] FillHandleInfoFromImportObj numa type, name=" << name
                      << ", numaIds size=" << info.numaIds.size();
    } else {
        for (const auto& result : importObjPtr->status.importResults) {
            info.memIds.insert(result.memId);
        }
        UBSE_LOG_INFO << "[MEM_CONTROLLER] FillHandleInfoFromImportObj non-numa type, name=" << name
                      << ", memIds size=" << info.memIds.size();
    }
}

template <typename ImportObjType, typename HandleInfoVec>
static UbseResult CollectPortFaultHandleInfo(const std::string& nodeId, const std::string& chipId,
                                             const std::string& portId, HandleInfoVec& importHandleInfo,
                                             const std::string& typeStr)
{
    uint32_t targetChipId = 0;
    if (ConvertStrToUint32(chipId, targetChipId) != UBSE_OK) {
        UBSE_LOG_WARN << "[MEM_CONTROLLER] Invalid chipId format, chipId=" << chipId;
        return UBSE_ERROR_INVAL;
    }
    uint32_t targetPortId = 0;
    if (ConvertStrToUint32(portId, targetPortId) != UBSE_OK) {
        UBSE_LOG_WARN << "[MEM_CONTROLLER] Invalid portId format, portId=" << portId;
        return UBSE_ERROR_INVAL;
    }

    auto& ledger = UbseMemDebtLedger::GetInstance();
    auto nodeImportMap = ledger.GetDebtMap<ImportObjType>().FindNodeMap(nodeId);
    if (!nodeImportMap) {
        UBSE_LOG_INFO << "[MEM_CONTROLLER] Node " << nodeId << " has no " << typeStr << " import debt info";
        return UBSE_OK;
    }
    for (const auto& [name, importObjPtr] : nodeImportMap->GetAll()) {
        if (!IsValidImportObj(importObjPtr, name, nodeId, typeStr)) {
            continue;
        }
        if (HasFaultPort<ImportObjType>(importObjPtr, name, nodeId, targetChipId, targetPortId)) {
            typename HandleInfoVec::value_type info;
            FillHandleInfoFromImportObj(name, importObjPtr, info);
            importHandleInfo.push_back(std::move(info));
        }
    }
    UBSE_LOG_INFO << "[MEM_CONTROLLER] CollectPortFaultHandleInfo type=" << typeStr << ", nodeId=" << nodeId
                  << ", chipId=" << chipId << ", portId=" << portId << ", total=" << nodeImportMap->GetAll().size()
                  << ", collected=" << importHandleInfo.size();
    return UBSE_OK;
}

template <typename ImportObjType, typename HandleInfoVec>
static UbseResult QueryPortFaultHandleInfo(const std::string& nodeId, const std::string& chipId,
                                           const std::string& portId, HandleInfoVec& importHandInfo,
                                           const std::string& typeStr)
{
    importHandInfo.clear();
    if (nodeId.empty() || chipId.empty() || portId.empty()) {
        UBSE_LOG_WARN << "[MEM_CONTROLLER] QueryPortFaultHandleInfo param empty, nodeId=" << nodeId
                      << ", chipId=" << chipId << ", portId=" << portId;
        return UBSE_ERROR_INVAL;
    }
    if (auto ret = CollectPortFaultHandleInfo<ImportObjType>(nodeId, chipId, portId, importHandInfo, typeStr);
        ret != UBSE_OK) {
        UBSE_LOG_ERROR << "[MEM_CONTROLLER] QueryPortFaultHandleInfo failed, type=" << typeStr << ", nodeId=" << nodeId
                       << ", chipId=" << chipId << ", portId=" << portId << "." << FormatRetCode(ret);
        return ret;
    }
    UBSE_LOG_INFO << "[MEM_CONTROLLER] QueryPortFaultHandleInfo done, type=" << typeStr << ", nodeId=" << nodeId
                  << ", chipId=" << chipId << ", portId=" << portId << ", found " << importHandInfo.size()
                  << " fault handles";
    return UBSE_OK;
}

UbseResult UbseQuerySharePortFaultHandleInfo(const std::string& nodeId, const std::string& chipId,
                                             const std::string& portId, ShareHandleInfoVec& importHandInfo)
{
    return QueryPortFaultHandleInfo<UbseMemShareBorrowImportObj>(nodeId, chipId, portId, importHandInfo, "share");
}

UbseResult UbseQueryFdPortFaultHandleInfo(const std::string& nodeId, const std::string& chipId,
                                          const std::string& portId, FdHandleInfoVec& importHandInfo)
{
    return QueryPortFaultHandleInfo<UbseMemFdBorrowImportObj>(nodeId, chipId, portId, importHandInfo, "fd");
}

UbseResult UbseQueryNumaPortFaultHandleInfo(const std::string& nodeId, const std::string& chipId,
                                            const std::string& portId, NumaHandleInfoVec& importHandInfo)
{
    return QueryPortFaultHandleInfo<UbseMemNumaBorrowImportObj>(nodeId, chipId, portId, importHandInfo, "numa");
}

static uint32_t GetExportErrorCodeByNodeId(const std::string& nodeId, const def::UbseMemIdQueryRequest& request)
{
    auto nodeInfo = nodeController::UbseNodeController::GetInstance().GetNodeById(nodeId);
    if (nodeInfo.nodeId.empty()) {
        UBSE_LOG_ERROR << "Missing export, name=" << request.name << ", importNodeId=" << request.importNodeId
                       << ", importMemId=" << request.importMemId << ", exportNodeId=" << nodeId
                       << " is not in cluster";
        return UBSE_ENGINE_ERR_EXPORT_LEDGERING;
    }
    UBSE_LOG_ERROR << "Missing export, name=" << request.name << ", importNodeId=" << request.importNodeId
                   << ", importMemId=" << request.importMemId << ", exportNodeId=" << nodeId
                   << ", state=" << static_cast<uint32_t>(nodeInfo.clusterState);
    using State = nodeController::UbseNodeClusterState;
    if (nodeInfo.clusterState == State::UBSE_NODE_INIT || nodeInfo.clusterState == State::UBSE_NODE_SMOOTHING ||
        nodeInfo.clusterState == State::UBSE_NODE_UNKNOWN) {
        return UBSE_ENGINE_ERR_EXPORT_LEDGERING;
    }
    return UBSE_ERR_NOT_EXIST;
}

template <typename ImportObjType, typename ExportObjType>
uint32_t ValidateObjs(const std::shared_ptr<const ImportObjType>& importObjPtr,
                      const std::shared_ptr<const ExportObjType>& exportObjPtr,
                      const def::UbseMemIdQueryRequest& request)
{
    if (!importObjPtr) {
        UBSE_LOG_ERROR << "Failed to find importObj by name=" << request.name
                       << ", importNodeId=" << request.importNodeId << ", importMemId=" << request.importMemId;
        return UBSE_ERR_NOT_EXIST;
    }
    const auto& importObj = *importObjPtr;
    if (importObj.exportObmmInfo.empty() || importObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_ERROR << "Failed to find export mem id by importNodeId=" << request.importNodeId
                       << ", importMemId=" << request.importMemId << ", name=" << request.name
                       << ", exportNumaInfosSize=" << importObj.algoResult.exportNumaInfos.size()
                       << ", exportObmmInfoSize=" << importObj.exportObmmInfo.size();
        return UBSE_ERR_NOT_EXIST;
    }
    if (!importObj.req.udsInfo.CheckPermission(request.udsInfo)) {
        UBSE_LOG_ERROR << "Permission denied. src_username=" << request.udsInfo.username
                       << ", src_uid=" << request.udsInfo.uid << ", dst_username=" << importObj.req.udsInfo.username
                       << ", dst_uid=" << importObj.req.udsInfo.uid << ", importNodeId=" << request.importNodeId
                       << ", importMemId=" << request.importMemId << ", name=" << request.name;
        return UBSE_ERR_AUTH_FAILED;
    }
    if (!exportObjPtr || exportObjPtr->algoResult.exportNumaInfos.empty()) {
        return GetExportErrorCodeByNodeId(importObj.algoResult.exportNumaInfos.front().nodeId, request);
    }
    UbseMemStage memStage = GetMemStageByImportObjState(importObjPtr);
    if (memStage != UbseMemStage::UBSE_CREATING && memStage != UbseMemStage::UBSE_DELETING) {
        memStage = GetMemStageByExportObjState(exportObjPtr);
    }
    if (memStage == UbseMemStage::UBSE_CREATING || memStage == UbseMemStage::UBSE_DELETING) {
        UBSE_LOG_ERROR << "resource is being borrowed or returned, name is " << request.name
                       << ", memStage=" << static_cast<uint32_t>(memStage) << ", importNodeId=" << request.importNodeId
                       << ", importMemId=" << request.importMemId;
        auto ret = (memStage == UbseMemStage::UBSE_CREATING) ? UBSE_ERR_CREATING : UBSE_ERR_DELETING;
        return ret;
    }
    return UBSE_OK;
}

template <typename ImportObjType, typename ExportObjType>
uint32_t ProcessImportObjByPtr(
    const std::pair<std::shared_ptr<const ImportObjType>, std::shared_ptr<const ExportObjType>>& objPair,
    const def::UbseMemIdQueryRequest& request, def::UbseExportMemDesc& memDesc)
{
    auto [importObjPtr, exportObjPtr] = objPair;
    if (auto ret = ValidateObjs(importObjPtr, exportObjPtr, request); ret != UBSE_OK) {
        return ret;
    }
    const auto& importObj = *importObjPtr;
    bool isFind = false;
    int64_t index = 0;
    for (const auto& obmmInfo : importObj.status.importResults) {
        if (request.importMemId == obmmInfo.memId) {
            isFind = true;
            break;
        }
        index++;
    }
    if (!isFind || index >= importObj.exportObmmInfo.size()) {
        UBSE_LOG_ERROR << "Failed to find export mem id by importNodeId=" << request.importNodeId
                       << ", importMemId=" << request.importMemId << ", name=" << request.name
                       << ", exportNumaInfosSize=" << importObj.algoResult.exportNumaInfos.size()
                       << ", index=" << index;
        return UBSE_ERR_NOT_EXIST;
    }
    if (ConvertStrToUint32(importObj.algoResult.exportNumaInfos[0].nodeId, memDesc.exportSlotId) != UBSE_OK) {
        UBSE_LOG_ERROR << "ConvertStrToUint32 failed, str=" << importObj.algoResult.exportNumaInfos[0].nodeId;
        return UBSE_ERROR;
    }
    memDesc.exportMemId = importObj.exportObmmInfo[index].memId; // importMemId的索引值和exportMemId的索引值一一对应
    return UBSE_OK;
}

static uint32_t ProcessShmImport(IShareStore& store, const def::UbseMemIdQueryRequest& request,
                                 def::UbseExportMemDesc& memDesc)
{
    UbseMemShareBorrowExportObj exportObj;
    store.LoadExport(request.name, exportObj);
    auto exportObjPtr = std::make_shared<const UbseMemShareBorrowExportObj>(std::move(exportObj));
    auto importObjPtr = std::shared_ptr<const UbseMemShareBorrowImportObj>{};
    UbseMemShareBorrowImportObj importObj;
    if (!request.importNodeId.empty()) {
        auto ret = store.LoadImport(request.importNodeId, request.name, importObj);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "LoadImport failed, name=" << request.name << ", importNodeId=" << request.importNodeId
                           << ", ret=" << FormatRetCode(ret);
            return UBSE_ERR_NOT_EXIST;
        }
        importObjPtr = std::make_shared<const UbseMemShareBorrowImportObj>(std::move(importObj));
    }
    return ProcessImportObjByPtr<UbseMemShareBorrowImportObj, UbseMemShareBorrowExportObj>({importObjPtr, exportObjPtr},
                                                                                           request, memDesc);
}

template <auto GetImportItem, auto GetExportItem>
static uint32_t ProcessImportSummary(const def::UbseMemIdQueryRequest& request, def::UbseExportMemDesc& memDesc)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    UbseGlobalLedgerSummaryItem importSummary{}, exportSummary{};
    if ((store.*GetImportItem)(request.name, request.importNodeId, importSummary) != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to find import summary, name=" << request.name
                       << ", importNodeId=" << request.importNodeId << ", importMemId=" << request.importMemId;
        return UBSE_ERR_NOT_EXIST;
    }
    if (IsDestroyedSummaryState(importSummary.state) || importSummary.exportNumaInfos.empty()) {
        UBSE_LOG_ERROR << "Destroyed import summary or missing exportNumaInfos, name=" << request.name
                       << ", importNodeId=" << request.importNodeId << ", importMemId=" << request.importMemId
                       << ", state=" << importSummary.state
                       << ", exportNumaInfosSize=" << importSummary.exportNumaInfos.size();
        return UBSE_ERR_NOT_EXIST;
    }
    if (!importSummary.userInfo.CheckPermission(request.udsInfo)) {
        UBSE_LOG_ERROR << "Permission denied, name=" << request.name << ", importNodeId=" << request.importNodeId
                       << ", importMemId=" << request.importMemId << ", src_uid=" << request.udsInfo.uid
                       << ", dst_uid=" << importSummary.userInfo.uid;
        return UBSE_ERR_AUTH_FAILED;
    }
    if ((store.*GetExportItem)(request.name, request.importNodeId, exportSummary) != UBSE_OK) {
        return GetExportErrorCodeByNodeId(importSummary.exportNumaInfos.front().nodeId, request);
    }
    if (IsDestroyedSummaryState(exportSummary.state) || exportSummary.exportNumaInfos.empty()) {
        UBSE_LOG_ERROR << "Destroyed export summary or missing exportNumaInfos, name=" << request.name
                       << ", importNodeId=" << request.importNodeId << ", importMemId=" << request.importMemId
                       << ", state=" << exportSummary.state;
        return UBSE_ERR_NOT_EXIST;
    }
    for (auto state : {importSummary.state, exportSummary.state}) {
        if (state == UBSE_MEM_IMPORT_RUNNING || state == UBSE_MEM_EXPORT_RUNNING) {
            UBSE_LOG_ERROR << "Resource is being borrowed, name=" << request.name << ", state=" << state
                           << ", importNodeId=" << request.importNodeId << ", importMemId=" << request.importMemId;
            return UBSE_ERR_CREATING;
        }
        if (state == UBSE_MEM_IMPORT_DESTROYING || state == UBSE_MEM_EXPORT_DESTROYING ||
            state == UBSE_MEM_IMPORT_DESTROYING_WAIT || state == UBSE_MEM_EXPORT_DESTROYING_WAIT) {
            UBSE_LOG_ERROR << "Resource is being returned, name=" << request.name << ", state=" << state
                           << ", importNodeId=" << request.importNodeId << ", importMemId=" << request.importMemId;
            return UBSE_ERR_DELETING;
        }
    }
    for (size_t i = 0; i < importSummary.memids.size(); ++i) {
        if (static_cast<uint64_t>(importSummary.memids[i]) == request.importMemId) {
            if (i >= exportSummary.memids.size()) {
                UBSE_LOG_ERROR << "Import memid index out of export range, name=" << request.name
                               << ", importNodeId=" << request.importNodeId << ", importMemId=" << request.importMemId
                               << ", index=" << i << ", exportMemIdsSize=" << exportSummary.memids.size();
                return UBSE_ERR_NOT_EXIST;
            }
            if (ConvertStrToUint32(exportSummary.exportNumaInfos.front().nodeId, memDesc.exportSlotId) != UBSE_OK) {
                UBSE_LOG_ERROR << "ConvertStrToUint32 failed, str=" << exportSummary.exportNumaInfos.front().nodeId
                               << ", name=" << request.name << ", importNodeId=" << request.importNodeId
                               << ", importMemId=" << request.importMemId;
                return UBSE_ERROR;
            }
            memDesc.exportMemId = exportSummary.memids[i];
            return UBSE_OK;
        }
    }
    UBSE_LOG_ERROR << "Failed to find export mem id, name=" << request.name << ", importNodeId=" << request.importNodeId
                   << ", importMemId=" << request.importMemId;
    return UBSE_ERR_NOT_EXIST;
}

uint32_t UbseMemGetMemIdByImport(const def::UbseMemIdQueryRequest& request, def::UbseExportMemDesc& memDesc)
{
    using Store = UbseGlobalLedgerSummaryStore;
    switch (static_cast<UbseMemBorrowType>(request.borrowType)) {
        case UbseMemBorrowType::FD_BORROW:
            if (UseClosGlobalSummaryQuery()) {
                return ProcessImportSummary<&Store::GetFdImportItem, &Store::GetFdExportItem>(request, memDesc);
            }
            return ProcessImportObjByPtr(FindBorrowObjPair<UbseMemFdBorrowImportObj, UbseMemFdBorrowExportObj>(
                                             request.name, request.importNodeId),
                                         request, memDesc);
        case UbseMemBorrowType::NUMA_BORROW:
            if (UseClosGlobalSummaryQuery()) {
                return ProcessImportSummary<&Store::GetNumaImportItem, &Store::GetNumaExportItem>(request, memDesc);
            }
            return ProcessImportObjByPtr(FindBorrowObjPair<UbseMemNumaBorrowImportObj, UbseMemNumaBorrowExportObj>(
                                             request.name, request.importNodeId),
                                         request, memDesc);
        case UbseMemBorrowType::SHM_ATTACH:
        case UbseMemBorrowType::SHM_BORROW: {
            if (!UseClosGlobalSummaryQuery()) {
                CascadeMasterStore store;
                return ProcessShmImport(store, request, memDesc);
            }
            GlobalMasterStore store;
            return ProcessShmImport(store, request, memDesc);
        }
        default:
            UBSE_LOG_ERROR << "Unsupported borrow type=" << static_cast<uint32_t>(request.borrowType)
                           << ",name=" << request.name << ",importNodeId=" << request.importNodeId
                           << ",importMemId=" << request.importMemId;
            return UBSE_ERROR_INVAL;
    }
    return UBSE_ERROR;
}
} // namespace ubse::mem::controller::debt
