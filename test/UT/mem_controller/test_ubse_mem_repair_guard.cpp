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

#include "test_ubse_mem_repair_guard.h"

#include <atomic>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include <mockcpp/mockcpp.hpp>

#include "ubse_base_message.h"
#include "ubse_com_base.h"
#include "ubse_com_module.h"
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_mem_controller_helper.h"
#include "ubse_mem_controller_msg.h"
#include "ubse_mem_repair_guard.h"
#include "ubse_node_controller.h"
#include "ubse_node_controller_util.h"
#include "ubse_serial_util.h"
#include "message/ubse_mem_borrow_simpo.h"
#include "message/ubse_mem_cabinet_ledger_serial.h"
#include "message/ubse_mem_controller_def_simpo.h"

namespace ubse::mem_controller::ut {
// 不整体 using mmi 命名空间：mmi::ubse::nodeController::UbseNodeInfo 与 nodeController::ubse::nodeController::UbseNodeInfo 同名会二义
using ubse::adapter_plugins::mmi::UbseMemFdBorrowExportObj;
using ubse::adapter_plugins::mmi::UbseMemFdBorrowImportObj;
using namespace ubse::com;
using namespace ubse::context;
using namespace ubse::mem::controller;
using namespace ubse::mem::controller::message;
using namespace ubse::mem::serial;
using namespace ubse::message;
using namespace ubse::nodeController;
using namespace ubse::serial;
using ubse::mem::def::UbseMemDebtQueryRequest;

namespace {
std::atomic<int> g_rpcSendCount{0};

// 二次确认/CLOS 点查的 RpcSend 实例化版本（与生产代码调用点一致）
const auto g_pointQueryRpcSend = &UbseComModule::RpcSend<UbseMemDebtQueryRequestSimpoPtr, UbseBaseMessagePtr>;
// 0x0019 失效转发的 RpcSend 实例化版本
const auto g_invalRpcSend = &UbseComModule::RpcSend<UbseComBaseBufferMessagePtr, UbseComBaseBufferMessagePtr>;

void MockServingMasterRole()
{
    MOCKER(ubse::nodeController::IsCabinetMaster).stubs().will(returnValue(true));
    MOCKER(ubse::nodeController::IsPdMaster).stubs().will(returnValue(false));
}

ubse::nodeController::UbseNodeInfo StubPeerNodeNormal(UbseNodeController*, const std::string& nodeId)
{
    ubse::nodeController::UbseNodeInfo info{};
    info.nodeId = nodeId;
    info.clusterState = ubse::nodeController::UbseNodeClusterState::UBSE_NODE_WORKING;
    return info;
}

ubse::nodeController::UbseNodeInfo StubPeerNodeFault(UbseNodeController*, const std::string& nodeId)
{
    ubse::nodeController::UbseNodeInfo info{};
    info.nodeId = nodeId;
    info.clusterState = ubse::nodeController::UbseNodeClusterState::UBSE_NODE_FAULT;
    return info;
}

// 柜主归属：nodeB* -> masterB，nodeC* -> masterC，其余查不到
UbseResult StubMasterOfNode(const std::string& nodeId, std::string& master)
{
    if (nodeId.rfind("nodeB", 0) == 0) {
        master = "masterB";
        return UBSE_OK;
    }
    if (nodeId.rfind("nodeC", 0) == 0) {
        master = "masterC";
        return UBSE_OK;
    }
    return UBSE_ERROR;
}

// 二次确认公共依赖：对端节点正常 + 柜主可查 + com 模块可用
void MockConfirmCommon()
{
    MOCKER(&UbseNodeController::GetNodeById).stubs().will(invoke(StubPeerNodeNormal));
    MOCKER(ubse::mem::controller::UbseGetCascadeMasterNodeIdByAgentNodeId).stubs().will(invoke(StubMasterOfNode));
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(std::make_shared<UbseComModule>()));
}

void BuildPointQueryReq(const std::string& name, const std::string& importNode, const std::string& exportNode,
                        std::vector<uint8_t>& storage)
{
    UbseMemDebtQueryRequest request{};
    request.name = name;
    request.importNodeId = importNode;
    request.exportNodeId = exportNode;
    UbseMemDebtQueryRequestSimpo simpo;
    simpo.SetUbseMemDebtQueryRequest(request);
    ASSERT_EQ(simpo.Serialize(), UBSE_OK);
    const uint32_t len = static_cast<uint32_t>(simpo.SerializedDataSize());
    const auto* data = simpo.SerializedData();
    storage.assign(data, data + len);
}

void BuildInvalidateReq(const std::vector<UbseCabinetInvalidateItem>& items, std::vector<uint8_t>& storage)
{
    UbseCabinetInvalidateForwardReq request{};
    request.requesterMasterNodeId = "masterA";
    request.items = items;
    UbseSerialization out;
    UbseCabinetInvalidateForwardReqSerialization(out, request);
    const auto* data = out.GetBuffer(false);
    storage.assign(data, data + out.GetLength());
}

bool ParseInvalidateResp(const UbseByteBuffer& resp, UbseCabinetInvalidateForwardResp& result)
{
    if (resp.data == nullptr || resp.len == 0) {
        return false;
    }
    UbseDeSerialization in(resp.data, static_cast<uint32_t>(resp.len));
    return UbseCabinetInvalidateForwardRespDeserialization(in, result);
}

void FreeRespBuffer(UbseByteBuffer& resp)
{
    if (resp.freeFunc != nullptr && resp.data != nullptr) {
        resp.freeFunc(resp.data);
    }
    resp = {nullptr, 0, nullptr};
}

// 点查成功：对端 FD 导入记录仍存在（非终态），应判 ALIVE
UbseResult StubPointQueryAliveImport(UbseComModule*, const SendParam&, UbseMemDebtQueryRequestSimpoPtr&,
                                     UbseBaseMessagePtr& resp, bool)
{
    auto* simpo = static_cast<ubse::simpo::util::UbseAutoSimpo<UbseMemFdBorrowImportObj>*>(resp.Get());
    if (simpo == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    UbseMemFdBorrowImportObj obj{};
    obj.req.name = "debt-alive";
    obj.status.state = ubse::adapter_plugins::mmi::UBSE_MEM_STATE_SUCCEEDED;
    simpo->SetUbseMesgInfo(obj);
    return UBSE_OK;
}

// 点查成功：对端 FD 导入记录已终态销毁，应判 MISSING
UbseResult StubPointQueryDestroyedImport(UbseComModule*, const SendParam&, UbseMemDebtQueryRequestSimpoPtr&,
                                         UbseBaseMessagePtr& resp, bool)
{
    auto* simpo = static_cast<ubse::simpo::util::UbseAutoSimpo<UbseMemFdBorrowImportObj>*>(resp.Get());
    if (simpo == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    UbseMemFdBorrowImportObj obj{};
    obj.req.name = "debt-gone";
    obj.status.state = ubse::adapter_plugins::mmi::UBSE_MEM_IMPORT_DESTROYED;
    simpo->SetUbseMesgInfo(obj);
    return UBSE_OK;
}

// 点查成功：对端 FD 导出记录仍存在（非终态），应判 ALIVE
UbseResult StubPointQueryAliveExport(UbseComModule*, const SendParam&, UbseMemDebtQueryRequestSimpoPtr&,
                                     UbseBaseMessagePtr& resp, bool)
{
    auto* simpo = static_cast<ubse::simpo::util::UbseAutoSimpo<UbseMemFdBorrowExportObj>*>(resp.Get());
    if (simpo == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    UbseMemFdBorrowExportObj obj{};
    obj.req.name = "debt-alive";
    obj.status.state = ubse::adapter_plugins::mmi::UBSE_MEM_STATE_SUCCEEDED;
    simpo->SetUbseMesgInfo(obj);
    return UBSE_OK;
}

// 0x0019 转发成功：回填 failCount=0 的正常应答，并统计 RPC 次数验证合并
UbseResult StubInvalRpcSendOk(UbseComModule*, const SendParam&, UbseComBaseBufferMessagePtr&,
                              UbseComBaseBufferMessagePtr& resp, bool)
{
    ++g_rpcSendCount;
    UbseCabinetInvalidateForwardResp reply{};
    reply.ret = UBSE_OK;
    reply.failCount = 0;
    UbseSerialization out;
    UbseCabinetInvalidateForwardRespSerialization(out, reply);
    const uint32_t len = static_cast<uint32_t>(out.GetLength());
    auto* data = new (std::nothrow) uint8_t[len];
    if (data == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    std::memcpy(data, out.GetBuffer(false), len);
    resp = new (std::nothrow) UbseComBaseBufferMessage(data, len);
    if (resp.Get() == nullptr) {
        delete[] data;
        return UBSE_ERROR_NULLPTR;
    }
    resp->SetIsNeedFreeData(true);
    return UBSE_OK;
}

// 0x0019 转发成功但应答方整包未处理：ret 非 OK 且 failCount=0，请求方应按全失败上报
UbseResult StubInvalRpcSendPeerReject(UbseComModule*, const SendParam&, UbseComBaseBufferMessagePtr&,
                                      UbseComBaseBufferMessagePtr& resp, bool)
{
    ++g_rpcSendCount;
    UbseCabinetInvalidateForwardResp reply{};
    reply.ret = UBSE_ERROR;
    reply.failCount = 0;
    UbseSerialization out;
    UbseCabinetInvalidateForwardRespSerialization(out, reply);
    const uint32_t len = static_cast<uint32_t>(out.GetLength());
    auto* data = new (std::nothrow) uint8_t[len];
    if (data == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    std::memcpy(data, out.GetBuffer(false), len);
    resp = new (std::nothrow) UbseComBaseBufferMessage(data, len);
    if (resp.Get() == nullptr) {
        delete[] data;
        return UBSE_ERROR_NULLPTR;
    }
    resp->SetIsNeedFreeData(true);
    return UBSE_OK;
}

// 0x0019 转发成功但回包为垃圾数据：应答侧反序列化失败
UbseResult StubInvalRpcSendGarbage(UbseComModule*, const SendParam&, UbseComBaseBufferMessagePtr&,
                                   UbseComBaseBufferMessagePtr& resp, bool)
{
    ++g_rpcSendCount;
    auto* data = new (std::nothrow) uint8_t[8];
    if (data == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    std::memset(data, 0xFF, 8);
    resp = new (std::nothrow) UbseComBaseBufferMessage(data, 8);
    if (resp.Get() == nullptr) {
        delete[] data;
        return UBSE_ERROR_NULLPTR;
    }
    resp->SetIsNeedFreeData(true);
    return UBSE_OK;
}
} // namespace

void TestUbseMemRepairGuard::SetUp()
{
    Test::SetUp();
    g_rpcSendCount.store(0);
}

void TestUbseMemRepairGuard::TearDown()
{
    GlobalMockObject::verify();
    Test::TearDown();
}

// ---------------- CrossCabinetQueryForwardHandler（0x001B~0x0020 跨柜点查转发应答） ----------------

// 空请求：直接失败，resp 置空
TEST_F(TestUbseMemRepairGuard, PointForward_EmptyRequest_ReturnError)
{
    MockServingMasterRole();
    UbseByteBuffer req{nullptr, 0, nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    const auto opCode = static_cast<uint16_t>(UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_FD_EXPORT);
    EXPECT_NE(CrossCabinetQueryForwardHandler(opCode, req, resp), UBSE_OK);
    EXPECT_EQ(resp.data, nullptr);
}

// 非柜主不应答
TEST_F(TestUbseMemRepairGuard, PointForward_NotCabinetMaster_ReturnError)
{
    MOCKER(ubse::nodeController::IsCabinetMaster).stubs().will(returnValue(false));
    MOCKER(ubse::nodeController::IsPdMaster).stubs().will(returnValue(false));
    std::vector<uint8_t> reqData;
    BuildPointQueryReq("debt1", "nodeB1", "nodeA1", reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    const auto opCode = static_cast<uint16_t>(UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_FD_EXPORT);
    EXPECT_NE(CrossCabinetQueryForwardHandler(opCode, req, resp), UBSE_OK);
}

// 全局主兼任管理组主(DetectClosRole角色互斥, 不命中前两者), 应正常应答跨柜请求
TEST_F(TestUbseMemRepairGuard, PointForward_GlobalMasterMasterRole_Respond)
{
    MOCKER(ubse::nodeController::IsCabinetMaster).stubs().will(returnValue(false));
    MOCKER(ubse::nodeController::IsPdMaster).stubs().will(returnValue(false));
    MOCKER(ubse::nodeController::IsGlobalMaster).stubs().will(returnValue(true));
    MOCKER(ubse::mem::controller::QueryFdExport).stubs().will(returnValue(UBSE_OK));
    std::vector<uint8_t> reqData;
    BuildPointQueryReq("debt1", "nodeB1", "nodeA1", reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    const auto opCode = static_cast<uint16_t>(UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_FD_EXPORT);
    EXPECT_EQ(CrossCabinetQueryForwardHandler(opCode, req, resp), UBSE_OK);
}

// 非法报文：反序列化失败
TEST_F(TestUbseMemRepairGuard, PointForward_DeserializeFail_ReturnError)
{
    MockServingMasterRole();
    std::vector<uint8_t> garbage(16, 0xFF);
    UbseByteBuffer req{garbage.data(), static_cast<common_len>(garbage.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    const auto opCode = static_cast<uint16_t>(UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_FD_EXPORT);
    EXPECT_NE(CrossCabinetQueryForwardHandler(opCode, req, resp), UBSE_OK);
}

// 未知 OpCode：不进入任何直发通道
TEST_F(TestUbseMemRepairGuard, PointForward_UnknownOpcode_ReturnError)
{
    MockServingMasterRole();
    std::vector<uint8_t> reqData;
    BuildPointQueryReq("debt1", "nodeB1", "nodeA1", reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    EXPECT_NE(CrossCabinetQueryForwardHandler(static_cast<uint16_t>(0x0099), req, resp), UBSE_OK);
}

// 六个 CLOS 变体：柜内现拉后原样回包，全部成功
TEST_F(TestUbseMemRepairGuard, PointForward_AllSixVariants_Success)
{
    MockServingMasterRole();
    MOCKER(ubse::mem::controller::QueryFdExport).stubs().will(returnValue(UBSE_OK));
    MOCKER(ubse::mem::controller::QueryFdImport).stubs().will(returnValue(UBSE_OK));
    MOCKER(ubse::mem::controller::QueryNumaExport).stubs().will(returnValue(UBSE_OK));
    MOCKER(ubse::mem::controller::QueryNumaImport).stubs().will(returnValue(UBSE_OK));
    MOCKER(ubse::mem::controller::QueryAddrExport).stubs().will(returnValue(UBSE_OK));
    MOCKER(ubse::mem::controller::QueryAddrImport).stubs().will(returnValue(UBSE_OK));
    std::vector<uint8_t> reqData;
    BuildPointQueryReq("debt1", "nodeB1", "nodeA1", reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    const uint16_t opCodes[] = {static_cast<uint16_t>(UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_FD_EXPORT),
                                static_cast<uint16_t>(UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_FD_IMPORT),
                                static_cast<uint16_t>(UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_NUMA_EXPORT),
                                static_cast<uint16_t>(UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_NUMA_IMPORT),
                                static_cast<uint16_t>(UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_ADDR_EXPORT),
                                static_cast<uint16_t>(UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_ADDR_IMPORT)};
    for (const auto opCode : opCodes) {
        UbseByteBuffer resp{nullptr, 0, nullptr};
        EXPECT_EQ(CrossCabinetQueryForwardHandler(opCode, req, resp), UBSE_OK);
        EXPECT_NE(resp.data, nullptr);
        EXPECT_GT(resp.len, 0);
        FreeRespBuffer(resp);
    }
}

// 现拉失败：错误码原样透传
TEST_F(TestUbseMemRepairGuard, PointForward_QueryFail_PassthroughError)
{
    MockServingMasterRole();
    MOCKER(ubse::mem::controller::QueryFdExport).stubs().will(returnValue(UBSE_ERROR));
    std::vector<uint8_t> reqData;
    BuildPointQueryReq("debt1", "nodeB1", "nodeA1", reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    const auto opCode = static_cast<uint16_t>(UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_FD_EXPORT);
    EXPECT_EQ(CrossCabinetQueryForwardHandler(opCode, req, resp), UBSE_ERROR);
}

// ---------------- CabinetInvalidateForwardHandler（0x0019 跨柜失效转发应答） ----------------

// 空请求：整体失败，无失效条目
TEST_F(TestUbseMemRepairGuard, InvalidateForward_EmptyRequest_ReturnError)
{
    UbseByteBuffer req{nullptr, 0, nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    ASSERT_EQ(CabinetInvalidateForwardHandler(req, resp), UBSE_OK);
    UbseCabinetInvalidateForwardResp result{};
    ASSERT_TRUE(ParseInvalidateResp(resp, result));
    EXPECT_NE(result.ret, UBSE_OK);
    EXPECT_EQ(result.failCount, 0);
    FreeRespBuffer(resp);
}

// 非法报文：反序列化失败
TEST_F(TestUbseMemRepairGuard, InvalidateForward_DeserializeFail_ReturnError)
{
    std::vector<uint8_t> garbage(16, 0xFF);
    UbseByteBuffer req{garbage.data(), static_cast<common_len>(garbage.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    ASSERT_EQ(CabinetInvalidateForwardHandler(req, resp), UBSE_OK);
    UbseCabinetInvalidateForwardResp result{};
    ASSERT_TRUE(ParseInvalidateResp(resp, result));
    EXPECT_NE(result.ret, UBSE_OK);
    FreeRespBuffer(resp);
}

// 非柜主不应答：全部条目计入失败
TEST_F(TestUbseMemRepairGuard, InvalidateForward_NotCabinetMaster_AllFail)
{
    MOCKER(ubse::nodeController::IsCabinetMaster).stubs().will(returnValue(false));
    MOCKER(ubse::nodeController::IsPdMaster).stubs().will(returnValue(false));
    std::vector<UbseCabinetInvalidateItem> items(2);
    std::vector<uint8_t> reqData;
    BuildInvalidateReq(items, reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    ASSERT_EQ(CabinetInvalidateForwardHandler(req, resp), UBSE_OK);
    UbseCabinetInvalidateForwardResp result{};
    ASSERT_TRUE(ParseInvalidateResp(resp, result));
    EXPECT_NE(result.ret, UBSE_OK);
    EXPECT_EQ(result.failCount, 2);
    FreeRespBuffer(resp);
}

// 全部转发成功
TEST_F(TestUbseMemRepairGuard, InvalidateForward_AllSuccess)
{
    MockServingMasterRole();
    MOCKER(ubse::mem::controller::SendInvalidateSingleImportDebtRpc).stubs().will(returnValue(UBSE_OK));
    std::vector<UbseCabinetInvalidateItem> items(2);
    items[0].nodeId = "nodeB1";
    items[0].debtName = "debt1";
    items[1].nodeId = "nodeB2";
    items[1].debtName = "debt2";
    std::vector<uint8_t> reqData;
    BuildInvalidateReq(items, reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    ASSERT_EQ(CabinetInvalidateForwardHandler(req, resp), UBSE_OK);
    UbseCabinetInvalidateForwardResp result{};
    ASSERT_TRUE(ParseInvalidateResp(resp, result));
    EXPECT_EQ(result.ret, UBSE_OK);
    EXPECT_EQ(result.failCount, 0);
    FreeRespBuffer(resp);
}

// 部分失败：failCount 精确统计，整体不算失败
TEST_F(TestUbseMemRepairGuard, InvalidateForward_PartialFail)
{
    MockServingMasterRole();
    MOCKER(ubse::mem::controller::SendInvalidateSingleImportDebtRpc)
        .stubs()
        .will(returnValue(UBSE_OK))
        .then(returnValue(UBSE_ERROR))
        .then(returnValue(UBSE_OK));
    std::vector<UbseCabinetInvalidateItem> items(3);
    items[0].nodeId = "nodeB1";
    items[0].debtName = "debt1";
    items[1].nodeId = "nodeB2";
    items[1].debtName = "debt2";
    items[2].nodeId = "nodeB3";
    items[2].debtName = "debt3";
    std::vector<uint8_t> reqData;
    BuildInvalidateReq(items, reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    ASSERT_EQ(CabinetInvalidateForwardHandler(req, resp), UBSE_OK);
    UbseCabinetInvalidateForwardResp result{};
    ASSERT_TRUE(ParseInvalidateResp(resp, result));
    EXPECT_EQ(result.ret, UBSE_OK);
    EXPECT_EQ(result.failCount, 1);
    FreeRespBuffer(resp);
}

// 全部失败：整体失败
TEST_F(TestUbseMemRepairGuard, InvalidateForward_AllFail_ReturnError)
{
    MockServingMasterRole();
    MOCKER(ubse::mem::controller::SendInvalidateSingleImportDebtRpc).stubs().will(returnValue(UBSE_ERROR));
    std::vector<UbseCabinetInvalidateItem> items(2);
    std::vector<uint8_t> reqData;
    BuildInvalidateReq(items, reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    ASSERT_EQ(CabinetInvalidateForwardHandler(req, resp), UBSE_OK);
    UbseCabinetInvalidateForwardResp result{};
    ASSERT_TRUE(ParseInvalidateResp(resp, result));
    EXPECT_NE(result.ret, UBSE_OK);
    EXPECT_EQ(result.failCount, 2);
    FreeRespBuffer(resp);
}

// 非法条目（nodeId/debtName 为空）：不发起 RPC，直接计入 failCount
TEST_F(TestUbseMemRepairGuard, InvalidateForward_InvalidItems_CountedAsFail)
{
    MockServingMasterRole();
    // 若被误调用返回 OK，failCount 断言将失败
    MOCKER(ubse::mem::controller::SendInvalidateSingleImportDebtRpc).stubs().will(returnValue(UBSE_OK));
    std::vector<UbseCabinetInvalidateItem> items(2);
    items[0].nodeId = "";   // nodeId 为空
    items[1].debtName = ""; // debtName 为空
    std::vector<uint8_t> reqData;
    BuildInvalidateReq(items, reqData);
    UbseByteBuffer req{reqData.data(), static_cast<common_len>(reqData.size()), nullptr};
    UbseByteBuffer resp{nullptr, 0, nullptr};
    ASSERT_EQ(CabinetInvalidateForwardHandler(req, resp), UBSE_OK);
    UbseCabinetInvalidateForwardResp result{};
    ASSERT_TRUE(ParseInvalidateResp(resp, result));
    EXPECT_NE(result.ret, UBSE_OK);
    EXPECT_EQ(result.failCount, 2);
    FreeRespBuffer(resp);
}

// ---------------- ConfirmBeforeDestructiveRepair（破坏性修复前跨柜二次确认决策表） ----------------

namespace {
UbseMemDebtQueryRequest BuildConfirmRequest(const std::string& importNode, const std::string& exportNode)
{
    UbseMemDebtQueryRequest request{};
    request.name = "debt1";
    request.importNodeId = importNode;
    request.exportNodeId = exportNode;
    return request;
}
} // namespace

// 对端节点号缺失：保守失败
TEST_F(TestUbseMemRepairGuard, Confirm_EmptyPeerImport_Failed)
{
    const auto request = BuildConfirmRequest("", "nodeA1");
    EXPECT_EQ(
        ConfirmBeforeDestructiveRepair(UbseMemBorrowType::FD_BORROW, UbseRepairQuerySide::QUERY_PEER_IMPORT, request),
        UbseRepairConfirmResult::CONFIRM_FAILED);
}

// 导出方向对端节点号缺失：保守失败
TEST_F(TestUbseMemRepairGuard, Confirm_EmptyPeerExport_Failed)
{
    const auto request = BuildConfirmRequest("nodeB1", "");
    EXPECT_EQ(
        ConfirmBeforeDestructiveRepair(UbseMemBorrowType::FD_BORROW, UbseRepairQuerySide::QUERY_PEER_EXPORT, request),
        UbseRepairConfirmResult::CONFIRM_FAILED);
}

// 对端节点确认 FAULT：直接判 FAULT，不再点查
TEST_F(TestUbseMemRepairGuard, Confirm_PeerFault_ConfirmFault)
{
    MOCKER(&UbseNodeController::GetNodeById).stubs().will(invoke(StubPeerNodeFault));
    const auto request = BuildConfirmRequest("nodeB1", "nodeA1");
    EXPECT_EQ(
        ConfirmBeforeDestructiveRepair(UbseMemBorrowType::FD_BORROW, UbseRepairQuerySide::QUERY_PEER_IMPORT, request),
        UbseRepairConfirmResult::CONFIRM_FAULT);
}

// 对端节点不在中心视图：不视作确认故障，继续走点查
TEST_F(TestUbseMemRepairGuard, Confirm_PeerNotInview_ContinueQuery)
{
    MOCKER(&UbseNodeController::GetNodeById).stubs().will(invoke(StubPeerNodeNormal));
    // 柜主查不到 -> FAILED，可证明走到了点查准备阶段
    MOCKER(ubse::mem::controller::UbseGetCascadeMasterNodeIdByAgentNodeId).stubs().will(returnValue(UBSE_ERROR));
    const auto request = BuildConfirmRequest("nodeX9", "nodeA1");
    EXPECT_EQ(
        ConfirmBeforeDestructiveRepair(UbseMemBorrowType::FD_BORROW, UbseRepairQuerySide::QUERY_PEER_IMPORT, request),
        UbseRepairConfirmResult::CONFIRM_FAILED);
}

// 对端柜主不可达：保守失败
TEST_F(TestUbseMemRepairGuard, Confirm_MasterNotFound_Failed)
{
    MockConfirmCommon();
    MOCKER(ubse::mem::controller::UbseGetCascadeMasterNodeIdByAgentNodeId).stubs().will(returnValue(UBSE_ERROR));
    const auto request = BuildConfirmRequest("nodeD1", "nodeA1"); // nodeD1 在 StubMasterOfNode 中查不到
    EXPECT_EQ(
        ConfirmBeforeDestructiveRepair(UbseMemBorrowType::FD_BORROW, UbseRepairQuerySide::QUERY_PEER_IMPORT, request),
        UbseRepairConfirmResult::CONFIRM_FAILED);
}

// com 模块缺失：保守失败
TEST_F(TestUbseMemRepairGuard, Confirm_ComModuleNull_Failed)
{
    MOCKER(&UbseNodeController::GetNodeById).stubs().will(invoke(StubPeerNodeNormal));
    MOCKER(ubse::mem::controller::UbseGetCascadeMasterNodeIdByAgentNodeId).stubs().will(invoke(StubMasterOfNode));
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(std::shared_ptr<UbseComModule>()));
    const auto request = BuildConfirmRequest("nodeB1", "nodeA1");
    EXPECT_EQ(
        ConfirmBeforeDestructiveRepair(UbseMemBorrowType::FD_BORROW, UbseRepairQuerySide::QUERY_PEER_IMPORT, request),
        UbseRepairConfirmResult::CONFIRM_FAILED);
}

// 点查 RPC 失败：保守失败，不设重试
TEST_F(TestUbseMemRepairGuard, Confirm_PointQuerySendFail_Failed)
{
    MockConfirmCommon();
    MOCKER(g_pointQueryRpcSend).stubs().will(returnValue(UBSE_ERROR));
    const auto request = BuildConfirmRequest("nodeB1", "nodeA1");
    EXPECT_EQ(
        ConfirmBeforeDestructiveRepair(UbseMemBorrowType::FD_BORROW, UbseRepairQuerySide::QUERY_PEER_IMPORT, request),
        UbseRepairConfirmResult::CONFIRM_FAILED);
}

// 点查成功但记录名为空：按点查协议"空对象=记录不存在"，确认不存在即放行破坏性动作(孤儿清理)
TEST_F(TestUbseMemRepairGuard, Confirm_RecordNameEmpty_Missing)
{
    MockConfirmCommon();
    // 回包 simpo 未填充，对端记录为默认空值
    MOCKER(g_pointQueryRpcSend).stubs().will(returnValue(UBSE_OK));
    const auto request = BuildConfirmRequest("nodeB1", "nodeA1");
    EXPECT_EQ(
        ConfirmBeforeDestructiveRepair(UbseMemBorrowType::FD_BORROW, UbseRepairQuerySide::QUERY_PEER_IMPORT, request),
        UbseRepairConfirmResult::CONFIRM_MISSING);
}

// 点查成功且记录终态销毁：确认不存在，可执行
TEST_F(TestUbseMemRepairGuard, Confirm_RecordDestroyed_Missing)
{
    MockConfirmCommon();
    MOCKER(g_pointQueryRpcSend).stubs().will(invoke(StubPointQueryDestroyedImport));
    const auto request = BuildConfirmRequest("nodeB1", "nodeA1");
    EXPECT_EQ(
        ConfirmBeforeDestructiveRepair(UbseMemBorrowType::FD_BORROW, UbseRepairQuerySide::QUERY_PEER_IMPORT, request),
        UbseRepairConfirmResult::CONFIRM_MISSING);
}

// 点查成功且记录仍在（导入方向）：放弃破坏性动作
TEST_F(TestUbseMemRepairGuard, Confirm_RecordAliveImport_Alive)
{
    MockConfirmCommon();
    MOCKER(g_pointQueryRpcSend).stubs().will(invoke(StubPointQueryAliveImport));
    const auto request = BuildConfirmRequest("nodeB1", "nodeA1");
    EXPECT_EQ(
        ConfirmBeforeDestructiveRepair(UbseMemBorrowType::FD_BORROW, UbseRepairQuerySide::QUERY_PEER_IMPORT, request),
        UbseRepairConfirmResult::CONFIRM_ALIVE);
}

// 点查成功且记录仍在（导出方向）：放弃破坏性动作
TEST_F(TestUbseMemRepairGuard, Confirm_RecordAliveExport_Alive)
{
    MockConfirmCommon();
    MOCKER(g_pointQueryRpcSend).stubs().will(invoke(StubPointQueryAliveExport));
    // 导出方向取 exportNodeId 作为点查对端，须落在可查到柜主的节点
    const auto request = BuildConfirmRequest("nodeA1", "nodeB1");
    EXPECT_EQ(
        ConfirmBeforeDestructiveRepair(UbseMemBorrowType::FD_BORROW, UbseRepairQuerySide::QUERY_PEER_EXPORT, request),
        UbseRepairConfirmResult::CONFIRM_ALIVE);
}

// 不支持的借用类型：保守失败
TEST_F(TestUbseMemRepairGuard, Confirm_UnsupportedBorrowType_Failed)
{
    MockConfirmCommon();
    const auto request = BuildConfirmRequest("nodeB1", "nodeA1");
    const auto unsupported = static_cast<UbseMemBorrowType>(0xFF);
    EXPECT_EQ(ConfirmBeforeDestructiveRepair(unsupported, UbseRepairQuerySide::QUERY_PEER_IMPORT, request),
              UbseRepairConfirmResult::CONFIRM_FAILED);
}

// ---------------- ForwardCrossCabinetInvalidate（0x0019 请求方合并转发） ----------------

// 空列表：无事可做直接成功
TEST_F(TestUbseMemRepairGuard, ForwardInvalidate_EmptyItems_Ok)
{
    uint32_t failCount = 1;
    EXPECT_EQ(ForwardCrossCabinetInvalidate({}, failCount), UBSE_OK);
    EXPECT_EQ(failCount, 0);
}

// 非法条目：不查柜主、不发 RPC，直接计入失败
TEST_F(TestUbseMemRepairGuard, ForwardInvalidate_InvalidItems_Fail)
{
    MOCKER(ubse::mem::controller::UbseGetCascadeMasterNodeIdByAgentNodeId).stubs().will(invoke(StubMasterOfNode));
    std::vector<UbseCabinetInvalidateItem> items(2);
    items[0].nodeId = "";
    items[1].debtName = "";
    uint32_t failCount = 0;
    EXPECT_NE(ForwardCrossCabinetInvalidate(items, failCount), UBSE_OK);
    EXPECT_EQ(failCount, 2);
}

// 柜主归属查不到：计入失败，不中断其余条目
TEST_F(TestUbseMemRepairGuard, ForwardInvalidate_MasterNotFound_Fail)
{
    MOCKER(ubse::mem::controller::UbseGetCascadeMasterNodeIdByAgentNodeId).stubs().will(returnValue(UBSE_ERROR));
    std::vector<UbseCabinetInvalidateItem> items(1);
    items[0].nodeId = "nodeB1";
    items[0].debtName = "debt1";
    uint32_t failCount = 0;
    EXPECT_NE(ForwardCrossCabinetInvalidate(items, failCount), UBSE_OK);
    EXPECT_EQ(failCount, 1);
}

// 同一柜主的多条失效通知合并为一次 0x0019 转发
TEST_F(TestUbseMemRepairGuard, ForwardInvalidate_SameMaster_MergedToOneRpc)
{
    MOCKER(&UbseNodeController::GetCurrentNodeId).stubs().will(returnValue(std::string("masterA")));
    MOCKER(ubse::mem::controller::UbseGetCascadeMasterNodeIdByAgentNodeId).stubs().will(invoke(StubMasterOfNode));
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(std::make_shared<UbseComModule>()));
    MOCKER(g_invalRpcSend).stubs().will(invoke(StubInvalRpcSendOk));
    std::vector<UbseCabinetInvalidateItem> items(2);
    items[0].nodeId = "nodeB1";
    items[0].debtName = "debt1";
    items[1].nodeId = "nodeB2";
    items[1].debtName = "debt2";
    uint32_t failCount = 0;
    EXPECT_EQ(ForwardCrossCabinetInvalidate(items, failCount), UBSE_OK);
    EXPECT_EQ(failCount, 0);
    EXPECT_EQ(g_rpcSendCount.load(), 1); // 同柜合并：2 条仅 1 次 RPC
}

// 跨两个柜主分两次转发
TEST_F(TestUbseMemRepairGuard, ForwardInvalidate_TwoMasters_TwoRpc)
{
    MOCKER(&UbseNodeController::GetCurrentNodeId).stubs().will(returnValue(std::string("masterA")));
    MOCKER(ubse::mem::controller::UbseGetCascadeMasterNodeIdByAgentNodeId).stubs().will(invoke(StubMasterOfNode));
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(std::make_shared<UbseComModule>()));
    MOCKER(g_invalRpcSend).stubs().will(invoke(StubInvalRpcSendOk));
    std::vector<UbseCabinetInvalidateItem> items(3);
    items[0].nodeId = "nodeB1";
    items[0].debtName = "debt1";
    items[1].nodeId = "nodeB2";
    items[1].debtName = "debt2";
    items[2].nodeId = "nodeC1";
    items[2].debtName = "debt3";
    uint32_t failCount = 0;
    EXPECT_EQ(ForwardCrossCabinetInvalidate(items, failCount), UBSE_OK);
    EXPECT_EQ(failCount, 0);
    EXPECT_EQ(g_rpcSendCount.load(), 2); // B 柜一批 + C 柜一批
}

// RPC 发送失败：该柜全部条目计入失败，不回滚
TEST_F(TestUbseMemRepairGuard, ForwardInvalidate_RpcSendFail_AllCounted)
{
    MOCKER(&UbseNodeController::GetCurrentNodeId).stubs().will(returnValue(std::string("masterA")));
    MOCKER(ubse::mem::controller::UbseGetCascadeMasterNodeIdByAgentNodeId).stubs().will(invoke(StubMasterOfNode));
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(std::make_shared<UbseComModule>()));
    MOCKER(g_invalRpcSend).stubs().will(returnValue(UBSE_ERROR));
    std::vector<UbseCabinetInvalidateItem> items(2);
    items[0].nodeId = "nodeB1";
    items[0].debtName = "debt1";
    items[1].nodeId = "nodeB2";
    items[1].debtName = "debt2";
    uint32_t failCount = 0;
    EXPECT_NE(ForwardCrossCabinetInvalidate(items, failCount), UBSE_OK);
    EXPECT_EQ(failCount, 2);
    EXPECT_EQ(g_rpcSendCount.load(), 0);
}

// 应答方整包未处理（ret 非 OK 且 failCount=0）：禁止按 0 条失败上报，该柜全部条目计入失败
TEST_F(TestUbseMemRepairGuard, ForwardInvalidate_PeerReject_AllCounted)
{
    MOCKER(&UbseNodeController::GetCurrentNodeId).stubs().will(returnValue(std::string("masterA")));
    MOCKER(ubse::mem::controller::UbseGetCascadeMasterNodeIdByAgentNodeId).stubs().will(invoke(StubMasterOfNode));
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(std::make_shared<UbseComModule>()));
    MOCKER(g_invalRpcSend).stubs().will(invoke(StubInvalRpcSendPeerReject));
    std::vector<UbseCabinetInvalidateItem> items(2);
    items[0].nodeId = "nodeB1";
    items[0].debtName = "debt1";
    items[1].nodeId = "nodeB2";
    items[1].debtName = "debt2";
    uint32_t failCount = 0;
    EXPECT_NE(ForwardCrossCabinetInvalidate(items, failCount), UBSE_OK);
    EXPECT_EQ(failCount, 2);
    EXPECT_EQ(g_rpcSendCount.load(), 1);
}

// RPC 成功但回包非法：该柜全部条目计入失败
TEST_F(TestUbseMemRepairGuard, ForwardInvalidate_GarbageResp_AllCounted)
{
    MOCKER(&UbseNodeController::GetCurrentNodeId).stubs().will(returnValue(std::string("masterA")));
    MOCKER(ubse::mem::controller::UbseGetCascadeMasterNodeIdByAgentNodeId).stubs().will(invoke(StubMasterOfNode));
    MOCKER(&UbseContext::GetModule<UbseComModule>).stubs().will(returnValue(std::make_shared<UbseComModule>()));
    MOCKER(g_invalRpcSend).stubs().will(invoke(StubInvalRpcSendGarbage));
    std::vector<UbseCabinetInvalidateItem> items(1);
    items[0].nodeId = "nodeB1";
    items[0].debtName = "debt1";
    uint32_t failCount = 0;
    EXPECT_NE(ForwardCrossCabinetInvalidate(items, failCount), UBSE_OK);
    EXPECT_EQ(failCount, 1);
    EXPECT_EQ(g_rpcSendCount.load(), 1);
}
} // namespace ubse::mem_controller::ut
