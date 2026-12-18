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

#ifndef UBSE_MEM_CLOS_OBJ_BUILD_HPP
#define UBSE_MEM_CLOS_OBJ_BUILD_HPP

#include "ubse_mmi_interface.h"

// 运行层级：多拓扑共用（LocalMaster / GlobalMaster）
// 职责与流向：共用 ConstructBorrowObjs 构造借用对象；仅 GlobalMaster 使用 BuildClosExportDestroyObj。

namespace ubse::mem::controller {

// Borrow starts with the import object waiting for export completion (FD/NUMA/ADDR).
template <class ImportObj, class ExportObj, class Req>
void ConstructBorrowObjs(ImportObj& importObj, ExportObj& exportObj, const Req& req)
{
    importObj.status.state = adapter_plugins::mmi::UBSE_MEM_EXPORT_RUNNING;
    importObj.status.expectState = adapter_plugins::mmi::UBSE_MEM_EXPORT_SUCCESS;
    exportObj.req = req;
    exportObj.algoResult = importObj.algoResult;
    exportObj.status.state = adapter_plugins::mmi::UBSE_MEM_EXPORT_RUNNING;
    exportObj.status.expectState = adapter_plugins::mmi::UBSE_MEM_EXPORT_SUCCESS;
}

// 借用回滚和归还都从全量导入对象构造导出卸载对象；归还请求由调用方单独填入。
template <class ExportObj, class ImportObj>
ExportObj BuildClosExportDestroyObj(const ImportObj& importObj)
{
    ExportObj exportObj{};
    exportObj.req = importObj.req;
    exportObj.algoResult = importObj.algoResult;
    exportObj.status.exportObmmInfo = importObj.exportObmmInfo;
    exportObj.status.state = adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYING;
    exportObj.status.expectState = adapter_plugins::mmi::UBSE_MEM_EXPORT_DESTROYED;
    return exportObj;
}

} // namespace ubse::mem::controller

#endif // UBSE_MEM_CLOS_OBJ_BUILD_HPP
