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

#ifndef IT_CHIP_MODEL_H
#define IT_CHIP_MODEL_H

#include <cstdint>

namespace ubse::it::infra {

constexpr uint32_t IT_MAR_PER_CHIP = 2;

// 每个节点两芯片的统一数据源：sysfs、LCNE mock、decoder mock、obmm stub 共用。
// chipId(LCNE ubpu) 与 osSocketId(physical_package_id) 是两个 ID 空间，
// UbseNodeController::UbseSocketIdChange 按排序位置配对，故 chip1 必须对应 socket 36、
// chip2 对应 socket 236，不可统一取值。
struct ItChipSpec {
    uint32_t chipId;
    uint32_t dieId;
    uint32_t osSocketId;
    // 芯片 HPA 地址空间：本芯片拥有的 mar 窗口基址（IT_MAR_PER_CHIP 个），
    // 每个窗口大小为 IT_HPA_MAR_SPACE。decoder 分配与 obmm import 校验共用此属性。
    uint64_t hpaBase[IT_MAR_PER_CHIP];
};

// 每芯片 2 个 NUMA，每 NUMA 512GiB：单节点 2 chip × 2 NUMA = 4 NUMA，共 2TiB 可借出内存。
// MemFree 比 MemTotal 少 512MiB，与 obmm mempool 的 available_cleared(512MiB) 相加后
// 恰好等于 MemTotal，scheduler 计算得 memUsed=0、每 NUMA 可借容量=512GiB。
struct ItNumaSpec {
    uint32_t numaId;
    uint32_t osSocketId;
    uint64_t memTotalKb;
    uint64_t memFreeKb;
    uint64_t memUsedKb;
    uint64_t mempoolTotalBytes;
};

constexpr uint32_t IT_CHIPS_PER_NODE = 2;
constexpr uint32_t IT_NUMAS_PER_CHIP = 2;
constexpr uint32_t IT_NUMAS_PER_NODE = IT_CHIPS_PER_NODE * IT_NUMAS_PER_CHIP;
constexpr uint32_t IT_CPUS_PER_NUMA = 8;

constexpr ItChipSpec IT_CHIPS[IT_CHIPS_PER_NODE] = {
    {1, 1, 36, {0x8000000000000000ULL, 0xA000000000000000ULL}},
    {2, 1, 236, {0xC000000000000000ULL, 0xE000000000000000ULL}},
};

constexpr ItNumaSpec IT_NUMAS[IT_NUMAS_PER_NODE] = {
    {0, 36, 536870912, 536346624, 524288, 0x20000000},
    {1, 36, 536870912, 536346624, 524288, 0x20000000},
    {2, 236, 536870912, 536346624, 524288, 0x20000000},
    {3, 236, 536870912, 536346624, 524288, 0x20000000},
};

// 每芯片 bus controller EID：LCNE mock 下发与 obmm stub 校验 deid 共用同一来源
constexpr uint32_t ItBusControllerEid(uint32_t chipIndex, uint32_t slotId)
{
    const uint32_t base = (chipIndex == 0) ? 0x40000U : 0x40400U;
    return base + (slotId - 1) * 0x40 + 0x0A;
}

// 每芯片 bus-primary-cna：节点拓扑取该值作 busNodeCna，即 obmm import 的 scna；
// seid 必须是同一芯片的 bus controller EID
constexpr uint32_t ItBusControllerCna(uint32_t chipIndex, uint32_t slotId)
{
    const uint32_t base = (chipIndex == 0) ? 0x0000U : 0x0400U;
    return base + (slotId - 1) * 0x40 + 0x0A;
}

// UBA 低于 2^48（假导出 UBA 有 48bit 上限）。真实导出按 roundup_pow2(size) 自顶向下分配，
// 与内核 IOVA 分配一致（per-export 独立 domain，同尺寸导出得到相同 uba，tokenid 区分）。
constexpr uint64_t IT_UBA_BASE = 0x800000000000ULL; // 128 TiB，uba 有效下限（现实尺寸恒满足）
constexpr uint64_t IT_UB_ADDR_GRANU = 1ULL << 12;   // 4K，内核 IOVA 分配粒度

// decoder 表项字段位宽限制：tokenId ≤ 20bit、dcna ≤ 16bit、(uba + size - 1) ≤ 48bit
constexpr uint64_t IT_DECODER_TOKEN_ID_MAX = 0xFFFFFULL;
constexpr uint64_t IT_DECODER_DCNA_MAX = 0xFFFFULL;
constexpr uint64_t IT_UBA_LIMIT = 1ULL << 48;

// adddecoder 的 aligned 为借用地址对齐档位：128MiB << aligned（128MiB / 256MiB / 512MiB / 1GiB）
constexpr uint32_t IT_DECODER_ALIGN_MAX = 3;
constexpr uint64_t IT_DECODER_ALIGN_BASE = 128ULL << 20;
constexpr uint64_t DecoderAlignBytes(uint32_t aligned)
{
    return IT_DECODER_ALIGN_BASE << aligned;
}

// HPA 按 (chip, mar, decoder) 划分窗口，与低地址 UBA 天然错开（mar 窗口间步长 2^61）：
// chip0 mar0（port0~3）0x8000_0000_0000_0000，chip0 mar1（port4~7）0xA000_0000_0000_0000，
// chip1 mar0（port0~3）0xC000_0000_0000_0000，chip1 mar1（port4~7）0xE000_0000_0000_0000。
// 每个 mar 有 cc 表(decoderId=0)与 nc 表(decoderId=1)，各自独立地址空间：
// cc 表每 (chip,mar) 2TB → 4 表/节点共 8TB；nc 表每 (chip,mar) 32TB → 4 表/节点共 128TB。
// mar 窗口内 cc 占低 2TB、nc 占高 32TB（每窗口 34TB）。
// 每张表 512 个 entry。entrySize 决定 entry 粒度：
// entry 表示 1GiB<<entrySize（0→1GiB … 10→1TiB），最小映射粒度 = entry/512。
// 每个 entry 至多分 4 个 block（映射片段，可跨 handle 共享），4 块用尽后 entry 剩余空间不能再用。
constexpr uint32_t IT_DECODERS_PER_MAR = 2;
constexpr uint32_t IT_DECODER_ENTRIES_PER_TABLE = 512;
constexpr uint32_t IT_DECODER_BLOCKS_PER_ENTRY = 4;
constexpr uint32_t IT_DECODER_GRAINS_PER_ENTRY = 512;
constexpr uint32_t IT_DECODER_ENTRY_SIZE_MAX = 10;
constexpr uint64_t IT_DECODER_ENTRY_BYTES_BASE = 1ULL << 30;
constexpr uint64_t DecoderEntryBytes(uint32_t entrySize)
{
    return IT_DECODER_ENTRY_BYTES_BASE << entrySize;
}
constexpr uint64_t DecoderMapGrain(uint32_t entrySize)
{
    return DecoderEntryBytes(entrySize) / IT_DECODER_GRAINS_PER_ENTRY;
}
constexpr uint64_t IT_HPA_BASE = 0x8000000000000000ULL;
constexpr uint64_t IT_HPA_MAR_STRIDE = 0x2000000000000000ULL; // mar 窗口间步长 2^61
constexpr uint64_t IT_HPA_CC_DECODER_SPACE = 2ULL << 40;      // 每张 cc 表 2TB
constexpr uint64_t IT_HPA_NC_DECODER_SPACE = 32ULL << 40;     // 每张 nc 表 32TB
constexpr uint64_t DecoderTableSpace(uint32_t decoderId)
{
    return decoderId == 0 ? IT_HPA_CC_DECODER_SPACE : IT_HPA_NC_DECODER_SPACE;
}
constexpr uint64_t IT_HPA_MAR_SPACE = IT_HPA_CC_DECODER_SPACE + IT_HPA_NC_DECODER_SPACE; // 每个 mar 窗口 34TB
constexpr uint32_t IT_HPA_WINDOW_COUNT = IT_CHIPS_PER_NODE * IT_MAR_PER_CHIP * IT_DECODERS_PER_MAR;

// 芯片地址空间归属：PA 范围须整体落在该芯片某一 mar 窗口内。
// 与内核 obmm import 的 ub_memory_validate_pa（PA 须属该 scna 的 UBMEM 地址空间）对应，
// 供 obmm stub import 校验与 decoder store 分配共用。
constexpr bool ChipCoversPa(uint32_t chipIndex, uint64_t pa, uint64_t len)
{
    for (uint32_t marId = 0; marId < IT_MAR_PER_CHIP; ++marId) {
        const uint64_t base = IT_CHIPS[chipIndex].hpaBase[marId];
        if (pa >= base && len > 0 && pa + len <= base + IT_HPA_MAR_SPACE) {
            return true;
        }
    }
    return false;
}

// 芯片第 marId 个 mar 窗口的 HPA 基址（decoder store 分配 HPA 的统一来源）
constexpr uint64_t ChipHpaWindowBase(uint32_t chipIndex, uint32_t marId)
{
    return IT_CHIPS[chipIndex].hpaBase[marId];
}

// 每张表的 entrySize 由表地址空间/表项数推导：取能覆盖单个表项空间的最小 1GiB<<n。
// cc 表 2TB/512 = 4GiB → entrySize=2（最小映射粒度 8MiB）；
// nc 表 32TB/512 = 64GiB → entrySize=6（最小映射粒度 128MiB）。
constexpr uint32_t DecoderEntrySizeForSpace(uint64_t tableSpace)
{
    uint32_t entrySize = 0;
    while (entrySize < IT_DECODER_ENTRY_SIZE_MAX &&
           DecoderEntryBytes(entrySize) * IT_DECODER_ENTRIES_PER_TABLE < tableSpace) {
        ++entrySize;
    }
    return entrySize;
}
constexpr uint32_t IT_DECODER_ENTRY_SIZE_CC = DecoderEntrySizeForSpace(IT_HPA_CC_DECODER_SPACE);
constexpr uint32_t IT_DECODER_ENTRY_SIZE_NC = DecoderEntrySizeForSpace(IT_HPA_NC_DECODER_SPACE);
constexpr uint32_t DecoderEntrySizeForDecoder(uint32_t decoderId)
{
    return decoderId == 0 ? IT_DECODER_ENTRY_SIZE_CC : IT_DECODER_ENTRY_SIZE_NC;
}
static_assert(DecoderEntryBytes(IT_DECODER_ENTRY_SIZE_CC) * IT_DECODER_ENTRIES_PER_TABLE == IT_HPA_CC_DECODER_SPACE,
              "cc table space must equal entries x entryBytes");
static_assert(DecoderEntryBytes(IT_DECODER_ENTRY_SIZE_NC) * IT_DECODER_ENTRIES_PER_TABLE == IT_HPA_NC_DECODER_SPACE,
              "nc table space must equal entries x entryBytes");

} // namespace ubse::it::infra

#endif // IT_CHIP_MODEL_H
