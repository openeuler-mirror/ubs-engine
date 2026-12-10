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

#include "test_resource_query.h"

#include <mempooling_module.h>
#include <stdexcept>
#include "mempooling_def.h"

#include "mockcpp/mockcpp.hpp"
#include "resource_query.h"

namespace vm {
VmResult ConvertVmDomainInfoVector2HostVmDomainInfo(std::vector<mempooling::VmDomainInfo>& vmInfoList,
                                                    HostVmDomainInfo& hostVmDomainInfo);
VmResult ConvertNumaInfoVector2HostNumaCpuInfo(std::vector<mempooling::NumaInfo>& numaInfos,
                                               HostNumaCpuInfo& hostNumaCpuInfo);
} // namespace vm

using namespace vm;
using namespace ::vm::mempooling;
namespace ubse::ut::vm {
void TestResourceQuery::SetUp()
{
    Test::SetUp();
}

void TestResourceQuery::TearDown()
{
    GlobalMockObject::verify();
    Test::TearDown();
}

TEST_F(TestResourceQuery, GetLocalHostVmCollectData)
{
    HostVmDomainInfo mockHostVmDomainInfo{
        "0", "0", "metric", {{"uuid", "name", "state", 1, 1000, 0, 0, "nodeId", "host", 1, 1, {{1, {1, 1, 1, 1, 1}}}}}};
    HostNumaCpuInfo mockHostNumaCpuInfo{"0", "0", 1, "metric", {}};
    HostVmDomainInfo hostVmDomainInfo;
    HostNumaCpuInfo hostNumaCpuInfo;
    MOCKER(ResourceQuery::GetLocalHostVmDomainInfo)
        .stubs()
        .with(outBound(mockHostVmDomainInfo))
        .will(returnValue(VM_OK));
    MOCKER(ResourceQuery::GetLocalHostNumaInfo).stubs().with(outBound(mockHostNumaCpuInfo)).will(returnValue(VM_OK));
    auto ret = ResourceQuery::GetLocalHostVmCollectData(hostVmDomainInfo, hostNumaCpuInfo);
    EXPECT_EQ(ret, VM_OK);
    EXPECT_EQ(hostVmDomainInfo.toString(), mockHostVmDomainInfo.toString());
    EXPECT_EQ(hostNumaCpuInfo.toString(), mockHostNumaCpuInfo.toString());
}

TEST_F(TestResourceQuery, GetLocalHostVmCollectDataFail)
{
    HostVmDomainInfo hostVmDomainInfo;
    HostNumaCpuInfo hostNumaCpuInfo;
    MOCKER(ResourceQuery::GetLocalHostVmDomainInfo).stubs().will(returnValue(VM_ERROR));
    auto ret = ResourceQuery::GetLocalHostVmCollectData(hostVmDomainInfo, hostNumaCpuInfo);
    EXPECT_EQ(ret, VM_ERROR);
    MOCKER(ResourceQuery::GetLocalHostVmDomainInfo).reset();
    MOCKER(ResourceQuery::GetLocalHostVmDomainInfo).stubs().will(returnValue(VM_OK));
    MOCKER(ResourceQuery::GetLocalHostNumaInfo).stubs().will(returnValue(VM_ERROR));
    ret = ResourceQuery::GetLocalHostVmCollectData(hostVmDomainInfo, hostNumaCpuInfo);
    EXPECT_EQ(ret, VM_ERROR);
}

UBSRMRSGetVmInfoListOnNodeFunc MockUBSRMRSGetVmInfoListOnNode()
{
    return [](std::vector<::vm::mempooling::VmDomainInfo>& vmInfoList) {
        ::vm::mempooling::VmDomainInfo vmInfo{{}, {}, 0};
        vmInfoList.push_back(vmInfo);
        return VM_OK;
    };
}

UBSRMRSGetVmInfoListOnNodeFunc MockUBSRMRSGetVmInfoListOnNodeErr()
{
    return [](std::vector<::vm::mempooling::VmDomainInfo>& vmInfoList) {
        return VM_ERROR;
    };
}

TEST_F(TestResourceQuery, GetLocalHostVmDomainInfo)
{
    HostVmDomainInfo hostVmDomainInfo{
        "0", "0", "metric", {{"uuid", "name", "state", 1, 1000, 0, 0, "nodeId", "host", 1, 1, {{1, {1, 1, 1, 1, 1}}}}}};
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetVmInfoListOnNode));
    auto ret = ResourceQuery::GetLocalHostVmDomainInfo(hostVmDomainInfo);
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestResourceQuery, GetLocalHostVmDomainInfoFail)
{
    HostVmDomainInfo hostVmDomainInfo{};
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode)
        .stubs()
        .will(returnValue(static_cast<UBSRMRSGetVmInfoListOnNodeFunc>(nullptr)));
    auto ret = ResourceQuery::GetLocalHostVmDomainInfo(hostVmDomainInfo);
    EXPECT_EQ(ret, VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).reset();
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetVmInfoListOnNodeErr));
    ret = ResourceQuery::GetLocalHostVmDomainInfo(hostVmDomainInfo);
    EXPECT_EQ(ret, VM_ERROR);
}

UBSRMRSGetNumaInfoListOnNodeFunc UBSRMRSGetNumaInfoListOnNode()
{
    return [](std::vector<::vm::mempooling::NumaInfo>& numaInfoList) {
        ::vm::mempooling::NumaInfo numaInfo{};
        numaInfoList.push_back(numaInfo);
        return VM_OK;
    };
}

UBSRMRSGetNumaInfoListOnNodeFunc UBSRMRSGetNumaInfoListOnNodeErr()
{
    return [](std::vector<::vm::mempooling::NumaInfo>& numaInfoList) {
        return VM_ERROR;
    };
}

TEST_F(TestResourceQuery, GetLocalHostNumaInfo)
{
    HostNumaCpuInfo hostNumaCpuInfo{"0", "0", 1, "metric", {}};
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).stubs().will(invoke(UBSRMRSGetNumaInfoListOnNode));
    auto ret = ResourceQuery::GetLocalHostNumaInfo(hostNumaCpuInfo);
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestResourceQuery, GetLocalHostNumaInfoFail)
{
    HostNumaCpuInfo hostNumaCpuInfo{};
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode)
        .stubs()
        .will(returnValue(static_cast<UBSRMRSGetNumaInfoListOnNodeFunc>(nullptr)));
    auto ret = ResourceQuery::GetLocalHostNumaInfo(hostNumaCpuInfo);
    EXPECT_EQ(ret, VM_ERROR);
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).reset();
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).stubs().will(invoke(UBSRMRSGetNumaInfoListOnNodeErr));
    ret = ResourceQuery::GetLocalHostNumaInfo(hostNumaCpuInfo);
    EXPECT_EQ(ret, VM_ERROR);
}
TEST_F(TestResourceQuery, ConvertVmDomainInfoVectorSuccess)
{
    std::vector<::vm::mempooling::VmDomainInfo> vmInfoList;
    ::vm::mempooling::VmDomainInfo first;
    first.metaData.nodeId = "node-a";
    first.metaData.hostName = "host-a";
    first.metaData.uuid = "uuid-1";
    first.metaData.name = "vm-1";
    first.metaData.pid = 100;
    first.timestamp = 10;
    ::vm::mempooling::VmDomainNumaInfo remoteNuma;
    remoteNuma.numaId = 0;
    remoteNuma.usedMem = 300;
    remoteNuma.isLocal = false;
    ::vm::mempooling::VmDomainNumaInfo localNuma;
    localNuma.numaId = 1;
    localNuma.usedMem = 500;
    localNuma.isLocal = true;
    first.numaInfo[0] = remoteNuma;
    first.numaInfo[1] = localNuma;

    ::vm::mempooling::VmDomainInfo second;
    second.metaData.nodeId = "node-b";
    second.metaData.hostName = "host-b";
    remoteNuma.numaId = 2;
    remoteNuma.usedMem = 200;
    second.numaInfo[2] = remoteNuma;

    vmInfoList.push_back(first);
    vmInfoList.push_back(second);

    HostVmDomainInfo hostVmDomainInfo;
    auto ret = ConvertVmDomainInfoVector2HostVmDomainInfo(vmInfoList, hostVmDomainInfo);
    EXPECT_EQ(ret, VM_OK);
    EXPECT_EQ(hostVmDomainInfo.nodeId, "node-a");
    EXPECT_EQ(hostVmDomainInfo.hostName, "host-a");
    ASSERT_EQ(hostVmDomainInfo.vmDomainInfos.size(), 2u);
    EXPECT_EQ(hostVmDomainInfo.vmDomainInfos[0].uuid, "uuid-1");
    EXPECT_EQ(hostVmDomainInfo.vmDomainInfos[0].pid, 100);
    EXPECT_EQ(hostVmDomainInfo.vmDomainInfos[0].timestamp, 10);
    EXPECT_EQ(hostVmDomainInfo.vmDomainInfos[0].remoteUsedMem, 300u);
    EXPECT_EQ(hostVmDomainInfo.vmDomainInfos[1].remoteUsedMem, 200u);
}

TEST_F(TestResourceQuery, ConvertNumaInfoVectorSuccess)
{
    std::vector<::vm::mempooling::NumaInfo> numaInfos;
    ::vm::mempooling::NumaInfo info;
    info.timestamp = 5;
    info.metaData.nodeId = "node-a";
    info.metaData.hostName = "host-a";
    info.metaData.numaId = 0;
    info.metaData.socketId = 1;
    info.metaData.isLocal = true;
    info.metaData.memTotal = 1000;
    info.metaData.memFree = 500;
    ::vm::mempooling::NumaPageData page;
    page.hugePageTotal = 100;
    page.hugePageFree = 40;
    info.metaData.numaPageInfo[NO_2048] = page;
    numaInfos.push_back(info);

    HostNumaCpuInfo hostNumaCpuInfo;
    auto ret = ConvertNumaInfoVector2HostNumaCpuInfo(numaInfos, hostNumaCpuInfo);
    EXPECT_EQ(ret, VM_OK);
    EXPECT_EQ(hostNumaCpuInfo.nodeId, "node-a");
    EXPECT_EQ(hostNumaCpuInfo.hostName, "host-a");
    EXPECT_EQ(hostNumaCpuInfo.timestamp, 5);
    ASSERT_EQ(hostNumaCpuInfo.numaCpuInfos.size(), 1u);
    EXPECT_EQ(hostNumaCpuInfo.numaCpuInfos[0].id, 0u);
    EXPECT_EQ(hostNumaCpuInfo.numaCpuInfos[0].socketId, 1);
    EXPECT_EQ(hostNumaCpuInfo.numaCpuInfos[0].memTotal, 1000u);
    EXPECT_EQ(hostNumaCpuInfo.numaCpuInfos[0].nrHugePage, 100u);
    EXPECT_EQ(hostNumaCpuInfo.numaCpuInfos[0].freeHugePage, 40u);
}

TEST_F(TestResourceQuery, ConvertNumaInfoVectorNegativeNumaId)
{
    std::vector<::vm::mempooling::NumaInfo> numaInfos;
    ::vm::mempooling::NumaInfo info;
    info.metaData.numaId = -1;
    numaInfos.push_back(info);

    HostNumaCpuInfo hostNumaCpuInfo;
    auto ret = ConvertNumaInfoVector2HostNumaCpuInfo(numaInfos, hostNumaCpuInfo);
    EXPECT_EQ(ret, VM_ERROR);
    EXPECT_TRUE(hostNumaCpuInfo.numaCpuInfos.empty());
}

UBSRMRSGetVmInfoListOnNodeFunc MockUBSRMRSGetVmInfoListOnNodeEmpty()
{
    return [](std::vector<::vm::mempooling::VmDomainInfo>&) {
        return VM_OK;
    };
}

UBSRMRSGetVmInfoListOnNodeFunc MockResQueryUbseRmrsGetVmInfoListOnNodeThrow()
{
    return [](std::vector<::vm::mempooling::VmDomainInfo>&) -> uint32_t {
        throw std::runtime_error("mock exception");
    };
}

UBSRMRSGetVmInfoListOnNodeFunc MockUBSRMRSGetVmInfoListOnNodeWithData()
{
    return [](std::vector<::vm::mempooling::VmDomainInfo>& vmInfoList) {
        ::vm::mempooling::VmDomainInfo info;
        info.metaData.nodeId = "node-1";
        info.metaData.hostName = "host-1";
        info.metaData.uuid = "uuid-1";
        ::vm::mempooling::VmDomainNumaInfo numa;
        numa.usedMem = 64;
        numa.isLocal = false;
        info.numaInfo[0] = numa;
        vmInfoList.push_back(info);
        return VM_OK;
    };
}

TEST_F(TestResourceQuery, GetLocalHostVmDomainInfoEmptyList)
{
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetVmInfoListOnNodeEmpty));
    HostVmDomainInfo hostVmDomainInfo;
    auto ret = ResourceQuery::GetLocalHostVmDomainInfo(hostVmDomainInfo);
    EXPECT_EQ(ret, VM_OK);
    EXPECT_TRUE(hostVmDomainInfo.vmDomainInfos.empty());
}

TEST_F(TestResourceQuery, GetLocalHostVmDomainInfoException)
{
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode)
        .stubs()
        .will(invoke(MockResQueryUbseRmrsGetVmInfoListOnNodeThrow));
    HostVmDomainInfo hostVmDomainInfo;
    EXPECT_EQ(ResourceQuery::GetLocalHostVmDomainInfo(hostVmDomainInfo), VM_ERROR);
}

TEST_F(TestResourceQuery, GetLocalHostVmDomainInfoConvertAndUpdateGlobal)
{
    MOCKER(MempoolingModule::UBSRMRSGetVmInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetVmInfoListOnNodeWithData));
    HostVmDomainInfo hostVmDomainInfo;
    EXPECT_EQ(ResourceQuery::GetLocalHostVmDomainInfo(hostVmDomainInfo), VM_OK);
    ASSERT_EQ(hostVmDomainInfo.vmDomainInfos.size(), 1u);
    EXPECT_EQ(hostVmDomainInfo.nodeId, "node-1");
    EXPECT_EQ(hostVmDomainInfo.vmDomainInfos[0].uuid, "uuid-1");
    EXPECT_EQ(hostVmDomainInfo.vmDomainInfos[0].remoteUsedMem, 64u);

    HostVmDomainInfo global;
    EXPECT_EQ(ResourceQuery::GetVmDomainInfosFromGlobal(global), VM_OK);
    EXPECT_EQ(global.toString(), hostVmDomainInfo.toString());
    HostVmDomainInfo emptyForCleanup;
    ResourceQuery::UpdateVmDomainInfo(emptyForCleanup);
}

UBSRMRSGetNumaInfoListOnNodeFunc MockUBSRMRSGetNumaInfoListOnNodeEmpty()
{
    return [](std::vector<::vm::mempooling::NumaInfo>&) {
        return VM_OK;
    };
}

UBSRMRSGetNumaInfoListOnNodeFunc MockResQueryUbseRmrsGetNumaInfoListOnNodeThrow()
{
    return [](std::vector<::vm::mempooling::NumaInfo>&) -> uint32_t {
        throw std::runtime_error("mock exception");
    };
}

UBSRMRSGetNumaInfoListOnNodeFunc MockUBSRMRSGetNumaInfoListOnNodeNegative()
{
    return [](std::vector<::vm::mempooling::NumaInfo>& numaInfos) {
        ::vm::mempooling::NumaInfo info;
        info.metaData.numaId = -1;
        numaInfos.push_back(info);
        return VM_OK;
    };
}

TEST_F(TestResourceQuery, GetLocalHostNumaInfoEmptyList)
{
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode).stubs().will(invoke(MockUBSRMRSGetNumaInfoListOnNodeEmpty));
    HostNumaCpuInfo hostNumaCpuInfo;
    EXPECT_EQ(ResourceQuery::GetLocalHostNumaInfo(hostNumaCpuInfo), VM_OK);
    EXPECT_TRUE(hostNumaCpuInfo.numaCpuInfos.empty());
}

TEST_F(TestResourceQuery, GetLocalHostNumaInfoException)
{
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode)
        .stubs()
        .will(invoke(MockResQueryUbseRmrsGetNumaInfoListOnNodeThrow));
    HostNumaCpuInfo hostNumaCpuInfo;
    EXPECT_EQ(ResourceQuery::GetLocalHostNumaInfo(hostNumaCpuInfo), VM_ERROR);
}

TEST_F(TestResourceQuery, GetLocalHostNumaInfoConvertFail)
{
    MOCKER(MempoolingModule::UBSRMRSGetNumaInfoListOnNode)
        .stubs()
        .will(invoke(MockUBSRMRSGetNumaInfoListOnNodeNegative));
    HostNumaCpuInfo hostNumaCpuInfo;
    EXPECT_EQ(ResourceQuery::GetLocalHostNumaInfo(hostNumaCpuInfo), VM_OK);
    EXPECT_TRUE(hostNumaCpuInfo.numaCpuInfos.empty());
}

TEST_F(TestResourceQuery, UpdateAndGetVmDomainInfosFromGlobal)
{
    HostVmDomainInfo input;
    input.nodeId = "round-trip-node";
    input.hostName = "round-trip-host";
    EXPECT_EQ(ResourceQuery::UpdateVmDomainInfo(input), VM_OK);

    HostVmDomainInfo output;
    EXPECT_EQ(ResourceQuery::GetVmDomainInfosFromGlobal(output), VM_OK);
    EXPECT_EQ(output.nodeId, "round-trip-node");
    EXPECT_EQ(output.hostName, "round-trip-host");

    HostVmDomainInfo emptyForCleanup;
    ResourceQuery::UpdateVmDomainInfo(emptyForCleanup);
}
} // namespace ubse::ut::vm