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

#ifndef UBS_ENGINE_UBSE_MEM_ADDR_FORWARD_H
#define UBS_ENGINE_UBSE_MEM_ADDR_FORWARD_H

#include <string>

#include "ubse_common_def.h"
#include "ubse_mmi_def.h"

// 运行层级：多层双向转发（CascadeMaster / GlobalMaster）
// 职责与流向：CascadeMaster 向 GlobalMaster 转发请求和上报回调，GlobalMaster 向 CascadeMaster 下发对象。

namespace ubse::mem::controller {
using namespace ubse::common::def;
using ubse::adapter_plugins::mmi::UbseMemAddrBorrowExportObj;
using ubse::adapter_plugins::mmi::UbseMemAddrBorrowImportObj;
using ubse::adapter_plugins::mmi::UbseMemAddrBorrowReq;
using ubse::adapter_plugins::mmi::UbseMemOperationResp;
using ubse::adapter_plugins::mmi::UbseMemReturnReq;

// ==================== ADDR CLOS 转发语义原子 ====================
//
// 对齐 FD/NUMA 借用转发层：每个原子只负责"把某对象/请求发到给定目标角色节点"，
// 内部选定 opCode、组装 simpo、走统一的重试发送底座。
// The cascade master keeps its full local ledger; these atoms only send the object or request.

// ---- 级联主请求上转到全局主（内部解析全局主节点） ----
UbseResult ForwardAddrBorrowReqToGlobal(const UbseMemAddrBorrowReq& req);
UbseResult ForwardAddrReturnReqToGlobal(const UbseMemReturnReq& req);

// ---- 请求入口适配：级联主上转全局主并填充失败回包 ----
void CascadeMasterSendAddrBorrowReqToGlobalMaster(const UbseMemAddrBorrowReq& req, UbseMemOperationResp& resp);
void CascadeMasterSendAddrReturnReqToGlobalMaster(const UbseMemReturnReq& req, UbseMemOperationResp& resp);

// ---- 全局主下发对象到级联主（内部按 agent 节点解析级联主） ----
// 借用（expectState=EXPORT_SUCCESS/IMPORT_SUCCESS）与归还（expectState=..._DESTROYED）复用同一 opCode
UbseResult ForwardAddrExportObjToCascade(const UbseMemAddrBorrowExportObj& exportObj);
UbseResult ForwardAddrImportObjToCascade(const UbseMemAddrBorrowImportObj& importObj);

// ---- 级联主回调上报到全局主（内部解析全局主节点） ----
UbseResult ForwardAddrExportCallbackToGlobal(const UbseMemAddrBorrowExportObj& exportObj);
UbseResult ForwardAddrImportCallbackToGlobal(const UbseMemAddrBorrowImportObj& importObj);

} // namespace ubse::mem::controller

#endif // UBS_ENGINE_UBSE_MEM_ADDR_FORWARD_H
