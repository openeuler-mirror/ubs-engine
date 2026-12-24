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

#pragma once

#include <map>
#include <string>
#include <vector>

#include "ubse_mem_controller.h"
#include "process_mem_pid_bridge.h"

namespace ubse::mem::controller {
void MockSetDebtInfos(const std::vector<UbseNumaMemoryDebtInfo>& infos);
void MockSetImportDebtInfos(const std::vector<UbseNumaMemoryImportDebtInfo>& infos);
void MockClearDebtInfos();
void MockSetNumaCreateError(uint32_t err);
void MockSetNumaCreateErrorOnce(uint32_t err);
// 模拟调度器 size 不足: opt.size 超过上限时返回 803(size 超出所有可借节点容量), 0 表示关闭
void MockSetNumaCreateFailAboveSize(uint64_t sizeBytes);
uint64_t MockGetNumaCreateCallCount();
void MockSetNumaDeleteError(uint32_t err);
void MockSetNumaDeleteErrorOnce(uint32_t err);
uint32_t MockGetNumaDeleteCallCount();
void MockSetDebtInfoWithNodeError(uint32_t err);
void MockSetNumaCreateDesc(int64_t numaId, uint32_t exportSlotId, uint64_t size);
std::string MockGetLastNumaCreateName();
uint64_t MockGetLastNumaCreateSize();
void MockBlockNumaCreate();
void MockReleaseNumaCreate();
bool MockWaitNumaCreateEntered(int timeoutMs);
void MockBlockNumaDelete();
void MockReleaseNumaDelete();
bool MockWaitNumaDeleteEntered(int timeoutMs);
void MockResetAllErrors();

void MockSetNodeNumaInfos(const std::vector<UbseNodeNumaInfo>& infos);
std::string MockGetLastNumaDeleteName();
void MockAdjustNodeFree(uint64_t deltaBytes);
} // namespace ubse::mem::controller

namespace ubse::com {
struct MockRpcSendRecord {
    std::string address;
    std::string payload;
};
void MockResetRpcState();
const std::vector<MockRpcSendRecord>& MockGetRpcSendRecords();
} // namespace ubse::com

namespace ubse::nodeController {
void MockSetCurrentNodeId(const std::string& nodeId);
void MockResetCurrentNodeId();
} // namespace ubse::nodeController

namespace ubse::task_executor {
void MockSetExecutorAsync(bool async);
void MockWaitExecutorIdle();
} // namespace ubse::task_executor

namespace ubse::log {
// 测试期日志捕获: 每条 UBSE_LOG 语句在表达式结束时作为一条记录落盘
void MockClearLogs();
std::vector<std::string> MockGetLogs();
bool MockHasLogContaining(const std::string& substr);
} // namespace ubse::log

namespace ubse::config {
void MockSetFilterRootProcess(bool enabled);
// 插件配置项桩: section -> (key -> 原始字符串); 按 (section, key) 匹配, 不在表内的按键缺失处理
// (返回对应错误码, 不改写入参)
void MockSetConfValues(const std::map<std::string, std::map<std::string, std::string>>& values);
void MockClearConfValues();
// RAII 守卫：在用例体内关闭 filter_root_process，使以 root 运行时 getpid() 也能被纳入受管缓存，
// 作用域结束时恢复默认值（true），避免影响其它依赖 root 过滤行为的用例。
class ScopedRootFilterDisabled {
public:
    ScopedRootFilterDisabled()
    {
        MockSetFilterRootProcess(false);
    }
    ~ScopedRootFilterDisabled()
    {
        MockSetFilterRootProcess(true);
    }
    ScopedRootFilterDisabled(const ScopedRootFilterDisabled&) = delete;
    ScopedRootFilterDisabled& operator=(const ScopedRootFilterDisabled&) = delete;
};
} // namespace ubse::config

namespace ubse::storage {
void MockSetStoragePutError(uint32_t err);
void MockSetStorageQueryError(uint32_t err);
void MockSetStorageDeleteError(uint32_t err);
void MockSetStorageListError(uint32_t err);
void MockSetStorageKeys(const std::vector<std::string>& keys);
void MockSetStorageQueryPayload(const std::string& keyPrefix, const std::string& key,
                                const std::vector<uint8_t>& payload);
void MockResetStorageErrors();
} // namespace ubse::storage
