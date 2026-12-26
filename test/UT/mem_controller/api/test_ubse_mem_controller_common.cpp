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

#include "test_ubse_mem_controller_common.h"
#include <ubse_com_module.h>
#include <ubse_error.h>
#include <atomic>
#include <chrono>
#include <future>
#include <string>
#include "ubse_election.h"
#include "ubse_election_module.h"
#include "ubse_init_ledger_state.h"
#include "ubse_mem_account.h"
#include "ubse_mem_advice.h"
#include "ubse_mem_controller.h"
#include "ubse_mem_controller_addr_api.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_controller_fd_api.h"
#include "ubse_mem_controller_helper.h"
#include "ubse_mem_controller_msg.h"
#include "ubse_mem_controller_numa_api.h"
#include "ubse_mem_global_ledger_summary_store.h"
#include "ubse_mem_scheduler_impl.h"
#include "ubse_mmi_def.h"
#include "ubse_smbios.h"
#include "debt/ubse_mem_debt_ledger.h"
#include "flow/ubse_mem_allocate_retry.hpp"
#include "flow/ubse_mem_clos_borrow_flow.h"
#include "flow/ubse_mem_clos_global_callback.hpp"
#include "flow/ubse_mem_clos_return_flow.hpp"
#include "flow/ubse_mem_local_return_flow.hpp"
#include "logging_lock_guard.h"
#include "message/ubse_mem_operation_resp_simpo.h"
#include "rpc/forward/ubse_mem_addr_forward.h"
#include "rpc/forward/ubse_mem_fd_forward.h"
#include "rpc/forward/ubse_mem_numa_forward.h"
#include "rpc/forward/ubse_mem_share_forward.h"
#include "traits/ubse_obj_traits.hpp"
#include "traits/ubse_req_flow_traits.hpp"
#include "ubse_mem_controller_common_api.hpp"

namespace ubse::mem_controller::ut {
using namespace mem::controller;
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::mem::decoder::utils;
using namespace ubse::election;
static constexpr uint32_t UBSE_MAX_USR_INFO_LEN = 32;
const std::string TEST_NODE_ID = "1";

namespace {
struct AddrBorrowFailRespCapture {
    std::string name;
    std::string requestNodeId;
    std::string errMsg;
    uint32_t errorCode = 0;
    MemOperationType type = MemOperationType::FD_BORROW;
    uint64_t requestId = 0;
};

struct Hop1Capture {
    AddrBorrowFailRespCapture fail;
    std::string invokeReqName;
    uint64_t invokeReqId = 0;
    std::string forwardedReqName;
    std::string forwardedReqNodeId;
    std::string forwardedImportNodeId;
    std::string exportNodeId;
    std::string numaAgentNodeId;
    uint64_t numaAgentPid = 0;
    UbseMemAddrBorrowReq forwardAddrBorrowReq{};
};

struct LocalBranchCapture {
    std::string reqName;
    uint64_t reqId = 0;
    std::string realRequestNodeId;
};

Hop1Capture g_hop1;
LocalBranchCapture g_localBranch;
std::atomic<bool>* gClosReturnLockReleased = nullptr;
std::atomic<int> gClosReturnInitRespCalls{0};

void AssertLockReleasedInInitializeResponse(const UbseMemReturnReq& req, UbseMemOperationResp& resp)
{
    ++gClosReturnInitRespCalls;
    if (gClosReturnLockReleased != nullptr) {
        EXPECT_TRUE(gClosReturnLockReleased->load());
    }
    resp.requestId = req.requestId;
    resp.name = req.name;
}

uint32_t CaptureAddrBorrowBuildOperationRespWhenFail(UbseMemOperationResp& resp, const std::string& name,
                                                     const std::string& requestNodeId, std::string errMsg,
                                                     uint32_t errorCode, MemOperationType type)
{
    g_hop1.fail.name = name;
    g_hop1.fail.requestNodeId = requestNodeId;
    g_hop1.fail.errMsg = errMsg;
    g_hop1.fail.errorCode = errorCode;
    g_hop1.fail.type = type;
    g_hop1.fail.requestId = resp.requestId;
    resp.name = name;
    resp.requestNodeId = requestNodeId;
    resp.errMsg = errMsg;
    resp.errorCode = errorCode;
    return UBSE_OK;
}

UbseResult MockAddrBorrowGetNumaInfoFromAgent(const std::string& nodeId, const uint64_t& pid, uint32_t& numaId,
                                              uint32_t& socketId)
{
    g_hop1.numaAgentNodeId = nodeId;
    g_hop1.numaAgentPid = pid;
    numaId = 3;
    socketId = 1;
    return UBSE_OK;
}

UbseResult CaptureForwardAddrBorrowReqToGlobal(const UbseMemAddrBorrowReq& req)
{
    g_hop1.forwardAddrBorrowReq = req;
    return UBSE_OK;
}

template <typename Req>
void CaptureCascadeSendReq(const Req& req, UbseMemOperationResp&)
{
    g_hop1.invokeReqName = req.name;
    g_hop1.invokeReqId = req.requestId;
    g_hop1.forwardedReqNodeId = req.requestNodeId;
    if constexpr (!std::is_same_v<Req, UbseMemShareBorrowReq>) {
        g_hop1.forwardedImportNodeId = req.importNodeId;
    }
    if constexpr (std::is_same_v<Req, UbseMemAddrBorrowReq>) {
        g_hop1.exportNodeId = req.exportNodeId;
    }
}

template <typename Req>
uint32_t CaptureLocalHandlerWithNodeId(const Req& req, UbseMemOperationResp&, const std::string& realRequestNodeId)
{
    g_localBranch.reqName = req.name;
    g_localBranch.reqId = req.requestId;
    g_localBranch.realRequestNodeId = realRequestNodeId;
    return UBSE_OK;
}

template <typename Req>
UbseResult CaptureForwardReqOk(const Req& req)
{
    g_hop1.forwardedReqName = req.name;
    g_hop1.forwardedReqNodeId = req.requestNodeId;
    if constexpr (!std::is_same_v<Req, UbseMemShareBorrowReq>) {
        g_hop1.forwardedImportNodeId = req.importNodeId;
    }
    return UBSE_OK;
}

template <typename Req>
void VerifyCascadeForwardPath(const std::string& tag, MemOperationType expectedOp,
                              void (*cascadeFn)(const Req&, UbseMemOperationResp&), UbseResult (*forwardFn)(const Req&))
{
    struct ForwardCase {
        const char* tag;
        uint64_t id;
        const char* reqNode;
        const char* imp;
        UbseResult fwdRet;
        uint32_t error;
    };
    const ForwardCase rows[] = {
        {"forward-ok", 304, "cross-group-node", "distinct-import-node", UBSE_OK, UBSE_OK},
        {"forward-fail", 305, "cross-group-node", "distinct-import-node", UBSE_ERROR, UBSE_ERR_COM_FAILED},
    };
    SCOPED_TRACE(tag);
    for (const auto& row : rows) {
        GlobalMockObject::verify();
        g_hop1 = {};
        SCOPED_TRACE(row.tag);
        Req req{};
        req.name = tag + "-" + row.tag;
        req.requestId = row.id;
        req.requestNodeId = row.reqNode;
        if constexpr (!std::is_same_v<Req, UbseMemShareBorrowReq>) {
            req.importNodeId = row.imp;
        }
        if (row.fwdRet == UBSE_OK) {
            MOCKER(forwardFn).expects(once()).will(invoke(CaptureForwardReqOk<Req>));
            MOCKER(BuildOperationRespWhenFail).expects(never());
        } else {
            MOCKER(forwardFn).expects(once()).will(returnValue(row.fwdRet));
            MOCKER(BuildOperationRespWhenFail)
                .expects(once())
                .will(invoke(CaptureAddrBorrowBuildOperationRespWhenFail));
        }
        UbseMemOperationResp resp{};
        cascadeFn(req, resp);
        if (row.error == UBSE_OK) {
            EXPECT_EQ(req.name, g_hop1.forwardedReqName);
            EXPECT_EQ(row.reqNode, g_hop1.forwardedReqNodeId);
            if constexpr (!std::is_same_v<Req, UbseMemShareBorrowReq>) {
                EXPECT_EQ(row.imp, g_hop1.forwardedImportNodeId);
            }
            continue;
        }
        EXPECT_EQ(row.id, resp.requestId);
        EXPECT_EQ(req.name, resp.name);
        EXPECT_EQ(row.reqNode, resp.requestNodeId);
        EXPECT_EQ(row.error, resp.errorCode);
        EXPECT_EQ(row.reqNode, g_hop1.fail.requestNodeId);
        EXPECT_EQ(row.error, g_hop1.fail.errorCode);
        EXPECT_EQ(expectedOp, g_hop1.fail.type);
    }
}

template <class Req, class Simpo, class LocalFn>
void ExpectInvokeForwardsRequest(const std::string& tag, uint64_t id, void (*invokeFn)(Simpo&, const std::string&),
                                 LocalFn localFn, void (*cascadeFn)(const Req&, UbseMemOperationResp&))
{
    GlobalMockObject::verify();
    g_hop1 = {};
    SCOPED_TRACE(tag);
    const std::string realNode = "real-" + tag;
    Req req{};
    req.name = tag + "-invoke";
    req.requestId = id;
    req.requestNodeId = "request-node-" + tag;
    if constexpr (!std::is_same_v<Req, UbseMemShareBorrowReq>) {
        req.importNodeId = "import-node-" + tag;
    }
    if constexpr (std::is_same_v<Req, UbseMemAddrBorrowReq>) {
        req.exportNodeId = req.requestNodeId;
    }
    Simpo simpo{};
    if constexpr (std::is_same_v<Req, UbseMemReturnReq>) {
        simpo.SetUbseMemReturnReq(req);
    } else if constexpr (std::is_same_v<Req, UbseMemShareBorrowReq>) {
        simpo.SetUbseMemShareBorrowReq(req);
    } else if constexpr (std::is_same_v<Req, UbseMemShareAttachReq>) {
        simpo.SetUbseMemShareAttachReq(req);
    } else {
        simpo.SetUbseMesgInfo(req);
    }
    MOCKER(SelectMemRequestRoute).expects(once()).will(returnValue(MemRequestRoute::FORWARD));
    MOCKER(localFn).expects(never());
    MOCKER(cascadeFn).expects(once()).will(invoke(CaptureCascadeSendReq<Req>));
    invokeFn(simpo, realNode);
    EXPECT_EQ(req.name, g_hop1.invokeReqName);
    EXPECT_EQ(id, g_hop1.invokeReqId);
    EXPECT_EQ(req.requestNodeId, g_hop1.forwardedReqNodeId);
    if constexpr (!std::is_same_v<Req, UbseMemShareBorrowReq>) {
        EXPECT_EQ(req.importNodeId, g_hop1.forwardedImportNodeId);
    }
    if constexpr (std::is_same_v<Req, UbseMemAddrBorrowReq>) {
        EXPECT_EQ(req.exportNodeId, g_hop1.exportNodeId);
    }
}

template <class Req, class Simpo, class ForwardFn>
void ExpectLocalBranchReceivesRealNode(const std::string& tag, uint64_t id,
                                       void (*invokeFn)(Simpo&, const std::string&),
                                       uint32_t (*localFn)(const Req&, UbseMemOperationResp&, const std::string&),
                                       ForwardFn forwardFn)
{
    GlobalMockObject::verify();
    g_localBranch = {};
    SCOPED_TRACE(tag);
    Req req{};
    req.name = tag + "-local";
    req.requestId = id;
    req.requestNodeId = "payload-" + tag;
    Simpo simpo{};
    if constexpr (std::is_same_v<Req, UbseMemReturnReq>) {
        simpo.SetUbseMemReturnReq(req);
    } else if constexpr (std::is_same_v<Req, UbseMemShareDetachReq>) {
        simpo.SetUbseMemShareDetachReq(req);
    } else {
        simpo.SetUbseMesgInfo(req);
    }
    MOCKER(SelectMemRequestRoute).expects(once()).will(returnValue(MemRequestRoute::LOCAL));
    MOCKER(localFn).expects(once()).will(invoke(CaptureLocalHandlerWithNodeId<Req>));
    MOCKER(forwardFn).expects(never());
    const std::string realNode = "real-local-" + tag;
    invokeFn(simpo, realNode);
    EXPECT_EQ(req.name, g_localBranch.reqName);
    EXPECT_EQ(id, g_localBranch.reqId);
    EXPECT_EQ(realNode, g_localBranch.realRequestNodeId);
}
} // namespace

void BuildOperationMockSet()
{
    std::shared_ptr<com::UbseComModule> module = std::make_shared<com::UbseComModule>();
    MOCKER_CPP(&context::UbseContext::GetModule<com::UbseComModule>).stubs().will(returnValue(module));
    const auto func =
        &com::UbseComModule::RpcSend<mem::controller::message::UbseMemOperationRespSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(func).stubs().will(returnValue(UBSE_OK));
}

UbseResult FailClosExport(const UbseMemFdBorrowExportObj&)
{
    return UBSE_ERROR;
}

void TestUbseMemControllerCommonHelper::SetUp()
{
    Test::SetUp();
    UbseInitLedgerState::GetInstance().SetInitLedgerDone(TEST_NODE_ID, false);
    UbseGlobalLedgerSummaryStore::GetInstance().Clear();
    debt::UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
}
void TestUbseMemControllerCommonHelper::TearDown()
{
    UbseInitLedgerState::GetInstance().SetInitLedgerDone(TEST_NODE_ID, false);
    UbseGlobalLedgerSummaryStore::GetInstance().Clear();
    debt::UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    Test::TearDown();
    GlobalMockObject::verify();
}

template <class Obj>
class TestMemObjCallbackRoute : public testing::Test {
protected:
    static void SetUpRoute()
    {
        destinations.clear();
        failFirstSend = false;
        auto comModule = std::make_shared<com::UbseComModule>();
        auto electionModule = std::make_shared<UbseElectionModule>();
        MOCKER(&context::UbseContext::GetModule<com::UbseComModule>).stubs().will(returnValue(comModule));
        MOCKER(&context::UbseContext::GetModule<UbseElectionModule>).stubs().will(returnValue(electionModule));
        MOCKER(&adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(true));
        MOCKER(GetWaitTimeOut).stubs().will(returnValue(2U));
        MOCKER(sleep).stubs().will(returnValue(0U));
        const auto rpc =
            &com::UbseComModule::RpcSend<typename mem::traits::ObjTraits<Obj>::RefSimpoType, UbseBaseMessagePtr>;
        MOCKER(rpc).stubs().will(invoke(Send));
    }

    void TearDown() override
    {
        GlobalMockObject::verify();
    }

    static UbseResult Send(com::UbseComModule*, const com::SendParam& param,
                           typename mem::traits::ObjTraits<Obj>::RefSimpoType&, UbseBaseMessagePtr&, const bool)
    {
        destinations.push_back(param.GetRemoteId());
        return failFirstSend && destinations.size() == 1 ? UBSE_ERROR : UBSE_OK;
    }

    static UbseResult LookupNewMaster(UbseElectionModule*, Node& master)
    {
        master.id = destinations.empty() ? "old-cascade-master" : "new-cascade-master";
        return UBSE_OK;
    }

    static inline std::vector<std::string> destinations;
    static inline bool failFirstSend = false;
    static inline uint32_t masterSendAttempts = 0;
    static inline uint32_t succeedOnAttempt = 0;

    static UbseResult MasterSendWithFailureBudget(com::UbseComModule*, const com::SendParam&,
                                                  typename mem::traits::ObjTraits<Obj>::RefSimpoType&,
                                                  UbseBaseMessagePtr&, const bool)
    {
        ++masterSendAttempts;
        return (succeedOnAttempt > 0 && masterSendAttempts == succeedOnAttempt) ? UBSE_OK : UBSE_ERROR;
    }
};

using CallbackRouteObjects =
    testing::Types<UbseMemFdBorrowExportObj, UbseMemFdBorrowImportObj, UbseMemNumaBorrowExportObj,
                   UbseMemNumaBorrowImportObj, UbseMemAddrBorrowExportObj, UbseMemAddrBorrowImportObj>;
TYPED_TEST_SUITE(TestMemObjCallbackRoute, CallbackRouteObjects);

TYPED_TEST(TestMemObjCallbackRoute, MasterSendObjRetriesWithoutTrailingSleep)
{
    const auto rpc =
        &com::UbseComModule::RpcSend<typename mem::traits::ObjTraits<TypeParam>::RefSimpoType, UbseBaseMessagePtr>;
    auto comModule = std::make_shared<com::UbseComModule>();
    struct Row {
        const char* tag;
        uint32_t succeedOn;
        uint32_t expectedCalls;
        UbseResult expectedResult;
    };
    const Row rows[] = {
        {"all retries exhausted", 0, SEND_RETRY_TIMES, UBSE_ERROR},
        {"succeeds on final attempt", SEND_RETRY_TIMES, SEND_RETRY_TIMES, UBSE_OK},
        {"succeeds on first attempt without sleep", 1, 1, UBSE_OK},
    };
    for (const auto& row : rows) {
        SCOPED_TRACE(row.tag);
        GlobalMockObject::verify();
        this->masterSendAttempts = 0;
        this->succeedOnAttempt = row.succeedOn;
        MOCKER(&context::UbseContext::GetModule<com::UbseComModule>).stubs().will(returnValue(comModule));
        MOCKER(rpc).expects(exactly(row.expectedCalls)).will(invoke(TestFixture::MasterSendWithFailureBudget));
        if (row.expectedCalls > 1) {
            MOCKER(sleep).expects(exactly(row.expectedCalls - 1)).with(eq(SEND_RETRY_DURATION)).will(returnValue(0U));
        } else {
            MOCKER(sleep).expects(never());
        }
        EXPECT_EQ(row.expectedResult, SendObjToExecutor("target-node", TypeParam{}));
        EXPECT_EQ(row.expectedCalls, this->masterSendAttempts);
    }
}

TYPED_TEST(TestMemObjCallbackRoute, CallbackRouteMatrix)
{
    struct Row {
        const char* tag;
        std::vector<std::string> expected;
        bool clos;
        std::function<void()> setup;
    };
    const Row rows[] = {
        {"local",
         {"cascade-master"},
         true,
         [this] {
             Node localMaster{};
             localMaster.id = "cascade-master";
             MOCKER(&UbseElectionModule::GetLocalMasterNode)
                 .expects(once())
                 .with(outBound(localMaster))
                 .will(returnValue(UBSE_OK));
         }},
        {"retry new master",
         {"old-cascade-master", "new-cascade-master"},
         true,
         [this] {
             this->failFirstSend = true;
             MOCKER(&UbseElectionModule::GetLocalMasterNode)
                 .expects(exactly(2))
                 .will(invoke(TestFixture::LookupNewMaster));
         }},
        {"lookup retry",
         {"cascade-master"},
         true,
         [this] {
             Node localMaster{};
             localMaster.id = "cascade-master";
             MOCKER(&UbseElectionModule::GetLocalMasterNode)
                 .expects(exactly(2))
                 .with(outBound(localMaster))
                 .will(returnValue(UBSE_ERROR))
                 .then(returnValue(UBSE_OK));
         }},
        {"empty master",
         {},
         true,
         [this] {
             Node localMaster{};
             MOCKER(&UbseElectionModule::GetLocalMasterNode)
                 .expects(exactly(2))
                 .with(outBound(localMaster))
                 .will(returnValue(UBSE_OK));
         }},
        {"no election",
         {},
         true,
         [this] {
             MOCKER(&context::UbseContext::GetModule<UbseElectionModule>).reset();
             MOCKER(&context::UbseContext::GetModule<UbseElectionModule>)
                 .stubs()
                 .will(returnValue(std::shared_ptr<UbseElectionModule>{}));
         }},
        {"non-CLOS",
         {"master"},
         false,
         [this] {
             MOCKER(&adapter_plugins::smbios::UbseSmbios::IsClosType).reset();
             MOCKER(&adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(false));
             std::string masterId = "master";
             MOCKER(UbseGetMasterNodeId).expects(once()).with(outBound(masterId)).will(returnValue(UBSE_OK));
             MOCKER(&UbseElectionModule::GetLocalMasterNode).expects(never());
         }},
    };
    for (const auto& row : rows) {
        GlobalMockObject::verify();
        SCOPED_TRACE(row.tag);
        this->SetUpRoute();
        row.setup();
        if (row.clos) {
            MOCKER(UbseGetMasterNodeId).expects(never());
        }
        if (row.expected.empty()) {
            EXPECT_NE(UBSE_OK, ReportObjResultToMaster(TypeParam{}));
            EXPECT_TRUE(this->destinations.empty());
        } else {
            EXPECT_EQ(UBSE_OK, ReportObjResultToMaster(TypeParam{}));
            EXPECT_EQ(row.expected, this->destinations);
        }
    }
}

TEST_F(TestUbseMemControllerCommonHelper, AllocateRetryMatrix)
{
    struct Row {
        const char* tag;
        uint32_t reconcileAttempts;
        UbseResult result;
        uint32_t attempts;
    };
    const Row rows[] = {
        {"success", 0, UBSE_OK, 1},
        {"other error", 0, UBSE_ERR_ALLOCATE, 1},
        {"reconciled", 2, UBSE_OK, 3},
        {"error changed", 1, UBSE_ERR_ALLOCATE, 2},
        {"limit", ALLOCATE_RETRY_TIME, UBSE_SCHEDULER_ERROR_NODE_RECONCILE, ALLOCATE_RETRY_TIME},
    };
    for (const auto& row : rows) {
        SCOPED_TRACE(row.tag);
        uint32_t attempts = 0;
        auto ret = AllocateWithRetry(
            [&] { return ++attempts <= row.reconcileAttempts ? UBSE_SCHEDULER_ERROR_NODE_RECONCILE : row.result; });
        EXPECT_EQ(ret, row.result);
        EXPECT_EQ(attempts, row.attempts);
    }
}

TEST_F(TestUbseMemControllerCommonHelper, RequestRouteMatrix)
{
    struct Row {
        const char* tag;
        bool dispatch;
        bool clos;
        bool available;
        GlobalRoleType role;
        MemRequestRoute expected;
    };
    const Row rows[] = {
        {"non-CLOS", false, false, false, {}, MemRequestRoute::LOCAL},
        {"unavailable", false, true, false, {}, MemRequestRoute::ERROR},
        {"local", false, true, true, GlobalRoleType::GLOBAL_NONE, MemRequestRoute::LOCAL},
        {"forward", false, true, true, GlobalRoleType::GLOBAL_AGENT, MemRequestRoute::FORWARD},
        {"dispatch failure", true, false, false, {}, MemRequestRoute::ERROR},
    };
    for (const auto& row : rows) {
        GlobalMockObject::verify();
        SCOPED_TRACE(row.tag);
        UbseInitLedgerState::GetInstance().SetInitLedgerDone(TEST_NODE_ID, false);
        if (row.dispatch) {
            UbseMemNumaBorrowReq req{};
            req.name = "topology-unavailable";
            req.requestNodeId = "1";
            req.requestId = 42;
            UbseMemOperationResp resp{};
            bool localCalled = false;
            bool forwardCalled = false;
            MOCKER(SelectMemRequestRoute).stubs().will(returnValue(MemRequestRoute::ERROR));
            MOCKER(BuildOperationRespWhenFail).expects(once()).will(returnValue(UBSE_OK));
            ubse::mem::traits::adapter::DispatchMemRequest(
                req, resp, MemOperationType::NUMA_BORROW, [&] { localCalled = true; }, [&] { forwardCalled = true; });
            EXPECT_FALSE(localCalled);
            EXPECT_FALSE(forwardCalled);
            EXPECT_EQ(42U, resp.requestId);
            continue;
        }
        MOCKER(&adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(row.clos));
        if (!row.clos) {
            MOCKER(&context::UbseContext::GetModule<UbseElectionModule>).expects(never());
        } else {
            auto electionModule = std::make_shared<UbseElectionModule>();
            MOCKER(&context::UbseContext::GetModule<UbseElectionModule>).stubs().will(returnValue(electionModule));
            if (row.available) {
                HaTopologyInfo topology{};
                topology.currentNode.groupRole = RoleType::MASTER;
                topology.currentNode.globalRole = row.role;
                MOCKER(&UbseElectionModule::GetCurNodeGlobalTopoInfo)
                    .stubs()
                    .with(outBound(topology))
                    .will(returnValue(UBSE_OK));
            } else {
                MOCKER(&UbseElectionModule::GetCurNodeGlobalTopoInfo).stubs().will(returnValue(UBSE_ERROR));
            }
        }
        EXPECT_EQ(row.expected, SelectMemRequestRoute());
    }
}

TEST_F(TestUbseMemControllerCommonHelper, CascadeAddrBorrowRejectsInconsistentExportNode)
{
    struct Row {
        const char* tag;
        uint64_t id;
        const char* requester;
        const char* exporter;
        const char* importer;
        uint32_t exportPid;
    };
    const Row rows[] = {
        {"addr-cascade-empty-export", 101, "request-node", "", "import-node", 0},
        {"addr-cascade-mismatch", 102, "request-node", "export-node", "import-node", 4321},
        {"addr-cascade-empty-requester", 103, "", "export-node", "import-node", 0},
    };
    for (const auto& row : rows) {
        GlobalMockObject::verify();
        SCOPED_TRACE(row.tag);
        g_hop1.fail = {};
        UbseMemAddrBorrowReq req{};
        req.name = row.tag;
        req.requestNodeId = row.requester;
        req.exportNodeId = row.exporter;
        req.importNodeId = row.importer;
        req.exportPid = row.exportPid;
        req.requestId = row.id;
        UbseMemOperationResp resp{};
        MOCKER(GetNumaInfoFromAgent).expects(never());
        MOCKER(ForwardAddrBorrowReqToGlobal).expects(never());
        MOCKER(BuildOperationRespWhenFail).expects(once()).will(invoke(CaptureAddrBorrowBuildOperationRespWhenFail));

        CascadeMasterSendAddrBorrowReqToGlobalMaster(req, resp);
        EXPECT_EQ(row.id, resp.requestId);
        EXPECT_EQ(row.tag, resp.name);
        EXPECT_EQ(row.requester, resp.requestNodeId);
        EXPECT_EQ(UBSE_ERR_INVALID_ARG, resp.errorCode);
        EXPECT_EQ(row.tag, g_hop1.fail.name);
        EXPECT_EQ(row.requester, g_hop1.fail.requestNodeId);
        EXPECT_EQ(UBSE_ERR_INVALID_ARG, g_hop1.fail.errorCode);
        EXPECT_EQ(MemOperationType::ADDR_BORROW, g_hop1.fail.type);
    }
}

TEST_F(TestUbseMemControllerCommonHelper, CascadeAddrBorrow_NumaQueryAndForwardPaths)
{
    auto runCase = [](const char* name, uint64_t id, auto setup, uint32_t expectedErr) {
        GlobalMockObject::verify();
        SCOPED_TRACE(name);
        g_hop1 = {};
        UbseMemAddrBorrowReq req{};
        req.name = name;
        req.requestNodeId = "export-node";
        req.exportNodeId = "export-node";
        req.importNodeId = "import-node";
        req.exportPid = 4321;
        req.requestId = id;
        UbseMemOperationResp resp{};
        setup();
        CascadeMasterSendAddrBorrowReqToGlobalMaster(req, resp);
        if (expectedErr != UBSE_OK) {
            EXPECT_EQ(id, resp.requestId);
            EXPECT_EQ(req.name, resp.name);
            EXPECT_EQ("export-node", resp.requestNodeId);
            EXPECT_EQ(expectedErr, resp.errorCode);
            EXPECT_EQ(req.name, g_hop1.fail.name);
            EXPECT_EQ("export-node", g_hop1.fail.requestNodeId);
            EXPECT_EQ(expectedErr, g_hop1.fail.errorCode);
            EXPECT_EQ(MemOperationType::ADDR_BORROW, g_hop1.fail.type);
            return;
        }
        EXPECT_EQ("export-node", g_hop1.numaAgentNodeId);
        EXPECT_EQ(4321U, g_hop1.numaAgentPid);
        EXPECT_EQ(3U, g_hop1.forwardAddrBorrowReq.dstNuma);
        EXPECT_EQ(1U, g_hop1.forwardAddrBorrowReq.dstSocket);
        EXPECT_EQ("export-node", g_hop1.forwardAddrBorrowReq.requestNodeId);
        EXPECT_EQ("export-node", g_hop1.forwardAddrBorrowReq.exportNodeId);
        EXPECT_EQ("import-node", g_hop1.forwardAddrBorrowReq.importNodeId);
        EXPECT_EQ(name, g_hop1.forwardAddrBorrowReq.name);
        EXPECT_EQ(id, g_hop1.forwardAddrBorrowReq.requestId);
    };

    runCase(
        "addr-cascade-numa-fail", 104,
        [] {
            MOCKER(GetNumaInfoFromAgent).expects(once()).will(returnValue(UBSE_ERROR));
            MOCKER(BorrowFailedAdvice).expects(once());
            MOCKER(ForwardAddrBorrowReqToGlobal).expects(never());
            MOCKER(BuildOperationRespWhenFail)
                .expects(once())
                .will(invoke(CaptureAddrBorrowBuildOperationRespWhenFail));
        },
        UBSE_ERR_INTERNAL);
    runCase(
        "addr-cascade-forward-fail", 105,
        [] {
            MOCKER(GetNumaInfoFromAgent).expects(once()).will(invoke(MockAddrBorrowGetNumaInfoFromAgent));
            MOCKER(ForwardAddrBorrowReqToGlobal).expects(once()).will(returnValue(UBSE_ERROR));
            MOCKER(BuildOperationRespWhenFail)
                .expects(once())
                .will(invoke(CaptureAddrBorrowBuildOperationRespWhenFail));
        },
        UBSE_ERR_COM_FAILED);
    runCase(
        "addr-cascade-match", 103,
        [] {
            MOCKER(GetNumaInfoFromAgent).expects(once()).will(invoke(MockAddrBorrowGetNumaInfoFromAgent));
            MOCKER(ForwardAddrBorrowReqToGlobal).expects(once()).will(invoke(CaptureForwardAddrBorrowReqToGlobal));
            MOCKER(BuildOperationRespWhenFail).expects(never());
        },
        UBSE_OK);
}

TEST_F(TestUbseMemControllerCommonHelper, CascadeForwardAllNineInvokeAdaptersForwardRequestUnchanged)
{
    using namespace mem::traits::adapter;
    ExpectInvokeForwardsRequest("fd-borrow", 201, FdBorrowReqInvoke, UbseMemFdBorrow,
                                CascadeMasterSendFdBorrowReqToGlobalMaster);
    ExpectInvokeForwardsRequest("fd-return", 202, FdReturnReqInvoke, UbseMemFdReturn,
                                CascadeMasterSendFdReturnReqToGlobalMaster);
    ExpectInvokeForwardsRequest("numa-borrow", 203, NumaBorrowReqInvoke, UbseMemNumaBorrow,
                                CascadeMasterSendNumaBorrowReqToGlobalMaster);
    ExpectInvokeForwardsRequest("numa-return", 204, NumaReturnReqInvoke, UbseMemNumaReturn,
                                CascadeMasterSendNumaReturnReqToGlobalMaster);
    ExpectInvokeForwardsRequest("addr-borrow", 205, AddrBorrowReqInvoke, UbseMemAddrBorrow,
                                CascadeMasterSendAddrBorrowReqToGlobalMaster);
    ExpectInvokeForwardsRequest("addr-return", 206, AddrReturnReqInvoke, UbseMemAddrReturn,
                                CascadeMasterSendAddrReturnReqToGlobalMaster);
    ExpectInvokeForwardsRequest("share-borrow", 207, ShareBorrowReqInvoke, UbseMemShareBorrow,
                                CascadeMasterSendBorrowReqToGlobalMaster);
    ExpectInvokeForwardsRequest("share-attach", 208, ShareAttachReqInvoke, UbseMemShareAttach,
                                CascadeMasterSendAttachReqToGlobalMaster);
    ExpectInvokeForwardsRequest("share-return", 209, ShareReturnReqInvoke, UbseMemShareReturn,
                                CascadeMasterSendReturnReqToGlobalMaster);
}

TEST_F(TestUbseMemControllerCommonHelper, LocalBranchReceivesRealRequestNodeIdForNodeIdFlows)
{
    using namespace mem::traits::adapter;
    ExpectLocalBranchReceivesRealNode("addr-borrow", 401, AddrBorrowReqInvoke, UbseMemAddrBorrow,
                                      CascadeMasterSendAddrBorrowReqToGlobalMaster);
    ExpectLocalBranchReceivesRealNode("fd-return", 402, FdReturnReqInvoke, UbseMemFdReturn,
                                      CascadeMasterSendFdReturnReqToGlobalMaster);
    ExpectLocalBranchReceivesRealNode("numa-return", 403, NumaReturnReqInvoke, UbseMemNumaReturn,
                                      CascadeMasterSendNumaReturnReqToGlobalMaster);
    ExpectLocalBranchReceivesRealNode("addr-return", 404, AddrReturnReqInvoke, UbseMemAddrReturn,
                                      CascadeMasterSendAddrReturnReqToGlobalMaster);
    ExpectLocalBranchReceivesRealNode("share-return", 405, ShareReturnReqInvoke, UbseMemShareReturn,
                                      CascadeMasterSendReturnReqToGlobalMaster);
    ExpectLocalBranchReceivesRealNode("share-detach", 406, ShareDetachReqInvoke, UbseMemShareDetach,
                                      UbseMemShareCascadeDetach);
}

TEST_F(TestUbseMemControllerCommonHelper, CascadeForwardAllEightStandardPathsForwardWithoutSenderCheck)
{
    VerifyCascadeForwardPath("fd-borrow", MemOperationType::FD_BORROW, CascadeMasterSendFdBorrowReqToGlobalMaster,
                             ForwardFdBorrowReqToGlobal);
    VerifyCascadeForwardPath("fd-return", MemOperationType::FD_RETURN, CascadeMasterSendFdReturnReqToGlobalMaster,
                             ForwardFdReturnReqToGlobal);
    VerifyCascadeForwardPath("numa-borrow", MemOperationType::NUMA_BORROW, CascadeMasterSendNumaBorrowReqToGlobalMaster,
                             ForwardNumaBorrowReqToGlobal);
    VerifyCascadeForwardPath("numa-return", MemOperationType::NUMA_RETURN, CascadeMasterSendNumaReturnReqToGlobalMaster,
                             ForwardNumaReturnReqToGlobal);
    VerifyCascadeForwardPath("addr-return", MemOperationType::ADDR_RETURN, CascadeMasterSendAddrReturnReqToGlobalMaster,
                             ForwardAddrReturnReqToGlobal);
    VerifyCascadeForwardPath("share-borrow", MemOperationType::SHARED_BORROW, CascadeMasterSendBorrowReqToGlobalMaster,
                             ForwardBorrowReqToGlobal);
    VerifyCascadeForwardPath("share-attach", MemOperationType::SHARED_ATTACH, CascadeMasterSendAttachReqToGlobalMaster,
                             ForwardAttachReqToGlobal);
    VerifyCascadeForwardPath("share-return", MemOperationType::SHARED_RETURN, CascadeMasterSendReturnReqToGlobalMaster,
                             ForwardReturnReqToGlobal);
}

TEST_F(TestUbseMemControllerCommonHelper, ClosReturnsUseImportNodeLock)
{
    struct LockReleasedGuard {
        explicit LockReleasedGuard(std::atomic<bool>& flag)
        {
            gClosReturnLockReleased = &flag;
        }
        ~LockReleasedGuard()
        {
            gClosReturnLockReleased = nullptr;
        }
    };
    auto check = [](size_t i, auto fn) {
        SCOPED_TRACE(i);
        GlobalMockObject::verify();
        UbseMemReturnReq req{};
        req.name = "clos-return-lock-" + std::to_string(i);
        req.requestNodeId = "request-node";
        req.importNodeId = "import-node";
        req.requestId = 100U + i;
        std::atomic<bool> released{false};
        LockReleasedGuard lockFlagGuard(released);
        gClosReturnInitRespCalls.store(0);
        MOCKER(InitializeResponse).stubs().will(invoke(AssertLockReleasedInInitializeResponse));
        MOCKER(IsMemBorrowFeatureSupported).stubs().will(returnValue(false));
        MOCKER(BorrowFailedAdvice).stubs();
        MOCKER(BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
        std::promise<void> started;
        auto startedFuture = started.get_future();
        std::future<uint32_t> result;
        {
            LoggingLockGuard lock(GenerateExportObjKey(req.name, req.importNodeId));
            result = std::async(std::launch::async, [&, fn] {
                started.set_value();
                UbseMemOperationResp resp{};
                return fn(req, resp, req.requestNodeId);
            });
            startedFuture.wait();
            EXPECT_EQ(std::future_status::timeout, result.wait_for(std::chrono::milliseconds(50)));
            released.store(true);
        }
        ASSERT_EQ(std::future_status::ready, result.wait_for(std::chrono::seconds(5)));
        EXPECT_EQ(UBSE_OK, result.get());
        EXPECT_EQ(1, gClosReturnInitRespCalls.load());
        GlobalMockObject::verify();
    };
    check(0, UbseMemFdReturnClos);
    check(1, UbseMemNumaReturnClos);
    check(2, UbseMemAddrReturnClos);
}

TEST_F(TestUbseMemControllerCommonHelper, SendParamSwitcherTest)
{
    UbseMemOperationResp resp;
    auto errorCode = UBSE_OK;
    MOCKER_CPP(&IsSdkRequest).stubs().will(returnValue(true));
    UbseRoleInfo currentNode;
    currentNode.nodeRole = election::ELECTION_ROLE_MASTER;
    MOCKER_CPP(&UbseGetCurrentNodeInfo).stubs().with(outBound(currentNode)).will(returnValue(UBSE_OK));
    BuildOperationMockSet();
    EXPECT_EQ(UBSE_OK, BuildOperationRespWhenSuccess(resp, errorCode, MemOperationType::SHARED_BORROW));
    EXPECT_EQ(UBSE_OK, BuildOperationRespWhenSuccess(resp, errorCode, MemOperationType::SHARED_ATTACH));
    EXPECT_EQ(UBSE_OK, BuildOperationRespWhenSuccess(resp, errorCode, MemOperationType::SHARED_DETACH));
    EXPECT_EQ(UBSE_OK, BuildOperationRespWhenSuccess(resp, errorCode, MemOperationType::FD_BORROW));
    EXPECT_EQ(UBSE_OK, BuildOperationRespWhenSuccess(resp, errorCode, MemOperationType::SHARED_RETURN));
    EXPECT_EQ(UBSE_OK, BuildOperationRespWhenSuccess(resp, errorCode, MemOperationType::NUMA_BORROW));
    EXPECT_EQ(UBSE_OK, BuildOperationRespWhenSuccess(resp, errorCode, MemOperationType::NUMA_RETURN));
    EXPECT_EQ(UBSE_OK, BuildOperationRespWhenSuccess(resp, errorCode, MemOperationType::FD_RETURN));
    EXPECT_EQ(UBSE_OK, BuildOperationRespWhenSuccess(resp, errorCode, MemOperationType::COMMON_RETURN));
    EXPECT_EQ(UBSE_OK, BuildOperationRespWhenSuccess(resp, errorCode, MemOperationType::COMMON_RETURN));
}

TEST_F(TestUbseMemControllerCommonHelper, InitializeResponseTest)
{
    UbseMemReturnReq req;
    UbseMemOperationResp resp;
    InitializeResponse(req, resp);
    EXPECT_EQ(req.name, resp.name);
    EXPECT_EQ(req.requestNodeId, resp.requestNodeId);
    EXPECT_EQ(req.requestId, resp.requestId);
}

TEST_F(TestUbseMemControllerCommonHelper, GetErrorCodeByObjStateTest)
{
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, GetErrorCodeByObjState(UBSE_MEM_IMPORT_DESTROYED, false));
    EXPECT_EQ(UBSE_ERR_UNIMPORT_SUCCESS, GetErrorCodeByObjState(UBSE_MEM_IMPORT_DESTROYED, true));
    EXPECT_EQ(UBSE_ERR_CREATING, GetErrorCodeByObjState(UBSE_MEM_IMPORT_RUNNING, false));
    EXPECT_EQ(UBSE_ERR_CREATING, GetErrorCodeByObjState(UBSE_MEM_EXPORT_RUNNING, false));
    EXPECT_EQ(UBSE_ERR_CREATING, GetErrorCodeByObjState(UBSE_MEM_EXPORT_SUCCESS, false));
    EXPECT_EQ(UBSE_ERR_DELETING, GetErrorCodeByObjState(UBSE_MEM_IMPORT_DESTROYING, false));
    EXPECT_EQ(UBSE_ERR_DELETING, GetErrorCodeByObjState(UBSE_MEM_EXPORT_DESTROYING, false));
    EXPECT_EQ(UBSE_ERR_EXISTED, GetErrorCodeByObjState(UBSE_MEM_IMPORT_SUCCESS, false));
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, GetErrorCodeByObjState(UBSE_MEM_EXPORT_DESTROYED, true));
}

namespace {
using ClosSummaryPutter = void (UbseGlobalLedgerSummaryStore::*)(const std::string&,
                                                                 const UbseGlobalLedgerSummaryItem&);

struct ClosReturnSummaryOps {
    ClosSummaryGetter getExport;
    ClosSummaryGetter getImport;
    ClosSummaryPutter putExport;
    ClosSummaryPutter putImport;
    MemType type;
    MemOperationType operation;
};

constexpr ClosReturnSummaryOps CLOS_RETURN_SUMMARY_OPS[] = {
    {&UbseGlobalLedgerSummaryStore::GetFdExportItem, &UbseGlobalLedgerSummaryStore::GetFdImportItem,
     &UbseGlobalLedgerSummaryStore::PutNodeFdExportItem, &UbseGlobalLedgerSummaryStore::PutNodeFdImportItem,
     MemType::FD, MemOperationType::FD_RETURN},
    {&UbseGlobalLedgerSummaryStore::GetNumaExportItem, &UbseGlobalLedgerSummaryStore::GetNumaImportItem,
     &UbseGlobalLedgerSummaryStore::PutNodeNumaExportItem, &UbseGlobalLedgerSummaryStore::PutNodeNumaImportItem,
     MemType::NUMA, MemOperationType::NUMA_RETURN},
    {&UbseGlobalLedgerSummaryStore::GetAddrExportItem, &UbseGlobalLedgerSummaryStore::GetAddrImportItem,
     &UbseGlobalLedgerSummaryStore::PutNodeAddrExportItem, &UbseGlobalLedgerSummaryStore::PutNodeAddrImportItem,
     MemType::ADDR, MemOperationType::ADDR_RETURN},
};
} // namespace

TEST_F(TestUbseMemControllerCommonHelper, LoadClosReturnContextSingleSidedTest)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    UbseMemReturnReq req{};
    req.name = "clos-context";
    req.importNodeId = "import-node";
    UbseMemOperationResp resp{};
    for (const auto& ops : CLOS_RETURN_SUMMARY_OPS) {
        SCOPED_TRACE(static_cast<int>(ops.type));
        store.Clear();
        UbseGlobalLedgerSummaryItem exportItem{};
        exportItem.name = req.name;
        exportItem.importNodeId = req.importNodeId;
        exportItem.state = UBSE_MEM_EXPORT_SUCCESS;
        exportItem.exportNumaInfos.emplace_back().nodeId = "export-node";
        (store.*ops.putExport)("export-node", exportItem);
        GlobalMasterReturnContext ctx{};
        ASSERT_EQ(UBSE_OK,
                  GlobalMasterLoadReturnContext(req, ctx, resp, ops.getExport, ops.getImport, ops.type, ops.operation));
        EXPECT_TRUE(ctx.hasExport);
        EXPECT_FALSE(ctx.hasImport);
        EXPECT_EQ("export-node", ctx.exportNodeId);

        store.Clear();
        UbseGlobalLedgerSummaryItem importItem{};
        importItem.name = req.name;
        importItem.importNodeId = req.importNodeId;
        importItem.state = UBSE_MEM_IMPORT_SUCCESS;
        (store.*ops.putImport)(req.importNodeId, importItem);
        ctx = {};
        ASSERT_EQ(UBSE_OK,
                  GlobalMasterLoadReturnContext(req, ctx, resp, ops.getExport, ops.getImport, ops.type, ops.operation));
        EXPECT_FALSE(ctx.hasExport);
        EXPECT_TRUE(ctx.hasImport);
        EXPECT_TRUE(ctx.exportNodeId.empty());

        store.Clear();
        importItem.exportNumaInfos.emplace_back().nodeId = "export-from-import-item";
        (store.*ops.putImport)(req.importNodeId, importItem);
        ctx = {};
        ASSERT_EQ(UBSE_OK,
                  GlobalMasterLoadReturnContext(req, ctx, resp, ops.getExport, ops.getImport, ops.type, ops.operation));
        EXPECT_FALSE(ctx.hasExport);
        EXPECT_TRUE(ctx.hasImport);
        EXPECT_EQ("export-from-import-item", ctx.exportNodeId);

        // UBSE_MEM_IMPORT_DESTROYED is treated as absent so a live export routes to single-export return.
        store.Clear();
        (store.*ops.putExport)("export-node", exportItem);
        importItem.state = UBSE_MEM_IMPORT_DESTROYED;
        (store.*ops.putImport)(req.importNodeId, importItem);
        ctx = {};
        ASSERT_EQ(UBSE_OK,
                  GlobalMasterLoadReturnContext(req, ctx, resp, ops.getExport, ops.getImport, ops.type, ops.operation));
        EXPECT_TRUE(ctx.hasExport);
        EXPECT_FALSE(ctx.hasImport);
        EXPECT_EQ("export-node", ctx.exportNodeId);
    }
}

TEST_F(TestUbseMemControllerCommonHelper, LoadClosReturnContext_TransientStatesRejected)
{
    struct Row {
        const char* tag;
        uint64_t id;
        UbseMemState exportState;
        UbseMemState importState;
        UbseResult error;
        size_t opsIndex;
    };
    const Row rows[] = {
        {"clos-return-destroying", 301, UBSE_MEM_EXPORT_DESTROYING, UBSE_MEM_IMPORT_DESTROYING, UBSE_ERR_DELETING, 0},
        {"clos-return-destroyed", 302, UBSE_MEM_EXPORT_DESTROYED, UBSE_MEM_IMPORT_DESTROYED, UBSE_ERR_NOT_EXIST, 1},
        {"clos-return-running", 303, UBSE_MEM_EXPORT_RUNNING, UBSE_MEM_IMPORT_RUNNING, UBSE_ERR_CREATING, 2},
    };
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    for (const auto& row : rows) {
        GlobalMockObject::verify();
        SCOPED_TRACE(row.tag);
        const auto& ops = CLOS_RETURN_SUMMARY_OPS[row.opsIndex];
        store.Clear();
        g_hop1.fail = {};
        MOCKER_CPP(&IsMemBorrowFeatureSupported).stubs().will(returnValue(true));
        MOCKER(&BuildOperationRespWhenFail).stubs().will(invoke(CaptureAddrBorrowBuildOperationRespWhenFail));

        UbseMemReturnReq req{};
        req.name = row.tag;
        req.importNodeId = "import-node";
        req.requestNodeId = "req-node";
        req.requestId = row.id;

        UbseGlobalLedgerSummaryItem item{};
        item.name = req.name;
        item.importNodeId = req.importNodeId;
        item.state = row.exportState;
        (store.*ops.putExport)("export-node", item);

        GlobalMasterReturnContext ctx{};
        UbseMemOperationResp resp{};
        EXPECT_EQ(row.error,
                  GlobalMasterLoadReturnContext(req, ctx, resp, ops.getExport, ops.getImport, ops.type, ops.operation));
        EXPECT_EQ(row.error, g_hop1.fail.errorCode);

        g_hop1.fail = {};
        auto admission = GlobalMasterCheckReturnAdmissionWithAuth(
            req, ctx, resp, ops.type, ops.operation, ops.getExport, ops.getImport,
            [](const UbseUdsInfo&, const GlobalMasterReturnContext&) { return true; }, [](const UbseUdsInfo&) {});
        EXPECT_FALSE(admission.ready);
        EXPECT_EQ(row.error, admission.result);
        EXPECT_EQ(row.error, g_hop1.fail.errorCode);

        store.Clear();
        item.state = row.importState;
        (store.*ops.putImport)(req.importNodeId, item);
        g_hop1.fail = {};
        ctx = {};
        EXPECT_EQ(row.error,
                  GlobalMasterLoadReturnContext(req, ctx, resp, ops.getExport, ops.getImport, ops.type, ops.operation));
        EXPECT_EQ(row.error, g_hop1.fail.errorCode);
    }
}

TEST_F(TestUbseMemControllerCommonHelper, CheckCommonReturnPermissionRejectsEmptyRealRequestNodeId)
{
    MOCKER(UbseGetMasterNodeId).expects(never());

    UbseUdsInfo ownerUds{};
    ownerUds.uid = 1000;
    ownerUds.username = "alice";
    UbseUdsInfo rootUds{};
    rootUds.uid = 0;
    rootUds.username = "root";

    // Empty realRequestNodeId must be rejected even when exportNodeId is empty and UDS matches or is root.
    EXPECT_FALSE(CheckCommonReturnPermission(ownerUds, ownerUds, "", "import-node", ""));
    EXPECT_FALSE(CheckCommonReturnPermission(ownerUds, rootUds, "", "import-node", ""));
    EXPECT_FALSE(CheckCommonReturnPermission(ownerUds, ownerUds, "", "", ""));
}

TEST_F(TestUbseMemControllerCommonHelper, StartClosBorrowExportSendFailureClearsBothSummaries)
{
    using Store = UbseGlobalLedgerSummaryStore;
    auto& store = Store::GetInstance();
    store.Clear();
    UbseMemFdBorrowReq req{};
    req.name = "clos-export-failure";
    req.importNodeId = "import-node";
    req.requestNodeId = "request-node";
    req.size = 128;
    UbseMemFdBorrowExportObj exportObj{};
    exportObj.req = req;
    exportObj.status.state = UBSE_MEM_EXPORT_RUNNING;
    UbseMemFdBorrowImportObj importObj{};
    importObj.req = req;
    importObj.status.state = UBSE_MEM_IMPORT_RUNNING;
    UbseMemOperationResp resp{};
    UbseRoleInfo currentNode{};
    currentNode.nodeRole = ELECTION_ROLE_MASTER;
    MOCKER_CPP(&UbseGetCurrentNodeInfo).stubs().with(outBound(currentNode)).will(returnValue(UBSE_OK));
    BuildOperationMockSet();
    MOCKER_CPP(&mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<UbseMemFdBorrowExportObj>)
        .stubs()
        .will(returnValue(UBSE_OK));
    GlobalMasterBorrowOps<UbseMemFdBorrowExportObj> mode{};
    mode.putExport = &Store::PutNodeFdExportItem;
    mode.putImport = &Store::PutNodeFdImportItem;
    mode.removeExport = &Store::RemoveNodeFdExportItem;
    mode.removeImport = &Store::RemoveNodeFdImportItem;
    mode.forwardExport = FailClosExport;
    mode.type = MemType::FD;
    mode.operation = MemOperationType::FD_BORROW;
    EXPECT_EQ(UBSE_ERROR,
              GlobalMasterStartBorrowExport(mode, req, "export-node", req.size, exportObj, importObj, resp));
    UbseGlobalLedgerSummaryItem item{};
    EXPECT_NE(UBSE_OK, store.GetFdExportItem(req.name, req.importNodeId, item));
    EXPECT_NE(UBSE_OK, store.GetFdImportItem(req.name, req.importNodeId, item));
    EXPECT_EQ(UBSE_MEM_STATE_FAILED, exportObj.status.state);
    EXPECT_EQ(UBSE_ERR_INTERNAL, resp.errorCode);
    store.Clear();
}

TEST_F(TestUbseMemControllerCommonHelper, DispatchClosReturnSendFailureRestoresSummaryState)
{
    using Store = UbseGlobalLedgerSummaryStore;
    auto& store = Store::GetInstance();
    store.Clear();
    UbseMemReturnReq req{};
    req.name = "clos-return-failure";
    req.importNodeId = "import-node";
    req.requestNodeId = "return-request-node";
    req.requestId = 909;
    UbseGlobalLedgerSummaryItem item{};
    item.name = req.name;
    item.importNodeId = req.importNodeId;
    item.requestId = 101;
    item.requestNodeId = "orig-import-req-node";
    item.importNumaId = 3;
    item.state = UBSE_MEM_IMPORT_SUCCESS;
    store.PutNodeFdImportItem(req.importNodeId, item);
    item.requestId = 201;
    item.requestNodeId = "orig-export-req-node";
    item.importNumaId = -1;
    item.state = UBSE_MEM_EXPORT_SUCCESS;
    store.PutNodeFdExportItem("export-node", item);

    GlobalMasterReturnContext ctx{};
    ctx.importNodeId = req.importNodeId;
    ctx.exportNodeId = "export-node";
    UbseMemFdBorrowImportObj importObj{};
    UbseMemFdBorrowExportObj exportObj{};
    UbseMemOperationResp resp{};
    UbseRoleInfo currentNode{};
    currentNode.nodeRole = ELECTION_ROLE_MASTER;
    MOCKER_CPP(&UbseGetCurrentNodeInfo).stubs().with(outBound(currentNode)).will(returnValue(UBSE_OK));
    BuildOperationMockSet();

    auto failUnimport = [&](const UbseMemFdBorrowImportObj& obj) {
        EXPECT_EQ(UBSE_MEM_IMPORT_DESTROYED, obj.status.expectState);
        EXPECT_EQ(909U, obj.req.requestId);
        EXPECT_EQ(909U, obj.returnReq.requestId);
        EXPECT_EQ("return-request-node", obj.returnReq.requestNodeId);
        EXPECT_EQ(UBSE_OK, store.GetFdImportItem(req.name, req.importNodeId, item));
        EXPECT_EQ(UBSE_MEM_IMPORT_DESTROYING, item.state);
        EXPECT_EQ(909U, item.requestId);
        EXPECT_EQ("return-request-node", item.requestNodeId);
        EXPECT_EQ(3, item.importNumaId);
        return UBSE_ERROR;
    };
    EXPECT_EQ(UBSE_OK, GlobalMasterDispatchUnimport(req, ctx, importObj, resp, MemType::FD, MemOperationType::FD_RETURN,
                                                    failUnimport));
    EXPECT_EQ(UBSE_MEMCONTROLLER_ERROR_UNIMPORT_FAILED, resp.errorCode);
    EXPECT_EQ(UBSE_MEM_IMPORT_DESTROYING, importObj.status.state);
    EXPECT_EQ(UBSE_OK, store.GetFdImportItem(req.name, req.importNodeId, item));
    EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, item.state);
    EXPECT_EQ(101U, item.requestId);
    EXPECT_EQ("orig-import-req-node", item.requestNodeId);
    EXPECT_EQ(3, item.importNumaId);

    auto failUnexport = [&](const UbseMemFdBorrowExportObj& obj) {
        EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYED, obj.status.expectState);
        EXPECT_EQ(909U, obj.req.requestId);
        EXPECT_EQ(909U, obj.returnReq.requestId);
        EXPECT_EQ("return-request-node", obj.returnReq.requestNodeId);
        EXPECT_EQ(UBSE_OK, store.GetFdExportItem(req.name, req.importNodeId, item));
        EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, item.state);
        EXPECT_EQ(909U, item.requestId);
        EXPECT_EQ("return-request-node", item.requestNodeId);
        return UBSE_ERROR;
    };
    EXPECT_EQ(UBSE_OK, GlobalMasterDispatchUnexport(req, ctx, exportObj, resp, MemType::FD, MemOperationType::FD_RETURN,
                                                    req.requestNodeId, failUnexport));
    EXPECT_EQ(UBSE_ERR_UNIMPORT_SUCCESS, resp.errorCode);
    EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, exportObj.status.state);
    EXPECT_EQ(UBSE_OK, store.GetFdExportItem(req.name, req.importNodeId, item));
    EXPECT_EQ(UBSE_MEM_EXPORT_SUCCESS, item.state);
    EXPECT_EQ(201U, item.requestId);
    EXPECT_EQ("orig-export-req-node", item.requestNodeId);
    store.Clear();
}

TEST_F(TestUbseMemControllerCommonHelper, ImportToAddDecoderEntryTest)
{
    std::pair<uint32_t, uint32_t> chipDiePair;
    UbseMemNumaBorrowImportObj importObj;
    UbseMemObmmInfo ubseMemObmmInfo;
    ubseMemObmmInfo.memId = 1;
    importObj.exportObmmInfo.push_back(ubseMemObmmInfo);
    ImportDecoderParam importParam;
    chipDiePair = std::make_pair(0x1234, 0x5678);
    importParam = {.importType = 0x01,
                   .decoderIdx = 0x02,
                   .portSet = 0x12345678,
                   .flag = 0x87654321,
                   .handle = 0xABCDEF0123456789};
    auto res = ImportToAddDecoderEntry(chipDiePair, importObj.exportObmmInfo, importParam, importObj.status);
    EXPECT_EQ(UBSE_ERROR_MODULE_LOAD_FAILED, res);
}

TEST_F(TestUbseMemControllerCommonHelper, ImportToAddDecoderEntryNotPreOnlineTest)
{
    std::pair<uint32_t, uint32_t> chipDiePair;
    UbseMemNumaBorrowImportObj importObj;
    UbseMemObmmInfo ubseMemObmmInfo;
    ubseMemObmmInfo.memId = 1;
    importObj.exportObmmInfo.push_back(ubseMemObmmInfo);
    ImportDecoderParam importParam;
    chipDiePair = std::make_pair(0x1234, 0x5678);
    importParam = {.importType = 0x01,
                   .decoderIdx = 0x02,
                   .portSet = 0x12345678,
                   .flag = 0x87654321,
                   .handle = 0xABCDEF0123456789};
    auto res = ImportToAddDecoderEntry(chipDiePair, importObj.exportObmmInfo, importParam, importObj.status);
    EXPECT_EQ(UBSE_ERROR_MODULE_LOAD_FAILED, res);
}

TEST_F(TestUbseMemControllerCommonHelper, UnImportToAddDecoderEntryTest)
{
    std::pair<uint32_t, uint32_t> chipDiePair;
    UbseMemNumaBorrowImportObj importObj;
    UbseMemObmmInfo ubseMemObmmInfo;
    ubseMemObmmInfo.memId = 1;
    importObj.exportObmmInfo.push_back(ubseMemObmmInfo);
    UbseMamiMemImportResult importResult;
    importResult.marId = 0;
    importObj.status.decoderResult.push_back(importResult);
    UnimportToDelDecoderEntry(chipDiePair, importObj.status, 0);
    EXPECT_EQ(0, importObj.status.importResults.size());
}

// 测试用例1: 正常情况，所有参数都有效
TEST_F(TestUbseMemControllerCommonHelper, UbseMemCreateWithLenderReqIsValidTest)
{
    UbseMemBorrower borrower = {"node1"};
    std::string name = "valid_name";
    uint64_t size = 4 * 1024 * 1024;
    UbseMemNumaLender lender{.slotId = 1, .socketId = 1, .numaId = 0, .size = size};
    std::vector<UbseMemNumaLender> lenders;
    lenders.push_back(lender);
    // 1. 测试所有参数都有效的情况
    {
        EXPECT_EQ(UBSE_OK, UbseMemCreateWithLenderReqIsValid(name, borrower, lenders));
    }
    // 2. 测试名称无效的情况
    {
        std::string invalidName = "invalid_name!";
        EXPECT_EQ(UBSE_ERR_INVALID_ARG, UbseMemCreateWithLenderReqIsValid(invalidName, borrower, lenders));
    }
    // 3. 测试 borrower 的 nodeId 为空的情况
    {
        UbseMemBorrower emptyBorrower = {""};
        EXPECT_EQ(UBSE_ERR_INVALID_ARG, UbseMemCreateWithLenderReqIsValid(name, emptyBorrower, lenders));
    }
    // 4. 测试 lenders 为空的情况
    {
        std::vector<UbseMemNumaLender> emptyLenders;
        EXPECT_EQ(UBSE_ERR_INVALID_ARG, UbseMemCreateWithLenderReqIsValid(name, borrower, emptyLenders));
    }
    // 5. 测试 lenders 数量超过最大值的情况
    {
        std::vector<UbseMemNumaLender> tooManyLenders(5, {.slotId = 1, .socketId = 1, .numaId = 0, .size = size});
        EXPECT_EQ(UBSE_ERR_INVALID_ARG, UbseMemCreateWithLenderReqIsValid(name, borrower, tooManyLenders));
    }
    // 6. 测试 lender 的 size 小于最小值的情况
    {
        std::vector<UbseMemNumaLender> smallLender{{.slotId = 1, .socketId = 1, .numaId = 0, .size = 0}};
        EXPECT_EQ(UBSE_ERR_INVALID_ARG, UbseMemCreateWithLenderReqIsValid(name, borrower, smallLender));
    }
}

TEST_F(TestUbseMemControllerCommonHelper, ConvertUbseMemNumaCreateWithLenderReqTest)
{
    // 初始化测试数据
    std::string name = "test_numa";
    uint64_t size = 4 * 1024 * 1024;
    ;
    UbseMemBorrower borrower = {"1", 0, 0, name};
    std::vector<UbseMemNumaLender> lenders = {{0, 1, 0, size}, {1, 2, 1, size}};
    uint8_t usrInfo[UBSE_MAX_USR_INFO_LEN] = {0}; // 假设的 usrInfo 数据
    UbseRoleInfo currentRoleInfo;
    currentRoleInfo.nodeId = "1";
    MOCKER_CPP(&UbseGetCurrentNodeInfo).stubs().with(outBound(currentRoleInfo)).will(returnValue(UBSE_OK));
    UbseMemNumaBorrowReq numaBorrowReq;
    // 调用被测函数
    auto ret = ConvertUbseMemNumaCreateWithLenderReq(name, borrower, lenders, usrInfo, numaBorrowReq);
    // 验证返回值
    EXPECT_EQ(ret, UBSE_OK);
    // 验证 numaBorrowReq 的各个字段
    EXPECT_EQ(numaBorrowReq.name, name);
    EXPECT_EQ(numaBorrowReq.requestNodeId, currentRoleInfo.nodeId);
    EXPECT_EQ(numaBorrowReq.importNodeId, borrower.nodeId);
    EXPECT_EQ(numaBorrowReq.srcSocket, borrower.affinitySocketId);
    EXPECT_EQ(numaBorrowReq.udsInfo.uid, borrower.uid);
    EXPECT_EQ(numaBorrowReq.udsInfo.username, borrower.username);
    EXPECT_EQ(numaBorrowReq.size, lenders.size() * size); // 假设的 lenders 的 size 总和

    // 验证 lenderLocs 和 lenderSizes
    EXPECT_EQ(numaBorrowReq.lenderLocs.size(), lenders.size());
    EXPECT_EQ(numaBorrowReq.lenderSizes.size(), lenders.size());
    for (size_t i = 0; i < lenders.size(); ++i) {
        EXPECT_EQ(numaBorrowReq.lenderLocs[i].nodeId, std::to_string(lenders[i].slotId));
        EXPECT_EQ(numaBorrowReq.lenderLocs[i].numaId, static_cast<uint32_t>(lenders[i].numaId));
        EXPECT_EQ(numaBorrowReq.lenderSizes[i], lenders[i].size);
    }
    // 验证 usrInfo 是否正确复制
    EXPECT_EQ(memcmp(numaBorrowReq.usrInfo, usrInfo, UBSE_MAX_USR_INFO_LEN), 0);
}

TEST_F(TestUbseMemControllerCommonHelper, UbseMemCreateReqIsValidTest)
{
    // 公用的测试数据初始化
    std::string validName = "valid_name";
    std::string invalidName = "!invalid@name"; // 假设util::CheckName不接受特殊字符
    std::string emptyNodeId = "";
    std::string validNodeId = "1";
    const size_t minMemSize = 4 * 1024 * 1024;

    // 测试用例1: 所有参数有效
    {
        UbseMemBorrower borrower{validNodeId};
        UbseMemNumaCreateOpt opt{minMemSize};
        ASSERT_EQ(UbseMemCreateReqIsValid(validName, borrower, opt), UBSE_OK);
    }
    // 测试用例2: 名称无效
    {
        UbseMemBorrower borrower{validNodeId};
        UbseMemNumaCreateOpt opt{minMemSize};
        ASSERT_EQ(UbseMemCreateReqIsValid(invalidName, borrower, opt), UBSE_ERR_INVALID_ARG);
    }
    // 测试用例3: nodeId为空
    {
        UbseMemBorrower borrower{emptyNodeId};
        UbseMemNumaCreateOpt opt{minMemSize};
        ASSERT_EQ(UbseMemCreateReqIsValid(validName, borrower, opt), UBSE_ERR_INVALID_ARG);
    }
    // 测试用例4: 内存大小不足
    {
        UbseMemBorrower borrower{validNodeId};
        UbseMemNumaCreateOpt opt{minMemSize - 1}; // 故意减1使大小无效
        ASSERT_EQ(UbseMemCreateReqIsValid(validName, borrower, opt), UBSE_ERR_INVALID_ARG);
    }
}

TEST_F(TestUbseMemControllerCommonHelper, ConvertUbseMemNumaCreateReqTest)
{
    // 初始化测试数据
    std::string validName = "test_numa";
    std::string longName(100, 'a');       // 超长名称测试
    uint64_t validSize = 4 * 1024 * 1024; // 4MB
    uint64_t invalidSize = 0;             // 无效大小

    // 构造有效的borrower对象
    UbseMemBorrower validBorrower;
    validBorrower.nodeId = "1";
    validBorrower.affinitySocketId = 0;
    validBorrower.uid = 1000;
    validBorrower.username = "test_user";

    // 构造无效的borrower对象
    UbseMemBorrower invalidBorrower;
    invalidBorrower.nodeId = ""; // 空nodeId

    // 构造有效的opt对象
    UbseMemNumaCreateOpt validOpt;
    validOpt.size = validSize;
    validOpt.highWatermark = 80;
    for (auto& byte : validOpt.usrInfo) {
        byte = 'A';
    }
    // 构造无效的opt对象
    UbseMemNumaCreateOpt invalidOpt;
    invalidOpt.size = invalidSize;

    UbseRoleInfo currentRoleInfo;
    currentRoleInfo.nodeId = "1";
    MOCKER_CPP(&UbseGetCurrentNodeInfo).stubs().with(outBound(currentRoleInfo)).will(returnValue(UBSE_OK));
    // 测试用例1: 正常转换
    {
        UbseMemNumaBorrowReq req;
        EXPECT_EQ(ConvertUbseMemNumaCreateReq(validName, validBorrower, validOpt, req), UBSE_OK);
        // 基础字段验证
        EXPECT_EQ(req.name, validName);
        EXPECT_EQ(req.importNodeId, validBorrower.nodeId);
        EXPECT_EQ(req.size, validOpt.size);
        EXPECT_EQ(memcmp(req.usrInfo, validOpt.usrInfo, UBSE_MAX_USR_INFO_LEN), 0);

        // 新增关键字段验证
        EXPECT_EQ(req.requestNodeId, currentRoleInfo.nodeId);
        EXPECT_EQ(req.srcSocket, validBorrower.affinitySocketId);
        EXPECT_EQ(req.udsInfo.uid, validBorrower.uid);
        EXPECT_EQ(req.udsInfo.username, validBorrower.username);
        EXPECT_EQ(req.distance, static_cast<ubse::adapter_plugins::mmi::UbseMemDistance>(validOpt.distance));
        EXPECT_EQ(req.highWatermark, validOpt.highWatermark);
    }
    // 测试用例2: 用户信息拷贝失败
    {
        // 模拟memcpy_s失败
        MOCKER_CPP(&memcpy_s).stubs().will(returnValue(1));
        UbseMemNumaBorrowReq req;
        EXPECT_EQ(ConvertUbseMemNumaCreateReq(validName, validBorrower, validOpt, req), UBSE_ERR_INVALID_ARG);
    }
}

TEST_F(TestUbseMemControllerCommonHelper, UbseMemCreateWithCandidateReqIsValid)
{
    // 公用的测试数据初始化
    const std::string validName = "valid_name";
    const std::string invalidName = "!invalid@name";
    const std::string validNodeId = "1";
    const size_t minMemSize = 4 * 1024 * 1024;
    const std::vector<std::string> validSlotIds = {"1", "2", "3"};
    const std::vector<uint32_t> emptySlotIds = {};

    UbseMemNumaCandidateOpt validOpt;
    validOpt.slotIds = validSlotIds;
    validOpt.size = minMemSize;
    UbseMemBorrower validBorrower{validNodeId};
    // 测试用例1: 所有参数有效
    {
        ASSERT_EQ(UbseMemCreateWithCandidateReqIsValid(validName, validBorrower, validOpt), UBSE_OK);
    }
    // 测试用例2: 名称无效
    {
        ASSERT_EQ(UbseMemCreateWithCandidateReqIsValid(invalidName, validBorrower, validOpt), UBSE_ERR_INVALID_ARG);
    }
    // 测试用例3: nodeId为空
    {
        UbseMemBorrower borrower;
        ASSERT_EQ(UbseMemCreateWithCandidateReqIsValid(validName, borrower, validOpt), UBSE_ERR_INVALID_ARG);
    }
    // 测试用例4: 内存大小不足
    {
        UbseMemNumaCandidateOpt opt;
        opt.size = minMemSize - 1;
        opt.slotIds = validSlotIds;
        ASSERT_EQ(UbseMemCreateWithCandidateReqIsValid(validName, validBorrower, opt), UBSE_ERR_INVALID_ARG);
    }
    // 测试用例5: slotIds为空
    {
        UbseMemNumaCandidateOpt opt;
        opt.size = minMemSize;
        ASSERT_EQ(UbseMemCreateWithCandidateReqIsValid(validName, validBorrower, opt), UBSE_ERR_INVALID_ARG);
    }
    // 测试用例6: 多个无效条件同时存在
    {
        UbseMemBorrower borrower;
        UbseMemNumaCandidateOpt opt;
        opt.size = minMemSize - 1;
        ASSERT_EQ(UbseMemCreateWithCandidateReqIsValid(invalidName, borrower, opt), UBSE_ERR_INVALID_ARG);
    }
}

TEST_F(TestUbseMemControllerCommonHelper, ConvertUbseMemNumaCreateWithCandidateReq)
{
    // 初始化测试数据
    std::string name = "test_numa";
    uint64_t size = 4 * 1024 * 1024;
    UbseMemBorrower borrower = {"1", 0, 0, "test_user"};
    std::vector<std::string> slotIds = {"1", "2", "3"};
    // 设置用户信息
    uint8_t usrInfo[UBSE_MAX_USR_INFO_LEN] = {0};
    for (size_t i = 0; i < UBSE_MAX_USR_INFO_LEN; ++i) {
        usrInfo[i] = 'A';
    }
    // 设置当前节点信息
    UbseRoleInfo currentRoleInfo;
    currentRoleInfo.nodeId = "1";
    MOCKER_CPP(&UbseGetCurrentNodeInfo).stubs().with(outBound(currentRoleInfo)).will(returnValue(UBSE_OK));

    // 准备被测对象
    UbseMemNumaCandidateOpt opt;
    opt.size = size;
    opt.highWatermark = 80;
    opt.slotIds = slotIds;
    for (size_t i = 0; i < UBSE_MAX_USR_INFO_LEN; ++i) {
        opt.usrInfo[i] = usrInfo[i];
    }
    // 准备输出对象
    UbseMemNumaBorrowReq numaBorrowReq;

    // 调用被测函数
    auto ret = ConvertUbseMemNumaCreateWithCandidateReq(name, borrower, opt, numaBorrowReq);

    // 验证返回值
    EXPECT_EQ(ret, UBSE_OK);

    // 验证基本字段
    EXPECT_EQ(numaBorrowReq.name, name);
    EXPECT_EQ(numaBorrowReq.requestNodeId, currentRoleInfo.nodeId);
    EXPECT_EQ(numaBorrowReq.importNodeId, borrower.nodeId);
    EXPECT_EQ(numaBorrowReq.size, opt.size);
    EXPECT_EQ(numaBorrowReq.distance, static_cast<ubse::adapter_plugins::mmi::UbseMemDistance>(opt.distance));
    EXPECT_EQ(numaBorrowReq.srcSocket, borrower.affinitySocketId);
    EXPECT_EQ(numaBorrowReq.highWatermark, opt.highWatermark);

    // 验证用户信息
    EXPECT_EQ(memcmp(numaBorrowReq.usrInfo, usrInfo, UBSE_MAX_USR_INFO_LEN), 0);

    // 验证用户认证信息
    EXPECT_EQ(numaBorrowReq.udsInfo.uid, borrower.uid);
    EXPECT_EQ(numaBorrowReq.udsInfo.username, borrower.username);

    // 验证候选节点列表
    EXPECT_EQ(numaBorrowReq.candidateNodeList.size(), slotIds.size());
    for (size_t i = 0; i < slotIds.size(); ++i) {
        EXPECT_EQ(numaBorrowReq.candidateNodeList[i], slotIds[i]);
    }

    // 测试用例2: 用户信息拷贝失败
    {
        // 模拟memcpy_s失败
        MOCKER_CPP(&memcpy_s).stubs().will(returnValue(1));
        UbseMemNumaBorrowReq req;
        EXPECT_EQ(ConvertUbseMemNumaCreateWithCandidateReq(name, borrower, opt, req), UBSE_ERR_INVALID_ARG);
    }
}

TEST_F(TestUbseMemControllerCommonHelper, UbseMemDeleteReqIsValidTest)
{
    // 测试用例1: 正常情况，所有参数都有效
    {
        std::string validName = "valid_name";
        UbseMemBorrower validBorrower = {"node1"};
        EXPECT_EQ(UBSE_OK, UbseMemDeleteReqIsValid(validName, validBorrower));
    }
    // 测试用例2: 名称无效的情况
    {
        std::string invalidName = "!invalid@name";
        UbseMemBorrower validBorrower = {"node1"};
        EXPECT_EQ(UBSE_ERR_INVALID_ARG, UbseMemDeleteReqIsValid(invalidName, validBorrower));
    }
    // 测试用例3: borrower的nodeId为空的情况
    {
        std::string validName = "valid_name";
        UbseMemBorrower emptyBorrower = {""};
        EXPECT_EQ(UBSE_ERR_INVALID_ARG, UbseMemDeleteReqIsValid(validName, emptyBorrower));
    }
    // 测试用例4: 名称和nodeId同时无效
    {
        std::string invalidName = "!invalid@name";
        UbseMemBorrower emptyBorrower = {""};
        EXPECT_EQ(UBSE_ERR_INVALID_ARG, UbseMemDeleteReqIsValid(invalidName, emptyBorrower));
    }
    // 测试用例5: 空名称
    {
        std::string emptyName = "";
        UbseMemBorrower validBorrower = {"node1"};
        EXPECT_EQ(UBSE_ERR_INVALID_ARG, UbseMemDeleteReqIsValid(emptyName, validBorrower));
    }
}

TEST_F(TestUbseMemControllerCommonHelper, UbseMemAddrCreateReqIsValidTest)
{
    // 测试用例1: 所有参数都有效
    {
        std::string validName = "valid_name";
        UbseMemBorrower validBorrower = {"node1"};
        UbseMemProcessLender validLender;
        validLender.pid = 1234;
        validLender.vaLists = {{.size = 4 * 1024 * 1024}}; // 4MB

        EXPECT_EQ(UBSE_OK, UbseMemAddrCreateReqIsValid(validName, validBorrower, validLender));
    }

    // 测试用例2: 名称无效
    {
        std::string invalidName = "!invalid@name";
        UbseMemBorrower validBorrower = {"node1"};
        UbseMemProcessLender validLender;
        validLender.pid = 1234;
        validLender.vaLists = {{.size = 4 * 1024 * 1024}};

        EXPECT_EQ(UBSE_ERR_INVALID_ARG, UbseMemAddrCreateReqIsValid(invalidName, validBorrower, validLender));
    }

    // 测试用例3: borrower的nodeId为空
    {
        std::string validName = "valid_name";
        UbseMemBorrower emptyBorrower = {""};
        UbseMemProcessLender validLender;
        validLender.pid = 1234;
        validLender.vaLists = {{.size = 4 * 1024 * 1024}};

        EXPECT_EQ(UBSE_ERR_INVALID_ARG, UbseMemAddrCreateReqIsValid(validName, emptyBorrower, validLender));
    }

    // 测试用例4: lender的pid为0
    {
        std::string validName = "valid_name";
        UbseMemBorrower validBorrower = {"node1"};
        UbseMemProcessLender invalidLender;
        invalidLender.pid = 0;
        invalidLender.vaLists = {{.size = 4 * 1024 * 1024}};

        EXPECT_EQ(UBSE_ERR_INVALID_ARG, UbseMemAddrCreateReqIsValid(validName, validBorrower, invalidLender));
    }

    // 测试用例5: lender的vaLists为空
    {
        std::string validName = "valid_name";
        UbseMemBorrower validBorrower = {"node1"};
        UbseMemProcessLender invalidLender;
        invalidLender.pid = 1234;
        invalidLender.vaLists = {};

        EXPECT_EQ(UBSE_OK, UbseMemAddrCreateReqIsValid(validName, validBorrower, invalidLender));
    }

    // 测试用例6: lender的vaLists中size小于最小值
    {
        std::string validName = "valid_name";
        UbseMemBorrower validBorrower = {"node1"};
        UbseMemProcessLender invalidLender;
        invalidLender.pid = 1234;
        invalidLender.vaLists = {{.size = 0}}; // 小于最小值

        EXPECT_EQ(UBSE_ERR_INVALID_ARG, UbseMemAddrCreateReqIsValid(validName, validBorrower, invalidLender));
    }

    // 测试用例7: 多个无效条件同时存在
    {
        std::string invalidName = "!invalid@name";
        UbseMemBorrower emptyBorrower = {""};
        UbseMemProcessLender invalidLender;
        invalidLender.pid = 0;
        invalidLender.vaLists = {{.size = 0}};

        EXPECT_EQ(UBSE_ERR_INVALID_ARG, UbseMemAddrCreateReqIsValid(invalidName, emptyBorrower, invalidLender));
    }
}

TEST_F(TestUbseMemControllerCommonHelper, ConvertUbseMemAddrCreateReqTest)
{
    // 测试用例1: 正常情况，所有参数都有效
    {
        std::string name = "valid_name";
        UbseMemBorrower borrower = {"node1", 0, 0, ""};
        UbseMemProcessLender lender;
        lender.pid = 1234;
        lender.socketId = 1;
        lender.slotId = 1;
        lender.vaLists = {{.addr = 0x1000, .size = 4 * 1024 * 1024}}; // 4MB
        uint32_t flag = 0;
        UbseMemAddrBorrowReq addrBorrowReq;
        // 设置当前节点信息
        UbseRoleInfo currentRoleInfo;
        currentRoleInfo.nodeId = "1";
        uint8_t mode = 0;
        MOCKER_CPP(&UbseGetCurrentNodeInfo).stubs().with(outBound(currentRoleInfo)).will(returnValue(UBSE_OK));
        ConvertUbseMemAddrCreateReq(name, borrower, lender, flag, mode, addrBorrowReq);
        // 验证结果
        EXPECT_EQ(addrBorrowReq.name, name);
        EXPECT_EQ(addrBorrowReq.requestNodeId, currentRoleInfo.nodeId);
        EXPECT_EQ(addrBorrowReq.importNodeId, borrower.nodeId);
        EXPECT_EQ(addrBorrowReq.srcSocket, borrower.affinitySocketId);
        EXPECT_EQ(addrBorrowReq.exportNodeId, std::to_string(lender.slotId));
        EXPECT_EQ(addrBorrowReq.dstSocket, lender.socketId);
        EXPECT_EQ(addrBorrowReq.exportPid, lender.pid);
        EXPECT_EQ(addrBorrowReq.ubseMemPrivData.wrDelayComp, flag);

        // 验证地址列表
        ASSERT_EQ(addrBorrowReq.exportAddrList.size(), 1);
        EXPECT_EQ(addrBorrowReq.exportAddrList[0].addr, 0x1000);
        EXPECT_EQ(addrBorrowReq.exportAddrList[0].size, 4 * 1024 * 1024);
    }
    // 测试用例2: 空名称
    {
        std::string name = "";
        UbseMemBorrower borrower = {"node1", 0, 0, ""};
        UbseMemProcessLender lender;
        lender.pid = 1234;
        lender.vaLists = {{.size = 4 * 1024 * 1024}};
        uint32_t flag = 0;
        uint8_t mode = 0;
        UbseMemAddrBorrowReq addrBorrowReq;
        ConvertUbseMemAddrCreateReq(name, borrower, lender, flag, mode, addrBorrowReq);
        EXPECT_EQ(addrBorrowReq.name, name); // 空名称应该被保留
    }
    // 测试用例3: 空vaLists
    {
        std::string name = "valid_name";
        UbseMemBorrower borrower = {"node1", 0, 0, ""};
        UbseMemProcessLender lender;
        lender.pid = 1234;
        lender.vaLists = {}; // 空列表
        uint32_t flag = 0;
        uint8_t mode = 0;
        UbseMemAddrBorrowReq addrBorrowReq;
        ConvertUbseMemAddrCreateReq(name, borrower, lender, flag, mode, addrBorrowReq);
        EXPECT_TRUE(addrBorrowReq.exportAddrList.empty());
    }
    // 测试用例4: 多个地址
    {
        std::string name = "multi_addr";
        UbseMemBorrower borrower = {"node1", 0, 0, ""};
        UbseMemProcessLender lender;
        lender.pid = 1234;
        lender.vaLists = {{.addr = 0x1000, .size = 4 * 1024 * 1024}, {.addr = 0x2000, .size = 8 * 1024 * 1024}};
        uint32_t flag = 0;
        UbseMemAddrBorrowReq addrBorrowReq;
        uint8_t mode = 0;
        ConvertUbseMemAddrCreateReq(name, borrower, lender, flag, mode, addrBorrowReq);
        ASSERT_EQ(addrBorrowReq.exportAddrList.size(), 2);
        EXPECT_EQ(addrBorrowReq.exportAddrList[0].addr, 0x1000);
        EXPECT_EQ(addrBorrowReq.exportAddrList[0].size, 4 * 1024 * 1024);
        EXPECT_EQ(addrBorrowReq.exportAddrList[1].addr, 0x2000);
        EXPECT_EQ(addrBorrowReq.exportAddrList[1].size, 8 * 1024 * 1024);
    }
}

TEST_F(TestUbseMemControllerCommonHelper, ConvertUbseMemDeleteReqTest)
{
    // 测试用例1: 正常情况，所有参数都有效
    {
        std::string name = "valid_name";
        UbseMemBorrower borrower = {"node1", 0, 0, ""};
        UbseMemReturnReq returnReq;
        // 设置当前节点信息
        UbseRoleInfo currentRoleInfo;
        currentRoleInfo.nodeId = "1";
        MOCKER_CPP(&UbseGetCurrentNodeInfo).stubs().with(outBound(currentRoleInfo)).will(returnValue(UBSE_OK));
        // 调用被测函数
        ConvertUbseMemDeleteReq(name, borrower, returnReq);
        // 验证结果
        EXPECT_EQ(returnReq.name, name);
        EXPECT_EQ(returnReq.requestNodeId, currentRoleInfo.nodeId);
        EXPECT_EQ(returnReq.importNodeId, borrower.nodeId);
        // 验证requestId是否生成
        EXPECT_NE(returnReq.requestId, 0);
    }

    // 测试用例2: 空名称
    {
        std::string name = "";
        UbseMemBorrower borrower = {"node1", 0, 0, ""};
        UbseMemReturnReq returnReq;
        // 设置当前节点信息
        UbseRoleInfo currentRoleInfo;
        currentRoleInfo.nodeId = "1";
        MOCKER_CPP(&UbseGetCurrentNodeInfo).stubs().with(outBound(currentRoleInfo)).will(returnValue(UBSE_OK));
        // 调用被测函数
        ConvertUbseMemDeleteReq(name, borrower, returnReq);
        // 验证结果
        EXPECT_EQ(returnReq.name, name); // 空名称应该被保留
        EXPECT_EQ(returnReq.requestNodeId, currentRoleInfo.nodeId);
        EXPECT_EQ(returnReq.importNodeId, borrower.nodeId);
        EXPECT_NE(returnReq.requestId, 0);
    }

    // 测试用例3: 空nodeId
    {
        std::string name = "valid_name";
        UbseMemBorrower borrower = {"", 0, 0, ""};
        UbseMemReturnReq returnReq;
        // 设置当前节点信息
        UbseRoleInfo currentRoleInfo;
        currentRoleInfo.nodeId = "1";
        MOCKER_CPP(&UbseGetCurrentNodeInfo).stubs().with(outBound(currentRoleInfo)).will(returnValue(UBSE_OK));
        // 调用被测函数
        ConvertUbseMemDeleteReq(name, borrower, returnReq);
        // 验证结果
        EXPECT_EQ(returnReq.name, name);
        EXPECT_EQ(returnReq.requestNodeId, currentRoleInfo.nodeId);
        EXPECT_EQ(returnReq.importNodeId, borrower.nodeId); // 空nodeId应该被保留
        EXPECT_NE(returnReq.requestId, 0);
    }
}

ubse::nodeController::UbseNodeInfo CreateTestNode(ubse::nodeController::UbseNodeClusterState state)
{
    ubse::nodeController::UbseNodeInfo node;
    node.nodeId = "1";
    node.clusterState = state;
    return node;
}

TEST_F(TestUbseMemControllerCommonHelper, WaitInitLedgerSuccessNotExistTest)
{
    MOCKER_CPP(&UbseNodeController::GetNodeById).stubs().will(returnValue(ubse::nodeController::UbseNodeInfo()));
    EXPECT_EQ(WaitInitLedgerSuccess(TEST_NODE_ID), UBSE_ERR_NODE_NOT_EXIST);
}

TEST_F(TestUbseMemControllerCommonHelper, WaitInitLedgerSuccessSuccessTest)
{
    UbseInitLedgerState::GetInstance().SetInitLedgerDone(TEST_NODE_ID, true);
    auto node = CreateTestNode(ubse::nodeController::UbseNodeClusterState::UBSE_NODE_WORKING);
    MOCKER_CPP(&UbseNodeController::GetNodeById).stubs().will(returnValue(node));
    EXPECT_EQ(WaitInitLedgerSuccess(TEST_NODE_ID), UBSE_OK);
}

TEST_F(TestUbseMemControllerCommonHelper, WaitInitLedgerSuccessFailedTest)
{
    MOCKER_CPP(&UbseInitLedgerState::WaitInitLedgerDone).stubs().will(returnValue(false));
    auto node = CreateTestNode(ubse::nodeController::UbseNodeClusterState::UBSE_NODE_SMOOTHING);
    MOCKER_CPP(&UbseNodeController::GetNodeById).stubs().will(returnValue(node));
    EXPECT_EQ(WaitInitLedgerSuccess(TEST_NODE_ID), UBSE_MEMCONTROLLER_ERROR_PAR_SUCCESS);
}

TEST_F(TestUbseMemControllerCommonHelper, WaitInitLedgerSuccessNodeFaultTest)
{
    MOCKER_CPP(&UbseInitLedgerState::WaitInitLedgerDone).stubs().will(returnValue(false));
    auto node = CreateTestNode(ubse::nodeController::UbseNodeClusterState::UBSE_NODE_FAULT);
    MOCKER_CPP(&UbseNodeController::GetNodeById).stubs().will(returnValue(node));
    EXPECT_EQ(WaitInitLedgerSuccess(TEST_NODE_ID), UBSE_MEMCONTROLLER_ERROR_PAR_SUCCESS);
}

namespace {
BorrowFailedAdviceCtx gCapturedClosReturnAdvice{};
uint32_t gClosReturnAdviceCalls = 0;

void CaptureClosReturnAdvice(const BorrowFailedAdviceCtx& ctx)
{
    ++gClosReturnAdviceCalls;
    gCapturedClosReturnAdvice = ctx;
}
} // namespace

namespace {
struct CallFlags {
    bool destroy = false;
    bool success = false;
    bool failure = false;
};

auto Flag(bool& called)
{
    return [&called] {
        called = true;
        return UBSE_ERROR;
    };
}

UbseGlobalLedgerSummaryItem SeedFdImportDestroying(const std::string& name, uint64_t reqId)
{
    UbseGlobalLedgerSummaryItem item{};
    item.name = name;
    item.importNodeId = "import-node";
    item.requestId = reqId;
    item.state = UBSE_MEM_IMPORT_DESTROYING;
    UbseGlobalLedgerSummaryStore::GetInstance().PutNodeFdImportItem(item.importNodeId, item);
    return item;
}

UbseMemFdBorrowImportObj MakeDestroyedImportObj(const UbseGlobalLedgerSummaryItem& importItem, UbseMemState state,
                                                const std::string& requestNode = "")
{
    UbseMemFdBorrowImportObj importObj{};
    importObj.req.name = importItem.name;
    importObj.req.importNodeId = importItem.importNodeId;
    importObj.req.requestId = importItem.requestId;
    importObj.status.state = state;
    importObj.status.expectState = UBSE_MEM_IMPORT_DESTROYED;
    importObj.returnReq.requestId = importItem.requestId;
    importObj.returnReq.requestNodeId = requestNode;
    return importObj;
}
} // namespace

TEST_F(TestUbseMemControllerCommonHelper, DispatchGlobalClosCallback_IgnoresIntermediateDestroyingState)
{
    using Store = UbseGlobalLedgerSummaryStore;
    auto check = [](const char* tag, auto dispatch) {
        SCOPED_TRACE(tag);
        CallFlags flags;
        EXPECT_EQ(UBSE_OK, dispatch(flags));
        EXPECT_FALSE(flags.destroy);
        EXPECT_FALSE(flags.success);
        EXPECT_FALSE(flags.failure);
    };
    auto importObj =
        MakeDestroyedImportObj(SeedFdImportDestroying("clos-destroying-import", 701), UBSE_MEM_IMPORT_DESTROYING);
    check("import", [&](CallFlags& f) {
        return GlobalMasterDispatchCallback<UbseMemFdBorrowImportObj, &Store::GetFdImportItem>(
            importObj, Flag(f.destroy), Flag(f.success), Flag(f.failure));
    });
    UbseGlobalLedgerSummaryItem exportItem{};
    exportItem.name = "clos-destroying-export";
    exportItem.importNodeId = "import-node";
    exportItem.requestId = 702;
    exportItem.state = UBSE_MEM_EXPORT_DESTROYING;
    Store::GetInstance().PutNodeFdExportItem("export-node", exportItem);
    UbseMemFdBorrowExportObj exportObj{};
    exportObj.req.name = exportItem.name;
    exportObj.req.importNodeId = exportItem.importNodeId;
    exportObj.req.requestId = exportItem.requestId;
    exportObj.status.state = UBSE_MEM_EXPORT_DESTROYING;
    exportObj.status.expectState = UBSE_MEM_EXPORT_DESTROYED;
    check("export", [&](CallFlags& f) {
        return GlobalMasterDispatchCallback<UbseMemFdBorrowExportObj, &Store::GetFdExportItem>(
            exportObj, Flag(f.destroy), Flag(f.success), Flag(f.failure));
    });
}

TEST_F(TestUbseMemControllerCommonHelper, HandleClosImportDestroyed_SingleImportSendFailureEmitsAdvice)
{
    using Store = UbseGlobalLedgerSummaryStore;
    auto& store = Store::GetInstance();
    store.Clear();
    gCapturedClosReturnAdvice = {};
    gClosReturnAdviceCalls = 0;

    auto item = SeedFdImportDestroying("clos-single-import-advice", 703);
    auto importObj = MakeDestroyedImportObj(item, UBSE_MEM_IMPORT_DESTROYED, "req-node");

    MOCKER_CPP(&mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<UbseMemFdBorrowImportObj>)
        .expects(once())
        .will(returnValue(UBSE_OK));
    MOCKER(&BuildOperationRespWhenSuccess).expects(once()).will(returnValue(UBSE_ERROR));
    MOCKER(&BorrowFailedAdvice).expects(once()).will(invoke(CaptureClosReturnAdvice));

    bool forwardCalled = false;
    auto forwardExport = [&](const UbseMemFdBorrowImportObj&, const std::string&, const std::string&,
                             UbseMemOperationResp&) -> uint32_t {
        forwardCalled = true;
        return UBSE_OK;
    };
    EXPECT_EQ(UBSE_ERROR, (GlobalMasterHandleImportDestroyed<&Store::GetFdExportItem, &Store::RemoveNodeFdImportItem>(
                              importObj, "import-node", "export-node", MemType::FD, MemOperationType::FD_RETURN, "fd",
                              GlobalMasterUpdateSummary<&Store::UpdateNodeFdImportItem>, forwardExport)));
    EXPECT_FALSE(forwardCalled);
    EXPECT_EQ(1U, gClosReturnAdviceCalls);
    EXPECT_EQ(MemFault::RETURN_MASTER_TO_REQ_SEND_FAILED, gCapturedClosReturnAdvice.faultCode);
    EXPECT_EQ(importObj.req.name, gCapturedClosReturnAdvice.name);
    EXPECT_EQ(MemType::FD, gCapturedClosReturnAdvice.borrowType);
    EXPECT_EQ("export-node", gCapturedClosReturnAdvice.exportNode);
    EXPECT_EQ("import-node", gCapturedClosReturnAdvice.importNode);
    EXPECT_EQ("req-node", gCapturedClosReturnAdvice.requestNode);

    UbseGlobalLedgerSummaryItem out{};
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetFdImportItem(importObj.req.name, "import-node", out));
    store.Clear();
}

TEST_F(TestUbseMemControllerCommonHelper, HandleClosImportDestroyed_EmptyRequestNodeIdSuppressesResponses)
{
    using Store = UbseGlobalLedgerSummaryStore;
    auto& store = Store::GetInstance();
    store.Clear();

    auto forwardExport = [](const UbseMemFdBorrowImportObj&, const std::string&, const std::string&,
                            UbseMemOperationResp&) -> uint32_t {
        return UBSE_OK;
    };

    // 1. Unimport failure with empty returnReq.requestNodeId restores summary state and skips
    // BuildOperationRespWhenFail.
    {
        auto item = SeedFdImportDestroying("clos-empty-req-node-fail", 704);
        auto importObj = MakeDestroyedImportObj(item, UBSE_MEM_IMPORT_SUCCESS);

        MOCKER(&BuildOperationRespWhenFail).expects(never());
        MOCKER(&BuildOperationRespWhenSuccess).expects(never());

        EXPECT_EQ(UBSE_OK, (GlobalMasterHandleImportDestroyed<&Store::GetFdExportItem, &Store::RemoveNodeFdImportItem>(
                               importObj, "import-node", "export-node", MemType::FD, MemOperationType::FD_RETURN, "fd",
                               GlobalMasterUpdateSummary<&Store::UpdateNodeFdImportItem>, forwardExport)));
        UbseGlobalLedgerSummaryItem out{};
        ASSERT_EQ(UBSE_OK, store.GetFdImportItem(importObj.req.name, "import-node", out));
        EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, out.state);
    }

    // 2. Single-import destroy success with empty returnReq.requestNodeId removes summary and skips
    // BuildOperationRespWhenSuccess.
    {
        GlobalMockObject::verify();
        store.Clear();
        auto item = SeedFdImportDestroying("clos-empty-req-node-ok", 705);
        auto importObj = MakeDestroyedImportObj(item, UBSE_MEM_IMPORT_DESTROYED);

        MOCKER_CPP(&mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<UbseMemFdBorrowImportObj>)
            .expects(once())
            .will(returnValue(UBSE_OK));
        MOCKER(&BuildOperationRespWhenFail).expects(never());
        MOCKER(&BuildOperationRespWhenSuccess).expects(never());

        EXPECT_EQ(UBSE_OK, (GlobalMasterHandleImportDestroyed<&Store::GetFdExportItem, &Store::RemoveNodeFdImportItem>(
                               importObj, "import-node", "export-node", MemType::FD, MemOperationType::FD_RETURN, "fd",
                               GlobalMasterUpdateSummary<&Store::UpdateNodeFdImportItem>, forwardExport)));
        UbseGlobalLedgerSummaryItem out{};
        EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetFdImportItem(importObj.req.name, "import-node", out));
    }
    store.Clear();
}

namespace {
using Trace = std::vector<std::string>;
using DestroyEvents = std::vector<LocalMasterExportDestroyEvent>;

struct LocalReturnRecorder {
    Trace calls;
    uint32_t err = UBSE_OK;
    UbseMemState state = UBSE_MEM_STATE_INIT;
    std::string node;
    DestroyEvents events;

    auto Fixed(const char* tag, uint32_t ret)
    {
        return [this, tag, ret] {
            calls.emplace_back(tag);
            return ret;
        };
    }
    auto Update()
    {
        return [this](auto&, UbseMemState s) {
            calls.emplace_back("update");
            state = s;
        };
    }
    auto OnNode(const char* tag, uint32_t ret)
    {
        return [this, tag, ret](const std::string& n) {
            calls.emplace_back(tag);
            node = n;
            return ret;
        };
    }
    template <bool WaitForLedger>
    uint32_t Load(const UbseMemReturnReq& req, UbseMemBorrowStatus& status, UbseMemFdBorrowImportObj& importObj,
                  UbseMemFdBorrowExportObj& exportObj, uint32_t waitRet = UBSE_OK)
    {
        return LocalMasterLoadReturnObjects<WaitForLedger>(
            req, status, importObj, exportObj,
            [this, waitRet](uint32_t e) {
                calls.emplace_back("wait");
                err = e;
                return waitRet;
            },
            Fixed("missing", UBSE_ERR_NOT_EXIST),
            [this](uint32_t e) {
                calls.emplace_back("conflict");
                err = e;
                return e;
            });
    }
    template <ExportInfoCheck Check, bool PersistDestroying, class ExportObj>
    uint32_t Start(const UbseMemReturnReq& req, ExportObj& exportObj, uint32_t sendRet = UBSE_OK,
                   uint32_t destroyedRet = UBSE_OK, uint32_t failRet = UBSE_ERROR)
    {
        return LocalMasterStartSingleExportReturn<Check, PersistDestroying>(
            req, exportObj, Update(),
            [this, sendRet](const std::string& n, const auto&) {
                calls.emplace_back("send");
                node = n;
                return sendRet;
            },
            Fixed("destroyed", destroyedRet), OnNode("failure", failRet), Fixed("missing", UBSE_ERR_INTERNAL));
    }
    uint32_t Complete(UbseMemFdBorrowExportObj& obj, const std::string& exportNodeId, UbseMemOperationResp& resp,
                      uint32_t failure = UBSE_ERROR, uint32_t success = UBSE_OK)
    {
        return LocalMasterCompleteExportDestroy(
            obj, exportNodeId, resp, Update(), [this](const auto&) { calls.emplace_back("erase"); },
            [this](LocalMasterExportDestroyEvent e) { events.push_back(e); },
            [this, failure, success](LocalMasterExportDestroyEvent e, const std::string& n) -> uint32_t {
                const bool failed = e == LocalMasterExportDestroyEvent::FAILED;
                calls.emplace_back(failed ? "failure" : "success");
                node = n;
                return failed ? failure : success;
            });
    }
};

UbseMemFdBorrowExportObj MakeLocalExport(const std::string& name, UbseMemState state, const std::string& reqNodeId,
                                         uint64_t returnReqId)
{
    UbseMemFdBorrowExportObj obj{};
    obj.req.name = name;
    obj.req.importNodeId = "import-node";
    obj.status.state = state;
    obj.returnReq.requestNodeId = reqNodeId;
    obj.returnReq.requestId = returnReqId;
    return obj;
}

void SeedLocalPair(const UbseMemReturnReq& req, UbseMemState importState, UbseMemState exportState,
                   uint64_t importReqId = 0, uint64_t exportReqId = 0)
{
    auto& ledger = debt::UbseMemDebtLedger::GetInstance();
    ledger.ClearAllNodeMaps();
    UbseMemFdBorrowImportObj imp{};
    imp.req.name = req.name;
    imp.req.importNodeId = req.importNodeId;
    imp.req.requestId = importReqId;
    imp.status.state = importState;
    ledger.GetDebtMap<UbseMemFdBorrowImportObj>().PutResource(req.importNodeId, req.name, imp);
    UbseMemFdBorrowExportObj exp{};
    exp.req.name = req.name;
    exp.req.importNodeId = req.importNodeId;
    exp.req.requestId = exportReqId;
    exp.status.state = exportState;
    ledger.GetDebtMap<UbseMemFdBorrowExportObj>().PutResource("export-node",
                                                              GenerateExportObjKey(req.name, req.importNodeId), exp);
}
} // namespace

TEST_F(TestUbseMemControllerCommonHelper, LoadLocalReturnObjects_WaitMissingConflictAndLoaded)
{
    UbseMemReturnReq req{};
    req.name = "local-return-load";
    req.importNodeId = "import-node";
    UbseMemBorrowStatus status{};
    UbseMemFdBorrowImportObj imp{};
    UbseMemFdBorrowExportObj exp{};
    LocalReturnRecorder rec;

    MOCKER(WaitInitLedgerSuccess).expects(once()).will(returnValue(UBSE_ERR_NODE_NOT_EXIST));
    EXPECT_EQ(UBSE_ERR_NODE_NOT_EXIST, rec.Load<true>(req, status, imp, exp, UBSE_ERR_NODE_NOT_EXIST));
    EXPECT_EQ(UBSE_ERR_NODE_NOT_EXIST, rec.err);
    EXPECT_EQ(Trace{"wait"}, rec.calls);
    GlobalMockObject::verify();

    rec = {};
    MOCKER(WaitInitLedgerSuccess).expects(never());
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, rec.Load<false>(req, status, imp, exp));
    EXPECT_EQ(Trace{"missing"}, rec.calls);
    GlobalMockObject::verify();

    struct ConflictRow {
        UbseMemState impState;
        UbseMemState expState;
        uint32_t expectedErr;
    };
    const ConflictRow conflicts[] = {
        {UBSE_MEM_IMPORT_RUNNING, UBSE_MEM_EXPORT_SUCCESS, UBSE_ERR_CREATING},
        {UBSE_MEM_IMPORT_DESTROYING, UBSE_MEM_EXPORT_SUCCESS, UBSE_ERR_DELETING},
        {UBSE_MEM_IMPORT_SUCCESS, UBSE_MEM_EXPORT_RUNNING, UBSE_ERR_CREATING},
        {UBSE_MEM_IMPORT_SUCCESS, UBSE_MEM_EXPORT_DESTROYING, UBSE_ERR_DELETING},
    };
    for (const auto& row : conflicts) {
        SCOPED_TRACE(testing::Message() << row.impState << ", " << row.expState);
        SeedLocalPair(req, row.impState, row.expState);
        rec = {};
        EXPECT_EQ(row.expectedErr, rec.Load<false>(req, status, imp, exp));
        EXPECT_EQ(row.expectedErr, rec.err);
        EXPECT_EQ(Trace{"conflict"}, rec.calls);
    }

    SeedLocalPair(req, UBSE_MEM_IMPORT_SUCCESS, UBSE_MEM_EXPORT_SUCCESS, 11U, 22U);
    status = {};
    imp = {};
    exp = {};
    rec = {};
    MOCKER(WaitInitLedgerSuccess).expects(once()).will(returnValue(UBSE_OK));
    EXPECT_EQ(UBSE_OK, rec.Load<true>(req, status, imp, exp));
    EXPECT_EQ(Trace{}, rec.calls);
    EXPECT_TRUE(status.hasImport);
    EXPECT_TRUE(status.hasExport);
    EXPECT_EQ(11U, imp.req.requestId);
    EXPECT_EQ(22U, exp.req.requestId);
    GlobalMockObject::verify();

    // Single-sided export loads exportObj and resets importObj to default.
    debt::UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemFdBorrowImportObj>().RemoveResource(req.importNodeId,
                                                                                                 req.name);
    imp.req.requestId = 99U;
    status = {};
    exp = {};
    rec = {};
    EXPECT_EQ(UBSE_OK, rec.Load<false>(req, status, imp, exp));
    EXPECT_EQ(Trace{}, rec.calls);
    EXPECT_FALSE(status.hasImport);
    EXPECT_TRUE(status.hasExport);
    EXPECT_EQ(0U, imp.req.requestId);
    EXPECT_EQ(22U, exp.req.requestId);
}

TEST_F(TestUbseMemControllerCommonHelper, StartLocalSingleExportReturn_DestroyedMissingInfoAndSendPaths)
{
    UbseMemReturnReq req{};
    req.name = "local-single-export";
    req.requestId = 777U;
    LocalReturnRecorder rec;

    // 1. Already DESTROYED triggers onDestroyed without mutating exportObj.
    UbseMemFdBorrowExportObj destroyedObj{};
    destroyedObj.req.requestId = 100U;
    destroyedObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
    EXPECT_EQ(UBSE_ERR_NOT_EXIST,
              (rec.Start<ExportInfoCheck::BEFORE_STATE, true>(req, destroyedObj, UBSE_OK, UBSE_ERR_NOT_EXIST)));
    EXPECT_EQ((Trace{"destroyed"}), rec.calls);
    EXPECT_EQ(100U, destroyedObj.req.requestId);

    // 2. BEFORE_STATE rejects empty exportNumaInfos before mutating exportObj.
    UbseMemFdBorrowExportObj beforeObj{};
    beforeObj.req.requestId = 101U;
    beforeObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    beforeObj.status.expectState = UBSE_MEM_EXPORT_SUCCESS;
    beforeObj.isDestroyedReportReceived = true;
    rec = {};
    EXPECT_EQ(UBSE_ERR_INTERNAL, (rec.Start<ExportInfoCheck::BEFORE_STATE, true>(req, beforeObj)));
    EXPECT_EQ((Trace{"missing"}), rec.calls);
    EXPECT_EQ(101U, beforeObj.req.requestId);
    EXPECT_EQ(UBSE_MEM_EXPORT_SUCCESS, beforeObj.status.state);
    EXPECT_EQ(UBSE_MEM_EXPORT_SUCCESS, beforeObj.status.expectState);
    EXPECT_TRUE(beforeObj.isDestroyedReportReceived);

    // 3. AFTER_STATE updates destroy fields before rejecting empty exportNumaInfos.
    UbseMemNumaBorrowExportObj afterObj{};
    afterObj.req.requestId = 102U;
    afterObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    afterObj.isDestroyedReportReceived = true;
    rec = {};
    EXPECT_EQ(UBSE_ERR_INTERNAL, (rec.Start<ExportInfoCheck::AFTER_STATE, true>(req, afterObj)));
    EXPECT_EQ((Trace{"missing"}), rec.calls);
    EXPECT_EQ(req.requestId, afterObj.req.requestId);
    EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, afterObj.status.state);
    EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYED, afterObj.status.expectState);
    EXPECT_FALSE(afterObj.isDestroyedReportReceived);

    // 4. PersistDestroying=true calls updateExport before sendExport on success.
    UbseMemAddrBorrowExportObj addrObj{};
    addrObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    addrObj.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "export-node"});
    rec = {};
    EXPECT_EQ(UBSE_OK, (rec.Start<ExportInfoCheck::BEFORE_STATE, true>(req, addrObj)));
    EXPECT_EQ((Trace{"update", "send"}), rec.calls);
    EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, rec.state);
    EXPECT_EQ("export-node", rec.node);

    // 5. PersistDestroying=false skips updateExport and routes send failure to onSendFailure.
    UbseMemFdBorrowExportObj failObj{};
    failObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    failObj.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "export-node-2"});
    rec = {};
    EXPECT_EQ(UBSE_ERR_COM_FAILED, (rec.Start<ExportInfoCheck::BEFORE_STATE, false>(req, failObj, UBSE_ERROR, UBSE_OK,
                                                                                    UBSE_ERR_COM_FAILED)));
    EXPECT_EQ((Trace{"send", "failure"}), rec.calls);
    EXPECT_EQ("export-node-2", rec.node);
}

TEST_F(TestUbseMemControllerCommonHelper, CompleteLocalExportDestroy_DuplicateFailureAndSuccessPaths)
{
    using ExportObj = UbseMemFdBorrowExportObj;
    auto& exportMap = debt::UbseMemDebtLedger::GetInstance().GetDebtMap<ExportObj>();
    const std::string exportNodeId = "export-node";
    auto seed = [&](const ExportObj& obj) {
        exportMap.PutResource(exportNodeId, GenerateExportObjKey(obj.req.name, obj.req.importNodeId), obj);
    };
    UbseMemOperationResp resp{};
    LocalReturnRecorder rec;

    // 1. Already-reported ledger object triggers DUPLICATE and no side effects.
    auto dupObj = MakeLocalExport("dup-destroy", UBSE_MEM_EXPORT_DESTROYED, "req-node", 501U);
    dupObj.isDestroyedReportReceived = true;
    seed(dupObj);
    MOCKER_CPP(&mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<ExportObj>).expects(never());
    EXPECT_EQ(UBSE_OK, rec.Complete(dupObj, exportNodeId, resp));
    EXPECT_EQ((DestroyEvents{LocalMasterExportDestroyEvent::DUPLICATE}), rec.events);
    EXPECT_EQ((Trace{}), rec.calls);
    GlobalMockObject::verify();

    // 2. First failure report restores SUCCESS, notifies onFailure, and marks reported so repeat hits DUPLICATE.
    auto failObj = MakeLocalExport("fail-destroy", UBSE_MEM_EXPORT_SUCCESS, "req-node", 502U);
    seed(failObj);
    MOCKER_CPP(&mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<ExportObj>).expects(never());
    rec = {};
    resp = {};
    EXPECT_EQ(UBSE_ERR_INTERNAL, rec.Complete(failObj, exportNodeId, resp, UBSE_ERR_INTERNAL));
    EXPECT_TRUE(failObj.isDestroyedReportReceived);
    EXPECT_EQ("req-node", resp.requestNodeId);
    EXPECT_EQ(502U, resp.requestId);
    EXPECT_EQ((DestroyEvents{LocalMasterExportDestroyEvent::FAILED}), rec.events);
    EXPECT_EQ(UBSE_MEM_EXPORT_SUCCESS, rec.state);
    EXPECT_EQ((Trace{"update", "failure"}), rec.calls);
    EXPECT_EQ("req-node", rec.node);
    rec = {};
    EXPECT_EQ(UBSE_OK, rec.Complete(failObj, exportNodeId, resp));
    EXPECT_EQ((DestroyEvents{LocalMasterExportDestroyEvent::DUPLICATE}), rec.events);
    EXPECT_EQ((Trace{}), rec.calls);
    GlobalMockObject::verify();

    // 3. Failure report with empty requestNodeId skips onFailure and returns UBSE_OK.
    auto failNoReq = MakeLocalExport("fail-destroy-no-req", UBSE_MEM_EXPORT_SUCCESS, "", 503U);
    rec = {};
    resp = {};
    EXPECT_EQ(UBSE_OK, rec.Complete(failNoReq, exportNodeId, resp));
    EXPECT_EQ(UBSE_MEM_EXPORT_SUCCESS, rec.state);
    EXPECT_EQ((Trace{"update"}), rec.calls);

    // 4. Success report erases export, notifies scheduler, and invokes onSuccess when requestNodeId is non-empty.
    auto okObj = MakeLocalExport("ok-destroy", UBSE_MEM_EXPORT_DESTROYED, "req-node-ok", 504U);
    MOCKER_CPP(&mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<ExportObj>)
        .expects(once())
        .will(returnValue(UBSE_OK));
    rec = {};
    resp = {};
    EXPECT_EQ(UBSE_OK, rec.Complete(okObj, exportNodeId, resp));
    EXPECT_EQ((DestroyEvents{LocalMasterExportDestroyEvent::SUCCEEDED}), rec.events);
    EXPECT_EQ((Trace{"erase", "success"}), rec.calls);
    EXPECT_EQ("req-node-ok", resp.requestNodeId);
    EXPECT_EQ(504U, resp.requestId);
    EXPECT_EQ("req-node-ok", rec.node);
    GlobalMockObject::verify();

    // 5. Success report with empty requestNodeId still erases and notifies scheduler, but skips onSuccess.
    auto okNoReq = MakeLocalExport("ok-destroy-no-req", UBSE_MEM_EXPORT_DESTROYED, "", 505U);
    MOCKER_CPP(&mem::scheduler::SchedulerImpl::MemoryObjChangeHandler<ExportObj>)
        .expects(once())
        .will(returnValue(UBSE_OK));
    rec = {};
    resp = {};
    EXPECT_EQ(UBSE_OK, rec.Complete(okNoReq, exportNodeId, resp, UBSE_ERROR, UBSE_ERROR));
    EXPECT_EQ((Trace{"erase"}), rec.calls);
    GlobalMockObject::verify();
}
} // namespace ubse::mem_controller::ut
