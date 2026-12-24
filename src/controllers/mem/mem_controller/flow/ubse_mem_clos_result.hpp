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

#ifndef UBSE_MEM_CLOS_RESULT_HPP
#define UBSE_MEM_CLOS_RESULT_HPP

#include <cstdint>
#include <vector>

#include "ubse_mmi_interface.h"

// 运行层级：多拓扑共用（LocalMaster / GlobalMaster）
// 职责与流向：共用 FillImportResponse 填充导入响应；仅 GlobalMaster 用 ClosMemIdsOf 汇总摘要中的 memId。

namespace ubse::mem::controller {

template <class Results>
std::vector<uint16_t> ClosMemIdsOf(const Results& results)
{
    std::vector<uint16_t> memIds;
    memIds.reserve(results.size());
    for (const auto& result : results) {
        memIds.push_back(static_cast<uint16_t>(result.memId));
    }
    return memIds;
}

template <class ImportObj>
bool FillImportResponse(adapter_plugins::mmi::UbseMemOperationResp& resp, const ImportObj& importObj)
{
    const auto& results = importObj.status.importResults;
    if (results.empty()) {
        return false;
    }
    resp.memIdList.reserve(resp.memIdList.size() + results.size());
    for (const auto& result : results) {
        resp.memIdList.push_back(result.memId);
    }
    resp.remoteNumaId = results.front().numaId;
    return true;
}

} // namespace ubse::mem::controller

#endif // UBSE_MEM_CLOS_RESULT_HPP
