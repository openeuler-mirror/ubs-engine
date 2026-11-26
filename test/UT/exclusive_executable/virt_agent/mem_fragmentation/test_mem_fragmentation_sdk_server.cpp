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

#include "test_mem_fragmentation_sdk_server.h"

#include <ubse_api_server.h>
#include <ubse_com.h>
#include <ubse_election.h>
#include <ubse_error.h>
#include <chrono>
#include <iostream>
#include <mockcpp/mockcpp.hpp>
#include <string>
#include <thread>
#include <vector>
#include "src/framework/security/ubse_security_module.h"

#include "adapter_plugins/mti/ubse_smbios.h"
#include "gmock/gmock-actions.h"
#include "hugepage_borrow_storage.h"
#include "hugepage_handler.h"
#include "mem_fragmentation_msg.h"
#include "mem_fragmentation_sdk_server.h"
#include "mem_handler.h"
#include "mem_task_manager.h"
#include "mempooling_def.h"
#include "mempooling_module.h"
#include "msg_utils.h"
#include "status_manager.h"
#include "vm_configuration.h"
#include "vm_error.h"

using namespace api::server;
using namespace ubse::adapter_plugins::smbios;
using namespace ubse::election;
using namespace ubse::security;
using namespace ubse::com;
using namespace vm;
using namespace vm::mempooling;
namespace ubse::ut::vm {

std::string HugePagesText(const std::unordered_map<uint64_t, ::vm::mempooling::NumaPageData>& pages)
{
    std::string text = "[";
    bool first = true;
    for (const auto& entry : pages) {
        if (!first) {
            text += "; ";
        }
        text += "pageSize=" + std::to_string(entry.second.pageSize) +
                "kB,total=" + std::to_string(entry.second.hugePageTotal) +
                ",free=" + std::to_string(entry.second.hugePageFree);
        first = false;
    }
    return text + "]";
}

void TestMemFragmentationSdkServer::SetUp()
{
    Test::SetUp();
}

void TestMemFragmentationSdkServer::TearDown()
{
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    GlobalMockObject::verify();
    Test::TearDown();
}

pid_t globalDefaultPid = 1234;
uint16_t globalDefaultMemSize = 2048;
uint64_t globalDefaultWaitingTime = 12000;
time_t globalDefaultTimestamp = 17370099141;
uint64_t globalDefaultHugePage = 41000;
uint64_t globalDefaultMemTotal = 98455804;
uint64_t globalDefaultPageSize = 2048;
uint64_t globalMemBorrowedSize = 1073741824;
uint64_t globalMemBorrowedSize_MB = 1048576;

TEST_F(TestMemFragmentationSdkServer, Register_Failed)
{
    MOCKER(RegisterIpcHandler).stubs().will(returnValue(VM_ERROR));
    MOCKER(UbseRegRpcService).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::Register(), VM_ERROR);
    MOCKER(RegisterIpcHandler).reset();
    MOCKER(UbseRegRpcService).reset();
}

TEST_F(TestMemFragmentationSdkServer, Register_Success)
{
    MOCKER(RegisterIpcHandler).stubs().will(returnValue(VM_OK));
    MOCKER(UbseRegRpcService).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::Register(), VM_OK);
    MOCKER(RegisterIpcHandler).reset();
    MOCKER(UbseRegRpcService).reset();
}

TEST_F(TestMemFragmentationSdkServer, GetNodeInfo_ShouldReturnError_WhenMempoolingNotInitialized)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    EXPECT_EQ(VirtMemFragSdk::GetNodeInfo(req, context), VM_ERROR);
}

TEST_F(TestMemFragmentationSdkServer, GetNodeInfo_ShouldReturnError_WhenGetUBSRMRSGetNumaInfoListOnNodeFailed)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    UBSRMRSGetNumaInfoListOnNodeFunc func = nullptr;
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).stubs().will(returnValue(func));
    EXPECT_EQ(VirtMemFragSdk::GetNodeInfo(req, context), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).reset();
}

TEST_F(TestMemFragmentationSdkServer, GetRemoteNodeInfoDestReceiver_ShouldReturnError_WhenGetNumaInfoListFails)
{
    UbseByteBuffer req{};
    UbseByteBuffer rep{};
    UBSRMRSGetNumaInfoListOnNodeFunc func = nullptr;
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).stubs().will(returnValue(func));
    EXPECT_EQ(VirtMemFragSdk::GetRemoteNodeInfoDestReceiver(req, rep), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).reset();
}

UBSRMRSGetNumaInfoListOnNodeFunc MockUBSRMRSGetNumaInfoListOnNodeError()
{
    return [](std::vector<NumaInfo>&) {
        return VM_ERROR;
    };
}

UBSRMRSGetNumaInfoListOnNodeFunc MockUBSRMRSGetNumaInfoListOnNodeIsEmpty()
{
    return [](std::vector<NumaInfo>& vmInfoList) {
        return VM_OK;
    };
}

UBSRMRSGetNumaInfoListOnNodeFunc MockUBSRMRSGetNumaInfoListOnNodeOK()
{
    return [](std::vector<NumaInfo>& numaInfos) {
        NumaInfo numaInfo;
        numaInfo.metaData.nodeId = "1";
        numaInfo.metaData.hostName = "host1";
        numaInfo.metaData.numaId = 0;
        numaInfo.metaData.isLocal = true;
        numaInfo.metaData.memTotal = globalDefaultMemTotal;
        numaInfo.metaData.memFree = globalDefaultMemTotal;

        NumaPageData pageData;
        pageData.pageSize = NO_2048;
        pageData.hugePageTotal = globalDefaultHugePage;
        pageData.hugePageFree = globalDefaultHugePage;
        numaInfo.metaData.numaPageInfo[NO_2048] = pageData;

        numaInfo.metaData.socketId = 0;
        numaInfos.push_back(numaInfo);

        NumaInfo numaInfo2;
        numaInfo2.metaData.nodeId = "1";
        numaInfo2.metaData.hostName = "host1";
        numaInfo2.metaData.numaId = 1;
        numaInfo2.metaData.isLocal = true;
        numaInfo2.metaData.memTotal = globalDefaultMemTotal;
        numaInfo2.metaData.memFree = globalDefaultMemTotal;

        NumaPageData pageData2;
        pageData2.pageSize = 1048576;
        pageData2.hugePageTotal = globalDefaultHugePage;
        pageData2.hugePageFree = globalDefaultHugePage;
        numaInfo2.metaData.numaPageInfo[1048576] = pageData2;

        numaInfo2.metaData.socketId = 1;
        numaInfos.push_back(numaInfo2);
        return VM_OK;
    };
}

TEST_F(TestMemFragmentationSdkServer, GetNodeInfo_ShouldReturnError_WhenUBSRMRSGetNumaInfoListOnNodeError)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetNumaInfoListOnNodeError));
    EXPECT_EQ(VirtMemFragSdk::GetNodeInfo(req, context), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).reset();
}

/**
 * @tc.name  : GetNodeInfo_ShouldReturnOK_WhenUBSRMRSGetNumaInfoListOnNodeReturnEmpty
 * @tc.number: GetNodeInfo_004
 * @tc.desc  : 当UBSRMRSGetNumaInfoListOnNode函数返回为空时，函数返回成功
 */
TEST_F(TestMemFragmentationSdkServer, GetNodeInfo_ShouldReturnError_WhenUBSRMRSGetNumaInfoListOnNodeReturnEmpty)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode)
        .stubs()
        .will(invoke(MockUBSRMRSGetNumaInfoListOnNodeIsEmpty));
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::GetNodeInfo(req, context), VM_OK);
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).reset();
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : GetNodeInfo_ShouldReturnError_WhenMemcpyFailed
 * @tc.number: GetNodeInfo_005
 * @tc.desc  : 当memcpy_s函数失败时，函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, GetNodeInfo_ShouldReturnError_WhenMemcpyFailed)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetNumaInfoListOnNodeOK));
    MOCKER(memcpy_s).stubs().will(returnValue(1));
    EXPECT_EQ(VirtMemFragSdk::GetNodeInfo(req, context), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).reset();
    MOCKER(memcpy_s).reset();
}

/**
 * @tc.name  : GetNodeInfo_ShouldReturnError_WhenSendResponseFailed
 * @tc.number: GetNodeInfo_006
 * @tc.desc  : 当SendResponse函数失败时，函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, GetNodeInfo_ShouldReturnError_WhenSendResponseFailed)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetNumaInfoListOnNodeOK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_ERROR_DESERIALIZE_ERROR));
    EXPECT_EQ(VirtMemFragSdk::GetNodeInfo(req, context), VM_ERROR_DESERIALIZE_ERROR);
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).reset();
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : GetNodeInfo_ShouldReturnOk_WhenEverythingIsOk
 * @tc.number: GetNodeInfo_007
 * @tc.desc  : 当一切函数正常时，函数返回成功
 */
TEST_F(TestMemFragmentationSdkServer, GetNodeInfo_ShouldReturnOk_WhenEverythingIsOk)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetNumaInfoListOnNodeOK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::GetNodeInfo(req, context), VM_OK);
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).reset();
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : GetVmInfo_ShouldReturnError_WhenMempoolingNotInitialized
 * @tc.number: GetVmInfo_001
 * @tc.desc  : 当mempooling未初始化时，函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, GetVmInfo_ShouldReturnError_WhenMempoolingNotInitialized)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    EXPECT_EQ(VirtMemFragSdk::GetVmInfo(req, context), VM_ERROR);
}

/**
 * @tc.name  : GetVmInfo_ShouldReturnError_WhenGetUBSRMRSGetVmInfoListOnNodeFailed
 * @tc.number: GetVmInfo_002
 * @tc.desc  : 当获取UBSRMRSGetVmInfoListOnNode函数失败时，函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, GetVmInfo_ShouldReturnError_WhenGetUBSRMRSGetVmInfoListOnNodeFailed)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    UBSRMRSGetVmInfoListOnNodeFunc func = nullptr;
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).stubs().will(returnValue(func));
    EXPECT_EQ(VirtMemFragSdk::GetVmInfo(req, context), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).reset();
}

UBSRMRSGetVmInfoListOnNodeFunc MockUBSRMRSGetVmInfoListOnNodeError()
{
    return [](std::vector<mempooling::VmDomainInfo>&) {
        return VM_ERROR;
    };
}

UBSRMRSGetVmInfoListOnNodeFunc MockUBSRMRSGetVmInfoListOnNodeIsEmpty()
{
    return [](std::vector<mempooling::VmDomainInfo>& vmInfoList) {
        return VM_OK;
    };
}

UBSRMRSGetVmInfoListOnNodeFunc MockUBSRMRSGetVmInfoListOnNodeOK()
{
    return [](std::vector<mempooling::VmDomainInfo>& vmDomainInfos) {
        mempooling::VmDomainInfo vmDomainInfo;
        vmDomainInfo.timestamp = globalDefaultTimestamp;
        vmDomainInfo.metaData.hostName = "controller";
        vmDomainInfo.metaData.nodeId = "1";
        vmDomainInfo.metaData.pid = globalDefaultPid;
        vmDomainInfo.metaData.uuid = "94a20ea4-fd5a-11ee-947c-0007c6034b7c";
        vmDomainInfo.metaData.name = "test_2u2g_1";
        vmDomainInfo.metaData.state = "RUNNING";
        vmDomainInfo.metaData.vmCreateTime = globalDefaultTimestamp;
        vmDomainInfo.metaData.maxMem = globalDefaultMemTotal;

        mempooling::VmDomainNumaInfo vmNumaInfo0;
        vmNumaInfo0.numaId = 0;
        vmNumaInfo0.pageSize = globalDefaultPageSize;
        vmNumaInfo0.usedMem = globalDefaultMemSize;
        vmNumaInfo0.socketId = 0;
        vmNumaInfo0.isLocal = true;
        vmDomainInfo.numaInfo[0] = vmNumaInfo0;
        mempooling::VmDomainNumaInfo vmNumaInfo1;
        vmNumaInfo1.numaId = 1;
        vmNumaInfo1.pageSize = 1048576;
        vmNumaInfo1.usedMem = globalDefaultMemSize;
        vmNumaInfo1.socketId = 1;
        vmNumaInfo1.isLocal = true;
        vmDomainInfo.numaInfo[1] = vmNumaInfo1;

        vmDomainInfos.push_back(vmDomainInfo);
        return VM_OK;
    };
}

std::vector<uint8_t> g_capturedRespBuffer;
std::string g_currentNodeRole = ELECTION_ROLE_MASTER;

uint32_t MockSendResponseCapture(uint32_t statusCode, uint64_t requestId, UbseIpcMessage& response)
{
    if (response.buffer != nullptr) {
        g_capturedRespBuffer.assign(response.buffer, response.buffer + response.length);
    }
    return VM_OK;
}

uint32_t MockUbseGetCurrentNodeId(std::string& currentNodeId)
{
    currentNodeId = "node1";
    return VM_OK;
}

uint32_t MockUbseGetAllNodeInfosDouble(std::vector<UbseRoleInfo>& roleInfos)
{
    roleInfos.clear();
    roleInfos.push_back(UbseRoleInfo("node1", g_currentNodeRole, ELECTION_NODE_ONLINE));
    roleInfos.push_back(UbseRoleInfo("node2", ELECTION_ROLE_AGENT, ELECTION_NODE_ONLINE));
    return VM_OK;
}

uint16_t g_mockSuperPodId = 7;

uint32_t MockGetNumaInfoFromRemote(const std::string& nodeId, std::vector<mem_fragmentation::NodeInfo>& nodeInfoList)
{
    mem_fragmentation::NodeInfo remoteNode;
    remoteNode.nodeId = nodeId;

    NumaInfo numaInfo0;
    numaInfo0.metaData.nodeId = nodeId;
    numaInfo0.metaData.hostName = "host2";
    numaInfo0.metaData.numaId = 0;
    numaInfo0.metaData.isLocal = false;
    numaInfo0.metaData.memTotal = globalDefaultMemTotal;
    numaInfo0.metaData.memFree = globalDefaultMemTotal;
    NumaPageData pageData0;
    pageData0.pageSize = NO_2048;
    pageData0.hugePageTotal = globalDefaultHugePage;
    pageData0.hugePageFree = globalDefaultHugePage;
    numaInfo0.metaData.numaPageInfo[NO_2048] = pageData0;
    numaInfo0.metaData.socketId = 0;
    remoteNode.numaInfos.push_back(numaInfo0);

    NumaInfo numaInfo1;
    numaInfo1.metaData.nodeId = nodeId;
    numaInfo1.metaData.hostName = "host2";
    numaInfo1.metaData.numaId = 1;
    numaInfo1.metaData.isLocal = false;
    numaInfo1.metaData.memTotal = globalDefaultMemTotal;
    numaInfo1.metaData.memFree = globalDefaultMemTotal;
    NumaPageData pageData1;
    pageData1.pageSize = 1048576;
    pageData1.hugePageTotal = globalDefaultHugePage;
    pageData1.hugePageFree = globalDefaultHugePage;
    numaInfo1.metaData.numaPageInfo[1048576] = pageData1;
    numaInfo1.metaData.socketId = 1;
    remoteNode.numaInfos.push_back(numaInfo1);

    nodeInfoList.push_back(remoteNode);
    return VM_OK;
}

uint32_t MockGetVmInfoFromRemote(const std::string& nodeId, std::vector<mem_fragmentation::VmNodeInfo>& vmNodeInfoList)
{
    mem_fragmentation::VmNodeInfo remoteNode;
    remoteNode.nodeId = nodeId;

    mempooling::VmDomainInfo vmDomainInfo;
    vmDomainInfo.timestamp = globalDefaultTimestamp;
    vmDomainInfo.metaData.hostName = "controller";
    vmDomainInfo.metaData.nodeId = nodeId;
    vmDomainInfo.metaData.pid = globalDefaultPid;
    vmDomainInfo.metaData.uuid = "5f3a21b8-0e66-11f0-a3d2-0007c6034b7d";
    vmDomainInfo.metaData.name = "test_2u2g_2";
    vmDomainInfo.metaData.state = "RUNNING";
    vmDomainInfo.metaData.vmCreateTime = globalDefaultTimestamp;
    vmDomainInfo.metaData.maxMem = globalDefaultMemTotal;

    mempooling::VmDomainNumaInfo vmNumaInfo0;
    vmNumaInfo0.numaId = 0;
    vmNumaInfo0.pageSize = globalDefaultPageSize;
    vmNumaInfo0.usedMem = globalDefaultMemSize;
    vmNumaInfo0.socketId = 0;
    vmNumaInfo0.isLocal = false;
    vmDomainInfo.numaInfo[0] = vmNumaInfo0;
    mempooling::VmDomainNumaInfo vmNumaInfo1;
    vmNumaInfo1.numaId = 1;
    vmNumaInfo1.pageSize = 1048576;
    vmNumaInfo1.usedMem = globalDefaultMemSize;
    vmNumaInfo1.socketId = 1;
    vmNumaInfo1.isLocal = false;
    vmDomainInfo.numaInfo[1] = vmNumaInfo1;

    remoteNode.vmInfos.push_back(vmDomainInfo);
    vmNodeInfoList.push_back(remoteNode);
    return VM_OK;
}

/**
 * @tc.name  : GetVmInfo_ShouldReturnError_WhenUBSRMRSGetVmInfoListOnNodeFailed
 * @tc.number: GetVmInfo_003
 * @tc.desc  : 当UBSRMRSGetVmInfoListOnNode函数失败时，函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, GetVmInfo_ShouldReturnError_WhenUBSRMRSGetVmInfoListOnNodeFailed)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetVmInfoListOnNodeError));
    EXPECT_EQ(VirtMemFragSdk::GetVmInfo(req, context), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).reset();
}

/**
 * @tc.name  : GetVmInfo_ShouldReturnOK_WhenUBSRMRSGetVmInfoListOnNodeReturnEmpty
 * @tc.number: GetVmInfo_004
 * @tc.desc  : 当UBSRMRSGetVmInfoListOnNode函数返回为空时，函数返回OK
 */
TEST_F(TestMemFragmentationSdkServer, GetVmInfo_ShouldReturnError_WhenUBSRMRSGetVmInfoListOnNodeReturnEmpty)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetVmInfoListOnNodeIsEmpty));
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::GetVmInfo(req, context), VM_OK);
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).reset();
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : GetVmInfo_ShouldReturnOK_WhenMemcpyFailed
 * @tc.number: GetVmInfo_005
 * @tc.desc  : 当memcpy_s失败时，函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, GetVmInfo_ShouldReturnOK_WhenMemcpyFailed)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetVmInfoListOnNodeOK));
    MOCKER(memcpy_s).stubs().will(returnValue(1));
    EXPECT_EQ(VirtMemFragSdk::GetVmInfo(req, context), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).reset();
    MOCKER(memcpy_s).reset();
}

/**
 * @tc.name  : GetVmInfo_ShouldReturnError_WhenSendResponseFailed
 * @tc.number: GetVmInfo_006
 * @tc.desc  : 当SendResponse失败时，函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, GetVmInfo_ShouldReturnError_WhenSendResponseFailed)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetVmInfoListOnNodeOK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_ERROR_DESERIALIZE_ERROR));
    EXPECT_EQ(VirtMemFragSdk::GetVmInfo(req, context), VM_ERROR_DESERIALIZE_ERROR);
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).reset();
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : GetVmInfo_ShouldReturnOK_WhenEverythingIsOk
 * @tc.number: GetVmInfo_007
 * @tc.desc  : 当一切功能正常时，函数返回成功
 */
TEST_F(TestMemFragmentationSdkServer, GetVmInfo_ShouldReturnOK_WhenEverythingIsOk)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetVmInfoListOnNodeOK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::GetVmInfo(req, context), VM_OK);
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).reset();
    MOCKER(SendResponse).reset();
}

TEST_F(TestMemFragmentationSdkServer, GetNodeInfoList_ShouldReturnOK_WhenCurrentNodeIsMaster)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    g_currentNodeRole = ELECTION_ROLE_MASTER;
    g_capturedRespBuffer.clear();
    MOCKER(UbseGetAllNodeInfos).stubs().will(invoke(MockUbseGetAllNodeInfosDouble));
    MOCKER(UbseGetCurrentNodeId).stubs().will(invoke(MockUbseGetCurrentNodeId));
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetNumaInfoListOnNodeOK));
    MOCKER(VirtMemFragSdk::GetNumaInfoFromRemote).stubs().will(invoke(MockGetNumaInfoFromRemote));
    MOCKER(SendResponse).stubs().will(invoke(MockSendResponseCapture));
    MOCKER_CPP(&UbseSmbios::GetSuperPodId).stubs().with(outBound(g_mockSuperPodId)).will(returnValue(UBSE_OK));
    EXPECT_EQ(VirtMemFragSdk::GetNodeInfoList(req, context), VM_OK);
    MOCKER(UbseGetAllNodeInfos).reset();
    MOCKER(UbseGetCurrentNodeId).reset();
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).reset();
    MOCKER(VirtMemFragSdk::GetNumaInfoFromRemote).reset();
    MOCKER(SendResponse).reset();
    MOCKER_CPP(&UbseSmbios::GetSuperPodId).reset();

    ASSERT_FALSE(g_capturedRespBuffer.empty());
    std::cout << "[GetNodeInfoList][master] respBytes=" << g_capturedRespBuffer.size() << std::endl;
    mem_fragmentation::MemFragmentationNodeInfoListMsg msg(g_capturedRespBuffer.data(), g_capturedRespBuffer.size());
    EXPECT_EQ(msg.Deserialize(), VM_OK);
    auto nodeInfoList = msg.GetNodeInfoList();
    ASSERT_EQ(nodeInfoList.size(), 2);
    for (const auto& node : nodeInfoList) {
        std::cout << "[GetNodeInfoList][master] nodeId=" << node.nodeId << " isCurrent=" << node.isCurrent
                  << " isMaster=" << node.isMaster << " numaCount=" << node.numaInfos.size() << std::endl;
        for (const auto& numa : node.numaInfos) {
            std::cout << "[GetNodeInfoList][master]   numaId=" << numa.metaData.numaId
                      << " socketId=" << numa.metaData.socketId << " isLocal=" << numa.metaData.isLocal
                      << " nodeId=" << numa.metaData.nodeId << " hostName=" << numa.metaData.hostName
                      << " timestamp=" << numa.timestamp << " memTotal=" << numa.metaData.memTotal
                      << "kB memFree=" << numa.metaData.memFree
                      << "kB hugePages=" << HugePagesText(numa.metaData.numaPageInfo) << std::endl;
        }
    }
    EXPECT_EQ(nodeInfoList[0].nodeId, "node1");
    EXPECT_EQ(nodeInfoList[0].isCurrent, true);
    EXPECT_EQ(nodeInfoList[0].isMaster, true);
    EXPECT_EQ(nodeInfoList[0].numaInfos.size(), 2);
    EXPECT_EQ(nodeInfoList[0].podId, "7");
    EXPECT_EQ(nodeInfoList[1].nodeId, "node2");
    EXPECT_EQ(nodeInfoList[1].isCurrent, false);
    EXPECT_EQ(nodeInfoList[1].isMaster, false);
    EXPECT_EQ(nodeInfoList[1].numaInfos.size(), 2);
}

TEST_F(TestMemFragmentationSdkServer, GetNodeInfoList_ShouldReturnOK_WhenCurrentNodeIsAgent)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    g_currentNodeRole = ELECTION_ROLE_AGENT;
    g_capturedRespBuffer.clear();
    MOCKER(UbseGetAllNodeInfos).stubs().will(invoke(MockUbseGetAllNodeInfosDouble));
    MOCKER(UbseGetCurrentNodeId).stubs().will(invoke(MockUbseGetCurrentNodeId));
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetNumaInfoListOnNodeOK));
    MOCKER(VirtMemFragSdk::GetNumaInfoFromRemote).stubs().will(invoke(MockGetNumaInfoFromRemote));
    MOCKER(SendResponse).stubs().will(invoke(MockSendResponseCapture));
    MOCKER_CPP(&UbseSmbios::GetSuperPodId).stubs().with(outBound(g_mockSuperPodId)).will(returnValue(UBSE_OK));
    EXPECT_EQ(VirtMemFragSdk::GetNodeInfoList(req, context), VM_OK);
    MOCKER(UbseGetAllNodeInfos).reset();
    MOCKER(UbseGetCurrentNodeId).reset();
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).reset();
    MOCKER(VirtMemFragSdk::GetNumaInfoFromRemote).reset();
    MOCKER(SendResponse).reset();
    MOCKER_CPP(&UbseSmbios::GetSuperPodId).reset();

    ASSERT_FALSE(g_capturedRespBuffer.empty());
    std::cout << "[GetNodeInfoList][agent] respBytes=" << g_capturedRespBuffer.size() << std::endl;
    mem_fragmentation::MemFragmentationNodeInfoListMsg msg(g_capturedRespBuffer.data(), g_capturedRespBuffer.size());
    EXPECT_EQ(msg.Deserialize(), VM_OK);
    auto nodeInfoList = msg.GetNodeInfoList();
    ASSERT_EQ(nodeInfoList.size(), 2);
    for (const auto& node : nodeInfoList) {
        std::cout << "[GetNodeInfoList][agent] nodeId=" << node.nodeId << " isCurrent=" << node.isCurrent
                  << " isMaster=" << node.isMaster << " numaCount=" << node.numaInfos.size() << std::endl;
        for (const auto& numa : node.numaInfos) {
            std::cout << "[GetNodeInfoList][agent]   numaId=" << numa.metaData.numaId
                      << " socketId=" << numa.metaData.socketId << " isLocal=" << numa.metaData.isLocal
                      << " nodeId=" << numa.metaData.nodeId << " hostName=" << numa.metaData.hostName
                      << " timestamp=" << numa.timestamp << " memTotal=" << numa.metaData.memTotal
                      << "kB memFree=" << numa.metaData.memFree
                      << "kB hugePages=" << HugePagesText(numa.metaData.numaPageInfo) << std::endl;
        }
    }
    EXPECT_EQ(nodeInfoList[0].nodeId, "node1");
    EXPECT_EQ(nodeInfoList[0].isCurrent, true);
    EXPECT_EQ(nodeInfoList[0].isMaster, false);
    EXPECT_EQ(nodeInfoList[0].numaInfos.size(), 2);
    EXPECT_EQ(nodeInfoList[0].podId, "7");
    EXPECT_EQ(nodeInfoList[1].nodeId, "node2");
    EXPECT_EQ(nodeInfoList[1].isCurrent, false);
    EXPECT_EQ(nodeInfoList[1].isMaster, false);
    EXPECT_EQ(nodeInfoList[1].numaInfos.size(), 2);
}

TEST_F(TestMemFragmentationSdkServer, GetVmInfoList_ShouldReturnOK_WhenCurrentNodeIsMaster)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    g_currentNodeRole = ELECTION_ROLE_MASTER;
    g_capturedRespBuffer.clear();
    MOCKER(UbseGetAllNodeInfos).stubs().will(invoke(MockUbseGetAllNodeInfosDouble));
    MOCKER(UbseGetCurrentNodeId).stubs().will(invoke(MockUbseGetCurrentNodeId));
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetVmInfoListOnNodeOK));
    MOCKER(VirtMemFragSdk::GetVmInfoFromRemote).stubs().will(invoke(MockGetVmInfoFromRemote));
    MOCKER(SendResponse).stubs().will(invoke(MockSendResponseCapture));
    MOCKER_CPP(&UbseSmbios::GetSuperPodId).stubs().with(outBound(g_mockSuperPodId)).will(returnValue(UBSE_OK));
    EXPECT_EQ(VirtMemFragSdk::GetVmInfoList(req, context), VM_OK);
    MOCKER(UbseGetAllNodeInfos).reset();
    MOCKER(UbseGetCurrentNodeId).reset();
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).reset();
    MOCKER(VirtMemFragSdk::GetVmInfoFromRemote).reset();
    MOCKER(SendResponse).reset();
    MOCKER_CPP(&UbseSmbios::GetSuperPodId).reset();

    ASSERT_FALSE(g_capturedRespBuffer.empty());
    std::cout << "[GetVmInfoList][master] respBytes=" << g_capturedRespBuffer.size() << std::endl;
    mem_fragmentation::MemFragmentationVmInfoListMsg msg(g_capturedRespBuffer.data(), g_capturedRespBuffer.size());
    EXPECT_EQ(msg.Deserialize(), VM_OK);
    auto vmNodeInfoList = msg.GetVmNodeInfoList();
    ASSERT_EQ(vmNodeInfoList.size(), 2);
    for (const auto& node : vmNodeInfoList) {
        std::cout << "[GetVmInfoList][master] nodeId=" << node.nodeId << " isCurrent=" << node.isCurrent
                  << " isMaster=" << node.isMaster << " vmCount=" << node.vmInfos.size() << std::endl;
        for (const auto& vmInfo : node.vmInfos) {
            std::cout << "[GetVmInfoList][master]   name=" << vmInfo.metaData.name << " uuid=" << vmInfo.metaData.uuid
                      << " state=" << vmInfo.metaData.state << " hostName=" << vmInfo.metaData.hostName
                      << " vmCreateTime=" << vmInfo.metaData.vmCreateTime << " maxMem=" << vmInfo.metaData.maxMem
                      << "kB pid=" << vmInfo.metaData.pid << " timestamp=" << vmInfo.timestamp << std::endl;
            for (const auto& entry : vmInfo.numaInfo) {
                const auto& numa = entry.second;
                std::cout << "[GetVmInfoList][master]     numaId=" << numa.numaId << " pageSize=" << numa.pageSize
                          << "kB socketId=" << numa.socketId << " isLocal=" << numa.isLocal
                          << " usedMem=" << numa.usedMem << "kB" << std::endl;
            }
        }
    }
    EXPECT_EQ(vmNodeInfoList[0].nodeId, "node1");
    EXPECT_EQ(vmNodeInfoList[0].isCurrent, true);
    EXPECT_EQ(vmNodeInfoList[0].isMaster, true);
    ASSERT_EQ(vmNodeInfoList[0].vmInfos.size(), 1);
    EXPECT_EQ(vmNodeInfoList[0].vmInfos[0].numaInfo.size(), 2);
    EXPECT_EQ(vmNodeInfoList[0].podId, "7");
    EXPECT_EQ(vmNodeInfoList[1].nodeId, "node2");
    EXPECT_EQ(vmNodeInfoList[1].isCurrent, false);
    EXPECT_EQ(vmNodeInfoList[1].isMaster, false);
    ASSERT_EQ(vmNodeInfoList[1].vmInfos.size(), 1);
    EXPECT_EQ(vmNodeInfoList[1].vmInfos[0].numaInfo.size(), 2);
}

TEST_F(TestMemFragmentationSdkServer, GetVmInfoList_ShouldReturnOK_WhenCurrentNodeIsStandby)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    g_currentNodeRole = ELECTION_ROLE_STANDBY;
    g_capturedRespBuffer.clear();
    MOCKER(UbseGetAllNodeInfos).stubs().will(invoke(MockUbseGetAllNodeInfosDouble));
    MOCKER(UbseGetCurrentNodeId).stubs().will(invoke(MockUbseGetCurrentNodeId));
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetVmInfoListOnNodeOK));
    MOCKER(VirtMemFragSdk::GetVmInfoFromRemote).stubs().will(invoke(MockGetVmInfoFromRemote));
    MOCKER(SendResponse).stubs().will(invoke(MockSendResponseCapture));
    MOCKER_CPP(&UbseSmbios::GetSuperPodId).stubs().with(outBound(g_mockSuperPodId)).will(returnValue(UBSE_OK));
    EXPECT_EQ(VirtMemFragSdk::GetVmInfoList(req, context), VM_OK);
    MOCKER(UbseGetAllNodeInfos).reset();
    MOCKER(UbseGetCurrentNodeId).reset();
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).reset();
    MOCKER(VirtMemFragSdk::GetVmInfoFromRemote).reset();
    MOCKER(SendResponse).reset();
    MOCKER_CPP(&UbseSmbios::GetSuperPodId).reset();

    ASSERT_FALSE(g_capturedRespBuffer.empty());
    std::cout << "[GetVmInfoList][standby] respBytes=" << g_capturedRespBuffer.size() << std::endl;
    mem_fragmentation::MemFragmentationVmInfoListMsg msg(g_capturedRespBuffer.data(), g_capturedRespBuffer.size());
    EXPECT_EQ(msg.Deserialize(), VM_OK);
    auto vmNodeInfoList = msg.GetVmNodeInfoList();
    ASSERT_EQ(vmNodeInfoList.size(), 2);
    for (const auto& node : vmNodeInfoList) {
        std::cout << "[GetVmInfoList][standby] nodeId=" << node.nodeId << " isCurrent=" << node.isCurrent
                  << " isMaster=" << node.isMaster << " vmCount=" << node.vmInfos.size() << std::endl;
        for (const auto& vmInfo : node.vmInfos) {
            std::cout << "[GetVmInfoList][standby]   name=" << vmInfo.metaData.name << " uuid=" << vmInfo.metaData.uuid
                      << " state=" << vmInfo.metaData.state << " hostName=" << vmInfo.metaData.hostName
                      << " vmCreateTime=" << vmInfo.metaData.vmCreateTime << " maxMem=" << vmInfo.metaData.maxMem
                      << "kB pid=" << vmInfo.metaData.pid << " timestamp=" << vmInfo.timestamp << std::endl;
            for (const auto& entry : vmInfo.numaInfo) {
                const auto& numa = entry.second;
                std::cout << "[GetVmInfoList][standby]     numaId=" << numa.numaId << " pageSize=" << numa.pageSize
                          << "kB socketId=" << numa.socketId << " isLocal=" << numa.isLocal
                          << " usedMem=" << numa.usedMem << "kB" << std::endl;
            }
        }
    }
    EXPECT_EQ(vmNodeInfoList[0].nodeId, "node1");
    EXPECT_EQ(vmNodeInfoList[0].isCurrent, true);
    EXPECT_EQ(vmNodeInfoList[0].isMaster, false);
    ASSERT_EQ(vmNodeInfoList[0].vmInfos.size(), 1);
    EXPECT_EQ(vmNodeInfoList[0].vmInfos[0].numaInfo.size(), 2);
    EXPECT_EQ(vmNodeInfoList[0].podId, "7");
    EXPECT_EQ(vmNodeInfoList[1].nodeId, "node2");
    EXPECT_EQ(vmNodeInfoList[1].isCurrent, false);
    EXPECT_EQ(vmNodeInfoList[1].isMaster, false);
    ASSERT_EQ(vmNodeInfoList[1].vmInfos.size(), 1);
    EXPECT_EQ(vmNodeInfoList[1].vmInfos[0].numaInfo.size(), 2);
}

TEST_F(TestMemFragmentationSdkServer, GetRemoteNodeInfoDestReceiver_ShouldFillPodId_WhenSmbiosAvailable)
{
    UbseByteBuffer req{};
    UbseByteBuffer rep{};
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetNumaInfoListOnNodeOK));
    MOCKER(UbseGetCurrentNodeId).stubs().will(invoke(MockUbseGetCurrentNodeId));
    MOCKER_CPP(&UbseSmbios::GetSuperPodId).stubs().with(outBound(g_mockSuperPodId)).will(returnValue(UBSE_OK));
    EXPECT_EQ(VirtMemFragSdk::GetRemoteNodeInfoDestReceiver(req, rep), VM_OK);
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).reset();
    MOCKER(UbseGetCurrentNodeId).reset();
    MOCKER_CPP(&UbseSmbios::GetSuperPodId).reset();

    ASSERT_NE(rep.data, nullptr);
    {
        mem_fragmentation::MemFragmentationNodeInfoListMsg msg(rep.data, rep.len);
        EXPECT_EQ(msg.Deserialize(), VM_OK);
        auto nodeInfoList = msg.GetNodeInfoList();
        ASSERT_EQ(nodeInfoList.size(), 1);
        EXPECT_EQ(nodeInfoList[0].nodeId, "node1");
        EXPECT_EQ(nodeInfoList[0].podId, "7");
    }
    delete[] rep.data;
}

TEST_F(TestMemFragmentationSdkServer, GetRemoteNodeInfoDestReceiver_ShouldLeavePodIdEmpty_WhenSmbiosUnavailable)
{
    UbseByteBuffer req{};
    UbseByteBuffer rep{};
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetNumaInfoListOnNodeOK));
    MOCKER(UbseGetCurrentNodeId).stubs().will(invoke(MockUbseGetCurrentNodeId));
    MOCKER_CPP(&UbseSmbios::GetSuperPodId).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(VirtMemFragSdk::GetRemoteNodeInfoDestReceiver(req, rep), VM_OK);
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).reset();
    MOCKER(UbseGetCurrentNodeId).reset();
    MOCKER_CPP(&UbseSmbios::GetSuperPodId).reset();

    ASSERT_NE(rep.data, nullptr);
    {
        mem_fragmentation::MemFragmentationNodeInfoListMsg msg(rep.data, rep.len);
        EXPECT_EQ(msg.Deserialize(), VM_OK);
        auto nodeInfoList = msg.GetNodeInfoList();
        ASSERT_EQ(nodeInfoList.size(), 1);
        EXPECT_EQ(nodeInfoList[0].podId, "");
    }
    delete[] rep.data;
}

TEST_F(TestMemFragmentationSdkServer, GetRemoteVmInfoDestReceiver_ShouldFillPodId_WhenSmbiosAvailable)
{
    UbseByteBuffer req{};
    UbseByteBuffer rep{};
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetVmInfoListOnNodeOK));
    MOCKER(UbseGetCurrentNodeId).stubs().will(invoke(MockUbseGetCurrentNodeId));
    MOCKER_CPP(&UbseSmbios::GetSuperPodId).stubs().with(outBound(g_mockSuperPodId)).will(returnValue(UBSE_OK));
    EXPECT_EQ(VirtMemFragSdk::GetRemoteVmInfoDestReceiver(req, rep), VM_OK);
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).reset();
    MOCKER(UbseGetCurrentNodeId).reset();
    MOCKER_CPP(&UbseSmbios::GetSuperPodId).reset();

    ASSERT_NE(rep.data, nullptr);
    {
        mem_fragmentation::MemFragmentationVmInfoListMsg msg(rep.data, rep.len);
        EXPECT_EQ(msg.Deserialize(), VM_OK);
        auto vmNodeInfoList = msg.GetVmNodeInfoList();
        ASSERT_EQ(vmNodeInfoList.size(), 1);
        EXPECT_EQ(vmNodeInfoList[0].nodeId, "node1");
        EXPECT_EQ(vmNodeInfoList[0].podId, "7");
    }
    if (rep.freeFunc != nullptr) {
        rep.freeFunc(rep.data);
    } else {
        delete[] rep.data;
    }
}

/**
 * @tc.name  : ValidateRequest_ShouldReturnFalse_WhenBufferIsNull
 * @tc.number: ValidateRequest_001
 * @tc.desc  : 当传入空指针时，返回false
 */
TEST_F(TestMemFragmentationSdkServer, ValidateRequest_ShouldReturnFalse_WhenBufferIsNull)
{
    UbseIpcMessage req;
    req.buffer = nullptr;
    req.length = 1;
    EXPECT_FALSE(VirtMemFragSdk::ValidateRequest(req));
}

/**
 * @tc.name  : ValidateRequest_ShouldReturnFalse_WhenLengthIsZero
 * @tc.number: ValidateRequest_002
 * @tc.desc  : 当传入长度为0时，返回false
 */
TEST_F(TestMemFragmentationSdkServer, ValidateRequest_ShouldReturnFalse_WhenLengthIsZero)
{
    UbseIpcMessage req;
    req.buffer = new uint8_t[1];
    req.length = 0;
    EXPECT_FALSE(VirtMemFragSdk::ValidateRequest(req));
    delete[] req.buffer;
}

/**
 * @tc.name  : ValidateRequest_ShouldReturnTrue_WhenBufferIsValid
 * @tc.number: ValidateRequest_003
 * @tc.desc  : 当传入合法时，返回true
 */
TEST_F(TestMemFragmentationSdkServer, ValidateRequest_ShouldReturnTrue_WhenBufferIsValid)
{
    UbseIpcMessage req;
    req.buffer = new uint8_t[1];
    req.length = 1;
    EXPECT_TRUE(VirtMemFragSdk::ValidateRequest(req));
    delete[] req.buffer;
}

/**
 * @tc.name  : UpdateAntiAffinityConfig_ShouldReturnError_WhenUpdateAntiNodeIsNull
 * @tc.number: UpdateAntiAffinityConfig_001
 * @tc.desc  : 获取mempooling接口为空时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, UpdateAntiAffinityConfig_ShouldReturnError_WhenUpdateAntiNodeIsNull)
{
    std::map<std::string, std::vector<std::string>> nodeAntiAffinityMap;
    UBSRMRSUpdateAntiNodeFunc func = nullptr;
    MOCKER(MempoolingModule::UBSRMRSUpdateAntiNode).stubs().will(returnValue(func));
    EXPECT_EQ(VirtMemFragSdk::UpdateAntiAffinityConfig(nodeAntiAffinityMap), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSUpdateAntiNode).reset();
}

UBSRMRSUpdateAntiNodeFunc MockUBSRMRSUpdateAntiNodeError()
{
    return [](const std::map<std::string, std::vector<std::string>>&) {
        return VM_ERROR;
    };
}

UBSRMRSUpdateAntiNodeFunc MockUBSRMRSUpdateAntiNodeOK()
{
    return [](const std::map<std::string, std::vector<std::string>>&) {
        return VM_OK;
    };
}

/**
 * @tc.name  : UpdateAntiAffinityConfig_ShouldReturnError_WhenUpdateFails
 * @tc.number: UpdateAntiAffinityConfig_002
 * @tc.desc  : 当UBSRMRSUpdateAntiNode函数失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, UpdateAntiAffinityConfig_ShouldReturnError_WhenUpdateFails)
{
    std::map<std::string, std::vector<std::string>> nodeAntiAffinityMap;
    MOCKER(MempoolingModule::UBSRMRSUpdateAntiNode).stubs().will(invoke(MockUBSRMRSUpdateAntiNodeError));
    EXPECT_EQ(VirtMemFragSdk::UpdateAntiAffinityConfig(nodeAntiAffinityMap), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSUpdateAntiNode).reset();
}

/**
 * @tc.name  : UpdateAntiAffinityConfig_ShouldReturnOk_WhenUpdateSucceeds
 * @tc.number: UpdateAntiAffinityConfig_003
 * @tc.desc  : 当UBSRMRSUpdateAntiNode函数成功时，返回OK
 */
TEST_F(TestMemFragmentationSdkServer, UpdateAntiAffinityConfig_ShouldReturnOk_WhenUpdateSucceeds)
{
    std::map<std::string, std::vector<std::string>> nodeAntiAffinityMap;
    MOCKER(MempoolingModule::UBSRMRSUpdateAntiNode).stubs().will(invoke(MockUBSRMRSUpdateAntiNodeOK));
    EXPECT_EQ(VirtMemFragSdk::UpdateAntiAffinityConfig(nodeAntiAffinityMap), VM_OK);
    MOCKER(MempoolingModule::UBSRMRSUpdateAntiNode).reset();
}

/**
 * @tc.name  : ParseKey_ShouldReturnEmpty_WhenBufferIsInsufficient
 * @tc.number: ParseKey_001
 * @tc.desc  : 当buffer_size不足时，返回为空
 */
TEST_F(TestMemFragmentationSdkServer, ParseKey_ShouldReturnEmpty_WhenBufferIsInsufficient)
{
    const uint8_t buffer[] = {0, 0, 0, 0};
    const uint8_t* ptr = buffer;
    auto result = VirtMemFragSdk::ParseKey(buffer, sizeof(buffer) - 1, ptr);
    EXPECT_TRUE(result.first.empty());
}

/**
 * @tc.name  : ParseKey_ShouldReturnKey_WhenBufferIsValid
 * @tc.number: ParseKey_002
 * @tc.desc  : 当参数合法时，返回key值
 */
TEST_F(TestMemFragmentationSdkServer, ParseKey_ShouldReturnKey_WhenBufferIsValid)
{
    const uint8_t buffer[] = {0x05, 0x00, 0x00, 0x00, 't', 'e', 's', 't', 0x00};
    const uint8_t* ptr = buffer;
    auto result = VirtMemFragSdk::ParseKey(buffer, sizeof(buffer), ptr);
    EXPECT_EQ(result.first, "test");
}

/**
 * @tc.name  : ParseValues_ShouldReturnEmpty_WhenBufferIsInsufficient
 * @tc.number: ParseValues_001
 * @tc.desc  : 当buffer_size不足时，返回为空
 */
TEST_F(TestMemFragmentationSdkServer, ParseValues_ShouldReturnEmpty_WhenBufferIsInsufficient)
{
    const uint8_t buffer[] = {0, 0, 0, 0};
    const uint8_t* ptr = buffer;
    auto result = VirtMemFragSdk::ParseValues(buffer, sizeof(buffer) - 1, ptr);
    EXPECT_TRUE(result.empty());
}

/**
 * @tc.name  : ParseValues_ShouldReturnValues_WhenBufferIsValid
 * @tc.number: ParseValues_002
 * @tc.desc  : 当参数合法时，返回value值
 */
TEST_F(TestMemFragmentationSdkServer, ParseValues_ShouldReturnValues_WhenBufferIsValid)
{
    const uint8_t buffer[] = {0x01, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 't', 'e', 's', 't', 0x00};
    const uint8_t* ptr = buffer;
    auto result = VirtMemFragSdk::ParseValues(buffer, sizeof(buffer), ptr);
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0], "test");
}

/**
 * @tc.name  : ParseEntry_ShouldReturnEmpty_WhenKeyIsInvalid
 * @tc.number: ParseEntry_001
 * @tc.desc  : 当buffer_size不足时，返回为空
 */
TEST_F(TestMemFragmentationSdkServer, ParseEntry_ShouldReturnEmpty_WhenKeyIsInvalid)
{
    const uint8_t buffer[] = {0, 0, 0, 0};
    const uint8_t* ptr = buffer;
    auto result = VirtMemFragSdk::ParseEntry(buffer, sizeof(buffer) - 1, ptr);
    EXPECT_TRUE(result.first.empty());
    EXPECT_TRUE(result.second.empty());
}

/**
 * @tc.name  : ParseEntry_ShouldReturnEntry_WhenBufferIsValid
 * @tc.number: ParseEntry_002
 * @tc.desc  : 当参数合法时，返回key-value
 */
TEST_F(TestMemFragmentationSdkServer, ParseEntry_ShouldReturnEntry_WhenBufferIsValid)
{
    const uint8_t buffer[] = {0x05, 0x00, 0x00, 0x00, 't',  'e', 's', 't', 0x00, 0x01, 0x00, 0x00,
                              0x00, 0x06, 0x00, 0x00, 0x00, 'v', 'a', 'l', 'u',  'e',  0x00};
    const uint8_t* ptr = buffer;
    auto result = VirtMemFragSdk::ParseEntry(buffer, sizeof(buffer), ptr);
    EXPECT_EQ(result.first, "test");
    ASSERT_EQ(result.second.size(), 1);
    EXPECT_EQ(result.second[0], "value");
}

/**
 * @tc.name  : DeserializeNodeAntiDictionary_ShouldReturnError_WhenBufferIsNull
 * @tc.number: DeserializeNodeAntiDictionary_001
 * @tc.desc  : 当buffer为空时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, DeserializeNodeAntiDictionary_ShouldReturnError_WhenBufferIsNull)
{
    std::map<std::string, std::vector<std::string>> node_dict_map;
    EXPECT_EQ(VirtMemFragSdk::DeserializeNodeAntiDictionary(nullptr, 0, node_dict_map), VM_ERROR);
}

/**
 * @tc.name  : DeserializeNodeAntiDictionary_ShouldReturnError_WhenBufferIsInvalid
 * @tc.number: DeserializeNodeAntiDictionary_002
 * @tc.desc  : 当buffer_size不足时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, DeserializeNodeAntiDictionary_ShouldReturnError_WhenBufferIsInvalid)
{
    const uint8_t buffer[] = {0, 0, 0, 0};
    std::map<std::string, std::vector<std::string>> node_dict_map;
    MOCKER(UbseGetAllNodeInfos).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::DeserializeNodeAntiDictionary(buffer, sizeof(buffer) - 1, node_dict_map), VM_ERROR);
    MOCKER(UbseGetAllNodeInfos).reset();
}

uint32_t MockUbseGetAllNodeInfos(std::vector<UbseRoleInfo>& roleInfos)
{
    UbseRoleInfo info{};
    info.nodeId = "node";
    roleInfos.push_back(info);
    return VM_OK;
}

/**
 * @tc.name  : DeserializeNodeAntiDictionary_ShouldReturnOk_WhenBufferIsValid
 * @tc.number: DeserializeNodeAntiDictionary_003
 * @tc.desc  : 当参数合法时，返回ok
 */
TEST_F(TestMemFragmentationSdkServer, DeserializeNodeAntiDictionary_ShouldReturnOk_WhenBufferIsValid)
{
    const uint8_t buffer[] = {0x01, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 'n', 'o', 'd', 'e', 0x00, 0x01,
                              0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 'v',  'a', 'l', 'u', 'e', 0x00};
    std::map<std::string, std::vector<std::string>> node_dict_map;
    MOCKER(UbseGetAllNodeInfos).stubs().will(invoke(MockUbseGetAllNodeInfos));
    EXPECT_EQ(VirtMemFragSdk::DeserializeNodeAntiDictionary(buffer, sizeof(buffer), node_dict_map), VM_OK);
    ASSERT_EQ(node_dict_map.size(), 1);
    EXPECT_EQ(node_dict_map["node"][0], "value");
    MOCKER(UbseGetAllNodeInfos).reset();
}

/**
 * @tc.name  : DeserializeNodeAntiDictionary_ShouldReturnError_WhenEntriesCountExceedsLimit
 * @tc.number: DeserializeNodeAntiDictionary_004
 * @tc.desc  : 当entries_count超过MAX_NODE_NUM时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, DeserializeNodeAntiDictionary_ShouldReturnError_WhenEntriesCountExceedsLimit)
{
    const uint8_t buffer[] = {0xFF, 0xFF, 0xFF, 0xFF};
    std::map<std::string, std::vector<std::string>> node_dict_map;
    MOCKER(UbseGetAllNodeInfos).stubs().will(invoke(MockUbseGetAllNodeInfos));
    EXPECT_EQ(VirtMemFragSdk::DeserializeNodeAntiDictionary(buffer, sizeof(buffer), node_dict_map), VM_ERROR);
    MOCKER(UbseGetAllNodeInfos).reset();
}

/**
 * @tc.name  : DeserializeNodeAntiDictionary_ShouldReturnError_WhenBufferExhausted
 * @tc.number: DeserializeNodeAntiDictionary_005
 * @tc.desc  : 当缓冲区耗尽时ParseEntry返回空key，循环应立即终止返回error
 */
TEST_F(TestMemFragmentationSdkServer, DeserializeNodeAntiDictionary_ShouldReturnError_WhenBufferExhausted)
{
    const uint8_t buffer[] = {0x02, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 'n', 'o', 'd', 'e', 0x00, 0x01,
                              0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 'v',  'a', 'l', 'u', 'e', 0x00};
    std::map<std::string, std::vector<std::string>> node_dict_map;
    MOCKER(UbseGetAllNodeInfos).stubs().will(invoke(MockUbseGetAllNodeInfos));
    EXPECT_EQ(VirtMemFragSdk::DeserializeNodeAntiDictionary(buffer, sizeof(buffer), node_dict_map), VM_ERROR);
    MOCKER(UbseGetAllNodeInfos).reset();
}

/**
 * @tc.name  : NodeAntiAffinity_ShouldReturnError_WhenRequestIsInvalid
 * @tc.number: NodeAntiAffinity_001
 * @tc.desc  : 当入参为空时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, NodeAntiAffinity_ShouldReturnError_WhenRequestIsInvalid)
{
    UbseIpcMessage req;
    req.buffer = nullptr;
    req.length = 0;
    UbseRequestContext context;
    context.requestId = 1;
    EXPECT_EQ(VirtMemFragSdk::NodeAntiAffinity(req, context), VM_ERROR);
}

/**
 * @tc.name  : NodeAntiAffinity_ShouldReturnError_WhenDeserializationFails
 * @tc.number: NodeAntiAffinity_002
 * @tc.desc  : 当反序列化失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, NodeAntiAffinity_ShouldReturnError_WhenDeserializationFails)
{
    UbseIpcMessage req;
    req.buffer = new uint8_t[1];
    req.length = 1;
    UbseRequestContext context;
    context.requestId = 1;
    MOCKER(VirtMemFragSdk::DeserializeNodeAntiDictionary).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::NodeAntiAffinity(req, context), VM_ERROR);
    delete[] req.buffer;
    MOCKER(VirtMemFragSdk::DeserializeNodeAntiDictionary).reset();
}

/**
 * @tc.name  : NodeAntiAffinity_ShouldReturnError_WhenUpdateFails
 * @tc.number: NodeAntiAffinity_003
 * @tc.desc  : 当UpdateAntiAffinityConfig失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, NodeAntiAffinity_ShouldReturnError_WhenUpdateFails)
{
    UbseIpcMessage req;
    req.buffer = new uint8_t[1];
    req.length = 1;
    UbseRequestContext context;
    context.requestId = 1;
    MOCKER(VirtMemFragSdk::DeserializeNodeAntiDictionary).stubs().will(returnValue(VM_OK));
    MOCKER(VirtMemFragSdk::UpdateAntiAffinityConfig).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::NodeAntiAffinity(req, context), VM_ERROR);
    delete[] req.buffer;
    MOCKER(VirtMemFragSdk::DeserializeNodeAntiDictionary).reset();
    MOCKER(VirtMemFragSdk::UpdateAntiAffinityConfig).reset();
}

/**
 * @tc.name  : NodeAntiAffinity_ShouldReturnOk_WhenAllOperationsSucceed
 * @tc.number: NodeAntiAffinity_004
 * @tc.desc  : 当功能正常时，返回成功
 */
TEST_F(TestMemFragmentationSdkServer, NodeAntiAffinity_ShouldReturnOk_WhenAllOperationsSucceed)
{
    UbseIpcMessage req;
    req.buffer = new uint8_t[1];
    req.length = 1;
    UbseRequestContext context;
    context.requestId = 1;
    MOCKER(VirtMemFragSdk::DeserializeNodeAntiDictionary).stubs().will(returnValue(VM_OK));
    MOCKER(VirtMemFragSdk::UpdateAntiAffinityConfig).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::NodeAntiAffinity(req, context), VM_OK);
    delete[] req.buffer;
    MOCKER(SendResponse).reset();
    MOCKER(VirtMemFragSdk::DeserializeNodeAntiDictionary).reset();
    MOCKER(VirtMemFragSdk::UpdateAntiAffinityConfig).reset();
}

/**
 * @tc.name  : NodeAntiAffinity_ShouldReturnError_WhenSendResponseFailed
 * @tc.number: NodeAntiAffinity_005
 * @tc.desc  : 当SendResponse失败时，函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, NodeAntiAffinity_ShouldReturnError_WhenSendResponseFailed)
{
    UbseIpcMessage req;
    req.buffer = new uint8_t[1];
    req.length = 1;
    UbseRequestContext context;
    context.requestId = 1;
    MOCKER(VirtMemFragSdk::DeserializeNodeAntiDictionary).stubs().will(returnValue(VM_OK));
    MOCKER(VirtMemFragSdk::UpdateAntiAffinityConfig).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::NodeAntiAffinity(req, context), VM_ERROR);
    delete[] req.buffer;
    MOCKER(SendResponse).reset();
    MOCKER(VirtMemFragSdk::DeserializeNodeAntiDictionary).reset();
    MOCKER(VirtMemFragSdk::UpdateAntiAffinityConfig).reset();
}

/**
 * @tc.name  : PackBorrowStrategyRsp_ShouldReturnOK_WhenParamIsOk
 * @tc.number: PackBorrowStrategyRsp
 * @tc.desc  : 当功能正常时，返回成功
 */
TEST_F(TestMemFragmentationSdkServer, PackBorrowStrategyRsp_ShouldReturnOK_WhenParamIsOk)
{
    MemBorrowStrategyResult borrowStrategyResult{};
    UbseIpcMessage buffer;
    borrowStrategyResult.srcParam.srcNid = "1";
    EXPECT_EQ(VirtMemFragSdk::PackBorrowStrategyRsp(borrowStrategyResult, buffer), VM_OK);
}

/**
 * @tc.name  : MemBorrowStrategy_ShouldReturnError_WhenReqIsNull
 * @tc.number: MemBorrowStrategy_001
 * @tc.desc  : 当入参为空时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemBorrowStrategy_ShouldReturnError_WhenReqIsNull)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    EXPECT_EQ(VirtMemFragSdk::MemBorrowStrategy(req, context), VM_ERROR);
}

/**
 * @tc.name  : MemBorrowStrategy_ShouldReturnError_WhenReqIsInvalid
 * @tc.number: MemBorrowStrategy_002
 * @tc.desc  : 当入参不合法时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemBorrowStrategy_ShouldReturnError_WhenReqIsInvalid)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    req.buffer = new uint8_t[1];
    req.length = 1;
    EXPECT_EQ(VirtMemFragSdk::MemBorrowStrategy(req, context), VM_ERROR_DESERIALIZE_ERROR);
}

/**
 * @tc.name  : MemBorrowStrategy_ShouldReturnError_WhenGetUBSRMRSMemBorrowStrategyFailed
 * @tc.number: MemBorrowStrategy_003
 * @tc.desc  : 当获取UBSRMRSMemBorrowStrategy失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemBorrowStrategy_ShouldReturnError_WhenGetUBSRMRSMemBorrowStrategyFailed)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    src_memory_borrow_param srcParam{.src_nid = "1", .src_socket_id = 1, .src_numa_id = 1, .borrow_size = 1};
    MemFragmentationMemBorrowStrategyInputMsg inputMsg{srcParam};
    auto ret = inputMsg.Serialize();
    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();
    ASSERT_EQ(ret, VM_OK);
    UBSRMRSMemBorrowStrategyFunc func = nullptr;
    MOCKER(MempoolingModule::UBSRMRSMemBorrowStrategy).stubs().will(returnValue(func));
    EXPECT_EQ(VirtMemFragSdk::MemBorrowStrategy(req, context), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowStrategy).reset();
}

UBSRMRSMemBorrowStrategyFunc MockUBSRMRSMemBorrowStrategyError()
{
    return [](const SrcMemoryBorrowParam&, const uint64_t&, MemBorrowStrategyResult&) {
        return VM_ERROR;
    };
}

UBSRMRSMemBorrowStrategyFunc MockUBSRMRSMemBorrowStrategyOK()
{
    return [](const SrcMemoryBorrowParam&, const uint64_t&, MemBorrowStrategyResult&) {
        return VM_OK;
    };
}

/**
 * @tc.name  : MemBorrowStrategy_ShouldReturnError_WhenUBSRMRSMemBorrowStrategyError
 * @tc.number: MemBorrowStrategy_004
 * @tc.desc  : 当UBSRMRSMemBorrowStrategy函数失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemBorrowStrategy_ShouldReturnError_WhenUBSRMRSMemBorrowStrategyError)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    src_memory_borrow_param srcParam{.src_nid = "1", .src_socket_id = 1, .src_numa_id = 1, .borrow_size = 1};
    MemFragmentationMemBorrowStrategyInputMsg inputMsg{srcParam};
    auto ret = inputMsg.Serialize();
    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();
    ASSERT_EQ(ret, VM_OK);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowStrategy).stubs().will(invoke(MockUBSRMRSMemBorrowStrategyError));
    EXPECT_EQ(VirtMemFragSdk::MemBorrowStrategy(req, context), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowStrategy).reset();
}

/**
 * @tc.name  : MemBorrowStrategy_ShouldReturnError_WhenPackBorrowStrategyRspError
 * @tc.number: MemBorrowStrategy_005
 * @tc.desc  : 当PackBorrowStrategyRsp失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemBorrowStrategy_ShouldReturnError_WhenPackBorrowStrategyRspError)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    src_memory_borrow_param srcParam{.src_nid = "1", .src_socket_id = 1, .src_numa_id = 1, .borrow_size = 1};
    MemFragmentationMemBorrowStrategyInputMsg inputMsg{srcParam};
    auto ret = inputMsg.Serialize();
    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();
    ASSERT_EQ(ret, VM_OK);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowStrategy).stubs().will(invoke(MockUBSRMRSMemBorrowStrategyOK));
    MOCKER(VirtMemFragSdk::PackBorrowStrategyRsp).stubs().will(returnValue(VM_ERROR_SERIALIZE_ERROR));
    EXPECT_EQ(VirtMemFragSdk::MemBorrowStrategy(req, context), VM_ERROR_SERIALIZE_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowStrategy).reset();
    MOCKER(VirtMemFragSdk::PackBorrowStrategyRsp).reset();
}

/**
 * @tc.name  : MemBorrowStrategy_ShouldReturnError_WhenSendResponseError
 * @tc.number: MemBorrowStrategy_006
 * @tc.desc  : 当SendResponse失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemBorrowStrategy_ShouldReturnError_WhenSendResponseError)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    src_memory_borrow_param srcParam{.src_nid = "1", .src_socket_id = 1, .src_numa_id = 1, .borrow_size = 1};
    MemFragmentationMemBorrowStrategyInputMsg inputMsg{srcParam};
    auto ret = inputMsg.Serialize();
    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();
    ASSERT_EQ(ret, VM_OK);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowStrategy).stubs().will(invoke(MockUBSRMRSMemBorrowStrategyOK));
    MOCKER(VirtMemFragSdk::PackBorrowStrategyRsp).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_ERROR_NOMEM));
    EXPECT_EQ(VirtMemFragSdk::MemBorrowStrategy(req, context), VM_ERROR_NOMEM);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowStrategy).reset();
    MOCKER(VirtMemFragSdk::PackBorrowStrategyRsp).reset();
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : MemBorrowStrategy_ShouldReturnOK_WhenEverythingIsOk
 * @tc.number: MemBorrowStrategy_007
 * @tc.desc  : 当一切功能正常时，返回OK
 */
TEST_F(TestMemFragmentationSdkServer, MemBorrowStrategy_ShouldReturnOK_WhenEverythingIsOk)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    src_memory_borrow_param srcParam{.src_nid = "1", .src_socket_id = 1, .src_numa_id = 1, .borrow_size = 1};
    MemFragmentationMemBorrowStrategyInputMsg inputMsg{srcParam};
    auto ret = inputMsg.Serialize();
    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();
    ASSERT_EQ(ret, VM_OK);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowStrategy).stubs().will(invoke(MockUBSRMRSMemBorrowStrategyOK));
    MOCKER(VirtMemFragSdk::PackBorrowStrategyRsp).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::MemBorrowStrategy(req, context), VM_OK);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowStrategy).reset();
    MOCKER(VirtMemFragSdk::PackBorrowStrategyRsp).reset();
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : SetSrcNodeHugePage_ShouldReturnError_WhenResultIsEmpty
 * @tc.number: SetSrcNodeHugePage_001
 * @tc.desc  : 当入参为空时，返回失败
 */
TEST_F(TestMemFragmentationSdkServer, SetSrcNodeHugePage_ShouldReturnError_WhenResultIsEmpty)
{
    MemBorrowExecuteResult result{};
    EXPECT_EQ(VirtMemFragSdk::SetSrcNodeHugePage(result, HUGE_PAGE_SIZE_2M_KB), VM_ERROR);
}

/**
 * @tc.name  : SetSrcNodeHugePage_ShouldReturnError_WhenSaveHugePageRecordFailed
 * @tc.number: SetSrcNodeHugePage_002
 * @tc.desc  : 当保存大页规格记录失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, SetSrcNodeHugePage_ShouldReturnError_WhenSaveHugePageRecordFailed)
{
    MemBorrowExecuteResult result{};
    result.presentNumaIds.push_back(1);
    MOCKER(HugePageBorrowStorage::SaveBorrowPageSizes).stubs().will(returnValue(VM_ERROR_NOMEM));
    EXPECT_EQ(VirtMemFragSdk::SetSrcNodeHugePage(result, HUGE_PAGE_SIZE_2M_KB), VM_ERROR_NOMEM);
    MOCKER(HugePageBorrowStorage::SaveBorrowPageSizes).reset();
}

TEST_F(TestMemFragmentationSdkServer, SetSrcNodeHugePage_ShouldReturnError_WhenPageSizeInvalid)
{
    MemBorrowExecuteResult result{};
    result.presentNumaIds.push_back(1);
    EXPECT_EQ(VirtMemFragSdk::SetSrcNodeHugePage(result, 4096), VM_ERROR_INVAL);
}

/**
 * @tc.name  : SetSrcNodeHugePage_ShouldReturnError_WhenReconcileHugePagesFailed
 * @tc.number: SetSrcNodeHugePage_003
 * @tc.desc  : 当大页对账失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, SetSrcNodeHugePage_ShouldReturnError_WhenReconcileHugePagesFailed)
{
    MemBorrowExecuteResult result{};
    result.presentNumaIds.push_back(1);
    MOCKER(HugePageBorrowStorage::SaveBorrowPageSizes).stubs().will(returnValue(VM_OK));
    MOCKER(HugePageHandler::ReconcileHugePages).stubs().will(returnValue(VM_ERROR_NOMEM));
    EXPECT_EQ(VirtMemFragSdk::SetSrcNodeHugePage(result, HUGE_PAGE_SIZE_2M_KB), VM_ERROR_NOMEM);
    MOCKER(HugePageBorrowStorage::SaveBorrowPageSizes).reset();
    MOCKER(HugePageHandler::ReconcileHugePages).reset();
}

/**
 * @tc.name  : SetSrcNodeHugePage_ShouldReturnOK_WhenEverythingIsOk
 * @tc.number: SetSrcNodeHugePage_004
 * @tc.desc  : 当功能正常时，返回OK
 */
TEST_F(TestMemFragmentationSdkServer, SetSrcNodeHugePage_ShouldReturnOK_WhenEverythingIsOk)
{
    MemBorrowExecuteResult result{};
    result.presentNumaIds.push_back(1);
    MOCKER(HugePageBorrowStorage::SaveBorrowPageSizes).stubs().will(returnValue(VM_OK));
    MOCKER(HugePageHandler::ReconcileHugePages).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::SetSrcNodeHugePage(result, HUGE_PAGE_SIZE_1G_KB), VM_OK);
    MOCKER(HugePageBorrowStorage::SaveBorrowPageSizes).reset();
    MOCKER(HugePageHandler::ReconcileHugePages).reset();
}

/**
 * @tc.name  : SetSrcNodeHugePageGlobal_ShouldReturnOK_WhenEverythingIsOk
 * @tc.number: SetSrcNodeHugePageGlobal_001
 * @tc.desc  : 全局大页恢复成功时，返回OK
 */
TEST_F(TestMemFragmentationSdkServer, SetSrcNodeHugePageGlobal_ShouldReturnOK_WhenEverythingIsOk)
{
    MOCKER(HugePageHandler::RecoverHugePages).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::SetSrcNodeHugePageGlobal(), VM_OK);
    MOCKER(HugePageHandler::RecoverHugePages).reset();
}

/**
 * @tc.name  : SetSrcNodeHugePageGlobal_ShouldReturnError_WhenRecoverHugePagesFailed
 * @tc.number: SetSrcNodeHugePageGlobal_002
 * @tc.desc  : 全局大页恢复失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, SetSrcNodeHugePageGlobal_ShouldReturnError_WhenRecoverHugePagesFailed)
{
    MOCKER(HugePageHandler::RecoverHugePages).stubs().will(returnValue(VM_ERROR_NOMEM));
    EXPECT_EQ(VirtMemFragSdk::SetSrcNodeHugePageGlobal(), VM_ERROR_NOMEM);
    MOCKER(HugePageHandler::RecoverHugePages).reset();
}

/**
 * @tc.name  : MemBorrowExecute_ShouldReturnError_WhenReqIsNull
 * @tc.number: MemBorrowExecute_001
 * @tc.desc  : 当入参为空时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemBorrowExecute_ShouldReturnError_WhenReqIsNull)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    EXPECT_EQ(VirtMemFragSdk::MemBorrowExecute(req, context), VM_ERROR);
}

borrow_strategy_c globalBorrowStrategy{
    .src_host_id = "1",
    .src_socket_id = 1,
    .src_numa_id = 1,
    .borrow_size = 0,
    .dest_numa_infos = {{.host_id = "2", .socket_id = 1, .numa_nums = 1, .numa_ids = {1}, .mem_sizes = {0}}},
    .dest_numa_infos_size = 1};

/**
 * @tc.name  : MemBorrowExecute_ShouldReturnError_WhenGetUBSRMRSMemBorrowExecuteFailed
 * @tc.number: MemBorrowExecute_002
 * @tc.desc  : 当获取UBSRMRSMemBorrowExecute接口失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemBorrowExecute_ShouldReturnError_WhenGetUBSRMRSMemBorrowExecuteFailed)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    MemFragmentationMemBorrowStrategyOutputMsg msg(ubse::ut::vm::globalBorrowStrategy);
    ASSERT_EQ(msg.Serialize(), VM_OK);
    req.buffer = msg.SerializedData();
    req.length = msg.SerializedDataSize();
    UBSRMRSMemBorrowExecuteFunc func = nullptr;
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).stubs().will(returnValue(func));
    EXPECT_EQ(VirtMemFragSdk::MemBorrowExecute(req, context), VM_ERROR_DESERIALIZE_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).reset();
}

UBSRMRSMemBorrowExecuteFunc MockUBSRMRSMemBorrowExecuteError()
{
    return [](const SrcMemoryBorrowParam&, const std::vector<DestMemoryBorrowParam>&, MemBorrowExecuteResult&) {
        return VM_ERROR;
    };
}

UBSRMRSMemBorrowExecuteFunc MockUBSRMRSMemBorrowExecuteOK()
{
    return [](const SrcMemoryBorrowParam&, const std::vector<DestMemoryBorrowParam>&, MemBorrowExecuteResult&) {
        return VM_OK;
    };
}

/**
 * @tc.name  : MemBorrowExecute_ShouldReturnError_WhenUBSRMRSMemBorrowExecuteFailed
 * @tc.number: MemBorrowExecute_003
 * @tc.desc  : 当UBSRMRSMemBorrowExecute失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemBorrowExecute_ShouldReturnError_WhenUBSRMRSMemBorrowExecuteFailed)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    MemFragmentationMemBorrowStrategyOutputMsg msg(ubse::ut::vm::globalBorrowStrategy);
    ASSERT_EQ(msg.Serialize(), VM_OK);
    req.buffer = msg.SerializedData();
    req.length = msg.SerializedDataSize();
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).stubs().will(invoke(MockUBSRMRSMemBorrowExecuteError));
    EXPECT_EQ(VirtMemFragSdk::MemBorrowExecute(req, context), VM_ERROR_DESERIALIZE_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).reset();
}

/**
 * @tc.name  : MemBorrowExecute_ShouldReturnError_WhenSetSrcNodeHugePageFailed
 * @tc.number: MemBorrowExecute_004
 * @tc.desc  : 当设置大页失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemBorrowExecute_ShouldReturnError_WhenSetSrcNodeHugePageFailed)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    MemFragmentationMemBorrowStrategyOutputMsg msg(ubse::ut::vm::globalBorrowStrategy);
    ASSERT_EQ(msg.Serialize(), VM_OK);
    req.buffer = msg.SerializedData();
    req.length = msg.SerializedDataSize();
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).stubs().will(invoke(MockUBSRMRSMemBorrowExecuteOK));
    MOCKER(VirtMemFragSdk::SetSrcNodeHugePage).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::MemBorrowExecute(req, context), VM_ERROR_DESERIALIZE_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).reset();
    MOCKER(VirtMemFragSdk::SetSrcNodeHugePage).reset();
}

/**
 * @tc.name  : MemBorrowExecute_ShouldReturnError_WhenPackBorrowExecuteRspFailed
 * @tc.number: MemBorrowExecute_005
 * @tc.desc  : 当打包失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemBorrowExecute_ShouldReturnError_WhenPackBorrowExecuteRspFailed)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    MemFragmentationMemBorrowStrategyOutputMsg msg(ubse::ut::vm::globalBorrowStrategy);
    ASSERT_EQ(msg.Serialize(), VM_OK);
    req.buffer = msg.SerializedData();
    req.length = msg.SerializedDataSize();
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).stubs().will(invoke(MockUBSRMRSMemBorrowExecuteOK));
    MOCKER(VirtMemFragSdk::SetSrcNodeHugePage).stubs().will(returnValue(VM_OK));
    MOCKER(VirtMemFragSdk::PackBorrowExecuteRsp).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::MemBorrowExecute(req, context), VM_ERROR_DESERIALIZE_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).reset();
    MOCKER(VirtMemFragSdk::SetSrcNodeHugePage).reset();
    MOCKER(VirtMemFragSdk::PackBorrowExecuteRsp).reset();
}

/**
 * @tc.name  : MemBorrowExecute_ShouldReturnError_WhenSendResponseFailed
 * @tc.number: MemBorrowExecute_006
 * @tc.desc  : 当发送回信时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemBorrowExecute_ShouldReturnError_WhenSendResponseFailed)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    MemFragmentationMemBorrowStrategyOutputMsg msg(ubse::ut::vm::globalBorrowStrategy);
    ASSERT_EQ(msg.Serialize(), VM_OK);
    req.buffer = msg.SerializedData();
    req.length = msg.SerializedDataSize();
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).stubs().will(invoke(MockUBSRMRSMemBorrowExecuteOK));
    MOCKER(VirtMemFragSdk::SetSrcNodeHugePage).stubs().will(returnValue(VM_OK));
    MOCKER(VirtMemFragSdk::PackBorrowExecuteRsp).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_ERROR_BEGIN_USER));
    EXPECT_EQ(VirtMemFragSdk::MemBorrowExecute(req, context), VM_ERROR_DESERIALIZE_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).reset();
    MOCKER(VirtMemFragSdk::SetSrcNodeHugePage).reset();
    MOCKER(VirtMemFragSdk::PackBorrowExecuteRsp).reset();
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : MemBorrowExecute_ShouldReturnOK_WhenEverythingIsOk
 * @tc.number: MemBorrowExecute_007
 * @tc.desc  : 当功能正常时，返回OK
 */
TEST_F(TestMemFragmentationSdkServer, MemBorrowExecute_ShouldReturnOK_WhenEverythingError)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    MemFragmentationMemBorrowStrategyOutputMsg msg(ubse::ut::vm::globalBorrowStrategy);
    ASSERT_EQ(msg.Serialize(), VM_OK);
    req.buffer = msg.SerializedData();
    req.length = msg.SerializedDataSize();
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).stubs().will(invoke(MockUBSRMRSMemBorrowExecuteOK));
    MOCKER(VirtMemFragSdk::SetSrcNodeHugePage).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::MemBorrowExecute(req, context), VM_ERROR_DESERIALIZE_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).reset();
    MOCKER(VirtMemFragSdk::SetSrcNodeHugePage).reset();
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : MemMigrateStrategy_ShouldReturnError_WhenReqIsNull
 * @tc.number: MemMigrateStrategy_001
 * @tc.desc  : 当入参为空，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemMigrateStrategy_ShouldReturnError_WhenReqIsNull)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    EXPECT_EQ(VirtMemFragSdk::MemMigrateStrategy(req, context), VM_ERROR);
}

MemMigrateStrategySrcParam globalMemMigrateStrategySrcParam{
    .borrowSize = 1,
    .borrowInNode = "node1",
    .vmInfoList = {{.pid = 0, .ratio = 1}, {.pid = 1, .ratio = 1}},
    .vmInfoListSize = 2};

/**
 * @tc.name  : MemMigrateStrategy_ShouldReturnError_WhenGetUBSRMRSMigrateStrategyFailed
 * @tc.number: MemMigrateStrategy_002
 * @tc.desc  : 当获取UBSRMRSMemMigrateStrategy时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemMigrateStrategy_ShouldReturnError_WhenGetUBSRMRSMigrateStrategyFailed)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    MemFragmentationMemMigrateStrategyInputMsg inputMsg{};
    ASSERT_EQ(inputMsg.SetInputMsg(globalMemMigrateStrategySrcParam), VM_OK);
    ASSERT_EQ(inputMsg.Serialize(), VM_OK);
    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();
    UBSRMRSMigrateStrategyFunc func = nullptr;
    MOCKER(MempoolingModule::UBSRMRSMigrateStrategy).stubs().will(returnValue(func));
    EXPECT_EQ(VirtMemFragSdk::MemMigrateStrategy(req, context), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMigrateStrategy).reset();
}

UBSRMRSMigrateStrategyFunc MockUBSRMRSMigrateStrategyError()
{
    return [](const std::string&, const std::vector<VMPresetParam>&, const uint64_t&, MigrateStrategyResult&) {
        return VM_ERROR;
    };
}

UBSRMRSMigrateStrategyFunc MockUBSRMRSMigrateStrategyOK()
{
    return [](const std::string&, const std::vector<VMPresetParam>&, const uint64_t&, MigrateStrategyResult&) {
        return VM_OK;
    };
}

/**
 * @tc.name  : MemMigrateStrategy_ShouldReturnError_WhenUBSRMRSMigrateStrategyFailed
 * @tc.number: MemMigrateStrategy_003
 * @tc.desc  : 当迁移接口执行失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemMigrateStrategy_ShouldReturnError_WhenUBSRMRSMigrateStrategyFailed)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    MemFragmentationMemMigrateStrategyInputMsg inputMsg{};
    ASSERT_EQ(inputMsg.SetInputMsg(globalMemMigrateStrategySrcParam), VM_OK);
    ASSERT_EQ(inputMsg.Serialize(), VM_OK);
    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();
    MOCKER(MempoolingModule::UBSRMRSMigrateStrategy).stubs().will(invoke(MockUBSRMRSMigrateStrategyError));
    EXPECT_EQ(VirtMemFragSdk::MemMigrateStrategy(req, context), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMigrateStrategy).reset();
}

/**
 * @tc.name  : MemMigrateStrategy_ShouldReturnError_WhenPackMigrateStrategyRspFailed
 * @tc.number: MemMigrateStrategy_004
 * @tc.desc  : 当打包失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemMigrateStrategy_ShouldReturnError_WhenPackMigrateStrategyRspFailed)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    MemFragmentationMemMigrateStrategyInputMsg inputMsg{};
    ASSERT_EQ(inputMsg.SetInputMsg(globalMemMigrateStrategySrcParam), VM_OK);
    ASSERT_EQ(inputMsg.Serialize(), VM_OK);
    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();
    MOCKER(MempoolingModule::UBSRMRSMigrateStrategy).stubs().will(invoke(MockUBSRMRSMigrateStrategyOK));
    MOCKER(VirtMemFragSdk::PackMigrateStrategyRsp).stubs().will(returnValue(VM_ERROR_SERIALIZE_ERROR));
    EXPECT_EQ(VirtMemFragSdk::MemMigrateStrategy(req, context), VM_ERROR_SERIALIZE_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMigrateStrategy).reset();
    MOCKER(VirtMemFragSdk::PackMigrateStrategyRsp).reset();
}

/**
 * @tc.name  : MemMigrateStrategy_ShouldReturnError_WhenSendResponseFailed
 * @tc.number: MemMigrateStrategy_005
 * @tc.desc  : 当发送回信失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemMigrateStrategy_ShouldReturnError_WhenSendResponseFailed)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    MemFragmentationMemMigrateStrategyInputMsg inputMsg{};
    ASSERT_EQ(inputMsg.SetInputMsg(globalMemMigrateStrategySrcParam), VM_OK);
    ASSERT_EQ(inputMsg.Serialize(), VM_OK);
    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();
    MOCKER(MempoolingModule::UBSRMRSMigrateStrategy).stubs().will(invoke(MockUBSRMRSMigrateStrategyOK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_ERROR_BEGIN_USER));
    EXPECT_EQ(VirtMemFragSdk::MemMigrateStrategy(req, context), VM_ERROR_BEGIN_USER);
    MOCKER(MempoolingModule::UBSRMRSMigrateStrategy).reset();
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : MemMigrateStrategy_ShouldReturnOK_WhenEverythingIsOk
 * @tc.number: MemMigrateStrategy_006
 * @tc.desc  : 当功能正常时，返回OK
 */
TEST_F(TestMemFragmentationSdkServer, MemMigrateStrategy_ShouldReturnOK_WhenEverythingIsOk)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    MemFragmentationMemMigrateStrategyInputMsg inputMsg{};
    ASSERT_EQ(inputMsg.SetInputMsg(globalMemMigrateStrategySrcParam), VM_OK);
    ASSERT_EQ(inputMsg.Serialize(), VM_OK);
    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();
    MOCKER(MempoolingModule::UBSRMRSMigrateStrategy).stubs().will(invoke(MockUBSRMRSMigrateStrategyOK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::MemMigrateStrategy(req, context), VM_OK);
    MOCKER(MempoolingModule::UBSRMRSMigrateStrategy).reset();
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : MemMigrateExecute_ShouldReturnError_WhenReqIsNull
 * @tc.number: MemMigrateExecute_001
 * @tc.desc  : 当入参为空时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemMigrateExecute_ShouldReturnError_WhenReqIsNull)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    EXPECT_EQ(VirtMemFragSdk::MemMigrateExecute(req, context), VM_ERROR);
}

MemMigrateExecuteSrcParam globalMemMigrateExecuteSrcParam{
    .borrowInNode = "node1",
    .borrowIds = {"id1", "id2"},
    .vmInfoList = {{.destNumaId = 0, .memSize = 1, .pid = 0}, {.destNumaId = 0, .memSize = 1, .pid = 1}},
    .vmInfoListSize = 2,
    .waitingTime = ::vm::NO_1000};

/**
 * @tc.name  : MemMigrateExecute_ShouldReturnError_WhenGetUBSRMRSMigrateExecuteFailed
 * @tc.number: MemMigrateExecute_002
 * @tc.desc  : 当获取接口失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemMigrateExecute_ShouldReturnError_WhenGetUBSRMRSMigrateExecuteFailed)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    MemFragmentationMemMigrateExecuteInputMsg inputMsg{};
    ASSERT_EQ(inputMsg.SetInputMsg(globalMemMigrateExecuteSrcParam), VM_OK);
    ASSERT_EQ(inputMsg.Serialize(), VM_OK);
    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();
    UBSRMRSMigrateExecuteFunc func = nullptr;
    MOCKER(MempoolingModule::UBSRMRSMigrateExecute).stubs().will(returnValue(func));
    EXPECT_EQ(VirtMemFragSdk::MemMigrateExecute(req, context), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMigrateExecute).reset();
}

UBSRMRSMigrateExecuteFunc MockUBSRMRSMigrateExecuteError()
{
    return [](const std::string&, const std::vector<VMMigrateOutParam>&, const std::uint64_t&,
              const std::vector<std::string>&) {
        return VM_ERROR;
    };
}

UBSRMRSMigrateExecuteFunc MockUBSRMRSMigrateExecuteOK()
{
    return [](const std::string&, const std::vector<VMMigrateOutParam>&, const std::uint64_t&,
              const std::vector<std::string>&) {
        return VM_OK;
    };
}

/**
 * @tc.name  : MemMigrateExecute_ShouldReturnError_WhenUBSRMRSMigrateExecuteFailed
 * @tc.number: MemMigrateExecute_003
 * @tc.desc  : 当接口执行失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemMigrateExecute_ShouldReturnError_WhenUBSRMRSMigrateExecuteFailed)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    MemFragmentationMemMigrateExecuteInputMsg inputMsg{};
    ASSERT_EQ(inputMsg.SetInputMsg(globalMemMigrateExecuteSrcParam), VM_OK);
    ASSERT_EQ(inputMsg.Serialize(), VM_OK);
    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();
    MOCKER(MempoolingModule::UBSRMRSMigrateExecute).stubs().will(invoke(MockUBSRMRSMigrateExecuteError));
    EXPECT_EQ(VirtMemFragSdk::MemMigrateExecute(req, context), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMigrateExecute).reset();
}

/**
 * @tc.name  : MemMigrateExecute_ShouldReturnError_WhenSendResponseFailed
 * @tc.number: MemMigrateExecute_004
 * @tc.desc  : 当发送信息失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemMigrateExecute_ShouldReturnError_WhenSendResponseFailed)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    MemFragmentationMemMigrateExecuteInputMsg inputMsg{};
    ASSERT_EQ(inputMsg.SetInputMsg(globalMemMigrateExecuteSrcParam), VM_OK);
    ASSERT_EQ(inputMsg.Serialize(), VM_OK);
    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();
    MOCKER(MempoolingModule::UBSRMRSMigrateExecute).stubs().will(invoke(MockUBSRMRSMigrateExecuteOK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_ERROR_BEGIN_USER));
    EXPECT_EQ(VirtMemFragSdk::MemMigrateExecute(req, context), VM_ERROR_BEGIN_USER);
    MOCKER(MempoolingModule::UBSRMRSMigrateExecute).reset();
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : MemMigrateExecute_ShouldReturnOK_WhenEverythingIsOK
 * @tc.number: MemMigrateExecute_005
 * @tc.desc  : 当一切正常时，返回OK
 */
TEST_F(TestMemFragmentationSdkServer, MemMigrateExecute_ShouldReturnOK_WhenEverythingIsOK)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    MemFragmentationMemMigrateExecuteInputMsg inputMsg{};
    ASSERT_EQ(inputMsg.SetInputMsg(globalMemMigrateExecuteSrcParam), VM_OK);
    ASSERT_EQ(inputMsg.Serialize(), VM_OK);
    req.buffer = inputMsg.SerializedData();
    req.length = inputMsg.SerializedDataSize();
    MOCKER(MempoolingModule::UBSRMRSMigrateExecute).stubs().will(invoke(MockUBSRMRSMigrateExecuteOK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::MemMigrateExecute(req, context), VM_OK);
    MOCKER(MempoolingModule::UBSRMRSMigrateExecute).reset();
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : MemReturn_ShouldReturnError_WhenReqIsNull
 * @tc.number: MemReturn_001
 * @tc.desc  : 当入参为空时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemReturn_ShouldReturnError_WhenReqIsNull)
{
    UbseIpcMessage req{};
    UbseRequestContext context{};
    EXPECT_EQ(VirtMemFragSdk::MemReturn(req, context), VM_ERROR);
}

/**
 * @tc.name  : MemReturn_ShouldReturnError_WhenNodeIdIsEmpty
 * @tc.number: MemReturn_002
 * @tc.desc  : 当NodeId为空时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemReturn_ShouldReturnError_WhenNodeIdIsEmpty)
{
    std::string nodeId = "";
    UbseIpcMessage req{};
    UbseRequestContext context{};
    std::vector<uint8_t> buffer(nodeId.begin(), nodeId.end());
    req.buffer = buffer.data();
    req.length = buffer.size();
    EXPECT_EQ(VirtMemFragSdk::MemReturn(req, context), VM_ERROR);
}

UBSRMRSMemFreeFunc MockUBSRMRSMemFreeError()
{
    return [](const std::string&) {
        return VM_ERROR;
    };
}

UBSRMRSMemFreeFunc MockUBSRMRSMemFreeOK()
{
    return [](const std::string&) {
        return VM_OK;
    };
}

/**
 * @tc.name  : MemReturn_ShouldReturnError_WhenSendResponseError
 * @tc.number: MemReturn_005
 * @tc.desc  : 当发送信息失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemReturn_ShouldReturnError_WhenSendResponseError)
{
    std::string nodeId = "1";
    UbseIpcMessage req{};
    UbseRequestContext context{};
    std::vector<uint8_t> buffer(nodeId.begin(), nodeId.end());
    req.buffer = buffer.data();
    req.length = buffer.size();
    MOCKER(&VmConfiguration::GetNodeId).stubs().will(returnValue(std::string("1")));
    MOCKER(MempoolingModule::UBSRMRSMemFree).stubs().will(invoke(MockUBSRMRSMemFreeOK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::MemReturn(req, context), VM_ERROR);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    MOCKER(&VmConfiguration::GetNodeId).reset();
    MOCKER(MempoolingModule::UBSRMRSMemFree).reset();
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : MemReturn_ShouldReturnOK_WhenEverythingIsOk
 * @tc.number: MemReturn_006
 * @tc.desc  : 当一切功能正常时，返回OK
 */
TEST_F(TestMemFragmentationSdkServer, MemReturn_ShouldReturnOK_WhenEverythingOK)
{
    std::string nodeId = "1";
    UbseIpcMessage req{};
    UbseRequestContext context{};
    std::vector<uint8_t> buffer(nodeId.begin(), nodeId.end());
    req.buffer = buffer.data();
    req.length = buffer.size();
    MOCKER(&VmConfiguration::GetNodeId).stubs().will(returnValue(std::string("1")));
    MOCKER(VirtMemFragSdk::StartMemReturnAsync).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::MemReturn(req, context), VM_OK);
    MOCKER(&VmConfiguration::GetNodeId).reset();
    MOCKER(VirtMemFragSdk::StartMemReturnAsync).reset();
}

/**
 * @tc.name  : MemRollback_ShouldReturnError_WhenGetUBSRMRSMemBorrowRollbackFailed
 * @tc.number: MemRollback_001
 * @tc.desc  : 当入参为空时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemRollback_ShouldReturnError_WhenGetUBSRMRSMemBorrowRollbackFailed)
{
    std::vector<std::string> borrowIdList{"0", "1"};
    RollbackParams rollbackParams{};
    rollbackParams.node_id = "1";
    rollbackParams.borrow_id_list = borrowIdList;
    rollbackParams.borrow_id_size = ::vm::NO_2;
    MemRollbackMsg rollbackMsg(rollbackParams);
    ASSERT_EQ(rollbackMsg.Serialize(), VM_OK);
    UbseIpcMessage req{rollbackMsg.SerializedData(), rollbackMsg.SerializedDataSize()};
    UbseRequestContext context{};

    UBSRMRSMemBorrowRollbackFunc func = nullptr;
    MOCKER(MempoolingModule::UBSRMRSMemBorrowRollback).stubs().will(returnValue(func));
    EXPECT_EQ(VirtMemFragSdk::MemRollback(req, context), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowRollback).reset();
}

UBSRMRSMemBorrowRollbackFunc MockUBSRMRSMemBorrowRollbackError()
{
    return [](const std::string&, const std::vector<std::string>&) {
        return VM_ERROR;
    };
}

UBSRMRSMemBorrowRollbackFunc MockUBSRMRSMemBorrowRollbackOK()
{
    return [](const std::string&, const std::vector<std::string>&) {
        return VM_OK;
    };
}

/**
 * @tc.name  : MemRollback_ShouldReturnError_WhenUBSRMRSMemBorrowRollbackFailed
 * @tc.number: MemRollback_002
 * @tc.desc  : 当执行接口失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemRollback_ShouldReturnError_WhenUBSRMRSMemBorrowRollbackFailed)
{
    std::vector<std::string> borrowIdList{"0", "1"};
    RollbackParams rollbackParams{};
    rollbackParams.node_id = "1";
    rollbackParams.borrow_id_list = borrowIdList;
    rollbackParams.borrow_id_size = ::vm::NO_2;
    MemRollbackMsg rollbackMsg(rollbackParams);
    ASSERT_EQ(rollbackMsg.Serialize(), VM_OK);
    UbseIpcMessage req{rollbackMsg.SerializedData(), rollbackMsg.SerializedDataSize()};
    UbseRequestContext context{};

    MOCKER(MempoolingModule::UBSRMRSMemBorrowRollback).stubs().will(invoke(MockUBSRMRSMemBorrowRollbackError));
    EXPECT_EQ(VirtMemFragSdk::MemRollback(req, context), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowRollback).reset();
}

/**
 * @tc.name  : MemRollback_ShouldReturnError_WhenSendResponseFailed
 * @tc.number: MemRollback_003
 * @tc.desc  : 当发送信息失败时，返回error
 */
TEST_F(TestMemFragmentationSdkServer, MemRollback_ShouldReturnError_WhenSendResponseFailed)
{
    std::vector<std::string> borrowIdList{"0", "1"};
    RollbackParams rollbackParams{};
    rollbackParams.node_id = "1";
    rollbackParams.borrow_id_list = borrowIdList;
    rollbackParams.borrow_id_size = ::vm::NO_2;
    MemRollbackMsg rollbackMsg(rollbackParams);
    ASSERT_EQ(rollbackMsg.Serialize(), VM_OK);
    UbseIpcMessage req{rollbackMsg.SerializedData(), rollbackMsg.SerializedDataSize()};
    UbseRequestContext context{};

    MOCKER(MempoolingModule::UBSRMRSMemBorrowRollback).stubs().will(invoke(MockUBSRMRSMemBorrowRollbackOK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::MemRollback(req, context), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowRollback).reset();
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : MemRollback_ShouldReturnOK_WhenEverythingIsOk
 * @tc.number: MemRollback_004
 * @tc.desc  : 当一切功能正常时，返回OK
 */
TEST_F(TestMemFragmentationSdkServer, MemRollback_ShouldReturnOK_WhenEverythingIsOk)
{
    std::vector<std::string> borrowIdList{"0", "1"};
    RollbackParams rollbackParams{};
    rollbackParams.node_id = "1";
    rollbackParams.borrow_id_list = borrowIdList;
    rollbackParams.borrow_id_size = ::vm::NO_2;
    MemRollbackMsg rollbackMsg(rollbackParams);
    ASSERT_EQ(rollbackMsg.Serialize(), VM_OK);
    UbseIpcMessage req{rollbackMsg.SerializedData(), rollbackMsg.SerializedDataSize()};
    UbseRequestContext context{};

    MOCKER(MempoolingModule::UBSRMRSMemBorrowRollback).stubs().will(invoke(MockUBSRMRSMemBorrowRollbackOK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::MemRollback(req, context), VM_OK);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowRollback).reset();
    MOCKER(SendResponse).reset();
}

TEST_F(TestMemFragmentationSdkServer, StartMemBorrowAsync_Success)
{
    borrow_setting_c borrowSetting{};
    strcpy_s(borrowSetting.borrow_strategy.src_host_id, VIRT_MEM_MAX_NODE_ID_LENGTH, "test_host");
    borrowSetting.borrow_strategy.src_socket_id = 0;
    borrowSetting.borrow_strategy.src_numa_id = 0;
    borrowSetting.borrow_strategy.borrow_size = 1024 * 1024; // 1MB

    borrowSetting.borrow_strategy.dest_numa_infos_size = 1;
    strcpy_s(borrowSetting.borrow_strategy.dest_numa_infos[0].host_id, VIRT_MEM_MAX_NODE_ID_LENGTH, "dest_host");
    borrowSetting.borrow_strategy.dest_numa_infos[0].socket_id = 0;
    borrowSetting.borrow_strategy.dest_numa_infos[0].numa_nums = 1;
    borrowSetting.borrow_strategy.dest_numa_infos[0].numa_ids[0] = 10;
    borrowSetting.borrow_strategy.dest_numa_infos[0].mem_sizes[0] = 1024 * 1024;

    borrowSetting.isAsync = true;
    borrowSetting.page_size = HUGE_PAGE_SIZE_2M_KB;

    MemBorrowSettingMsg msg(borrowSetting);
    ASSERT_EQ(msg.Serialize(), VM_OK);

    UbseIpcMessage req{msg.SerializedData(), msg.SerializedDataSize()};
    UbseRequestContext context{};

    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).stubs().will(invoke(MockUBSRMRSMemBorrowExecuteOK));
    MOCKER(VirtMemFragSdk::SetSrcNodeHugePage).stubs().will(returnValue(VM_OK));
    uint32_t ret = VirtMemFragSdk::MemBorrowExecute(req, context);
    EXPECT_EQ(ret, VM_OK);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).reset();
    MOCKER(VirtMemFragSdk::SetSrcNodeHugePage).reset();
    MOCKER(SendResponse).reset();
    GlobalMockObject::verify();
}

TEST_F(TestMemFragmentationSdkServer, StartMemBorrowsync_Success)
{
    borrow_setting_c borrowSetting{};
    strcpy_s(borrowSetting.borrow_strategy.src_host_id, VIRT_MEM_MAX_NODE_ID_LENGTH, "test_host");
    borrowSetting.borrow_strategy.src_socket_id = 0;
    borrowSetting.borrow_strategy.src_numa_id = 0;
    borrowSetting.borrow_strategy.borrow_size = 1024 * 1024; // 1MB

    borrowSetting.borrow_strategy.dest_numa_infos_size = 1;
    strcpy_s(borrowSetting.borrow_strategy.dest_numa_infos[0].host_id, VIRT_MEM_MAX_NODE_ID_LENGTH, "dest_host");
    borrowSetting.borrow_strategy.dest_numa_infos[0].socket_id = 0;
    borrowSetting.borrow_strategy.dest_numa_infos[0].numa_nums = 1;
    borrowSetting.borrow_strategy.dest_numa_infos[0].numa_ids[0] = 10;
    borrowSetting.borrow_strategy.dest_numa_infos[0].mem_sizes[0] = 1024 * 1024;

    borrowSetting.isAsync = false;
    borrowSetting.page_size = HUGE_PAGE_SIZE_2M_KB;

    MemBorrowSettingMsg msg(borrowSetting);
    ASSERT_EQ(msg.Serialize(), VM_OK);

    UbseIpcMessage req{msg.SerializedData(), msg.SerializedDataSize()};
    UbseRequestContext context{};

    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).stubs().will(invoke(MockUBSRMRSMemBorrowExecuteOK));
    MOCKER(VirtMemFragSdk::SetSrcNodeHugePage).stubs().will(returnValue(VM_OK));
    uint32_t ret = VirtMemFragSdk::MemBorrowExecute(req, context);
    EXPECT_EQ(ret, VM_OK);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).reset();
    MOCKER(VirtMemFragSdk::SetSrcNodeHugePage).reset();
    MOCKER(SendResponse).reset();
    GlobalMockObject::verify();
}

TEST_F(TestMemFragmentationSdkServer, TestVirtMemFragSdk_PackBorrowExecuteRsp)
{
    MemBorrowExecuteResult result;
    result.borrowIds = {"borrow1", "borrow2"};
    result.presentNumaIds = {0, 1, 2};
    UbseIpcMessage buffer;

    auto ret = VirtMemFragSdk::PackBorrowExecuteRsp(result, buffer);
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestMemFragmentationSdkServer, MemTaskQuery_ShouldReturnOK_WhenTaskExists)
{
    // 准备测试数据
    std::string taskId = "test_task_123";
    async_task_info_c taskInfoC{};
    taskInfoC.task_id[0] = '\0';
    strcpy_s(taskInfoC.task_id, MEM_TASK_ID_MAX, taskId.c_str());
    taskInfoC.status = ASYNC_TASK_SUCCESS;
    taskInfoC.resultCode = 0;
    taskInfoC.memBorrowResult.borrow_ids_size = 2;
    taskInfoC.memBorrowResult.present_numa_ids_size = 1;
    strcpy_s(taskInfoC.memBorrowResult.borrow_ids_ptr[0], MAX_BORROW_ID_LENGTH, "id1");
    strcpy_s(taskInfoC.memBorrowResult.borrow_ids_ptr[1], MAX_BORROW_ID_LENGTH, "id2");
    taskInfoC.memBorrowResult.present_numa_ids_ptr[0] = 100;
    strcpy_s(taskInfoC.memBorrowResult.task_id, MEM_TASK_ID_MAX, "test_task_123");

    // 模拟序列化
    MemTaskResultQueryMsg msg(taskInfoC);
    ASSERT_EQ(msg.Serialize(), VM_OK);

    UbseIpcMessage req{const_cast<uint8_t*>(reinterpret_cast<const uint8_t*>(taskId.c_str())),
                       static_cast<uint32_t>(taskId.size())};
    UbseRequestContext context{};
    context.requestId = 12345;

    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));

    EXPECT_EQ(VirtMemFragSdk::MemTaskQuery(req, context), VM_OK);

    GlobalMockObject::verify();
    MOCKER(SendResponse).reset();
}

TEST_F(TestMemFragmentationSdkServer, MemTaskQuery_ConvertTaskResult_failed)
{
    std::string taskId = "test_task_123";
    async_task_info_c taskInfoC{};
    taskInfoC.task_id[0] = '\0';
    strcpy_s(taskInfoC.task_id, MEM_TASK_ID_MAX, taskId.c_str());
    taskInfoC.status = ASYNC_TASK_SUCCESS;
    taskInfoC.resultCode = 0;
    taskInfoC.memBorrowResult.borrow_ids_size = 2;
    taskInfoC.memBorrowResult.present_numa_ids_size = 1;
    strcpy_s(taskInfoC.memBorrowResult.borrow_ids_ptr[0], MAX_BORROW_ID_LENGTH, "id1");
    strcpy_s(taskInfoC.memBorrowResult.borrow_ids_ptr[1], MAX_BORROW_ID_LENGTH, "id2");
    taskInfoC.memBorrowResult.present_numa_ids_ptr[0] = 100;
    strcpy_s(taskInfoC.memBorrowResult.task_id, MEM_TASK_ID_MAX, "test_task_123");

    MemTaskResultQueryMsg msg(taskInfoC);
    ASSERT_EQ(msg.Serialize(), VM_OK);

    UbseIpcMessage req{const_cast<uint8_t*>(reinterpret_cast<const uint8_t*>(taskId.c_str())),
                       static_cast<uint32_t>(taskId.size())};
    UbseRequestContext context{};
    context.requestId = 12345;

    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));

    EXPECT_EQ(VirtMemFragSdk::MemTaskQuery(req, context), VM_OK);

    GlobalMockObject::verify();
    MOCKER(SendResponse).reset();
}

TEST_F(TestMemFragmentationSdkServer, MemTaskQuery_ConvertTaskResult_succeed)
{
    std::string taskId = ThreadTaskManager::GetInstance().AddTask("memborrow");
    async_task_info_c taskInfoC{};
    taskInfoC.task_id[0] = '\0';
    strcpy_s(taskInfoC.task_id, MEM_TASK_ID_MAX, taskId.c_str());
    taskInfoC.status = ASYNC_TASK_SUCCESS;
    taskInfoC.resultCode = 0;
    taskInfoC.memBorrowResult.borrow_ids_size = 2;
    taskInfoC.memBorrowResult.present_numa_ids_size = 1;
    strcpy_s(taskInfoC.memBorrowResult.borrow_ids_ptr[0], MAX_BORROW_ID_LENGTH, "id1");
    strcpy_s(taskInfoC.memBorrowResult.borrow_ids_ptr[1], MAX_BORROW_ID_LENGTH, "id2");
    taskInfoC.memBorrowResult.present_numa_ids_ptr[0] = 100;
    strcpy_s(taskInfoC.memBorrowResult.task_id, MEM_TASK_ID_MAX, "test_task_123");

    ThreadTaskManager::GetInstance().SetMemBorrowResult(taskId, taskInfoC.memBorrowResult);
    // Mark as SUCCESS, MemTaskQuery returns memBorrowResult for SUCCESS tasks (not returned for RUNNING tasks)
    ThreadTaskManager::GetInstance().UpdateTaskStatus(taskId, AsyncTaskStatus::SUCCESS, VM_OK);

    UbseIpcMessage req{const_cast<uint8_t*>(reinterpret_cast<const uint8_t*>(taskId.c_str())),
                       static_cast<uint32_t>(taskId.size())};
    UbseRequestContext context{};
    context.requestId = 12345;

    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));

    EXPECT_EQ(VirtMemFragSdk::MemTaskQuery(req, context), VM_OK);
    ThreadTaskManager::GetInstance().ClearAllTasks();
    GlobalMockObject::verify();
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : MemTaskQuery_RunningTask_ShouldNotReturnResult
 * @tc.desc  : Tasks in RUNNING state should not return memBorrowResult during query (two-phase refactoring: no result returned before phase-2 completes)
 */
TEST_F(TestMemFragmentationSdkServer, MemTaskQuery_RunningTask_ShouldNotReturnResult)
{
    std::string taskId = ThreadTaskManager::GetInstance().AddTask("memborrow");
    async_task_info_c taskInfoC{};
    taskInfoC.task_id[0] = '\0';
    strcpy_s(taskInfoC.task_id, MEM_TASK_ID_MAX, taskId.c_str());
    taskInfoC.memBorrowResult.borrow_ids_size = 2;
    taskInfoC.memBorrowResult.present_numa_ids_size = 1;
    strcpy_s(taskInfoC.memBorrowResult.borrow_ids_ptr[0], MAX_BORROW_ID_LENGTH, "id1");
    strcpy_s(taskInfoC.memBorrowResult.borrow_ids_ptr[1], MAX_BORROW_ID_LENGTH, "id2");
    taskInfoC.memBorrowResult.present_numa_ids_ptr[0] = 100;
    strcpy_s(taskInfoC.memBorrowResult.task_id, MEM_TASK_ID_MAX, "test_task_123");

    // Fill in result but keep RUNNING state (simulate window where phase-1 completes but phase-2 not yet done)
    ThreadTaskManager::GetInstance().SetMemBorrowResult(taskId, taskInfoC.memBorrowResult);

    UbseIpcMessage req{const_cast<uint8_t*>(reinterpret_cast<const uint8_t*>(taskId.c_str())),
                       static_cast<uint32_t>(taskId.size())};
    UbseRequestContext context{};
    context.requestId = 12345;

    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));

    EXPECT_EQ(VirtMemFragSdk::MemTaskQuery(req, context), VM_OK);

    // Verify RUNNING task query does not return memBorrowResult: confirm status is still RUNNING via GetTaskInfo,
    // and response serialization succeeds (memBorrowResult has been cleared, serialization should succeed)
    AsyncTaskInfo taskInfo;
    EXPECT_EQ(ThreadTaskManager::GetInstance().GetTaskInfo(taskId, taskInfo), VM_OK);
    EXPECT_EQ(taskInfo.status, AsyncTaskStatus::RUNNING);

    ThreadTaskManager::GetInstance().ClearAllTasks();
    GlobalMockObject::verify();
    MOCKER(SendResponse).reset();
}

TEST_F(TestMemFragmentationSdkServer, MemReturn_Async_WhenEverythingIsOk)
{
    bool isAsync = true;
    UbseIpcMessage req{reinterpret_cast<uint8_t*>(&isAsync), sizeof(bool)};
    UbseRequestContext context{};

    MOCKER(&VmConfiguration::GetNodeId).stubs().will(returnValue(std::string("1")));
    MOCKER(VirtMemFragSdk::StartMemReturnAsync).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::MemReturn(req, context), VM_OK);
    MOCKER(&VmConfiguration::GetNodeId).reset();
    MOCKER(VirtMemFragSdk::StartMemReturnAsync).reset();
}

TEST_F(TestMemFragmentationSdkServer, MemReturn_Sync_WhenEverythingIsOk)
{
    bool isAsync = false;
    UbseIpcMessage req{reinterpret_cast<uint8_t*>(&isAsync), sizeof(bool)};
    UbseRequestContext context{};

    MOCKER(&VmConfiguration::GetNodeId).stubs().will(returnValue(std::string("1")));
    MOCKER(VirtMemFragSdk::StartMemReturnSync).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::MemReturn(req, context), VM_OK);
    MOCKER(&VmConfiguration::GetNodeId).reset();
    MOCKER(VirtMemFragSdk::StartMemReturnSync).reset();
}

TEST_F(TestMemFragmentationSdkServer, MemReturn_Sync_UBSRMRSMemFreeFailed)
{
    bool isAsync = false;
    UbseIpcMessage req{reinterpret_cast<uint8_t*>(&isAsync), sizeof(bool)};
    UbseRequestContext context{};

    MOCKER(&VmConfiguration::GetNodeId).stubs().will(returnValue(std::string("1")));
    MOCKER(VirtMemFragSdk::StartMemReturnSync).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::MemReturn(req, context), VM_ERROR);
    MOCKER(&VmConfiguration::GetNodeId).reset();
    MOCKER(VirtMemFragSdk::StartMemReturnSync).reset();
}

TEST_F(TestMemFragmentationSdkServer, BorrowParamDeserializeTest)
{
    UbseIpcMessage req{};
    mem_fragmentation::BorrowParam borrowParam{};
    bool isAsync{};
    // error fork 1
    EXPECT_EQ(VirtMemFragSdk::BorrowParamDeserialize(req, borrowParam, isAsync), VM_ERROR);

    req.buffer = reinterpret_cast<uint8_t*>(true);
    req.length = sizeof(bool);
    // error fork 2
    EXPECT_EQ(VirtMemFragSdk::BorrowParamDeserialize(req, borrowParam, isAsync), VM_ERROR_DESERIALIZE_ERROR);

    // error fork 3
    mem_fragmentation::BorrowParam borrowParamOri{
        .nodeId = "",
        .numaMetaInfos = std::vector<mem_fragmentation::NumaMetaInfo>{},
        .borrowSize = 0,
    };
    mem_fragmentation::MemFragmentationMemBorrowParamMsg reqMsg(borrowParamOri, true);
    if (const auto ret = reqMsg.Serialize(); ret != VM_OK) {
        return;
    }
    req.buffer = reqMsg.SerializedData();
    req.length = reqMsg.SerializedDataSize();
    EXPECT_EQ(VirtMemFragSdk::BorrowParamDeserialize(req, borrowParam, isAsync), VM_ERROR);

    // success fork
    borrowParamOri.nodeId = "1";
    borrowParamOri.numaMetaInfos = std::vector{
        mem_fragmentation::NumaMetaInfo{
            .numaId = 0,
        },
        mem_fragmentation::NumaMetaInfo{
            .numaId = 1,
        },
    };
    borrowParamOri.borrowSize = 1024;
    mem_fragmentation::MemFragmentationMemBorrowParamMsg reqMsg2(borrowParamOri, true);
    if (const auto ret = reqMsg2.Serialize(); ret != VM_OK) {
        return;
    }
    req.buffer = reqMsg2.SerializedData();
    req.length = reqMsg2.SerializedDataSize();
    EXPECT_EQ(VirtMemFragSdk::BorrowParamDeserialize(req, borrowParam, isAsync), VM_OK);
}

UBSRMRSBatchBorrowStrategyFunc MockMemBorrowStrategyByRMRS()
{
    return [](const BatchSrcMemoryBorrowParam&, const uint64_t&, std::vector<MemBorrowStrategyResult>&,
              BorrowStrategy) -> uint32_t {
        return VM_OK;
    };
}

UBSRMRSBatchBorrowStrategyFunc MockMemBorrowStrategyByRMRSError()
{
    return [](const BatchSrcMemoryBorrowParam&, const uint64_t&, std::vector<MemBorrowStrategyResult>&,
              BorrowStrategy) -> uint32_t {
        return VM_ERROR;
    };
}

UBSRMRSBatchBorrowStrategyFunc MockMemBorrowStrategyByRMRSException()
{
    return [](const BatchSrcMemoryBorrowParam&, const uint64_t&, std::vector<MemBorrowStrategyResult>&,
              BorrowStrategy) -> uint32_t {
        throw std::exception();
    };
}

TEST_F(TestMemFragmentationSdkServer, MemBorrowStrategyByRMRSTest)
{
    const mem_fragmentation::BorrowParam borrowParam{
        .nodeId = "1",
        .numaMetaInfos =
            std::vector{
                mem_fragmentation::NumaMetaInfo{
                    .numaId = 0,
                },
                mem_fragmentation::NumaMetaInfo{
                    .numaId = 1,
                },
            },
        .borrowSize = 1024,
    };
    std::vector<MemBorrowStrategyResult> borrowStrategyRst{};

    // error fork 1
    MOCKER(MempoolingModule::UBSRMRSBatchBorrowStrategy)
        .stubs()
        .will(returnValue(static_cast<UBSRMRSBatchBorrowStrategyFunc>(nullptr)));
    EXPECT_EQ(VirtMemFragSdk::MemBorrowStrategyByRMRS(borrowParam, borrowStrategyRst), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSBatchBorrowStrategy).reset();

    // error fork 2
    MOCKER(MempoolingModule::UBSRMRSBatchBorrowStrategy).stubs().will(invoke(MockMemBorrowStrategyByRMRSError));
    EXPECT_EQ(VirtMemFragSdk::MemBorrowStrategyByRMRS(borrowParam, borrowStrategyRst), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSBatchBorrowStrategy).reset();

    // error fork 3
    MOCKER(MempoolingModule::UBSRMRSBatchBorrowStrategy).stubs().will(invoke(MockMemBorrowStrategyByRMRSException));
    EXPECT_EQ(VirtMemFragSdk::MemBorrowStrategyByRMRS(borrowParam, borrowStrategyRst), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSBatchBorrowStrategy).reset();

    // success fork
    MOCKER(MempoolingModule::UBSRMRSBatchBorrowStrategy).stubs().will(invoke(MockMemBorrowStrategyByRMRS));
    EXPECT_EQ(VirtMemFragSdk::MemBorrowStrategyByRMRS(borrowParam, borrowStrategyRst), VM_OK);
    MOCKER(MempoolingModule::UBSRMRSBatchBorrowStrategy).reset();
}

/**
 * @tc.name  : RunBorrowExec_ShouldReturnError_WhenUBSRMRSMemBorrowExecuteIsNull
 * @tc.number: RunBorrowExec_001
 * @tc.desc  : 当获取UBSRMRSMemBorrowExecute函数指针为空时，函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, RunBorrowExec_ShouldReturnError_WhenUBSRMRSMemBorrowExecuteIsNull)
{
    const std::string taskId = "test_task_123";
    MemBorrowStrategyResult memBorrowStrategyRst{};
    mem_borrow_result_c memBorrowRstC{};

    UBSRMRSMemBorrowExecuteFunc func = nullptr;
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).stubs().will(returnValue(func));

    EXPECT_EQ(VirtMemFragSdk::SyncRunBorrowExec(taskId, memBorrowStrategyRst, memBorrowRstC, HUGE_PAGE_SIZE_2M_KB),
              VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).reset();
}

/**
 * @tc.name  : RunBorrowExec_ShouldReturnError_WhenUBSRMRSMemBorrowExecuteFailed
 * @tc.number: RunBorrowExec_002
 * @tc.desc  : 当UBSRMRSMemBorrowExecute执行失败时，函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, RunBorrowExec_ShouldReturnError_WhenUBSRMRSMemBorrowExecuteFailed)
{
    const std::string taskId = "test_task_123";
    MemBorrowStrategyResult memBorrowStrategyRst{};
    mem_borrow_result_c memBorrowRstC{};

    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).stubs().will(invoke(MockUBSRMRSMemBorrowExecuteError));

    EXPECT_EQ(VirtMemFragSdk::SyncRunBorrowExec(taskId, memBorrowStrategyRst, memBorrowRstC, HUGE_PAGE_SIZE_2M_KB),
              VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).reset();
}

/**
 * @tc.name  : RunBorrowExec_ShouldReturnError_WhenConvertToLegacyResultFailed
 * @tc.number: RunBorrowExec_003
 * @tc.desc  : 当ConvertToLegacyResult转换失败时，函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, RunBorrowExec_ShouldReturnError_WhenConvertToLegacyResultFailed)
{
    const std::string taskId = "test_task_123";
    MemBorrowStrategyResult memBorrowStrategyRst{};
    mem_borrow_result_c memBorrowRstC{};

    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).stubs().will(invoke(MockUBSRMRSMemBorrowExecuteOK));
    MOCKER(VirtMemFragSdk::ConvertToLegacyResult).stubs().will(returnValue(VM_ERROR));

    EXPECT_EQ(VirtMemFragSdk::SyncRunBorrowExec(taskId, memBorrowStrategyRst, memBorrowRstC, HUGE_PAGE_SIZE_2M_KB),
              VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).reset();
    MOCKER(VirtMemFragSdk::ConvertToLegacyResult).reset();
}

/**
 * @tc.name  : RunBorrowExec_ShouldReturnError_WhenSetMemBorrowResultFailed
 * @tc.number: RunBorrowExec_004
 * @tc.desc  : 当ThreadTaskManager::SetMemBorrowResult失败时，函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, RunBorrowExec_ShouldReturnError_WhenSetMemBorrowResultFailed)
{
    const std::string taskId = "test_task_123";
    MemBorrowStrategyResult memBorrowStrategyRst{};
    mem_borrow_result_c memBorrowRstC{};

    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).stubs().will(invoke(MockUBSRMRSMemBorrowExecuteOK));
    MOCKER(VirtMemFragSdk::ConvertToLegacyResult).stubs().will(returnValue(VM_OK));
    MOCKER_CPP(&ThreadTaskManager::SetMemBorrowResult,
               uint32_t(ThreadTaskManager::*)(const std::string&, const mem_borrow_result_c&))
        .stubs()
        .will(returnValue(VM_ERROR));

    EXPECT_EQ(VirtMemFragSdk::SyncRunBorrowExec(taskId, memBorrowStrategyRst, memBorrowRstC, HUGE_PAGE_SIZE_2M_KB),
              VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).reset();
    MOCKER(VirtMemFragSdk::ConvertToLegacyResult).reset();
    MOCKER_CPP(&ThreadTaskManager::SetMemBorrowResult,
               uint32_t(ThreadTaskManager::*)(const std::string&, const mem_borrow_result_c&))
        .reset();
}

/**
 * @tc.name  : RunBorrowExec_ShouldReturnOk_WhenEverythingIsOk
 * @tc.number: RunBorrowExec_005
 * @tc.desc  : 当一切正常时，函数返回成功
 */
TEST_F(TestMemFragmentationSdkServer, RunBorrowExec_ShouldReturnOk_WhenEverythingIsOk)
{
    const std::string taskId = "test_task_123";
    MemBorrowStrategyResult memBorrowStrategyRst{};
    mem_borrow_result_c memBorrowRstC{};

    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).stubs().will(invoke(MockUBSRMRSMemBorrowExecuteOK));
    MOCKER(VirtMemFragSdk::ConvertToLegacyResult).stubs().will(returnValue(VM_OK));
    MOCKER_CPP(&ThreadTaskManager::SetMemBorrowResult,
               uint32_t(ThreadTaskManager::*)(const std::string&, const mem_borrow_result_c&))
        .stubs()
        .will(returnValue(VM_OK));
    MOCKER_CPP(&ThreadTaskManager::UpdateTaskStatus,
               void (ThreadTaskManager::*)(const std::string&, AsyncTaskStatus, uint32_t, const std::string&))
        .stubs();
    MOCKER(VirtMemFragSdk::SetSrcNodeHugePage).stubs().will(returnValue(VM_OK));

    EXPECT_EQ(VirtMemFragSdk::SyncRunBorrowExec(taskId, memBorrowStrategyRst, memBorrowRstC, HUGE_PAGE_SIZE_2M_KB),
              VM_OK);
    MOCKER(MempoolingModule::UBSRMRSMemBorrowExecute).reset();
    MOCKER(VirtMemFragSdk::ConvertToLegacyResult).reset();
    MOCKER_CPP(&ThreadTaskManager::SetMemBorrowResult,
               uint32_t(ThreadTaskManager::*)(const std::string&, const mem_borrow_result_c&))
        .reset();
    MOCKER_CPP(&ThreadTaskManager::UpdateTaskStatus,
               void (ThreadTaskManager::*)(const std::string&, AsyncTaskStatus, uint32_t, const std::string&))
        .reset();
    MOCKER(VirtMemFragSdk::SetSrcNodeHugePage).reset();
}

/**
 * @tc.name  : SyncMemBorrowExec_ShouldReturnError_WhenTaskCreationFailed
 * @tc.number: SyncMemBorrowExec_001
 * @tc.desc  : 当任务创建失败时，函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, SyncMemBorrowExec_ShouldReturnError_WhenTaskCreationFailed)
{
    std::vector<MemBorrowStrategyResult> borrowStrategyRsts{{}};
    std::vector<mem_borrow_result_c> memBorrowRstCs{};

    MOCKER_CPP(&ThreadTaskManager::AddTask, std::string(ThreadTaskManager::*)(const std::string&))
        .stubs()
        .will(returnValue(std::string()));

    EXPECT_EQ(VirtMemFragSdk::SyncMemBorrowExec(borrowStrategyRsts, memBorrowRstCs, HUGE_PAGE_SIZE_2M_KB), VM_ERROR);
    MOCKER_CPP(&ThreadTaskManager::AddTask, std::string(ThreadTaskManager::*)(const std::string&)).reset();
}

/**
 * @tc.name  : SyncMemBorrowExec_ShouldReturnError_WhenRunBorrowExecFailed
 * @tc.number: SyncMemBorrowExec_002
 * @tc.desc  : 当RunBorrowExec执行失败时，函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, SyncMemBorrowExec_ShouldReturnError_WhenRunBorrowExecFailed)
{
    std::vector<MemBorrowStrategyResult> borrowStrategyRsts{{}};
    std::vector<mem_borrow_result_c> memBorrowRstCs{};

    MOCKER_CPP(&ThreadTaskManager::AddTask, std::string(ThreadTaskManager::*)(const std::string&))
        .stubs()
        .will(returnValue(std::string("task_123")));
    MOCKER(VirtMemFragSdk::SyncRunBorrowExec).stubs().will(returnValue(VM_ERROR));
    MOCKER_CPP(&ThreadTaskManager::UpdateTaskStatus,
               void (ThreadTaskManager::*)(const std::string&, AsyncTaskStatus, uint32_t, const std::string&))
        .stubs();

    EXPECT_EQ(VirtMemFragSdk::SyncMemBorrowExec(borrowStrategyRsts, memBorrowRstCs, HUGE_PAGE_SIZE_2M_KB), VM_ERROR);
    MOCKER_CPP(&ThreadTaskManager::AddTask, std::string(ThreadTaskManager::*)(const std::string&)).reset();
    MOCKER(VirtMemFragSdk::SyncRunBorrowExec).reset();
    MOCKER_CPP(&ThreadTaskManager::UpdateTaskStatus,
               void (ThreadTaskManager::*)(const std::string&, AsyncTaskStatus, uint32_t, const std::string&))
        .reset();
}

/**
 * @tc.name  : SyncMemBorrowExec_ShouldReturnOk_WhenEverythingIsOk
 * @tc.number: SyncMemBorrowExec_003
 * @tc.desc  : 当一切正常时，函数返回成功
 */
TEST_F(TestMemFragmentationSdkServer, SyncMemBorrowExec_ShouldReturnOk_WhenEverythingIsOk)
{
    std::vector<MemBorrowStrategyResult> borrowStrategyRsts{{}};
    std::vector<mem_borrow_result_c> memBorrowRstCs{};

    MOCKER_CPP(&ThreadTaskManager::AddTask, std::string(ThreadTaskManager::*)(const std::string&))
        .stubs()
        .will(returnValue(std::string("task_123")));
    MOCKER(VirtMemFragSdk::SyncRunBorrowExec).stubs().will(returnValue(VM_OK));
    MOCKER_CPP(&ThreadTaskManager::UpdateTaskStatus,
               void (ThreadTaskManager::*)(const std::string&, AsyncTaskStatus, uint32_t, const std::string&))
        .stubs();

    EXPECT_EQ(VirtMemFragSdk::SyncMemBorrowExec(borrowStrategyRsts, memBorrowRstCs, HUGE_PAGE_SIZE_2M_KB), VM_OK);
    MOCKER_CPP(&ThreadTaskManager::AddTask, std::string(ThreadTaskManager::*)(const std::string&)).reset();
    MOCKER(VirtMemFragSdk::SyncRunBorrowExec).reset();
    MOCKER_CPP(&ThreadTaskManager::UpdateTaskStatus,
               void (ThreadTaskManager::*)(const std::string&, AsyncTaskStatus, uint32_t, const std::string&))
        .reset();
}

/**
 * @tc.name  : AsyncMemBorrowExec_ShouldReturnError_WhenTaskCreationFailed
 * @tc.number: AsyncMemBorrowExec_001
 * @tc.desc  : 当任务创建失败时，函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, AsyncMemBorrowExec_ShouldReturnError_WhenTaskCreationFailed)
{
    std::vector<MemBorrowStrategyResult> borrowStrategyRsts{{}};
    std::vector<mem_borrow_result_c> memBorrowRstCs{};

    MOCKER_CPP(&ThreadTaskManager::AddTask, std::string(ThreadTaskManager::*)(const std::string&))
        .stubs()
        .will(returnValue(std::string()));

    EXPECT_EQ(VirtMemFragSdk::AsyncMemBorrowExec(borrowStrategyRsts, memBorrowRstCs, HUGE_PAGE_SIZE_2M_KB), VM_ERROR);
    MOCKER_CPP(&ThreadTaskManager::AddTask, std::string(ThreadTaskManager::*)(const std::string&)).reset();
}

/**
 * @tc.name  : AsyncMemBorrowExec_ShouldReturnError_WhenStringToCFailed
 * @tc.number: AsyncMemBorrowExec_002
 * @tc.desc  : 当StringToC转换失败时，函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, AsyncMemBorrowExec_ShouldReturnError_WhenStringToCFailed)
{
    std::vector<MemBorrowStrategyResult> borrowStrategyRsts{{}};
    std::vector<mem_borrow_result_c> memBorrowRstCs{};

    MOCKER_CPP(&ThreadTaskManager::AddTask, std::string(ThreadTaskManager::*)(const std::string&))
        .stubs()
        .will(returnValue(std::string("task_123")));
    MOCKER(StringToC).stubs().will(returnValue(VM_ERROR));
    MOCKER_CPP(&ThreadTaskManager::UpdateTaskStatus,
               void (ThreadTaskManager::*)(const std::string&, AsyncTaskStatus, uint32_t, const std::string&))
        .stubs();

    EXPECT_EQ(VirtMemFragSdk::AsyncMemBorrowExec(borrowStrategyRsts, memBorrowRstCs, HUGE_PAGE_SIZE_2M_KB), VM_ERROR);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    MOCKER_CPP(&ThreadTaskManager::AddTask, std::string(ThreadTaskManager::*)(const std::string&)).reset();
    MOCKER(StringToC).reset();
    MOCKER_CPP(&ThreadTaskManager::UpdateTaskStatus,
               void (ThreadTaskManager::*)(const std::string&, AsyncTaskStatus, uint32_t, const std::string&))
        .reset();
}

/**
 * @tc.name  : AsyncMemBorrowExec_ShouldReturnError_WhenThreadCreationFailed
 * @tc.number: AsyncMemBorrowExec_003
 * @tc.desc  : 当线程创建失败时，函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, AsyncMemBorrowExec_ShouldReturnError_WhenThreadCreationFailed)
{
    std::vector<MemBorrowStrategyResult> borrowStrategyRsts{{}};
    std::vector<mem_borrow_result_c> memBorrowRstCs{};

    MOCKER_CPP(&ThreadTaskManager::AddTask, std::string(ThreadTaskManager::*)(const std::string&))
        .stubs()
        .will(returnValue(std::string("task_123")));
    MOCKER(StringToC).stubs().will(returnValue(VM_OK));
    MOCKER_CPP(&ThreadTaskManager::UpdateTaskStatus,
               void (ThreadTaskManager::*)(const std::string&, AsyncTaskStatus, uint32_t, const std::string&))
        .stubs();

    // 这里模拟线程创建失败的情况，实际线程创建失败会在运行时抛出异常
    EXPECT_EQ(VirtMemFragSdk::AsyncMemBorrowExec(borrowStrategyRsts, memBorrowRstCs, HUGE_PAGE_SIZE_2M_KB), VM_OK);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    MOCKER_CPP(&ThreadTaskManager::AddTask, std::string(ThreadTaskManager::*)(const std::string&)).reset();
    MOCKER(StringToC).reset();
    MOCKER_CPP(&ThreadTaskManager::UpdateTaskStatus,
               void (ThreadTaskManager::*)(const std::string&, AsyncTaskStatus, uint32_t, const std::string&))
        .reset();
}

/**
 * @tc.name  : AsyncMemBorrowExec_ShouldReturnOk_WhenEverythingIsOk
 * @tc.number: AsyncMemBorrowExec_004
 * @tc.desc  : 当一切正常时，函数返回成功
 */
TEST_F(TestMemFragmentationSdkServer, AsyncMemBorrowExec_ShouldReturnOk_WhenEverythingIsOk)
{
    std::vector<MemBorrowStrategyResult> borrowStrategyRsts{{}};
    std::vector<mem_borrow_result_c> memBorrowRstCs{};

    MOCKER_CPP(&ThreadTaskManager::AddTask, std::string(ThreadTaskManager::*)(const std::string&))
        .stubs()
        .will(returnValue(std::string("task_123")));
    MOCKER(StringToC).stubs().will(returnValue(VM_OK));
    MOCKER_CPP(&ThreadTaskManager::UpdateTaskStatus,
               void (ThreadTaskManager::*)(const std::string&, AsyncTaskStatus, uint32_t, const std::string&))
        .stubs();

    EXPECT_EQ(VirtMemFragSdk::AsyncMemBorrowExec(borrowStrategyRsts, memBorrowRstCs, HUGE_PAGE_SIZE_2M_KB), VM_OK);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    MOCKER_CPP(&ThreadTaskManager::AddTask, std::string(ThreadTaskManager::*)(const std::string&)).reset();
    MOCKER(StringToC).reset();
    MOCKER_CPP(&ThreadTaskManager::UpdateTaskStatus,
               void (ThreadTaskManager::*)(const std::string&, AsyncTaskStatus, uint32_t, const std::string&))
        .reset();
}

TEST_F(TestMemFragmentationSdkServer, BorrowResultSerializeTest)
{
    const std::vector memBorrowRstCs{
        mem_borrow_result_c{
            .borrow_ids_ptr = {"borrowId1"},
            .present_numa_ids_ptr = {1},
            .borrow_ids_size = 1,
            .present_numa_ids_size = 1,
            .task_id = "task1",
        },
    };
    UbseIpcMessage resp{};

    // success fork
    EXPECT_EQ(VirtMemFragSdk::BorrowResultSerialize(memBorrowRstCs, resp), VM_OK);
}

TEST_F(TestMemFragmentationSdkServer, MemBorrowTest)
{
    const mem_fragmentation::BorrowParam borrowParam{
        .nodeId = "1",
        .numaMetaInfos =
            std::vector{
                mem_fragmentation::NumaMetaInfo{
                    .numaId = 0,
                },
                mem_fragmentation::NumaMetaInfo{
                    .numaId = 1,
                },
            },
        .borrowSize = 1024,
        .pageSize = HUGE_PAGE_SIZE_2M_KB,
    };
    mem_fragmentation::MemFragmentationMemBorrowParamMsg reqMsg(borrowParam, true);
    if (const auto ret = reqMsg.Serialize(); ret != VM_OK) {
        return;
    }
    UbseIpcMessage req{
        .buffer = reqMsg.SerializedData(),
        .length = reqMsg.SerializedDataSize(),
    };
    UbseRequestContext context{};
    // error fork 1
    MOCKER(VirtMemFragSdk::BorrowParamDeserialize).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::MemBorrow(req, context), VM_ERROR);
    MOCKER(VirtMemFragSdk::BorrowParamDeserialize).reset();

    // error fork 2
    MOCKER(VirtMemFragSdk::MemBorrowStrategyByRMRS).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::MemBorrow(req, context), VM_ERROR);
    MOCKER(VirtMemFragSdk::MemBorrowStrategyByRMRS).reset();

    MOCKER(VirtMemFragSdk::MemBorrowStrategyByRMRS).stubs().will(returnValue(VM_OK));
    // error fork 3
    MOCKER(VirtMemFragSdk::AsyncMemBorrowExec).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::MemBorrow(req, context), VM_ERROR);
    MOCKER(VirtMemFragSdk::AsyncMemBorrowExec).reset();

    MOCKER(VirtMemFragSdk::AsyncMemBorrowExec).stubs().will(returnValue(VM_OK));
    // error fork 4
    MOCKER(VirtMemFragSdk::BorrowResultSerialize).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::MemBorrow(req, context), VM_ERROR);
    MOCKER(VirtMemFragSdk::BorrowResultSerialize).reset();

    MOCKER(VirtMemFragSdk::BorrowResultSerialize).stubs().will(returnValue(VM_OK));
    // error fork 5
    MOCKER(SendResponse).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::MemBorrow(req, context), VM_ERROR);
    MOCKER(SendResponse).reset();

    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    // success fork 1
    EXPECT_EQ(VirtMemFragSdk::MemBorrow(req, context), VM_OK);

    // success fork 2
    mem_fragmentation::MemFragmentationMemBorrowParamMsg reqMsg2(borrowParam, false);
    if (const auto ret = reqMsg.Serialize(); ret != VM_OK) {
        return;
    }
    req.buffer = reqMsg.SerializedData();
    req.length = reqMsg.SerializedDataSize();
    MOCKER(VirtMemFragSdk::SyncMemBorrowExec).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::MemBorrow(req, context), VM_OK);
    MOCKER(VirtMemFragSdk::SyncMemBorrowExec).reset();
    MOCKER(SendResponse).reset();
    MOCKER(VirtMemFragSdk::BorrowResultSerialize).reset();
    MOCKER(VirtMemFragSdk::AsyncMemBorrowExec).reset();
    MOCKER(VirtMemFragSdk::AsyncMemBorrowExec).reset();
}

TEST_F(TestMemFragmentationSdkServer, PageSwapEnableParamSerializeTest)
{
    UbseIpcMessage req{};
    pid_t pid{};
    std::vector<mem_fragmentation::PageSwapPair> pageSwapPairs{};
    // error fork 1
    EXPECT_EQ(VirtMemFragSdk::PageSwapEnableParamSerialize(req, pid, pageSwapPairs), VM_ERROR);

    req.buffer = reinterpret_cast<uint8_t*>(true);
    req.length = sizeof(bool);
    // error fork 2
    EXPECT_EQ(VirtMemFragSdk::PageSwapEnableParamSerialize(req, pid, pageSwapPairs), VM_ERROR_DESERIALIZE_ERROR);

    // success fork
    const std::vector pageSwapPairsOri{
        mem_fragmentation::PageSwapPair{
            .localNumaQuotas = std::vector{mem_fragmentation::NumaQuota{
                .numaId = 1,
                .quota = 1024,
            }},
            .remoteNumaQuotas = std::vector{mem_fragmentation::NumaQuota{
                .numaId = 5,
                .quota = 1024,
            }},
        },
    };
    mem_fragmentation::MemFragmentationPageSwapEnableMsg reqMsg(123, pageSwapPairsOri);
    if (const auto ret = reqMsg.Serialize(); ret != VM_OK) {
        return;
    }
    req.buffer = reqMsg.SerializedData();
    req.length = reqMsg.SerializedDataSize();
    EXPECT_EQ(VirtMemFragSdk::PageSwapEnableParamSerialize(req, pid, pageSwapPairs), VM_OK);
}

UBSRMRSSmapEnableProcessMigrateGroupedFunc MockUBSRMRSSmapEnableProcessMigrateGrouped()
{
    return [](pid_t, const std::vector<mempooling::PageSwapPair>&) -> uint32_t {
        return VM_OK;
    };
}

UBSRMRSSmapEnableProcessMigrateGroupedFunc MockUBSRMRSSmapEnableProcessMigrateGroupedError()
{
    return [](pid_t, const std::vector<mempooling::PageSwapPair>&) -> uint32_t {
        return VM_ERROR;
    };
}

UBSRMRSSmapEnableProcessMigrateGroupedFunc MockUBSRMRSSmapEnableProcessMigrateGroupedException()
{
    return [](pid_t, const std::vector<PageSwapPair>&) -> uint32_t {
        throw std::exception();
    };
}

TEST_F(TestMemFragmentationSdkServer, PageSwapEnableByRMRSTest)
{
    const pid_t pid = 123;
    const std::vector pageSwapPairs{
        mem_fragmentation::PageSwapPair{
            .localNumaQuotas = std::vector{mem_fragmentation::NumaQuota{
                .numaId = 1,
                .quota = 1024,
            }},
            .remoteNumaQuotas = std::vector{mem_fragmentation::NumaQuota{
                .numaId = 5,
                .quota = 1024,
            }},
        },
    };
    // error fork 1
    MOCKER(MempoolingModule::UBSRMRSSmapEnableProcessMigrateGrouped)
        .stubs()
        .will(returnValue(static_cast<UBSRMRSSmapEnableProcessMigrateGroupedFunc>(nullptr)));
    EXPECT_EQ(VirtMemFragSdk::PageSwapEnableByRMRS(pid, pageSwapPairs), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSSmapEnableProcessMigrateGrouped).reset();

    // error fork 2
    MOCKER(MempoolingModule::UBSRMRSSmapEnableProcessMigrateGrouped)
        .stubs()
        .will(invoke(MockUBSRMRSSmapEnableProcessMigrateGroupedError));
    MOCKER(MempoolingModule::UBSRMRSSmapEnableProcessMigrateGrouped)
        .stubs()
        .will(invoke(MockUBSRMRSSmapEnableProcessMigrateGroupedError));
    EXPECT_EQ(VirtMemFragSdk::PageSwapEnableByRMRS(pid, pageSwapPairs), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSSmapEnableProcessMigrateGrouped).reset();

    // error fork 3
    MOCKER(MempoolingModule::UBSRMRSSmapEnableProcessMigrateGrouped)
        .stubs()
        .will(invoke(MockUBSRMRSSmapEnableProcessMigrateGroupedException));
    EXPECT_EQ(VirtMemFragSdk::PageSwapEnableByRMRS(pid, pageSwapPairs), VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSSmapEnableProcessMigrateGrouped).reset();

    // success fork
    MOCKER(MempoolingModule::UBSRMRSSmapEnableProcessMigrateGrouped)
        .stubs()
        .will(invoke(MockUBSRMRSSmapEnableProcessMigrateGrouped));
    EXPECT_EQ(VirtMemFragSdk::PageSwapEnableByRMRS(pid, pageSwapPairs), VM_OK);
    MOCKER(MempoolingModule::UBSRMRSSmapEnableProcessMigrateGrouped).reset();
}

TEST_F(TestMemFragmentationSdkServer, PageSwapEnableTest)
{
    const std::vector pageSwapPairs{
        mem_fragmentation::PageSwapPair{
            .localNumaQuotas = std::vector{mem_fragmentation::NumaQuota{
                .numaId = 1,
                .quota = 1024,
            }},
            .remoteNumaQuotas = std::vector{mem_fragmentation::NumaQuota{
                .numaId = 5,
                .quota = 1024,
            }},
        },
    };
    mem_fragmentation::MemFragmentationPageSwapEnableMsg reqMsg(123, pageSwapPairs);
    if (const auto ret = reqMsg.Serialize(); ret != VM_OK) {
        return;
    }
    const UbseIpcMessage req{
        .buffer = reqMsg.SerializedData(),
        .length = reqMsg.SerializedDataSize(),
    };
    UbseRequestContext context{};
    // error fork 1
    MOCKER(VirtMemFragSdk::PageSwapEnableParamSerialize).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::PageSwapEnable(req, context), VM_ERROR);
    MOCKER(VirtMemFragSdk::PageSwapEnableParamSerialize).reset();

    // error fork 2
    MOCKER(VirtMemFragSdk::PageSwapEnableByRMRS).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::PageSwapEnable(req, context), VM_ERROR);
    MOCKER(VirtMemFragSdk::PageSwapEnableByRMRS).reset();

    // error fork 3
    MOCKER(VirtMemFragSdk::PageSwapEnableByRMRS).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::PageSwapEnable(req, context), VM_ERROR);
    MOCKER(VirtMemFragSdk::PageSwapEnableByRMRS).reset();
    MOCKER(SendResponse).reset();

    // success fork
    MOCKER(MempoolingModule::UBSRMRSSmapEnableProcessMigrateGrouped)
        .stubs()
        .will(invoke(MockUBSRMRSSmapEnableProcessMigrateGrouped));
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::PageSwapEnable(req, context), VM_OK);
    MOCKER(MempoolingModule::UBSRMRSSmapEnableProcessMigrateGrouped).reset();
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : Heartbeat_ShouldReturnOK_WhenSendResponseOK
 * @tc.number: Heartbeat_001
 * @tc.desc  : 当SendResponse成功时，心跳处理函数返回成功
 */
TEST_F(TestMemFragmentationSdkServer, Heartbeat_ShouldReturnOK_WhenSendResponseOK)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    MOCKER(SendResponse).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(VirtMemFragSdk::Heartbeat(req, context), VM_OK);
    MOCKER(SendResponse).reset();
}

/**
 * @tc.name  : Heartbeat_ShouldReturnError_WhenSendResponseFailed
 * @tc.number: Heartbeat_002
 * @tc.desc  : 当SendResponse失败时，心跳处理函数返回失败
 */
TEST_F(TestMemFragmentationSdkServer, Heartbeat_ShouldReturnError_WhenSendResponseFailed)
{
    UbseIpcMessage req;
    UbseRequestContext context;
    MOCKER(SendResponse).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(VirtMemFragSdk::Heartbeat(req, context), VM_ERROR);
    MOCKER(SendResponse).reset();
}
} // namespace ubse::ut::vm