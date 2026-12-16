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

#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

#include "ubse_election.h"
#include "ubse_mem_account.h"
#include "ubse_mem_advice.h"
#include "ubse_mem_controller_api.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_debt_ledger.h"
#include "ubse_mem_scheduler_impl.h"
#include "ubse_smbios.h"
#include "traits/ubse_obj_traits.hpp"
#include "ubse_mem_controller_common_api.hpp"

namespace ubse::mem_controller::ut {
using namespace adapter_plugins::mmi;
using namespace mem::controller;
using namespace mem::controller::debt;
using mem::scheduler::SchedulerImpl;

template <class Import>
class TestLocalBorrowExportCallback : public testing::Test {
protected:
    using Export = std::conditional_t<std::is_same_v<Import, UbseMemFdBorrowImportObj>, UbseMemFdBorrowExportObj,
                                      std::conditional_t<std::is_same_v<Import, UbseMemNumaBorrowImportObj>,
                                                         UbseMemNumaBorrowExportObj, UbseMemAddrBorrowExportObj>>;
    using Traits = mem::traits::ObjTraits<Export>;
    static constexpr bool IS_FD = std::is_same_v<Import, UbseMemFdBorrowImportObj>;
    static constexpr bool IS_NUMA = std::is_same_v<Import, UbseMemNumaBorrowImportObj>;
    static constexpr bool IS_ADDR = std::is_same_v<Import, UbseMemAddrBorrowImportObj>;

    static void StubCallbacks()
    {
        election::UbseRoleInfo current{};
        current.nodeId = "master";
        MOCKER(election::UbseGetCurrentNodeInfo).stubs().with(outBound(current)).will(returnValue(UBSE_OK));
        MOCKER(BorrowFailedAdvice).stubs().will(invoke(Advice));
        MOCKER(mem::account::UbseAllNumaInfo).stubs().will(returnValue(UBSE_OK));
        MOCKER(SendObj<Import>).stubs().will(invoke(SendImport));
        MOCKER(SendObj<Export>).stubs().will(invoke(SendRollback));
        MOCKER(BuildOperationRespWhenFail).stubs().will(invoke(Respond));
        MOCKER(&SchedulerImpl::MemoryObjChangeHandler<Export>).stubs().will(invoke(NotifyExport));
        MOCKER(&SchedulerImpl::MemoryObjChangeHandler<Import>).stubs().will(invoke(NotifyImport));
    }

    void SetUp() override
    {
        ImportMap().ClearAllNodeMaps();
        ExportMap().ClearAllNodeMaps();
        active = this;
        StubCallbacks();
        MOCKER(&adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(false));
        MOCKER(GetCnaInfoWhenImportClos).expects(never());
        if constexpr (IS_NUMA) {
            MOCKER(GetCnaInfoForNumaBorrow).stubs().will(invoke(PrepareNuma));
        } else {
            MOCKER(GetCnaInfoWhenImport).stubs().will(invoke(Prepare));
        }
        exportObj.req.name = "local_export_callback";
        exportObj.req.importNodeId = "import";
        exportObj.req.requestNodeId = "request";
        exportObj.req.requestId = 42;
        if constexpr (IS_ADDR) {
            exportObj.req.exportNodeId = "export";
        }
        exportObj.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = "export"});
        exportObj.status.state = UBSE_MEM_EXPORT_RUNNING;
        exportObj.status.expectState = UBSE_MEM_EXPORT_SUCCESS;
        Import importObj{};
        importObj.req = exportObj.req;
        importObj.algoResult = exportObj.algoResult;
        importObj.status.state = UBSE_MEM_EXPORT_RUNNING;
        importObj.status.expectState = UBSE_MEM_EXPORT_SUCCESS;
        ImportMap().PutResource("import", exportObj.req.name, importObj);
        ExportMap().PutResource("export", Traits::GetKey(exportObj), exportObj);
        exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
        UbseMemObmmInfo obmmInfo{};
        obmmInfo.memId = 17;
        exportObj.status.exportObmmInfo.push_back(obmmInfo);
    }

    void ExpectClosPrepare()
    {
        GlobalMockObject::verify();
        StubCallbacks();
        MOCKER(&adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(true));
        MOCKER(GetCnaInfoWhenImportClos).expects(once()).will(invoke(PrepareClos));
        if constexpr (IS_NUMA) {
            MOCKER(GetCnaInfoForNumaBorrow).expects(never());
        } else {
            MOCKER(GetCnaInfoWhenImport).expects(never());
        }
    }

    void TearDown() override
    {
        ImportMap().ClearAllNodeMaps();
        ExportMap().ClearAllNodeMaps();
        GlobalMockObject::verify();
        active = nullptr;
    }

    static auto& ImportMap()
    {
        return UbseMemDebtLedger::GetInstance().GetDebtMap<Import>();
    }
    static auto& ExportMap()
    {
        return UbseMemDebtLedger::GetInstance().GetDebtMap<Export>();
    }

    static uint32_t CheckPreparation()
    {
        active->events.push_back("prepare");
        auto stored = ExportMap().GetResource("export", Traits::GetKey(active->exportObj));
        EXPECT_NE(stored, nullptr);
        if (stored) {
            EXPECT_EQ(stored->status.state, IS_ADDR ? UBSE_MEM_EXPORT_SUCCESS : UBSE_MEM_EXPORT_RUNNING);
        }
        return active->prepareResult;
    }

    static uint32_t Prepare(const std::string&, const std::string&, UbseMemBorrowImportBaseObj&, const bool, uint32_t)
    {
        return CheckPreparation();
    }

    static uint32_t PrepareNuma(const std::string&, const std::string&, UbseMemNumaBorrowImportObj&)
    {
        return CheckPreparation();
    }

    static uint32_t PrepareClos(const std::string& exportNodeId, const std::string& importNodeId,
                                UbseMemBorrowImportBaseObj&, uint32_t specifiedPortId)
    {
        ++active->closPrepareCalls;
        active->capturedExportNodeId = exportNodeId;
        active->capturedImportNodeId = importNodeId;
        active->capturedSpecifiedPortId = specifiedPortId;
        return CheckPreparation();
    }

    static uint32_t NotifyExport(SchedulerImpl*, Export& obj)
    {
        if (obj.status.state == UBSE_MEM_STATE_FAILED) {
            active->events.push_back("export-failed");
        } else {
            active->events.push_back("export-ready");
            auto stored = ImportMap().GetResource("import", obj.req.name);
            EXPECT_NE(stored, nullptr);
            if (stored) {
                EXPECT_EQ(stored->status.state, IS_ADDR ? UBSE_MEM_IMPORT_RUNNING : UBSE_MEM_EXPORT_RUNNING);
            }
        }
        return UBSE_OK;
    }

    static uint32_t NotifyImport(SchedulerImpl*, Import& obj)
    {
        active->events.push_back("import-failed");
        EXPECT_EQ(ImportMap().GetResource("import", obj.req.name), nullptr);
        EXPECT_EQ(obj.status.state, active->exportObj.status.state == UBSE_MEM_EXPORT_DESTROYED && IS_ADDR ?
                                        UBSE_MEM_EXPORT_DESTROYED :
                                        UBSE_MEM_STATE_FAILED);
        return UBSE_OK;
    }

    static uint32_t SendImport(const std::string& nodeId, const Import& obj, const bool isMaster)
    {
        active->events.push_back("send-import");
        EXPECT_EQ(nodeId, "import");
        EXPECT_TRUE(isMaster);
        EXPECT_EQ(obj.status.state, UBSE_MEM_IMPORT_RUNNING);
        EXPECT_EQ(obj.status.expectState, UBSE_MEM_IMPORT_SUCCESS);
        EXPECT_FALSE(obj.isCreateReportReceived);
        EXPECT_EQ(obj.exportObmmInfo.size(), 1U);
        return active->sendResult;
    }

    static uint32_t Respond(UbseMemOperationResp&, const std::string& name, const std::string& nodeId, std::string,
                            uint32_t errorCode, MemOperationType operation)
    {
        active->events.push_back("respond");
        EXPECT_EQ(name, active->exportObj.req.name);
        EXPECT_EQ(nodeId, "request");
        const auto expectedOperation = IS_ADDR ? MemOperationType::ADDR_BORROW :
                                       IS_FD   ? MemOperationType::FD_BORROW :
                                                 MemOperationType::NUMA_BORROW;
        EXPECT_EQ(operation, expectedOperation);
        EXPECT_EQ(errorCode, active->exportObj.status.state == UBSE_MEM_EXPORT_DESTROYED ? active->exportObj.errorCode :
                                                                                           UBSE_ERR_INTERNAL);
        return UBSE_ERROR;
    }

    static void Advice(const BorrowFailedAdviceCtx& ctx)
    {
        EXPECT_EQ(ctx.requestNode, IS_FD ? "request" : "import");
        EXPECT_EQ(ctx.faultCode, active->prepareResult == UBSE_OK ? MemFault::BORROW_MASTER_TO_IM_SEND_FAILED :
                                 IS_ADDR                          ? MemFault::BORROW_FAULT_INTERNAL :
                                                                    MemFault::BORROW_FAULT_IMPORT_INTERNAL);
    }

    static uint32_t SendRollback(const std::string& nodeId, const Export& obj, const bool isMaster)
    {
        active->events.push_back("rollback");
        EXPECT_EQ(nodeId, "export");
        EXPECT_TRUE(isMaster);
        EXPECT_EQ(obj.status.state, UBSE_MEM_EXPORT_DESTROYING);
        EXPECT_EQ(obj.status.expectState, UBSE_MEM_EXPORT_DESTROYED);
        auto stored = ExportMap().GetResource(nodeId, Traits::GetKey(obj));
        EXPECT_NE(stored, nullptr);
        if (stored) {
            EXPECT_EQ(stored->status.state, UBSE_MEM_EXPORT_DESTROYING);
            EXPECT_EQ(stored->status.expectState, UBSE_MEM_EXPORT_DESTROYED);
        }
        return active->rollbackSendResult;
    }

    uint32_t Run()
    {
        return Traits::LOCAL_CALLBACK(exportObj);
    }

    static inline TestLocalBorrowExportCallback* active{};
    Export exportObj{};
    uint32_t prepareResult{UBSE_OK};
    uint32_t sendResult{UBSE_OK};
    uint32_t rollbackSendResult{UBSE_ERR_COM_FAILED};
    std::vector<std::string> events;
    int closPrepareCalls{0};
    std::string capturedExportNodeId;
    std::string capturedImportNodeId;
    uint32_t capturedSpecifiedPortId{0};
};

using LocalBorrowImportObjects =
    testing::Types<UbseMemFdBorrowImportObj, UbseMemNumaBorrowImportObj, UbseMemAddrBorrowImportObj>;
TYPED_TEST_SUITE(TestLocalBorrowExportCallback, LocalBorrowImportObjects);

TYPED_TEST(TestLocalBorrowExportCallback, SuccessPreservesLedgerAndSchedulerOrder)
{
    EXPECT_EQ(this->Run(), UBSE_OK);
    EXPECT_EQ(this->events, (std::vector<std::string>{"prepare", "export-ready", "send-import"}));
    EXPECT_EQ(this->closPrepareCalls, 0);
    auto stored = this->ImportMap().GetResource("import", this->exportObj.req.name);
    ASSERT_NE(stored, nullptr);
    EXPECT_EQ(stored->status.state, UBSE_MEM_IMPORT_RUNNING);
    EXPECT_EQ(stored->status.expectState, UBSE_MEM_IMPORT_SUCCESS);
    EXPECT_EQ(this->Run(), UBSE_OK);
    EXPECT_EQ(this->events.size(), 3U);
}

TYPED_TEST(TestLocalBorrowExportCallback, PreparationFailureRespondsBeforeRollback)
{
    this->prepareResult = UBSE_ERROR;
    EXPECT_EQ(this->Run(), UBSE_ERR_COM_FAILED);
    EXPECT_EQ(this->events, (std::vector<std::string>{"prepare", "import-failed", "respond", "rollback"}));
}

TYPED_TEST(TestLocalBorrowExportCallback, SendFailureRemovesImportAndKeepsExportForReconciliation)
{
    this->sendResult = UBSE_ERROR;
    EXPECT_EQ(this->Run(), UBSE_ERR_COM_FAILED);
    EXPECT_EQ(this->events, (std::vector<std::string>{"prepare", "export-ready", "send-import", "import-failed",
                                                      "respond", "rollback"}));
}

TYPED_TEST(TestLocalBorrowExportCallback, ExportFailureRemovesBothObjects)
{
    this->exportObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
    this->exportObj.errorCode = UBSE_ERR_COM_FAILED;
    EXPECT_EQ(this->Run(), UBSE_ERROR);
    EXPECT_EQ(this->events,
              (std::vector<std::string>{TestFixture::IS_ADDR ? "import-failed" : "export-failed", "respond"}));
    EXPECT_EQ(this->ExportMap().GetResource("export", TestFixture::Traits::GetKey(this->exportObj)), nullptr);
    EXPECT_EQ(this->ImportMap().GetResource("import", this->exportObj.req.name), nullptr);
}

TYPED_TEST(TestLocalBorrowExportCallback, ClosPrepareImportUsesClosCnaAndLedgerPorts)
{
    this->ExpectClosPrepare();
    if constexpr (TestFixture::IS_NUMA) {
        auto storedImport = this->ImportMap().GetResource("import", this->exportObj.req.name);
        ASSERT_NE(storedImport, nullptr);
        auto updatedImport = *storedImport;
        updatedImport.req.linkInfo.lenderPort = 2;
        this->ImportMap().PutResource("import", this->exportObj.req.name, updatedImport);
        this->exportObj.req.linkInfo.lenderPort = 2;
    }

    EXPECT_EQ(this->Run(), UBSE_OK);
    EXPECT_EQ(this->events, (std::vector<std::string>{"prepare", "export-ready", "send-import"}));
    EXPECT_EQ(this->closPrepareCalls, 1);
    EXPECT_EQ(this->capturedExportNodeId, "export");
    EXPECT_EQ(this->capturedImportNodeId, "import");
    if constexpr (TestFixture::IS_NUMA) {
        EXPECT_EQ(this->capturedSpecifiedPortId, 2U);
    } else {
        EXPECT_EQ(this->capturedSpecifiedPortId, UINT32_MAX);
    }
}

TYPED_TEST(TestLocalBorrowExportCallback, ClosPrepareImportFailureTriggersRollback)
{
    this->ExpectClosPrepare();

    this->prepareResult = UBSE_ERROR;
    EXPECT_EQ(this->Run(), UBSE_ERR_COM_FAILED);
    EXPECT_EQ(this->events, (std::vector<std::string>{"prepare", "import-failed", "respond", "rollback"}));
    EXPECT_EQ(this->closPrepareCalls, 1);
    EXPECT_EQ(this->capturedSpecifiedPortId, UINT32_MAX);
    EXPECT_EQ(this->ImportMap().GetResource("import", this->exportObj.req.name), nullptr);
    auto storedExport = this->ExportMap().GetResource("export", TestFixture::Traits::GetKey(this->exportObj));
    ASSERT_NE(storedExport, nullptr);
    EXPECT_EQ(storedExport->status.state, UBSE_MEM_EXPORT_DESTROYING);
    EXPECT_EQ(storedExport->status.expectState, UBSE_MEM_EXPORT_DESTROYED);
}

TYPED_TEST(TestLocalBorrowExportCallback, OrphanExportRollsBackHandlesFailureDuplicateAndMissing)
{
    using Traits = typename TestFixture::Traits;
    const auto exportKey = Traits::GetKey(this->exportObj);
    this->ImportMap().RemoveResource("import", this->exportObj.req.name);

    // 1. SUCCESS_STATE with RUNNING export transitions to DESTROYING and sends rollback.
    this->rollbackSendResult = UBSE_OK;
    EXPECT_EQ(this->Run(), UBSE_OK);
    EXPECT_EQ(this->events, (std::vector<std::string>{"rollback"}));
    auto stored = this->ExportMap().GetResource("export", exportKey);
    ASSERT_NE(stored, nullptr);
    EXPECT_EQ(stored->status.state, Traits::DESTROYING_STATE);
    EXPECT_EQ(stored->status.expectState, Traits::DESTROYED_STATE);
    EXPECT_FALSE(stored->isDestroyedReportReceived);

    // 2. Duplicate callback when existing export is no longer RUNNING returns UBSE_OK without resending.
    EXPECT_EQ(this->Run(), UBSE_OK);
    EXPECT_EQ(this->events.size(), 1U);

    // 3. SendObj failure restores SUCCESS_STATE/SUCCESS_STATE and returns UBSE_ERROR.
    auto runningExport = this->exportObj;
    runningExport.status.state = Traits::RUNNING_STATE;
    runningExport.status.expectState = Traits::SUCCESS_STATE;
    this->ExportMap().PutResource("export", exportKey, runningExport);
    this->events.clear();
    this->rollbackSendResult = UBSE_ERR_COM_FAILED;
    EXPECT_EQ(this->Run(), UBSE_ERROR);
    EXPECT_EQ(this->events, (std::vector<std::string>{"rollback"}));
    stored = this->ExportMap().GetResource("export", exportKey);
    ASSERT_NE(stored, nullptr);
    EXPECT_EQ(stored->status.state, Traits::SUCCESS_STATE);
    EXPECT_EQ(stored->status.expectState, Traits::SUCCESS_STATE);

    // 4. Missing export returns UBSE_ERROR without sending.
    this->ExportMap().RemoveResource("export", exportKey);
    this->events.clear();
    EXPECT_EQ(this->Run(), UBSE_ERROR);
    EXPECT_TRUE(this->events.empty());
}

} // namespace ubse::mem_controller::ut
