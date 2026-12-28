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

#include <gtest/gtest.h>

#include <cstring>

#include "ubse_ipc_common.h"

namespace ubse::ut::ipc {
// 校验审计用(moduleCode, opCode)->接口名映射: 已收录组合返回可读名, 同一opCode在不同模块下不串名, 未收录组合回退"unknown"
TEST(TestUbseIpcApiName, KnownPairReturnsReadableName)
{
    EXPECT_STREQ(UbseIpcApiName(UBSE_MEM, UBSE_MEM_CLI_NUMA_CREATE), "mem.cli_numa_create");
    EXPECT_STREQ(UbseIpcApiName(UBSE_MEM, UBSE_MEM_SHM_MIGRATE_CANCEL), "mem.shm_migrate_cancel");
    EXPECT_STREQ(UbseIpcApiName(UBSE_ELECTION, UBSE_ELECTION_QUERY_NODE_ID), "election.query_node_id");
    EXPECT_STREQ(UbseIpcApiName(UBSE_NODE, UBSE_CLUSTER_INFO), "node.cluster_info");
    EXPECT_STREQ(UbseIpcApiName(UBSE_LONG_LINK_REGISTER, UBSE_LONGLINK_FAULT_FD), "longlink.fault_fd");
    EXPECT_STREQ(UbseIpcApiName(UBSE_URMA, UBSE_URMA_QOS_CREATE), "urma.qos_create");
    EXPECT_STREQ(UbseIpcApiName(UBSE_NPU, UBSE_NPU_QUERY_PRODUCT_TYPE), "npu.query_product_type");
    EXPECT_STREQ(UbseIpcApiName(UBSE_AUDIT, UBSE_AUDIT_REPORT), "audit.report");
}

TEST(TestUbseIpcApiName, SameOpCodeInDifferentModulesResolvesByName)
{
    // 各模块操作码均从0x0001起编号, 仅按opCode查表会串名
    constexpr uint16_t firstOpCode = 0x0001;
    EXPECT_STREQ(UbseIpcApiName(UBSE_MEM, firstOpCode), "mem.fd_create");
    EXPECT_STREQ(UbseIpcApiName(UBSE_ELECTION, firstOpCode), "election.query_node_id");
    EXPECT_STREQ(UbseIpcApiName(UBSE_NODE, firstOpCode), "node.list");
    EXPECT_STREQ(UbseIpcApiName(UBSE_URMA, firstOpCode), "urma.qos_create");
    EXPECT_STREQ(UbseIpcApiName(UBSE_NPU, firstOpCode), "npu.test");
}

TEST(TestUbseIpcApiName, UnknownPairFallsBackToUnknown)
{
    // 未定义模块、操作码空洞、枚举哨兵值均不应命中映射表
    EXPECT_STREQ(UbseIpcApiName(0xFFFF, 0x0001), "unknown");
    EXPECT_STREQ(UbseIpcApiName(UBSE_MEM, 0x0009), "unknown");
    EXPECT_STREQ(UbseIpcApiName(UBSE_URMA, UBSE_URMA_BUTT), "unknown");
    EXPECT_STREQ(UbseIpcApiName(UBSE_URMA, 0xFFFF), "unknown");
}
} // namespace ubse::ut::ipc
