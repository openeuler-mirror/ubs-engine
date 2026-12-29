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

#include "ubse_os_util.h"

#include <cstdlib>
#include <fstream>
#include <string>

#include "ubse_error.h"

namespace ubse::utils {

namespace {
// IT 节点 sysfs 中存在的 numa（0/1），默认按 numa 0 解析借出进程
constexpr uint32_t DEFAULT_ADDR_NUMA_ID = 0;
constexpr char CTRL_DIR_ENV[] = "UBSE_IT_MOCK_CTRL_DIR";
constexpr char NUMA_ID_CTRL_FILE[] = "/addr_numa_id";

uint32_t ReadNumaIdCtrl()
{
    const char* ctrlDir = std::getenv(CTRL_DIR_ENV);
    if (ctrlDir == nullptr || ctrlDir[0] == '\0') {
        return DEFAULT_ADDR_NUMA_ID;
    }

    std::ifstream ifs(std::string(ctrlDir) + NUMA_ID_CTRL_FILE);
    if (!ifs.is_open()) {
        return DEFAULT_ADDR_NUMA_ID;
    }

    uint32_t numaId = DEFAULT_ADDR_NUMA_ID;
    if (!(ifs >> numaId)) {
        return DEFAULT_ADDR_NUMA_ID;
    }
    return numaId;
}
} // namespace

/**
 * @brief ADDR 借用按 pid 解析借出 numa 的 IT mock
 *
 * 真实实现读取 /proc/<pid>/numa_maps，IT 环境中借出进程并不存在，因此固定返回
 * 节点 numaInfos 中存在的 numaId；需要构造"numa 不存在"场景时，用例向
 * $UBSE_IT_MOCK_CTRL_DIR/addr_numa_id 写入不存在的 numaId。
 */
UbseResult UbseOsUtil::GetNumaIdByPid(const uint64_t& pid, uint32_t& numaId)
{
    (void)pid;
    numaId = ReadNumaIdCtrl();
    return UBSE_OK;
}

} // namespace ubse::utils
