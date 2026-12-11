/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025. All rights reserved.
 *
 * ubs-engine is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#include "test_vm_mem_adapter.h"

#include <string>
#include <unordered_map>
#include <unordered_set>

#include <mockcpp/GlobalMockObject.h>
#include <mockcpp/mokc.h>

#include "ubse_error.h"
#include "ubse_mem_controller.h"
#include "vm_error.h"
#include "vm_mem_adapter.h"

using namespace vm;
using namespace vm::overcommit;
using namespace ubse::mem::controller;

namespace ubse::ut::vm {

TestVmMemAdapter::TestVmMemAdapter() = default;

void TestVmMemAdapter::SetUp()
{
    Test::SetUp();
}

void TestVmMemAdapter::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

UbseResult ControllerFailStub(std::vector<UbseNumaMemoryImportDebtInfo>&)
{
    return 1U;
}

UbseResult ControllerEmptyStub(std::vector<UbseNumaMemoryImportDebtInfo>&)
{
    return UBSE_OK;
}

UbseResult ControllerAllMatchedStub(std::vector<UbseNumaMemoryImportDebtInfo>& debtInfos)
{
    UbseNumaMemoryImportDebtInfo first;
    first.name = "id-1";
    first.remoteNumaId = 7;
    debtInfos.push_back(first);
    UbseNumaMemoryImportDebtInfo second;
    second.name = "id-2";
    second.remoteNumaId = 9;
    debtInfos.push_back(second);
    return UBSE_OK;
}

UbseResult ControllerMissingIdStub(std::vector<UbseNumaMemoryImportDebtInfo>& debtInfos)
{
    UbseNumaMemoryImportDebtInfo only;
    only.name = "id-1";
    only.remoteNumaId = 7;
    debtInfos.push_back(only);
    return UBSE_OK;
}

UbseResult ControllerExtraEntryStub(std::vector<UbseNumaMemoryImportDebtInfo>& debtInfos)
{
    UbseNumaMemoryImportDebtInfo matched;
    matched.name = "id-1";
    matched.remoteNumaId = 5;
    debtInfos.push_back(matched);
    UbseNumaMemoryImportDebtInfo extra;
    extra.name = "unrelated";
    extra.remoteNumaId = 6;
    debtInfos.push_back(extra);
    return UBSE_OK;
}

UbseResult ControllerNegativeNumaStub(std::vector<UbseNumaMemoryImportDebtInfo>& debtInfos)
{
    UbseNumaMemoryImportDebtInfo info;
    info.name = "id-neg";
    info.remoteNumaId = -1;
    debtInfos.push_back(info);
    return UBSE_OK;
}

TEST_F(TestVmMemAdapter, GetMemoryRemoteNumaIds_WhenControllerFails_ReturnsError)
{
    std::unordered_set<std::string> borrowIds{"id-1"};
    std::unordered_map<std::string, uint16_t> borrowIdMaps{};
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).stubs().will(invoke(ControllerFailStub));
    auto ret = VmMemAdapter::GetMemoryRemoteNumaIds(borrowIds, borrowIdMaps);
    EXPECT_EQ(ret, VM_ERROR);
    EXPECT_EQ(borrowIdMaps.size(), 0);
}

TEST_F(TestVmMemAdapter, GetMemoryRemoteNumaIds_WhenAllIdsMatched_ReturnsOkAndMapsNumaIds)
{
    std::unordered_set<std::string> borrowIds{"id-1", "id-2"};
    std::unordered_map<std::string, uint16_t> borrowIdMaps{};
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).stubs().will(invoke(ControllerAllMatchedStub));
    auto ret = VmMemAdapter::GetMemoryRemoteNumaIds(borrowIds, borrowIdMaps);
    ASSERT_EQ(ret, VM_OK);
    ASSERT_EQ(borrowIdMaps.size(), 2);
    EXPECT_EQ(borrowIdMaps["id-1"], 7);
    EXPECT_EQ(borrowIdMaps["id-2"], 9);
}

TEST_F(TestVmMemAdapter, GetMemoryRemoteNumaIds_WhenSomeIdMissing_ReturnsWarn)
{
    std::unordered_set<std::string> borrowIds{"id-1", "id-missing"};
    std::unordered_map<std::string, uint16_t> borrowIdMaps{};
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).stubs().will(invoke(ControllerMissingIdStub));
    auto ret = VmMemAdapter::GetMemoryRemoteNumaIds(borrowIds, borrowIdMaps);
    EXPECT_EQ(ret, VM_WARN);
    ASSERT_EQ(borrowIdMaps.size(), 1);
    EXPECT_EQ(borrowIdMaps["id-1"], 7);
    EXPECT_EQ(borrowIdMaps.count("id-missing"), 0);
}

TEST_F(TestVmMemAdapter, GetMemoryRemoteNumaIds_WhenBorrowIdsEmpty_ReturnsOk)
{
    std::unordered_set<std::string> borrowIds{};
    std::unordered_map<std::string, uint16_t> borrowIdMaps{};
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).stubs().will(invoke(ControllerEmptyStub));
    auto ret = VmMemAdapter::GetMemoryRemoteNumaIds(borrowIds, borrowIdMaps);
    EXPECT_EQ(ret, VM_OK);
    EXPECT_EQ(borrowIdMaps.size(), 0);
}

TEST_F(TestVmMemAdapter, GetMemoryRemoteNumaIds_WhenDebtHasExtraEntries_IgnoresExtra)
{
    std::unordered_set<std::string> borrowIds{"id-1"};
    std::unordered_map<std::string, uint16_t> borrowIdMaps{};
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).stubs().will(invoke(ControllerExtraEntryStub));
    auto ret = VmMemAdapter::GetMemoryRemoteNumaIds(borrowIds, borrowIdMaps);
    ASSERT_EQ(ret, VM_OK);
    ASSERT_EQ(borrowIdMaps.size(), 1);
    EXPECT_EQ(borrowIdMaps["id-1"], 5);
    EXPECT_EQ(borrowIdMaps.count("unrelated"), 0);
}

TEST_F(TestVmMemAdapter, GetMemoryRemoteNumaIds_WhenRemoteNumaIdNegative_CastsToUint16)
{
    std::unordered_set<std::string> borrowIds{"id-neg"};
    std::unordered_map<std::string, uint16_t> borrowIdMaps{};
    MOCKER(UbseGetNumaMemImportDebtInfoWithLocalNode).stubs().will(invoke(ControllerNegativeNumaStub));
    auto ret = VmMemAdapter::GetMemoryRemoteNumaIds(borrowIds, borrowIdMaps);
    ASSERT_EQ(ret, VM_OK);
    ASSERT_EQ(borrowIdMaps.size(), 1);
    EXPECT_EQ(borrowIdMaps["id-neg"], static_cast<uint16_t>(-1));
}
} // namespace ubse::ut::vm
