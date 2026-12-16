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

#include "test_ubse_mem_controller_master_online_handler.h"
#include <mockcpp/mockcpp.hpp>
#include "ubse_mem_controller_fault_handle.h"
#include "ubse_mem_controller_master_online_handler.h"
#include "ubse_mem_global_ledger_summary_store.h"
#include "ubse_node_controller.h"

namespace ubse::mem_controller::ut {
using namespace ubse::nodeController;
using namespace ubse::mem::controller;

void TestUbseMemControllerMasterOnlineHandler::SetUp()
{
    Test::SetUp();
}
void TestUbseMemControllerMasterOnlineHandler::TearDown()
{
    UbseGlobalLedgerSummaryStore::GetInstance().Clear();
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestUbseMemControllerMasterOnlineHandler, MasterOnlineHandler)
{
    UbseElectionEventType type;
    UBSE_ID_TYPE nodeId;
    EXPECT_NO_THROW(UbseMemControllerMasterOnlineHandler::MasterOnlineHandler(type, nodeId));
}

TEST_F(TestUbseMemControllerMasterOnlineHandler, Uninitial)
{
    EXPECT_NO_THROW(UbseMemControllerMasterOnlineHandler::Uninitial());
}

TEST_F(TestUbseMemControllerMasterOnlineHandler, HandleGlobalMasterOnline_ClearsStoreAndSeedsClosFaultCleanup)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    UbseGlobalLedgerSummaryItem item{};
    item.name = "stale_before_takeover";
    item.importNodeId = "2";
    store.PutNodeFdImportItem("2", item);

    MOCKER_CPP(&UbseMemFaultManager::SeedClosFaultCleanupOnTakeover).expects(once());
    ubse::nodeController::UbseNodeInfo emptyNode{};
    MOCKER_CPP(&UbseNodeController::GetCurNode).stubs().will(returnValue(emptyNode));

    EXPECT_EQ(UBSE_OK, UbseMemControllerMasterOnlineHandler::HandleGlobalMasterOnline("global-master"));
    UbseGlobalLedgerSummaryItem out{};
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetFdImportItem("stale_before_takeover", "2", out));
}
} // namespace ubse::mem_controller::ut