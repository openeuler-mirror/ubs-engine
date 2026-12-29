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

#include "mock_decoder_store.h"

#include <rapidjson/document.h>
#include <algorithm>
#include <sstream>

#include "it_chip_model.h"
#include "it_console_log.h"

namespace ubse::it::infra {

namespace {
constexpr const char* KEY_ADD = "huawei-vbussw-service:ub-memory-decoder";
constexpr const char* KEY_DELETE = "huawei-vbussw-service:ub-memory-decoder-delete";
constexpr const char* KEY_INVALID = "huawei-vbussw-service:ub-memory-decoder-invalid";
constexpr const char* KEY_HANDLE = "huawei-vbussw-service:ub-memory-handle";
constexpr const char* KEY_OUTPUT = "huawei-vbussw-service:output";

constexpr uint8_t HANDLE_TYPE_DEFAULT_USED_NODE = 0;
constexpr uint8_t HANDLE_TYPE_DYNAMIC_NODE = 1;
constexpr uint8_t HANDLE_TYPE_STATIC_USED_NODE = 2;
constexpr uint8_t HANDLE_TYPE_STATIC_MEM_POOL = 3;
constexpr uint8_t HANDLE_TYPE_ALL = 4;

constexpr uint8_t IMPORT_TYPE_NORMAL = 0;
constexpr uint8_t IMPORT_TYPE_STATIC_PREIMPORT = 1;
constexpr uint8_t IMPORT_TYPE_DYNAMIC_PREIMPORT = 2;
// 生产侧 UB_MEMORY_IMPORT_SHARE_TYPE：fd/share 共享类带此位，仅需最小粒度对齐；
// numa/addr 借用类不带，按 aligned 档位(128MiB<<aligned)对齐
constexpr uint64_t IMPORT_FLAG_SHARE_TYPE = 0x40;

constexpr uint64_t DECODER_PERMANENT_INVALID = 0;

// 地址借用最小映射粒度：与 obmm 基本粒度一致，允许小于单 grain 的段按占用块处理
constexpr uint64_t DECODER_MIN_MAP_SIZE = 1ULL << 21;

// window = (chipIndex * IT_MAR_PER_CHIP + marId) * IT_DECODERS_PER_MAR + decoderId
uint64_t HpaWindowBase(uint32_t window)
{
    const uint32_t marWindow = window / IT_DECODERS_PER_MAR;
    const uint32_t decoderIndex = window % IT_DECODERS_PER_MAR;
    const uint32_t chipIndex = marWindow / IT_MAR_PER_CHIP;
    const uint32_t marId = marWindow % IT_MAR_PER_CHIP;
    // nc 表从 cc 表地址空间之后起：mar 窗口内 cc 占低 2TB、nc 占高 32TB
    const uint64_t decoderOffset = decoderIndex == 0 ? 0 : IT_HPA_CC_DECODER_SPACE;
    return ChipHpaWindowBase(chipIndex, marId) + decoderOffset;
}

// entrySize 只决定表项粒度（单个表项可表达的地址空间 = 1GiB<<n），表实际拥有的地址空间
// 由 cc/nc 决定（DecoderTableSpace）：可用表项数 = 窗口大小 / entryBytes，再往后的
// entryIndex 会落进相邻 decoder 表的窗口；entryBytes 超过窗口（entrySize 过大）时表不可用。
// 表项数上限受 layout_ 第二维 IT_DECODER_ENTRIES_PER_TABLE 约束，entrySize 较小时需截断，
// 否则 layout_[window][entryIndex] 访问越界。
uint32_t UsableEntries(uint32_t entrySize, uint64_t tableSpace)
{
    const uint64_t usable = tableSpace / DecoderEntryBytes(entrySize);
    return static_cast<uint32_t>(std::min<uint64_t>(usable, IT_DECODER_ENTRIES_PER_TABLE));
}

bool ParseRoot(const std::string& body, const char* key, rapidjson::Document& doc, const rapidjson::Value** root)
{
    if (doc.Parse(body.c_str()).HasParseError() || !doc.IsObject() || !doc.HasMember(key) || !doc[key].IsObject()) {
        IT_LOG_WARN << "MockDecoderStore: failed to parse request for " << key << ", body=" << body;
        return false;
    }
    *root = &doc[key];
    return true;
}

uint64_t GetUint(const rapidjson::Value& obj, const char* key)
{
    if (!obj.HasMember(key)) {
        return 0;
    }
    const auto& value = obj[key];
    if (value.IsUint64()) {
        return value.GetUint64();
    }
    if (value.IsInt64()) {
        return value.GetInt64() > 0 ? static_cast<uint64_t>(value.GetInt64()) : 0;
    }
    if (value.IsString()) {
        try {
            return std::stoull(value.GetString());
        } catch (...) {
            return 0;
        }
    }
    return 0;
}

uint32_t GetHex(const rapidjson::Value& obj, const char* key)
{
    if (!obj.HasMember(key)) {
        return 0;
    }
    const auto& value = obj[key];
    if (!value.IsString()) {
        return static_cast<uint32_t>(GetUint(obj, key));
    }
    try {
        return static_cast<uint32_t>(std::stoul(value.GetString(), nullptr, 16));
    } catch (...) {
        return 0;
    }
}

struct EntryLocator {
    uint32_t slotId = 0;
    uint32_t ubpuId = 0;
    uint32_t iouId = 0;
    uint32_t marId = 0;
    uint32_t decoderId = 0;
};

EntryLocator ParseLocator(const rapidjson::Value& obj)
{
    EntryLocator loc;
    loc.slotId = static_cast<uint32_t>(GetUint(obj, "slot-id"));
    loc.ubpuId = static_cast<uint32_t>(GetUint(obj, "ubpu-id"));
    loc.iouId = static_cast<uint32_t>(GetUint(obj, "iou-id"));
    loc.marId = static_cast<uint32_t>(GetUint(obj, "mar-id"));
    loc.decoderId = static_cast<uint32_t>(GetUint(obj, "decoder-id"));
    return loc;
}

std::string FormatLocator(const EntryLocator& loc)
{
    return "slot=" + std::to_string(loc.slotId) + ", ubpu=" + std::to_string(loc.ubpuId) +
           ", iou=" + std::to_string(loc.iouId) + ", marId=" + std::to_string(loc.marId) +
           ", decoderId=" + std::to_string(loc.decoderId);
}

// 表项字段位宽：tokenId ≤ 20bit、dcna ≤ 16bit、(uba + size - 1) ≤ 48bit；
// 普通借用必须携带合法 uba，预引入以 uba=0 占位；size 须 ≥ 最小映射粒度(2MiB)并对齐，
// aligned 决定借用地址对齐档位(128MiB<<aligned)，超出 0~3 必然分配失败
bool CheckEntryLimits(uint64_t tokenId, uint32_t dstCna, uint64_t uba, uint64_t size, uint8_t importType,
                      uint64_t aligned, uint64_t capacity)
{
    if (tokenId > IT_DECODER_TOKEN_ID_MAX || dstCna > IT_DECODER_DCNA_MAX || aligned > IT_DECODER_ALIGN_MAX) {
        return false;
    }
    if (uba == 0) {
        if (importType == IMPORT_TYPE_NORMAL) {
            return false;
        }
    } else if (uba < IT_UBA_BASE || uba >= IT_UBA_LIMIT || uba % IT_UB_ADDR_GRANU != 0 || size > IT_UBA_LIMIT - uba) {
        return false;
    }
    // size 以 2MiB 为最小映射粒度；小于 grain 的段按占用 grain 内块处理（grain 剩余空间浪费属预期）
    return size >= DECODER_MIN_MAP_SIZE && size % DECODER_MIN_MAP_SIZE == 0 && size <= capacity;
}

uint8_t HandleTypeForImport(uint8_t importType)
{
    switch (importType) {
        case IMPORT_TYPE_STATIC_PREIMPORT:
            return HANDLE_TYPE_STATIC_MEM_POOL;
        case IMPORT_TYPE_DYNAMIC_PREIMPORT:
            return HANDLE_TYPE_DYNAMIC_NODE;
        case IMPORT_TYPE_NORMAL:
        default:
            return HANDLE_TYPE_DEFAULT_USED_NODE;
    }
}

std::string BuildAddResp(uint64_t hpa, uint64_t handle)
{
    std::ostringstream oss;
    oss << "{\"" << KEY_ADD << "\":{\"" << KEY_OUTPUT << "\":{\"result\":\"success\",\"hpa\":\"" << hpa
        << "\",\"handle\":\"" << handle << "\"}}}";
    return oss.str();
}

std::string BuildResultResp(const char* key, const char* result)
{
    std::ostringstream oss;
    oss << "{\"" << key << "\":{\"" << KEY_OUTPUT << "\":{\"result\":\"" << result << "\"}}}";
    return oss.str();
}
} // namespace

MockDecoderStore::MockDecoderStore()
{
    for (uint32_t window = 0; window < IT_HPA_WINDOW_COUNT; ++window) {
        entrySize_[window] = DecoderEntrySizeForDecoder(window % IT_DECODERS_PER_MAR);
    }
}

MockDecoderStore::Entry* MockDecoderStore::FindByHandle(uint64_t handle)
{
    for (auto& entry : entries_) {
        if (entry.handle == handle) {
            return &entry;
        }
    }
    return nullptr;
}

uint32_t MockDecoderStore::WindowOf(uint32_t ubpuId, uint32_t marId, uint32_t decoderId) const
{
    if (marId >= IT_MAR_PER_CHIP || decoderId >= IT_DECODERS_PER_MAR) {
        return IT_HPA_WINDOW_COUNT;
    }
    for (uint32_t chipIndex = 0; chipIndex < IT_CHIPS_PER_NODE; ++chipIndex) {
        if (IT_CHIPS[chipIndex].chipId == ubpuId) {
            return (chipIndex * IT_MAR_PER_CHIP + marId) * IT_DECODERS_PER_MAR + decoderId;
        }
    }
    return IT_HPA_WINDOW_COUNT;
}

bool MockDecoderStore::ValidLocator(uint32_t slotId, uint32_t ubpuId, uint32_t iouId, uint32_t marId,
                                    uint32_t decoderId) const
{
    // 每个节点的 decoder 表只存在于本节点的 slot 下
    if (slotId != localSlotId_ || WindowOf(ubpuId, marId, decoderId) >= IT_HPA_WINDOW_COUNT) {
        return false;
    }
    for (uint32_t i = 0; i < IT_CHIPS_PER_NODE; ++i) {
        if (IT_CHIPS[i].chipId == ubpuId) {
            return IT_CHIPS[i].dieId == iouId;
        }
    }
    return false;
}

bool MockDecoderStore::WindowHasEntries(uint32_t window) const
{
    return std::any_of(entries_.begin(), entries_.end(),
                       [window](const Entry& entry) { return entry.hpaWindow == window; });
}

bool MockDecoderStore::TripleExists(uint64_t tokenId, uint32_t dstCna, uint64_t uba, uint64_t excludeHandle) const
{
    return std::any_of(entries_.begin(), entries_.end(), [&](const Entry& entry) {
        return entry.handle != excludeHandle && entry.tokenId == tokenId && entry.dstCna == dstCna && entry.uba == uba;
    });
}

bool MockDecoderStore::LayoutFits(uint32_t window, uint64_t hpaOffset, uint64_t size) const
{
    const uint64_t entryBytes = DecoderEntryBytes(entrySize_[window]);
    uint64_t pos = hpaOffset;
    uint64_t remaining = size;
    while (remaining > 0) {
        const uint64_t entryIndex = pos / entryBytes;
        if (entryIndex >= UsableEntries(entrySize_[window], DecoderTableSpace(window % IT_DECODERS_PER_MAR))) {
            return false;
        }
        const uint64_t offset = pos % entryBytes;
        const uint64_t chunk = std::min(entryBytes - offset, remaining);
        const auto& layout = layout_[window][entryIndex];
        if (layout.blockCount >= IT_DECODER_BLOCKS_PER_ENTRY) {
            return false;
        }
        for (uint32_t i = 0; i < layout.blockCount; ++i) {
            const auto& block = layout.blocks[i];
            if (offset < block.offset + block.size && block.offset < offset + chunk) {
                return false;
            }
        }
        pos += chunk;
        remaining -= chunk;
    }
    return true;
}

void MockDecoderStore::LayoutTake(uint32_t window, uint64_t hpaOffset, uint64_t size)
{
    const uint64_t entryBytes = DecoderEntryBytes(entrySize_[window]);
    uint64_t pos = hpaOffset;
    uint64_t remaining = size;
    while (remaining > 0) {
        const uint64_t entryIndex = pos / entryBytes;
        const uint64_t offset = pos % entryBytes;
        const uint64_t chunk = std::min(entryBytes - offset, remaining);
        auto& layout = layout_[window][entryIndex];
        uint32_t insertAt = 0;
        while (insertAt < layout.blockCount && layout.blocks[insertAt].offset < offset) {
            ++insertAt;
        }
        for (uint32_t i = layout.blockCount; i > insertAt; --i) {
            layout.blocks[i] = layout.blocks[i - 1];
        }
        layout.blocks[insertAt] = Block{offset, chunk};
        ++layout.blockCount;
        pos += chunk;
        remaining -= chunk;
    }
}

void MockDecoderStore::LayoutRelease(uint32_t window, uint64_t hpaOffset, uint64_t size)
{
    const uint64_t entryBytes = DecoderEntryBytes(entrySize_[window]);
    uint64_t pos = hpaOffset;
    uint64_t remaining = size;
    while (remaining > 0) {
        const uint64_t entryIndex = pos / entryBytes;
        const uint64_t offset = pos % entryBytes;
        const uint64_t chunk = std::min(entryBytes - offset, remaining);
        auto& layout = layout_[window][entryIndex];
        for (uint32_t i = 0; i < layout.blockCount; ++i) {
            if (layout.blocks[i].offset != offset || layout.blocks[i].size != chunk) {
                continue;
            }
            for (uint32_t j = i + 1; j < layout.blockCount; ++j) {
                layout.blocks[j - 1] = layout.blocks[j];
            }
            --layout.blockCount;
            break;
        }
        pos += chunk;
        remaining -= chunk;
    }
}

bool MockDecoderStore::AllocHpa(uint32_t window, uint64_t size, uint64_t align, uint64_t& hpaOffset)
{
    if (window >= IT_HPA_WINDOW_COUNT) {
        return false;
    }
    const uint64_t entryBytes = DecoderEntryBytes(entrySize_[window]);
    const uint64_t capacity = DecoderTableSpace(window % IT_DECODERS_PER_MAR);
    const uint32_t usableEntries = UsableEntries(entrySize_[window], capacity);
    if (size > capacity || usableEntries == 0) {
        return false;
    }
    // 起点同时满足最小映射粒度和借用对齐(均为 2 的幂，取较大者)：窗口基址按 1GiB 对齐，
    // 表内偏移对齐即地址对齐；对齐空洞不可再用
    const uint64_t step = std::max(DecoderMapGrain(entrySize_[window]), align);
    for (uint32_t entryIndex = 0; entryIndex < usableEntries; ++entryIndex) {
        const auto& layout = layout_[window][entryIndex];
        uint64_t offset = 0;
        for (uint32_t gap = 0; gap <= layout.blockCount; ++gap) {
            const uint64_t gapStart = static_cast<uint64_t>(entryIndex) * entryBytes + offset;
            const uint64_t candidate = (gapStart + step - 1) / step * step;
            if (offset < entryBytes && candidate <= capacity - size && LayoutFits(window, candidate, size)) {
                LayoutTake(window, candidate, size);
                hpaOffset = candidate;
                return true;
            }
            if (gap < layout.blockCount) {
                offset = layout.blocks[gap].offset + layout.blocks[gap].size;
            }
        }
    }
    return false;
}

void MockDecoderStore::FreeHpa(const Entry& entry)
{
    if (entry.hpaWindow < IT_HPA_WINDOW_COUNT &&
        entry.hpaOffset < DecoderTableSpace(entry.hpaWindow % IT_DECODERS_PER_MAR)) {
        LayoutRelease(entry.hpaWindow, entry.hpaOffset, entry.size);
    }
}

void MockDecoderStore::RemoveEntry(const Entry& entry)
{
    const auto handle = entry.handle;
    const bool releaseToPool = entry.type == HANDLE_TYPE_STATIC_USED_NODE && entry.fromStaticPool;
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
        if (it->handle != handle) {
            continue;
        }
        if (releaseToPool) {
            it->type = HANDLE_TYPE_STATIC_MEM_POOL;
        } else {
            FreeHpa(*it);
            entries_.erase(it);
        }
        return;
    }
}

std::string MockDecoderStore::Add(const std::string& body)
{
    rapidjson::Document doc;
    const rapidjson::Value* root = nullptr;
    if (!ParseRoot(body, KEY_ADD, doc, &root)) {
        return BuildResultResp(KEY_ADD, "error");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const EntryLocator loc = ParseLocator(*root);
    const uint32_t window = WindowOf(loc.ubpuId, loc.marId, loc.decoderId);
    if (!ValidLocator(loc.slotId, loc.ubpuId, loc.iouId, loc.marId, loc.decoderId)) {
        IT_LOG_WARN << "MockDecoderStore: invalid decoder table " << FormatLocator(loc)
                    << ", localSlot=" << localSlotId_;
        return BuildResultResp(KEY_ADD, "error");
    }
    const uint64_t handle = GetUint(*root, "handle");
    const uint64_t size = GetUint(*root, "size");
    const uint32_t dstCna = GetHex(*root, "destination-cna");
    const uint64_t tokenId = GetUint(*root, "token-id");
    const uint64_t uba = GetUint(*root, "uba");
    const uint8_t importType = static_cast<uint8_t>(GetUint(*root, "import-type"));
    const uint64_t flag = GetUint(*root, "flag");
    const uint64_t aligned = GetUint(*root, "aligned");
    if (!CheckEntryLimits(tokenId, dstCna, uba, size, importType, aligned,
                          DecoderTableSpace(window % IT_DECODERS_PER_MAR))) {
        IT_LOG_WARN << "MockDecoderStore: decoder entry param invalid, " << FormatLocator(loc)
                    << ", tokenId=" << tokenId << ", dcna=0x" << std::hex << dstCna << std::dec << ", uba=" << uba
                    << ", size=" << size << ", aligned=" << aligned << ", entrySize=" << entrySize_[window];
        return BuildResultResp(KEY_ADD, "error");
    }

    Entry* existing = handle != 0 ? FindByHandle(handle) : nullptr;
    if (handle != 0 && existing == nullptr) {
        // 借用带 handle 表示复用预引入表项（ImportToAddDecoderEntry），
        // 表项不存在时不能另配新 hpa，否则预引入 PA 与 obmm PREIMPORT 导入不一致
        IT_LOG_WARN << "MockDecoderStore: reuse handle " << handle << " not found, " << FormatLocator(loc);
        return BuildResultResp(KEY_ADD, "error");
    }
    if (uba != 0 && TripleExists(tokenId, dstCna, uba, existing != nullptr ? existing->handle : 0)) {
        IT_LOG_WARN << "MockDecoderStore: duplicate (tokenId, dcna, uba) mapping, refuse to allocate another hpa, "
                    << FormatLocator(loc) << ", tokenId=" << tokenId << ", dcna=0x" << std::hex << dstCna << std::dec
                    << ", uba=" << uba;
        return BuildResultResp(KEY_ADD, "error");
    }
    if (existing != nullptr) {
        // 静态池句柄被借用消费，沿用原 handle/hpa，仅切换类型
        if (size != existing->size) {
            LayoutRelease(existing->hpaWindow, existing->hpaOffset, existing->size);
            if (!LayoutFits(existing->hpaWindow, existing->hpaOffset, size)) {
                LayoutTake(existing->hpaWindow, existing->hpaOffset, existing->size);
                IT_LOG_WARN << "MockDecoderStore: reuse handle " << handle << " cannot resize to " << size;
                return BuildResultResp(KEY_ADD, "error");
            }
            LayoutTake(existing->hpaWindow, existing->hpaOffset, size);
            existing->size = size;
        }
        if (existing->type == HANDLE_TYPE_STATIC_MEM_POOL) {
            existing->type = HANDLE_TYPE_STATIC_USED_NODE;
        }
        existing->dstCna = dstCna;
        existing->uba = uba;
        existing->tokenId = static_cast<uint32_t>(tokenId);
        IT_LOG_INFO << "MockDecoderStore: reuse handle " << existing->handle << ", hpa=" << existing->hpa
                    << ", type=" << static_cast<uint32_t>(existing->type) << ", tokenId=" << existing->tokenId
                    << ", dcna=0x" << std::hex << existing->dstCna << std::dec << ", uba=" << existing->uba;
        return BuildAddResp(existing->hpa, existing->handle);
    }

    Entry entry;
    entry.slotId = loc.slotId;
    entry.ubpuId = loc.ubpuId;
    entry.iouId = loc.iouId;
    entry.marId = loc.marId;
    entry.decoderId = loc.decoderId;
    entry.dstCna = dstCna;
    entry.tokenId = static_cast<uint32_t>(tokenId);
    entry.size = size;
    entry.uba = uba;
    entry.type = HandleTypeForImport(importType);
    entry.fromStaticPool = entry.type == HANDLE_TYPE_STATIC_MEM_POOL;
    entry.hpaWindow = window;
    const uint64_t align = (flag & IMPORT_FLAG_SHARE_TYPE) != 0 ? DecoderMapGrain(entrySize_[window]) :
                                                                  DecoderAlignBytes(static_cast<uint32_t>(aligned));
    if (!AllocHpa(window, size, align, entry.hpaOffset)) {
        IT_LOG_WARN << "MockDecoderStore: no free decoder entry for " << FormatLocator(loc) << ", size=" << size
                    << ", aligned=" << aligned << ", entrySize=" << entrySize_[window];
        return BuildResultResp(KEY_ADD, "error");
    }
    entry.hpa = HpaWindowBase(entry.hpaWindow) + entry.hpaOffset;
    entry.handle = nextHandle_++;
    entries_.push_back(entry);
    IT_LOG_INFO << "MockDecoderStore: add handle " << entry.handle << ", hpa=" << entry.hpa
                << ", hpaOffset=" << entry.hpaOffset << ", slot=" << entry.slotId << ", ubpu=" << entry.ubpuId
                << ", marId=" << entry.marId << ", decoderId=" << entry.decoderId
                << ", type=" << static_cast<uint32_t>(entry.type) << ", size=" << size << ", tokenId=" << entry.tokenId
                << ", dcna=0x" << std::hex << entry.dstCna << std::dec << ", uba=" << entry.uba
                << ", aligned=" << aligned;
    return BuildAddResp(entry.hpa, entry.handle);
}

std::string MockDecoderStore::Delete(const std::string& body)
{
    rapidjson::Document doc;
    const rapidjson::Value* root = nullptr;
    if (!ParseRoot(body, KEY_DELETE, doc, &root)) {
        return BuildResultResp(KEY_DELETE, "error");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (const EntryLocator loc = ParseLocator(*root);
        !ValidLocator(loc.slotId, loc.ubpuId, loc.iouId, loc.marId, loc.decoderId)) {
        IT_LOG_WARN << "MockDecoderStore: delete with invalid decoder table " << FormatLocator(loc)
                    << ", localSlot=" << localSlotId_;
        return BuildResultResp(KEY_DELETE, "error");
    }
    const uint64_t handle = GetUint(*root, "handle");
    if (const Entry* entry = FindByHandle(handle); entry != nullptr) {
        IT_LOG_INFO << "MockDecoderStore: delete handle " << handle << ", type=" << static_cast<uint32_t>(entry->type);
        RemoveEntry(*entry);
    }
    return BuildResultResp(KEY_DELETE, "success");
}

std::string MockDecoderStore::Invalidate(const std::string& body)
{
    rapidjson::Document doc;
    const rapidjson::Value* root = nullptr;
    if (!ParseRoot(body, KEY_INVALID, doc, &root)) {
        return BuildResultResp(KEY_INVALID, "error");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (const EntryLocator loc = ParseLocator(*root);
        !ValidLocator(loc.slotId, loc.ubpuId, loc.iouId, loc.marId, loc.decoderId)) {
        IT_LOG_WARN << "MockDecoderStore: invalidate with invalid decoder table " << FormatLocator(loc)
                    << ", localSlot=" << localSlotId_;
        return BuildResultResp(KEY_INVALID, "error");
    }
    const uint64_t handle = GetUint(*root, "handle");
    const uint64_t invalidType = GetUint(*root, "invalid-type");
    // 永久无效回收表项；暂时无效/恢复有效保持表项，等待后续状态迁移
    if (invalidType == DECODER_PERMANENT_INVALID) {
        auto it = std::find_if(entries_.begin(), entries_.end(),
                               [handle](const Entry& entry) { return entry.handle == handle; });
        if (it != entries_.end()) {
            IT_LOG_INFO << "MockDecoderStore: invalidate handle " << handle << " permanently";
            FreeHpa(*it);
            entries_.erase(it);
        }
    }
    return BuildResultResp(KEY_INVALID, "success");
}

std::string MockDecoderStore::QueryHandles(const std::string& body)
{
    rapidjson::Document doc;
    const rapidjson::Value* root = nullptr;
    if (!ParseRoot(body, KEY_HANDLE, doc, &root)) {
        return BuildResultResp(KEY_HANDLE, "error");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const EntryLocator loc = ParseLocator(*root);
    if (!ValidLocator(loc.slotId, loc.ubpuId, loc.iouId, loc.marId, loc.decoderId)) {
        IT_LOG_WARN << "MockDecoderStore: query with invalid decoder table " << FormatLocator(loc)
                    << ", localSlot=" << localSlotId_;
        return BuildResultResp(KEY_HANDLE, "error");
    }
    const auto queryType = static_cast<uint8_t>(GetUint(*root, "type"));

    std::string array;
    for (const auto& entry : entries_) {
        if (entry.slotId != loc.slotId || entry.ubpuId != loc.ubpuId || entry.iouId != loc.iouId ||
            entry.marId != loc.marId || entry.decoderId != loc.decoderId) {
            continue;
        }
        if (queryType != HANDLE_TYPE_ALL && entry.type != queryType) {
            continue;
        }
        if (!array.empty()) {
            array += ",";
        }
        // entry/block 下标按该表 entrySize 由 hpaOffset 反推，block 下标 = entry 内偏移/最小映射粒度
        const uint64_t entryBytes = DecoderEntryBytes(entrySize_[entry.hpaWindow]);
        const uint64_t grain = DecoderMapGrain(entrySize_[entry.hpaWindow]);
        const uint64_t endOffset = entry.hpaOffset + entry.size - 1;
        array += "{\"handle\":\"" + std::to_string(entry.handle) + "\",\"hpa\":\"" + std::to_string(entry.hpa) +
                 "\",\"size\":\"" + std::to_string(entry.size) +
                 "\",\"entry-start-index\":" + std::to_string(entry.hpaOffset / entryBytes) +
                 ",\"entry-end-index\":" + std::to_string(endOffset / entryBytes) +
                 ",\"block-start-index\":" + std::to_string((entry.hpaOffset % entryBytes) / grain) +
                 ",\"block-end-index\":" + std::to_string((endOffset % entryBytes) / grain) +
                 ",\"type\":" + std::to_string(static_cast<uint32_t>(entry.type)) + "}";
    }

    std::ostringstream oss;
    oss << "{\"" << KEY_HANDLE << "\":{\"" << KEY_OUTPUT << "\":{\"ub-memory-handles\":{";
    if (!array.empty()) {
        oss << "\"ub-memory-handle\":[" << array << "]";
    }
    oss << "}}}}";
    return oss.str();
}

void MockDecoderStore::SetEntrySize(uint32_t ubpuId, uint32_t marId, uint32_t decoderId, uint32_t entrySize)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const uint32_t window = WindowOf(ubpuId, marId, decoderId);
    if (window >= IT_HPA_WINDOW_COUNT) {
        IT_LOG_WARN << "MockDecoderStore: invalid decoder table, ubpu=" << ubpuId << ", marId=" << marId
                    << ", decoderId=" << decoderId;
        return;
    }
    // entry 排列随 entrySize 改变，该表已有表项时不允许重配
    if (WindowHasEntries(window)) {
        IT_LOG_WARN << "MockDecoderStore: ignore entrySize=" << entrySize << " for window " << window
                    << " while entries exist";
        return;
    }
    if (entrySize > IT_DECODER_ENTRY_SIZE_MAX) {
        IT_LOG_WARN << "MockDecoderStore: invalid entrySize=" << entrySize << ", use " << IT_DECODER_ENTRY_SIZE_MAX;
        entrySize = IT_DECODER_ENTRY_SIZE_MAX;
    }
    entrySize_[window] = entrySize;
    IT_LOG_INFO << "MockDecoderStore: window " << window << " entrySize=" << entrySize
                << ", entryBytes=" << DecoderEntryBytes(entrySize) << ", mapGrain=" << DecoderMapGrain(entrySize);
}

void MockDecoderStore::SetEntrySize(uint32_t entrySize)
{
    std::lock_guard<std::mutex> lock(mutex_);
    // entry 排列随 entrySize 改变，已有表项时不允许重配
    if (!entries_.empty()) {
        IT_LOG_WARN << "MockDecoderStore: ignore entrySize=" << entrySize << " while entries exist";
        return;
    }
    if (entrySize > IT_DECODER_ENTRY_SIZE_MAX) {
        IT_LOG_WARN << "MockDecoderStore: invalid entrySize=" << entrySize << ", use " << IT_DECODER_ENTRY_SIZE_MAX;
        entrySize = IT_DECODER_ENTRY_SIZE_MAX;
    }
    for (uint32_t window = 0; window < IT_HPA_WINDOW_COUNT; ++window) {
        entrySize_[window] = entrySize;
    }
    IT_LOG_INFO << "MockDecoderStore: all tables entrySize=" << entrySize
                << ", entryBytes=" << DecoderEntryBytes(entrySize) << ", mapGrain=" << DecoderMapGrain(entrySize);
}

} // namespace ubse::it::infra
