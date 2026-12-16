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

#include "test_migrate_strategy.h"

#include <ubse_api_server.h>
#include <ubse_conf.h>
#include <ubse_error.h>
#include <ubse_mem_controller.h>
#include <ubse_node.h>
#include "mockcpp/mockcpp.hpp"

#include "ham_make_decision_msg.h"
#include "migrate_info_utils.h"
#include "migrate_strategy.h"
#include "vm_error.h"

using namespace vm;
using namespace api::server;
using namespace ubse::config;
using namespace ubse::nodeController;
using namespace ubse::mem::controller;
using namespace ubse::election;

namespace ubse::vm::ut {

void TestMigrateStrategy::SetUp()
{
    Test::SetUp();
}

void TestMigrateStrategy::TearDown()
{
    Test::TearDown();
}

TEST_F(TestMigrateStrategy, Register)
{
    MOCKER(RegisterIpcHandler).stubs().will(returnValue(VM_ERROR)).then(returnValue(VM_OK));
    EXPECT_EQ(VirtMigrateStrategy::Register(), VM_ERROR);
    EXPECT_EQ(VirtMigrateStrategy::Register(), VM_OK);
}

TEST_F(TestMigrateStrategy, GetMigrateStrategy_ShouldReturnError_WhenMakeMigrateStrategyDecisionFailed)
{
    InputParams inputParams{.vmMemoryMB = 1, .uuid = "1", .destHostName = "1", .destNumaId = 0};
    HamMakeDecisionMsg hamMakeDecisionMsg{inputParams};
    EXPECT_EQ(hamMakeDecisionMsg.Serialize(), VM_OK);
    UbseIpcMessage req{hamMakeDecisionMsg.SerializedData(), hamMakeDecisionMsg.SerializedDataSize()};
    UbseRequestContext context{};
    MOCKER(VirtMigrateStrategy::MakeMigrateStrategyDecision).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMigrateStrategy::GetMigrateStrategy(req, context), VM_ERROR);
    MOCKER(VirtMigrateStrategy::MakeMigrateStrategyDecision).reset();
}

uint32_t MockMakeMigrateStrategyDecisionOK(uint32_t vmMemoryMB, const std::string& uuid,
                                           const std::string& destHostName, uint32_t destNumaId,
                                           uint32_t* migrateStrategy)
{
    return VM_OK;
}

TEST_F(TestMigrateStrategy, GetMigrateStrategy_ShouldReturnError_WhenMemcpyFailed)
{
    InputParams inputParams{.vmMemoryMB = 1, .uuid = "1", .destHostName = "1", .destNumaId = 0};
    HamMakeDecisionMsg hamMakeDecisionMsg{inputParams};
    EXPECT_EQ(hamMakeDecisionMsg.Serialize(), VM_OK);
    UbseIpcMessage req{hamMakeDecisionMsg.SerializedData(), hamMakeDecisionMsg.SerializedDataSize()};
    UbseRequestContext context{};
    MOCKER(VirtMigrateStrategy::MakeMigrateStrategyDecision).stubs().will(invoke(MockMakeMigrateStrategyDecisionOK));
    MOCKER(memcpy_s).stubs().will(returnValue(1));
    EXPECT_EQ(VirtMigrateStrategy::GetMigrateStrategy(req, context), VM_ERROR);
    MOCKER(memcpy_s).reset();
    MOCKER(VirtMigrateStrategy::MakeMigrateStrategyDecision).reset();
}

TEST_F(TestMigrateStrategy, GetMigrateStrategy_ShouldReturnError_WhenSendResponseFailed)
{
    InputParams inputParams{.vmMemoryMB = 1, .uuid = "1", .destHostName = "1", .destNumaId = 0};
    HamMakeDecisionMsg hamMakeDecisionMsg{inputParams};
    EXPECT_EQ(hamMakeDecisionMsg.Serialize(), VM_OK);
    UbseIpcMessage req{hamMakeDecisionMsg.SerializedData(), hamMakeDecisionMsg.SerializedDataSize()};
    UbseRequestContext context{};
    MOCKER(VirtMigrateStrategy::MakeMigrateStrategyDecision).stubs().will(invoke(MockMakeMigrateStrategyDecisionOK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMigrateStrategy::GetMigrateStrategy(req, context), VM_ERROR);
    MOCKER(SendResponse).reset();
}

TEST_F(TestMigrateStrategy, GetMigrateStrategy_ShouldReturnOK_WhenEverythingIsOk)
{
    InputParams inputParams{.vmMemoryMB = 1, .uuid = "1", .destHostName = "1", .destNumaId = 0};
    HamMakeDecisionMsg hamMakeDecisionMsg{inputParams};
    EXPECT_EQ(hamMakeDecisionMsg.Serialize(), VM_OK);
    UbseIpcMessage req{hamMakeDecisionMsg.SerializedData(), hamMakeDecisionMsg.SerializedDataSize()};
    UbseRequestContext context{};
    MOCKER(VirtMigrateStrategy::MakeMigrateStrategyDecision).stubs().will(invoke(MockMakeMigrateStrategyDecisionOK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMigrateStrategy::GetMigrateStrategy(req, context), VM_OK);
    MOCKER(VirtMigrateStrategy::MakeMigrateStrategyDecision).reset();
    MOCKER(SendResponse).reset();
}

constexpr uint32_t bigVal = 8192;
constexpr uint32_t smallVal = 100;
constexpr uint32_t validVal = 2048;

uint32_t MockUbseGetUIntError(const std::string& section, const std::string& configKey, uint32_t& configVal)
{
    return VM_ERROR;
}

uint32_t MockUbseGetUIntBig(const std::string& section, const std::string& configKey, uint32_t& configVal)
{
    configVal = bigVal;
    return VM_OK;
}

uint32_t MockUbseGetUIntSmall(const std::string& section, const std::string& configKey, uint32_t& configVal)
{
    configVal = smallVal;
    return VM_OK;
}

uint32_t MockUbseGetUIntValid(const std::string& section, const std::string& configKey, uint32_t& configVal)
{
    configVal = validVal;
    return VM_OK;
}

TEST_F(TestMigrateStrategy, GetMigrateOneCopyMemoryBound)
{
    MOCKER(UbseGetUInt).stubs().will(invoke(MockUbseGetUIntError));
    EXPECT_EQ(VirtMigrateStrategy::GetMigrateOneCopyMemoryBound(), UB_VM_MEMORY_BOUNDARY);
    MOCKER(UbseGetUInt).reset();

    MOCKER(UbseGetUInt).stubs().will(invoke(MockUbseGetUIntBig));
    EXPECT_EQ(VirtMigrateStrategy::GetMigrateOneCopyMemoryBound(), UB_VM_MEMORY_BOUNDARY);
    MOCKER(UbseGetUInt).reset();

    MOCKER(UbseGetUInt).stubs().will(invoke(MockUbseGetUIntSmall));
    EXPECT_EQ(VirtMigrateStrategy::GetMigrateOneCopyMemoryBound(), UB_VM_MEMORY_BOUNDARY);
    MOCKER(UbseGetUInt).reset();

    MOCKER(UbseGetUInt).stubs().will(invoke(MockUbseGetUIntValid));
    EXPECT_EQ(VirtMigrateStrategy::GetMigrateOneCopyMemoryBound(), validVal);
    MOCKER(UbseGetUInt).reset();
}

pid_t MockGetPidByVmUUIDFailed(const string& uuid)
{
    return -1;
}

pid_t MockGetPidByVmUUIDSuccess(const string& uuid)
{
    return 1;
}

VmResult MockGetNumaIdAndPageSizeByPidFailed(const pid_t pid, MigrateInfoBase& numaIdAndPageSize)
{
    return VM_ERROR;
}

VmResult MockGetNumaIdAndPageSizeByPidOK(const pid_t pid, MigrateInfoBase& numaIdAndPageSize)
{
    return VM_OK;
}

VmResult MockGetLocalMigrateInfo(MigrateInfoBase& migrateInfoLocal, const std::string& uuid)
{
    return VM_OK;
}

VmResult MockGetRemoteMigrateInfo(MigrateInfoBase& migrateInfoRemote, const std::string& destHostName,
                                  uint32_t destNumaId, const std::string& dstNid)
{
    return VM_OK;
}

VmResult MockGetSocketIdByNumaIdFailed(const uint32_t numaId, uint32_t* socketId)
{
    return VM_ERROR;
}

VmResult MockGetSocketIdByNumaIdOK(const uint32_t numaId, uint32_t* socketId)
{
    return VM_OK;
}

uint32_t UbseVmGetNodeTopologyInfoFailed(const JumpCount& jump,
                                         std::unordered_map<std::string, std::vector<VmNodeData>>& nodeData)
{
    return VM_ERROR;
}

uint32_t UbseVmGetNodeTopologyInfoOK(const JumpCount& jump,
                                     std::unordered_map<std::string, std::vector<VmNodeData>>& nodeData)
{
    std::vector<VmNodeData> nodeDataList;
    TelemetrySocketData telemetrySocketData{.nodeId = "1", .hostname = "node"};
    VmNodeData vmNodeData(std::move(telemetrySocketData));
    nodeDataList.push_back(vmNodeData);
    nodeData.emplace("node", nodeDataList);
    return VM_OK;
}

TEST_F(TestMigrateStrategy, GetMigrateInfo_ShouldReturnError_WhenGetPidByVmUUIDFailed)
{
    MigrateInfoBase migrateInfoLocal{};
    MigrateInfoBase migrateInfoRemote{};
    std::string uuid{};
    std::string destHostName = "node";
    uint32_t destNumaId{};
    MOCKER(MigrateInfoUtil::GetPidByVmUUID).stubs().will(invoke(MockGetPidByVmUUIDFailed));
    EXPECT_EQ(VirtMigrateStrategy::GetMigrateInfo(migrateInfoLocal, migrateInfoRemote, uuid, destHostName, destNumaId),
              VM_ERROR);
    MOCKER(MigrateInfoUtil::GetPidByVmUUID).reset();
}

TEST_F(TestMigrateStrategy, GetMigrateInfo_ShouldReturnError_WhenGetNumaIdAndPageSizeByPidFailed)
{
    MigrateInfoBase migrateInfoLocal{};
    MigrateInfoBase migrateInfoRemote{};
    std::string uuid{};
    std::string destHostName = "node";
    uint32_t destNumaId{};
    MOCKER(MigrateInfoUtil::GetPidByVmUUID).stubs().will(invoke(MockGetPidByVmUUIDSuccess));
    MOCKER(MigrateInfoUtil::GetNumaIdAndPageSizeByPid).stubs().will(invoke(MockGetNumaIdAndPageSizeByPidFailed));
    EXPECT_EQ(VirtMigrateStrategy::GetMigrateInfo(migrateInfoLocal, migrateInfoRemote, uuid, destHostName, destNumaId),
              VM_ERROR);
    MOCKER(MigrateInfoUtil::GetNumaIdAndPageSizeByPid).reset();
}

TEST_F(TestMigrateStrategy, GetMigrateInfo_ShouldReturnError_WhenGetSocketIdByNumaIdFailed)
{
    MigrateInfoBase migrateInfoLocal{};
    MigrateInfoBase migrateInfoRemote{};
    std::string uuid{};
    std::string destHostName = "node";
    uint32_t destNumaId{};
    MOCKER(MigrateInfoUtil::GetPidByVmUUID).stubs().will(invoke(MockGetPidByVmUUIDSuccess));
    MOCKER(MigrateInfoUtil::GetNumaIdAndPageSizeByPid).stubs().will(invoke(MockGetNumaIdAndPageSizeByPidOK));
    MOCKER(MigrateInfoUtil::GetSocketIdByNumaId).stubs().will(invoke(MockGetSocketIdByNumaIdFailed));
    EXPECT_EQ(VirtMigrateStrategy::GetMigrateInfo(migrateInfoLocal, migrateInfoRemote, uuid, destHostName, destNumaId),
              VM_ERROR);
    MOCKER(MigrateInfoUtil::GetSocketIdByNumaId).reset();
}

TEST_F(TestMigrateStrategy, GetMigrateInfo_ShouldReturnError_WhenUbseVmGetNodeTopologyInfoFailed)
{
    MigrateInfoBase migrateInfoLocal{};
    MigrateInfoBase migrateInfoRemote{};
    std::string uuid{};
    std::string destHostName = "node";
    uint32_t destNumaId{};
    MOCKER(MigrateInfoUtil::GetPidByVmUUID).stubs().will(invoke(MockGetPidByVmUUIDSuccess));
    MOCKER(MigrateInfoUtil::GetNumaIdAndPageSizeByPid).stubs().will(invoke(MockGetNumaIdAndPageSizeByPidOK));
    MOCKER(MigrateInfoUtil::GetSocketIdByNumaId).stubs().will(invoke(MockGetSocketIdByNumaIdOK));
    MOCKER(UbseVmGetNodeTopologyInfo).stubs().will(invoke(UbseVmGetNodeTopologyInfoFailed));
    EXPECT_EQ(VirtMigrateStrategy::GetMigrateInfo(migrateInfoLocal, migrateInfoRemote, uuid, destHostName, destNumaId),
              static_cast<uint32_t>(UbseVmResult::VM_GET_NODE_TOPOLOGY_INFO_FAILED));
    MOCKER(UbseVmGetNodeTopologyInfo).reset();
}

TEST_F(TestMigrateStrategy, GetMigrateInfo_ShouldReturnOK_WhenEverythingIsOk)
{
    MigrateInfoBase migrateInfoLocal{};
    MigrateInfoBase migrateInfoRemote{};
    std::string uuid{};
    std::string destHostName = "node";
    uint32_t destNumaId{};
    MOCKER(MigrateInfoUtil::GetPidByVmUUID).stubs().will(invoke(MockGetPidByVmUUIDSuccess));
    MOCKER(MigrateInfoUtil::GetNumaIdAndPageSizeByPid).stubs().will(invoke(MockGetNumaIdAndPageSizeByPidOK));
    MOCKER(MigrateInfoUtil::GetSocketIdByNumaId).stubs().will(invoke(MockGetSocketIdByNumaIdOK));
    MOCKER(UbseVmGetNodeTopologyInfo).stubs().will(invoke(UbseVmGetNodeTopologyInfoOK));
    MOCKER(VirtMigrateStrategy::GetLocalMigrateInfo).stubs().will(invoke(MockGetLocalMigrateInfo));
    MOCKER(VirtMigrateStrategy::GetRemoteMigrateInfo).stubs().will(invoke(MockGetRemoteMigrateInfo));
    EXPECT_EQ(VirtMigrateStrategy::GetMigrateInfo(migrateInfoLocal, migrateInfoRemote, uuid, destHostName, destNumaId),
              VM_OK);
    MOCKER(UbseVmGetNodeTopologyInfo).reset();
}

uint32_t MockUbseGetNodeInfos(std::vector<NodeInfo>& nodeInfos)
{
    NodeInfo nodeInfo{.hostName = "node"};
    nodeInfos.push_back(nodeInfo);
    return VM_OK;
}

TEST_F(TestMigrateStrategy, MakeMigrateStrategyDecision_ShouldReturnError_ParamIsInvalid)
{
    uint32_t vmMemoryMB{};
    std::string uuid{};
    std::string destHostName{};
    uint32_t destNumaId{};
    uint32_t migrateStrategy = static_cast<uint32_t>(MigrateStrategy::MULTICOPY_MIGRATE_POLICY);
    EXPECT_EQ(VirtMigrateStrategy::MakeMigrateStrategyDecision(vmMemoryMB, uuid, destHostName, destNumaId, nullptr),
              static_cast<uint32_t>(UbseVmResult::VM_MIGRATE_STRATEGY_NULL_POINTER));
    EXPECT_EQ(
        VirtMigrateStrategy::MakeMigrateStrategyDecision(vmMemoryMB, uuid, destHostName, destNumaId, &migrateStrategy),
        static_cast<uint32_t>(UbseVmResult::VM_DEST_UUID_EMPTY));
    uuid = "123";
    EXPECT_EQ(
        VirtMigrateStrategy::MakeMigrateStrategyDecision(vmMemoryMB, uuid, destHostName, destNumaId, &migrateStrategy),
        static_cast<uint32_t>(UbseVmResult::VM_DEST_HOST_NAME_EMPTY));
}

TEST_F(TestMigrateStrategy, MakeMigrateStrategyDecision_ShouldReturnOnecopy_WhenGetConfigFailed)
{
    uint32_t vmMemoryMB{};
    std::string uuid = "123";
    std::string destHostName = "node";
    uint32_t destNumaId{};
    uint32_t migrateStrategy = static_cast<uint32_t>(MigrateStrategy::MULTICOPY_MIGRATE_POLICY);
    MOCKER(UbseGetNodeInfos).stubs().will(invoke(MockUbseGetNodeInfos));
    MOCKER(UbseGetBool).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(
        VirtMigrateStrategy::MakeMigrateStrategyDecision(vmMemoryMB, uuid, destHostName, destNumaId, &migrateStrategy),
        VM_OK);
    EXPECT_EQ(migrateStrategy, static_cast<uint32_t>(MigrateStrategy::ONECOPY_MIGRATE_POLICY));
    MOCKER(UbseGetBool).reset();
}

uint32_t MockUbseGetBool(const std::string& section, const std::string& configKey, bool& configVal)
{
    configVal = true;
    return VM_OK;
}

TEST_F(TestMigrateStrategy, MakeMigrateStrategyDecision_ShouldReturnOnecopy_WhenVmMemoryIsSmall)
{
    uint32_t vmMemoryMB{};
    std::string uuid = "123";
    std::string destHostName = "node";
    uint32_t destNumaId{};
    uint32_t migrateStrategy = static_cast<uint32_t>(MigrateStrategy::MULTICOPY_MIGRATE_POLICY);
    MOCKER(UbseGetNodeInfos).stubs().will(invoke(MockUbseGetNodeInfos));
    MOCKER(UbseGetBool).stubs().will(invoke(MockUbseGetBool));
    EXPECT_EQ(
        VirtMigrateStrategy::MakeMigrateStrategyDecision(vmMemoryMB, uuid, destHostName, destNumaId, &migrateStrategy),
        VM_OK);
    EXPECT_EQ(migrateStrategy, static_cast<uint32_t>(MigrateStrategy::ONECOPY_MIGRATE_POLICY));
    MOCKER(UbseGetBool).reset();
}

uint32_t MockUbseGetCurrentNodeInfo(UbseRoleInfo& currentNode)
{
    currentNode.nodeId = "1";
    currentNode.nodeRole = ELECTION_ROLE_MASTER;
    return VM_OK;
}

uint32_t MockUbseMemDebtCircleCheck(const std::string& srcNodeId, const std::string& dstNodeId, bool& isCircle)
{
    isCircle = false;
    return VM_OK;
}

TEST_F(TestMigrateStrategy, MakeMigrateStrategyDecision_ShouldReturnOnecopy_WhenVmMemoryIsBig)
{
    uint32_t vmMemoryMB = bigVal;
    std::string uuid = "123";
    std::string destHostName = "node";
    uint32_t destNumaId{};
    uint32_t migrateStrategy = static_cast<uint32_t>(MigrateStrategy::MULTICOPY_MIGRATE_POLICY);
    MOCKER(UbseGetNodeInfos).stubs().will(invoke(MockUbseGetNodeInfos));
    MOCKER(UbseGetBool).stubs().will(invoke(MockUbseGetBool));
    MOCKER(UbseVmGetNodeTopologyInfo).stubs().will(invoke(UbseVmGetNodeTopologyInfoOK));
    MOCKER(UbseMemDebtCircleCheck).stubs().will(invoke(MockUbseMemDebtCircleCheck));
    MOCKER(UbseGetCurrentNodeInfo).stubs().will(invoke(MockUbseGetCurrentNodeInfo));
    MOCKER(VirtMigrateStrategy::GetMigrateInfo).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(
        VirtMigrateStrategy::MakeMigrateStrategyDecision(vmMemoryMB, uuid, destHostName, destNumaId, &migrateStrategy),
        VM_OK);
    EXPECT_EQ(migrateStrategy, static_cast<uint32_t>(MigrateStrategy::MULTICOPY_MIGRATE_POLICY));
    MOCKER(UbseGetBool).reset();
    MOCKER(UbseVmGetNodeTopologyInfo).reset();
    MOCKER(UbseMemDebtCircleCheck).reset();
    MOCKER(UbseGetCurrentNodeInfo).reset();
    MOCKER(VirtMigrateStrategy::GetMigrateInfo).reset();
}

} // namespace ubse::vm::ut

namespace vm {
uint32_t IsNeighborNode(const std::string& destHostName, const uint32_t& hugePageSize, uint32_t* migrateStrategy);
uint32_t IsBorrowCircle(const std::string& hostname, bool& isCircle);
uint32_t IsSameRack(const std::string& destHostName, bool& isSameRack);
} // namespace vm

namespace ubse::ut::vm {

namespace {
constexpr uint32_t COVER_SOCKET = 1;
constexpr uint32_t COVER_PAGE_SIZE = 2048;

uint32_t MockTopologyContainNode(const JumpCount& jump,
                                 std::unordered_map<std::string, std::vector<VmNodeData>>& nodeData)
{
    std::vector<VmNodeData> nodeList;
    TelemetrySocketData socketData{.nodeId = "nid-1", .hostname = "node"};
    VmNodeData nodeDataItem(MemNodeData(std::move(socketData)));
    nodeList.push_back(nodeDataItem);
    nodeData.emplace("nid-1", nodeList);
    return VM_OK;
}

uint32_t MockTopologyFailed(const JumpCount& jump, std::unordered_map<std::string, std::vector<VmNodeData>>& nodeData)
{
    return VM_ERROR;
}

UbseResult MockNodeNumaInfoOk(const std::string& nodeId, std::vector<UbseNodeNumaInfo>& numaNodeInfoList)
{
    UbseNodeNumaInfo first{};
    first.numaId = 1;
    first.socketId = 2;
    UbseNodeNumaInfo second{};
    second.numaId = 3;
    second.socketId = 4;
    numaNodeInfoList.push_back(first);
    numaNodeInfoList.push_back(second);
    return UBSE_OK;
}

UbseResult MockNodeNumaInfoEmpty(const std::string& nodeId, std::vector<UbseNodeNumaInfo>& numaNodeInfoList)
{
    return UBSE_OK;
}

UbseResult MockNodeNumaInfoFailed(const std::string& nodeId, std::vector<UbseNodeNumaInfo>& numaNodeInfoList)
{
    return UBSE_ERR_INTERNAL;
}

pid_t MockPidOk(const string& uuid)
{
    return 1;
}

VmResult MockNumaInfoOk(pid_t pid, MigrateInfoBase& info)
{
    info.numaId = 1;
    info.pageSize = COVER_PAGE_SIZE;
    return VM_OK;
}

VmResult MockSocketOk(uint32_t numaId, uint32_t* socketId)
{
    *socketId = COVER_SOCKET;
    return VM_OK;
}

uint32_t MockGetNodeInfosContain(std::vector<NodeInfo>& nodeInfos)
{
    NodeInfo info{};
    info.hostName = "node";
    nodeInfos.push_back(info);
    return VM_OK;
}

uint32_t MockGetNodeInfosEmpty(std::vector<NodeInfo>& nodeInfos)
{
    return VM_OK;
}

uint32_t MockGetNodeInfosFailed(std::vector<NodeInfo>& nodeInfos)
{
    return VM_ERROR;
}

uint32_t MockCurrentNodeOk(UbseRoleInfo& currentNode)
{
    currentNode.nodeId = "nid-1";
    return VM_OK;
}

uint32_t MockCurrentNodeFailed(UbseRoleInfo& currentNode)
{
    return VM_ERROR;
}

UbseResult MockCircleCheckOk(const std::string& srcNodeId, const std::string& dstNodeId, bool& isCircle)
{
    isCircle = false;
    return UBSE_OK;
}

UbseResult MockCircleCheckFailed(const std::string& srcNodeId, const std::string& dstNodeId, bool& isCircle)
{
    return UBSE_ERR_INTERNAL;
}

uint32_t MockGetMigrateInfoSameSocket(MigrateInfoBase& local, MigrateInfoBase& remote, const std::string& uuid,
                                      const std::string& destHostName, uint32_t destNumaId)
{
    local.socketId = COVER_SOCKET;
    local.pageSize = COVER_PAGE_SIZE;
    remote.socketId = COVER_SOCKET;
    return VM_OK;
}

uint32_t MockGetMigrateInfoDiffSocket(MigrateInfoBase& local, MigrateInfoBase& remote, const std::string& uuid,
                                      const std::string& destHostName, uint32_t destNumaId)
{
    local.socketId = COVER_SOCKET;
    local.pageSize = COVER_PAGE_SIZE;
    remote.socketId = COVER_SOCKET + 1;
    return VM_OK;
}

uint32_t MockGetMigrateInfoFailed(MigrateInfoBase& local, MigrateInfoBase& remote, const std::string& uuid,
                                  const std::string& destHostName, uint32_t destNumaId)
{
    return VM_ERROR;
}

UbseResult MockCircleCheckCircleTrue(const std::string& srcNodeId, const std::string& dstNodeId, bool& isCircle)
{
    isCircle = true;
    return UBSE_OK;
}

uint32_t MockGetBoolTrue(const std::string& section, const std::string& configKey, bool& configVal)
{
    configVal = true;
    return VM_OK;
}

uint32_t MockGetBoolFalse(const std::string& section, const std::string& configKey, bool& configVal)
{
    configVal = false;
    return VM_OK;
}
} // namespace

class TestMigrateStrategyCoverage : public testing::Test {
public:
    void SetUp() override
    {
        Test::SetUp();
    }

    void TearDown() override
    {
        Test::TearDown();
        GlobalMockObject::verify();
    }
};

TEST_F(TestMigrateStrategyCoverage, GetMigrateStrategy_DeserializeFailed)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    EXPECT_NE(VirtMigrateStrategy::GetMigrateStrategy(req, context), VM_OK);
}

TEST_F(TestMigrateStrategyCoverage, GetLocalMigrateInfo_Branches)
{
    MigrateInfoBase local;
    MOCKER(MigrateInfoUtil::GetPidByVmUUID).stubs().will(returnValue(static_cast<pid_t>(-1)));
    EXPECT_EQ(VirtMigrateStrategy::GetLocalMigrateInfo(local, "uuid"), VM_ERROR);
    MOCKER(MigrateInfoUtil::GetPidByVmUUID).reset();

    MOCKER(MigrateInfoUtil::GetPidByVmUUID).stubs().will(returnValue(MockPidOk("uuid")));
    MOCKER(MigrateInfoUtil::GetNumaIdAndPageSizeByPid).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMigrateStrategy::GetLocalMigrateInfo(local, "uuid"), VM_ERROR);
    MOCKER(MigrateInfoUtil::GetNumaIdAndPageSizeByPid).reset();

    MOCKER(MigrateInfoUtil::GetNumaIdAndPageSizeByPid).stubs().will(invoke(MockNumaInfoOk));
    MOCKER(MigrateInfoUtil::GetSocketIdByNumaId).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMigrateStrategy::GetLocalMigrateInfo(local, "uuid"), VM_ERROR);
    MOCKER(MigrateInfoUtil::GetSocketIdByNumaId).reset();

    MOCKER(MigrateInfoUtil::GetSocketIdByNumaId).stubs().will(invoke(MockSocketOk));
    EXPECT_EQ(VirtMigrateStrategy::GetLocalMigrateInfo(local, "uuid"), VM_OK);
    EXPECT_EQ(local.numaId, 1U);
    EXPECT_EQ(local.socketId, COVER_SOCKET);
}

TEST_F(TestMigrateStrategyCoverage, GetRemoteMigrateInfo_Branches)
{
    MigrateInfoBase remote;
    MOCKER(UbseGetNodeNumaInfoByNodeId).stubs().will(invoke(MockNodeNumaInfoFailed));
    EXPECT_EQ(VirtMigrateStrategy::GetRemoteMigrateInfo(remote, "node", 1, "nid-1"), VM_ERROR);
    MOCKER(UbseGetNodeNumaInfoByNodeId).reset();

    MOCKER(UbseGetNodeNumaInfoByNodeId).stubs().will(invoke(MockNodeNumaInfoEmpty));
    EXPECT_EQ(VirtMigrateStrategy::GetRemoteMigrateInfo(remote, "node", 1, "nid-1"), VM_ERROR);
    MOCKER(UbseGetNodeNumaInfoByNodeId).reset();

    MOCKER(UbseGetNodeNumaInfoByNodeId).stubs().will(invoke(MockNodeNumaInfoOk));
    EXPECT_EQ(VirtMigrateStrategy::GetRemoteMigrateInfo(remote, "node", 1, "nid-1"), VM_OK);
    EXPECT_EQ(remote.numaId, 1U);
    EXPECT_EQ(remote.socketId, 2U);
    EXPECT_EQ(remote.dstNodeId, "nid-1");

    MigrateInfoBase notFound;
    EXPECT_EQ(VirtMigrateStrategy::GetRemoteMigrateInfo(notFound, "node", 9, "nid-1"), VM_ERROR);
    MOCKER(UbseGetNodeNumaInfoByNodeId).reset();
}

TEST_F(TestMigrateStrategyCoverage, GetMigrateInfo_DstNodeMissing)
{
    MigrateInfoBase local;
    MigrateInfoBase remote;
    MOCKER(MigrateInfoUtil::GetPidByVmUUID).stubs().will(returnValue(MockPidOk("uuid")));
    MOCKER(MigrateInfoUtil::GetNumaIdAndPageSizeByPid).stubs().will(invoke(MockNumaInfoOk));
    MOCKER(MigrateInfoUtil::GetSocketIdByNumaId).stubs().will(invoke(MockSocketOk));
    MOCKER(UbseVmGetNodeTopologyInfo).stubs().will(invoke(MockTopologyContainNode));
    EXPECT_EQ(VirtMigrateStrategy::GetMigrateInfo(local, remote, "uuid", "unknown-host", 1), VM_ERROR);
    MOCKER(MigrateInfoUtil::GetPidByVmUUID).reset();
    MOCKER(MigrateInfoUtil::GetNumaIdAndPageSizeByPid).reset();
    MOCKER(MigrateInfoUtil::GetSocketIdByNumaId).reset();
    MOCKER(UbseVmGetNodeTopologyInfo).reset();
}

TEST_F(TestMigrateStrategyCoverage, IsNeighborNode_Branches)
{
    uint32_t strategy = static_cast<uint32_t>(MigrateStrategy::MULTICOPY_MIGRATE_POLICY);
    MOCKER(UbseVmGetNodeTopologyInfo).stubs().will(invoke(MockTopologyFailed));
    EXPECT_EQ(IsNeighborNode("node", COVER_PAGE_SIZE, &strategy),
              static_cast<uint32_t>(UbseVmResult::VM_GET_NODE_TOPOLOGY_INFO_FAILED));
    MOCKER(UbseVmGetNodeTopologyInfo).reset();

    MOCKER(UbseVmGetNodeTopologyInfo).stubs().will(invoke(MockTopologyContainNode));
    EXPECT_EQ(IsNeighborNode("node", COVER_PAGE_SIZE, &strategy), VM_OK);
    EXPECT_EQ(strategy, static_cast<uint32_t>(MigrateStrategy::HAM_MIGRATE_POLICY));

    strategy = static_cast<uint32_t>(MigrateStrategy::MULTICOPY_MIGRATE_POLICY);
    EXPECT_EQ(IsNeighborNode("other", COVER_PAGE_SIZE, &strategy), VM_OK);
    EXPECT_EQ(strategy, static_cast<uint32_t>(MigrateStrategy::MULTICOPY_MIGRATE_POLICY));
    MOCKER(UbseVmGetNodeTopologyInfo).reset();
}

TEST_F(TestMigrateStrategyCoverage, IsBorrowCircle_Branches)
{
    bool isCircle = true;
    MOCKER(UbseVmGetNodeTopologyInfo).stubs().will(invoke(MockTopologyFailed));
    EXPECT_EQ(IsBorrowCircle("node", isCircle), static_cast<uint32_t>(UbseVmResult::VM_GET_NODE_TOPOLOGY_INFO_FAILED));
    MOCKER(UbseVmGetNodeTopologyInfo).reset();

    MOCKER(UbseVmGetNodeTopologyInfo).stubs().will(invoke(MockTopologyContainNode));
    EXPECT_EQ(IsBorrowCircle("unknown", isCircle), static_cast<uint32_t>(UbseVmResult::VM_GET_HOSTNAME_NODEID_FAILED));
    MOCKER(UbseGetCurrentNodeInfo).stubs().will(invoke(MockCurrentNodeFailed));
    EXPECT_EQ(IsBorrowCircle("node", isCircle), static_cast<uint32_t>(UbseVmResult::VM_GET_CUR_NODE_INFO_FAILED));
    MOCKER(UbseGetCurrentNodeInfo).reset();

    MOCKER(UbseGetCurrentNodeInfo).stubs().will(invoke(MockCurrentNodeOk));
    MOCKER(UbseMemDebtCircleCheck).stubs().will(invoke(MockCircleCheckFailed));
    EXPECT_EQ(IsBorrowCircle("node", isCircle), static_cast<uint32_t>(UBSE_ERR_INTERNAL));
    MOCKER(UbseMemDebtCircleCheck).reset();

    MOCKER(UbseMemDebtCircleCheck).stubs().will(invoke(MockCircleCheckOk));
    isCircle = true;
    EXPECT_EQ(IsBorrowCircle("node", isCircle), VM_OK);
    EXPECT_FALSE(isCircle);
    MOCKER(UbseVmGetNodeTopologyInfo).reset();
    MOCKER(UbseGetCurrentNodeInfo).reset();
    MOCKER(UbseMemDebtCircleCheck).reset();
}

TEST_F(TestMigrateStrategyCoverage, IsSameRack_Branches)
{
    bool isSameRack = false;
    MOCKER(UbseGetNodeInfos).stubs().will(invoke(MockGetNodeInfosFailed));
    EXPECT_EQ(IsSameRack("node", isSameRack), VM_ERROR);
    MOCKER(UbseGetNodeInfos).reset();

    MOCKER(UbseGetNodeInfos).stubs().will(invoke(MockGetNodeInfosEmpty));
    EXPECT_EQ(IsSameRack("node", isSameRack), VM_OK);
    EXPECT_FALSE(isSameRack);
    MOCKER(UbseGetNodeInfos).reset();

    MOCKER(UbseGetNodeInfos).stubs().will(invoke(MockGetNodeInfosContain));
    EXPECT_EQ(IsSameRack("node", isSameRack), VM_OK);
    EXPECT_TRUE(isSameRack);
    MOCKER(UbseGetNodeInfos).reset();
}

TEST_F(TestMigrateStrategyCoverage, MakeMigrateStrategyDecision_CrossRack)
{
    uint32_t strategy = static_cast<uint32_t>(MigrateStrategy::MULTICOPY_MIGRATE_POLICY);
    MOCKER(UbseGetNodeInfos).stubs().will(invoke(MockGetNodeInfosEmpty));
    EXPECT_EQ(VirtMigrateStrategy::MakeMigrateStrategyDecision(8192, "uuid", "node", 0, &strategy), VM_OK);
    EXPECT_EQ(strategy, static_cast<uint32_t>(MigrateStrategy::CROSS_RACK_MULTICOPY_MIGRATE_POLICY));
    MOCKER(UbseGetNodeInfos).reset();
}

TEST_F(TestMigrateStrategyCoverage, MakeHamMigrateDecision_Branches)
{
    uint32_t strategy = static_cast<uint32_t>(MigrateStrategy::MULTICOPY_MIGRATE_POLICY);
    MOCKER(UbseGetBool).stubs().will(invoke(MockGetBoolFalse));
    EXPECT_EQ(VirtMigrateStrategy::MakeHamMigrateDecision("uuid", "node", 0, &strategy), VM_OK);
    EXPECT_EQ(strategy, static_cast<uint32_t>(MigrateStrategy::MULTICOPY_MIGRATE_POLICY));
    MOCKER(UbseGetBool).reset();

    MOCKER(UbseGetBool).stubs().will(invoke(MockGetBoolTrue));
    MOCKER(UbseVmGetNodeTopologyInfo).stubs().will(invoke(MockTopologyContainNode));
    MOCKER(UbseGetCurrentNodeInfo).stubs().will(invoke(MockCurrentNodeOk));
    MOCKER(UbseMemDebtCircleCheck).stubs().will(invoke(MockCircleCheckCircleTrue));
    EXPECT_EQ(VirtMigrateStrategy::MakeHamMigrateDecision("uuid", "node", 0, &strategy), VM_OK);
    EXPECT_EQ(strategy, static_cast<uint32_t>(MigrateStrategy::MULTICOPY_MIGRATE_POLICY));

    MOCKER(UbseMemDebtCircleCheck).reset();
    MOCKER(UbseMemDebtCircleCheck).stubs().will(invoke(MockCircleCheckOk));
    MOCKER(VirtMigrateStrategy::GetMigrateInfo).stubs().will(invoke(MockGetMigrateInfoFailed));
    EXPECT_EQ(VirtMigrateStrategy::MakeHamMigrateDecision("uuid", "node", 0, &strategy), VM_ERROR);
    MOCKER(VirtMigrateStrategy::GetMigrateInfo).reset();

    MOCKER(VirtMigrateStrategy::GetMigrateInfo).stubs().will(invoke(MockGetMigrateInfoDiffSocket));
    strategy = static_cast<uint32_t>(MigrateStrategy::ONECOPY_MIGRATE_POLICY);
    EXPECT_EQ(VirtMigrateStrategy::MakeHamMigrateDecision("uuid", "node", 0, &strategy), VM_OK);
    EXPECT_EQ(strategy, static_cast<uint32_t>(MigrateStrategy::MULTICOPY_MIGRATE_POLICY));
    MOCKER(VirtMigrateStrategy::GetMigrateInfo).reset();

    MOCKER(VirtMigrateStrategy::GetMigrateInfo).stubs().will(invoke(MockGetMigrateInfoSameSocket));
    strategy = static_cast<uint32_t>(MigrateStrategy::MULTICOPY_MIGRATE_POLICY);
    EXPECT_EQ(VirtMigrateStrategy::MakeHamMigrateDecision("uuid", "node", 0, &strategy), VM_OK);
    EXPECT_EQ(strategy, static_cast<uint32_t>(MigrateStrategy::HAM_MIGRATE_POLICY));
    MOCKER(VirtMigrateStrategy::GetMigrateInfo).reset();
    MOCKER(UbseGetBool).reset();
    MOCKER(UbseVmGetNodeTopologyInfo).reset();
    MOCKER(UbseGetCurrentNodeInfo).reset();
    MOCKER(UbseMemDebtCircleCheck).reset();
}

} // namespace ubse::ut::vm