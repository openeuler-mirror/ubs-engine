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

#ifndef UBSE_MEM_OBJ_EXECUTOR_TRAITS_HPP
#define UBSE_MEM_OBJ_EXECUTOR_TRAITS_HPP

#include <atomic>
#include <string>

#include "ubse_mem_advice.h"
#include "ubse_mem_util.h"
#include "ubse_mmi_interface.h"
#include "api/ubse_mem_controller_api_common.h"
#include "src/controllers/mem/mem_decoder_utils/ubse_mem_decoder_utils.h"

namespace ubse::obj::executor::traits {
using ubse::adapter_plugins::mmi::UbseMemAddrBorrowExportObj;
using ubse::adapter_plugins::mmi::UbseMemAddrBorrowImportObj;
using ubse::adapter_plugins::mmi::UbseMemFdBorrowExportObj;
using ubse::adapter_plugins::mmi::UbseMemFdBorrowImportObj;
using ubse::adapter_plugins::mmi::UbseMemNumaBorrowExportObj;
using ubse::adapter_plugins::mmi::UbseMemNumaBorrowImportObj;
using ubse::adapter_plugins::mmi::UbseMmiInterface;
using ubse::common::def::UbseResult;
using ubse::mem::controller::MemFault;
using ubse::mem::controller::MemType;

using ubse::mem::util::GetAddrSize;

template <class Obj>
struct ImportTraits;

template <class Obj>
struct UnImportTraits;

template <class Obj>
struct ExportTraits;

template <class Obj>
struct UnExportTraits;

} // namespace ubse::obj::executor::traits

#endif // UBSE_MEM_OBJ_EXECUTOR_TRAITS_HPP
