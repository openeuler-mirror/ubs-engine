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

#ifndef UBS_ENGINE_UBSE_MEM_CONTROLLER_NUMA_API_H
#define UBS_ENGINE_UBSE_MEM_CONTROLLER_NUMA_API_H
#include "ubse_mem_controller.h"
#include "ubse_mmi_interface.h"

namespace ubse::mem::controller {
using ubse::adapter_plugins::mmi::UbseMemNumaBorrowExportObj;
using ubse::adapter_plugins::mmi::UbseMemNumaBorrowImportObj;
using ubse::adapter_plugins::mmi::UbseMemNumaBorrowReq;
using ubse::adapter_plugins::mmi::UbseMemOperationResp;
using ubse::adapter_plugins::mmi::UbseMemReturnReq;
/* *
 * Numa内存借用
 * @param req [IN] 请求参数
 * @param resp [IN/OUT] 操作结果
 * @return 0: 成功; 非0: 失败
 */
uint32_t UbseMemNumaBorrow(const UbseMemNumaBorrowReq& req, UbseMemOperationResp& resp);

/* *
 * Numa类型内存的Export对象回调
 * @param exportObj [IN] Numa类型内存的Export对象
 * @return 0: 成功; 非0: 失败
 */
uint32_t UbseMemNumaBorrowExportObjCallback(const UbseMemNumaBorrowExportObj& exportObj);

/* *
 * Numa类型内存的Import对象回调
 * @param importObj [IN] Numa类型内存的Import对象
 * @return 0: 成功; 非0: 失败
 */
uint32_t UbseMemNumaBorrowImportObjCallback(const UbseMemNumaBorrowImportObj& importObj);

uint32_t UbseMemNumaReturn(const UbseMemReturnReq& req, UbseMemOperationResp& resp,
                           const std::string& realRequestNodeId);

/* *
 * CLOS组网NUMA内存借用（全局主侧入口）
 * @param req [IN] 请求参数
 * @param resp [IN/OUT] 操作结果
 * @return 0: 成功; 非0: 失败
 */
uint32_t UbseMemNumaBorrowClos(const UbseMemNumaBorrowReq& req, UbseMemOperationResp& resp);

/* *
 * CLOS组网NUMA内存归还（全局主侧入口）
 */
uint32_t UbseMemNumaReturnClos(const UbseMemReturnReq& req, UbseMemOperationResp& resp,
                               const std::string& realRequestNodeId);

/* *
 * 级联主将NUMA借用/归还请求转发到全局主（CLOS组网）
 */
void CascadeMasterSendNumaBorrowReqToGlobalMaster(const UbseMemNumaBorrowReq& req, UbseMemOperationResp& resp);
void CascadeMasterSendNumaReturnReqToGlobalMaster(const UbseMemReturnReq& req, UbseMemOperationResp& resp);

/* *
 * 级联主接收全局主下发的NUMA导出/导入对象（级联主落全量账本后下发执行节点）
 */
uint32_t CascadeMasterHandlerGlobalNumaExportObj(const UbseMemNumaBorrowExportObj& exportObj);
uint32_t CascadeMasterHandlerGlobalNumaImportObj(const UbseMemNumaBorrowImportObj& importObj);

/* *
 * Cascade master stores the NUMA export/import result reported by the agent in the local ledger,
 * then forwards it to the global master; a failed forward restores the previous ledger object.
 */
uint32_t CascadeMasterForwardNumaExportCallback(const UbseMemNumaBorrowExportObj& exportObj);
uint32_t CascadeMasterForwardNumaImportCallback(const UbseMemNumaBorrowImportObj& importObj);

/* *
 * 全局主接收级联主上报的NUMA导出/导入结果回调（CLOS组网）
 */
uint32_t GlobalMasterHandlerNumaBorrowExportCallback(const UbseMemNumaBorrowExportObj& exportObj);
uint32_t GlobalMasterHandlerNumaBorrowImportCallback(const UbseMemNumaBorrowImportObj& importObj);

uint32_t CheckNumaResourceState(const std::string& name, const std::string& importNodeId);

uint32_t DeleteNumaExport(const UbseMemNumaBorrowExportObj& exportObj);

uint32_t AddNumaImport(const UbseMemNumaBorrowImportObj& importObj);

uint32_t AddNumaExport(const UbseMemNumaBorrowExportObj& exportObj);
} // namespace ubse::mem::controller

#endif // UBS_ENGINE_UBSE_MEM_CONTROLLER_NUMA_API_H
