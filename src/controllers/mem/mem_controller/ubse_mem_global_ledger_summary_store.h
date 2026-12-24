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

#ifndef UBSE_MEM_GLOBAL_LEDGER_SUMMARY_STORE_H
#define UBSE_MEM_GLOBAL_LEDGER_SUMMARY_STORE_H

#include <array>
#include <chrono>
#include <map>
#include <set>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "ubse_common_def.h"
#include "ubse_error.h"
#include "ubse_mem_global_ledger_summary.h"

namespace ubse::mem::controller {

enum class MemType : uint8_t;

struct ClosTransitionSnapshot {
    UbseMemState state{UBSE_MEM_STATE_INIT};
    uint64_t requestId{0};
    std::string requestNodeId{};
};

struct NodeFaultCleanupPlan {
    std::set<std::string> fdNumaAddrKeys;
    std::vector<std::string> shmImportNames;
    std::vector<std::string> shmExportNames;
};

struct RemovedSummaryItem {
    MemType type;
    bool isExport;
    UbseGlobalLedgerSummaryItem item;
};

struct OrphanExportKey {
    MemType type;
    std::string exportNodeId;
    std::string name;
    std::string importNodeId;
};

class UbseGlobalLedgerSummaryStore {
public:
    static UbseGlobalLedgerSummaryStore& GetInstance();

    UbseGlobalLedgerSummaryStore(const UbseGlobalLedgerSummaryStore&) = delete;
    UbseGlobalLedgerSummaryStore& operator=(const UbseGlobalLedgerSummaryStore&) = delete;
    UbseGlobalLedgerSummaryStore(UbseGlobalLedgerSummaryStore&&) = delete;
    UbseGlobalLedgerSummaryStore& operator=(UbseGlobalLedgerSummaryStore&&) = delete;

    UbseResult PutNodeSummary(const UbseGlobalNodeLedgerSummary& summary);
    bool UpdateClosTransition(MemType type, bool isExport, const std::string& nodeId, const std::string& name,
                              const std::string& importNodeId, UbseMemState state, uint64_t requestId,
                              const std::string& requestNodeId, ClosTransitionSnapshot* previous = nullptr);
    void PutNodeExportItem(const std::string& targetNodeId, const UbseGlobalLedgerSummaryItem& item);
    void PutNodeImportItem(const std::string& targetNodeId, const UbseGlobalLedgerSummaryItem& item);
    void RemoveNodeImportItem(const std::string& targetNodeId, const std::string& name);
    void RemoveAllNodeImportItems(const std::string& targetNodeId);
    void RemoveNodeExportItem(const std::string& targetNodeId, const std::string& name);
    bool UpdateNodeExportItem(const std::string& targetNodeId, const std::string& name, const UbseMemState& state);
    bool UpdateNodeImportItem(const std::string& targetNodeId, const std::string& name, const UbseMemState& state);
    bool UpdateNodeExportItemMemIds(const std::string& targetNodeId, const std::string& name,
                                    const std::vector<uint16_t>& memIds, const std::vector<UbMemFaultType>& faultTypes);
    bool UpdateNodeImportItemMemIds(const std::string& targetNodeId, const std::string& name,
                                    const std::vector<uint16_t>& memIds, const std::vector<UbMemFaultType>& faultTypes);
    UbseResult GetNodeSummary(const std::string& targetNodeId, UbseGlobalNodeLedgerSummary& summary) const;
    UbseResult GetAllNodeSummaries(UbseGlobalNodeLedgerSummaryTable& summaries) const;
    UbseResult GetExportItem(const std::string& name, UbseMemShareBorrowExportObj& exportObj) const;
    UbseResult GetImportItem(const std::string& name, const std::string importNodeId,
                             UbseMemShareBorrowImportObj& importObj) const;
    void GetAllImportItems(std::vector<std::pair<std::string, UbseGlobalLedgerSummaryItem>>& importObjs,
                           const std::string& name) const;
    bool RemoveNodeSummary(const std::string& targetNodeId);
    bool ContainsNodeSummary(const std::string& targetNodeId) const;
    bool ContainsBorrowName(const std::string& name) const;
    bool ContainsAttachName(const std::string& targetNodeId, const std::string& name) const;

    // ---- FD summary (written by the global master, refreshed by cascade master reports;
    // key is name_importNodeId) ----
    void PutNodeFdExportItem(const std::string& targetNodeId, const UbseGlobalLedgerSummaryItem& item);
    void PutNodeFdImportItem(const std::string& targetNodeId, const UbseGlobalLedgerSummaryItem& item);
    void RemoveNodeFdExportItem(const std::string& targetNodeId, const std::string& name,
                                const std::string& importNodeId);
    void RemoveNodeFdImportItem(const std::string& targetNodeId, const std::string& name,
                                const std::string& importNodeId);
    bool UpdateNodeFdExportItem(const std::string& targetNodeId, const std::string& name,
                                const std::string& importNodeId, const UbseMemState& state);
    bool UpdateNodeFdImportItem(const std::string& targetNodeId, const std::string& name,
                                const std::string& importNodeId, const UbseMemState& state);
    bool UpdateNodeFdExportSuccess(const std::string& nodeId, const std::string& name, const std::string& importNodeId,
                                   const std::vector<uint16_t>& memIds);
    bool UpdateNodeFdImportSuccess(const std::string& nodeId, const std::string& name, const std::string& importNodeId,
                                   const std::vector<uint16_t>& memIds);
    // Look up an FD export summary by (name, importNodeId); export summaries are bucketed by export node.
    UbseResult GetFdExportItem(const std::string& name, const std::string& importNodeId,
                               UbseGlobalLedgerSummaryItem& item) const;
    bool HasFdExportItem(const std::string& name, const std::string& importNodeId,
                         const std::string& exportNodeIdHint = "") const;
    UbseResult GetFdImportItem(const std::string& name, const std::string& importNodeId,
                               UbseGlobalLedgerSummaryItem& item) const;

    // ---- NUMA summary (written by the global master, refreshed by cascade master reports;
    // key is name_importNodeId) ----
    void PutNodeNumaExportItem(const std::string& targetNodeId, const UbseGlobalLedgerSummaryItem& item);
    void PutNodeNumaImportItem(const std::string& targetNodeId, const UbseGlobalLedgerSummaryItem& item);
    void RemoveNodeNumaExportItem(const std::string& targetNodeId, const std::string& name,
                                  const std::string& importNodeId);
    void RemoveNodeNumaImportItem(const std::string& targetNodeId, const std::string& name,
                                  const std::string& importNodeId);
    bool UpdateNodeNumaExportItem(const std::string& targetNodeId, const std::string& name,
                                  const std::string& importNodeId, const UbseMemState& state);
    bool UpdateNodeNumaImportItem(const std::string& targetNodeId, const std::string& name,
                                  const std::string& importNodeId, const UbseMemState& state,
                                  int64_t importNumaId = -1);
    bool UpdateNodeNumaExportSuccess(const std::string& nodeId, const std::string& name,
                                     const std::string& importNodeId, const std::vector<uint16_t>& memIds);
    bool UpdateNodeNumaImportSuccess(const std::string& nodeId, const std::string& name,
                                     const std::string& importNodeId, int64_t importNumaId,
                                     const std::vector<uint16_t>& memIds);
    UbseResult GetNumaExportItem(const std::string& name, const std::string& importNodeId,
                                 UbseGlobalLedgerSummaryItem& item) const;
    bool HasNumaExportItem(const std::string& name, const std::string& importNodeId,
                           const std::string& exportNodeIdHint = "") const;
    UbseResult GetNumaImportItem(const std::string& name, const std::string& importNodeId,
                                 UbseGlobalLedgerSummaryItem& item) const;

    // ---- ADDR summary (written by the global master, refreshed by cascade master reports;
    // key is name_importNodeId) ----
    void PutNodeAddrExportItem(const std::string& targetNodeId, const UbseGlobalLedgerSummaryItem& item);
    void PutNodeAddrImportItem(const std::string& targetNodeId, const UbseGlobalLedgerSummaryItem& item);
    void RemoveNodeAddrExportItem(const std::string& targetNodeId, const std::string& name,
                                  const std::string& importNodeId);
    void RemoveNodeAddrImportItem(const std::string& targetNodeId, const std::string& name,
                                  const std::string& importNodeId);
    bool UpdateNodeAddrExportItem(const std::string& targetNodeId, const std::string& name,
                                  const std::string& importNodeId, const UbseMemState& state);
    bool UpdateNodeAddrImportItem(const std::string& targetNodeId, const std::string& name,
                                  const std::string& importNodeId, const UbseMemState& state);
    bool UpdateNodeAddrExportSuccess(const std::string& nodeId, const std::string& name,
                                     const std::string& importNodeId, const std::vector<uint16_t>& memIds);
    bool UpdateNodeAddrImportSuccess(const std::string& nodeId, const std::string& name,
                                     const std::string& importNodeId, int64_t importNumaId,
                                     const std::vector<uint16_t>& memIds);
    UbseResult GetAddrExportItem(const std::string& name, const std::string& importNodeId,
                                 UbseGlobalLedgerSummaryItem& item) const;
    UbseResult GetAddrImportItem(const std::string& name, const std::string& importNodeId,
                                 UbseGlobalLedgerSummaryItem& item) const;

    NodeFaultCleanupPlan CollectNodeFaultCleanupPlan(const std::string& faultNodeId) const;
    std::vector<RemovedSummaryItem> RemoveFaultItemsForKey(const std::string& faultNodeId, const std::string& key);
    bool RemoveFaultShmItem(const std::string& nodeId, const std::string& name, bool isExport,
                            UbseGlobalLedgerSummaryItem& removed);
    bool IsOrphanedExport(const OrphanExportKey& candidate, uint64_t requestId) const;
    bool RemoveOrphanedExport(const OrphanExportKey& candidate, uint64_t requestId,
                              UbseGlobalLedgerSummaryItem& removed);

    void Clear();

private:
    UbseGlobalLedgerSummaryStore() = default;

    using AuthorityKeyMap = std::unordered_map<std::string, std::chrono::steady_clock::time_point>;
    using AuthorityTable = std::unordered_map<std::string, AuthorityKeyMap>;
    bool IsOrphanedExportLocked(const OrphanExportKey& candidate, uint64_t requestId) const;
    AuthorityTable& GetAuthorityTableLocked(MemType type, bool isExport);
    auto GetAuthorityTablesLocked()
    {
        return std::array{&authoritativeFdExportKeys_,   &authoritativeFdImportKeys_,   &authoritativeNumaExportKeys_,
                          &authoritativeNumaImportKeys_, &authoritativeAddrExportKeys_, &authoritativeAddrImportKeys_};
    }
    bool HasClosExportItem(const std::string& name, const std::string& importNodeId,
                           const std::string& exportNodeIdHint,
                           UbseGlobalLedgerSummary UbseGlobalNodeLedgerSummary::*ledger) const;
    void RemoveClosItem(const std::string& nodeId, const std::string& key,
                        UbseGlobalLedgerSummary UbseGlobalNodeLedgerSummary::*ledger, bool isExport,
                        AuthorityTable& table);
    UbseGlobalLedgerSummaryItem* FindClosItemLocked(MemType type, bool isExport, const std::string& nodeId,
                                                    const std::string& key);
    bool UpdateClosSuccess(MemType type, bool isExport, const std::string& nodeId, const std::string& name,
                           const std::string& importNodeId, const std::vector<uint16_t>& memIds,
                           int64_t importNumaId = -1);

    mutable std::shared_mutex mutex_{};
    UbseGlobalNodeLedgerSummaryTable summaries_{};
    AuthorityTable authoritativeFdExportKeys_{};
    AuthorityTable authoritativeFdImportKeys_{};
    AuthorityTable authoritativeNumaExportKeys_{};
    AuthorityTable authoritativeNumaImportKeys_{};
    AuthorityTable authoritativeAddrExportKeys_{};
    AuthorityTable authoritativeAddrImportKeys_{};
};
} // namespace ubse::mem::controller

#endif // UBSE_MEM_GLOBAL_LEDGER_SUMMARY_STORE_H
