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

#ifndef UBSE_MEM_CONTROLLER_COMMON_API_HPP
#define UBSE_MEM_CONTROLLER_COMMON_API_HPP

#include <string>

#include "ubse_common_def.h"

// 运行层级：多层共用（LocalMaster / CascadeMaster 与 Agent）
// 职责与流向：主节点向执行侧下发对象，执行侧向主节点回告执行结果。

// Borrow object send template: opCode, module code and message type come from ObjTraits.
// Definitions and explicit instantiations are in ubse_mem_controller_common_api.cpp so the log module name stays local.
namespace ubse::mem::controller {

template <class Obj>
common::def::UbseResult SendObjToExecutor(const std::string& nodeId, const Obj& borrowObj);

template <class Obj>
common::def::UbseResult ReportObjResultToMaster(const Obj& borrowObj);

} // namespace ubse::mem::controller

#endif // UBSE_MEM_CONTROLLER_COMMON_API_HPP
