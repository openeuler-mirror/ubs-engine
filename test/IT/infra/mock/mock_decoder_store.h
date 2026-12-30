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

#ifndef MOCK_DECODER_STORE_H
#define MOCK_DECODER_STORE_H

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "it_chip_model.h"

namespace ubse::it::infra {

/**
 * @brief LCNE decoder 表的有状态 mock：表由 (slot, ubpu, iou, mar, cc/nc) 定位，
 *        add 请求携带 (tokenId, dcna, uba) 三元组，按表分配 hpa 作为返回值并落表，
 *        delete/invalid 回收，handle 查询返回当前表项。daemon 重启时 mock 仍存活，
 *        Node READY 的 CycleCheckDecoderHandle 才能看到与本地导入对象一致的 handle。
 */
class MockDecoderStore {
public:
    MockDecoderStore();

    std::string Add(const std::string& body);
    std::string Delete(const std::string& body);
    std::string Invalidate(const std::string& body);
    std::string QueryHandles(const std::string& body);

    void SetLocalSlotId(uint32_t slotId)
    {
        localSlotId_ = slotId;
    }

    // entrySize(0~10) 决定 entry 粒度 1GiB<<n 与最小映射粒度 entry/512；表拥有地址空间由
    // cc(2TB)/nc(32TB) 决定，可用表项数 = 表空间/entryBytes。默认按各表地址空间/表项数推导，
    // 须在目标表产生表项前设置
    void SetEntrySize(uint32_t ubpuId, uint32_t marId, uint32_t decoderId, uint32_t entrySize);
    void SetEntrySize(uint32_t entrySize);

private:
    struct Block {
        uint64_t offset = 0; // entry 内偏移，按最小映射粒度对齐
        uint64_t size = 0;
    };

    // 每个 entry 至多 IT_DECODER_BLOCKS_PER_ENTRY 个 block；不同 handle 可共享同一 entry 的不同 block
    struct TableEntryLayout {
        Block blocks[IT_DECODER_BLOCKS_PER_ENTRY];
        uint32_t blockCount = 0;
    };

    struct Entry {
        uint32_t slotId = 0;
        uint32_t ubpuId = 0;
        uint32_t iouId = 0;
        uint32_t marId = 0;
        uint32_t decoderId = 0;
        uint32_t dstCna = 0;
        uint32_t tokenId = 0;
        uint64_t handle = 0;
        uint64_t hpa = 0;
        uint64_t size = 0;
        uint64_t uba = 0;
        uint32_t hpaWindow = 0;
        uint64_t hpaOffset = 0; // 表窗口内偏移，hpa = 窗口基址 + hpaOffset
        uint8_t type = 0;
        // 静态内存池(3)转给借用(2)后，归还时要回到池里
        bool fromStaticPool = false;
    };

    Entry* FindByHandle(uint64_t handle);
    // window = (chipIndex * IT_MAR_PER_CHIP + marId) * IT_DECODERS_PER_MAR + decoderId，
    // ubpu/mar/decoder 非法时返回 IT_HPA_WINDOW_COUNT
    uint32_t WindowOf(uint32_t ubpuId, uint32_t marId, uint32_t decoderId) const;
    // slot 须为本节点，(ubpu, iou) 须为模型内 (chipId, dieId) 对，mar/decoder 在范围内
    bool ValidLocator(uint32_t slotId, uint32_t ubpuId, uint32_t iouId, uint32_t marId, uint32_t decoderId) const;
    bool WindowHasEntries(uint32_t window) const;
    // 同一 (tokenId, dcna, uba) 只允许一条表项，避免一次映射拿到两个 hpa；uba=0 为预引入占位，不参与
    bool TripleExists(uint64_t tokenId, uint32_t dstCna, uint64_t uba, uint64_t excludeHandle) const;
    // 在指定表内按最小映射粒度找连续空间并占用各 entry 的 block，起点须按 align 对齐；
    // 跨 entry 的 block 名额不足或空间不足返回 false
    bool AllocHpa(uint32_t window, uint64_t size, uint64_t align, uint64_t& hpaOffset);
    bool LayoutFits(uint32_t window, uint64_t hpaOffset, uint64_t size) const;
    void LayoutTake(uint32_t window, uint64_t hpaOffset, uint64_t size);
    void LayoutRelease(uint32_t window, uint64_t hpaOffset, uint64_t size);
    void FreeHpa(const Entry& entry);
    void RemoveEntry(const Entry& entry);

    std::mutex mutex_;
    std::vector<Entry> entries_;
    // 表窗口内每个 entry 的 block 占用；entry 数 × 每 entry block 槽
    TableEntryLayout layout_[IT_HPA_WINDOW_COUNT][IT_DECODER_ENTRIES_PER_TABLE];
    uint32_t entrySize_[IT_HPA_WINDOW_COUNT] = {};
    uint32_t localSlotId_ = 1;
    uint64_t nextHandle_ = 0x1000;
};

} // namespace ubse::it::infra

#endif // MOCK_DECODER_STORE_H
