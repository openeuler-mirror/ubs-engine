/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * ubs-engine is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#ifndef UBSE_MANAGER_UBSE_MEM_GLOBAL_LEDGER_SUMMARY_H
#define UBSE_MANAGER_UBSE_MEM_GLOBAL_LEDGER_SUMMARY_H

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "ubse_mmi_def.h"
#include "ubse_mmi_interface.h"

namespace ubse::mem::controller {
using namespace ubse::adapter_plugins::mmi;

struct UbseGlobalLedgerSummaryItem {
    std::string name{};
    // Import node of FD/NUMA/ADDR summaries (key is name_importNodeId); empty for shared-memory summaries
    std::string importNodeId{};
    uint64_t requestId{0}; // CLOS 借用请求 ID，用于过滤旧轮次回调
    uint32_t blockSize{128};
    UbseMemState state{UBSE_MEM_STATE_INIT};
    std::vector<UbseMemDebtNumaInfo> exportNumaInfos{}; // 导出的numaInfos
    uint8_t usrInfo[UBSE_MAX_USR_INFO_LEN]{}; // 调用方私有数据，UBSE只负责保存，get时原样返回
    UbseUdsInfo userInfo{};                   // 导出或者导入的udsInfo
    std::vector<UbMemFaultType> faultTypes{}; // memId故障类型与memids一一对应
    std::vector<uint16_t> memids{};           // 导入或导出的memIds,单socket最多导出1024次
    int64_t importNumaId{-1};                 // NUMA导入成功后的远端numaId
    std::vector<std::string> nodelist{};      // 共享域节点ID列表
    bool shmAnonymous{false}; // true:匿名共享内存，clos模式零引用自动清理的决策依据（仅导出项有效）
    uint64_t exportPid{0};
    int dstSocket{-1};
    std::vector<adapter_plugins::mmi::UbseMemAddrInfo> exportAddrList{};
    std::string requestNodeId{}; // 归还请求节点，仅全局主内存保留，不随摘要上报
};

inline void FillSummaryMetadata(UbseGlobalLedgerSummaryItem& item, const UbseMemNumaBorrowReq& req)
{
    std::copy_n(req.usrInfo, UBSE_MAX_USR_INFO_LEN, item.usrInfo);
}

inline void FillSummaryMetadata(UbseGlobalLedgerSummaryItem& item, const UbseMemAddrBorrowReq& req)
{
    item.exportPid = req.exportPid;
    item.dstSocket = req.dstSocket;
    item.exportAddrList = req.exportAddrList;
}

inline bool IsDestroyedSummaryState(UbseMemState state)
{
    return state == UBSE_MEM_IMPORT_DESTROYED || state == UBSE_MEM_EXPORT_DESTROYED;
}

using UbseGlobalLedgerSummaryMap = std::map<std::string, UbseGlobalLedgerSummaryItem>;

// FD/NUMA/ADDR summary key: same format as the local ledger export key (name_importNodeId), globally unique
inline std::string GenerateFdSummaryKey(const std::string& name, const std::string& importNodeId)
{
    return name + "_" + importNodeId;
}

inline std::string GenerateNumaSummaryKey(const std::string& name, const std::string& importNodeId)
{
    return name + "_" + importNodeId;
}

struct UbseGlobalLedgerSummary {
    UbseGlobalLedgerSummaryMap importItems{}; // 该类型导入账本摘要
    UbseGlobalLedgerSummaryMap exportItems{}; // 该类型导出账本摘要
};

struct UbseGlobalNodeLedgerSummary {
    std::string nodeId{};                  // 当前上报的目标节点ID
    std::string sourceMasterNodeId{};      // 上报该摘要的机柜主节点ID
    UbseGlobalLedgerSummary shmSummary{};  // 共享内存账本摘要
    UbseGlobalLedgerSummary fdSummary{};   // FD内存账本摘要（全局主直写，级联主随对账上报）
    UbseGlobalLedgerSummary numaSummary{}; // NUMA内存账本摘要（全局主直写，级联主随对账上报）
    UbseGlobalLedgerSummary addrSummary{}; // ADDR内存账本摘要（全局主直写，级联主随对账上报）
};

using UbseGlobalNodeLedgerSummaryTable = std::map<std::string, UbseGlobalNodeLedgerSummary>;
} // namespace ubse::mem::controller

#endif // UBSE_MANAGER_UBSE_MEM_GLOBAL_LEDGER_SUMMARY_H
