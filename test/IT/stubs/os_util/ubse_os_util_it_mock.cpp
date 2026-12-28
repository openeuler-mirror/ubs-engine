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

/*
 * IT link-time mock for UbseOsUtil::GetNumaIdByPid.
 *
 * The real implementation parses /proc/<pid>/numa_maps and only recognizes qemu
 * memory mappings (/qemu...N<n>=<n>). IT scenarios have no qemu process, so the
 * real implementation always fails and ADDR borrow cannot resolve the lender numa
 * (GetLocalNumaInfoByPid -> UBSE_ERROR).
 *
 * This mock returns the numa configured by UBSE_IT_ADDR_NUMA_ID (default 0),
 * which must exist in the node numa info reported by the IT node controller mock.
 * A case can override the behaviour per node at runtime through the mock control
 * dir (UBSE_IT_MOCK_CTRL_DIR):
 *   <ctrlDir>/addr_numa_id       -> numa returned for every pid
 *   <ctrlDir>/addr_numa_fail_pid -> comma-separated pids for which the read fails,
 *                                   simulating a pid without readable numa_maps
 */

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "ubse_error.h"
#include "ubse_os_util.h"

namespace ubse::utils {

namespace {

// 读取按节点 mock 控制文件；文件不存在返回 false
bool ReadCtrlFile(const char* name, std::string& content)
{
    const char* dir = std::getenv("UBSE_IT_MOCK_CTRL_DIR");
    if (dir == nullptr || dir[0] == '\0') {
        return false;
    }
    std::ifstream ifs(std::string(dir) + "/" + name);
    if (!ifs.is_open()) {
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    content = oss.str();
    while (!content.empty() && (content.back() == '\n' || content.back() == '\r' || content.back() == ' ')) {
        content.pop_back();
    }
    return true;
}

bool ContainsToken(const std::string& list, const std::string& token)
{
    size_t pos = 0;
    while (pos < list.size()) {
        size_t comma = list.find(',', pos);
        std::string item = (comma == std::string::npos) ? list.substr(pos) : list.substr(pos, comma - pos);
        if (item == token) {
            return true;
        }
        if (comma == std::string::npos) {
            break;
        }
        pos = comma + 1;
    }
    return false;
}

} // namespace

UbseResult UbseOsUtil::GetNumaIdByPid(const uint64_t& pid, uint32_t& numaId)
{
    std::string failPids;
    if (ReadCtrlFile("addr_numa_fail_pid", failPids) && ContainsToken(failPids, std::to_string(pid))) {
        return UBSE_ERROR;
    }

    std::string numaStr;
    if (ReadCtrlFile("addr_numa_id", numaStr) && !numaStr.empty()) {
        numaId = static_cast<uint32_t>(std::strtoul(numaStr.c_str(), nullptr, 10));
        return UBSE_OK;
    }

    const char* numaEnv = std::getenv("UBSE_IT_ADDR_NUMA_ID");
    numaId = (numaEnv != nullptr && numaEnv[0] != '\0') ? static_cast<uint32_t>(std::strtoul(numaEnv, nullptr, 10)) : 0;
    return UBSE_OK;
}

} // namespace ubse::utils
