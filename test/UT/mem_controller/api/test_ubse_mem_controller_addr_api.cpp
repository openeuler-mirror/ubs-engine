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
#include "test_ubse_mem_controller_addr_api.h"
#include <src/adapter_plugins/mmi/ubse_mmi_module.h>
#include <ubse_com_module.h>
#include <ubse_error.h>
#include "ubse_mem_scheduler_impl.h"

using ubse::mem::scheduler::SchedulerImpl;
#include "ubse_election.h"
#include "ubse_mem_account.h"
#include "ubse_mem_addr_forward.h"
#include "ubse_mem_advice.h"
#include "ubse_mem_controller.h"
#include "ubse_mem_controller_addr_api.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_controller_helper.h"
#include "ubse_mem_controller_msg.h"
#include "ubse_mem_global_ledger_summary_store.h"
#include "ubse_mem_rpc_processor.h"
#include "ubse_mem_sign_verifier.h"
#include "ubse_mem_util.h"
#include "ubse_thread_pool.h"
#include "debt/ubse_mem_debt_ledger.h"
#include "message/ubse_mem_operation_resp_simpo.h"
#include "message/ubse_mem_simpo_types.h"
#include "src/controllers/mem/mem_decoder_utils/ubse_mem_decoder_utils.h"
#include "ubse_mem_clos_cb_handler.hpp"
#include "ubse_mem_controller_common_api.hpp"
#include "ubse_mem_obj_executor.hpp"

namespace ubse::mem::controller {
bool NodeControllerTryReadLock(const UbseMemAddrBorrowReq& req);
void NodeControllerReadUnLock(const UbseMemAddrBorrowReq& req);
} // namespace ubse::mem::controller

namespace ubse::mem_controller::addr::ut {
using namespace ubse::mem::controller;
using namespace ubse::mem::controller::debt;
using namespace ubse::adapter_plugins::mmi;
const std::string NODE_ONE = "1";
const std::string NODE_TWO = "2";

TEST_F(TestUbseMemControllerAddrApi, ExecutorsRejectMissingExportNumaInfo)
{
    UbseMemNumaBorrowImportObj numaImport{};
    numaImport.req.name = "numa_missing_import_numa";
    numaImport.status.state = UBSE_MEM_IMPORT_RUNNING;
    EXPECT_EQ(UBSE_ERR_INTERNAL, ubse::obj::executor::NumaImportExecutor{}.DoExecute(numaImport));

    UbseMemAddrBorrowImportObj addrImport{};
    addrImport.req.name = "addr_missing_import_numa";
    addrImport.status.state = UBSE_MEM_IMPORT_RUNNING;
    EXPECT_EQ(UBSE_ERR_INTERNAL, ubse::obj::executor::AddrImportExecutor{}.DoExecute(addrImport));

    UbseMemNumaBorrowExportObj numaExport{};
    numaExport.req.name = "numa_missing_export_numa";
    numaExport.status.state = UBSE_MEM_EXPORT_RUNNING;
    EXPECT_EQ(UBSE_ERR_INTERNAL, ubse::obj::executor::NumaExportExecutor{}.DoExecute(numaExport));
}

void TestUbseMemControllerAddrApi::SetUp()
{
    Test::SetUp();
}
void TestUbseMemControllerAddrApi::TearDown()
{
    UbseGlobalLedgerSummaryStore::GetInstance().Clear();
    UbseGlobalLedgerSummaryStore::GetInstance().ResetAuthorityPolicyForTest();
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    Test::TearDown();
    GlobalMockObject::verify();
}

void SendAddrExportObjMockSet()
{
    const auto func =
        &com::UbseComModule::RpcSend<mem::controller::message::UbseMemAddrBorrowExportobjSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(func).stubs().will(returnValue(UBSE_OK));
}
void MasterSendAddrExpoprtObjMockSetError()
{
    const auto func =
        &com::UbseComModule::RpcSend<mem::controller::message::UbseMemAddrBorrowExportobjSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(func).stubs().will(returnValue(UBSE_ERROR));
}

void AgentSendAddrExportObjMockSetError()
{
    const auto func =
        &com::UbseComModule::RpcSend<mem::controller::message::UbseMemAddrBorrowExportobjSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(func).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
}

void SendAddrImportObjMockSet()
{
    const auto func =
        &com::UbseComModule::RpcSend<mem::controller::message::UbseMemAddrBorrowImportobjSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(func).stubs().will(returnValue(UBSE_OK));
}
void SendAddrImportObjMockSetError()
{
    const auto func =
        &com::UbseComModule::RpcSend<mem::controller::message::UbseMemAddrBorrowImportobjSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(func).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
}
void BuildOperationMockSet()
{
    const auto func =
        &com::UbseComModule::RpcSend<mem::controller::message::UbseMemOperationRespSimpoPtr, UbseBaseMessagePtr>;
    MOCKER_CPP(func).stubs().will(returnValue(UBSE_OK));
}
// 创建并初始化UbseMemAddrBorrowExportObj对象，并将其添加到addrExportObjMap中
void AddToExportObjMap(const std::string& name, const std::string& nodeId,
                       UbseMemAddrBorrowExportObj& addrBorrowExportObj)
{
    auto exportKey = mem::controller::GenerateExportObjKey(name, nodeId);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().PutResource(nodeId, exportKey,
                                                                                          addrBorrowExportObj);
}
// 创建并初始化UbseMemAddrBorrowImportObj对象，并将其添加到addrImportObjMap中
void AddToImportObjMap(const std::string& name, const std::string& nodeId,
                       UbseMemAddrBorrowImportObj& addrBorrowImportObj)
{
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource(nodeId, name,
                                                                                          addrBorrowImportObj);
}

/*
 * 用例描述
 * CheckAddrResourceState:资源不存在
 * 测试步骤：
 * 1.构造账本数据，name均为addr_test_mem;
 * 2.调用CheckAddrResourceState， 传入不存在得name: addr_test_no_exist
 * 预期结果：
 * 1.函数返回UBS_ERR_NOT_EXIST
 */
TEST_F(TestUbseMemControllerAddrApi, CheckAddrResourceStateNoExist)
{
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    const std::string nodeId = NODE_ONE;
    const std::string name = "addr_test_mem";

    UbseMemAddrBorrowExportObj addrBorrowExportObj{};
    UbseMemAddrBorrowImportObj addrBorrowImportObj{};
    addrBorrowExportObj.req.name = name;
    addrBorrowImportObj.req.name = name;
    addrBorrowImportObj.status.state = UBSE_MEM_IMPORT_DESTROYED;
    addrBorrowExportObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
    AddToExportObjMap(name, nodeId, addrBorrowExportObj);
    AddToImportObjMap(name, nodeId, addrBorrowImportObj);
    EXPECT_EQ(mem::controller::CheckAddrResourceState("addr_test_no_exist", ""), UBSE_ERR_NOT_EXIST);
    EXPECT_EQ(mem::controller::CheckAddrResourceState("addr_test_no_exist", nodeId), UBSE_ERR_NOT_EXIST);
}

/*
 * 用例描述
 * CheckAddrResourceState:资源存在
 * 测试步骤：
 * 1.构造账本数据，name均为addr_test_mem;
 * 2.调用CheckAddrResourceState， 传入name: addr_test_mem
 * 预期结果：
 * 1.函数返回UBS_ERR_NOT_EXIST
 */
TEST_F(TestUbseMemControllerAddrApi, CheckAddrResourceStateExist)
{
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    const std::string nodeId = NODE_ONE;
    const std::string name = "addr_test_mem";

    UbseMemAddrBorrowExportObj addrBorrowExportObj{};
    UbseMemAddrBorrowImportObj addrBorrowImportObj{};
    addrBorrowExportObj.req.name = name;
    addrBorrowImportObj.req.name = name;
    addrBorrowImportObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    addrBorrowExportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    AddToExportObjMap(name, nodeId, addrBorrowExportObj);
    AddToImportObjMap(name, nodeId, addrBorrowImportObj);
    EXPECT_EQ(mem::controller::CheckAddrResourceState(name, ""), UBSE_ERR_NOT_EXIST);
    EXPECT_EQ(mem::controller::CheckAddrResourceState(name, nodeId), UBSE_ERR_EXISTED);
}

TEST_F(TestUbseMemControllerAddrApi, UbseMemAddrBorrowSuccess)
{
    UbseUdsInfo udsInfo{.uid = 0, .gid = 0, .pid = 0};
    UbseMemAddrBorrowReq req{};
    req.name = "addr_test_mem";
    req.requestNodeId = NODE_TWO;
    req.udsInfo = udsInfo;
    req.exportNodeId = NODE_ONE;
    req.importNodeId = NODE_TWO;
    req.trustRingData.trustRingId = "ring-addr";
    req.trustRingData.reqSignedData = "addr-req-signature";
    UbseMemOperationResp resp{};
    MOCKER_CPP(WaitInitLedgerSuccess).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowImportObj>)
        .expects(once())
        .will(invoke(+[](SchedulerImpl*, UbseMemAddrBorrowImportObj& obj) -> uint32_t {
            EXPECT_EQ("addr_test_mem", obj.req.name);
            EXPECT_EQ("ring-addr", obj.req.trustRingData.trustRingId);
            EXPECT_TRUE(obj.req.trustRingData.reqSignedData.empty());
            obj.algoResult.exportNumaInfos.emplace_back(
                UbseMemDebtNumaInfo{.nodeId = NODE_ONE, .socketId = 0, .numaId = 0, .size = 0});
            return UBSE_OK;
        }));
    MOCKER_CPP(&GetNumaInfoFromAgent).stubs().will(returnValue(UBSE_OK));
    MOCKER(SendObj<UbseMemAddrBorrowExportObj>)
        .expects(once())
        .will(
            invoke(+[](const std::string& nodeId, const UbseMemAddrBorrowExportObj& obj, bool isMaster) -> UbseResult {
                EXPECT_EQ(NODE_ONE, nodeId);
                EXPECT_TRUE(isMaster);
                EXPECT_EQ("ring-addr", obj.req.trustRingData.trustRingId);
                EXPECT_EQ("addr-req-signature", obj.req.trustRingData.reqSignedData);
                return UBSE_OK;
            }));
    EXPECT_EQ(mem::controller::UbseMemAddrBorrow(req, resp, NODE_ONE), UBSE_OK);

    auto storedImport =
        UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().GetResource(NODE_TWO, req.name);
    ASSERT_NE(nullptr, storedImport);
    EXPECT_EQ("ring-addr", storedImport->req.trustRingData.trustRingId);
    EXPECT_TRUE(storedImport->req.trustRingData.reqSignedData.empty());

    const auto exportKey = GenerateExportObjKey(req.name, req.importNodeId);
    auto storedExport =
        UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().GetResource(NODE_ONE, exportKey);
    ASSERT_NE(nullptr, storedExport);
    EXPECT_EQ("ring-addr", storedExport->req.trustRingData.trustRingId);
    EXPECT_EQ("addr-req-signature", storedExport->req.trustRingData.reqSignedData);
}

TEST_F(TestUbseMemControllerAddrApi, UbseMemAddrBorrowChangeHandlerFailed)
{
    UbseUdsInfo udsInfo{.uid = 0, .gid = 0, .pid = 0};
    UbseMemAddrBorrowReq req{};
    req.name = "addr_test_mem";
    req.requestNodeId = NODE_TWO;
    req.udsInfo = udsInfo;
    req.exportNodeId = NODE_ONE;
    req.importNodeId = NODE_TWO;
    UbseMemOperationResp resp{};
    MOCKER_CPP(WaitInitLedgerSuccess).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&GetNumaInfoFromAgent).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowImportObj>)
        .stubs()
        .will(returnValue(UBSE_ERROR));
    EXPECT_EQ(mem::controller::UbseMemAddrBorrow(req, resp, NODE_ONE), UBSE_OK);
}

TEST_F(TestUbseMemControllerAddrApi, UbseMemAddrBorrowSendFailed)
{
    UbseUdsInfo udsInfo{.uid = 0, .gid = 0, .pid = 0};
    UbseMemAddrBorrowReq req{};
    req.name = "addr_test_mem";
    req.requestNodeId = NODE_TWO;
    req.udsInfo = udsInfo;
    req.exportNodeId = NODE_ONE;
    req.importNodeId = NODE_TWO;
    UbseMemOperationResp resp{};
    MOCKER_CPP(WaitInitLedgerSuccess).stubs().will(returnValue(UBSE_OK));
    UbseMemAddrBorrowImportObj importObj{.req = req};
    std::vector<UbseMemDebtNumaInfo> AddrInfos;
    UbseMemDebtNumaInfo AddrInfo{.nodeId = NODE_ONE, .socketId = 0, .numaId = 0, .size = 0};
    importObj.algoResult.exportNumaInfos.emplace_back(AddrInfo);
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowImportObj>)
        .stubs()
        .with(outBound(importObj))
        .will(returnValue(UBSE_OK));
    std::shared_ptr<com::UbseComModule> module = std::make_shared<com::UbseComModule>();
    MOCKER_CPP(&context::UbseContext::GetModule<com::UbseComModule>).stubs().will(returnValue(module));
    MOCKER_CPP(&GetNumaInfoFromAgent).stubs().will(returnValue(UBSE_OK));
    MasterSendAddrExpoprtObjMockSetError();
    MOCKER_CPP(&BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(mem::controller::UbseMemAddrBorrow(req, resp, NODE_ONE), UBSE_OK);
}

// 辅助函数，设置公共的mock配置
void ExportCallbackCommonSetup(election::UbseRoleInfo& currentInfo, election::UbseRoleInfo& masterInfo,
                               std::shared_ptr<com::UbseComModule>& module)
{
    // 当前节点为0号节点
    currentInfo.nodeId = NODE_TWO;
    MOCKER(election::UbseGetCurrentNodeInfo).stubs().with(outBound(currentInfo)).will(returnValue(UBSE_OK));
    // 模拟主节点为1号节点
    masterInfo.nodeId = NODE_ONE;
    MOCKER_CPP(&election::UbseGetMasterInfo).stubs().with(outBound(masterInfo)).will(returnValue(UBSE_OK));
    // 模拟rpcSend发送成功
    module = std::make_shared<com::UbseComModule>();
    MOCKER_CPP(&context::UbseContext::GetModule<com::UbseComModule>).stubs().will(returnValue(module));
}

// 成功场景
void AgentExportCallbackMockSet(UbseMemAddrBorrowExportObj& exportObj)
{
    election::UbseRoleInfo currentInfo{};
    election::UbseRoleInfo masterInfo{};
    std::shared_ptr<com::UbseComModule> module;
    ExportCallbackCommonSetup(currentInfo, masterInfo, module);
    SendAddrExportObjMockSet();
    // 设置exportObj
    exportObj.req.name = "test";
    UbseMemDebtNumaInfo numaInfo;
    numaInfo.nodeId = NODE_ONE;
    std::vector<UbseMemDebtNumaInfo> numaInfos;
    numaInfos.emplace_back(numaInfo);
    exportObj.algoResult.exportNumaInfos = numaInfos;
    exportObj.req.requestNodeId = NODE_ONE;
    exportObj.req.exportNodeId = NODE_TWO;
    exportObj.req.importNodeId = NODE_ONE;
}

// 错误场景
void AgentExportCallbackMockErrorSet(UbseMemAddrBorrowExportObj& exportObj)
{
    election::UbseRoleInfo currentInfo{};
    election::UbseRoleInfo masterInfo{};
    std::shared_ptr<com::UbseComModule> module;
    ExportCallbackCommonSetup(currentInfo, masterInfo, module);
    AgentSendAddrExportObjMockSetError();
    // 设置exportObj
    exportObj.req.name = "test";
    UbseMemDebtNumaInfo numaInfo;
    numaInfo.nodeId = NODE_ONE;
    std::vector<UbseMemDebtNumaInfo> numaInfos;
    numaInfos.emplace_back(numaInfo);
    exportObj.algoResult.exportNumaInfos = numaInfos;
    exportObj.req.requestNodeId = NODE_ONE;
    exportObj.req.exportNodeId = NODE_TWO;
    exportObj.req.importNodeId = NODE_ONE;
}
/*
* 用例描述
* Addr类型内存的Export对象回调,履行测执行，mmi-export执行失败；
* 测试步骤：
* 1. 设置当前节点为2号，主节点为1号节点；
* 2. 模拟rpcsend发送成功，mmiexport执行失败
* 3. 设置导出节点为2号节点，导入节点为1号节点
* 4.调用 UbseMemAddrBorrowExportObjCallback
* 预期结果：
* 1.函数返回UBSE_OK
*/
TEST_F(TestUbseMemControllerAddrApi, AddrExportRunningAgentCallbackFailed)
{
    UbseMemAddrBorrowExportObj exportObj;
    AgentExportCallbackMockSet(exportObj);
    // 模拟mmi export 执行失败;
    MOCKER(&context::UbseContext::GetModule<mmi::UbseMmiModule>)
        .stubs()
        .will(returnValue(std::make_shared<mmi::UbseMmiModule>()));
    MOCKER(&mmi::UbseMmiModule::UbseMemAddrExportExecutor).stubs().will(returnValue(UBSE_ERROR));

    exportObj.status.state = UBSE_MEM_EXPORT_RUNNING;
    auto ret = mem::controller::UbseMemAddrBorrowExportObjCallback(exportObj);
    // mmi执行失败，ret结果为UBSE_OK
    EXPECT_EQ(UBSE_OK, ret);
}

/*
* 用例描述
* Addr类型内存的Export对象回调,履行测执行，mmi-export执行成功，rpc发送到主节点成功；
* 测试步骤：
* 1. 设置当前节点为2号，主节点为1号节点；
* 2. 模拟rpcsend发送成功，mmiexport执行成功
* 3. 设置导出节点为2号节点，导入节点为1号节点
* 4.调用 UbseMemAddrBorrowExportObjCallback
* 预期结果：
* 1.函数返回UBSE_OK
*/
TEST_F(TestUbseMemControllerAddrApi, AddrExportRunningAgentCallbackSuccess)
{
    UbseMemAddrBorrowExportObj exportObj;
    AgentExportCallbackMockSet(exportObj);
    // 模拟mmi export 执行失败;
    MOCKER(&context::UbseContext::GetModule<mmi::UbseMmiModule>)
        .stubs()
        .will(returnValue(std::make_shared<mmi::UbseMmiModule>()));
    MOCKER(&mmi::UbseMmiModule::UbseMemAddrExportExecutor).stubs().will(returnValue(UBSE_OK));
    exportObj.status.state = UBSE_MEM_EXPORT_RUNNING;
    auto ret = mem::controller::UbseMemAddrBorrowExportObjCallback(exportObj);
    // mmi执行成功，ret结果为UBSE_OK
    EXPECT_EQ(UBSE_OK, ret);
}

TEST_F(TestUbseMemControllerAddrApi, AddrExportSignFailureDoesNotUnexport)
{
    UbseMemAddrBorrowExportObj exportObj{};
    exportObj.req.name = "addr_sign_failure";
    exportObj.req.exportNodeId = NODE_TWO;

    MOCKER(ubse::mem::controller::IsHighSafety).stubs().will(returnValue(true));
    MOCKER(&context::UbseContext::GetModule<mmi::UbseMmiModule>)
        .stubs()
        .will(returnValue(std::make_shared<mmi::UbseMmiModule>()));
    MOCKER(&mmi::UbseMmiModule::UbseMemAddrExportExecutor).expects(once()).will(returnValue(UBSE_OK));
    MOCKER(&ubse::mem::controller::UbseMemSignVerifier::SignAndVerify).stubs().will(returnValue(UBSE_ERROR));
    MOCKER(&mmi::UbseMmiModule::UbseMemAddrUnExportExecutor).expects(never());

    exportObj.status.state = UBSE_MEM_EXPORT_RUNNING;
    ubse::obj::executor::AddrExportExecutor executor;
    EXPECT_EQ(UBSE_ERROR, executor.Execute(exportObj));
}

/*
* 用例描述
* Addr类型内存的Export对象归还回调,履行测执行，mmi-unexport执行成功，rpc发送到主节点成功；
* 测试步骤：
* 1. 设置当前节点为2号，主节点为1号节点；
* 2. 模拟rpcsend发送成功，mmiexport执行成功
* 3. 设置导出节点为2号节点，导入节点为1号节点
* 4.调用 UbseMemAddrBorrowExportObjCallback
* 预期结果：
* 1.函数返回UBSE_OK
*/
TEST_F(TestUbseMemControllerAddrApi, AddrExportDestroyingAgentCallbackSuccess)
{
    UbseMemAddrBorrowExportObj exportObj;
    AgentExportCallbackMockSet(exportObj);
    // 模拟mmi export 执行失败;
    MOCKER(&context::UbseContext::GetModule<mmi::UbseMmiModule>)
        .stubs()
        .will(returnValue(std::make_shared<mmi::UbseMmiModule>()));
    MOCKER(&mmi::UbseMmiModule::UbseMemAddrUnExportExecutor).stubs().will(returnValue(UBSE_OK));

    exportObj.status.state = UBSE_MEM_EXPORT_DESTROYING;
    auto ret = mem::controller::UbseMemAddrBorrowExportObjCallback(exportObj);
    // mmi执行成功，ret结果为UBSE_OK,但状态应该被设置为UBSE_MEM_EXPORT_DESTROYED
    EXPECT_EQ(UBSE_OK, ret);
}
/*
* 用例描述
* Addr类型内存的Export对象归还回调,履行测执行，mmi-unexport执行失败，rpc发送到主节点成功；
* 测试步骤：
* 1. 设置当前节点为2号，主节点为1号节点；
* 2. 模拟rpcsend发送成功，mmiexport执行失败返回UBSE_ERROR
* 3. 设置导出节点为2号节点，导入节点为1号节点
* 4.调用 UbseMemAddrBorrowExportObjCallback
* 预期结果：
* 1.函数返回UBSE_OK
*/
TEST_F(TestUbseMemControllerAddrApi, AddrExportDestroyingAgentCallbackFailed)
{
    UbseMemAddrBorrowExportObj exportObj;
    AgentExportCallbackMockSet(exportObj);
    // 模拟mmi export 执行失败;
    MOCKER(&context::UbseContext::GetModule<mmi::UbseMmiModule>)
        .stubs()
        .will(returnValue(std::make_shared<mmi::UbseMmiModule>()));
    MOCKER(&mmi::UbseMmiModule::UbseMemAddrUnExportExecutor).stubs().will(returnValue(UBSE_ERROR));

    exportObj.status.state = UBSE_MEM_EXPORT_DESTROYING;
    auto ret = mem::controller::UbseMemAddrBorrowExportObjCallback(exportObj);
    // mmi执行成功
    EXPECT_EQ(UBSE_OK, ret);
}

void MasterExportCallbackMockSet(UbseMemAddrBorrowExportObj& exportObj)
{
    // 当前节点为1号节点
    election::UbseRoleInfo currentInfo{};
    currentInfo.nodeId = NODE_ONE;
    MOCKER(election::UbseGetCurrentNodeInfo).stubs().with(outBound(currentInfo)).will(returnValue(UBSE_OK));

    // 模拟主节点为1号节点
    election::UbseRoleInfo masterInfo{};
    masterInfo.nodeId = NODE_ONE;
    MOCKER_CPP(&election::UbseGetMasterInfo).stubs().with(outBound(masterInfo)).will(returnValue(UBSE_OK));

    // 模拟rpcSend发送成功
    std::shared_ptr<com::UbseComModule> module = std::make_shared<com::UbseComModule>();
    MOCKER_CPP(&context::UbseContext::GetModule<com::UbseComModule>).stubs().will(returnValue(module));
    SendAddrExportObjMockSet();
    SendAddrImportObjMockSet();
    BuildOperationMockSet();
    UbseMemAddrBorrowReq req{};
    req.name = "test";
    UbseMemDebtNumaInfo numaInfo;
    numaInfo.nodeId = NODE_ONE;
    std::vector<UbseMemDebtNumaInfo> numaInfos;
    numaInfos.emplace_back(numaInfo);
    req.requestNodeId = NODE_ONE;
    req.exportNodeId = NODE_ONE;
    req.importNodeId = NODE_ONE;
    exportObj.req = req;
    exportObj.algoResult.exportNumaInfos = numaInfos;
    exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    exportObj.status.expectState = UBSE_MEM_EXPORT_SUCCESS;
}
void MasterExportCallbackImportObjSet(const UbseMemAddrBorrowExportObj& exportObj)
{
    UbseMemAddrBorrowImportObj importObj{};
    importObj.status.state = UBSE_MEM_EXPORT_RUNNING;
    importObj.status.expectState = UBSE_MEM_EXPORT_SUCCESS;
    importObj.req = exportObj.req;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource(
        exportObj.req.importNodeId, exportObj.req.name, importObj);
}
/*
* 用例描述
* Addr类型内存的Export对象导出回调,master测执行，；
* 测试步骤：
* 1. 设置当前节点为1号，主节点为1号节点；
* 2. 一些必要mock: UbseAllNumaInfo、GetCnaInfoWhenImport、SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowExportObj>、模拟rpcsend发送成功
* 3. 设置导出节点为2号节点，导入节点为1号节点
* 4. 账本中放入key为1号节点的 importObj数据;
* 5.调用 UbseMemAddrBorrowExportObjCallback
* 预期结果：
* 1.函数返回UBSE_OK,importObj.status.state 状态设置为 UBSE_MEM_IMPORT_RUNNING
*/
TEST_F(TestUbseMemControllerAddrApi, AddrExportExpectSuccessCallbackSuccess)
{
    UbseMemAddrBorrowExportObj exportObj;
    MasterExportCallbackMockSet(exportObj);
    MasterExportCallbackImportObjSet(exportObj);

    std::vector<ubse::mem::account::UbseNumaNodeInfo> numaInfoList{};
    ubse::mem::account::UbseNumaNodeInfo numaNodeInfo;
    numaNodeInfo.mMemTotal = 1024;
    numaNodeInfo.mMemFree = 128;
    numaNodeInfo.nodeId = "1";
    numaNodeInfo.hostName = "1";
    numaInfoList.push_back(numaNodeInfo);
    MOCKER(ubse::mem::account::UbseAllNumaInfo).stubs().with(outBound(numaInfoList)).will(returnValue(UBSE_OK));

    MOCKER(&mem::controller::GetCnaInfoWhenImport).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowExportObj>).stubs().will(returnValue(UBSE_OK));

    auto ret = mem::controller::UbseMemAddrBorrowExportObjCallback(exportObj);
    EXPECT_EQ(UBSE_OK, ret);
    auto importObjPtr = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().GetResource(
        exportObj.req.importNodeId, exportObj.req.name);
    EXPECT_TRUE(importObjPtr != nullptr);
    EXPECT_EQ(UBSE_MEM_IMPORT_RUNNING, importObjPtr->status.state);
}
/*
* 用例描述
* Addr类型内存的Export对象导出回调,agent测执行失败，master测执行；
* 测试步骤：
* 1. 设置当前节点为1号，主节点为1号节点；
* 2. 设置导出节点为2号节点，导入节点为1号节点
* 3. 账本中放入key为1号节点的 importObj数据;
* 4. exportObj.status.state状态设置为UBSE_MEM_EXPORT_DESTROYED代表导出失败
* 5.调用 UbseMemAddrBorrowExportObjCallback
* 预期结果：
* 1.函数返回UBSE_OK, 同时账本被删除;
*/
TEST_F(TestUbseMemControllerAddrApi, AddrExportExpectSuccessCallbackFailed)
{
    UbseMemAddrBorrowExportObj exportObj;
    MasterExportCallbackMockSet(exportObj);
    MOCKER(&BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    MasterExportCallbackImportObjSet(exportObj);

    exportObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
    auto exportKey = mem::controller::GenerateExportObjKey(exportObj.req.name, exportObj.req.importNodeId);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().PutResource(exportObj.req.exportNodeId,
                                                                                          exportKey, exportObj);
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowImportObj>).stubs().will(returnValue(UBSE_OK));

    auto ret = mem::controller::UbseMemAddrBorrowExportObjCallback(exportObj);
    EXPECT_EQ(UBSE_OK, ret);
    auto importObjPtr = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().GetResource(
        exportObj.req.importNodeId, exportObj.req.name);
    EXPECT_TRUE(importObjPtr == nullptr);
}

/*
* 用例描述
* Addr类型内存的Export对象导出回调,master测执行时，账本中无对应import数据；
* 测试步骤：
* 1. 设置当前节点为1号，主节点为1号节点；
* 2. 设置导出节点为2号节点，导入节点为1号节点
* 3.调用 UbseMemAddrBorrowExportObjCallback
* 预期结果：
* 1.查不到导入数据，返回UBSE_ERROR
*/
TEST_F(TestUbseMemControllerAddrApi, AddrExportMasterCallbackFailed)
{
    UbseMemAddrBorrowExportObj exportObj;
    MasterExportCallbackMockSet(exportObj);
    exportObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
    auto exportKey = mem::controller::GenerateExportObjKey(exportObj.req.name, exportObj.req.importNodeId);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().PutResource(exportObj.req.exportNodeId,
                                                                                          exportKey, exportObj);

    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowImportObj>).stubs().will(returnValue(UBSE_OK));

    auto ret = mem::controller::UbseMemAddrBorrowExportObjCallback(exportObj);
    EXPECT_EQ(UBSE_ERROR, ret);
}

TEST_F(TestUbseMemControllerAddrApi, AddrExportMasterCallbackRollBack)
{
    UbseMemAddrBorrowExportObj exportObj;
    MasterExportCallbackMockSet(exportObj);
    MasterExportCallbackImportObjSet(exportObj);
    std::vector<ubse::mem::account::UbseNumaNodeInfo> numaInfoList{};
    ubse::mem::account::UbseNumaNodeInfo numaNodeInfo;
    numaNodeInfo.mMemTotal = 1024;
    numaNodeInfo.mMemFree = 128;
    numaNodeInfo.nodeId = "1";
    numaNodeInfo.hostName = "1";
    numaInfoList.push_back(numaNodeInfo);
    MOCKER(ubse::mem::account::UbseAllNumaInfo).stubs().with(outBound(numaInfoList)).will(returnValue(UBSE_OK));
    MOCKER(&mem::controller::GetCnaInfoWhenImport).stubs().will(returnValue(UBSE_ERROR));
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowExportObj>).stubs().will(returnValue(UBSE_OK));
    auto ret = mem::controller::UbseMemAddrBorrowExportObjCallback(exportObj);
    EXPECT_EQ(UBSE_OK, ret);
}

/*
* 用例描述
* Addr类型内存的Export对象归还回调,master测执行成功；
* 测试步骤：
* 1. 设置当前节点为1号，主节点为1号节点；
* 2. 一些必要mock: SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowExportObj>、模拟rpcsend发送成功
* 3. 设置导出节点为2号节点，导入节点为1号节点
* 4. exportObj expectState设置为UBSE_MEM_EXPORT_DESTROYED, state设置为UBSE_MEM_EXPORT_DESTROYED;
* 5.调用 UbseMemAddrBorrowExportObjCallback
* 预期结果：
* 1.函数返回UBSE_OK,nodeMemDebtInfoMap[exportNodeId].addrExportObjMap中不存在exportKey对应数据
*/
TEST_F(TestUbseMemControllerAddrApi, AddrExportExpectDestroyCallbackSuccess)
{
    UbseMemAddrBorrowExportObj exportObj;
    MasterExportCallbackMockSet(exportObj);
    exportObj.status.expectState = UBSE_MEM_EXPORT_DESTROYED;
    exportObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
    auto exportKey = mem::controller::GenerateExportObjKey(exportObj.req.name, exportObj.req.importNodeId);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().PutResource(exportObj.req.exportNodeId,
                                                                                          exportKey, exportObj);
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowExportObj>).stubs().will(returnValue(UBSE_OK));

    auto ret = mem::controller::UbseMemAddrBorrowExportObjCallback(exportObj);
    EXPECT_EQ(UBSE_OK, ret);
    auto exportObjPtr = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().GetResource(
        exportObj.req.exportNodeId, exportKey);
    EXPECT_TRUE(exportObjPtr == nullptr);
}
/*
* 用例描述
* Addr类型内存的Export对象归还回调,master测执行失败；
* 测试步骤：
* 1. 设置当前节点为1号，主节点为1号节点；
* 2. 一些必要mock: SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowExportObj>、模拟rpcsend发送成功
* 3. 设置导出节点为2号节点，导入节点为1号节点
* 4. exportObj expectState设置为UBSE_MEM_EXPORT_DESTROYED, state设置为UBSE_MEM_EXPORT_SUCCESS;
* 5.调用 UbseMemAddrBorrowExportObjCallback
* 预期结果：
* 1.函数返回UBSE_OK,对应状态为UBSE_MEM_EXPORT_SUCCESS
*/
TEST_F(TestUbseMemControllerAddrApi, AddrExportExpectDestroyCallbackFailed)
{
    UbseMemAddrBorrowExportObj exportObj;
    MasterExportCallbackMockSet(exportObj);
    exportObj.status.expectState = UBSE_MEM_EXPORT_DESTROYED;
    exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    auto exportKey = mem::controller::GenerateExportObjKey(exportObj.req.name, exportObj.req.importNodeId);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().PutResource(exportObj.req.exportNodeId,
                                                                                          exportKey, exportObj);
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowExportObj>).stubs().will(returnValue(UBSE_OK));

    auto ret = mem::controller::UbseMemAddrBorrowExportObjCallback(exportObj);
    EXPECT_EQ(UBSE_OK, ret);
    auto exportObjPtr = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().GetResource(
        exportObj.req.exportNodeId, exportKey);
    EXPECT_TRUE(exportObjPtr != nullptr);
    EXPECT_EQ(exportObjPtr->status.state, UBSE_MEM_EXPORT_SUCCESS);
}

TEST_F(TestUbseMemControllerAddrApi, AddrExportDestroyingAgentCallbackSendFailed)
{
    UbseMemAddrBorrowExportObj exportObj;
    AgentExportCallbackMockErrorSet(exportObj);
    MOCKER(&context::UbseContext::GetModule<mmi::UbseMmiModule>)
        .stubs()
        .will(returnValue(std::make_shared<mmi::UbseMmiModule>()));
    MOCKER(&mmi::UbseMmiModule::UbseMemAddrUnExportExecutor).stubs().will(returnValue(UBSE_OK));
    exportObj.status.state = UBSE_MEM_EXPORT_DESTROYING;
    auto ret = mem::controller::UbseMemAddrBorrowExportObjCallback(exportObj);
    EXPECT_EQ(UBSE_OK, ret);
}

void AgentImportCallbackMockSet()
{
    // 当前节点为1号节点
    election::UbseRoleInfo currentInfo{};
    currentInfo.nodeId = NODE_ONE;
    MOCKER(election::UbseGetCurrentNodeInfo).stubs().with(outBound(currentInfo)).will(returnValue(UBSE_OK));

    // 模拟主节点为1号节点
    election::UbseRoleInfo masterInfo{};
    masterInfo.nodeId = NODE_ONE;
    MOCKER_CPP(&election::UbseGetMasterInfo).stubs().with(outBound(masterInfo)).will(returnValue(UBSE_OK));

    // 模拟rpcSend发送成功
    std::shared_ptr<com::UbseComModule> module = std::make_shared<com::UbseComModule>();
    MOCKER_CPP(&context::UbseContext::GetModule<com::UbseComModule>).stubs().will(returnValue(module));
    SendAddrImportObjMockSet();
    BuildOperationMockSet();
}

void AgentImportCallbackMockSetError()
{
    // 当前节点为1号节点
    election::UbseRoleInfo currentInfo{};
    currentInfo.nodeId = NODE_ONE;
    MOCKER(election::UbseGetCurrentNodeInfo).stubs().with(outBound(currentInfo)).will(returnValue(UBSE_OK));

    // 模拟主节点为1号节点
    election::UbseRoleInfo masterInfo{};
    masterInfo.nodeId = NODE_ONE;
    MOCKER_CPP(&election::UbseGetMasterInfo).stubs().with(outBound(masterInfo)).will(returnValue(UBSE_OK));

    // 模拟rpcSend发送成功
    std::shared_ptr<com::UbseComModule> module = std::make_shared<com::UbseComModule>();
    MOCKER_CPP(&context::UbseContext::GetModule<com::UbseComModule>).stubs().will(returnValue(module));
    SendAddrImportObjMockSetError();
    BuildOperationMockSet();
}
void AgentImportCallbackImportObjSet(UbseMemAddrBorrowImportObj& importObj)
{
    UbseMemAddrBorrowReq req{};
    req.name = "test";
    req.requestNodeId = NODE_ONE;
    req.exportNodeId = NODE_TWO;
    req.importNodeId = NODE_ONE;
    importObj.status.state = UBSE_MEM_IMPORT_RUNNING;
    importObj.status.expectState = UBSE_MEM_IMPORT_SUCCESS;
    importObj.req = req;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource(req.importNodeId, req.name,
                                                                                          importObj);
}
/*
* 用例描述
* Addr类型内存的import对象导出回调,agent测执行成功；
* 测试步骤：
* 1. 设置当前节点为1号，主节点为1号节点；
* 2. 一些必要mock: SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowExportObj>、模拟SendAddrImportObj发送成功、UbseMemAddrImportExecutor
* 3. 设置导出节点为2号节点，导入节点为1号节点
* 4. 设置账本数据，
* 5.调用 UbseMemAddrBorrowImportObjCallback
* 预期结果：
* 1.函数返回UBSE_OK,账本中import对应状态为UBSE_MEM_IMPORT_SUCCESS
*/
TEST_F(TestUbseMemControllerAddrApi, DealAddrAgentImportSuccess)
{
    UbseMemAddrBorrowImportObj importObj{};
    importObj.algoResult.importNumaInfos.resize(1);
    importObj.algoResult.exportNumaInfos.resize(1);
    AgentImportCallbackMockSet();
    AgentImportCallbackImportObjSet(importObj);
    MOCKER(&context::UbseContext::GetModule<mmi::UbseMmiModule>)
        .stubs()
        .will(returnValue(std::make_shared<mmi::UbseMmiModule>()));
    MOCKER(&mmi::UbseMmiModule::UbseMemAddrImportExecutor).stubs().will(returnValue(UBSE_OK));
    MOCKER(&mem::decoder::utils::MemDecoderUtils::GetChipAndDieId).stubs().will(returnValue(UBSE_OK));
    MOCKER(ImportToAddDecoderEntry).stubs().will(returnValue(UBSE_OK));
    const auto ret = mem::controller::UbseMemAddrBorrowImportObjCallback(importObj);
    EXPECT_EQ(UBSE_OK, ret);
    auto importObjPtr = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().GetResource(
        importObj.req.importNodeId, importObj.req.name);
    EXPECT_TRUE(importObjPtr != nullptr);
    EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, importObjPtr->status.state);
}
/*
* 用例描述
* Addr类型内存的import对象导出回调,agent测执行失败；
* 测试步骤：
* 1. 设置当前节点为1号，主节点为1号节点；
* 2. 一些必要mock: SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowExportObj>、模拟SendAddrImportObj发送成功、UbseMemAddrImportExecutor返回UBSE_ERROR
* 3. 设置导出节点为2号节点，导入节点为1号节点
* 4. 设置账本数据，
* 5.调用 UbseMemAddrBorrowImportObjCallback
* 预期结果：
* 1.函数返回UBSE_OK
*/
TEST_F(TestUbseMemControllerAddrApi, DealAddrAgentImportFailed)
{
    UbseMemAddrBorrowImportObj importObj{};
    importObj.algoResult.importNumaInfos.resize(1);
    importObj.algoResult.exportNumaInfos.resize(1);
    AgentImportCallbackMockSet();
    AgentImportCallbackImportObjSet(importObj);
    MOCKER(&mem::decoder::utils::MemDecoderUtils::GetChipAndDieId).stubs().will(returnValue(UBSE_OK));
    MOCKER(&mem::decoder::utils::MemDecoderUtils::SetParamMarId).stubs().will(returnValue(UBSE_OK));
    MOCKER(ImportToAddDecoderEntry).stubs().will(returnValue(UBSE_OK));
    // 模拟mmi import 执行成功;
    MOCKER(&context::UbseContext::GetModule<mmi::UbseMmiModule>)
        .stubs()
        .will(returnValue(std::make_shared<mmi::UbseMmiModule>()));
    MOCKER(&mmi::UbseMmiModule::UbseMemAddrImportExecutor).stubs().will(returnValue(UBSE_ERROR));
    const auto ret = mem::controller::UbseMemAddrBorrowImportObjCallback(importObj);
    EXPECT_EQ(UBSE_OK, ret);
}

TEST_F(TestUbseMemControllerAddrApi, DealAddrAgentImportSendFailed)
{
    UbseMemAddrBorrowImportObj importObj{};
    importObj.req.name = "test1";
    importObj.status.state = UBSE_MEM_IMPORT_RUNNING;
    importObj.req.importNodeId = "1";
    UbseMemAddrBorrowImportObj newObj{};
    newObj.status.state = ubse::adapter_plugins::mmi::UBSE_MEM_IMPORT_SUCCESS;
    newObj.status.expectState = ubse::adapter_plugins::mmi::UBSE_MEM_IMPORT_SUCCESS;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource(importObj.req.importNodeId,
                                                                                          importObj.req.name, newObj);
    AgentImportCallbackMockSetError();
    MOCKER(&mmi::UbseMmiModule::UbseMemAddrImportExecutor).stubs().will(returnValue(UBSE_ERROR));
    const auto ret = mem::controller::UbseMemAddrBorrowImportObjCallback(importObj);
    EXPECT_EQ(UBSE_OK, ret);
}

void MasterImportCallbackMockSet()
{
    AgentImportCallbackMockSet();
    SendAddrExportObjMockSet();
    UbseMemAddrBorrowReq req{};
    req.name = "test";
    UbseMemDebtNumaInfo numaInfo;
    numaInfo.nodeId = NODE_ONE;
    std::vector<UbseMemDebtNumaInfo> numaInfos;
    numaInfos.emplace_back(numaInfo);
    req.requestNodeId = NODE_ONE;
    req.exportNodeId = NODE_TWO;
    req.importNodeId = NODE_ONE;
    UbseMemAddrBorrowExportObj exportObj{};
    exportObj.req = req;
    exportObj.algoResult.exportNumaInfos = numaInfos;
    exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    exportObj.status.expectState = UBSE_MEM_EXPORT_SUCCESS;
    auto exportKey = mem::controller::GenerateExportObjKey(exportObj.req.name, exportObj.req.importNodeId);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().PutResource(exportObj.req.exportNodeId,
                                                                                          exportKey, exportObj);
}
void MasterImportCallbackImportObjSet(UbseMemAddrBorrowImportObj& importObj)
{
    AgentImportCallbackImportObjSet(importObj);
}

/*
* 用例描述
* Addr类型内存的import对象导出回调,master测执行成功；
* 测试步骤：
* 1. 设置当前节点为1号，主节点为1号节点；
* 2. 一些必要mock: SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowExportObj>、模拟Rpc发送成功
* 3. 设置导出节点为2号节点，导入节点为1号节点，,入参importObj状态为UBSE_MEM_IMPORT_SUCCESS
* 4. 设置账本数据，
* 5.调用 UbseMemAddrBorrowImportObjCallback
* 预期结果：
* 1.函数返回UBSE_OK
*/
TEST_F(TestUbseMemControllerAddrApi, AddrImportMasterCallbackSuccess)
{
    UbseMemAddrBorrowImportObj importObj{};
    MasterImportCallbackMockSet();
    MOCKER(&BuildOperationRespWhenSuccess).stubs().will(returnValue(UBSE_OK));
    MasterImportCallbackImportObjSet(importObj);
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemImportResult importResult{};
    importObj.status.importResults.push_back(importResult);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource(
        importObj.req.importNodeId, importObj.req.name, importObj);
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowImportObj>).stubs().will(returnValue(UBSE_OK));
    const auto ret = mem::controller::UbseMemAddrBorrowImportObjCallback(importObj);
    EXPECT_EQ(UBSE_OK, ret);
}
/*
* 用例描述
* Addr类型内存的import对象导出回调,master测执行失败；
* 测试步骤：
* 1. 设置当前节点为1号，主节点为1号节点；
* 2. 一些必要mock: SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowImportObj>、模拟RpcSend发送成功、
* 3. 设置导出节点为2号节点，导入节点为1号节点,入参importObj状态为UBSE_MEM_IMPORT_DESTROYED
* 4. 设置账本数据，
* 5.调用 UbseMemAddrBorrowImportObjCallback
* 预期结果：
* 1.函数返回UBSE_OK,导出对象状态被设置为UBSE_MEM_EXPORT_DESTROYING
*/
TEST_F(TestUbseMemControllerAddrApi, AddrImportMasterCallbackFailed)
{
    UbseMemAddrBorrowImportObj importObj{};
    MasterImportCallbackMockSet();
    MasterImportCallbackImportObjSet(importObj);
    MOCKER(&BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    importObj.status.state = UBSE_MEM_IMPORT_DESTROYED;
    UbseMemImportResult importResult{};
    importObj.status.importResults.push_back(importResult);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource(
        importObj.req.importNodeId, importObj.req.name, importObj);
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowImportObj>).stubs().will(returnValue(UBSE_OK));
    const auto ret = mem::controller::UbseMemAddrBorrowImportObjCallback(importObj);
    EXPECT_EQ(UBSE_OK, ret);
    auto exportKey = mem::controller::GenerateExportObjKey(importObj.req.name, importObj.req.importNodeId);
    auto exportObjPtr = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().GetResource(
        importObj.req.exportNodeId, exportKey);
    EXPECT_TRUE(exportObjPtr != nullptr);
    EXPECT_TRUE(exportObjPtr->status.state == UBSE_MEM_EXPORT_DESTROYING);
}

/*
* 用例描述
* Addr类型内存的import对象归还回调,master测执行失败；
* 测试步骤：
* 1. 设置当前节点为1号，主节点为1号节点；
* 2. 一些必要mock: SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowExportObj>、模拟rpcsend发送成功
* 3. 设置导出节点为2号节点，导入节点为1号节点
* 4. exportObj expectState设置为UBSE_MEM_EXPORT_DESTROYED, state设置为UBSE_MEM_EXPORT_SUCCESS;
* 5.调用 UbseMemAddrBorrowExportObjCallback
* 预期结果：
* 1.函数返回UBSE_OK,对应状态为UBSE_MEM_EXPORT_SUCCESS
*/
TEST_F(TestUbseMemControllerAddrApi, AddrImportMasterCallbackDestroyedFailed)
{
    UbseMemAddrBorrowImportObj importObj{};
    MasterImportCallbackMockSet();
    MasterImportCallbackImportObjSet(importObj);
    importObj.status.state = UBSE_MEM_IMPORT_DESTROYING;
    UbseMemImportResult importResult{};
    importObj.status.importResults.push_back(importResult);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource(
        importObj.req.importNodeId, importObj.req.name, importObj);
    const auto ret = mem::controller::UbseMemAddrBorrowImportObjCallback(importObj);
    EXPECT_EQ(UBSE_OK, ret);
    auto importObjPtr = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().GetResource(
        importObj.req.importNodeId, importObj.req.name);
    EXPECT_TRUE(importObjPtr != nullptr);
    EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, importObjPtr->status.state);
}

TEST_F(TestUbseMemControllerAddrApi, AddrImportMasterCallbackUnimportFailed)
{
    MasterImportCallbackMockSet();
    UbseMemAddrBorrowImportObj importObj{};
    importObj.status.state = UBSE_MEM_IMPORT_DESTROYED;
    importObj.status.expectState = UBSE_MEM_IMPORT_DESTROYING;
    UbseMemImportResult importResult{};
    importObj.req.name = "test";
    importObj.req.importNodeId = NODE_ONE;
    importObj.status.importResults.push_back(importResult);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource(
        importObj.req.importNodeId, importObj.req.name, importObj);
    election::UbseRoleInfo currentInfo{};
    election::UbseRoleInfo masterInfo{};
    std::shared_ptr<com::UbseComModule> module;
    ExportCallbackCommonSetup(currentInfo, masterInfo, module);
    BuildOperationMockSet();
    const auto ret = mem::controller::UbseMemAddrBorrowImportObjCallback(importObj);
    EXPECT_EQ(UBSE_OK, ret);
}

TEST_F(TestUbseMemControllerAddrApi, AddrImportMasterCallbackSendUnexportFailed)
{
    MOCKER(&BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    UbseMemAddrBorrowImportObj importObj{};
    importObj.status.state = UBSE_MEM_IMPORT_DESTROYED;
    importObj.status.expectState = UBSE_MEM_IMPORT_DESTROYED;
    importObj.req.name = "test";
    importObj.req.importNodeId = NODE_ONE;
    importObj.req.exportNodeId = NODE_TWO;
    UbseMemAddrBorrowExportObj exportObj;
    exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    exportObj.status.expectState = UBSE_MEM_EXPORT_SUCCESS;
    UbseMemImportResult importResult{};
    importObj.status.importResults.push_back(importResult);
    auto key = GenerateExportObjKey(importObj.req.name, importObj.req.importNodeId);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource(
        importObj.req.importNodeId, importObj.req.name, importObj);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().PutResource(importObj.req.exportNodeId,
                                                                                          key, exportObj);
    election::UbseRoleInfo currentInfo{};
    election::UbseRoleInfo masterInfo{};
    std::shared_ptr<com::UbseComModule> module;
    ExportCallbackCommonSetup(currentInfo, masterInfo, module);
    BuildOperationMockSet();
    const auto ret = mem::controller::UbseMemAddrBorrowImportObjCallback(importObj);
    EXPECT_EQ(UBSE_OK, ret);
}

TEST_F(TestUbseMemControllerAddrApi, AddrImportMasterCallbackNoExport)
{
    MOCKER(&BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    UbseMemAddrBorrowImportObj importObj{};
    importObj.status.state = UBSE_MEM_IMPORT_DESTROYED;
    importObj.status.expectState = UBSE_MEM_IMPORT_DESTROYED;
    importObj.req.name = "test";
    importObj.req.importNodeId = NODE_ONE;
    importObj.req.exportNodeId = NODE_TWO;
    UbseMemImportResult importResult{};
    importObj.status.importResults.push_back(importResult);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource(
        importObj.req.importNodeId, importObj.req.name, importObj);
    election::UbseRoleInfo currentInfo{};
    election::UbseRoleInfo masterInfo{};
    std::shared_ptr<com::UbseComModule> module;
    ExportCallbackCommonSetup(currentInfo, masterInfo, module);
    BuildOperationMockSet();
    const auto ret = mem::controller::UbseMemAddrBorrowImportObjCallback(importObj);
    EXPECT_EQ(UBSE_OK, ret);
}
/*
* 用例描述
* Addr类型内存的import对象归还回调,agent测执行成功；
* 测试步骤：
* 1. 设置当前节点为1号，主节点为1号节点；
* 2. 一些必要mock: SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowExportObj>、模拟SendAddrImportObj发送成功、UbseMemAddrUnImportExecutor返回UBSE_OK
* 3. 设置导出节点为2号节点，导入节点为1号节点
* 4. 设置账本数据，
* 5.调用 UbseMemAddrBorrowImportObjCallback
* 预期结果：
* 1.函数返回UBSE_OK,账本中没有对应name的数据
*/
TEST_F(TestUbseMemControllerAddrApi, AddrImportAgentCallbackSuccess)
{
    UbseMemAddrBorrowImportObj importObj{};
    AgentImportCallbackMockSet();
    AgentImportCallbackImportObjSet(importObj);
    importObj.status.state = UBSE_MEM_IMPORT_DESTROYING;
    importObj.status.expectState = UBSE_MEM_IMPORT_DESTROYED;
    MOCKER(&mem::decoder::utils::MemDecoderUtils::GetChipAndDieId).stubs().will(returnValue(UBSE_OK));
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource(
        importObj.req.importNodeId, importObj.req.name, importObj);
    MOCKER(&context::UbseContext::GetModule<mmi::UbseMmiModule>)
        .stubs()
        .will(returnValue(std::make_shared<mmi::UbseMmiModule>()));
    MOCKER(&mmi::UbseMmiModule::UbseMemAddrUnImportExecutor).stubs().will(returnValue(UBSE_OK));
    const auto ret = mem::controller::UbseMemAddrBorrowImportObjCallback(importObj);
    EXPECT_EQ(UBSE_OK, ret);
    auto importObjPtr = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().GetResource(
        importObj.req.importNodeId, importObj.req.name);
    EXPECT_TRUE(importObjPtr == nullptr);
}
/*
* 用例描述
* Addr类型内存的import对象归还回调,agent测执行失败；
* 测试步骤：
* 1. 设置当前节点为1号，主节点为1号节点；
* 2. 一些必要mock: SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowExportObj>、模拟SendAddrImportObj发送成功、UbseMemAddrUnImportExecutor返回UBSE_ERROR
* 3. 设置导出节点为2号节点，导入节点为1号节点
* 4. 设置账本数据，
* 5.调用 UbseMemAddrBorrowImportObjCallback
* 预期结果：
    * 1.函数返回UBSE_OK,账本状态被设置为UBSE_MEM_IMPORT_SUCCESS
*/
TEST_F(TestUbseMemControllerAddrApi, AddrImportAgentCallbackFailed)
{
    MOCKER(&BuildOperationRespWhenFail).stubs().will(returnValue(UBSE_OK));
    UbseMemAddrBorrowImportObj importObj{};
    AgentImportCallbackMockSet();
    AgentImportCallbackImportObjSet(importObj);
    importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    importObj.status.expectState = UBSE_MEM_IMPORT_DESTROYED;
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource(
        importObj.req.importNodeId, importObj.req.name, importObj);
    MOCKER(&context::UbseContext::GetModule<mmi::UbseMmiModule>)
        .stubs()
        .will(returnValue(std::make_shared<mmi::UbseMmiModule>()));
    MOCKER(&mmi::UbseMmiModule::UbseMemAddrUnImportExecutor).stubs().will(returnValue(UBSE_ERROR));
    const auto ret = mem::controller::UbseMemAddrBorrowImportObjCallback(importObj);
    EXPECT_EQ(UBSE_OK, ret);
    auto importObjPtr = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().GetResource(
        importObj.req.importNodeId, importObj.req.name);
    EXPECT_TRUE(importObjPtr != nullptr);
    EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, importObjPtr->status.state);
}
/*
* 用例描述: Addr类型内存的import对象归还回调,master测执行成功；
* 测试步骤：
* 1. 设置当前节点为1号，主节点为1号节点；
* 2. 一些必要mock: SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowExportObj>、模拟rpcsend发送成功
* 3. 设置导出节点为2号节点，导入节点为1号节点
* 4. exportObj expectState设置为UBSE_MEM_EXPORT_DESTROYED, state设置为UBSE_MEM_EXPORT_SUCCESS;
* 5.调用 UbseMemAddrBorrowExportObjCallback
* 预期结果：
* 1.函数返回UBSE_OK,对应状态为UBSE_MEM_EXPORT_SUCCESS
*/
TEST_F(TestUbseMemControllerAddrApi, AddrImportMasterCallbackDestroyedSuccess)
{
    UbseMemAddrBorrowImportObj importObj{};
    MasterImportCallbackMockSet();
    MasterImportCallbackImportObjSet(importObj);
    importObj.status.state = UBSE_MEM_IMPORT_DESTROYED;
    importObj.status.expectState = UBSE_MEM_IMPORT_DESTROYED;
    UbseMemImportResult importResult{};
    MOCKER(WaitInitLedgerSuccess).stubs().will(returnValue(UBSE_OK));
    importObj.status.importResults.push_back(importResult);
    UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource(
        importObj.req.importNodeId, importObj.req.name, importObj);
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowImportObj>).stubs().will(returnValue(UBSE_OK));
    const auto ret = mem::controller::UbseMemAddrBorrowImportObjCallback(importObj);
    EXPECT_EQ(UBSE_OK, ret);
    auto exportKey = mem::controller::GenerateExportObjKey(importObj.req.name, importObj.req.importNodeId);
    auto exportObjPtr = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>().GetResource(
        importObj.req.exportNodeId, exportKey);
    EXPECT_TRUE(exportObjPtr != nullptr);
    EXPECT_TRUE(exportObjPtr->status.state == UBSE_MEM_EXPORT_DESTROYING);
}

TEST_F(TestUbseMemControllerAddrApi, UbseMemAddrReturnSuccess)
{
    UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
    MOCKER(WaitInitLedgerSuccess).stubs().will(returnValue(UBSE_OK));
    const std::string nodeId = NODE_ONE;
    const std::string name = "addr_test_mem";
    UbseMemAddrBorrowExportObj addrBorrowExportObj{};
    UbseMemAddrBorrowImportObj addrBorrowImportObj{};
    addrBorrowExportObj.req.name = name;
    addrBorrowExportObj.req.importNodeId = NODE_ONE;
    addrBorrowImportObj.req.name = name;
    addrBorrowImportObj.req.importNodeId = NODE_ONE;
    addrBorrowImportObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
    addrBorrowExportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    AddToExportObjMap(name, nodeId, addrBorrowExportObj);
    AddToImportObjMap(name, nodeId, addrBorrowImportObj);
    UbseMemReturnReq req;
    UbseMemOperationResp resp;
    req.name = name;
    req.importNodeId = NODE_ONE;
    AgentImportCallbackMockSet();
    const auto ret = mem::controller::UbseMemAddrReturn(req, resp, NODE_ONE);
    EXPECT_EQ(UBSE_OK, ret);
}

TEST_F(TestUbseMemControllerAddrApi, UbseMemAddrReturnSuccessNotExist)
{
    UbseMemReturnReq req;
    UbseMemOperationResp resp;
    MOCKER_CPP(WaitInitLedgerSuccess).stubs().will(returnValue(UBSE_OK));
    const auto ret = mem::controller::UbseMemAddrReturn(req, resp, NODE_ONE);
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, ret);
}

TEST_F(TestUbseMemControllerAddrApi, UbseMemAddrReturnSuccessWithoutExport)
{
    UbseMemReturnReq req;
    req.name = "test";
    req.importNodeId = NODE_ONE;
    UbseMemOperationResp resp;
    MOCKER_CPP(WaitInitLedgerSuccess).stubs().will(returnValue(UBSE_OK));
    UbseMemAddrBorrowExportObj exportObj;
    exportObj.req.name = req.name;
    exportObj.req.importNodeId = req.importNodeId;
    exportObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
    AddToExportObjMap(req.name, NODE_ONE, exportObj);
    auto ret = mem::controller::UbseMemAddrReturn(req, resp, NODE_ONE);
    EXPECT_EQ(UBSE_ERROR, ret);
}

TEST_F(TestUbseMemControllerAddrApi, DeleteAddrExport)
{
    UbseMemAddrBorrowExportObj exportObj;
    MasterExportCallbackMockSet(exportObj);
    SendAddrExportObjMockSet();
    const auto ret = mem::controller::DeleteAddrExport(exportObj);
    EXPECT_EQ(UBSE_OK, ret);
}

TEST_F(TestUbseMemControllerAddrApi, AddAddrExportDestroyed)
{
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowExportObj>).stubs().will(returnValue(UBSE_OK));
    UbseMemAddrBorrowExportObj exportObj;
    exportObj.status.state = UBSE_MEM_EXPORT_DESTROYED;
    const auto ret = mem::controller::AddAddrExport(exportObj);
    EXPECT_EQ(UBSE_OK, ret);
}

TEST_F(TestUbseMemControllerAddrApi, AddAddrExportSuccess)
{
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowExportObj>).stubs().will(returnValue(UBSE_OK));
    UbseMemAddrBorrowExportObj exportObj;
    exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    const auto ret = mem::controller::AddAddrExport(exportObj);
    EXPECT_EQ(UBSE_OK, ret);
}

static void SeedAddrReturnSummaries(const std::string& name, bool withExport, bool withNumaInfo)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    UbseGlobalLedgerSummaryItem item{};
    item.name = name;
    item.importNodeId = NODE_ONE;
    item.state = UBSE_MEM_IMPORT_SUCCESS;
    if (withNumaInfo) {
        item.userInfo.uid = 1000;
        item.userInfo.username = "owner";
        item.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = NODE_TWO});
    }
    store.PutNodeAddrImportItem(NODE_ONE, item);
    if (withExport) {
        auto exportItem = item;
        exportItem.state = UBSE_MEM_EXPORT_SUCCESS;
        store.PutNodeAddrExportItem(NODE_TWO, exportItem);
    }
}

TEST_F(TestUbseMemControllerAddrApi, UbseMemAddrReturnClos_ParticipantAuthMatrix)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    struct Row {
        const char* tag;
        bool withExport;
        bool withNumaInfo;
        std::string realNode;
        uint64_t requestId;
        uint32_t uid;
        const char* user;
        bool allowed;
    };
    const Row rows[] = {
        {"pair importer", true, true, NODE_ONE, 501, 2000, "non_owner", true},
        {"pair exporter", true, true, NODE_TWO, 502, 2000, "non_owner", true},
        {"residual exporter", false, true, NODE_TWO, 504, 2000, "non_owner", true},
        {"third-party root", true, true, "third-node", 510, 0, "root", false},
        {"empty real node", false, false, "", 520, 0, "root", false},
    };
    for (const auto& row : rows) {
        GlobalMockObject::verify();
        SCOPED_TRACE(row.tag);
        store.Clear();
        store.ResetAuthorityPolicyForTest();
        UbseMemDebtLedger::GetInstance().ClearAllNodeMaps();
        const std::string name = row.allowed      ? "addr_clos_return_allow" :
                                 row.withNumaInfo ? "addr_clos_return_deny" :
                                                    "addr_clos_return_empty_node";
        SeedAddrReturnSummaries(name, row.withExport, row.withNumaInfo);
        MOCKER(IsMemBorrowFeatureSupported).stubs().will(returnValue(true));
        MOCKER(BorrowFailedAdvice).stubs();
        MOCKER(CheckCommonReturnPermission).expects(never());
        MOCKER(election::UbseGetMasterNodeId).expects(never());
        UbseMemReturnReq req{};
        req.name = name;
        req.importNodeId = NODE_ONE;
        req.requestNodeId = row.realNode.empty() ? NODE_ONE : row.realNode;
        req.requestId = row.requestId;
        req.udsInfo.uid = row.uid;
        req.udsInfo.username = row.user;
        UbseMemOperationResp resp{};
        if (row.allowed) {
            UbseMemAddrBorrowImportObj fullImportObj{};
            fullImportObj.req.name = name;
            fullImportObj.req.importNodeId = NODE_ONE;
            fullImportObj.req.exportNodeId = NODE_TWO;
            fullImportObj.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = NODE_TWO});
            fullImportObj.algoResult.importNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = NODE_ONE});

            MOCKER(WaitInitLedgerSuccess).expects(once()).will(returnValue(UBSE_OK));
            MOCKER(QueryAddrImport)
                .expects(once())
                .with(any(), outBound(fullImportObj), eq(true))
                .will(returnValue(UBSE_OK));
            MOCKER(ForwardAddrImportObjToCascade).expects(once()).will(returnValue(UBSE_OK));
            MOCKER(BuildOperationRespWhenFail).expects(never());

            EXPECT_EQ(UBSE_OK, UbseMemAddrReturnClos(req, resp, row.realNode));

            UbseGlobalLedgerSummaryItem updated{};
            ASSERT_EQ(UBSE_OK, store.GetAddrImportItem(name, NODE_ONE, updated));
            EXPECT_EQ(UBSE_MEM_IMPORT_DESTROYING, updated.state);
        } else {
            MOCKER(WaitInitLedgerSuccess).expects(never());
            MOCKER(QueryAddrImport).expects(never());
            MOCKER(ForwardAddrImportObjToCascade).expects(never());
            MOCKER(BuildOperationRespWhenFail)
                .expects(once())
                .will(invoke(+[](UbseMemOperationResp& outResp, const std::string& reqName,
                                 const std::string& requestNodeId, std::string errMsg, uint32_t errorCode,
                                 MemOperationType type) -> uint32_t {
                    EXPECT_EQ(UBSE_ERR_AUTH_FAILED, errorCode);
                    EXPECT_EQ(MemOperationType::ADDR_RETURN, type);
                    outResp.name = reqName;
                    outResp.requestNodeId = requestNodeId;
                    outResp.errMsg = errMsg;
                    outResp.errorCode = errorCode;
                    return errorCode;
                }));

            EXPECT_EQ(UBSE_ERR_AUTH_FAILED, UbseMemAddrReturnClos(req, resp, row.realNode));
            EXPECT_EQ(UBSE_ERR_AUTH_FAILED, resp.errorCode);
        }
    }
}

namespace {
template <bool CheckImportMessage>
uint32_t ExpectAddrBorrowFailure(UbseMemOperationResp& resp, const std::string& name, const std::string& requestNodeId,
                                 std::string errMsg, uint32_t errorCode, MemOperationType type)
{
    EXPECT_EQ(UBSE_ERR_INTERNAL, errorCode);
    EXPECT_EQ(MemOperationType::ADDR_BORROW, type);
    if constexpr (CheckImportMessage) {
        EXPECT_EQ("Invalid addr import result.", errMsg);
    }
    resp.name = name;
    resp.requestNodeId = requestNodeId;
    resp.errMsg = errMsg;
    resp.errorCode = errorCode;
    return errorCode;
}
} // namespace

TEST_F(TestUbseMemControllerAddrApi, AddrImportCallbacksRejectEmptyImportResults)
{
    struct Row {
        const char* tag;
        uint64_t id;
        bool global;
    };
    const Row rows[] = {
        {"addr_empty_clos_import", 830, true},
        {"addr_empty_local_import", 831, false},
    };
    for (const auto& row : rows) {
        GlobalMockObject::verify();
        SCOPED_TRACE(row.tag);
        auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
        store.Clear();
        store.ResetAuthorityPolicyForTest();
        auto& ledger = UbseMemDebtLedger::GetInstance();
        ledger.ClearAllNodeMaps();
        const std::string name = row.tag;
        if (row.global) {
            UbseGlobalLedgerSummaryItem importSummary{};
            importSummary.name = name;
            importSummary.importNodeId = NODE_ONE;
            importSummary.requestId = row.id;
            importSummary.state = UBSE_MEM_IMPORT_RUNNING;
            store.PutNodeAddrImportItem(NODE_ONE, importSummary);
        } else {
            election::UbseRoleInfo currentInfo{};
            currentInfo.nodeId = NODE_ONE;
            MOCKER(election::UbseGetCurrentNodeInfo).stubs().with(outBound(currentInfo)).will(returnValue(UBSE_OK));
            election::UbseRoleInfo masterInfo{};
            masterInfo.nodeId = NODE_ONE;
            MOCKER_CPP(&election::UbseGetMasterInfo).stubs().with(outBound(masterInfo)).will(returnValue(UBSE_OK));
        }
        UbseMemAddrBorrowImportObj importObj{};
        importObj.req.name = name;
        importObj.req.importNodeId = NODE_ONE;
        importObj.req.exportNodeId = NODE_TWO;
        importObj.req.requestNodeId = NODE_ONE;
        importObj.req.requestId = row.id;
        importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
        importObj.status.expectState = UBSE_MEM_IMPORT_SUCCESS;

        if (!row.global) {
            auto storedObj = importObj;
            storedObj.status.state = UBSE_MEM_IMPORT_RUNNING;
            storedObj.isCreateReportReceived = false;
            ledger.GetDebtMap<UbseMemAddrBorrowImportObj>().PutResource(NODE_ONE, name, storedObj);
            importObj = storedObj;
            importObj.status.state = UBSE_MEM_IMPORT_SUCCESS;
        }
        MOCKER(&BuildOperationRespWhenFail).expects(once()).will(invoke(ExpectAddrBorrowFailure<true>));
        MOCKER(&BuildOperationRespWhenSuccess).expects(never());
        MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowImportObj>).expects(never());

        if (row.global) {
            EXPECT_EQ(UBSE_ERR_INTERNAL, GlobalMasterHandlerAddrBorrowImportCallback(importObj));

            UbseGlobalLedgerSummaryItem out{};
            ASSERT_EQ(UBSE_OK, store.GetAddrImportItem(name, NODE_ONE, out));
            EXPECT_EQ(UBSE_MEM_IMPORT_RUNNING, out.state);
            EXPECT_TRUE(out.memids.empty());
            store.Clear();
        } else {
            EXPECT_EQ(UBSE_ERR_INTERNAL, UbseMemAddrBorrowImportObjCallback(importObj));

            auto after = ledger.GetDebtMap<UbseMemAddrBorrowImportObj>().GetResource(NODE_ONE, name);
            ASSERT_NE(nullptr, after);
            EXPECT_EQ(UBSE_MEM_IMPORT_RUNNING, after->status.state);
            EXPECT_FALSE(after->isCreateReportReceived);
        }
    }
}

namespace {
UbseGlobalLedgerSummaryItem Item(const std::string& name, uint64_t reqId, UbseMemState state)
{
    UbseGlobalLedgerSummaryItem item{};
    item.name = name;
    item.importNodeId = NODE_ONE;
    item.requestId = reqId;
    item.state = state;
    return item;
}

UbseMemAddrBorrowExportObj AddrExportObj(const std::string& name, uint64_t reqId)
{
    UbseMemAddrBorrowExportObj obj{};
    obj.req.name = name;
    obj.req.importNodeId = NODE_ONE;
    obj.req.exportNodeId = NODE_TWO;
    obj.req.requestNodeId = NODE_ONE;
    obj.req.requestId = reqId;
    obj.status.state = UBSE_MEM_EXPORT_SUCCESS;
    obj.status.expectState = UBSE_MEM_EXPORT_SUCCESS;
    return obj;
}
} // namespace

TEST_F(TestUbseMemControllerAddrApi, GlobalMasterAddrCallbacksStrictlyIgnoreDuplicateSuccessEvenWithoutMemIds)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    store.Clear();
    const std::string name = "addr_strict_idempotency";

    // 1. Duplicate EXPORT_SUCCESS ignored even when stored export item.memids is empty.
    store.PutNodeAddrExportItem(NODE_TWO, Item(name, 840, UBSE_MEM_EXPORT_SUCCESS));
    auto dupExport = AddrExportObj(name, 840);
    UbseMemObmmInfo obmm{};
    obmm.memId = 99;
    dupExport.status.exportObmmInfo.push_back(obmm);

    MOCKER(GetCnaInfoWhenImportClos).expects(never());
    MOCKER(ForwardAddrImportObjToCascade).expects(never());
    MOCKER(ForwardAddrExportObjToCascade).expects(never());
    MOCKER(&BuildOperationRespWhenFail).expects(never());
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowExportObj>).expects(never());

    EXPECT_EQ(UBSE_OK, GlobalMasterHandlerAddrBorrowExportCallback(dupExport));
    UbseGlobalLedgerSummaryItem out{};
    ASSERT_EQ(UBSE_OK, store.GetAddrExportItem(name, NODE_ONE, out));
    EXPECT_EQ(UBSE_MEM_EXPORT_SUCCESS, out.state);
    EXPECT_TRUE(out.memids.empty());

    // 2. Duplicate IMPORT_SUCCESS ignored even when stored import item.memids is empty.
    store.PutNodeAddrImportItem(NODE_ONE, Item(name, 840, UBSE_MEM_IMPORT_SUCCESS));
    UbseMemAddrBorrowImportObj dupImport{};
    dupImport.req = dupExport.req;
    dupImport.status.state = UBSE_MEM_IMPORT_SUCCESS;
    dupImport.status.expectState = UBSE_MEM_IMPORT_SUCCESS;
    UbseMemImportResult res{};
    res.memId = 88;
    res.numaId = 2;
    dupImport.status.importResults.push_back(res);

    MOCKER(&BuildOperationRespWhenSuccess).expects(never());
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowImportObj>).expects(never());

    EXPECT_EQ(UBSE_OK, GlobalMasterHandlerAddrBorrowImportCallback(dupImport));
    ASSERT_EQ(UBSE_OK, store.GetAddrImportItem(name, NODE_ONE, out));
    EXPECT_EQ(UBSE_MEM_IMPORT_SUCCESS, out.state);
    EXPECT_TRUE(out.memids.empty());

    // 3. Invalid expectState on RUNNING summary is ignored without triggering onFailure().
    store.PutNodeAddrExportItem(NODE_TWO, Item("addr_invalid_expect", 841, UBSE_MEM_EXPORT_RUNNING));
    auto invalidExport = AddrExportObj("addr_invalid_expect", 841);
    invalidExport.status.expectState = UBSE_MEM_STATE_INIT;
    invalidExport.status.state = UBSE_MEM_EXPORT_DESTROYED;
    EXPECT_EQ(UBSE_OK, GlobalMasterHandlerAddrBorrowExportCallback(invalidExport));
    ASSERT_EQ(UBSE_OK, store.GetAddrExportItem("addr_invalid_expect", NODE_ONE, out));
    EXPECT_EQ(UBSE_MEM_EXPORT_RUNNING, out.state);

    // 4. Empty nodeId in export/import callbacks is rejected with UBSE_ERR_INVALID_ARG.
    invalidExport.req.exportNodeId.clear();
    EXPECT_EQ(UBSE_ERR_INVALID_ARG, GlobalMasterHandlerAddrBorrowExportCallback(invalidExport));
    dupImport.req.exportNodeId.clear();
    EXPECT_EQ(UBSE_ERR_INVALID_ARG, GlobalMasterHandlerAddrBorrowImportCallback(dupImport));
    store.Clear();
}

TEST_F(TestUbseMemControllerAddrApi, GlobalMasterAddrExportCallbackRejectsEmptyExportObmmInfoAndRollsBack)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    store.Clear();
    const std::string name = "addr_empty_export_obmm";

    auto summary = Item(name, 850, UBSE_MEM_EXPORT_RUNNING);
    store.PutNodeAddrExportItem(NODE_TWO, summary);
    store.PutNodeAddrImportItem(NODE_ONE, summary);
    auto exportObj = AddrExportObj(name, 850);
    exportObj.algoResult.exportNumaInfos.push_back(UbseMemDebtNumaInfo{.nodeId = NODE_TWO});

    MOCKER(GetCnaInfoWhenImportClos).expects(never());
    MOCKER(ForwardAddrImportObjToCascade).expects(never());
    MOCKER(&BuildOperationRespWhenFail).expects(once()).will(invoke(ExpectAddrBorrowFailure<false>));
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowImportObj>)
        .expects(once())
        .will(invoke(+[](SchedulerImpl*, UbseMemAddrBorrowImportObj& obj) -> uint32_t {
            EXPECT_EQ(UBSE_MEM_STATE_FAILED, obj.status.state);
            return UBSE_OK;
        }));
    MOCKER(ForwardAddrExportObjToCascade)
        .expects(once())
        .will(invoke(+[](const UbseMemAddrBorrowExportObj& obj) -> UbseResult {
            EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, obj.status.state);
            EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYED, obj.status.expectState);
            EXPECT_EQ(850U, obj.req.requestId);
            return UBSE_OK;
        }));

    EXPECT_EQ(UBSE_ERR_INTERNAL, GlobalMasterHandlerAddrBorrowExportCallback(exportObj));

    UbseGlobalLedgerSummaryItem out{};
    EXPECT_EQ(UBSE_ERR_NOT_EXIST, store.GetAddrImportItem(name, NODE_ONE, out));
    ASSERT_EQ(UBSE_OK, store.GetAddrExportItem(name, NODE_ONE, out));
    EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, out.state);
    EXPECT_TRUE(out.memids.empty());
    store.Clear();
}

TEST_F(TestUbseMemControllerAddrApi, UbseMemAddrBorrowClos_LockAndScheduleFailure)
{
    UbseMemAddrBorrowReq req{};
    req.name = "addr_clos_fail";
    req.importNodeId = NODE_ONE;
    req.exportNodeId = NODE_TWO;
    req.requestNodeId = NODE_TWO;
    req.requestId = 901;

    struct Row {
        const char* tag;
        bool lockOk;
        uint32_t expectedErr;
        const char* expectedMsg;
    };
    const Row rows[] = {
        {"lock failure", false, UBSE_ERR_INTERNAL, "node is online."},
        {"schedule failure", true, UBSE_ERR_ALLOCATE, "Failed to allocate"},
    };
    for (const auto& row : rows) {
        GlobalMockObject::verify();
        SCOPED_TRACE(row.tag);
        UbseGlobalLedgerSummaryStore::GetInstance().Clear();
        MOCKER(IsMemBorrowFeatureSupported).stubs().will(returnValue(true));
        MOCKER(WaitInitLedgerSuccess).stubs().will(returnValue(UBSE_OK));
        MOCKER(NodeControllerTryReadLock).expects(once()).will(returnValue(row.lockOk));
        if (row.lockOk) {
            MOCKER(NodeControllerReadUnLock).expects(once());
            MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowImportObj>)
                .expects(once())
                .will(returnValue(UBSE_ERROR));
        } else {
            MOCKER(NodeControllerReadUnLock).expects(never());
            MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowImportObj>).expects(never());
        }
        MOCKER(&BuildOperationRespWhenFail)
            .expects(once())
            .will(invoke(+[](UbseMemOperationResp& outResp, const std::string&, const std::string&, std::string errMsg,
                             uint32_t errorCode, MemOperationType) -> uint32_t {
                outResp.errMsg = errMsg;
                outResp.errorCode = errorCode;
                return errorCode;
            }));

        UbseMemOperationResp resp{};
        EXPECT_EQ(row.expectedErr, UbseMemAddrBorrowClos(req, resp));
        EXPECT_EQ(row.expectedErr, resp.errorCode);
        EXPECT_EQ(row.expectedMsg, resp.errMsg);
    }
}

TEST_F(TestUbseMemControllerAddrApi, UbseMemAddrBorrowClosSuccess)
{
    auto& store = UbseGlobalLedgerSummaryStore::GetInstance();
    store.Clear();
    UbseMemAddrBorrowReq req{};
    req.name = "addr_clos_borrow_success";
    req.importNodeId = NODE_ONE;
    req.exportNodeId = NODE_TWO;
    req.requestNodeId = NODE_TWO;
    req.requestId = 903;
    req.trustRingData.trustRingId = "ring-clos";
    req.trustRingData.reqSignedData = "clos-req-signature";

    MOCKER(IsMemBorrowFeatureSupported).stubs().will(returnValue(true));
    MOCKER(WaitInitLedgerSuccess).expects(once()).will(returnValue(UBSE_OK));
    MOCKER(NodeControllerTryReadLock).expects(once()).will(returnValue(true));
    MOCKER(NodeControllerReadUnLock).expects(once());
    MOCKER_CPP(&SchedulerImpl::MemoryObjChangeHandler<UbseMemAddrBorrowImportObj>)
        .expects(once())
        .will(invoke(+[](SchedulerImpl*, UbseMemAddrBorrowImportObj& obj) -> uint32_t {
            EXPECT_EQ("addr_clos_borrow_success", obj.req.name);
            EXPECT_EQ("ring-clos", obj.req.trustRingData.trustRingId);
            EXPECT_TRUE(obj.req.trustRingData.reqSignedData.empty());
            obj.algoResult.exportNumaInfos.emplace_back(
                UbseMemDebtNumaInfo{.nodeId = NODE_TWO, .socketId = 0, .numaId = 0, .size = 0});
            return UBSE_OK;
        }));
    MOCKER(ForwardAddrExportObjToCascade)
        .expects(once())
        .will(invoke(+[](const UbseMemAddrBorrowExportObj& obj) -> UbseResult {
            EXPECT_EQ("addr_clos_borrow_success", obj.req.name);
            EXPECT_EQ("ring-clos", obj.req.trustRingData.trustRingId);
            EXPECT_EQ("clos-req-signature", obj.req.trustRingData.reqSignedData);
            EXPECT_EQ(UBSE_MEM_EXPORT_RUNNING, obj.status.state);
            EXPECT_EQ(UBSE_MEM_EXPORT_SUCCESS, obj.status.expectState);
            return UBSE_OK;
        }));

    UbseMemOperationResp resp{};
    EXPECT_EQ(UBSE_OK, UbseMemAddrBorrowClos(req, resp));

    UbseGlobalLedgerSummaryItem out{};
    ASSERT_EQ(UBSE_OK, store.GetAddrExportItem(req.name, req.importNodeId, out));
    EXPECT_EQ(UBSE_MEM_EXPORT_RUNNING, out.state);
    ASSERT_EQ(UBSE_OK, store.GetAddrImportItem(req.name, req.importNodeId, out));
    EXPECT_EQ(UBSE_MEM_EXPORT_RUNNING, out.state);
    store.Clear();
}

TEST_F(TestUbseMemControllerAddrApi, DeleteAddrExport_SendsToReqExportNodeId)
{
    auto& exportMap = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>();
    MOCKER(SendObj<UbseMemAddrBorrowExportObj>)
        .expects(exactly(2))
        .will(
            invoke(+[](const std::string& nodeId, const UbseMemAddrBorrowExportObj& obj, bool isMaster) -> UbseResult {
                EXPECT_EQ(NODE_TWO, nodeId);
                EXPECT_TRUE(isMaster);
                EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, obj.status.state);
                EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYED, obj.status.expectState);
                return UBSE_OK;
            }));

    for (const bool withDiffNuma : {false, true}) {
        UbseMemAddrBorrowExportObj exportObj{};
        exportObj.req.name = withDiffNuma ? "addr_delete_diff_numa_node" : "addr_delete_empty_infos";
        exportObj.req.importNodeId = NODE_ONE;
        exportObj.req.exportNodeId = NODE_TWO;
        exportObj.status.state = UBSE_MEM_EXPORT_SUCCESS;
        if (withDiffNuma) {
            exportObj.algoResult.exportNumaInfos.push_back(
                UbseMemDebtNumaInfo{.nodeId = "3", .socketId = 0, .numaId = 0});
        }
        EXPECT_EQ(UBSE_OK, DeleteAddrExport(exportObj));
        const auto key = GenerateExportObjKey(exportObj.req.name, exportObj.req.importNodeId);
        auto stored = exportMap.GetResource(NODE_TWO, key);
        ASSERT_NE(nullptr, stored);
        EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, stored->status.state);
        if (withDiffNuma) {
            EXPECT_EQ(nullptr, exportMap.GetResource("3", key));
        }
    }
}

TEST_F(TestUbseMemControllerAddrApi, ClosCbHandler_ExecuteFailureReturnsErrorAndSyncFailed)
{
    auto executor = ubse::task_executor::UbseTaskExecutor::Create("ubseMemController", 1, 1);
    ASSERT_NE(executor, nullptr);
    MOCKER_CPP(&ubse::mem::util::GetExecutor).stubs().will(returnValue(executor));
    bool (ubse::task_executor::UbseTaskExecutor::*executeFn)(const std::function<void()>&) =
        &ubse::task_executor::UbseTaskExecutor::Execute;
    MOCKER(executeFn).expects(once()).will(returnValue(false));

    const UbseBaseMessagePtr req = new (std::nothrow) mem::controller::message::UbseMemAddrBorrowReqSimpo();
    const UbseMemCallbackMessagePtr rsp = new (std::nothrow) UbseMemCallbackMessage();
    ASSERT_NE(req, nullptr);
    ASSERT_NE(rsp, nullptr);

    ClosCbHandler<ubse::mem::traits::AddrClosBorrowGlobalMasterFlow> handler{};
    EXPECT_EQ(UBSE_ERROR, handler.Handle(req, rsp.Get(), nullptr));
    EXPECT_EQ(SYNC_FAILED, rsp->data);
}

TEST_F(TestUbseMemControllerAddrApi, AddrReqInvoke_ClosForwardRejectsInvalidRealRequestNodeId)
{
    MOCKER(SelectMemRequestRoute).stubs().will(returnValue(MemRequestRoute::FORWARD));
    MOCKER(CascadeMasterSendAddrBorrowReqToGlobalMaster).expects(never());
    MOCKER(CascadeMasterSendAddrReturnReqToGlobalMaster).expects(never());
    MOCKER(UbseMemAddrBorrow).expects(never());
    MOCKER(UbseMemAddrReturn).expects(never());

    UbseMemAddrBorrowReq borrowReq{};
    borrowReq.name = "addr_fwd_auth";
    borrowReq.importNodeId = NODE_ONE;
    borrowReq.exportNodeId = NODE_TWO;
    borrowReq.requestNodeId = NODE_TWO;
    borrowReq.requestId = 920;
    mem::controller::message::UbseMemAddrBorrowReqSimpo borrowSimpo{};
    borrowSimpo.SetUbseMesgInfo(borrowReq);

    UbseMemReturnReq returnReq{};
    returnReq.name = "addr_fwd_auth";
    returnReq.importNodeId = NODE_ONE;
    returnReq.requestNodeId = NODE_ONE;
    returnReq.requestId = 921;
    mem::controller::message::UbseMemReturnReqSimpo returnSimpo{};
    returnSimpo.SetUbseMemReturnReq(returnReq);

    // Empty realRequestNodeId is rejected without sending failure response or forwarding.
    MOCKER(&BuildOperationRespWhenFail).expects(never());
    ubse::mem::traits::adapter::AddrBorrowReqInvoke(borrowSimpo, "");
    ubse::mem::traits::adapter::AddrReturnReqInvoke(returnSimpo, "");
    GlobalMockObject::verify();

    // Mismatched realRequestNodeId replies with UBSE_ERR_INVALID_ARG / UBSE_ERR_AUTH_FAILED without forwarding.
    MOCKER(SelectMemRequestRoute).stubs().will(returnValue(MemRequestRoute::FORWARD));
    MOCKER(CascadeMasterSendAddrBorrowReqToGlobalMaster).expects(never());
    MOCKER(CascadeMasterSendAddrReturnReqToGlobalMaster).expects(never());
    MOCKER(&BuildOperationRespWhenFail)
        .expects(exactly(2))
        .will(invoke(+[](UbseMemOperationResp&, const std::string&, const std::string& requestNodeId, std::string,
                         uint32_t errorCode, MemOperationType type) -> uint32_t {
            EXPECT_EQ("attacker", requestNodeId);
            if (type == MemOperationType::ADDR_BORROW) {
                EXPECT_EQ(UBSE_ERR_INVALID_ARG, errorCode);
            } else {
                EXPECT_EQ(MemOperationType::ADDR_RETURN, type);
                EXPECT_EQ(UBSE_ERR_AUTH_FAILED, errorCode);
            }
            return errorCode;
        }));
    ubse::mem::traits::adapter::AddrBorrowReqInvoke(borrowSimpo, "attacker");
    ubse::mem::traits::adapter::AddrReturnReqInvoke(returnSimpo, "attacker");
}

TEST_F(TestUbseMemControllerAddrApi, CascadeMasterHandlerGlobalAddrExportObj_InFlightGuards)
{
    auto& exportMap = UbseMemDebtLedger::GetInstance().GetDebtMap<UbseMemAddrBorrowExportObj>();
    auto obj = AddrExportObj("addr_inflight_guard", 930);
    const auto key = GenerateExportObjKey(obj.req.name, obj.req.importNodeId);

    // 1. Same-requestId borrow while RUNNING is idempotent without re-sending or removing ledger.
    obj.status.state = UBSE_MEM_EXPORT_RUNNING;
    obj.status.expectState = UBSE_MEM_EXPORT_SUCCESS;
    exportMap.PutResource(NODE_TWO, key, obj);
    MOCKER(SendObj<UbseMemAddrBorrowExportObj>).expects(never());
    MOCKER(ForwardAddrExportCallbackToGlobal).expects(never());
    EXPECT_EQ(UBSE_OK, CascadeMasterHandlerGlobalAddrExportObj(obj));
    auto stored = exportMap.GetResource(NODE_TWO, key);
    ASSERT_NE(nullptr, stored);
    EXPECT_EQ(UBSE_MEM_EXPORT_RUNNING, stored->status.state);
    GlobalMockObject::verify();

    // 2. Delete SendObj failure while already DESTROYING preserves original DESTROYING object intact.
    obj.status.state = UBSE_MEM_EXPORT_DESTROYING;
    obj.status.expectState = UBSE_MEM_EXPORT_DESTROYED;
    exportMap.PutResource(NODE_TWO, key, obj);
    auto retryDelete = obj;
    retryDelete.req.requestId = 931;
    MOCKER(SendObj<UbseMemAddrBorrowExportObj>).expects(once()).will(returnValue(UBSE_ERROR));
    MOCKER(ForwardAddrExportCallbackToGlobal).expects(once()).will(returnValue(UBSE_OK));
    EXPECT_EQ(UBSE_OK, CascadeMasterHandlerGlobalAddrExportObj(retryDelete));
    stored = exportMap.GetResource(NODE_TWO, key);
    ASSERT_NE(nullptr, stored);
    EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYING, stored->status.state);
    EXPECT_EQ(UBSE_MEM_EXPORT_DESTROYED, stored->status.expectState);
    EXPECT_EQ(930U, stored->req.requestId);
}
} // namespace ubse::mem_controller::addr::ut
