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

#include "ubse_obmm_meta_restore.h"

namespace ubse::mmi {

/**
 * @brief ADDR 导出按 memId 读取导出 numa 的 IT mock
 *
 * 真实实现读取 /sys/devices/obmm/obmm_shmdev<memId>/export_info/node_mem_size，
 * IT 环境的 obmm_stub 不产生该 sysfs 目录，固定返回借出节点 numa 0。
 */
UbseResult RmObmmDevRead::GetNuma(mem_id memid, uint64_t& numa)
{
    (void)memid;
    numa = 0;
    return UBSE_OK;
}

} // namespace ubse::mmi
