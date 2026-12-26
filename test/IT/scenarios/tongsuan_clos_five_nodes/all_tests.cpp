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

#include "scenario.h"
#include "tests/mem_borrow/mem_borrow_cases.h"

using ubse::it::infra::TongsuanClosFiveNodesScenario;

// P0-Clos-Fd-Sdk-Borrow-Ok-01: CLOS FD 01级借用（SDK入口，节点1借入节点2 chip0）
TEST_F(TongsuanClosFiveNodesScenario, P0ClosFdSdkBorrowOk01)
{
    ubse::it::tests::mem_borrow::RunP0ClosFdSdkBorrowOk01(Cluster());
}

// P0-Clos-Fd-Cli-Borrow-Ok-01: CLOS FD 01级借用（CLI入口，节点1自动调度）
TEST_F(TongsuanClosFiveNodesScenario, P0ClosFdCliBorrowOk01)
{
    ubse::it::tests::mem_borrow::RunP0ClosFdCliBorrowOk01(Cluster());
}

// P0-Clos-Numa-Sdk-Borrow-Ok-01: CLOS NUMA 01级借用（SDK入口，节点1借入节点3 chip0）
TEST_F(TongsuanClosFiveNodesScenario, P0ClosNumaSdkBorrowOk01)
{
    ubse::it::tests::mem_borrow::RunP0ClosNumaSdkBorrowOk01(Cluster());
}

// P0-Clos-Numa-Cli-Borrow-Ok-01: CLOS NUMA 01级借用（CLI入口，节点1自动调度）
TEST_F(TongsuanClosFiveNodesScenario, P0ClosNumaCliBorrowOk01)
{
    ubse::it::tests::mem_borrow::RunP0ClosNumaCliBorrowOk01(Cluster());
}

// P0-Clos-Decoder-Table-Full-01: CLOS 填满借入端 cc decoder 表项与边界（4TiB/8请求→满载失败→释放复用）
TEST_F(TongsuanClosFiveNodesScenario, P0ClosDecoderTableFull01)
{
    ubse::it::tests::mem_borrow::RunP0ClosDecoderTableFull01(Cluster());
}
