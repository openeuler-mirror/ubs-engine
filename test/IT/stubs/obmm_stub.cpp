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
 * mem_id generation uses an atomic counter starting from 1000.
 * Export/import records are tracked in a static map for consistency.
 *
 * When UBSE_IT_SYSFS_DIR is set, export/import/switch operations also
 * persist the kernel-equivalent device metadata under
 * <UBSE_IT_SYSFS_DIR>/sys/devices/obmm/obmm_shmdev<mem_id>/, which the
 * daemon scans on startup to rebuild its debt ledger.
 */

#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "it_chip_model.h"
#include "it_obmm_stub_control.h"

using ubse::it::infra::ChipCoversPa;
using ubse::it::infra::IT_CHIPS;
using ubse::it::infra::IT_CHIPS_PER_NODE;
using ubse::it::infra::IT_DECODER_TOKEN_ID_MAX;
using ubse::it::infra::IT_NUMAS;
using ubse::it::infra::IT_NUMAS_PER_NODE;
using ubse::it::infra::IT_UBA_BASE;
using ubse::it::infra::IT_UBA_LIMIT;
using ubse::it::infra::ItBusControllerCna;
using ubse::it::infra::ItBusControllerEid;
using ubse::it::infra::ObmmStubControl;

#ifndef UBSE_EID_LENGTH
#define UBSE_EID_LENGTH 16
#endif

#ifndef OBMM_MAX_LOCAL_NUMA_NODES
#define OBMM_MAX_LOCAL_NUMA_NODES 16
#endif

// libobmm 契约常量，与内核 UAPI ub/obmm.h 及生产 ubse_mem_types.h 对齐
constexpr uint32_t OBMM_MAX_PRIV_LEN = 512;
constexpr uint64_t OBMM_BASIC_GRANU = 2ULL << 20;
constexpr unsigned long OBMM_EXPORT_FLAG_ALLOW_MMAP = 0x1UL;
constexpr unsigned long OBMM_EXPORT_FLAG_FAST = 0x2UL;
constexpr unsigned long OBMM_EXPORT_FLAG_KEEP_ACCESS = 0x4UL;
constexpr unsigned long OBMM_EXPORT_FLAG_MASK = OBMM_EXPORT_FLAG_ALLOW_MMAP | OBMM_EXPORT_FLAG_FAST |
                                                 OBMM_EXPORT_FLAG_KEEP_ACCESS;
constexpr unsigned long OBMM_IMPORT_FLAG_ALLOW_MMAP = 0x1UL;
constexpr unsigned long OBMM_IMPORT_FLAG_PREIMPORT = 0x2UL;
constexpr unsigned long OBMM_IMPORT_FLAG_NUMA_REMOTE = 0x4UL;
constexpr unsigned long OBMM_IMPORT_FLAG_NUMA_NO_ACCESS = 0x8UL;
constexpr unsigned long OBMM_IMPORT_FLAG_MASK = OBMM_IMPORT_FLAG_ALLOW_MMAP | OBMM_IMPORT_FLAG_PREIMPORT |
                                                OBMM_IMPORT_FLAG_NUMA_REMOTE | OBMM_IMPORT_FLAG_NUMA_NO_ACCESS;
constexpr uint64_t OBMM_IMPORT_REMOTE_ALIGN = 128ULL << 20; // NUMA_REMOTE 导入按 128MiB 对齐
// 未指定期望 NUMA 时由内核分配的远端 NUMA 起点：高于本地节点数、低于 ADDR 预留的 34~255
constexpr int OBMM_REMOTE_NUMA_BASE = 16;

// CLOS 组网 bus controller EID/CNA 约定（与 mock_lcne_xml.cpp 一致）：
// slot-id 恒为 1，节点区分靠 nodeId，per-node step = 0x80*(nodeId-1)。
// 与 full-mesh 的 ItBusControllerEid/Cna 低半字节不同（0x9 vs 0xA），两族恒不相交，可安全并存匹配。
constexpr uint32_t CLOS_CTRL_EID_UBPU1 = 0x40009;
constexpr uint32_t CLOS_CTRL_EID_UBPU2 = 0x40049;
constexpr uint32_t CLOS_CNA_UBPU1 = 0x0009;
constexpr uint32_t CLOS_CNA_UBPU2 = 0x0049;
constexpr uint32_t CLOS_STEP = 0x80;

struct obmm_mem_desc {
    uint64_t addr;                 // 出参：本次 export 生成的 uba
    uint64_t length;               // 出参：导出内存总大小
    uint8_t seid[UBSE_EID_LENGTH]; // export 流程忽略
    uint8_t deid[UBSE_EID_LENGTH]; // 入参：借出内存所在 bus controller 的 EID（必填，不能全零）
    uint32_t tokenid;              // 出参：本次 export 生成的 tokenid
    uint32_t scna;                 // export 流程忽略
    uint32_t dcna;                 // export 流程忽略
    uint16_t priv_len;             // 入参：priv[] 长度
    uint8_t priv[];                // 入参：可选用户私有数据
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

struct obmm_switch_import_target {
    uint64_t pa;
    uint32_t scna;
    uint32_t dcna;
    uint8_t seid[UBSE_EID_LENGTH];
    uint8_t deid[UBSE_EID_LENGTH];
    int base_dist;
};

struct obmm_switch_export_target {
    size_t size[OBMM_MAX_LOCAL_NUMA_NODES];
    int node_count;
    unsigned long export_flags;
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

// 每个设备每轮切换只会收到一次 begin（目标节点 begin_export，导出/其他节点 begin_import），
// end 决定提交或回退
enum class SwitchKind : uint8_t
{
    NONE = 0,
    IMPORT,
    EXPORT,
};

struct PendingSwitch {
    SwitchKind kind = SwitchKind::NONE;
    int importNuma = -1;
    uint64_t pa = 0; // switch_begin_import 占用的导入 PA（回退释放/提交登记用）
};

static std::map<mem_id, PendingSwitch> g_switch_pending;

// --- UBA allocation (kernel IOVA semantics, top-down below 2^48) ---
struct UbaAlloc {
    uint64_t addr;
    uint64_t size;
};

struct ImportMeta {
    uint64_t addr;
    uint64_t length;
    uint32_t tokenid;
};

// 预引入登记（内核 /proc/obmm/preimport_info 等价）：PREIMPORT 导入必须命中已登记段
struct PreimportRecord {
    uint64_t pa;
    uint64_t length;
    uint32_t scna;
    uint32_t dcna;
    uint32_t seid;
    uint32_t deid;
    int numaId;
};

// 直接导入占用的 PA 区间（内核 obmm_addr_check.c g_pa_checker 等价）；preimport 占用即 g_preimport_records
struct PaRange {
    uint64_t pa;
    uint64_t length;
};

static std::map<mem_id, UbaAlloc> g_export_uba;
static std::map<mem_id, ImportMeta> g_import_meta;
static std::vector<PaRange> g_occupied_pa;
static std::vector<PreimportRecord> g_preimport_records;
static bool g_preimport_loaded = false;
static std::atomic<int> g_next_remote_numa{OBMM_REMOTE_NUMA_BASE};

static uint64_t AlignDown(uint64_t value, uint64_t align)
{
    return value / align * align;
}

static uint64_t RoundUpPow2(uint64_t value)
{
    if (value == 0) {
        return 1;
    }
    --value;
    value |= value >> 1;
    value |= value >> 2;
    value |= value >> 4;
    value |= value >> 8;
    value |= value >> 16;
    value |= value >> 32;
    return value + 1;
}

// 与直接导入占用或已登记 preimport 段重叠返回 true
static bool PaOverlaps(uint64_t pa, uint64_t length)
{
    for (const auto& r : g_occupied_pa) {
        if (pa < r.pa + r.length && pa + length > r.pa) {
            return true;
        }
    }
    for (const auto& r : g_preimport_records) {
        if (pa < r.pa + r.length && pa + length > r.pa) {
            return true;
        }
    }
    return false;
}

// 内核 occupy_pa_range：重叠返回 -EEXIST；preimport 段同样占 PA，一并查
static int OccupyPa(uint64_t pa, uint64_t length)
{
    if (PaOverlaps(pa, length)) {
        return EEXIST;
    }
    g_occupied_pa.push_back({pa, length});
    return 0;
}

// 内核 free_pa_range 查不到报 EFAULT；stub 宽松处理，按起点匹配即可
static void FreePa(uint64_t pa)
{
    g_occupied_pa.erase(
        std::remove_if(g_occupied_pa.begin(), g_occupied_pa.end(), [pa](const PaRange& r) { return r.pa == pa; }),
        g_occupied_pa.end());
}

// 内核 IOVA 分配：per-export 独立 domain，自顶向下、按 roundup_pow2(size) 对齐（4K 粒度）。
// 同尺寸导出得到相同 uba（tokenid 区分）；无窗口、无复用。
static UbaAlloc AllocUba(uint64_t size)
{
    if (size == 0 || size > IT_UBA_LIMIT) {
        return UbaAlloc{0, 0};
    }
    const uint64_t align = RoundUpPow2(size);
    const uint64_t addr = AlignDown(IT_UBA_LIMIT - size, align);
    // 现实尺寸(≤64GB)远高于 128TiB，此守卫仅防超大导出落入保留区
    if (addr < IT_UBA_BASE) {
        return UbaAlloc{0, 0};
    }
    return UbaAlloc{addr, size};
}

// export 的 deid 是必填入参：借出内存所在 bus controller 的 EID，不能全零
static bool IsAllZeroEid(const uint8_t eid[UBSE_EID_LENGTH])
{
    for (size_t i = 0; i < UBSE_EID_LENGTH; ++i) {
        if (eid[i] != 0) {
            return false;
        }
    }
    return true;
}

// daemon 只把 32bit EID 写入 EID 数组低 4 字节（预引入侧更是只拷贝 4 字节），统一按低 4 字节比较
static uint32_t EidLow32(const uint8_t* eid)
{
    uint32_t value = 0;
    memcpy(&value, eid, sizeof(value));
    return value;
}

// 按节点内芯片模型匹配 bus controller EID；-1 表示非本机已注册 UBC。
// CLOS 下 slot 恒为 1，deid 按 nodeId 扩展（GetLocalEidBySocket 产出 0x40009+0x80*(nodeId-1)），
// 与 full-mesh EID 低半字节不同（0x9 vs 0xA），两族并存匹配互不干扰。
static uint32_t ClosNodeId()
{
    const char* nodeEnv = getenv("UBSE_IT_NODE_ID");
    if (nodeEnv == nullptr || nodeEnv[0] == '\0') {
        return 0;
    }
    return static_cast<uint32_t>(atoi(nodeEnv));
}

static uint32_t ClosCtrlEid(uint32_t chipIndex, uint32_t nodeId)
{
    const uint32_t base = (chipIndex == 0) ? CLOS_CTRL_EID_UBPU1 : CLOS_CTRL_EID_UBPU2;
    return base + CLOS_STEP * (nodeId - 1);
}

static uint32_t ClosCna(uint32_t chipIndex, uint32_t nodeId)
{
    const uint32_t base = (chipIndex == 0) ? CLOS_CNA_UBPU1 : CLOS_CNA_UBPU2;
    return base + CLOS_STEP * (nodeId - 1);
}

static int FindBusControllerChip(const uint8_t* eid, uint32_t slotId)
{
    const uint32_t value = EidLow32(eid);
    const uint32_t nodeId = ClosNodeId();
    for (uint32_t i = 0; i < IT_CHIPS_PER_NODE; ++i) {
        if (value == ItBusControllerEid(i, slotId)) {
            return static_cast<int>(i);
        }
        if (nodeId > 0 && value == ClosCtrlEid(i, nodeId)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

// obmm_export(3)：deid 必须是本机已注册 UBC（否则 ENODEV）；非零 NUMA 必须是本端在线
// 节点（否则 ENODEV），且与 deid 的 UBC 同 socket（否则 EINVAL）。返回应设置的 errno，0 通过。
// 槽位由 IT 进程环境传入，非 IT 环境无从推算，跳过校验。
static int CheckExportDeidAndNuma(const size_t length[OBMM_MAX_LOCAL_NUMA_NODES], const uint8_t* deid)
{
    const char* slotEnv = getenv("UBSE_IT_SLOT_ID");
    if (slotEnv == nullptr || slotEnv[0] == '\0') {
        return 0;
    }
    const uint32_t slotId = static_cast<uint32_t>(atoi(slotEnv));
    const int chipIndex = FindBusControllerChip(deid, slotId);
    if (chipIndex < 0) {
        return ENODEV;
    }
    // 与内核 nodes_on_same_package 一致：deid 芯片 socket 代理 pxm 所在包，
    // 所有非零 NUMA 必须落在同一 socket 上（允许多个 NUMA 同包）
    const uint32_t deidPackage = IT_CHIPS[chipIndex].osSocketId;
    for (size_t numa = 0; numa < OBMM_MAX_LOCAL_NUMA_NODES; ++numa) {
        if (length[numa] == 0) {
            continue;
        }
        bool local = false;
        uint32_t pkg = 0;
        for (uint32_t i = 0; i < IT_NUMAS_PER_NODE; ++i) {
            if (IT_NUMAS[i].numaId == numa) {
                local = true;
                pkg = IT_NUMAS[i].osSocketId;
                break;
            }
        }
        if (!local) {
            return ENODEV;
        }
        if (pkg != deidPackage) {
            return EINVAL;
        }
    }
    return 0;
}

// obmm_export_useraddr(3)：deid 必须是本机已注册 UBC 的 EID，否则 ENODEV
static bool IsRegisteredUbcEid(const uint8_t* deid)
{
    const char* slotEnv = getenv("UBSE_IT_SLOT_ID");
    if (slotEnv == nullptr || slotEnv[0] == '\0') {
        return true;
    }
    return FindBusControllerChip(deid, static_cast<uint32_t>(atoi(slotEnv))) >= 0;
}

// obmm_import(3)：seid 必须是 scna 所属 UB controller 的 EID，否则 ENODEV。
// 导入侧 scna 取自借用芯片的 bus-primary-cna，与 LCNE mock 同一来源。
// 槽位由 IT 进程环境传入，非 IT 环境无从推算，跳过校验。
static bool SeidMatchesScna(uint32_t scna, const uint8_t* seid)
{
    const char* slotEnv = getenv("UBSE_IT_SLOT_ID");
    if (slotEnv == nullptr || slotEnv[0] == '\0') {
        return true;
    }
    const uint32_t slotId = static_cast<uint32_t>(atoi(slotEnv));
    const uint32_t nodeId = ClosNodeId();
    const uint32_t eid = EidLow32(seid);
    for (uint32_t i = 0; i < IT_CHIPS_PER_NODE; ++i) {
        if (scna == ItBusControllerCna(i, slotId)) {
            return eid == ItBusControllerEid(i, slotId);
        }
        if (nodeId > 0 && scna == ClosCna(i, nodeId)) {
            return eid == ClosCtrlEid(i, nodeId);
        }
    }
    return false;
}

// 与内核 ub_memory_validate_pa 一致：导入 PA 须整体落在 scna 对应芯片的 UBMEM 地址空间内，
// 否则 EINVAL。scna 芯片归属复用 SeidMatchesScna 的同一映射（本机 bus cna 或 CLOS 远端 cna）。
// 槽位由 IT 进程环境传入，非 IT 环境无从推算，跳过校验。
static int PaBelongsToScna(uint32_t scna, uint64_t pa, uint64_t len)
{
    const char* slotEnv = getenv("UBSE_IT_SLOT_ID");
    if (slotEnv == nullptr || slotEnv[0] == '\0') {
        return 0;
    }
    const uint32_t slotId = static_cast<uint32_t>(atoi(slotEnv));
    const uint32_t nodeId = ClosNodeId();
    for (uint32_t i = 0; i < IT_CHIPS_PER_NODE; ++i) {
        if (scna == ItBusControllerCna(i, slotId) || (nodeId > 0 && scna == ClosCna(i, nodeId))) {
            return ChipCoversPa(i, pa, len) ? 0 : EINVAL;
        }
    }
    return 0;
}

// 内核 per-export 独立 iova_domain，卸载即丢，uba 无需回收
static void FreeUba(const UbaAlloc& block)
{
    (void)block;
}

// --- OBMM device metadata persistence (kernel /sys/devices/obmm equivalent) ---
// 生产环境由内核 obmm 模块维护 obmm_shmdev<N>/ 下的元数据，daemon 重启时扫描该目录
// 恢复账本（RmObmmMetaRestore::ReadAgentLocalObmmMetaData）。stub 在设备生命周期内
// 落同样的文件，供 IT 覆盖恢复路径。UBSE_IT_SYSFS_DIR 未设置时不做任何落盘。
namespace {

// 与 ObmmSwitchState（ubse_mmi_def.h）对齐
constexpr uint8_t SWITCH_STATE_IDLE = 0;
constexpr uint8_t SWITCH_STATE_AWAIT_READY = 2;

std::string ObmmMetaRoot()
{
    const char* sysfsDir = getenv("UBSE_IT_SYSFS_DIR");
    if (sysfsDir == nullptr || sysfsDir[0] == '\0') {
        return "";
    }
    return std::string(sysfsDir) + "/sys/devices/obmm";
}

std::string DevicePath(mem_id id, const char* suffix = "")
{
    return ObmmMetaRoot() + "/obmm_shmdev" + std::to_string(id) + suffix;
}

bool PersistenceEnabled()
{
    return !ObmmMetaRoot().empty();
}

void WriteFileContent(const std::string& path, const char* data, size_t len)
{
    int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        return;
    }
    size_t offset = 0;
    while (offset < len) {
        const ssize_t written = write(fd, data + offset, len - offset);
        if (written <= 0) {
            break;
        }
        offset += static_cast<size_t>(written);
    }
    close(fd);
}

void WriteText(const std::string& path, const std::string& text)
{
    WriteFileContent(path, text.data(), text.size());
}

std::string HexText(uint64_t value)
{
    char buf[32]{};
    snprintf(buf, sizeof(buf), "%llx", static_cast<unsigned long long>(value));
    return buf;
}

std::string DecText(uint64_t value)
{
    char buf[32]{};
    snprintf(buf, sizeof(buf), "%llu", static_cast<unsigned long long>(value));
    return buf;
}

std::string ReadFileContent(const std::string& path)
{
    std::string content;
    int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0) {
        return content;
    }
    char buf[256];
    ssize_t n = 0;
    while ((n = read(fd, buf, sizeof(buf))) > 0) {
        content.append(buf, static_cast<size_t>(n));
    }
    close(fd);
    return content;
}

void WritePrivFiles(mem_id id, const void* priv, uint16_t privLen)
{
    if (priv == nullptr || privLen == 0) {
        return;
    }
    WriteText(DevicePath(id, "/priv_len"), DecText(privLen));
    WriteFileContent(DevicePath(id, "/priv"), static_cast<const char*>(priv), privLen);
}

void WriteExportInfoFiles(mem_id id, const size_t sizes[], uint64_t uba, uint32_t tokenid, uint32_t deid)
{
    std::error_code ec;
    std::filesystem::create_directories(DevicePath(id, "/export_info"), ec);
    WriteText(DevicePath(id, "/export_info/uba"), HexText(uba));
    WriteText(DevicePath(id, "/export_info/tokenid"), HexText(tokenid));
    // 内核格式为 "<seid>:<deid>"，恢复侧 ParsePreOnlineEidStr 只解析第二段
    WriteText(DevicePath(id, "/export_info/deid"), "0x0:0x" + HexText(deid));
    std::string nodeMemSize;
    for (uint32_t i = 0; i < IT_NUMAS_PER_NODE; ++i) {
        nodeMemSize += (i == 0 ? "" : ",") + HexText(sizes[i]);
    }
    WriteText(DevicePath(id, "/export_info/node_mem_size"), nodeMemSize);
}

// 导入设备身份：numa 为上线到的远端 NUMA（ALLOW_MMAP 无上线为 -1），其余仅落盘展示
struct ImportIdentity {
    int numa = -1;
    uint32_t seid = 0;
    uint32_t deid = 0;
    uint32_t dcna = 0;
};

void WriteImportInfoFiles(mem_id id, const ImportIdentity& info)
{
    std::error_code ec;
    std::filesystem::create_directories(DevicePath(id, "/import_info"), ec);
    if (info.numa >= 0) {
        WriteText(DevicePath(id, "/import_info/numa_id"), DecText(static_cast<uint64_t>(info.numa)));
    }
    // 内核 deid 文件格式为 "<seid>:<deid>"；deid/dcna 非 preimport 时仅记录，不参与校验
    WriteText(DevicePath(id, "/import_info/deid"), "0x" + HexText(info.seid) + ":0x" + HexText(info.deid));
    WriteText(DevicePath(id, "/import_info/dcna"), HexText(info.dcna));
}

// 设备身份写入：export 落 export_info，import 落 import_info；另一侧目录清掉避免残留。
void PersistDevice(mem_id id, bool isExport, const size_t sizes[], uint64_t size, uint64_t uba, uint32_t tokenid,
                   uint32_t deid, const ImportIdentity& importInfo, const void* priv, uint16_t privLen,
                   uint8_t switchState = SWITCH_STATE_IDLE)
{
    if (!PersistenceEnabled()) {
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(DevicePath(id), ec);
    WriteText(DevicePath(id, "/size"), HexText(size));
    WriteText(DevicePath(id, "/type"), isExport ? "export" : "import");
    WriteText(DevicePath(id, "/switch_state"), DecText(switchState));
    WritePrivFiles(id, priv, privLen);
    if (isExport) {
        std::filesystem::remove_all(DevicePath(id, "/import_info"), ec);
        WriteExportInfoFiles(id, sizes, uba, tokenid, deid);
    } else {
        std::filesystem::remove_all(DevicePath(id, "/export_info"), ec);
        WriteImportInfoFiles(id, importInfo);
    }
}

void WriteSwitchState(mem_id id, uint8_t state)
{
    if (!PersistenceEnabled()) {
        return;
    }
    WriteText(DevicePath(id, "/switch_state"), DecText(state));
}

void RemoveDeviceFiles(mem_id id)
{
    if (!PersistenceEnabled()) {
        return;
    }
    std::error_code ec;
    std::filesystem::remove_all(DevicePath(id), ec);
}

// switch_end(0) 回退需要把设备恢复成 begin 前的身份：begin 时把设备文件备份到目录内
// switch_backup/，随设备目录一起落盘，daemon 重启后仍可回退（内核在 AWAIT_READY 期间同样保留旧身份）。
// 恢复侧只按固定路径读文件，备份子目录不会进入扫描。
const char* const DEVICE_FILES[] = {"size",
                                    "type",
                                    "priv_len",
                                    "priv",
                                    "switch_state",
                                    "import_info/numa_id",
                                    "import_info/deid",
                                    "import_info/dcna",
                                    "export_info/uba",
                                    "export_info/tokenid",
                                    "export_info/deid",
                                    "export_info/node_mem_size"};

std::string DeviceSnapshotPath(mem_id id)
{
    return DevicePath(id, "/switch_backup");
}

bool HasDeviceSnapshot(mem_id id)
{
    if (!PersistenceEnabled()) {
        return false;
    }
    std::error_code ec;
    return std::filesystem::exists(DeviceSnapshotPath(id), ec);
}

void SnapshotDevice(mem_id id)
{
    if (!PersistenceEnabled()) {
        return;
    }
    std::error_code ec;
    const std::string backup = DeviceSnapshotPath(id);
    std::filesystem::remove_all(backup, ec);
    for (const char* rel : DEVICE_FILES) {
        const std::string src = DevicePath(id) + "/" + rel;
        if (access(src.c_str(), R_OK) != 0) {
            continue;
        }
        const std::string dst = backup + "/" + rel;
        std::filesystem::create_directories(std::filesystem::path(dst).parent_path(), ec);
        WriteText(dst, ReadFileContent(src));
    }
}

void RestoreDeviceSnapshot(mem_id id)
{
    if (!PersistenceEnabled() || !HasDeviceSnapshot(id)) {
        return;
    }
    std::map<std::string, std::string> saved;
    const std::string backup = DeviceSnapshotPath(id);
    for (const char* rel : DEVICE_FILES) {
        const std::string path = backup + "/" + rel;
        if (access(path.c_str(), R_OK) != 0) {
            continue;
        }
        saved[rel] = ReadFileContent(path);
    }
    std::error_code ec;
    std::filesystem::remove_all(DevicePath(id), ec);
    std::filesystem::create_directories(DevicePath(id), ec);
    for (const auto& [rel, content] : saved) {
        const std::string path = DevicePath(id) + "/" + rel;
        std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
        WriteFileContent(path, content.data(), content.size());
    }
}

void DropDeviceSnapshot(mem_id id)
{
    if (!PersistenceEnabled()) {
        return;
    }
    std::error_code ec;
    std::filesystem::remove_all(DeviceSnapshotPath(id), ec);
}

// 预引入登记随 daemon 重启丢失会导致合法 PREIMPORT 导入 EFAULT，与内核一样落盘保存。
std::string PreimportRecordPath()
{
    return ObmmMetaRoot() + "/preimport";
}

void SavePreimportRecords()
{
    if (!PersistenceEnabled()) {
        return;
    }
    std::string content;
    for (const auto& record : g_preimport_records) {
        content += HexText(record.pa) + " " + HexText(record.length) + " " + HexText(record.scna) + " " +
                   HexText(record.dcna) + " " + HexText(record.seid) + " " + HexText(record.deid) + " " +
                   HexText(static_cast<uint32_t>(record.numaId)) + "\n";
    }
    std::error_code ec;
    if (content.empty()) {
        std::filesystem::remove(PreimportRecordPath(), ec);
        return;
    }
    std::filesystem::create_directories(ObmmMetaRoot(), ec);
    WriteText(PreimportRecordPath(), content);
}

void LoadPreimportRecords()
{
    if (g_preimport_loaded) {
        return;
    }
    g_preimport_loaded = true;
    if (!PersistenceEnabled()) {
        return;
    }
    const std::string content = ReadFileContent(PreimportRecordPath());
    size_t pos = 0;
    while (pos < content.size()) {
        size_t lineEnd = content.find('\n', pos);
        if (lineEnd == std::string::npos) {
            lineEnd = content.size();
        }
        const std::string line = content.substr(pos, lineEnd - pos);
        pos = lineEnd + 1;
        unsigned long long pa = 0;
        unsigned long long length = 0;
        unsigned long long scna = 0;
        unsigned long long dcna = 0;
        unsigned long long seid = 0;
        unsigned long long deid = 0;
        unsigned long long numaId = 0;
        if (sscanf(line.c_str(), "%llx %llx %llx %llx %llx %llx %llx", &pa, &length, &scna, &dcna, &seid, &deid,
                   &numaId) != 7) {
            continue;
        }
        g_preimport_records.push_back(PreimportRecord{
            pa, length, static_cast<uint32_t>(scna), static_cast<uint32_t>(dcna), static_cast<uint32_t>(seid),
            static_cast<uint32_t>(deid), static_cast<int>(static_cast<int32_t>(numaId))});
    }
}

uint64_t DeviceSize(mem_id id)
{
    if (!PersistenceEnabled()) {
        return 0;
    }
    const std::string text = ReadFileContent(DevicePath(id, "/size"));
    char* end = nullptr;
    return strtoull(text.c_str(), &end, 16);
}

bool DeviceExists(mem_id id)
{
    if (g_import_numa_records.count(id) != 0 || g_export_uba.count(id) != 0) {
        return true;
    }
    if (!PersistenceEnabled()) {
        return false;
    }
    std::error_code ec;
    return std::filesystem::exists(DevicePath(id), ec);
}

// 导入设备的 import_info/numa_id 是上线到的远端 NUMA（ALLOW_MMAP 导入无该文件，视为 -1）。
// 切换是原地转换，NUMA 沿用既有上线结果：优先内存态，daemon 重启后读回落盘文件；
// dcna 是连接 CNA，不能顶替 NUMA id。
int ImportNumaOfDevice(mem_id id)
{
    auto it = g_import_numa_records.find(id);
    if (it != g_import_numa_records.end()) {
        return it->second;
    }
    if (!PersistenceEnabled()) {
        return -1;
    }
    const std::string text = ReadFileContent(DevicePath(id, "/import_info/numa_id"));
    char* end = nullptr;
    const long value = strtol(text.c_str(), &end, 10);
    if (end == text.c_str() || value < 0 || value > INT16_MAX) {
        return -1;
    }
    while (*end == '\n' || *end == '\r' || *end == ' ') {
        ++end;
    }
    return *end == '\0' ? static_cast<int>(value) : -1;
}

bool SwitchInProgress(mem_id id)
{
    auto it = g_switch_pending.find(id);
    if (it != g_switch_pending.end() && it->second.kind != SwitchKind::NONE) {
        return true;
    }
    return HasDeviceSnapshot(id);
}
} // namespace

// --- Shared-memory control block (runtime fault injection) ---
// Lazily mapped on first should_fail() call from env UBSE_IT_OBMM_SHM.
// Once mapped, reads are atomic loads (~10ns), suitable for high-frequency
// obmm calls. If mapping fails or shm is absent, falls back to env-based
// UBSE_OBMM_STUB_FAIL behavior (backward compatible).
static ObmmStubControl* g_ctrl = nullptr;

static int op_index(const char* operation)
{
    if (operation == nullptr) {
        return -1;
    }
    if (strcmp(operation, "export") == 0) {
        return ObmmStubControl::OP_EXPORT;
    }
    if (strcmp(operation, "unexport") == 0) {
        return ObmmStubControl::OP_UNEXPORT;
    }
    if (strcmp(operation, "import") == 0) {
        return ObmmStubControl::OP_IMPORT;
    }
    if (strcmp(operation, "unimport") == 0) {
        return ObmmStubControl::OP_UNIMPORT;
    }
    if (strcmp(operation, "export_useraddr") == 0) {
        return ObmmStubControl::OP_EXPORT_USERADDR;
    }
    if (strcmp(operation, "query_pa") == 0) {
        return ObmmStubControl::OP_QUERY_PA;
    }
    if (strcmp(operation, "preimport") == 0) {
        return ObmmStubControl::OP_PREIMPORT;
    }
    if (strcmp(operation, "unpreimport") == 0) {
        return ObmmStubControl::OP_UNPREIMPORT;
    }
    if (strcmp(operation, "switch_begin_import") == 0) {
        return ObmmStubControl::OP_SWITCH_BEGIN_IMPORT;
    }
    if (strcmp(operation, "switch_begin_export") == 0) {
        return ObmmStubControl::OP_SWITCH_BEGIN_EXPORT;
    }
    if (strcmp(operation, "switch_end") == 0) {
        return ObmmStubControl::OP_SWITCH_END;
    }
    return -1;
}

static void ensure_ctrl_loaded()
{
    static std::once_flag once;
    std::call_once(once, []() {
        // shm name 与 ItNode 约定: /obmm_stub_<nodeId>
        const char* nodeId = getenv("UBSE_IT_NODE_ID");
        if (nodeId == nullptr || nodeId[0] == '\0') {
            return;
        }
        std::string name = "/obmm_stub_" + std::string(nodeId);
        int fd = shm_open(name.c_str(), O_RDWR, 0600);
        if (fd < 0) {
            return;
        }
        void* p = mmap(nullptr, sizeof(ObmmStubControl), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        close(fd);
        if (p == MAP_FAILED) {
            return;
        }
        auto* ctrl = static_cast<ObmmStubControl*>(p);
        if (ctrl->magic.load(std::memory_order_acquire) != ObmmStubControl::MAGIC) {
            munmap(ctrl, sizeof(ObmmStubControl));
            return;
        }
        g_ctrl = ctrl;
    });
}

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

static bool should_fail(const char* operation)
{
    // 0) 控制文件存在时以文件为准，用例可在运行期按节点开关失败注入
    std::string ctrlList;
    if (read_ctrl_file("obmm_fail", ctrlList)) {
        return contains_token(ctrlList, operation);
    }
    // 1) shm per-op 故障注入（运行时控制，优先级高）
    ensure_ctrl_loaded();
    if (g_ctrl != nullptr) {
        int idx = op_index(operation);
        if (idx >= 0) {
            uint32_t bit = 1u << idx;
            uint32_t mask = g_ctrl->failMask.load(std::memory_order_relaxed);
            if ((mask & bit) != 0) {
                // count[idx]: 0 = 持续失败；>0 = 剩余失败次数，耗尽后自动恢复（清 bit）
                uint32_t cnt = g_ctrl->count[idx].load(std::memory_order_relaxed);
                if (cnt > 0 && g_ctrl->count[idx].fetch_sub(1, std::memory_order_relaxed) == 1) {
                    g_ctrl->failMask.fetch_and(~bit, std::memory_order_relaxed);
                }
                errno = g_ctrl->errnoVal.load(std::memory_order_relaxed);
                return true;
            }
        }
    }
    // 2) env var 回退（向后兼容，全局默认）
    const char* fail_list = getenv("UBSE_OBMM_STUB_FAIL");
    if (fail_list == nullptr || fail_list[0] == '\0') {
        return false;
    }
    std::string list(fail_list);
    std::string op(operation);

    size_t pos = 0;
    while (pos < list.size()) {
        size_t comma = list.find(',', pos);
        std::string token = (comma == std::string::npos) ? list.substr(pos) : list.substr(pos, comma - pos);
        if (token == op) {
            return true;
        }
        if (comma == std::string::npos) {
            break;
        }
        pos = comma + 1;
    }
    return false;
}

static void apply_delay(const char* operation)
{
    // 1) shm per-op 延迟（运行时控制，优先级高）
    ensure_ctrl_loaded();
    if (g_ctrl != nullptr) {
        int idx = op_index(operation);
        if (idx >= 0) {
            uint32_t ms = g_ctrl->delayMs[idx].load(std::memory_order_relaxed);
            if (ms > 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(ms));
                return;
            }
        }
    }
    // 2) env var 回退（向后兼容，全局默认延迟）
    const char* delay_str = getenv("UBSE_OBMM_STUB_DELAY_MS");
    if (delay_str != nullptr && delay_str[0] != '\0') {
        int delay_ms = atoi(delay_str);
        if (delay_ms > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
        }
    }
}

// --- UMMU TID/ATE 段模型（提供方 export 侧容量上限）---
// 内核 ummu_core_alloc_tdev：每次 export 分配一个 TID（tdev 表项），表满返回 NULL → export -EPERM；
// 提供方片上翻译表每 ATE 段覆盖 granule_size = 2^ateGranule * 2MB（默认 ateGranule=0 → 2MB/段），
// 一笔 size 的导出经 alloc_and_fill_entry 占 size/granule_size 个连续段，位图无连续段 → export -ENOSPC。
// 导入侧无表项分配（内核直接映射 PA，tid=0）。ateCapacity 0 表示不限（默认，兼容既有用例）。
// 表满为结构性持续失败，须释放段后恢复，与 failMask/count 的瞬态注入相互独立。
// 非 IT 环境（shm 未映射或匹配不到芯片）一律放行。
// UmmuTidAlloc/UmmuAteAlloc 返回值：>=0 成功且受限（段所在 chipIndex）；
// UMMU_ALLOC_UNLIMITED 成功且未受限；UMMU_ALLOC_FULL 表满或连续段不足。
constexpr int UMMU_ALLOC_UNLIMITED = -1;
constexpr int UMMU_ALLOC_FULL = -2;

static std::map<mem_id, uint32_t> g_export_tid_chip; // mem_id → TID 所在 chip

struct AteRef {
    uint32_t chip;
    uint32_t start;
    uint32_t count;
};
static std::map<mem_id, AteRef> g_export_ate; // mem_id → 占用的 ATE 连续段

static uint32_t ItSlotId()
{
    const char* slotEnv = getenv("UBSE_IT_SLOT_ID");
    if (slotEnv == nullptr || slotEnv[0] == '\0') {
        return 0;
    }
    return static_cast<uint32_t>(atoi(slotEnv));
}

static bool UmmuTableAlloc(ObmmStubControl* ctrl, std::atomic<uint32_t> (&capacity)[IT_CHIPS_PER_NODE],
                           std::atomic<uint32_t> (&used)[IT_CHIPS_PER_NODE], uint32_t chipIndex)
{
    if (ctrl == nullptr) {
        return true;
    }
    const uint32_t cap = capacity[chipIndex].load(std::memory_order_relaxed);
    if (cap == 0) {
        return true;
    }
    uint32_t cur = used[chipIndex].load(std::memory_order_relaxed);
    while (cur < cap) {
        if (used[chipIndex].compare_exchange_weak(cur, cur + 1, std::memory_order_acq_rel)) {
            return true;
        }
    }
    return false;
}

static void UmmuTableFree(ObmmStubControl* ctrl, std::atomic<uint32_t> (&used)[IT_CHIPS_PER_NODE], uint32_t chipIndex)
{
    // 容量 0（不限）时未占用，不递减
    if (ctrl != nullptr && used[chipIndex].load(std::memory_order_relaxed) > 0) {
        used[chipIndex].fetch_sub(1, std::memory_order_acq_rel);
    }
}

static int UmmuTidAlloc(const uint8_t* deid)
{
    ensure_ctrl_loaded();
    if (g_ctrl == nullptr) {
        return UMMU_ALLOC_UNLIMITED;
    }
    const int chip = FindBusControllerChip(deid, ItSlotId());
    if (chip < 0) {
        return UMMU_ALLOC_UNLIMITED;
    }
    return UmmuTableAlloc(g_ctrl, g_ctrl->tidCapacity, g_ctrl->tidUsed, static_cast<uint32_t>(chip)) ? chip :
                                                                                                       UMMU_ALLOC_FULL;
}

static void UmmuTidFree(uint32_t chipIndex)
{
    ensure_ctrl_loaded();
    if (g_ctrl != nullptr) {
        UmmuTableFree(g_ctrl, g_ctrl->tidUsed, chipIndex);
    }
}

// 在 ateCapacity 段范围内找 need 个连续空段并置位，成功返回 true，outStart 为起始段
static bool AteBitmapFindAndSet(ObmmStubControl* ctrl, uint32_t chip, uint32_t need, uint32_t& outStart)
{
    const uint32_t cap = ctrl->ateCapacity[chip].load(std::memory_order_relaxed);
    uint32_t runStart = 0;
    uint32_t runLen = 0;
    for (uint32_t i = 0; i < cap; ++i) {
        const uint32_t word = i >> 5;
        const uint32_t bit = 1u << (i & 31u);
        if ((ctrl->ateBitmap[chip][word].load(std::memory_order_relaxed) & bit) != 0) {
            runStart = i + 1;
            runLen = 0;
        } else {
            if (runLen == 0) {
                runStart = i;
            }
            if (++runLen == need) {
                outStart = runStart;
                for (uint32_t b = runStart; b < runStart + need; ++b) {
                    const uint32_t bw = b >> 5;
                    const uint32_t bb = 1u << (b & 31u);
                    ctrl->ateBitmap[chip][bw].fetch_or(bb, std::memory_order_acq_rel);
                }
                return true;
            }
        }
    }
    return false;
}

static void AteBitmapClear(ObmmStubControl* ctrl, uint32_t chip, uint32_t start, uint32_t count)
{
    for (uint32_t b = start; b < start + count; ++b) {
        const uint32_t word = b >> 5;
        const uint32_t bit = 1u << (b & 31u);
        ctrl->ateBitmap[chip][word].fetch_and(~bit, std::memory_order_acq_rel);
    }
    ctrl->ateUsed[chip].fetch_sub(count, std::memory_order_acq_rel);
}

// 受限成功返回 chipIndex，outStart/outCount 为占用的连续段范围；未受限返回 UMMU_ALLOC_UNLIMITED
static int UmmuAteAlloc(const uint8_t* deid, uint64_t size, uint32_t& outStart, uint32_t& outCount)
{
    ensure_ctrl_loaded();
    if (g_ctrl == nullptr) {
        return UMMU_ALLOC_UNLIMITED;
    }
    const int chip = FindBusControllerChip(deid, ItSlotId());
    if (chip < 0) {
        return UMMU_ALLOC_UNLIMITED;
    }
    const uint32_t ci = static_cast<uint32_t>(chip);
    const uint32_t cap = g_ctrl->ateCapacity[ci].load(std::memory_order_relaxed);
    if (cap == 0) {
        return UMMU_ALLOC_UNLIMITED;
    }
    const uint32_t granule = g_ctrl->ateGranule[ci].load(std::memory_order_relaxed);
    const uint64_t granuleSize = (granule >= 43) ? UINT64_MAX : (1ULL << (21 + granule)); // 2^granule * 2MB
    const uint64_t need = size / granuleSize; // 入参 size 已按粒度对齐
    if (need == 0 || need > cap) {
        return UMMU_ALLOC_FULL;
    }
    uint32_t start = 0;
    if (!AteBitmapFindAndSet(g_ctrl, ci, static_cast<uint32_t>(need), start)) {
        return UMMU_ALLOC_FULL;
    }
    g_ctrl->ateUsed[ci].fetch_add(static_cast<uint32_t>(need), std::memory_order_acq_rel);
    outStart = start;
    outCount = static_cast<uint32_t>(need);
    return chip;
}

static void UmmuAteFree(const AteRef& ref)
{
    ensure_ctrl_loaded();
    if (g_ctrl != nullptr) {
        AteBitmapClear(g_ctrl, ref.chip, ref.start, ref.count);
    }
}

extern "C" {

mem_id obmm_export(const size_t length[OBMM_MAX_LOCAL_NUMA_NODES], unsigned long flags, struct obmm_mem_desc* desc)
{
    apply_delay("export");
    if (should_fail("export")) {
        errno = EIO;
        std::lock_guard<std::mutex> lock(g_records_mutex);
        g_stats.exportFail++;
        write_stats_locked();
        return 0;
    }
    // 入参契约（obmm_export(3)）：NULL/全零 deid/未知 flag/priv 超长/尺寸未按基础粒度对齐/
    // 总和为零 → EINVAL；总大小溢出 → EOVERFLOW；deid 或 NUMA 非法 → ENODEV/EINVAL
    if (length == nullptr || desc == nullptr || IsAllZeroEid(desc->deid) || (flags & ~OBMM_EXPORT_FLAG_MASK) != 0 ||
        desc->priv_len > OBMM_MAX_PRIV_LEN) {
        errno = EINVAL;
        return 0;
    }
    uint64_t total = 0;
    for (size_t i = 0; i < OBMM_MAX_LOCAL_NUMA_NODES; ++i) {
        if (length[i] % OBMM_BASIC_GRANU != 0) {
            errno = EINVAL;
            return 0;
        }
        if (total > UINT64_MAX - length[i]) {
            errno = EOVERFLOW;
            return 0;
        }
        total += length[i];
    }
    if (total == 0) {
        errno = EINVAL;
        return 0;
    }
    const int deidErr = CheckExportDeidAndNuma(length, desc->deid);
    if (deidErr != 0) {
        errno = deidErr;
        return 0;
    }

    mem_id id = g_next_mem_id.fetch_add(1);

    std::lock_guard<std::mutex> lock(g_records_mutex);
    const UbaAlloc block = AllocUba(total);
    if (block.size == 0) {
        errno = ENOMEM;
        return 0;
    }
    // 内核 ummu_core_alloc_tdev：每笔导出分配一个 TID（tdev 表项），表满返回 NULL → -EPERM
    const int tidChip = UmmuTidAlloc(desc->deid);
    if (tidChip == UMMU_ALLOC_FULL) {
        errno = EPERM;
        return 0;
    }
    // 提供方片上翻译表 alloc_and_fill_entry：每笔导出占 size/段大小 个连续 ATE 段，无连续段 → -ENOSPC（回滚已占 TID）
    uint32_t ateStart = 0;
    uint32_t ateCount = 0;
    const int ateChip = UmmuAteAlloc(desc->deid, total, ateStart, ateCount);
    if (ateChip == UMMU_ALLOC_FULL) {
        if (tidChip >= 0) {
            UmmuTidFree(static_cast<uint32_t>(tidChip));
        }
        errno = ENOSPC;
        return 0;
    }
    if (tidChip >= 0) {
        g_export_tid_chip[id] = static_cast<uint32_t>(tidChip);
    }
    if (ateChip >= 0) {
        g_export_ate[id] = AteRef{static_cast<uint32_t>(ateChip), ateStart, ateCount};
    }
    // 只回填出参；deid/priv 等入参字段保持调用方原值
    desc->addr = block.addr;
    desc->length = total;
    desc->tokenid = static_cast<uint32_t>(id) & static_cast<uint32_t>(IT_DECODER_TOKEN_ID_MAX);
    memset(desc->seid, 0, UBSE_EID_LENGTH); // seid 非入参/出参，置零避免未初始化数据外泄
    g_export_uba[id] = block;
    g_export_records[id] = desc;
    g_stats.exportOk++;
    write_stats_locked();

    size_t numaSizes[IT_NUMAS_PER_NODE] = {0};
    for (uint32_t i = 0; i < IT_NUMAS_PER_NODE && i < OBMM_MAX_LOCAL_NUMA_NODES; ++i) {
        numaSizes[i] = length[i];
    }
    uint32_t deid = 0;
    memcpy(&deid, desc->deid, sizeof(deid));
    PersistDevice(id, true, numaSizes, total, block.addr, desc->tokenid, deid, ImportIdentity{}, desc->priv,
                  desc->priv_len);

    return id;
}

int obmm_unexport(mem_id id, unsigned long flags)
{
    apply_delay("unexport");
    if (should_fail("unexport")) {
        errno = EIO;
        std::lock_guard<std::mutex> lock(g_records_mutex);
        g_stats.unexportFail++;
        write_stats_locked();
        return -1;
    }

    std::lock_guard<std::mutex> lock(g_records_mutex);
    auto it = g_export_uba.find(id);
    if (it != g_export_uba.end()) {
        FreeUba(it->second);
        g_export_uba.erase(it);
    }
    // 内核 ummu_core_free_tdev：卸载时释放导出占用的 TID 与 ATE
    auto tidIt = g_export_tid_chip.find(id);
    if (tidIt != g_export_tid_chip.end()) {
        UmmuTidFree(tidIt->second);
        g_export_tid_chip.erase(tidIt);
    }
    auto ateIt = g_export_ate.find(id);
    if (ateIt != g_export_ate.end()) {
        UmmuAteFree(ateIt->second);
        g_export_ate.erase(ateIt);
    }
    g_export_records.erase(id);
    RemoveDeviceFiles(id);
    g_stats.unexportOk++;
    write_stats_locked();

    return 0;
}

mem_id obmm_import(const struct obmm_mem_desc* desc, unsigned long flags, int base_dist, int* numa)
{
    apply_delay("import");
    if (should_fail("import")) {
        errno = EIO;
        std::lock_guard<std::mutex> lock(g_records_mutex);
        g_stats.importFail++;
        write_stats_locked();
        return 0;
    }

    // 入参契约（obmm_import(3)）：flags 二选一、PREIMPORT 依赖 NUMA_REMOTE，
    // 基础字段/对齐/溢出非法均返回 OBMM_INVALID_MEMID 并置 errno
    const bool allowMmap = (flags & OBMM_IMPORT_FLAG_ALLOW_MMAP) != 0;
    const bool numaRemote = (flags & OBMM_IMPORT_FLAG_NUMA_REMOTE) != 0;
    const bool preImport = (flags & OBMM_IMPORT_FLAG_PREIMPORT) != 0;
    if (desc == nullptr || (flags & ~OBMM_IMPORT_FLAG_MASK) != 0 || allowMmap == numaRemote ||
        (preImport && !numaRemote)) {
        errno = EINVAL;
        return 0;
    }
    const bool configNumaDist = numaRemote && !preImport;
    // 内核 obmm_import.c 仅在 config_numa_dist(NUMA_REMOTE && !PREIMPORT) 时校验 base_dist
    if (configNumaDist && base_dist != 0 && (base_dist <= 10 || base_dist > 255)) {
        errno = EINVAL;
        return 0;
    }
    const uint64_t align = numaRemote ? OBMM_IMPORT_REMOTE_ALIGN : OBMM_BASIC_GRANU;
    if (desc->priv_len > OBMM_MAX_PRIV_LEN || desc->length == 0 || desc->addr == 0 ||
        desc->length > UINT64_MAX - desc->addr || desc->addr % align != 0 || desc->length % align != 0) {
        errno = EINVAL;
        return 0;
    }
    if (!SeidMatchesScna(desc->scna, desc->seid)) {
        errno = ENODEV;
        return 0;
    }
    // 内核 get_pa_range_mem_cap → ub_memory_validate_pa：PA 须属 scna 芯片 UBMEM 地址空间
    if (PaBelongsToScna(desc->scna, desc->addr, desc->length) != 0) {
        errno = EINVAL;
        return 0;
    }

    std::lock_guard<std::mutex> lock(g_records_mutex);
    LoadPreimportRecords();
    // 内核 occupy_addr_range：非 preimport 导入登记 [pa, pa+length)，重叠返回 -EEXIST
    if (!preImport && OccupyPa(desc->addr, desc->length)) {
        errno = EEXIST;
        return 0;
    }
    int onlineNuma = -1;
    if (preImport) {
        // 预引入导入必须落在已登记段内，且 scna/seid/dcna/deid 与登记完全一致
        const PreimportRecord* hit = nullptr;
        for (const auto& record : g_preimport_records) {
            if (desc->addr >= record.pa && desc->addr < record.pa + record.length) {
                hit = &record;
                break;
            }
        }
        if (hit == nullptr) {
            errno = EFAULT;
            return 0;
        }
        if (desc->length > hit->pa + hit->length - desc->addr || desc->scna != hit->scna || desc->dcna != hit->dcna ||
            EidLow32(desc->seid) != hit->seid || EidLow32(desc->deid) != hit->deid) {
            errno = EINVAL;
            return 0;
        }
        onlineNuma = hit->numaId;
    } else if (numaRemote) {
        // NULL 或 NUMA_NO_NODE(-1) 时由内核分配远端 NUMA 并回写，否则按期望值上线
        onlineNuma = (numa != nullptr && *numa > 0) ? *numa : g_next_remote_numa.fetch_add(1);
    }
    if (numa != nullptr) {
        // ALLOW_MMAP 不涉及 NUMA 上线，按文档回写 -1
        *numa = onlineNuma;
    }

    // 导入侧无 UMMU 表项分配：内核直接映射 PA（tid=0），仅登记 PA/NUMA
    mem_id id = g_next_mem_id.fetch_add(1);
    g_import_numa_records[id] = onlineNuma;
    g_import_meta[id] = ImportMeta{desc->addr, desc->length, desc->tokenid};
    g_stats.importOk++;
    write_stats_locked();
    PersistDevice(id, false, nullptr, desc->length, 0, 0, 0,
                  ImportIdentity{onlineNuma, EidLow32(desc->seid), EidLow32(desc->deid), desc->dcna}, desc->priv,
                  desc->priv_len);

    return id;
}

int obmm_unimport(mem_id id, unsigned long flags)
{
    apply_delay("unimport");
    if (should_fail("unimport")) {
        errno = EIO;
        std::lock_guard<std::mutex> lock(g_records_mutex);
        g_stats.unimportFail++;
        write_stats_locked();
        return -1;
    }

    std::lock_guard<std::mutex> lock(g_records_mutex);
    // 释放导入占用的 PA（preimport 导入未占用，FreePa 为空操作）
    auto metaIt = g_import_meta.find(id);
    if (metaIt != g_import_meta.end()) {
        FreePa(metaIt->second.addr);
    }
    // 内核 ummu ungrant：导入无表项分配，仅释放 PA
    g_import_numa_records.erase(id);
    g_import_meta.erase(id);
    // 切换成功后的设备原地变成导出设备，卸载时导出 UBA 也一并释放
    auto ubaIt = g_export_uba.find(id);
    if (ubaIt != g_export_uba.end()) {
        FreeUba(ubaIt->second);
        g_export_uba.erase(ubaIt);
    }
    RemoveDeviceFiles(id);
    g_stats.unimportOk++;
    write_stats_locked();

    return 0;
}

mem_id obmm_export_useraddr(int pid, void* va, size_t size, unsigned long flags, struct obmm_mem_desc* desc)
{
    apply_delay("export_useraddr");
    if (should_fail("export_useraddr")) {
        errno = EIO;
        std::lock_guard<std::mutex> lock(g_records_mutex);
        g_stats.exportFail++;
        write_stats_locked();
        return 0;
    }
    // 入参契约（obmm_export_useraddr(3)）：flags 只能是合法导出标志、length 非零且按 PMD_SIZE 对齐、
    // priv 不超长、deid 非全零 → EINVAL；deid 不是本机已注册 UBC → ENODEV。
    // hugetlb/pin/pid 等真实页相关错误无法在 mock 中模拟
    if (desc == nullptr || IsAllZeroEid(desc->deid) || (flags & ~OBMM_EXPORT_FLAG_MASK) != 0 ||
        desc->priv_len > OBMM_MAX_PRIV_LEN || size == 0 || size % OBMM_BASIC_GRANU != 0) {
        errno = EINVAL;
        return 0;
    }
    if (!IsRegisteredUbcEid(desc->deid)) {
        errno = ENODEV;
        return 0;
    }

    (void)pid;
    (void)va;
    mem_id id = g_next_mem_id.fetch_add(1);

    std::lock_guard<std::mutex> lock(g_records_mutex);
    // 按地址导出同样要返回 UB 地址(uba)：远端经 decoder 表访问的是 uba，不是本端 VA
    const UbaAlloc block = AllocUba(size);
    if (block.size == 0) {
        errno = ENOMEM;
        return 0;
    }
    // 内核 ummu_core_alloc_tdev：按地址导出同样消耗一个 TID，表满 → -EPERM
    const int tidChip = UmmuTidAlloc(desc->deid);
    if (tidChip == UMMU_ALLOC_FULL) {
        errno = EPERM;
        return 0;
    }
    // 提供方片上翻译表占 size/段大小 个连续 ATE 段，无连续段 → -ENOSPC（回滚已占 TID）
    uint32_t ateStart = 0;
    uint32_t ateCount = 0;
    const int ateChip = UmmuAteAlloc(desc->deid, size, ateStart, ateCount);
    if (ateChip == UMMU_ALLOC_FULL) {
        if (tidChip >= 0) {
            UmmuTidFree(static_cast<uint32_t>(tidChip));
        }
        errno = ENOSPC;
        return 0;
    }
    if (tidChip >= 0) {
        g_export_tid_chip[id] = static_cast<uint32_t>(tidChip);
    }
    if (ateChip >= 0) {
        g_export_ate[id] = AteRef{static_cast<uint32_t>(ateChip), ateStart, ateCount};
    }
    // 只回填出参；deid/priv 等入参字段保持调用方原值
    desc->addr = block.addr;
    desc->length = size;
    desc->tokenid = static_cast<uint32_t>(id) & static_cast<uint32_t>(IT_DECODER_TOKEN_ID_MAX);
    memset(desc->seid, 0, UBSE_EID_LENGTH); // seid 非入参/出参，置零避免未初始化数据外泄
    g_export_uba[id] = block;
    g_export_records[id] = desc;
    g_stats.exportOk++;
    write_stats_locked();

    size_t numaSizes[IT_NUMAS_PER_NODE] = {0};
    numaSizes[0] = size;
    uint32_t deid = 0;
    memcpy(&deid, desc->deid, sizeof(deid));
    PersistDevice(id, true, numaSizes, size, block.addr, desc->tokenid, deid, ImportIdentity{}, desc->priv,
                  desc->priv_len);

    return id;
}

int obmm_query_pa_by_memid(mem_id id, unsigned long offset, unsigned long* pa)
{
    apply_delay("query_pa");
    if (should_fail("query_pa")) {
        return -1;
    }

    if (pa != nullptr) {
        std::lock_guard<std::mutex> lock(g_records_mutex);
        auto it = g_export_uba.find(id);
        *pa = (it != g_export_uba.end()) ? it->second.addr + offset : (id << 12) + offset;
    }

    return 0;
}

int obmm_preimport(struct obmm_preimport_info* preimport_info, unsigned long flags)
{
    apply_delay("preimport");
    if (should_fail("preimport")) {
        return -1;
    }
    (void)flags;
    if (preimport_info == nullptr || preimport_info->length == 0 ||
        preimport_info->length > UINT64_MAX - preimport_info->pa) {
        errno = EINVAL;
        return -1;
    }

    std::lock_guard<std::mutex> lock(g_records_mutex);
    LoadPreimportRecords();
    PreimportRecord record{preimport_info->pa,     preimport_info->length,         preimport_info->scna,
                           preimport_info->dcna,   EidLow32(preimport_info->seid), EidLow32(preimport_info->deid),
                           preimport_info->numa_id};
    bool replaced = false;
    for (auto& item : g_preimport_records) {
        if (item.pa == record.pa && item.length == record.length) {
            item = record;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        // 内核 preimport 也占 PA（obmm_preimport_prefilled.c occupy_pa_range）：
        // 与既有 preimport 段或直接导入占用重叠时返回 EEXIST；同段重复登记走 replace 分支
        if (PaOverlaps(record.pa, record.length)) {
            errno = EEXIST;
            return -1;
        }
        g_preimport_records.push_back(record);
    }
    SavePreimportRecords();
    return 0;
}

int obmm_unpreimport(const struct obmm_preimport_info* preimport_info, unsigned long flags)
{
    apply_delay("unpreimport");
    if (should_fail("unpreimport")) {
        return -1;
    }
    (void)flags;
    if (preimport_info == nullptr) {
        errno = EINVAL;
        return -1;
    }

    std::lock_guard<std::mutex> lock(g_records_mutex);
    LoadPreimportRecords();
    for (auto it = g_preimport_records.begin(); it != g_preimport_records.end(); ++it) {
        if (it->pa == preimport_info->pa && it->length == preimport_info->length) {
            g_preimport_records.erase(it);
            break;
        }
    }
    SavePreimportRecords();
    return 0;
}

int obmm_switch_begin_import(mem_id id, unsigned long flags, const struct obmm_switch_import_target* target,
                             const void* priv, uint16_t priv_len)
{
    apply_delay("switch_begin_import");
    if (should_fail("switch_begin_import")) {
        return -1;
    }
    (void)flags;
    if (target == nullptr) {
        errno = EINVAL;
        return -1;
    }
    std::lock_guard<std::mutex> lock(g_records_mutex);
    if (!DeviceExists(id) || SwitchInProgress(id)) {
        errno = EBUSY;
        return -1;
    }
    const uint64_t size = DeviceSize(id);
    // 内核 restricted import（full=false）仍经 validate_pa_range + occupy_addr_range 登记 PA
    if (target->pa == 0 || target->pa > UINT64_MAX - size || target->pa % OBMM_BASIC_GRANU != 0 ||
        size % OBMM_BASIC_GRANU != 0) {
        errno = EINVAL;
        return -1;
    }
    if (OccupyPa(target->pa, size)) {
        errno = EEXIST;
        return -1;
    }
    // 导入侧无 UMMU 表项分配（内核直接映射 PA），仅登记 PA 后原地转成导入设备
    SnapshotDevice(id);
    const int importNuma = ImportNumaOfDevice(id);
    PersistDevice(id, false, nullptr, size, 0, 0, 0,
                  ImportIdentity{importNuma, EidLow32(target->seid), EidLow32(target->deid), target->dcna}, priv,
                  priv_len, SWITCH_STATE_AWAIT_READY);
    g_switch_pending[id] = PendingSwitch{SwitchKind::IMPORT, importNuma, target->pa};
    return 0;
}

int obmm_switch_begin_export(mem_id id, unsigned long flags, const struct obmm_switch_export_target* target,
                             struct obmm_mem_desc* desc, const void* priv, uint16_t priv_len)
{
    apply_delay("switch_begin_export");
    if (should_fail("switch_begin_export")) {
        return -1;
    }
    (void)flags;
    // 入参契约与 obmm_export(3) 对齐：NULL/全零 deid/未知 export flag/priv 超长/
    // 尺寸未按基础粒度对齐/总和为零 → EINVAL；总大小溢出 → EOVERFLOW；deid/NUMA 非法 → ENODEV/EINVAL
    if (target == nullptr || desc == nullptr || IsAllZeroEid(desc->deid) ||
        (target->export_flags & ~OBMM_EXPORT_FLAG_MASK) != 0 || priv_len > OBMM_MAX_PRIV_LEN) {
        errno = EINVAL;
        return -1;
    }
    uint64_t total = 0;
    for (size_t i = 0; i < OBMM_MAX_LOCAL_NUMA_NODES; ++i) {
        if (target->size[i] % OBMM_BASIC_GRANU != 0) {
            errno = EINVAL;
            return -1;
        }
        if (total > UINT64_MAX - target->size[i]) {
            errno = EOVERFLOW;
            return -1;
        }
        total += target->size[i];
    }
    if (total == 0) {
        errno = EINVAL;
        return -1;
    }
    const int deidErr = CheckExportDeidAndNuma(target->size, desc->deid);
    if (deidErr != 0) {
        errno = deidErr;
        return -1;
    }
    std::lock_guard<std::mutex> lock(g_records_mutex);
    if (!DeviceExists(id) || SwitchInProgress(id)) {
        errno = EBUSY;
        return -1;
    }
    size_t numaSizes[IT_NUMAS_PER_NODE] = {0};
    for (uint32_t i = 0; i < IT_NUMAS_PER_NODE; ++i) {
        numaSizes[i] = target->size[i];
    }
    // 内核原地把旧导入设备转换成新导出设备，memId 不变（账本两侧引用同一 memId），
    // 新导出身份需要独立的 uba/tokenid，回退时释放
    const UbaAlloc block = AllocUba(total);
    if (block.size == 0) {
        errno = ENOMEM;
        return -1;
    }
    // 内核 ummu_core_alloc_tdev：切导出分配新的 TID，表满 → -EPERM（须释放新 UBA）
    const int tidChip = UmmuTidAlloc(desc->deid);
    if (tidChip == UMMU_ALLOC_FULL) {
        FreeUba(block);
        errno = EPERM;
        return -1;
    }
    // 提供方片上翻译表占 size/段大小 个连续 ATE 段，无连续段 → -ENOSPC（回滚已占 TID 与新 UBA）
    uint32_t ateStart = 0;
    uint32_t ateCount = 0;
    const int ateChip = UmmuAteAlloc(desc->deid, total, ateStart, ateCount);
    if (ateChip == UMMU_ALLOC_FULL) {
        if (tidChip >= 0) {
            UmmuTidFree(static_cast<uint32_t>(tidChip));
        }
        FreeUba(block);
        errno = ENOSPC;
        return -1;
    }
    SnapshotDevice(id);
    desc->addr = block.addr;
    desc->length = total;
    desc->tokenid = static_cast<uint32_t>(id) & static_cast<uint32_t>(IT_DECODER_TOKEN_ID_MAX);
    memset(desc->seid, 0, UBSE_EID_LENGTH);
    g_export_uba[id] = block;
    uint32_t deid = 0;
    memcpy(&deid, desc->deid, sizeof(deid));
    PersistDevice(id, true, numaSizes, total, block.addr, desc->tokenid, deid, ImportIdentity{}, priv, priv_len,
                  SWITCH_STATE_AWAIT_READY);
    if (tidChip >= 0) {
        g_export_tid_chip[id] = static_cast<uint32_t>(tidChip);
    }
    if (ateChip >= 0) {
        g_export_ate[id] = AteRef{static_cast<uint32_t>(ateChip), ateStart, ateCount};
    }
    g_switch_pending[id] = PendingSwitch{SwitchKind::EXPORT, -1};
    return 0;
}

int obmm_switch_end(mem_id id, int success)
{
    apply_delay("switch_end");
    if (should_fail("switch_end")) {
        return -1;
    }
    std::lock_guard<std::mutex> lock(g_records_mutex);
    auto it = g_switch_pending.find(id);
    if (it == g_switch_pending.end() || it->second.kind == SwitchKind::NONE) {
        // daemon 重启后内存态丢失：未完成的切换靠设备目录内的备份识别并回退
        if (!success && HasDeviceSnapshot(id)) {
            RestoreDeviceSnapshot(id);
            return 0;
        }
        // begin 失败场景可独立模拟一次清理成功，不要求真实设备已进入 switch。
        if (!success && DeviceExists(id)) {
            return 0;
        }
        errno = ESTALE;
        return -1;
    }
    const SwitchKind kind = it->second.kind;
    const int importNuma = it->second.importNuma;
    const uint64_t importPa = it->second.pa;
    g_switch_pending.erase(it);
    if (success) {
        // 提交：设备身份已在 begin 时原地落定，回到无切换态并丢弃回退备份
        if (kind == SwitchKind::IMPORT) {
            // 旧导出设备转成导入后不再持有导出地址空间
            auto ubaIt = g_export_uba.find(id);
            if (ubaIt != g_export_uba.end()) {
                FreeUba(ubaIt->second);
                g_export_uba.erase(ubaIt);
            }
            g_export_records.erase(id);
            // 切导入成功后旧导出身份失效，释放其 TID 与 ATE
            auto tidIt = g_export_tid_chip.find(id);
            if (tidIt != g_export_tid_chip.end()) {
                UmmuTidFree(tidIt->second);
                g_export_tid_chip.erase(tidIt);
            }
            auto ateIt = g_export_ate.find(id);
            if (ateIt != g_export_ate.end()) {
                UmmuAteFree(ateIt->second);
                g_export_ate.erase(ateIt);
            }
            g_import_numa_records[id] = importNuma;
            // 覆盖前释放旧导入占用（同 EXPORT 分支）：多次切换时旧 PA 不滞留 g_occupied_pa
            auto oldImportMeta = g_import_meta.find(id);
            if (oldImportMeta != g_import_meta.end()) {
                FreePa(oldImportMeta->second.addr);
            }
            // 提交后该 PA 由导入身份持有，登记进 meta 供 obmm_unimport 释放
            g_import_meta[id] = ImportMeta{importPa, DeviceSize(id), 0};
        } else {
            // 导入设备转导出后不再占用导入 PA（内核 obmm_import_backend_destroy → free_addr_range）
            auto oldImportMeta = g_import_meta.find(id);
            if (oldImportMeta != g_import_meta.end()) {
                FreePa(oldImportMeta->second.addr);
            }
            g_import_numa_records.erase(id);
            g_import_meta.erase(id);
        }
        WriteSwitchState(id, SWITCH_STATE_IDLE);
        DropDeviceSnapshot(id);
    } else {
        // 回退：恢复 begin 前的设备身份与 priv；begin_export 新分配的导出地址空间释放、
        // begin_import 占用的 PA 释放
        if (kind == SwitchKind::EXPORT) {
            auto ubaIt = g_export_uba.find(id);
            if (ubaIt != g_export_uba.end()) {
                FreeUba(ubaIt->second);
                g_export_uba.erase(ubaIt);
            }
            // 回退：begin_export 新分配的 TID 与 ATE 一并释放，设备恢复为原导入身份
            auto tidIt = g_export_tid_chip.find(id);
            if (tidIt != g_export_tid_chip.end()) {
                UmmuTidFree(tidIt->second);
                g_export_tid_chip.erase(tidIt);
            }
            auto ateIt = g_export_ate.find(id);
            if (ateIt != g_export_ate.end()) {
                UmmuAteFree(ateIt->second);
                g_export_ate.erase(ateIt);
            }
        } else if (kind == SwitchKind::IMPORT) {
            FreePa(importPa);
        }
        RestoreDeviceSnapshot(id);
    }
    return 0;
}

// IT 用例回收残留记录入口：删除因 obmm 元数据不匹配被跳过时，export/import 记录会永久残留，
// 节点进程在同场景内复用，必须由用例显式清空，否则会污染后续用例的计数与记录状态。
// 同时释放本 stub 登记的 UMMU TID/ATE，避免表项残留影响容量模型用例。
void obmm_stub_reset_records()
{
    std::lock_guard<std::mutex> lock(g_records_mutex);
    for (auto& item : g_export_tid_chip) {
        UmmuTidFree(item.second);
    }
    g_export_tid_chip.clear();
    for (auto& item : g_export_ate) {
        UmmuAteFree(item.second);
    }
    g_export_ate.clear();
    g_export_records.clear();
    g_import_numa_records.clear();
    g_export_uba.clear();
    g_import_meta.clear();
    g_switch_pending.clear();
    g_preimport_records.clear();
    // 已占用 PA 一并释放，否则跳过 unimport 的残留会令后续同 PA 导入 EEXIST
    g_occupied_pa.clear();
    write_stats_locked();
}
}

// IT only: emulate the copy ABI; performance requires the real library.
extern "C" void* memcpy_mt(void* dst, const void* src, size_t n, unsigned int)
{
    return memcpy(dst, src, n);
}
