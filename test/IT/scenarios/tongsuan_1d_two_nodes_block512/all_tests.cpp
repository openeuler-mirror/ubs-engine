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

using ubse::it::infra::Tongsuan1dTwoNodesBlock512Scenario;

// ==================== UMMU TID/ATE 表容量（blockSize=512MiB） ====================

// P0-UmmuAteFullLargeBlock-Borrow-01: 512MiB block 下 256GiB 借用导出 512 次，
// ATE 段占满 128K（granule=0 → 2MiB/段）、TID 仅用 512（余 512），验证
// blockSize 对 TID/ATE 解耦的依赖与全尺寸 ATE 位图占满/恢复
TEST_F(Tongsuan1dTwoNodesBlock512Scenario, P0UmmuAteFullLargeBlockBorrow01)
{
    ubse::it::tests::mem_borrow::RunP0UmmuAteFullLargeBlockBorrow01(Cluster());
}
