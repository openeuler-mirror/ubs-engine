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

#ifndef UBSE_MEM_ALLOCATE_RETRY_HPP
#define UBSE_MEM_ALLOCATE_RETRY_HPP

#include <chrono>
#include <thread>

#include "ubse_common_def.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_mem_controller_api_common.h"

#define MODULE_LOG_NAME "ubse"

// 运行层级：多层共用（LocalMaster / GlobalMaster 及 SHM 调度）
// 职责与流向：仅在节点对账导致调度分配失败时重试。

namespace ubse::mem::controller {

// Each attempt owns its node locks and releases them before returning, so retries sleep without holding a lock.
template <class Allocate>
UbseResult AllocateWithRetry(Allocate&& allocate)
{
    auto ret = UBSE_OK;
    for (uint32_t attempt = 1; attempt <= ALLOCATE_RETRY_TIME; ++attempt) {
        ret = allocate();
        if (ret != UBSE_SCHEDULER_ERROR_NODE_RECONCILE) {
            return ret;
        }
        if (attempt < ALLOCATE_RETRY_TIME) {
            std::this_thread::sleep_for(std::chrono::milliseconds(SLEEP_TIME));
        }
        UBSE_LOG_WARN << "retry time is " << attempt << ", no node can be lend";
    }
    return ret;
}

} // namespace ubse::mem::controller

#undef MODULE_LOG_NAME

#endif // UBSE_MEM_ALLOCATE_RETRY_HPP
