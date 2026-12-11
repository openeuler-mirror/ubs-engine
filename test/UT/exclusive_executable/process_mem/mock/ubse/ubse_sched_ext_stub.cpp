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

#include "ubse_mem_scheduler_ext.h"

// process_mem UT 不链接真实 ubse_sched_ext(其依赖 ubse_log 与 mock ubse_logger 重复定义),
// 注册接口以桩实现, 仅验证 process_mem_plugin 链接通过; 注册语义由 mem_scheduler UT 覆盖
extern "C" {
uint32_t UbseSchedExtRegisterFilter(uint16_t moduleCode, const char* name, UbseSchedExtFilterFn fn, void* ctx)
{
    (void)moduleCode;
    (void)name;
    (void)fn;
    (void)ctx;
    return UBSE_SCHED_EXT_OK;
}

uint32_t UbseSchedExtRegisterScore(uint16_t moduleCode, const char* name, double defaultWeight, UbseSchedExtScoreFn fn,
                                   void* ctx)
{
    (void)moduleCode;
    (void)name;
    (void)defaultWeight;
    (void)fn;
    (void)ctx;
    return UBSE_SCHED_EXT_OK;
}

uint32_t UbseSchedExtRegisterNumaScore(uint16_t moduleCode, const char* name, double defaultWeight,
                                       UbseSchedExtNumaScoreFn fn, void* ctx)
{
    (void)moduleCode;
    (void)name;
    (void)defaultWeight;
    (void)fn;
    (void)ctx;
    return UBSE_SCHED_EXT_OK;
}

uint32_t UbseSchedExtRegisterNumaPayload(uint16_t moduleCode, UbseSchedExtNumaPayloadFn fn, void* ctx)
{
    (void)moduleCode;
    (void)fn;
    (void)ctx;
    return UBSE_SCHED_EXT_OK;
}

uint32_t UbseSchedExtUnregisterAll(uint16_t moduleCode)
{
    (void)moduleCode;
    return UBSE_SCHED_EXT_OK;
}
} // extern "C"
