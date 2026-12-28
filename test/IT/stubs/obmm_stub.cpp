/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * ubs-engine is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

/**
 * @file obmm_stub.cpp
 * @brief Stub implementation of OBMM kernel module library for IT testing.
 *
 * This shared library replaces libobmm.so.1 when running IT tests.
 * It simulates OBMM export/import/unexport/unimport operations using
 * environment variables for 3-layer configuration:
 *   - UBSE_OBMM_STUB_FAIL: comma-separated operations that should fail
 *   - UBSE_OBMM_STUB_DELAY_MS: delay in milliseconds for all operations
 *
 * Failure injection can also be switched at runtime per node through the mock
 * control dir (UBSE_IT_MOCK_CTRL_DIR, handed out by the IT node process manager):
 *   - <ctrlDir>/obmm_fail: comma-separated operations that should fail; when the
 *     file exists its content wins over UBSE_OBMM_STUB_FAIL, so a case can turn
 *     injection on/off without restarting the node
 *   - <ctrlDir>/obmm_stats: counters and alive record counts written by the stub
 *     after every operation, used by IT to assert "no residue after rollback"
 *
 * mem_id generation uses an atomic counter starting from 1000.
 * Export/import records are tracked in a static map for consistency.
 */

#include <errno.h>
#include <unistd.h>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

#ifndef UBSE_EID_LENGTH
#define UBSE_EID_LENGTH 16
#endif

#ifndef OBMM_MAX_LOCAL_NUMA_NODES
#define OBMM_MAX_LOCAL_NUMA_NODES 16
#endif

struct obmm_mem_desc {
    uint64_t addr;
    uint64_t length;
    uint8_t seid[UBSE_EID_LENGTH];
    uint8_t deid[UBSE_EID_LENGTH];
    uint32_t tokenid;
    uint32_t scna;
    uint32_t dcna;
    uint16_t priv_len;
    uint8_t priv[];
} __attribute__((aligned(8)));

struct obmm_preimport_info {
    uint64_t pa;
    uint64_t length;
    int base_dist;
    int numa_id;
    uint8_t seid[UBSE_EID_LENGTH];
    uint8_t deid[UBSE_EID_LENGTH];
    uint32_t scna;
    uint32_t dcna;
    uint16_t priv_len;
    uint8_t priv[];
};

using mem_id = uint64_t;

static std::atomic<uint64_t> g_next_mem_id{1000};
static std::mutex g_records_mutex;
static std::map<mem_id, obmm_mem_desc*> g_export_records;
static std::map<mem_id, int> g_import_numa_records;

// 操作计数与存活记录数，g_records_mutex 保护
struct ObmmStats {
    uint64_t exportOk{0};
    uint64_t exportFail{0};
    uint64_t importOk{0};
    uint64_t importFail{0};
    uint64_t unexportOk{0};
    uint64_t unexportFail{0};
    uint64_t unimportOk{0};
    uint64_t unimportFail{0};
};
static ObmmStats g_stats;

static std::string ctrl_dir()
{
    const char* dir = getenv("UBSE_IT_MOCK_CTRL_DIR");
    return (dir != nullptr) ? std::string(dir) : std::string();
}

// 读取控制文件内容；文件不存在返回 false
static bool read_ctrl_file(const char* name, std::string& content)
{
    const std::string dir = ctrl_dir();
    if (dir.empty()) {
        return false;
    }
    std::ifstream ifs(dir + "/" + name);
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

static bool contains_token(const std::string& list, const std::string& token)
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

static bool should_fail(const char* operation)
{
    std::string list;
    if (read_ctrl_file("obmm_fail", list)) {
        // 控制文件存在时以文件为准，用例可在运行期按节点开关失败注入
        return contains_token(list, operation);
    }

    const char* fail_list = getenv("UBSE_OBMM_STUB_FAIL");
    if (fail_list == nullptr || fail_list[0] == '\0') {
        return false;
    }
    return contains_token(std::string(fail_list), operation);
}

// 计数与存活记录写入 <ctrlDir>/obmm_stats，供 IT 断言回滚后无残留
static void write_stats_locked()
{
    const std::string dir = ctrl_dir();
    if (dir.empty()) {
        return;
    }
    const std::string path = dir + "/obmm_stats";
    const std::string tmp_path = path + ".tmp";
    std::ostringstream oss;
    oss << "export_ok=" << g_stats.exportOk << "\n"
        << "export_fail=" << g_stats.exportFail << "\n"
        << "import_ok=" << g_stats.importOk << "\n"
        << "import_fail=" << g_stats.importFail << "\n"
        << "unexport_ok=" << g_stats.unexportOk << "\n"
        << "unexport_fail=" << g_stats.unexportFail << "\n"
        << "unimport_ok=" << g_stats.unimportOk << "\n"
        << "unimport_fail=" << g_stats.unimportFail << "\n"
        << "export_alive=" << g_export_records.size() << "\n"
        << "import_alive=" << g_import_numa_records.size() << "\n";
    std::ofstream ofs(tmp_path, std::ios::out | std::ios::trunc);
    if (!ofs.is_open()) {
        return;
    }
    ofs << oss.str();
    ofs.close();
    // 先写临时文件再 rename，避免 IT 侧读到半截内容
    std::rename(tmp_path.c_str(), path.c_str());
}

static void apply_delay()
{
    const char* delay_str = getenv("UBSE_OBMM_STUB_DELAY_MS");
    if (delay_str != nullptr && delay_str[0] != '\0') {
        int delay_ms = atoi(delay_str);
        if (delay_ms > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
        }
    }
}

extern "C" {

mem_id obmm_export(const size_t length[OBMM_MAX_LOCAL_NUMA_NODES], unsigned long flags, struct obmm_mem_desc* desc)
{
    apply_delay();
    if (should_fail("export")) {
        // 调用方按 ret && errno != ENOENT 判定失败，必须给出非 ENOENT 的 errno
        errno = EIO;
        std::lock_guard<std::mutex> lock(g_records_mutex);
        g_stats.exportFail++;
        write_stats_locked();
        return 0;
    }

    mem_id id = g_next_mem_id.fetch_add(1);

    if (desc != nullptr) {
        desc->addr = id;
        desc->length = 0;
        for (size_t i = 0; i < OBMM_MAX_LOCAL_NUMA_NODES; ++i) {
            desc->length += length[i];
        }
        desc->tokenid = static_cast<uint32_t>(id);
        desc->scna = 0;
        desc->dcna = 0;
        memset(desc->seid, 0, UBSE_EID_LENGTH);
        memset(desc->deid, 0, UBSE_EID_LENGTH);
        desc->priv_len = 0;
    }

    std::lock_guard<std::mutex> lock(g_records_mutex);
    g_export_records[id] = desc;
    g_stats.exportOk++;
    write_stats_locked();

    return id;
}

int obmm_unexport(mem_id id, unsigned long flags)
{
    apply_delay();
    if (should_fail("unexport")) {
        errno = EIO;
        std::lock_guard<std::mutex> lock(g_records_mutex);
        g_stats.unexportFail++;
        write_stats_locked();
        return -1;
    }

    std::lock_guard<std::mutex> lock(g_records_mutex);
    g_export_records.erase(id);
    g_stats.unexportOk++;
    write_stats_locked();

    return 0;
}

mem_id obmm_import(const struct obmm_mem_desc* desc, unsigned long flags, int base_dist, int* numa)
{
    apply_delay();
    if (should_fail("import")) {
        errno = EIO;
        std::lock_guard<std::mutex> lock(g_records_mutex);
        g_stats.importFail++;
        write_stats_locked();
        return 0;
    }

    mem_id id = g_next_mem_id.fetch_add(1);

    if (numa != nullptr) {
        // 真实OBMM内核模块会写入实际的远端NUMA ID，stub保留原始值
        // 避免ObmmImport中 *numa==0 检查拦截后续迭代的import调用
        if (*numa <= 0) {
            *numa = 1; // 无有效NUMA映射时使用默认值，绕过 *numa==0 拦截
        }
    }

    std::lock_guard<std::mutex> lock(g_records_mutex);
    g_import_numa_records[id] = (numa != nullptr) ? *numa : 0;
    g_stats.importOk++;
    write_stats_locked();

    return id;
}

int obmm_unimport(mem_id id, unsigned long flags)
{
    apply_delay();
    if (should_fail("unimport")) {
        errno = EIO;
        std::lock_guard<std::mutex> lock(g_records_mutex);
        g_stats.unimportFail++;
        write_stats_locked();
        return -1;
    }

    std::lock_guard<std::mutex> lock(g_records_mutex);
    g_import_numa_records.erase(id);
    g_stats.unimportOk++;
    write_stats_locked();

    return 0;
}

mem_id obmm_export_useraddr(int pid, void* va, size_t size, unsigned long flags, struct obmm_mem_desc* desc)
{
    apply_delay();
    if (should_fail("export_useraddr")) {
        errno = EIO;
        std::lock_guard<std::mutex> lock(g_records_mutex);
        g_stats.exportFail++;
        write_stats_locked();
        return 0;
    }

    mem_id id = g_next_mem_id.fetch_add(1);

    if (desc != nullptr) {
        desc->addr = reinterpret_cast<uint64_t>(va);
        desc->length = size;
        desc->tokenid = static_cast<uint32_t>(id);
        desc->scna = 0;
        desc->dcna = 0;
        memset(desc->seid, 0, UBSE_EID_LENGTH);
        memset(desc->deid, 0, UBSE_EID_LENGTH);
        desc->priv_len = 0;
    }

    std::lock_guard<std::mutex> lock(g_records_mutex);
    g_export_records[id] = desc;
    g_stats.exportOk++;
    write_stats_locked();

    return id;
}

int obmm_query_pa_by_memid(mem_id id, unsigned long offset, unsigned long* pa)
{
    apply_delay();
    if (should_fail("query_pa")) {
        return -1;
    }

    if (pa != nullptr) {
        *pa = (id << 12) + offset;
    }

    return 0;
}

int obmm_preimport(struct obmm_preimport_info* preimport_info, unsigned long flags)
{
    apply_delay();
    if (should_fail("preimport")) {
        return -1;
    }

    return 0;
}

int obmm_unpreimport(const struct obmm_preimport_info* preimport_info, unsigned long flags)
{
    apply_delay();
    if (should_fail("unpreimport")) {
        return -1;
    }

    return 0;
}

// IT 用例回收残留记录入口：删除因 obmm 元数据不匹配被跳过时，export/import 记录会永久残留，
// 节点进程在同场景内复用，必须由用例显式清空，否则会污染后续用例的计数与记录状态
void obmm_stub_reset_records()
{
    std::lock_guard<std::mutex> lock(g_records_mutex);
    g_export_records.clear();
    g_import_numa_records.clear();
    write_stats_locked();
}
}