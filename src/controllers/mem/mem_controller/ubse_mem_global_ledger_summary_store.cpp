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

#include "ubse_mem_global_ledger_summary_store.h"

#include <securec.h>

#include <algorithm>
#include <chrono>
#include <iterator>
#include <mutex>
#include <utility>

#include "ubse_common_def.h"
#include "ubse_logger.h"
#include "ubse_logger_module.h"
#include "ubse_mem_advice.h"
#include "ubse_mmi_def.h"
#include "ubs_error.h"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");

namespace {
struct BorrowLedger {
    MemType type;
    UbseGlobalLedgerSummary UbseGlobalNodeLedgerSummary::*field;
};
constexpr BorrowLedger BORROW_LEDGERS[] = {{MemType::FD, &UbseGlobalNodeLedgerSummary::fdSummary},
                                           {MemType::NUMA, &UbseGlobalNodeLedgerSummary::numaSummary},
                                           {MemType::ADDR, &UbseGlobalNodeLedgerSummary::addrSummary}};

bool IsFaultImport(const UbseGlobalLedgerSummaryItem& item, const std::string& faultNodeId)
{
    // Only the pre-import placeholder is safe to remove on a surviving borrower.
    return item.state == UBSE_MEM_EXPORT_RUNNING && !item.exportNumaInfos.empty() &&
           item.exportNumaInfos.front().nodeId == faultNodeId;
}

constexpr auto FD_AUTHORITY_TTL = std::chrono::hours(24);

bool SameFdSummaryItem(const UbseGlobalLedgerSummaryItem& lhs, const UbseGlobalLedgerSummaryItem& rhs)
{
    const auto sameNuma = [](const UbseMemDebtNumaInfo& a, const UbseMemDebtNumaInfo& b) {
        return a.nodeId == b.nodeId && a.socketId == b.socketId && a.numaId == b.numaId && a.size == b.size &&
               a.portId == b.portId && a.chipId == b.chipId;
    };
    const auto& a = lhs.userInfo;
    const auto& b = rhs.userInfo;
    return lhs.name == rhs.name && lhs.importNodeId == rhs.importNodeId && lhs.requestId == rhs.requestId &&
           lhs.blockSize == rhs.blockSize && lhs.state == rhs.state && lhs.memids == rhs.memids &&
           lhs.faultTypes == rhs.faultTypes && lhs.nodelist == rhs.nodelist && lhs.shmAnonymous == rhs.shmAnonymous &&
           a.uid == b.uid && a.gid == b.gid && a.pid == b.pid && a.username == b.username &&
           std::equal(std::begin(lhs.usrInfo), std::end(lhs.usrInfo), std::begin(rhs.usrInfo)) &&
           lhs.exportNumaInfos.size() == rhs.exportNumaInfos.size() &&
           std::equal(lhs.exportNumaInfos.begin(), lhs.exportNumaInfos.end(), rhs.exportNumaInfos.begin(), sameNuma);
}

bool SameNumaSummaryItem(const UbseGlobalLedgerSummaryItem& lhs, const UbseGlobalLedgerSummaryItem& rhs)
{
    return SameFdSummaryItem(lhs, rhs) && lhs.importNumaId == rhs.importNumaId;
}
void SetSummaryState(UbseGlobalLedgerSummaryItem& item, UbseMemState state)
{
    item.state = state;
    if (state == UBSE_MEM_EXPORT_SUCCESS || state == UBSE_MEM_IMPORT_SUCCESS) {
        item.requestNodeId.clear();
    }
}
} // namespace

UbseGlobalLedgerSummaryStore& UbseGlobalLedgerSummaryStore::GetInstance()
{
    static UbseGlobalLedgerSummaryStore instance;
    return instance;
}

UbseGlobalLedgerSummaryItem* UbseGlobalLedgerSummaryStore::FindClosItemLocked(MemType type, bool isExport,
                                                                              const std::string& nodeId,
                                                                              const std::string& key)
{
    auto node = summaries_.find(nodeId);
    if (node == summaries_.end()) {
        return nullptr;
    }
    UbseGlobalLedgerSummary* ledger = nullptr;
    switch (type) {
        case MemType::FD:
            ledger = &node->second.fdSummary;
            break;
        case MemType::NUMA:
            ledger = &node->second.numaSummary;
            break;
        case MemType::ADDR:
            ledger = &node->second.addrSummary;
            break;
        default:
            return nullptr;
    }
    auto& items = isExport ? ledger->exportItems : ledger->importItems;
    auto item = items.find(key);
    return item == items.end() ? nullptr : &item->second;
}

auto UbseGlobalLedgerSummaryStore::GetAuthorityTableLocked(MemType type, bool isExport) -> AuthorityTable&
{
    if (type == MemType::FD) {
        return isExport ? authoritativeFdExportKeys_ : authoritativeFdImportKeys_;
    }
    if (type == MemType::NUMA) {
        return isExport ? authoritativeNumaExportKeys_ : authoritativeNumaImportKeys_;
    }
    return isExport ? authoritativeAddrExportKeys_ : authoritativeAddrImportKeys_;
}

bool UbseGlobalLedgerSummaryStore::UpdateClosTransition(MemType type, bool isExport, const std::string& nodeId,
                                                        const std::string& name, const std::string& importNodeId,
                                                        UbseMemState state, uint64_t requestId,
                                                        const std::string& requestNodeId,
                                                        ClosTransitionSnapshot* previous)
{
    const auto key = GenerateFdSummaryKey(name, importNodeId);
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto* item = FindClosItemLocked(type, isExport, nodeId, key);
    if (item == nullptr) {
        return false;
    }
    if (previous != nullptr) {
        *previous = {item->state, item->requestId, item->requestNodeId};
    }
    item->state = state;
    item->requestId = requestId;
    item->requestNodeId = requestNodeId;
    GetAuthorityTableLocked(type, isExport)[nodeId][key] = std::chrono::steady_clock::now();
    return true;
}

bool UbseGlobalLedgerSummaryStore::UpdateClosSuccess(MemType type, bool isExport, const std::string& nodeId,
                                                     const std::string& name, const std::string& importNodeId,
                                                     const std::vector<uint16_t>& memIds, int64_t importNumaId)
{
    const auto key = GenerateFdSummaryKey(name, importNodeId);
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto* item = FindClosItemLocked(type, isExport, nodeId, key);
    if (item == nullptr) {
        return false;
    }
    item->memids = memIds;
    if (!isExport && (type == MemType::NUMA || type == MemType::ADDR) && importNumaId >= 0) {
        item->importNumaId = importNumaId;
    }
    SetSummaryState(*item, isExport ? UBSE_MEM_EXPORT_SUCCESS : UBSE_MEM_IMPORT_SUCCESS);
    GetAuthorityTableLocked(type, isExport)[nodeId][key] = std::chrono::steady_clock::now();
    return true;
}

void UbseGlobalLedgerSummaryStore::RemoveClosItem(const std::string& nodeId, const std::string& key,
                                                  UbseGlobalLedgerSummary UbseGlobalNodeLedgerSummary::*ledger,
                                                  bool isExport, AuthorityTable& table)
{
    std::unique_lock lock(mutex_);
    auto node = summaries_.find(nodeId);
    if (node == summaries_.end()) {
        return;
    }
    auto& summary = node->second.*ledger;
    (isExport ? summary.exportItems : summary.importItems).erase(key);
    table[nodeId][key] = std::chrono::steady_clock::now();
}

UbseResult UbseGlobalLedgerSummaryStore::PutNodeSummary(const UbseGlobalNodeLedgerSummary& summary)
{
    if (summary.nodeId.empty()) {
        UBSE_LOG_ERROR << "nodeId is empty";
        return UBSE_ERROR_INVAL;
    }

    std::unique_lock<std::shared_mutex> lock(mutex_);
    const auto nodeId = summary.nodeId;
    auto& storedSummary = summaries_[nodeId];
    const auto oldFdExportItems = storedSummary.fdSummary.exportItems;
    const auto oldFdImportItems = storedSummary.fdSummary.importItems;
    const auto oldNumaExportItems = storedSummary.numaSummary.exportItems;
    const auto oldNumaImportItems = storedSummary.numaSummary.importItems;
    const auto oldAddrExportItems = storedSummary.addrSummary.exportItems;
    const auto oldAddrImportItems = storedSummary.addrSummary.importItems;
    storedSummary = summary;
    // requestNodeId 及 ADDR 的 exportPid/dstSocket/exportAddrList 仅全局主内存保留、不随摘要上报，
    // 对账覆盖后回填旧值，避免权威 key 释放后这些字段被清空。
    auto restoreLocalOnlyFields = [](const auto& oldItems, auto& mergedItems) {
        for (auto& [key, item] : mergedItems) {
            const auto old = oldItems.find(key);
            if (old == oldItems.end()) {
                continue;
            }
            item.requestNodeId = old->second.requestNodeId;
            item.exportPid = old->second.exportPid;
            item.dstSocket = old->second.dstSocket;
            item.exportAddrList = old->second.exportAddrList;
        }
    };
    restoreLocalOnlyFields(oldFdExportItems, storedSummary.fdSummary.exportItems);
    restoreLocalOnlyFields(oldFdImportItems, storedSummary.fdSummary.importItems);
    restoreLocalOnlyFields(oldNumaExportItems, storedSummary.numaSummary.exportItems);
    restoreLocalOnlyFields(oldNumaImportItems, storedSummary.numaSummary.importItems);
    restoreLocalOnlyFields(oldAddrExportItems, storedSummary.addrSummary.exportItems);
    restoreLocalOnlyFields(oldAddrImportItems, storedSummary.addrSummary.importItems);
    const auto now = std::chrono::steady_clock::now();
    // Keep local mutations over stale reports; release acknowledged keys and expire old tombstones.
    auto mergeFdItems = [now](const auto& oldItems, const auto& reportedItems, auto& mergedItems, auto& keys) {
        for (auto it = keys.begin(); it != keys.end();) {
            const auto old = oldItems.find(it->first);
            const auto reported = reportedItems.find(it->first);
            if ((old == oldItems.end() && now - it->second >= FD_AUTHORITY_TTL) ||
                (old != oldItems.end() && reported != reportedItems.end() &&
                 SameFdSummaryItem(old->second, reported->second))) {
                it = keys.erase(it);
                continue;
            }
            if (old != oldItems.end()) {
                mergedItems[it->first] = old->second;
            } else {
                mergedItems.erase(it->first);
            }
            ++it;
        }
    };
    auto exportKeys = authoritativeFdExportKeys_.find(nodeId);
    if (exportKeys != authoritativeFdExportKeys_.end()) {
        mergeFdItems(oldFdExportItems, summary.fdSummary.exportItems, storedSummary.fdSummary.exportItems,
                     exportKeys->second);
        if (exportKeys->second.empty()) {
            authoritativeFdExportKeys_.erase(exportKeys);
        }
    }
    auto importKeys = authoritativeFdImportKeys_.find(nodeId);
    if (importKeys != authoritativeFdImportKeys_.end()) {
        mergeFdItems(oldFdImportItems, summary.fdSummary.importItems, storedSummary.fdSummary.importItems,
                     importKeys->second);
        if (importKeys->second.empty()) {
            authoritativeFdImportKeys_.erase(importKeys);
        }
    }
    auto mergeNumaItems = [now](const auto& oldItems, const auto& reportedItems, auto& mergedItems, auto& keys) {
        for (auto it = keys.begin(); it != keys.end();) {
            const auto old = oldItems.find(it->first);
            const auto reported = reportedItems.find(it->first);
            if ((old == oldItems.end() && now - it->second >= FD_AUTHORITY_TTL) ||
                (old != oldItems.end() && reported != reportedItems.end() &&
                 SameNumaSummaryItem(old->second, reported->second))) {
                it = keys.erase(it);
                continue;
            }
            if (old != oldItems.end()) {
                mergedItems[it->first] = old->second;
            } else {
                mergedItems.erase(it->first);
            }
            ++it;
        }
    };
    auto numaExportKeys = authoritativeNumaExportKeys_.find(nodeId);
    if (numaExportKeys != authoritativeNumaExportKeys_.end()) {
        mergeNumaItems(oldNumaExportItems, summary.numaSummary.exportItems, storedSummary.numaSummary.exportItems,
                       numaExportKeys->second);
        if (numaExportKeys->second.empty()) {
            authoritativeNumaExportKeys_.erase(numaExportKeys);
        }
    }
    auto numaImportKeys = authoritativeNumaImportKeys_.find(nodeId);
    if (numaImportKeys != authoritativeNumaImportKeys_.end()) {
        mergeNumaItems(oldNumaImportItems, summary.numaSummary.importItems, storedSummary.numaSummary.importItems,
                       numaImportKeys->second);
        if (numaImportKeys->second.empty()) {
            authoritativeNumaImportKeys_.erase(numaImportKeys);
        }
    }
    auto addrExportKeys = authoritativeAddrExportKeys_.find(nodeId);
    if (addrExportKeys != authoritativeAddrExportKeys_.end()) {
        mergeNumaItems(oldAddrExportItems, summary.addrSummary.exportItems, storedSummary.addrSummary.exportItems,
                       addrExportKeys->second);
        if (addrExportKeys->second.empty()) {
            authoritativeAddrExportKeys_.erase(addrExportKeys);
        }
    }
    auto addrImportKeys = authoritativeAddrImportKeys_.find(nodeId);
    if (addrImportKeys != authoritativeAddrImportKeys_.end()) {
        mergeNumaItems(oldAddrImportItems, summary.addrSummary.importItems, storedSummary.addrSummary.importItems,
                       addrImportKeys->second);
        if (addrImportKeys->second.empty()) {
            authoritativeAddrImportKeys_.erase(addrImportKeys);
        }
    }
    UBSE_LOG_INFO << "Stored global node ledger summary, nodeId=" << summary.nodeId
                  << ", shmImportItems=" << summary.shmSummary.importItems.size()
                  << ", shmExportItems=" << summary.shmSummary.exportItems.size()
                  << ", fdImportItems=" << summary.fdSummary.importItems.size()
                  << ", fdExportItems=" << summary.fdSummary.exportItems.size()
                  << ", numaImportItems=" << summary.numaSummary.importItems.size()
                  << ", numaExportItems=" << summary.numaSummary.exportItems.size()
                  << ", addrImportItems=" << summary.addrSummary.importItems.size()
                  << ", addrExportItems=" << summary.addrSummary.exportItems.size();
    return UBSE_OK;
}

void UbseGlobalLedgerSummaryStore::PutNodeExportItem(const std::string& targetNodeId,
                                                     const UbseGlobalLedgerSummaryItem& item)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto& summary = summaries_[targetNodeId];
    summary.nodeId = targetNodeId;
    summary.shmSummary.exportItems[item.name] = item;
}

void UbseGlobalLedgerSummaryStore::PutNodeImportItem(const std::string& targetNodeId,
                                                     const UbseGlobalLedgerSummaryItem& item)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto& summary = summaries_[targetNodeId];
    summary.nodeId = targetNodeId;
    summary.shmSummary.importItems[item.name] = item;
}

bool UbseGlobalLedgerSummaryStore::UpdateNodeExportItem(const std::string& targetNodeId, const std::string& name,
                                                        const UbseMemState& state)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto it = summaries_.find(targetNodeId);
    if (it == summaries_.end()) {
        UBSE_LOG_ERROR << "Stored global node ledger summary not found, targetNodeId=" << targetNodeId;
        return false;
    }
    if (it->second.shmSummary.exportItems.find(name) == it->second.shmSummary.exportItems.end()) {
        UBSE_LOG_ERROR << "Stored global node ledger summary export item not found, name=" << name;
        return false;
    }
    it->second.shmSummary.exportItems[name].state = state;
    return true;
}

bool UbseGlobalLedgerSummaryStore::UpdateNodeImportItem(const std::string& targetNodeId, const std::string& name,
                                                        const UbseMemState& state)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto it = summaries_.find(targetNodeId);
    if (it == summaries_.end()) {
        UBSE_LOG_ERROR << "Stored global node ledger summary not found, targetNodeId=" << targetNodeId;
        return false;
    }
    if (it->second.shmSummary.importItems.find(name) == it->second.shmSummary.importItems.end()) {
        UBSE_LOG_ERROR << "Stored global node ledger summary import item not found, name=" << name;
        return false;
    }
    it->second.shmSummary.importItems[name].state = state;
    return true;
}

bool UbseGlobalLedgerSummaryStore::UpdateNodeExportItemMemIds(const std::string& targetNodeId, const std::string& name,
                                                              const std::vector<uint16_t>& memIds,
                                                              const std::vector<UbMemFaultType>& faultTypes)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto it = summaries_.find(targetNodeId);
    if (it == summaries_.end()) {
        UBSE_LOG_ERROR << "Stored global node ledger summary not found, targetNodeId=" << targetNodeId;
        return false;
    }
    auto itemIt = it->second.shmSummary.exportItems.find(name);
    if (itemIt == it->second.shmSummary.exportItems.end()) {
        UBSE_LOG_ERROR << "Stored global node ledger summary export item not found, name=" << name;
        return false;
    }
    itemIt->second.memids = memIds;
    itemIt->second.faultTypes = faultTypes;
    return true;
}

bool UbseGlobalLedgerSummaryStore::UpdateNodeImportItemMemIds(const std::string& targetNodeId, const std::string& name,
                                                              const std::vector<uint16_t>& memIds,
                                                              const std::vector<UbMemFaultType>& faultTypes)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto it = summaries_.find(targetNodeId);
    if (it == summaries_.end()) {
        UBSE_LOG_ERROR << "Stored global node ledger summary not found, targetNodeId=" << targetNodeId;
        return false;
    }
    auto itemIt = it->second.shmSummary.importItems.find(name);
    if (itemIt == it->second.shmSummary.importItems.end()) {
        UBSE_LOG_ERROR << "Stored global node ledger summary import item not found, name=" << name;
        return false;
    }
    itemIt->second.memids = memIds;
    itemIt->second.faultTypes = faultTypes;
    return true;
}

void UbseGlobalLedgerSummaryStore::RemoveNodeExportItem(const std::string& targetNodeId, const std::string& name)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto it = summaries_.find(targetNodeId);
    if (it == summaries_.end()) {
        UBSE_LOG_WARN << "Stored global node ledger summary not found when removing export item, targetNodeId="
                      << targetNodeId;
        return;
    }
    it->second.shmSummary.exportItems.erase(name);
}

void UbseGlobalLedgerSummaryStore::RemoveNodeImportItem(const std::string& targetNodeId, const std::string& name)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto it = summaries_.find(targetNodeId);
    if (it == summaries_.end()) {
        UBSE_LOG_WARN << "Stored global node ledger summary not found when removing import item, targetNodeId="
                      << targetNodeId;
        return;
    }
    it->second.shmSummary.importItems.erase(name);
}

void UbseGlobalLedgerSummaryStore::RemoveAllNodeImportItems(const std::string& targetNodeId)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto it = summaries_.find(targetNodeId);
    if (it == summaries_.end()) {
        UBSE_LOG_WARN << "Stored global node ledger summary not found when removing all import items, targetNodeId="
                      << targetNodeId;
        return;
    }
    it->second.shmSummary.importItems.clear();
}

UbseResult UbseGlobalLedgerSummaryStore::GetNodeSummary(const std::string& targetNodeId,
                                                        UbseGlobalNodeLedgerSummary& summary) const
{
    summary = {};
    if (targetNodeId.empty()) {
        UBSE_LOG_ERROR << "targetNodeId is empty";
        return UBSE_ERROR_INVAL;
    }

    std::shared_lock<std::shared_mutex> lock(mutex_);
    const auto it = summaries_.find(targetNodeId);
    if (it == summaries_.end()) {
        UBSE_LOG_WARN << "Stored global node ledger summary not found, targetNodeId=" << targetNodeId;
        return UBSE_ERR_NODE_NOT_EXIST;
    }
    summary = it->second;
    return UBSE_OK;
}

UbseResult UbseGlobalLedgerSummaryStore::GetAllNodeSummaries(UbseGlobalNodeLedgerSummaryTable& summaries) const
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    summaries = summaries_;
    return UBSE_OK;
}

bool UbseGlobalLedgerSummaryStore::RemoveNodeSummary(const std::string& targetNodeId)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    for (auto* table : GetAuthorityTablesLocked()) {
        table->erase(targetNodeId);
    }
    return summaries_.erase(targetNodeId) > 0;
}

bool UbseGlobalLedgerSummaryStore::ContainsNodeSummary(const std::string& targetNodeId) const
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    return summaries_.find(targetNodeId) != summaries_.end();
}

bool UbseGlobalLedgerSummaryStore::ContainsBorrowName(const std::string& name) const
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    for (const auto& [_, summary] : summaries_) {
        if (summary.shmSummary.importItems.find(name) != summary.shmSummary.importItems.end() ||
            summary.shmSummary.exportItems.find(name) != summary.shmSummary.exportItems.end()) {
            return true;
        }
    }
    return false;
}

bool UbseGlobalLedgerSummaryStore::ContainsAttachName(const std::string& targetNodeId, const std::string& name) const
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    auto it = summaries_.find(targetNodeId);
    if (it == summaries_.end()) {
        return false;
    }
    auto importIt = it->second.shmSummary.importItems.find(name);
    if (importIt != it->second.shmSummary.importItems.end()) {
        UBSE_LOG_INFO << "Importobj exists, name=" << name << ", importNodeId=" << targetNodeId
                      << ", state=" << importIt->second.state;
        return true;
    }
    return false;
}

UbseResult UbseGlobalLedgerSummaryStore::GetExportItem(const std::string& name,
                                                       UbseMemShareBorrowExportObj& exportObj) const
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    for (const auto& [nodeId, summary] : summaries_) {
        auto it = summary.shmSummary.exportItems.find(name);
        if (it != summary.shmSummary.exportItems.end() && it->second.state == UBSE_MEM_EXPORT_SUCCESS) {
            exportObj.req.name = it->second.name;
            exportObj.algoResult.blockSize = it->second.blockSize;
            exportObj.algoResult.exportNumaInfos = it->second.exportNumaInfos;
            exportObj.status.state = it->second.state;
            exportObj.req.udsInfo = it->second.userInfo;
            if (memcpy_s(exportObj.req.usrInfo, UBSE_MAX_USR_INFO_LEN, it->second.usrInfo, UBSE_MAX_USR_INFO_LEN) !=
                EOK) {
                UBSE_LOG_WARN << "copy usrInfo failed when get export item, name=" << name;
            }
            exportObj.req.shmAnonymous = it->second.shmAnonymous;
            for (size_t i = 0; i < it->second.memids.size(); ++i) {
                UbseMemObmmInfo obmmInfo{};
                obmmInfo.memId = it->second.memids[i];
                if (i < it->second.faultTypes.size()) {
                    obmmInfo.memIdStatus = it->second.faultTypes[i];
                }
                exportObj.status.exportObmmInfo.push_back(obmmInfo);
            }
            for (const auto& nodeId : it->second.nodelist) {
                ubse::adapter_plugins::mmi::UbseNodeInfo nodeInfo;
                nodeInfo.nodeId = nodeId;
                exportObj.req.shmRegion.nodelist.push_back(nodeInfo);
            }
            exportObj.req.shmRegion.nodeNum = it->second.nodelist.size();
            exportObj.req.size = 0;
            for (auto& numaInfo : it->second.exportNumaInfos) {
                exportObj.req.size += numaInfo.size;
            }
            return UBSE_OK;
        }
    }
    return UBSE_ERR_NOT_EXIST;
}

UbseResult UbseGlobalLedgerSummaryStore::GetImportItem(const std::string& name, const std::string importNodeId,
                                                       UbseMemShareBorrowImportObj& importObj) const
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    auto nodeIt = summaries_.find(importNodeId);
    if (nodeIt == summaries_.end()) {
        return UBSE_ERR_NOT_EXIST;
    }
    auto it = nodeIt->second.shmSummary.importItems.find(name);
    if (it == nodeIt->second.shmSummary.importItems.end()) {
        return UBSE_ERR_NOT_EXIST;
    }
    importObj.req.name = it->second.name;
    importObj.algoResult.blockSize = it->second.blockSize;
    importObj.algoResult.exportNumaInfos = it->second.exportNumaInfos;
    importObj.status.state = it->second.state;
    importObj.importNodeId = importNodeId;
    importObj.req.udsInfo = it->second.userInfo;
    if (memcpy_s(importObj.req.usrInfo, UBSE_MAX_USR_INFO_LEN, it->second.usrInfo, UBSE_MAX_USR_INFO_LEN) != EOK) {
        UBSE_LOG_WARN << "copy usrInfo failed when get import item, name=" << name;
    }
    importObj.req.size = 0;
    for (auto& numaInfo : it->second.exportNumaInfos) {
        importObj.req.size += numaInfo.size;
    }
    for (const auto& nodeId : it->second.nodelist) {
        ubse::adapter_plugins::mmi::UbseNodeInfo nodeInfo;
        nodeInfo.nodeId = nodeId;
        importObj.req.shmRegion.nodelist.push_back(nodeInfo);
    }
    importObj.req.shmRegion.nodeNum = it->second.nodelist.size();
    for (const auto& memId : it->second.memids) {
        UbseMemImportResult importResult{};
        importResult.memId = memId;
        importObj.status.importResults.push_back(importResult);
    }
    return UBSE_OK;
}

void UbseGlobalLedgerSummaryStore::GetAllImportItems(
    std::vector<std::pair<std::string, UbseGlobalLedgerSummaryItem>>& importObjs, const std::string& name) const
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    for (const auto& [nodeId, summary] : summaries_) {
        auto it = summary.shmSummary.importItems.find(name);
        if (it != summary.shmSummary.importItems.end()) {
            importObjs.emplace_back(nodeId, it->second);
        }
    }
}

NodeFaultCleanupPlan UbseGlobalLedgerSummaryStore::CollectNodeFaultCleanupPlan(const std::string& faultNodeId) const
{
    NodeFaultCleanupPlan plan;
    std::shared_lock lock(mutex_);
    for (const auto& [nodeId, node] : summaries_) {
        for (auto ledger : BORROW_LEDGERS) {
            const auto& summary = node.*ledger.field;
            for (const auto& [key, item] : summary.importItems) {
                if (nodeId == faultNodeId || IsFaultImport(item, faultNodeId)) {
                    plan.fdNumaAddrKeys.insert(key);
                }
            }
            if (nodeId == faultNodeId) {
                for (const auto& [key, _] : summary.exportItems) {
                    plan.fdNumaAddrKeys.insert(key);
                }
            }
        }
        if (nodeId == faultNodeId) {
            for (const auto& [name, _] : node.shmSummary.importItems) {
                plan.shmImportNames.push_back(name);
            }
            for (const auto& [name, _] : node.shmSummary.exportItems) {
                plan.shmExportNames.push_back(name);
            }
        }
    }
    return plan;
}

std::vector<RemovedSummaryItem> UbseGlobalLedgerSummaryStore::RemoveFaultItemsForKey(const std::string& faultNodeId,
                                                                                     const std::string& key)
{
    std::vector<RemovedSummaryItem> removed;
    std::unique_lock lock(mutex_);
    for (auto& [nodeId, node] : summaries_) {
        for (auto [type, field] : BORROW_LEDGERS) {
            auto remove = [&](auto& items, bool isExport) {
                auto it = items.find(key);
                if (it == items.end() || (nodeId != faultNodeId && !IsFaultImport(it->second, faultNodeId))) {
                    return;
                }
                removed.push_back({type, isExport, std::move(it->second)});
                items.erase(it);
                GetAuthorityTableLocked(type, isExport)[nodeId][key] = std::chrono::steady_clock::now();
            };
            remove((node.*field).importItems, false);
            if (nodeId == faultNodeId) {
                remove((node.*field).exportItems, true);
            }
        }
    }
    return removed;
}

bool UbseGlobalLedgerSummaryStore::RemoveFaultShmItem(const std::string& nodeId, const std::string& name, bool isExport,
                                                      UbseGlobalLedgerSummaryItem& removed)
{
    std::unique_lock lock(mutex_);
    auto node = summaries_.find(nodeId);
    if (node == summaries_.end()) {
        return false;
    }
    auto& shm = node->second.shmSummary;
    auto& items = isExport ? shm.exportItems : shm.importItems;
    auto it = items.find(name);
    if (it == items.end()) {
        return false;
    }
    removed = std::move(it->second);
    if (!isExport) {
        removed.importNodeId = nodeId;
    }
    items.erase(it);
    return true;
}

bool UbseGlobalLedgerSummaryStore::IsOrphanedExportLocked(const OrphanExportKey& candidate, uint64_t requestId) const
{
    auto exporter = summaries_.find(candidate.exportNodeId);
    if (exporter == summaries_.end()) {
        return false;
    }
    auto importer = summaries_.find(candidate.importNodeId);
    auto key = GenerateFdSummaryKey(candidate.name, candidate.importNodeId);
    for (auto [type, field] : BORROW_LEDGERS) {
        if (type != candidate.type) {
            continue;
        }
        const auto& exports = (exporter->second.*field).exportItems;
        auto it = exports.find(key);
        return it != exports.end() && it->second.state == UBSE_MEM_EXPORT_SUCCESS &&
               it->second.requestId == requestId &&
               (importer == summaries_.end() || !(importer->second.*field).importItems.count(key));
    }
    return false;
}

bool UbseGlobalLedgerSummaryStore::IsOrphanedExport(const OrphanExportKey& candidate, uint64_t requestId) const
{
    std::shared_lock lock(mutex_);
    return IsOrphanedExportLocked(candidate, requestId);
}

bool UbseGlobalLedgerSummaryStore::RemoveOrphanedExport(const OrphanExportKey& candidate, uint64_t requestId,
                                                        UbseGlobalLedgerSummaryItem& removed)
{
    std::unique_lock lock(mutex_);
    if (!IsOrphanedExportLocked(candidate, requestId)) {
        return false;
    }
    const auto key = GenerateFdSummaryKey(candidate.name, candidate.importNodeId);
    for (auto [type, field] : BORROW_LEDGERS) {
        if (type == candidate.type) {
            auto& exports = (summaries_.at(candidate.exportNodeId).*field).exportItems;
            removed = std::move(exports.at(key));
            exports.erase(key);
            GetAuthorityTableLocked(type, true)[candidate.exportNodeId][key] = std::chrono::steady_clock::now();
            break;
        }
    }
    return true;
}

void UbseGlobalLedgerSummaryStore::Clear()
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    summaries_.clear();
    for (auto* table : GetAuthorityTablesLocked()) {
        table->clear();
    }
}

// ==================== FD summary (global master writes, cascade masters report) ====================

void UbseGlobalLedgerSummaryStore::PutNodeFdExportItem(const std::string& targetNodeId,
                                                       const UbseGlobalLedgerSummaryItem& item)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto& summary = summaries_[targetNodeId];
    summary.nodeId = targetNodeId;
    const auto key = GenerateFdSummaryKey(item.name, item.importNodeId);
    summary.fdSummary.exportItems[key] = item;
    GetAuthorityTableLocked(MemType::FD, true)[targetNodeId][key] = std::chrono::steady_clock::now();
}

void UbseGlobalLedgerSummaryStore::PutNodeFdImportItem(const std::string& targetNodeId,
                                                       const UbseGlobalLedgerSummaryItem& item)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto& summary = summaries_[targetNodeId];
    summary.nodeId = targetNodeId;
    const auto key = GenerateFdSummaryKey(item.name, item.importNodeId);
    summary.fdSummary.importItems[key] = item;
    GetAuthorityTableLocked(MemType::FD, false)[targetNodeId][key] = std::chrono::steady_clock::now();
}

void UbseGlobalLedgerSummaryStore::RemoveNodeFdExportItem(const std::string& targetNodeId, const std::string& name,
                                                          const std::string& importNodeId)
{
    RemoveClosItem(targetNodeId, GenerateFdSummaryKey(name, importNodeId), &UbseGlobalNodeLedgerSummary::fdSummary,
                   true, authoritativeFdExportKeys_);
}

void UbseGlobalLedgerSummaryStore::RemoveNodeFdImportItem(const std::string& targetNodeId, const std::string& name,
                                                          const std::string& importNodeId)
{
    RemoveClosItem(targetNodeId, GenerateFdSummaryKey(name, importNodeId), &UbseGlobalNodeLedgerSummary::fdSummary,
                   false, authoritativeFdImportKeys_);
}

bool UbseGlobalLedgerSummaryStore::UpdateNodeFdExportItem(const std::string& targetNodeId, const std::string& name,
                                                          const std::string& importNodeId, const UbseMemState& state)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto it = summaries_.find(targetNodeId);
    if (it == summaries_.end()) {
        UBSE_LOG_ERROR << "node summary not found, targetNodeId=" << targetNodeId;
        return false;
    }
    auto& exportItems = it->second.fdSummary.exportItems;
    auto itemIt = exportItems.find(GenerateFdSummaryKey(name, importNodeId));
    if (itemIt == exportItems.end()) {
        UBSE_LOG_ERROR << "fd export item not found, targetNodeId=" << targetNodeId << ", name=" << name
                       << ", importNodeId=" << importNodeId;
        return false;
    }
    SetSummaryState(itemIt->second, state);
    GetAuthorityTableLocked(MemType::FD, true)[targetNodeId][itemIt->first] = std::chrono::steady_clock::now();
    return true;
}

bool UbseGlobalLedgerSummaryStore::UpdateNodeFdImportItem(const std::string& targetNodeId, const std::string& name,
                                                          const std::string& importNodeId, const UbseMemState& state)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto it = summaries_.find(targetNodeId);
    if (it == summaries_.end()) {
        UBSE_LOG_ERROR << "node summary not found, targetNodeId=" << targetNodeId;
        return false;
    }
    auto& importItems = it->second.fdSummary.importItems;
    auto itemIt = importItems.find(GenerateFdSummaryKey(name, importNodeId));
    if (itemIt == importItems.end()) {
        UBSE_LOG_ERROR << "fd import item not found, targetNodeId=" << targetNodeId << ", name=" << name
                       << ", importNodeId=" << importNodeId;
        return false;
    }
    SetSummaryState(itemIt->second, state);
    GetAuthorityTableLocked(MemType::FD, false)[targetNodeId][itemIt->first] = std::chrono::steady_clock::now();
    return true;
}

bool UbseGlobalLedgerSummaryStore::UpdateNodeFdExportSuccess(const std::string& nodeId, const std::string& name,
                                                             const std::string& importNodeId,
                                                             const std::vector<uint16_t>& memIds)
{
    return UpdateClosSuccess(MemType::FD, true, nodeId, name, importNodeId, memIds);
}

bool UbseGlobalLedgerSummaryStore::UpdateNodeFdImportSuccess(const std::string& nodeId, const std::string& name,
                                                             const std::string& importNodeId,
                                                             const std::vector<uint16_t>& memIds)
{
    return UpdateClosSuccess(MemType::FD, false, nodeId, name, importNodeId, memIds);
}

UbseResult UbseGlobalLedgerSummaryStore::GetFdExportItem(const std::string& name, const std::string& importNodeId,
                                                         UbseGlobalLedgerSummaryItem& item) const
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    const auto key = GenerateFdSummaryKey(name, importNodeId);
    for (const auto& [_, summary] : summaries_) {
        auto it = summary.fdSummary.exportItems.find(key);
        if (it != summary.fdSummary.exportItems.end()) {
            item = it->second;
            return UBSE_OK;
        }
    }
    return UBSE_ERR_NOT_EXIST;
}

bool UbseGlobalLedgerSummaryStore::HasClosExportItem(const std::string& name, const std::string& importNodeId,
                                                     const std::string& exportNodeIdHint,
                                                     UbseGlobalLedgerSummary UbseGlobalNodeLedgerSummary::*ledger) const
{
    const auto hasItem = [&](const UbseGlobalNodeLedgerSummary& summary) {
        const auto& items = (summary.*ledger).exportItems;
        // Match name_importNodeId in the ordered map without allocating a composite key.
        for (auto it = items.lower_bound(name); it != items.end(); ++it) {
            const auto& key = it->first;
            if (key.compare(0, name.size(), name) != 0) {
                break;
            }
            if (key.size() > name.size() && key[name.size()] == '_' &&
                key.compare(name.size() + 1, std::string::npos, importNodeId) == 0) {
                return true;
            }
        }
        return false;
    };
    std::shared_lock<std::shared_mutex> lock(mutex_);
    const auto hinted = exportNodeIdHint.empty() ? summaries_.end() : summaries_.find(exportNodeIdHint);
    if (hinted != summaries_.end() && hasItem(hinted->second)) {
        return true;
    }
    for (auto it = summaries_.begin(); it != summaries_.end(); ++it) {
        if (it != hinted && hasItem(it->second)) {
            return true;
        }
    }
    return false;
}

bool UbseGlobalLedgerSummaryStore::HasFdExportItem(const std::string& name, const std::string& importNodeId,
                                                   const std::string& exportNodeIdHint) const
{
    return HasClosExportItem(name, importNodeId, exportNodeIdHint, &UbseGlobalNodeLedgerSummary::fdSummary);
}

UbseResult UbseGlobalLedgerSummaryStore::GetFdImportItem(const std::string& name, const std::string& importNodeId,
                                                         UbseGlobalLedgerSummaryItem& item) const
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    auto nodeIt = summaries_.find(importNodeId);
    if (nodeIt == summaries_.end()) {
        return UBSE_ERR_NOT_EXIST;
    }
    auto it = nodeIt->second.fdSummary.importItems.find(GenerateFdSummaryKey(name, importNodeId));
    if (it == nodeIt->second.fdSummary.importItems.end()) {
        return UBSE_ERR_NOT_EXIST;
    }
    item = it->second;
    return UBSE_OK;
}

// ==================== NUMA summary (global master writes, cascade masters report) ====================

void UbseGlobalLedgerSummaryStore::PutNodeNumaExportItem(const std::string& targetNodeId,
                                                         const UbseGlobalLedgerSummaryItem& item)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto& summary = summaries_[targetNodeId];
    summary.nodeId = targetNodeId;
    const auto key = GenerateFdSummaryKey(item.name, item.importNodeId);
    summary.numaSummary.exportItems[key] = item;
    GetAuthorityTableLocked(MemType::NUMA, true)[targetNodeId][key] = std::chrono::steady_clock::now();
}

void UbseGlobalLedgerSummaryStore::PutNodeNumaImportItem(const std::string& targetNodeId,
                                                         const UbseGlobalLedgerSummaryItem& item)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto& summary = summaries_[targetNodeId];
    summary.nodeId = targetNodeId;
    const auto key = GenerateFdSummaryKey(item.name, item.importNodeId);
    summary.numaSummary.importItems[key] = item;
    GetAuthorityTableLocked(MemType::NUMA, false)[targetNodeId][key] = std::chrono::steady_clock::now();
}

void UbseGlobalLedgerSummaryStore::RemoveNodeNumaExportItem(const std::string& targetNodeId, const std::string& name,
                                                            const std::string& importNodeId)
{
    RemoveClosItem(targetNodeId, GenerateFdSummaryKey(name, importNodeId), &UbseGlobalNodeLedgerSummary::numaSummary,
                   true, authoritativeNumaExportKeys_);
}

void UbseGlobalLedgerSummaryStore::RemoveNodeNumaImportItem(const std::string& targetNodeId, const std::string& name,
                                                            const std::string& importNodeId)
{
    RemoveClosItem(targetNodeId, GenerateFdSummaryKey(name, importNodeId), &UbseGlobalNodeLedgerSummary::numaSummary,
                   false, authoritativeNumaImportKeys_);
}

bool UbseGlobalLedgerSummaryStore::UpdateNodeNumaExportItem(const std::string& targetNodeId, const std::string& name,
                                                            const std::string& importNodeId, const UbseMemState& state)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto it = summaries_.find(targetNodeId);
    if (it == summaries_.end()) {
        UBSE_LOG_ERROR << "node summary not found, targetNodeId=" << targetNodeId;
        return false;
    }
    auto& exportItems = it->second.numaSummary.exportItems;
    auto itemIt = exportItems.find(GenerateFdSummaryKey(name, importNodeId));
    if (itemIt == exportItems.end()) {
        UBSE_LOG_ERROR << "numa export item not found, targetNodeId=" << targetNodeId << ", name=" << name
                       << ", importNodeId=" << importNodeId;
        return false;
    }
    SetSummaryState(itemIt->second, state);
    GetAuthorityTableLocked(MemType::NUMA, true)[targetNodeId][itemIt->first] = std::chrono::steady_clock::now();
    return true;
}

bool UbseGlobalLedgerSummaryStore::UpdateNodeNumaImportItem(const std::string& targetNodeId, const std::string& name,
                                                            const std::string& importNodeId, const UbseMemState& state,
                                                            int64_t importNumaId)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto it = summaries_.find(targetNodeId);
    if (it == summaries_.end()) {
        UBSE_LOG_ERROR << "node summary not found, targetNodeId=" << targetNodeId;
        return false;
    }
    auto& importItems = it->second.numaSummary.importItems;
    auto itemIt = importItems.find(GenerateFdSummaryKey(name, importNodeId));
    if (itemIt == importItems.end()) {
        UBSE_LOG_ERROR << "numa import item not found, targetNodeId=" << targetNodeId << ", name=" << name
                       << ", importNodeId=" << importNodeId;
        return false;
    }
    SetSummaryState(itemIt->second, state);
    if (importNumaId >= 0) {
        itemIt->second.importNumaId = importNumaId;
    }
    GetAuthorityTableLocked(MemType::NUMA, false)[targetNodeId][itemIt->first] = std::chrono::steady_clock::now();
    return true;
}

bool UbseGlobalLedgerSummaryStore::UpdateNodeNumaExportSuccess(const std::string& nodeId, const std::string& name,
                                                               const std::string& importNodeId,
                                                               const std::vector<uint16_t>& memIds)
{
    return UpdateClosSuccess(MemType::NUMA, true, nodeId, name, importNodeId, memIds);
}

bool UbseGlobalLedgerSummaryStore::UpdateNodeNumaImportSuccess(const std::string& nodeId, const std::string& name,
                                                               const std::string& importNodeId, int64_t importNumaId,
                                                               const std::vector<uint16_t>& memIds)
{
    return UpdateClosSuccess(MemType::NUMA, false, nodeId, name, importNodeId, memIds, importNumaId);
}

UbseResult UbseGlobalLedgerSummaryStore::GetNumaExportItem(const std::string& name, const std::string& importNodeId,
                                                           UbseGlobalLedgerSummaryItem& item) const
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    const auto key = GenerateFdSummaryKey(name, importNodeId);
    for (const auto& [_, summary] : summaries_) {
        auto it = summary.numaSummary.exportItems.find(key);
        if (it != summary.numaSummary.exportItems.end()) {
            item = it->second;
            return UBSE_OK;
        }
    }
    return UBSE_ERR_NOT_EXIST;
}

bool UbseGlobalLedgerSummaryStore::HasNumaExportItem(const std::string& name, const std::string& importNodeId,
                                                     const std::string& exportNodeIdHint) const
{
    return HasClosExportItem(name, importNodeId, exportNodeIdHint, &UbseGlobalNodeLedgerSummary::numaSummary);
}

UbseResult UbseGlobalLedgerSummaryStore::GetNumaImportItem(const std::string& name, const std::string& importNodeId,
                                                           UbseGlobalLedgerSummaryItem& item) const
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    auto nodeIt = summaries_.find(importNodeId);
    if (nodeIt == summaries_.end()) {
        return UBSE_ERR_NOT_EXIST;
    }
    auto it = nodeIt->second.numaSummary.importItems.find(GenerateFdSummaryKey(name, importNodeId));
    if (it == nodeIt->second.numaSummary.importItems.end()) {
        return UBSE_ERR_NOT_EXIST;
    }
    item = it->second;
    return UBSE_OK;
}

// ==================== ADDR summary (global master writes, cascade masters report) ====================

void UbseGlobalLedgerSummaryStore::PutNodeAddrExportItem(const std::string& targetNodeId,
                                                         const UbseGlobalLedgerSummaryItem& item)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto& summary = summaries_[targetNodeId];
    summary.nodeId = targetNodeId;
    const auto key = GenerateFdSummaryKey(item.name, item.importNodeId);
    summary.addrSummary.exportItems[key] = item;
    GetAuthorityTableLocked(MemType::ADDR, true)[targetNodeId][key] = std::chrono::steady_clock::now();
}

void UbseGlobalLedgerSummaryStore::PutNodeAddrImportItem(const std::string& targetNodeId,
                                                         const UbseGlobalLedgerSummaryItem& item)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto& summary = summaries_[targetNodeId];
    summary.nodeId = targetNodeId;
    const auto key = GenerateFdSummaryKey(item.name, item.importNodeId);
    summary.addrSummary.importItems[key] = item;
    GetAuthorityTableLocked(MemType::ADDR, false)[targetNodeId][key] = std::chrono::steady_clock::now();
}

void UbseGlobalLedgerSummaryStore::RemoveNodeAddrExportItem(const std::string& targetNodeId, const std::string& name,
                                                            const std::string& importNodeId)
{
    RemoveClosItem(targetNodeId, GenerateFdSummaryKey(name, importNodeId), &UbseGlobalNodeLedgerSummary::addrSummary,
                   true, authoritativeAddrExportKeys_);
}

void UbseGlobalLedgerSummaryStore::RemoveNodeAddrImportItem(const std::string& targetNodeId, const std::string& name,
                                                            const std::string& importNodeId)
{
    RemoveClosItem(targetNodeId, GenerateFdSummaryKey(name, importNodeId), &UbseGlobalNodeLedgerSummary::addrSummary,
                   false, authoritativeAddrImportKeys_);
}

bool UbseGlobalLedgerSummaryStore::UpdateNodeAddrExportItem(const std::string& targetNodeId, const std::string& name,
                                                            const std::string& importNodeId, const UbseMemState& state)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto it = summaries_.find(targetNodeId);
    if (it == summaries_.end()) {
        UBSE_LOG_ERROR << "node summary not found, targetNodeId=" << targetNodeId;
        return false;
    }
    auto& exportItems = it->second.addrSummary.exportItems;
    auto itemIt = exportItems.find(GenerateFdSummaryKey(name, importNodeId));
    if (itemIt == exportItems.end()) {
        UBSE_LOG_ERROR << "addr export item not found, targetNodeId=" << targetNodeId << ", name=" << name
                       << ", importNodeId=" << importNodeId;
        return false;
    }
    SetSummaryState(itemIt->second, state);
    GetAuthorityTableLocked(MemType::ADDR, true)[targetNodeId][itemIt->first] = std::chrono::steady_clock::now();
    return true;
}

bool UbseGlobalLedgerSummaryStore::UpdateNodeAddrImportItem(const std::string& targetNodeId, const std::string& name,
                                                            const std::string& importNodeId, const UbseMemState& state)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto it = summaries_.find(targetNodeId);
    if (it == summaries_.end()) {
        UBSE_LOG_ERROR << "node summary not found, targetNodeId=" << targetNodeId;
        return false;
    }
    auto& importItems = it->second.addrSummary.importItems;
    auto itemIt = importItems.find(GenerateFdSummaryKey(name, importNodeId));
    if (itemIt == importItems.end()) {
        UBSE_LOG_ERROR << "addr import item not found, targetNodeId=" << targetNodeId << ", name=" << name
                       << ", importNodeId=" << importNodeId;
        return false;
    }
    SetSummaryState(itemIt->second, state);
    GetAuthorityTableLocked(MemType::ADDR, false)[targetNodeId][itemIt->first] = std::chrono::steady_clock::now();
    return true;
}

bool UbseGlobalLedgerSummaryStore::UpdateNodeAddrExportSuccess(const std::string& nodeId, const std::string& name,
                                                               const std::string& importNodeId,
                                                               const std::vector<uint16_t>& memIds)
{
    return UpdateClosSuccess(MemType::ADDR, true, nodeId, name, importNodeId, memIds);
}

bool UbseGlobalLedgerSummaryStore::UpdateNodeAddrImportSuccess(const std::string& nodeId, const std::string& name,
                                                               const std::string& importNodeId, int64_t importNumaId,
                                                               const std::vector<uint16_t>& memIds)
{
    return UpdateClosSuccess(MemType::ADDR, false, nodeId, name, importNodeId, memIds, importNumaId);
}

UbseResult UbseGlobalLedgerSummaryStore::GetAddrExportItem(const std::string& name, const std::string& importNodeId,
                                                           UbseGlobalLedgerSummaryItem& item) const
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    const auto key = GenerateFdSummaryKey(name, importNodeId);
    for (const auto& [_, summary] : summaries_) {
        auto it = summary.addrSummary.exportItems.find(key);
        if (it != summary.addrSummary.exportItems.end()) {
            item = it->second;
            return UBSE_OK;
        }
    }
    return UBSE_ERR_NOT_EXIST;
}

UbseResult UbseGlobalLedgerSummaryStore::GetAddrImportItem(const std::string& name, const std::string& importNodeId,
                                                           UbseGlobalLedgerSummaryItem& item) const
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    auto nodeIt = summaries_.find(importNodeId);
    if (nodeIt == summaries_.end()) {
        return UBSE_ERR_NOT_EXIST;
    }
    auto it = nodeIt->second.addrSummary.importItems.find(GenerateFdSummaryKey(name, importNodeId));
    if (it == nodeIt->second.addrSummary.importItems.end()) {
        return UBSE_ERR_NOT_EXIST;
    }
    item = it->second;
    return UBSE_OK;
}
} // namespace ubse::mem::controller
