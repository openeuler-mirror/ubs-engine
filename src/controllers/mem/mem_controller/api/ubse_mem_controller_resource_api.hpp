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

#ifndef UBSE_MEM_CONTROLLER_RESOURCE_API_HPP
#define UBSE_MEM_CONTROLLER_RESOURCE_API_HPP

#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_debt_info_query.h"
#include "ubse_mem_debt_ledger.h"
#include "ubse_mem_global_ledger_summary_store.h"
#include "traits/ubse_obj_traits.hpp"

// 运行层级：多层共用（GlobalMaster 专用 GlobalMasterCheckBorrowState，LocalMaster 专用 CheckResourceState）
// 职责与流向：LocalMaster 与账本对账流程共用资源状态更新和删除接口。

namespace ubse::mem::controller {

// RequireExportNumaInfo=true (FD/NUMA): an export object without exportNumaInfos is not stored.
// ADDR passes false; its export node comes from req.exportNodeId.
template <bool RequireExportNumaInfo = true, class Obj>
void UpdateResourceObjState(Obj& obj, UbseMemState state)
{
    obj.status.state = state;
    if constexpr (debt::IsExportObjTypeV<Obj> && RequireExportNumaInfo) {
        if (obj.algoResult.exportNumaInfos.empty()) {
            return;
        }
    }
    const auto& nodeId = traits::ObjTraits<Obj>::GetNodeId(obj);
    debt::UbseMemDebtLedger::GetInstance().GetDebtMap<Obj>().PutResource(nodeId, traits::ObjTraits<Obj>::GetKey(obj),
                                                                         obj);
}

template <bool RequireExportNumaInfo = true, class Obj>
void EraseResourceObj(const Obj& obj)
{
    if constexpr (debt::IsExportObjTypeV<Obj> && RequireExportNumaInfo) {
        if (obj.algoResult.exportNumaInfos.empty()) {
            return;
        }
    }
    const auto& nodeId = traits::ObjTraits<Obj>::GetNodeId(obj);
    debt::UbseMemDebtLedger::GetInstance().GetDebtMap<Obj>().RemoveResource(nodeId,
                                                                            traits::ObjTraits<Obj>::GetKey(obj));
}

template <class ImportObj, class ExportObj>
uint32_t CheckResourceState(const std::string& name, const std::string& importNodeId)
{
    auto [importObj, exportObj] = debt::FindBorrowObjPair<ImportObj, ExportObj>(name, importNodeId);
    const bool hasImport = importObj != nullptr;
    const bool hasExport = exportObj != nullptr && exportObj->status.state != UBSE_MEM_EXPORT_DESTROYED;
    if (!hasImport && !hasExport) {
        return UBSE_ERR_NOT_EXIST;
    }
    if (!hasImport) {
        return UBSE_ERR_UNIMPORT_SUCCESS;
    }
    return GetErrorCodeByObjState(*importObj, hasExport);
}

template <auto GetExport, auto GetImport>
uint32_t GlobalMasterCheckBorrowState(const std::string& name, const std::string& importNodeId)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    UbseGlobalLedgerSummaryItem exportItem{};
    UbseGlobalLedgerSummaryItem importItem{};
    const bool hasExport = (store.*GetExport)(name, importNodeId, exportItem) == UBSE_OK &&
                           exportItem.state != UBSE_MEM_EXPORT_DESTROYED;
    const bool hasImport = (store.*GetImport)(name, importNodeId, importItem) == UBSE_OK;
    if (!hasImport) {
        return hasExport ? UBSE_ERR_UNIMPORT_SUCCESS : UBSE_ERR_NOT_EXIST;
    }
    if (importItem.state == UBSE_MEM_IMPORT_DESTROYING_WAIT || importItem.state == UBSE_MEM_EXPORT_DESTROYING_WAIT) {
        return UBSE_ERR_DELETING;
    }
    return GetErrorCodeByObjState(importItem.state, hasExport);
}

template <class Obj, class Ops>
uint32_t AddResourceObj(const Obj& obj)
{
    auto copy = obj;
    if (copy.status.state == Ops::DESTROYED_STATE) {
        Ops::Erase(copy);
    } else {
        Ops::LogAdd(copy);
        Ops::UpdateState(copy, copy.status.state);
    }
    return Ops::NotifyChange(copy);
}

template <class ExportObj, class Ops>
uint32_t DeleteExportObj(const ExportObj& exportObj)
{
    auto copy = exportObj;
    copy.status.expectState = Ops::DESTROYED_STATE;
    copy.status.state = Ops::DESTROYING_STATE;
    Ops::UpdateState(copy, Ops::DESTROYING_STATE);
    Ops::LogDelete(copy);
    return Ops::SendDelete(copy);
}

} // namespace ubse::mem::controller

#endif // UBSE_MEM_CONTROLLER_RESOURCE_API_HPP
