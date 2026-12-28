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

#ifndef IT_OBMM_STUB_CONTROL_H
#define IT_OBMM_STUB_CONTROL_H

#include <atomic>
#include <cstdint>

#include "it_chip_model.h"

namespace ubse::it::infra {

/**
 * @brief Shared-memory control block between IT test process and obmm_stub.so.
 *
 * One instance per node, mapped via shm_open("/obmm_stub_<nodeId>").
 * The test process creates and writes the block; the daemon (with
 * LD_PRELOAD'd obmm_stub) maps it read-write and consults it on every
 * obmm_* call. Reads are atomic loads (~10ns), suitable for the high
 * call frequency of obmm interfaces.
 *
 * Layout:
 *   - magic:     sanity check for successful mmap (0xDEADBEEF when initialized)
 *   - failMask:  bit i set => operation i should fail (see OpIndex below)
 *   - errnoVal:  errno value set by stub when returning failure
 *   - count[i]:  per-op remaining failure count. 0 = persistent failure;
 *                >0 = fail N times then auto-recover. Atomically decremented.
 *   - delayMs[i]: per-op delay in milliseconds. 0 = no delay; >0 = sleep
 *                before the op returns. Runtime-adjustable via atomic store.
 *
 * Bit assignment (must match OpIndex in obmm_stub.cpp):
 *   bit 0: export
 *   bit 1: unexport
 *   bit 2: import
 *   bit 3: unimport
 *   bit 4: export_useraddr
 *   bit 5: query_pa
 *   bit 6: preimport
 *   bit 7: unpreimport
 *   bit 8: switch_begin_import
 *   bit 9: switch_begin_export
 *   bit 10: switch_end
 */
struct ObmmStubControl {
    static constexpr uint32_t MAGIC = 0xDEADBEEFu;
    static constexpr uint32_t OP_COUNT = 11;

    std::atomic<uint32_t> magic{0};
    std::atomic<uint32_t> failMask{0};
    std::atomic<int32_t> errnoVal{0};
    std::atomic<uint32_t> count[OP_COUNT]{};
    std::atomic<uint32_t> delayMs[OP_COUNT]{};

    // UMMU 模型：TID 表与 ATE 位图（均为提供方 export 侧容量），每 chip 一张。
    // 硬件语义：每次 export 经 ummu_core_alloc_tdev 分配一个 TID（tdev 表项），表满返回 NULL →
    // export -EPERM；提供方片上翻译表经 alloc_and_fill_entry 占一个 ATE，位图满 → export -ENOSPC。
    // 导入侧无表项分配（内核直接映射 PA，tid=0）。capacity 0 表示不限（默认，兼容既有用例）；
    // 表满为结构性持续失败，须释放表项后恢复，与 failMask/count 的瞬态注入相互独立。
    std::atomic<uint32_t> tidCapacity[IT_CHIPS_PER_NODE]{};
    std::atomic<uint32_t> tidUsed[IT_CHIPS_PER_NODE]{};
    std::atomic<uint32_t> ateCapacity[IT_CHIPS_PER_NODE]{};
    std::atomic<uint32_t> ateUsed[IT_CHIPS_PER_NODE]{};

    /** Bit positions for failMask. */
    enum OpBit : uint32_t
    {
        OP_EXPORT = 0,
        OP_UNEXPORT = 1,
        OP_IMPORT = 2,
        OP_UNIMPORT = 3,
        OP_EXPORT_USERADDR = 4,
        OP_QUERY_PA = 5,
        OP_PREIMPORT = 6,
        OP_UNPREIMPORT = 7,
        OP_SWITCH_BEGIN_IMPORT = 8,
        OP_SWITCH_BEGIN_EXPORT = 9,
        OP_SWITCH_END = 10,
    };
};

} // namespace ubse::it::infra

#endif // IT_OBMM_STUB_CONTROL_H
