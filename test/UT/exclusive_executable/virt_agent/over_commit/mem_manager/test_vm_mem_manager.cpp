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

#include "test_vm_mem_manager.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include <mockcpp/GlobalMockObject.h>
#include <mockcpp/mokc.h>

#include "mempooling_module.h"
#include "vm_error.h"
#include "vm_mem.h"

// Pre-include the dependency chain above so the access-specifier macro below
// does not affect standard library headers re-included by vm_mem_manager.h.
#define private public
#define protected public
#include "vm_mem_manager.h"
#undef protected
#undef private

using namespace vm;
using namespace vm::overcommit;
using namespace vm::mempooling;

namespace ubse::ut::vm {

// Minimal mock: VmMemManager does not override Manager::Run(), so it stays
// abstract. This mock implements the sole pure virtual function and otherwise
// reuses the production non-virtual logic exercised by the tests below.
class MockVmMemManager : public ::vm::overcommit::VmMemManager {
public:
    using ::vm::overcommit::VmMemManager::VmMemManager;
    void Run() override {}
};

TestVmMemManager::TestVmMemManager() = default;

void TestVmMemManager::SetUp()
{
    Test::SetUp();
}

void TestVmMemManager::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

// ---- UBSRMRSMemBorrow stubs -------------------------------------------------

uint32_t BorrowOkStub(const SrcMemoryBorrowParam&, const std::vector<uint64_t>&, const WaterMark&,
                      MemBorrowExecuteResult& result)
{
    result.borrowIds = {"node-a", "node-b"};
    result.presentNumaIds = {1, 2};
    return VM_OK;
}

uint32_t BorrowErrorStub(const SrcMemoryBorrowParam&, const std::vector<uint64_t>&, const WaterMark&,
                         MemBorrowExecuteResult&)
{
    return VM_ERROR;
}

uint32_t BorrowThrowStub(const SrcMemoryBorrowParam&, const std::vector<uint64_t>&, const WaterMark&,
                         MemBorrowExecuteResult&)
{
    throw std::runtime_error("borrow exception");
}

uint32_t BorrowEmptyIdsStub(const SrcMemoryBorrowParam&, const std::vector<uint64_t>&, const WaterMark&,
                            MemBorrowExecuteResult& result)
{
    result.borrowIds = {};
    result.presentNumaIds = {};
    return VM_OK;
}

uint32_t BorrowPartialEmptyStub(const SrcMemoryBorrowParam&, const std::vector<uint64_t>&, const WaterMark&,
                                MemBorrowExecuteResult& result)
{
    result.borrowIds = {"id-a", "", "id-b"};
    result.presentNumaIds = {1, 2, 3};
    return VM_OK;
}

uint32_t BorrowAllEmptyStub(const SrcMemoryBorrowParam&, const std::vector<uint64_t>&, const WaterMark&,
                            MemBorrowExecuteResult& result)
{
    result.borrowIds = {"", ""};
    result.presentNumaIds = {1, 2};
    return VM_OK;
}

uint32_t BorrowMismatchStub(const SrcMemoryBorrowParam&, const std::vector<uint64_t>&, const WaterMark&,
                            MemBorrowExecuteResult& result)
{
    result.borrowIds = {"id-a", "id-b"};
    result.presentNumaIds = {1};
    return VM_OK;
}

UBSRMRSMemBorrowFunc GetBorrowOkFunc()
{
    return BorrowOkStub;
}

UBSRMRSMemBorrowFunc GetBorrowNullFunc()
{
    return nullptr;
}

UBSRMRSMemBorrowFunc GetBorrowErrorFunc()
{
    return BorrowErrorStub;
}

UBSRMRSMemBorrowFunc GetBorrowThrowFunc()
{
    return BorrowThrowStub;
}

UBSRMRSMemBorrowFunc GetBorrowEmptyIdsFunc()
{
    return BorrowEmptyIdsStub;
}

UBSRMRSMemBorrowFunc GetBorrowPartialEmptyFunc()
{
    return BorrowPartialEmptyStub;
}

UBSRMRSMemBorrowFunc GetBorrowAllEmptyFunc()
{
    return BorrowAllEmptyStub;
}

UBSRMRSMemBorrowFunc GetBorrowMismatchFunc()
{
    return BorrowMismatchStub;
}

// ---- UBSRMRSMemMigrate stubs ------------------------------------------------

uint32_t MigrateOkStub(const SrcMemoryBorrowParam&, const std::vector<VMPresetParam>&, const MemBorrowExecuteResult&)
{
    return VM_OK;
}

uint32_t MigrateErrorStub(const SrcMemoryBorrowParam&, const std::vector<VMPresetParam>&, const MemBorrowExecuteResult&)
{
    return VM_ERROR;
}

uint32_t MigrateThrowStub(const SrcMemoryBorrowParam&, const std::vector<VMPresetParam>&, const MemBorrowExecuteResult&)
{
    throw std::runtime_error("migrate exception");
}

UBSRMRSMemMigrateFunc GetMigrateOkFunc()
{
    return MigrateOkStub;
}

UBSRMRSMemMigrateFunc GetMigrateNullFunc()
{
    return nullptr;
}

UBSRMRSMemMigrateFunc GetMigrateErrorFunc()
{
    return MigrateErrorStub;
}

UBSRMRSMemMigrateFunc GetMigrateThrowFunc()
{
    return MigrateThrowStub;
}

// ---- UBSRMRSMemReturn stubs -------------------------------------------------

uint32_t ReturnOkStub(const SrcMemoryBorrowParam&, const std::vector<std::string>&, const std::vector<pid_t>&)
{
    return VM_OK;
}

uint32_t ReturnErrorStub(const SrcMemoryBorrowParam&, const std::vector<std::string>&, const std::vector<pid_t>&)
{
    return VM_ERROR;
}

uint32_t ReturnThrowStub(const SrcMemoryBorrowParam&, const std::vector<std::string>&, const std::vector<pid_t>&)
{
    throw std::runtime_error("return exception");
}

UBSRMRSMemReturnFunc GetReturnOkFunc()
{
    return ReturnOkStub;
}

UBSRMRSMemReturnFunc GetReturnNullFunc()
{
    return nullptr;
}

UBSRMRSMemReturnFunc GetReturnErrorFunc()
{
    return ReturnErrorStub;
}

UBSRMRSMemReturnFunc GetReturnThrowFunc()
{
    return ReturnThrowStub;
}

// ---- RunPreflight -----------------------------------------------------------

TEST_F(TestVmMemManager, RunPreflight_ReturnsTrueOnlyWhenTypeMatches)
{
    MemOpStruct opStruct{};
    opStruct.type = MemOpType::BORROW;
    MockVmMemManager manager{opStruct};
    EXPECT_TRUE(manager.RunPreflight(MemOpType::BORROW));
    EXPECT_FALSE(manager.RunPreflight(MemOpType::MIGRATE));
    EXPECT_FALSE(manager.RunPreflight(MemOpType::RETURN));
}

// ---- RunMemBorrow -----------------------------------------------------------

TEST_F(TestVmMemManager, RunMemBorrow_WhenFuncPtrIsNull_ReturnsError)
{
    MockVmMemManager manager{MemOpStruct{}};
    MemBorrowExecuteResult borrowResult{};
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).stubs().will(invoke(GetBorrowNullFunc));
    EXPECT_EQ(manager.RunMemBorrow(borrowResult), VM_ERROR);
    EXPECT_EQ(borrowResult.borrowIds.size(), 0);
}

TEST_F(TestVmMemManager, RunMemBorrow_WhenExecuteFails_ReturnsError)
{
    MockVmMemManager manager{MemOpStruct{}};
    MemBorrowExecuteResult borrowResult{};
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).stubs().will(invoke(GetBorrowErrorFunc));
    EXPECT_EQ(manager.RunMemBorrow(borrowResult), VM_ERROR);
    EXPECT_EQ(borrowResult.borrowIds.size(), 0);
}

TEST_F(TestVmMemManager, RunMemBorrow_WhenExecuteThrows_ReturnsError)
{
    MockVmMemManager manager{MemOpStruct{}};
    MemBorrowExecuteResult borrowResult{};
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).stubs().will(invoke(GetBorrowThrowFunc));
    EXPECT_EQ(manager.RunMemBorrow(borrowResult), VM_ERROR);
}

TEST_F(TestVmMemManager, RunMemBorrow_WhenBorrowIdsEmpty_ReturnsError)
{
    MockVmMemManager manager{MemOpStruct{}};
    MemBorrowExecuteResult borrowResult{};
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).stubs().will(invoke(GetBorrowEmptyIdsFunc));
    EXPECT_EQ(manager.RunMemBorrow(borrowResult), VM_ERROR);
    EXPECT_EQ(borrowResult.borrowIds.size(), 0);
}

TEST_F(TestVmMemManager, RunMemBorrow_WhenPartialEmptyIds_FiltersAndReturnsOk)
{
    MockVmMemManager manager{MemOpStruct{}};
    MemBorrowExecuteResult borrowResult{};
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).stubs().will(invoke(GetBorrowPartialEmptyFunc));
    EXPECT_EQ(manager.RunMemBorrow(borrowResult), VM_OK);
    ASSERT_EQ(borrowResult.borrowIds.size(), 2);
    EXPECT_EQ(borrowResult.borrowIds[0], "id-a");
    EXPECT_EQ(borrowResult.borrowIds[1], "id-b");
    ASSERT_EQ(borrowResult.presentNumaIds.size(), 2);
    EXPECT_EQ(borrowResult.presentNumaIds[0], 1);
    EXPECT_EQ(borrowResult.presentNumaIds[1], 3);
}

TEST_F(TestVmMemManager, RunMemBorrow_WhenAllIdsEmpty_ReturnsError)
{
    MockVmMemManager manager{MemOpStruct{}};
    MemBorrowExecuteResult borrowResult{};
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).stubs().will(invoke(GetBorrowAllEmptyFunc));
    EXPECT_EQ(manager.RunMemBorrow(borrowResult), VM_ERROR);
    EXPECT_EQ(borrowResult.borrowIds.size(), 0);
    EXPECT_EQ(borrowResult.presentNumaIds.size(), 0);
}

TEST_F(TestVmMemManager, RunMemBorrow_WhenSizesMismatch_KeepsOriginalAndReturnsOk)
{
    MockVmMemManager manager{MemOpStruct{}};
    MemBorrowExecuteResult borrowResult{};
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).stubs().will(invoke(GetBorrowMismatchFunc));
    EXPECT_EQ(manager.RunMemBorrow(borrowResult), VM_OK);
    ASSERT_EQ(borrowResult.borrowIds.size(), 2);
    ASSERT_EQ(borrowResult.presentNumaIds.size(), 1);
    EXPECT_EQ(borrowResult.borrowIds[0], "id-a");
    EXPECT_EQ(borrowResult.borrowIds[1], "id-b");
    EXPECT_EQ(borrowResult.presentNumaIds[0], 1);
}

TEST_F(TestVmMemManager, RunMemBorrow_WhenValid_ReturnsOk)
{
    MockVmMemManager manager{MemOpStruct{}};
    MemBorrowExecuteResult borrowResult{};
    MOCKER(MempoolingModule::UBSRMRSMemBorrow).stubs().will(invoke(GetBorrowOkFunc));
    EXPECT_EQ(manager.RunMemBorrow(borrowResult), VM_OK);
    ASSERT_EQ(borrowResult.borrowIds.size(), 2);
    EXPECT_EQ(borrowResult.borrowIds[0], "node-a");
    EXPECT_EQ(borrowResult.borrowIds[1], "node-b");
    ASSERT_EQ(borrowResult.presentNumaIds.size(), 2);
    EXPECT_EQ(borrowResult.presentNumaIds[0], 1);
    EXPECT_EQ(borrowResult.presentNumaIds[1], 2);
}

// ---- CleanEmptyBorrowRes ----------------------------------------------------

TEST_F(TestVmMemManager, CleanEmptyBorrowRes_WhenSizesMismatch_LeavesUnchanged)
{
    MockVmMemManager manager{MemOpStruct{}};
    MemBorrowExecuteResult result{};
    result.borrowIds = {"id-a"};
    result.presentNumaIds = {1, 2};
    manager.CleanEmptyBorrowRes(result);
    ASSERT_EQ(result.borrowIds.size(), 1);
    EXPECT_EQ(result.borrowIds[0], "id-a");
    ASSERT_EQ(result.presentNumaIds.size(), 2);
}

TEST_F(TestVmMemManager, CleanEmptyBorrowRes_WhenPartialEmpty_RemovesEmptyEntries)
{
    MockVmMemManager manager{MemOpStruct{}};
    MemBorrowExecuteResult result{};
    result.borrowIds = {"id-a", "", "id-b"};
    result.presentNumaIds = {10, 20, 30};
    manager.CleanEmptyBorrowRes(result);
    ASSERT_EQ(result.borrowIds.size(), 2);
    EXPECT_EQ(result.borrowIds[0], "id-a");
    EXPECT_EQ(result.borrowIds[1], "id-b");
    ASSERT_EQ(result.presentNumaIds.size(), 2);
    EXPECT_EQ(result.presentNumaIds[0], 10);
    EXPECT_EQ(result.presentNumaIds[1], 30);
}

TEST_F(TestVmMemManager, CleanEmptyBorrowRes_WhenAllEmpty_ClearsVectors)
{
    MockVmMemManager manager{MemOpStruct{}};
    MemBorrowExecuteResult result{};
    result.borrowIds = {"", ""};
    result.presentNumaIds = {1, 2};
    manager.CleanEmptyBorrowRes(result);
    EXPECT_EQ(result.borrowIds.size(), 0);
    EXPECT_EQ(result.presentNumaIds.size(), 0);
}

// ---- OutMemMigrate ----------------------------------------------------------

TEST_F(TestVmMemManager, OutMemMigrate_WhenFuncPtrIsNull_ReturnsError)
{
    MockVmMemManager manager{MemOpStruct{}};
    MOCKER(MempoolingModule::UBSRMRSMemMigrate).stubs().will(invoke(GetMigrateNullFunc));
    EXPECT_EQ(manager.OutMemMigrate(), VM_ERROR);
}

TEST_F(TestVmMemManager, OutMemMigrate_WhenMigrateFails_ReturnsError)
{
    MockVmMemManager manager{MemOpStruct{}};
    MOCKER(MempoolingModule::UBSRMRSMemMigrate).stubs().will(invoke(GetMigrateErrorFunc));
    EXPECT_EQ(manager.OutMemMigrate(), VM_ERROR);
}

TEST_F(TestVmMemManager, OutMemMigrate_WhenMigrateThrows_ReturnsError)
{
    MockVmMemManager manager{MemOpStruct{}};
    MOCKER(MempoolingModule::UBSRMRSMemMigrate).stubs().will(invoke(GetMigrateThrowFunc));
    EXPECT_EQ(manager.OutMemMigrate(), VM_ERROR);
}

TEST_F(TestVmMemManager, OutMemMigrate_WhenValid_ReturnsOk)
{
    MockVmMemManager manager{MemOpStruct{}};
    MOCKER(MempoolingModule::UBSRMRSMemMigrate).stubs().will(invoke(GetMigrateOkFunc));
    EXPECT_EQ(manager.OutMemMigrate(), VM_OK);
}

// ---- OutMemReturn -----------------------------------------------------------

TEST_F(TestVmMemManager, OutMemReturn_WhenFuncPtrIsNull_ReturnsError)
{
    MockVmMemManager manager{MemOpStruct{}};
    MOCKER(MempoolingModule::UBSRMRSMemReturn).stubs().will(invoke(GetReturnNullFunc));
    EXPECT_EQ(manager.OutMemReturn(), VM_ERROR);
}

TEST_F(TestVmMemManager, OutMemReturn_WhenReturnFails_ReturnsError)
{
    MockVmMemManager manager{MemOpStruct{}};
    MOCKER(MempoolingModule::UBSRMRSMemReturn).stubs().will(invoke(GetReturnErrorFunc));
    EXPECT_EQ(manager.OutMemReturn(), VM_ERROR);
}

TEST_F(TestVmMemManager, OutMemReturn_WhenReturnThrows_ReturnsError)
{
    MockVmMemManager manager{MemOpStruct{}};
    MOCKER(MempoolingModule::UBSRMRSMemReturn).stubs().will(invoke(GetReturnThrowFunc));
    EXPECT_EQ(manager.OutMemReturn(), VM_ERROR);
}

TEST_F(TestVmMemManager, OutMemReturn_WhenValid_ReturnsOk)
{
    MockVmMemManager manager{MemOpStruct{}};
    MOCKER(MempoolingModule::UBSRMRSMemReturn).stubs().will(invoke(GetReturnOkFunc));
    EXPECT_EQ(manager.OutMemReturn(), VM_OK);
}
} // namespace ubse::ut::vm
