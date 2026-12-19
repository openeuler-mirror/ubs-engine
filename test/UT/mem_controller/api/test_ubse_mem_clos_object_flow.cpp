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

#include <gtest/gtest.h>
#include <mockcpp/mockcpp.hpp>

#include <string>
#include <type_traits>
#include <vector>

#include "ubse_mem_account.h"
#include "ubse_mem_addr_forward.h"
#include "ubse_mem_clos_borrow_flow.h"
#include "ubse_mem_controller_addr_api.h"
#include "ubse_mem_controller_api.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_controller_fd_api.h"
#include "ubse_mem_controller_numa_api.h"
#include "ubse_mem_fd_forward.h"
#include "ubse_mem_global_ledger_summary_store.h"
#include "ubse_mem_numa_forward.h"
#include "ubse_mem_scheduler_impl.h"
#include "ubse_mem_util.h"
#include "debt/ubse_mem_debt_ledger.h"
#include "traits/ubse_obj_traits.hpp"
#include "ubse_mem_controller_common_api.hpp"

// Cascade-master object flow and its global-master receiving side, over the FD/NUMA/ADDR export/import objects.
namespace ubse::mem_controller::clos_object_flow::ut {
using namespace adapter_plugins::mmi;
using namespace mem::controller;
using namespace mem::controller::debt;
using mem::scheduler::SchedulerImpl;

namespace {
using Store = UbseGlobalLedgerSummaryStore;
template <class Obj>
using Traits = mem::traits::ObjTraits<Obj>;

template <class Obj>
struct ClosObjectCase;

struct FdCase {
    using Export = UbseMemFdBorrowExportObj;
    using Import = UbseMemFdBorrowImportObj;
    static auto ForwardExportFn()
    {
        return &ForwardFdExportObjToCascade;
    }
    static auto ForwardImportFn()
    {
        return &ForwardFdImportObjToCascade;
    }
};

struct NumaCase {
    using Export = UbseMemNumaBorrowExportObj;
    using Import = UbseMemNumaBorrowImportObj;
    static auto ForwardExportFn()
    {
        return &ForwardNumaExportObjToCascade;
    }
    static auto ForwardImportFn()
    {
        return &ForwardNumaImportObjToCascade;
    }
};

struct AddrCase {
    using Export = UbseMemAddrBorrowExportObj;
    using Import = UbseMemAddrBorrowImportObj;
    static auto ForwardExportFn()
    {
        return &ForwardAddrExportObjToCascade;
    }
    static auto ForwardImportFn()
    {
        return &ForwardAddrImportObjToCascade;
    }
};

// Resolve mocked addresses at runtime so MockCPP patches the plugin, not an executable PLT entry.
#define DEFINE_CLOS_CASE(Kind, Side, Request, RefreshId, DeleteId, NumaId, EmptyId)                             \
    template <>                                                                                                 \
    struct ClosObjectCase<Kind##Case::Side> : Kind##Case {                                                      \
        using Obj = Kind##Case::Side;                                                                           \
        static constexpr auto REQUEST = Request;                                                                \
        static constexpr uint16_t REFRESH_ID = RefreshId;                                                       \
        static constexpr uint16_t DELETE_ID = DeleteId;                                                         \
        static constexpr int NUMA_ID = NumaId;                                                                  \
        static constexpr uint64_t EMPTY_NODE_ID = EmptyId;                                                      \
        static auto ForwardToGlobalFn()                                                                         \
        {                                                                                                       \
            return &Forward##Kind##Side##CallbackToGlobal;                                                      \
        }                                                                                                       \
        static auto Handle(const Obj& obj)                                                                      \
        {                                                                                                       \
            return CascadeMasterHandlerGlobal##Kind##Side##Obj(obj);                                            \
        }                                                                                                       \
        static auto CascadeCallback(const Obj& obj)                                                             \
        {                                                                                                       \
            return CascadeMasterForward##Kind##Side##Callback(obj);                                             \
        }                                                                                                       \
        static auto GlobalCallback(const Obj& obj)                                                              \
        {                                                                                                       \
            return GlobalMasterHandler##Kind##Borrow##Side##Callback(obj);                                      \
        }                                                                                                       \
        static auto GetSummary(const Obj& obj, UbseGlobalLedgerSummaryItem& out)                                \
        {                                                                                                       \
            return Store::GetInstance().Get##Kind##Side##Item(obj.req.name, obj.req.importNodeId, out);         \
        }                                                                                                       \
        static void PutSummary(const std::string& node, const UbseGlobalLedgerSummaryItem& item)                \
        {                                                                                                       \
            Store::GetInstance().PutNode##Kind##Side##Item(node, item);                                         \
        }                                                                                                       \
        static bool UpdateSummary(const Obj& obj, UbseMemState state)                                           \
        {                                                                                                       \
            return Store::GetInstance().UpdateNode##Kind##Side##Item(Traits<Obj>::GetNodeId(obj), obj.req.name, \
                                                                     obj.req.importNodeId, state);              \
        }                                                                                                       \
    }

DEFINE_CLOS_CASE(Fd, Export, "export-req", 71, 81, 3, 601);
DEFINE_CLOS_CASE(Fd, Import, "import-req", 72, 82, 3, 603);
DEFINE_CLOS_CASE(Numa, Export, "numa-export-req", 51, 61, 4, 701);
DEFINE_CLOS_CASE(Numa, Import, "numa-import-req", 52, 62, 4, 703);
DEFINE_CLOS_CASE(Addr, Export, "addr-export-req", 91, 95, 6, 711);
DEFINE_CLOS_CASE(Addr, Import, "addr-import-req", 92, 96, 6, 713);
#undef DEFINE_CLOS_CASE

template <class Obj>
struct Captured {
    static inline int calls = 0;
    static inline Obj obj{};
    static UbseResult Capture(const Obj& value)
    {
        ++calls;
        obj = value;
        return UBSE_OK;
    }
    static uint32_t Schedule(SchedulerImpl*, Obj& value)
    {
        return Capture(value);
    }
};

template <class Obj>
Obj MakeObj(const std::string& name, const std::string& reqNode, uint64_t reqId, UbseMemState state,
            UbseMemState expect)
{
    Obj obj{};
    obj.req.name = name;
    obj.req.importNodeId = "1";
    obj.req.requestNodeId = reqNode;
    obj.req.requestId = reqId;
    if constexpr (std::is_same_v<decltype(obj.req), UbseMemAddrBorrowReq>) {
        obj.req.exportNodeId = "2";
    } else if constexpr (!Traits<Obj>::IS_IMPORT) {
        obj.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "2"});
    }
    obj.status.state = state;
    obj.status.expectState = expect;
    return obj;
}

template <class Obj>
void Seed(const Obj& obj)
{
    auto& map = UbseMemDebtLedger::GetInstance().GetDebtMap<Obj>();
    map.PutResource(Traits<Obj>::GetNodeId(obj), Traits<Obj>::GetKey(obj), obj);
}

template <class Obj>
auto Stored(const Obj& obj)
{
    auto& map = UbseMemDebtLedger::GetInstance().GetDebtMap<Obj>();
    return map.GetResource(Traits<Obj>::GetNodeId(obj), Traits<Obj>::GetKey(obj));
}

template <class Obj>
void AddResult(Obj& obj, uint16_t memId, int numaId)
{
    if constexpr (Traits<Obj>::IS_IMPORT) {
        auto& result = obj.status.importResults.emplace_back();
        result.memId = memId;
        result.numaId = numaId;
    } else {
        obj.status.exportObmmInfo.emplace_back().memId = memId;
    }
}

template <class Obj>
void ExpectResult(const Obj& obj, uint16_t memId, int numaId)
{
    if constexpr (Traits<Obj>::IS_IMPORT) {
        ASSERT_EQ(1U, obj.status.importResults.size());
        EXPECT_EQ(memId, obj.status.importResults[0].memId);
        EXPECT_EQ(numaId, obj.status.importResults[0].numaId);
    } else {
        ASSERT_EQ(1U, obj.status.exportObmmInfo.size());
        EXPECT_EQ(memId, obj.status.exportObmmInfo[0].memId);
    }
}

template <class Obj>
const Obj& ExpectForward(const Obj& obj, UbseMemState state, UbseMemState expect)
{
    using Case = ClosObjectCase<Obj>;
    Captured<Obj>::calls = 0;
    MOCKER(Case::ForwardToGlobalFn()).expects(once()).will(invoke(Captured<Obj>::Capture));
    EXPECT_EQ(UBSE_OK, Case::Handle(obj));
    EXPECT_EQ(1, Captured<Obj>::calls);
    EXPECT_EQ(state, Captured<Obj>::obj.status.state);
    EXPECT_EQ(expect, Captured<Obj>::obj.status.expectState);
    EXPECT_EQ(obj.req.requestId, Captured<Obj>::obj.req.requestId);
    return Captured<Obj>::obj;
}

template <class Obj>
void PutSummary(const Obj& obj, UbseMemState state, const std::string& node = "")
{
    UbseGlobalLedgerSummaryItem item{};
    item.name = obj.req.name;
    item.importNodeId = obj.req.importNodeId;
    item.requestId = obj.req.requestId;
    item.requestNodeId = node;
    item.state = state;
    item.importNumaId = -1;
    ClosObjectCase<Obj>::PutSummary(Traits<Obj>::GetNodeId(obj), item);
}

template <class Obj>
void ExpectSummary(const Obj& obj, UbseMemState state)
{
    UbseGlobalLedgerSummaryItem out{};
    ASSERT_EQ(UBSE_OK, ClosObjectCase<Obj>::GetSummary(obj, out));
    EXPECT_EQ(obj.req.requestId, out.requestId);
    EXPECT_EQ(state, out.state);
}
} // namespace

template <class Obj>
class TestClosObjectFlow : public testing::Test {
protected:
    void SetUp() override
    {
        ResetRow();
    }
    void ResetRow()
    {
        GlobalMockObject::verify();
        UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
        Store::GetInstance().Clear();
    }
    void TearDown() override
    {
        Store::GetInstance().Clear();
        Store::GetInstance().ResetAuthorityPolicyForTest();
        UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
        GlobalMockObject::verify();
    }
};

template <class Obj>
class TestClosExportObjectFlow : public TestClosObjectFlow<Obj> {
};
template <class Obj>
class TestClosNumaAddrObjectFlow : public TestClosObjectFlow<Obj> {
};

using ClosObjects = testing::Types<FdCase::Export, FdCase::Import, NumaCase::Export, NumaCase::Import, AddrCase::Export,
                                   AddrCase::Import>;
using ClosExportObjects = testing::Types<FdCase::Export, NumaCase::Export, AddrCase::Export>;
using ClosNumaAddrObjects = testing::Types<NumaCase::Import, AddrCase::Import>;
TYPED_TEST_SUITE(TestClosObjectFlow, ClosObjects);
TYPED_TEST_SUITE(TestClosExportObjectFlow, ClosExportObjects);
TYPED_TEST_SUITE(TestClosNumaAddrObjectFlow, ClosNumaAddrObjects);

TYPED_TEST(TestClosObjectFlow, SuccessRefreshUpdatesRequestFieldsWithoutSendObjToExecutor)
{
    using T = Traits<TypeParam>;
    using Case = ClosObjectCase<TypeParam>;
    constexpr bool imp = T::IS_IMPORT;
    auto stored = MakeObj<TypeParam>("refresh", std::string("old-") + Case::REQUEST, imp ? 101 : 100, T::SUCCESS_STATE,
                                     UBSE_MEM_STATE_INIT);
    AddResult(stored, Case::REFRESH_ID, Case::NUMA_ID);
    Seed(stored);
    auto incoming = MakeObj<TypeParam>("refresh", std::string("new-") + Case::REQUEST, imp ? 203 : 202,
                                       UBSE_MEM_STATE_INIT, T::SUCCESS_STATE);
    MOCKER(SendObjToExecutor<TypeParam>).expects(never());
    const auto& callback = ExpectForward(incoming, T::SUCCESS_STATE, T::SUCCESS_STATE);
    EXPECT_EQ(incoming.req.requestNodeId, callback.req.requestNodeId);
    ExpectResult(callback, Case::REFRESH_ID, Case::NUMA_ID);
}

TYPED_TEST(TestClosObjectFlow, DeleteSendFailureRestoresPreviousAndAlignsRequestId)
{
    using T = Traits<TypeParam>;
    using Case = ClosObjectCase<TypeParam>;
    constexpr bool imp = T::IS_IMPORT;
    auto previous = MakeObj<TypeParam>("rollback", "", imp ? 101 : 100, T::SUCCESS_STATE, T::DESTROYED_STATE);
    previous.returnReq.requestId = imp ? 78 : 77;
    previous.returnReq.requestNodeId = imp ? "stale-import-ret" : "stale-ret-node";
    AddResult(previous, Case::DELETE_ID, Case::NUMA_ID + 1);
    Seed(previous);
    auto destroy = MakeObj<TypeParam>("rollback", "", imp ? 506 : 505, UBSE_MEM_STATE_INIT, T::DESTROYED_STATE);
    destroy.returnReq.requestId = destroy.req.requestId;
    destroy.returnReq.requestNodeId = imp ? "caller-import" : "caller-export";
    MOCKER(SendObjToExecutor<TypeParam>).expects(once()).will(returnValue(UBSE_ERR_COM_FAILED));
    const auto& callback = ExpectForward(destroy, T::SUCCESS_STATE, T::DESTROYED_STATE);
    EXPECT_EQ(UBSE_ERR_COM_FAILED, callback.errorCode);
    EXPECT_EQ(destroy.req.requestId, callback.returnReq.requestId);
    EXPECT_EQ(destroy.returnReq.requestNodeId, callback.returnReq.requestNodeId);

    auto restored = Stored(previous);
    ASSERT_NE(nullptr, restored);
    EXPECT_EQ(T::SUCCESS_STATE, restored->status.state);
    EXPECT_EQ(T::SUCCESS_STATE, restored->status.expectState);
    EXPECT_EQ(destroy.req.requestId, restored->req.requestId);
    EXPECT_EQ(0U, restored->returnReq.requestId);
    EXPECT_TRUE(restored->returnReq.requestNodeId.empty());
    ExpectResult(*restored, Case::DELETE_ID, Case::NUMA_ID + 1);
}

TYPED_TEST(TestClosObjectFlow, DeleteGuardsStateAndMemIds)
{
    using T = Traits<TypeParam>;
    using Case = ClosObjectCase<TypeParam>;

    // 1. DESTROYING_STATE with same requestId is idempotent without SendObjToExecutor or callback.
    auto destroying = MakeObj<TypeParam>("del-guard", "", 100, T::DESTROYING_STATE, T::DESTROYED_STATE);
    Seed(destroying);
    MOCKER(SendObjToExecutor<TypeParam>).expects(never());
    MOCKER(Case::ForwardToGlobalFn()).expects(never());
    EXPECT_EQ(UBSE_OK, Case::Handle(destroying));

    // 2. DESTROYING_STATE with different requestId forwards UBSE_ERR_DELETING without mutating ledger.
    this->ResetRow();
    Seed(destroying);
    auto diffReqDelete = MakeObj<TypeParam>("del-guard", "", 101, UBSE_MEM_STATE_INIT, T::DESTROYED_STATE);
    MOCKER(SendObjToExecutor<TypeParam>).expects(never());
    const auto& deletingCb = ExpectForward(diffReqDelete, T::SUCCESS_STATE, T::DESTROYED_STATE);
    EXPECT_EQ(UBSE_ERR_DELETING, deletingCb.errorCode);
    EXPECT_EQ(100U, Stored(destroying)->req.requestId);

    // 3. Non-SUCCESS_STATE (RUNNING_STATE) forwards UBSE_ERR_CREATING without mutating ledger.
    this->ResetRow();
    auto running = MakeObj<TypeParam>("del-guard", "", 102, T::RUNNING_STATE, T::SUCCESS_STATE);
    Seed(running);
    auto runningDelete = MakeObj<TypeParam>("del-guard", "", 103, UBSE_MEM_STATE_INIT, T::DESTROYED_STATE);
    MOCKER(SendObjToExecutor<TypeParam>).expects(never());
    const auto& creatingCb = ExpectForward(runningDelete, T::SUCCESS_STATE, T::DESTROYED_STATE);
    EXPECT_EQ(UBSE_ERR_CREATING, creatingCb.errorCode);
    EXPECT_EQ(T::RUNNING_STATE, Stored(running)->status.state);

    // 4. MatchesClosDeleteMemIds: mismatched memIds rejected with UBSE_ERR_NOT_EXIST; permuted and empty pass.
    auto seedWithIds = [&] {
        this->ResetRow();
        auto existing = MakeObj<TypeParam>("del-memids", "", 200, T::SUCCESS_STATE, T::SUCCESS_STATE);
        AddResult(existing, 11, Case::NUMA_ID);
        AddResult(existing, 22, Case::NUMA_ID);
        Seed(existing);
        return existing;
    };

    auto existing = seedWithIds();
    auto mismatchDelete = MakeObj<TypeParam>("del-memids", "", 201, UBSE_MEM_STATE_INIT, T::DESTROYED_STATE);
    AddResult(mismatchDelete, 11, Case::NUMA_ID);
    AddResult(mismatchDelete, 99, Case::NUMA_ID);
    MOCKER(SendObjToExecutor<TypeParam>).expects(never());
    const auto& mismatchCb = ExpectForward(mismatchDelete, T::SUCCESS_STATE, T::DESTROYED_STATE);
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, mismatchCb.errorCode);
    EXPECT_EQ(T::SUCCESS_STATE, Stored(existing)->status.state);
    EXPECT_EQ(200U, Stored(existing)->req.requestId);

    for (bool withPermuted : {true, false}) {
        SCOPED_TRACE(withPermuted ? "permuted" : "empty");
        existing = seedWithIds();
        auto validDelete = MakeObj<TypeParam>("del-memids", "", 202, UBSE_MEM_STATE_INIT, T::DESTROYED_STATE);
        if (withPermuted) {
            AddResult(validDelete, 22, Case::NUMA_ID);
            AddResult(validDelete, 11, Case::NUMA_ID);
        }
        MOCKER(SendObjToExecutor<TypeParam>).expects(once()).will(returnValue(UBSE_OK));
        MOCKER(Case::ForwardToGlobalFn()).expects(never());
        EXPECT_EQ(UBSE_OK, Case::Handle(validDelete));
        EXPECT_EQ(T::DESTROYING_STATE, Stored(existing)->status.state);
        EXPECT_EQ(202U, Stored(existing)->req.requestId);
    }
}

TYPED_TEST(TestClosObjectFlow, DestroyedStateIdempotencyForDeleteAndBorrow)
{
    using T = Traits<TypeParam>;
    struct Row {
        const char* tag;
        uint64_t storedId;
        uint64_t deleteId;
        UbseMemState state;
    };
    const Row rows[] = {{"absent", 0, 15, UBSE_MEM_STATE_INIT},
                        {"same request", 15, 15, UBSE_MEM_STATE_INIT},
                        {"new request", 10, 20, T::DESTROYED_STATE}};
    for (const auto& row : rows) {
        this->ResetRow();
        SCOPED_TRACE(row.tag);
        if (row.storedId != 0) {
            Seed(MakeObj<TypeParam>("delete", "", row.storedId, T::DESTROYED_STATE, T::DESTROYED_STATE));
        }
        auto destroy = MakeObj<TypeParam>("delete", "", row.deleteId, row.state, T::DESTROYED_STATE);
        MOCKER(SendObjToExecutor<TypeParam>).expects(never());
        ExpectForward(destroy, T::DESTROYED_STATE, T::DESTROYED_STATE);
        EXPECT_EQ(nullptr, Stored(destroy));
    }
    this->ResetRow();
    SCOPED_TRACE("fresh borrow");
    Seed(MakeObj<TypeParam>("fresh", "", 30, T::DESTROYED_STATE, T::DESTROYED_STATE));
    auto borrow = MakeObj<TypeParam>("fresh", "", 40, UBSE_MEM_STATE_INIT, T::SUCCESS_STATE);
    MOCKER(SendObjToExecutor<TypeParam>).expects(once()).will(returnValue(UBSE_OK));
    MOCKER(ClosObjectCase<TypeParam>::ForwardToGlobalFn()).expects(never());
    EXPECT_EQ(UBSE_OK, ClosObjectCase<TypeParam>::Handle(borrow));
    auto stored = Stored(borrow);
    ASSERT_NE(nullptr, stored);
    EXPECT_EQ(40U, stored->req.requestId);
    EXPECT_EQ(T::RUNNING_STATE, stored->status.state);
    EXPECT_EQ(T::SUCCESS_STATE, stored->status.expectState);
}

TYPED_TEST(TestClosObjectFlow, ConflictRejectionAndGlobalClobberSafety)
{
    using T = Traits<TypeParam>;
    struct Row {
        const char* tag;
        UbseMemState state;
        UbseMemState expect;
        uint32_t error;
    };
    const Row rows[] = {{"destroying", T::DESTROYING_STATE, T::DESTROYED_STATE, UBSE_ERR_DELETING},
                        {"pending delete", T::RUNNING_STATE, T::DESTROYED_STATE, UBSE_ERR_DELETING},
                        {"active borrow", T::RUNNING_STATE, T::SUCCESS_STATE, UBSE_ERR_CREATING}};
    for (const auto& row : rows) {
        this->ResetRow();
        SCOPED_TRACE(row.tag);
        auto current = MakeObj<TypeParam>("conflict", "", 900, row.state, row.expect);
        auto incoming = MakeObj<TypeParam>("conflict", "", 10, UBSE_MEM_STATE_INIT, T::SUCCESS_STATE);
        if (row.error == UBSE_ERR_CREATING) {
            incoming.status.state = T::RUNNING_STATE;
            if constexpr (std::is_same_v<TypeParam, FdCase::Import> || std::is_same_v<TypeParam, NumaCase::Import>) {
                current.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "2"});
                incoming.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "2"});
            }
        }
        Seed(current);
        MOCKER(SendObjToExecutor<TypeParam>).expects(never());
        const auto& callback = ExpectForward(incoming, T::DESTROYED_STATE, T::SUCCESS_STATE);
        EXPECT_EQ(row.error, callback.errorCode);
        auto stored = Stored(current);
        ASSERT_NE(nullptr, stored);
        EXPECT_EQ(900U, stored->req.requestId);
        EXPECT_EQ(row.state, stored->status.state);
        EXPECT_EQ(row.expect, stored->status.expectState);

        PutSummary(current, T::RUNNING_STATE);
        MOCKER(BuildOperationRespWhenFail).expects(never());
        EXPECT_EQ(UBSE_OK, ClosObjectCase<TypeParam>::GlobalCallback(callback));
        ExpectSummary(current, T::RUNNING_STATE);
    }
}

TYPED_TEST(TestClosObjectFlow, EmptyNodeIdForwardsInvalidArg)
{
    using T = Traits<TypeParam>;
    for (bool destroy : {false, true}) {
        this->ResetRow();
        SCOPED_TRACE(destroy ? "delete" : "borrow");
        auto expect = destroy ? T::DESTROYED_STATE : T::SUCCESS_STATE;
        const auto id = ClosObjectCase<TypeParam>::EMPTY_NODE_ID + destroy;
        auto obj = MakeObj<TypeParam>("empty", "", id, UBSE_MEM_STATE_INIT, expect);
        if constexpr (T::IS_IMPORT) {
            obj.req.importNodeId.clear();
        } else if constexpr (std::is_same_v<TypeParam, AddrCase::Export>) {
            obj.req.exportNodeId.clear();
        } else {
            obj.algoResult.exportNumaInfos.clear();
        }
        MOCKER(SendObjToExecutor<TypeParam>).expects(never());
        const auto& callback = ExpectForward(obj, destroy ? T::SUCCESS_STATE : T::DESTROYED_STATE, expect);
        EXPECT_EQ(UBSE_ERR_INVALID_ARG, callback.errorCode);
    }
}

TYPED_TEST(TestClosObjectFlow, CascadeMasterForwardCallbackIgnoresStaleOperation)
{
    using Case = ClosObjectCase<TypeParam>;
    using T = Traits<TypeParam>;
    MOCKER(&ubse::mem::util::GetCurNodeId).stubs().will(returnValue(std::string{"cascade_master"}));
    MOCKER(Case::ForwardToGlobalFn()).expects(never());
    auto check = [](const TypeParam& current, uint64_t id, UbseMemState state, UbseMemState expect) {
        SCOPED_TRACE(id);
        auto stale = current;
        stale.req.requestId = id;
        stale.status.state = state;
        stale.status.expectState = expect;
        stale.errorCode = UBSE_ERROR;
        EXPECT_EQ(UBSE_OK, Case::CascadeCallback(stale));
        auto stored = Stored(current);
        ASSERT_NE(nullptr, stored);
        EXPECT_EQ(current.status.state, stored->status.state);
        EXPECT_EQ(current.req.requestId, stored->req.requestId);
        EXPECT_EQ(current.status.expectState, stored->status.expectState);
        EXPECT_EQ(current.errorCode, stored->errorCode);
    };
    auto deleting = MakeObj<TypeParam>("deleting", "", 2, T::DESTROYING_STATE, T::DESTROYED_STATE);
    Seed(deleting);
    check(deleting, 1, T::SUCCESS_STATE, T::DESTROYED_STATE);
    check(deleting, 2, T::SUCCESS_STATE, T::SUCCESS_STATE);
    auto running = MakeObj<TypeParam>("new_round", "", 202, T::RUNNING_STATE, T::SUCCESS_STATE);
    Seed(running);
    check(running, 101, T::SUCCESS_STATE, T::SUCCESS_STATE);
    auto completed = MakeObj<TypeParam>("completed", "", 303, T::SUCCESS_STATE, T::SUCCESS_STATE);
    Seed(completed);
    check(completed, 303, T::SUCCESS_STATE, T::SUCCESS_STATE);
    check(completed, 303, T::DESTROYED_STATE, T::SUCCESS_STATE);
    auto completedDestroy = MakeObj<TypeParam>("completed_destroy", "", 304, T::SUCCESS_STATE, T::DESTROYED_STATE);
    Seed(completedDestroy);
    check(completedDestroy, 304, T::SUCCESS_STATE, T::DESTROYED_STATE);
    check(completedDestroy, 304, T::DESTROYED_STATE, T::DESTROYED_STATE);
    auto missingBorrowFail = MakeObj<TypeParam>("missing_borrow_fail", "", 305, T::DESTROYED_STATE, T::SUCCESS_STATE);
    missingBorrowFail.errorCode = UBSE_ERROR;
    EXPECT_EQ(UBSE_OK, Case::CascadeCallback(missingBorrowFail));
    EXPECT_EQ(nullptr, Stored(missingBorrowFail));
}

TYPED_TEST(TestClosObjectFlow, GlobalCallbacksIgnorePreviousBorrowRound)
{
    using Case = ClosObjectCase<TypeParam>;
    using T = Traits<TypeParam>;
    MOCKER(Case::ForwardImportFn()).expects(never());
    MOCKER(Case::ForwardExportFn()).expects(never());
    MOCKER(BuildOperationRespWhenSuccess).expects(never());
    MOCKER(BuildOperationRespWhenFail).expects(never());
    constexpr auto currentId = std::is_same_v<TypeParam, FdCase::Export> ? 102 : 202;
    constexpr auto staleId = std::is_same_v<TypeParam, FdCase::Import> ? 201 : 101;
    auto current = MakeObj<TypeParam>("round", "", currentId, T::RUNNING_STATE, T::SUCCESS_STATE);
    PutSummary(current, T::RUNNING_STATE);
    auto stale = MakeObj<TypeParam>("round", "", staleId, T::SUCCESS_STATE, T::SUCCESS_STATE);
    auto check = [&](UbseMemState state) {
        EXPECT_EQ(UBSE_OK, Case::GlobalCallback(stale));
        ExpectSummary(current, state);
    };
    check(T::RUNNING_STATE);
    stale.status.state = T::DESTROYED_STATE;
    check(T::RUNNING_STATE);
    stale.status.expectState = T::DESTROYED_STATE;
    check(T::RUNNING_STATE);
    ASSERT_TRUE(Case::UpdateSummary(current, T::DESTROYING_STATE));
    check(T::DESTROYING_STATE);
}

TYPED_TEST(TestClosExportObjectFlow, GlobalMasterExportCallbackMissingImportSummaryRollsBack)
{
    using Case = ClosObjectCase<TypeParam>;
    using Import = typename Case::Import;
    auto check = [&](uint64_t id, uint16_t memId) {
        this->ResetRow();
        SCOPED_TRACE(id);
        const auto requester = std::is_same_v<TypeParam, AddrCase::Export> ? "req-addr-node" : "req-node";
        auto obj = MakeObj<TypeParam>("missing", requester, id, UBSE_MEM_EXPORT_SUCCESS, UBSE_MEM_EXPORT_SUCCESS);
        if constexpr (std::is_same_v<TypeParam, NumaCase::Export>) {
            obj.req.importNodeId = "2";
            obj.req.requestNodeId = "2";
            obj.req.size = 4096;
            obj.req.linkInfo.lenderNode = "1";
            obj.req.linkInfo.lenderSocketId = 0;
            obj.req.linkInfo.lenderPort = 6;
        }
        const std::string lender = std::is_same_v<TypeParam, NumaCase::Export> ? "1" : "2";
        obj.algoResult.exportNumaInfos = {{.nodeId = lender, .socketId = 0, .numaId = 0, .size = 4096}};
        if (memId != 0) {
            obj.status.exportObmmInfo.emplace_back().memId = memId;
        }
        Case::PutSummary(lender, GlobalMasterBuildBorrowSummary(obj.req, obj.algoResult, UBSE_MEM_EXPORT_RUNNING));
        Captured<Import>::calls = 0;
        Captured<TypeParam>::calls = 0;
        MOCKER(GetCnaInfoWhenImportClos).expects(never());
        MOCKER(Case::ForwardImportFn()).expects(never());
        MOCKER(BuildOperationRespWhenFail).expects(never());
        MOCKER(BuildOperationRespWhenSuccess).expects(never());
        MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<TypeParam>).expects(never());
        MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<Import>)
            .expects(once())
            .will(invoke(Captured<Import>::Schedule));
        MOCKER(Case::ForwardExportFn()).expects(once()).will(invoke(Captured<TypeParam>::Capture));
        EXPECT_EQ(UBSE_OK, Case::GlobalCallback(obj));
        EXPECT_EQ(1, Captured<Import>::calls);
        EXPECT_EQ(UBSE_MEM_STATE_FAILED, Captured<Import>::obj.status.state);
        EXPECT_EQ(1, Captured<TypeParam>::calls);
        auto destroyed = Captured<TypeParam>::obj;
        EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, destroyed.status.state);
        EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYED, destroyed.status.expectState);
        UbseGlobalLedgerSummaryItem out{};
        auto get = [&] {
            return Case::GetSummary(obj, out);
        };
        ASSERT_EQ(UBSE_OK, get());
        EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, out.state);
        EXPECT_TRUE(out.requestNodeId.empty());

        MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<TypeParam>).reset();
        MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<TypeParam>)
            .expects(once())
            .will(invoke(Captured<TypeParam>::Schedule));
        Captured<TypeParam>::calls = 0;
        destroyed.status.state = UBSE_MEM_EXPORT_DESTROYED;
        EXPECT_EQ(UBSE_OK, Case::GlobalCallback(destroyed));
        EXPECT_EQ(1, Captured<TypeParam>::calls);
        EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYED, Captured<TypeParam>::obj.status.state);
        EXPECT_EQ(UBSE_ERR_NOT_EXIST, get());
    };
    if constexpr (std::is_same_v<TypeParam, AddrCase::Export>) {
        // Missing import must trigger rollback before validation of the empty OBMM list.
        check(860, 0);
        check(861, 55);
    } else if constexpr (std::is_same_v<TypeParam, NumaCase::Export>) {
        check(9003, 0);
    } else {
        check(710, 77);
    }
}

TYPED_TEST(TestClosNumaAddrObjectFlow, GlobalMasterBorrowCallbacksPersistMemIdsAndImportNumaId)
{
    using Case = ClosObjectCase<TypeParam>;
    using Export = typename Case::Export;
    using Import = typename Case::Import;
    constexpr bool numa = std::is_same_v<Export, NumaCase::Export>;
    const std::string borrower = numa ? "2" : "1";
    const std::string lender = numa ? "1" : "2";
    auto exp = MakeObj<Export>("persist", borrower, numa ? 810 : 820, UBSE_MEM_EXPORT_SUCCESS, UBSE_MEM_EXPORT_SUCCESS);
    exp.req.importNodeId = borrower;
    exp.algoResult.exportNumaInfos = {{.nodeId = lender, .socketId = 0, .numaId = 0}};
    if constexpr (numa) {
        exp.req.size = 4096;
    } else {
        std::vector<mem::account::UbseNumaNodeInfo> nodes;
        MOCKER(mem::account::UbseAllNumaInfo).stubs().with(outBound(nodes)).will(returnValue(UBSE_OK));
    }
    Import imp{};
    imp.status.state = UBSE_MEM_IMPORT_SUCCESS;
    imp.status.expectState = UBSE_MEM_IMPORT_SUCCESS;
    imp.req = exp.req;
    if constexpr (numa) {
        imp.algoResult = exp.algoResult;
    }
    PutSummary(exp, UBSE_MEM_EXPORT_RUNNING, "stale-export-ret");
    PutSummary(imp, UBSE_MEM_EXPORT_RUNNING, "stale-import-ret");
    const std::vector<uint16_t> exportIds = numa ? std::vector<uint16_t>{11, 22} : std::vector<uint16_t>{41, 42};
    for (auto id : exportIds) {
        exp.status.exportObmmInfo.emplace_back().memId = id;
    }
    MOCKER(GetCnaInfoWhenImportClos).expects(once()).will(returnValue(UBSE_OK));
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<Export>).expects(once()).will(returnValue(UBSE_OK));
    MOCKER(Case::ForwardImportFn()).expects(once()).will(returnValue(UBSE_OK));
    EXPECT_EQ(UBSE_OK, ClosObjectCase<Export>::GlobalCallback(exp));
    UbseGlobalLedgerSummaryItem out{};
    ASSERT_EQ(UBSE_OK, ClosObjectCase<Export>::GetSummary(exp, out));
    EXPECT_EQ(UBSE_MEM_EXPORT_SUCCESS, out.state);
    EXPECT_EQ(exportIds, out.memids);
    EXPECT_TRUE(out.requestNodeId.empty());
    const std::vector<uint16_t> importIds = numa ? std::vector<uint16_t>{31, 32} : std::vector<uint16_t>{51, 52};
    for (auto id : importIds) {
        AddResult(imp, id, numa ? 4 : 6);
    }
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<Import>).expects(once()).will(returnValue(UBSE_OK));
    MOCKER(BuildOperationRespWhenSuccess).expects(once()).will(returnValue(UBSE_OK));
    EXPECT_EQ(UBSE_OK, Case::GlobalCallback(imp));
    ASSERT_EQ(UBSE_OK, Case::GetSummary(imp, out));
    EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, out.state);
    EXPECT_EQ(importIds, out.memids);
    EXPECT_EQ(numa ? 4 : 6, out.importNumaId);
    EXPECT_TRUE(out.requestNodeId.empty());
}
} // namespace ubse::mem_controller::clos_object_flow::ut
