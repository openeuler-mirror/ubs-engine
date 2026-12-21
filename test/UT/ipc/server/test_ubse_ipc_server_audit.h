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

#ifndef TEST_UBSE_IPC_SERVER_AUDIT_H
#define TEST_UBSE_IPC_SERVER_AUDIT_H

#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <vector>

#include "ubse_ipc_server.h"

namespace ubse::ut::ipc {
using namespace ubse::ipc;

// daemon侧请求级审计: 以假的libaudit初始化审计模块, 使daemon写出的审计记录可被用例捕获
class TestUbseIpcServerAudit : public testing::Test {
public:
    void SetUp() override;
    void TearDown() override;

    // 假audit_log_user_message的记录入口, 可被工作线程调用
    static void AppendRecord(const std::string& record);
    // 捕获到的以prefix开头的审计记录(已去掉末尾换行)
    std::vector<std::string> RecordsWithPrefix(const std::string& prefix) const;
    // 等待以prefix开头的记录达到count条: CLI聚合记录由扫描线程在进程空闲后延迟落盘
    bool WaitRecords(const std::string& prefix, size_t count, int timeoutMs);

protected:
    std::unique_ptr<UbseIpcServer> server;
};
} // namespace ubse::ut::ipc
#endif // TEST_UBSE_IPC_SERVER_AUDIT_H
