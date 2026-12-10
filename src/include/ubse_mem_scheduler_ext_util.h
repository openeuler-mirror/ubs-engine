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

#ifndef UBSE_MEM_SCHEDULER_EXT_UTIL_H
#define UBSE_MEM_SCHEDULER_EXT_UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "ubse_mem_scheduler_ext.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 按 key 查找请求参数条目; 未找到返回 NULL。请求视图内 key 唯一, 命中即唯一。 */
static inline const UbseSchedExtParam* UbseSchedExtFindParam(const UbseSchedExtRequestView* request, const char* key)
{
    if (request == NULL || key == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < request->paramCount; ++i) {
        if (request->params[i].key != NULL && strcmp(request->params[i].key, key) == 0) {
            return &request->params[i];
        }
    }
    return NULL;
}

/* 类型化取值: 参数不存在、类型不符或数值非法时一律返回 0, 与合法 0 不可区分;
 * 需区分"缺失"时应先 UbseSchedExtFindParam 判空, 再按 param->type 校验类型。 */
static inline int UbseSchedExtParamToInt(const UbseSchedExtParam* param)
{
    if (param == NULL || param->type != UBSE_SCHED_EXT_PARAM_INT || param->value == NULL) {
        return 0;
    }
    return (int)strtol(param->value, NULL, 10);
}

/* 类型化取值: 参数不存在、类型不符或数值非法时一律返回 0, 与合法 0 不可区分; 语义同
 * UbseSchedExtParamToInt, 需区分"缺失"时应先 UbseSchedExtFindParam 判空。 */
static inline uint64_t UbseSchedExtParamToUint64(const UbseSchedExtParam* param)
{
    if (param == NULL || param->type != UBSE_SCHED_EXT_PARAM_UINT64 || param->value == NULL) {
        return 0;
    }
    return (uint64_t)strtoull(param->value, NULL, 10);
}

/* 类型化取值: 参数不存在、类型不符或数值非法时一律返回 false, 与合法 false 不可区分;
 * 需区分"缺失"时应先 UbseSchedExtFindParam 判空, 再按 param->type 校验类型。 */
static inline bool UbseSchedExtParamToBool(const UbseSchedExtParam* param)
{
    if (param == NULL || param->type != UBSE_SCHED_EXT_PARAM_BOOL || param->value == NULL) {
        return false;
    }
    return param->value[0] == '1';
}

/* 返回原始字符串; 类型不符返回 NULL。ubse 投影的字符串以 '\0' 结尾, 可安全按 C 串使用。 */
static inline const char* UbseSchedExtParamToStr(const UbseSchedExtParam* param)
{
    if (param == NULL || param->type != UBSE_SCHED_EXT_PARAM_STR || param->value == NULL) {
        return NULL;
    }
    return param->value;
}

/* 扁平编码切割 token: 指向原缓冲区, 零拷贝 */
typedef struct UbseSchedExtToken {
    const char* ptr;
    size_t len;
} UbseSchedExtToken;

/* 按单个分隔符切割 value[0,valueLen), 至多 cap 个 token, 返回实际数。
 * token 指向原缓冲区(零拷贝); 连续分隔符产生空 token(len==0), 与"无效字段编码为空"一致。
 * 截断语义: token 数超过 cap 时静默截断, 返回值恒为 cap, 与"恰好 cap 个"不可区分;
 * 调用方需防截断时应令 cap 取预期上限+1 并检查返回 == cap+1。空串返回 1 个空 token。
 * 用法: STR_LIST/LENDER_INFO_LIST 先按 '\n' 切记录, 记录内再按 '\t' 切字段。 */
static inline size_t UbseSchedExtSplit(const char* value, size_t valueLen, char sep, UbseSchedExtToken* tokens,
                                       size_t cap)
{
    if (value == NULL || tokens == NULL || cap == 0) {
        return 0;
    }
    size_t count = 0;
    size_t start = 0;
    for (size_t i = 0; i <= valueLen; ++i) {
        if (i == valueLen || value[i] == sep) {
            if (count < cap) {
                tokens[count].ptr = value + start;
                tokens[count].len = i - start;
                ++count;
            }
            start = i + 1;
        }
    }
    return count;
}

#ifdef __cplusplus
}
#endif
#endif // UBSE_MEM_SCHEDULER_EXT_UTIL_H
