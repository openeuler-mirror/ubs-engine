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

#ifndef UBSE_MEM_SIMPO_TYPES_H
#define UBSE_MEM_SIMPO_TYPES_H

#include "ubse_mem_auto_serial.h"
#include "ubse_mmi_interface.h"
#include "src/framework/misc/ubse_auto_simpo.hpp"

// FD/NUMA/ADDR borrow SIMPOs use UbseAutoSimpo (field reflection in ubse_mem_auto_serial.h);
// access the payload with SetUbseMesgInfo() / GetUbseMesgInfo().
// These RPC payloads prepend mErrCode. Legacy hand-written SIMPOs did not, so peers must use the same wire version.
namespace ubse::mem::controller::message {

template <typename T>
using UbseMemSimpo = ubse::simpo::util::UbseAutoSimpo<T>;

using UbseMemFdBorrowReqSimpo = UbseMemSimpo<::ubse::adapter_plugins::mmi::UbseMemFdBorrowReq>;
using UbseMemFdBorrowReqSimpoPtr = utils::Ref<UbseMemFdBorrowReqSimpo>;

using UbseMemFdBorrowExportobjSimpo = UbseMemSimpo<::ubse::adapter_plugins::mmi::UbseMemFdBorrowExportObj>;
using UbseMemFdBorrowExportobjSimpoPtr = utils::Ref<UbseMemFdBorrowExportobjSimpo>;

using UbseMemFdBorrowImportobjSimpo = UbseMemSimpo<::ubse::adapter_plugins::mmi::UbseMemFdBorrowImportObj>;
using UbseMemFdBorrowImportobjSimpoPtr = utils::Ref<UbseMemFdBorrowImportobjSimpo>;

using UbseMemNumaBorrowReqSimpo = UbseMemSimpo<::ubse::adapter_plugins::mmi::UbseMemNumaBorrowReq>;
using UbseMemNumaBorrowReqSimpoPtr = utils::Ref<UbseMemNumaBorrowReqSimpo>;
using UbseMemNumaBorrowExportobjSimpo = UbseMemSimpo<::ubse::adapter_plugins::mmi::UbseMemNumaBorrowExportObj>;
using UbseMemNumaBorrowExportobjSimpoPtr = utils::Ref<UbseMemNumaBorrowExportobjSimpo>;
using UbseMemNumaBorrowImportobjSimpo = UbseMemSimpo<::ubse::adapter_plugins::mmi::UbseMemNumaBorrowImportObj>;
using UbseMemNumaBorrowImportobjSimpoPtr = utils::Ref<UbseMemNumaBorrowImportobjSimpo>;

using UbseMemAddrBorrowReqSimpo = UbseMemSimpo<::ubse::adapter_plugins::mmi::UbseMemAddrBorrowReq>;
using UbseMemAddrBorrowReqSimpoPtr = utils::Ref<UbseMemAddrBorrowReqSimpo>;
using UbseMemAddrBorrowExportobjSimpo = UbseMemSimpo<::ubse::adapter_plugins::mmi::UbseMemAddrBorrowExportObj>;
using UbseMemAddrBorrowExportobjSimpoPtr = utils::Ref<UbseMemAddrBorrowExportobjSimpo>;
using UbseMemAddrBorrowImportobjSimpo = UbseMemSimpo<::ubse::adapter_plugins::mmi::UbseMemAddrBorrowImportObj>;
using UbseMemAddrBorrowImportobjSimpoPtr = utils::Ref<UbseMemAddrBorrowImportobjSimpo>;

} // namespace ubse::mem::controller::message

#endif // UBSE_MEM_SIMPO_TYPES_H
