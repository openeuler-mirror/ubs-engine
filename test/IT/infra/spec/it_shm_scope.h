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

#ifndef IT_SHM_SCOPE_H
#define IT_SHM_SCOPE_H

#include <cstdlib>
#include <string>

namespace ubse::it::infra {

/**
 * @brief 共享内存对象名的并发作用域前缀。
 *
 * 并发执行时每个场景注入 UBSE_IT_IP_SEGMENT，ItNode 与各 stub 用同一前缀
 * 命名 /dev/shm 对象，避免不同场景的同名节点共用控制块；串行时返回空串。
 */
inline std::string ShmScopePrefix()
{
    const char* segment = std::getenv("UBSE_IT_IP_SEGMENT");
    if (segment == nullptr || segment[0] == '\0') {
        return "";
    }
    return std::string("s") + segment + "_";
}

} // namespace ubse::it::infra

#endif // IT_SHM_SCOPE_H
