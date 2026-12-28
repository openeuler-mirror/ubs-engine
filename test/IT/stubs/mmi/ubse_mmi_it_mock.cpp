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
 * IT link-time mock for RmObmmDevRead obmm sysfs reads.
 *
 * IT has no obmm sysfs (/sys/devices/obmm/obmm_shmdev<memid>), so all real reads fail:
 *   - GetNuma: read after obmm_export_useraddr (ObmmExportPid) to learn which numa the
 *     exported memory belongs to. Without it the whole ADDR export is rolled back, so
 *     this mock returns the numa configured by UBSE_IT_ADDR_EXPORT_NUMA (default 0).
 *   - GetNameByMemId / GetBorrowTypeByMemId: read on the unexport/unimport paths to skip
 *     memids whose obmm metadata does not belong to the resource being returned. The mock
 *     keeps the real "read fails" behaviour by default, so numa/fd/share/addr flows are
 *     unaffected; a case can make them return a controlled value through the per-node
 *     mock control dir (UBSE_IT_MOCK_CTRL_DIR):
 *       <ctrlDir>/addr_meta_name  -> GetNameByMemId returns OK with the file content
 *       <ctrlDir>/addr_meta_type  -> GetBorrowTypeByMemId returns OK with the numeric type
 *       <ctrlDir>/addr_export_numa -> GetNuma returns OK with the numeric numa
 */

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "ubse_error.h"
#include "ubse_obmm_meta_restore.h"

namespace ubse::mmi {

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

} // namespace

UbseResult RmObmmDevRead::GetNuma(mem_id, uint64_t& numa)
{
    std::string numaStr;
    if (ReadCtrlFile("addr_export_numa", numaStr) && !numaStr.empty()) {
        numa = std::strtoull(numaStr.c_str(), nullptr, 10);
        return UBSE_OK;
    }
    const char* numaEnv = std::getenv("UBSE_IT_ADDR_EXPORT_NUMA");
    numa = (numaEnv != nullptr && numaEnv[0] != '\0') ? std::strtoull(numaEnv, nullptr, 10) : 0;
    return UBSE_OK;
}

UbseResult RmObmmDevRead::GetNameByMemId(mem_id, std::string& name)
{
    std::string value;
    if (!ReadCtrlFile("addr_meta_name", value)) {
        // 与真实实现读不到 obmm customMeta 时一致：返回失败，调用方不再做名字比对
        return UBSE_ERROR_INVAL;
    }
    name = value;
    return UBSE_OK;
}

UbseResult RmObmmDevRead::GetBorrowTypeByMemId(mem_id, uint8_t& borrowType)
{
    std::string value;
    if (!ReadCtrlFile("addr_meta_type", value)) {
        return UBSE_ERROR_INVAL;
    }
    borrowType = static_cast<uint8_t>(std::strtoul(value.c_str(), nullptr, 10));
    return UBSE_OK;
}

} // namespace ubse::mmi
