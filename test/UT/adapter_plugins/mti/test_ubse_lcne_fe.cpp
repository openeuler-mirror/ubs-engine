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
#include "test_ubse_lcne_fe.h"

#include <algorithm>
#include <set>

#include <mockcpp/mockcpp.hpp>
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_http_module.h"
#include "ubse_os_util.h"
#include "ubse_smbios.h"
#include "lcne/ubse_lcne_fe_eid.h"

namespace ubse::lcne {
using namespace ubse::adapter_plugins::mti;
using namespace ubse::http;
using namespace ubse::utils;

void TestUbseLcneFe ::SetUp()
{
    Test::SetUp();
}

void TestUbseLcneFe ::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestUbseLcneFe, GetFeEid)
{
    UbseMtiIouInfo iouInfo;
    std::vector<UbseMtiFeInfo> allFeInfos;
    UbseHttpRequest req;
    UbseHttpResponse rsp;
    rsp.status = static_cast<int>(UbseHttpStatusCode::UBSE_HTTP_STATUS_CODE_OK);
    rsp.body = "Rsp_body";
    const auto func1 = &UbseHttpModule::HttpSend;
    MOCKER_CPP(func1).stubs().with(outBound(req), outBound(rsp)).will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneFeEid::ParseGetFeEidResponse).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneFeEid::UpdateFeType).stubs().will(returnValue(UBSE_OK));
    auto ret = UbseLcneFeEid::GetInstance().GetFeEid(iouInfo, allFeInfos);
    EXPECT_EQ(UBSE_OK, ret);
}

TEST_F(TestUbseLcneFe, GetFeEid_FailUpdateType)
{
    UbseMtiIouInfo iouInfo;
    std::vector<UbseMtiFeInfo> allFeInfos;
    UbseHttpRequest req;
    UbseHttpResponse rsp;
    rsp.status = static_cast<int>(UbseHttpStatusCode::UBSE_HTTP_STATUS_CODE_OK);
    rsp.body = "Rsp_body";
    const auto func1 = &UbseHttpModule::HttpSend;
    MOCKER_CPP(func1).stubs().with(outBound(req), outBound(rsp)).will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneFeEid::ParseGetFeEidResponse).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneFeEid::UpdateFeType).stubs().will(returnValue(UBSE_ERROR));
    auto ret = UbseLcneFeEid::GetInstance().GetFeEid(iouInfo, allFeInfos);
    EXPECT_EQ(UBSE_OK, ret);
}

TEST_F(TestUbseLcneFe, GetFeEid_RspError)
{
    UbseMtiIouInfo iouInfo;
    std::vector<UbseMtiFeInfo> allFeInfos;
    UbseHttpRequest req;
    UbseHttpResponse rsp;
    const auto func1 = &UbseHttpModule::HttpSend;
    MOCKER_CPP(func1).stubs().with(outBound(req), outBound(rsp)).will(returnValue(UBSE_ERROR));
    auto ret = UbseLcneFeEid::GetInstance().GetFeEid(iouInfo, allFeInfos);
    EXPECT_EQ(UBSE_ERROR, ret);
    rsp.status = static_cast<int>(UbseHttpStatusCode::UBSE_HTTP_STATUS_CODE_BAD_REQ);
    MOCKER_CPP(func1).stubs().with(outBound(req), outBound(rsp)).will(returnValue(UBSE_OK));
    ret = UbseLcneFeEid::GetInstance().GetFeEid(iouInfo, allFeInfos);
    EXPECT_EQ(UBSE_ERROR, ret);
    rsp.status = static_cast<int>(UbseHttpStatusCode::UBSE_HTTP_STATUS_CODE_OK);
    rsp.body = "";
    MOCKER_CPP(func1).stubs().with(outBound(req), outBound(rsp)).will(returnValue(UBSE_OK));
    ret = UbseLcneFeEid::GetInstance().GetFeEid(iouInfo, allFeInfos);
    EXPECT_EQ(UBSE_ERROR, ret);
}

TEST_F(TestUbseLcneFe, GetFeEid_ParseResponseFailed)
{
    UbseMtiIouInfo iouInfo;
    std::vector<UbseMtiFeInfo> allFeInfos;
    UbseHttpRequest req;
    UbseHttpResponse rsp;
    rsp.status = static_cast<int>(UbseHttpStatusCode::UBSE_HTTP_STATUS_CODE_OK);
    rsp.body = "";
    const auto func1 = &UbseHttpModule::HttpSend;
    MOCKER_CPP(func1).stubs().with(outBound(req), outBound(rsp)).will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneFeEid::ParseGetFeEidResponse).stubs().will(returnValue(UBSE_ERROR));
    auto ret = UbseLcneFeEid::GetInstance().GetFeEid(iouInfo, allFeInfos);
    EXPECT_EQ(UBSE_ERROR, ret);
}

TEST_F(TestUbseLcneFe, GetComUrmaEidClos)
{
    MOCKER_CPP(&UbseLcneFeEid::GetFeEid).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneFeEid::GetComEidInfo).stubs().will(returnValue(UBSE_OK));
    UbseMtiEidGroup feInfo;
    UbseMtiIouInfo iouInfo;
    UbseResult ret = UbseLcneFeEid::GetInstance().GetComUrmaEidClos(iouInfo, feInfo);
    EXPECT_EQ(UBSE_OK, ret);
}

TEST_F(TestUbseLcneFe, GetComUrmaEidClos_Fail)
{
    MOCKER_CPP(&UbseLcneFeEid::GetFeEid).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneFeEid::GetComEidInfo).stubs().will(returnValue(UBSE_ERROR));
    UbseMtiEidGroup feInfo;
    UbseMtiIouInfo iouInfo;
    UbseResult ret = UbseLcneFeEid::GetInstance().GetComUrmaEidClos(iouInfo, feInfo);
    EXPECT_EQ(UBSE_ERROR, ret);
}

TEST_F(TestUbseLcneFe, UpdateFeType)
{
    UbseMtiIouInfo iouInfo;
    std::vector<UbseMtiFeInfo> allFeInfos;

    UbseHttpRequest req;
    UbseHttpResponse rsp;
    rsp.status = static_cast<int>(UbseHttpStatusCode::UBSE_HTTP_STATUS_CODE_OK);
    rsp.body = "Rsp_body";
    const auto func1 = &UbseHttpModule::HttpSend;
    MOCKER_CPP(func1).stubs().with(outBound(req), outBound(rsp)).will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneFeEid::ParseFeTypeListResponse).stubs().will(returnValue(UBSE_OK));
    auto ret = UbseLcneFeEid::GetInstance().UpdateFeType(iouInfo, allFeInfos);
    EXPECT_EQ(UBSE_OK, ret);
}

TEST_F(TestUbseLcneFe, UpdateFeType_fail)
{
    UbseMtiIouInfo iouInfo;
    std::vector<UbseMtiFeInfo> allFeInfos;

    UbseHttpRequest req;
    UbseHttpResponse rsp;
    rsp.status = static_cast<int>(UbseHttpStatusCode::UBSE_HTTP_STATUS_CODE_OK);
    rsp.body = "Rsp_body";
    const auto func1 = &UbseHttpModule::HttpSend;
    MOCKER_CPP(func1).stubs().with(outBound(req), outBound(rsp)).will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneFeEid::ParseFeTypeListResponse).stubs().will(returnValue(UBSE_ERROR));
    auto ret = UbseLcneFeEid::GetInstance().UpdateFeType(iouInfo, allFeInfos);
    EXPECT_EQ(UBSE_ERROR, ret);
    rsp.body = "";
    MOCKER_CPP(func1).stubs().with(outBound(req), outBound(rsp)).will(returnValue(UBSE_OK));
    ret = UbseLcneFeEid::GetInstance().UpdateFeType(iouInfo, allFeInfos);
    EXPECT_EQ(UBSE_ERROR, ret);
    rsp.status = static_cast<int>(UbseHttpStatusCode::UBSE_HTTP_STATUS_CODE_BAD_REQ);
    MOCKER_CPP(func1).stubs().with(outBound(req), outBound(rsp)).will(returnValue(UBSE_OK));
    ret = UbseLcneFeEid::GetInstance().UpdateFeType(iouInfo, allFeInfos);
    EXPECT_EQ(UBSE_ERROR, ret);
    MOCKER_CPP(func1).stubs().with(outBound(req), outBound(rsp)).will(returnValue(UBSE_ERROR));
    ret = UbseLcneFeEid::GetInstance().UpdateFeType(iouInfo, allFeInfos);
    EXPECT_EQ(UBSE_ERROR, ret);
    GlobalMockObject::verify();
}

TEST_F(TestUbseLcneFe, ParseFeTypeListResponse)
{
    const std::string responseStr = R"(<vbussw-service xmlns="urn:huawei:yang:huawei-vbussw-service">
    <mue-ue-binding-infos>
    <mue-ue-binding-info>
    <slot-id>1</slot-id>
    <ubpu-id>1</ubpu-id>
    <iou-id>1</iou-id>
    <mue-ue-bindings>
        <mue-ue-binding>
        <mue-id>2</mue-id>
        <ue-id>78</ue-id>
        </mue-ue-binding>
        <mue-ue-binding>
        <mue-id>9</mue-id>
        <ue-id>92 93</ue-id>
        </mue-ue-binding>
        <mue-ue-binding>
        <mue-id>10</mue-id>
        <ue-id>94 95</ue-id>
        </mue-ue-binding>
        <mue-ue-binding>
        <mue-id>11</mue-id>
        </mue-ue-binding>
    </mue-ue-bindings>
    </mue-ue-binding-info>
    </mue-ue-binding-infos>
    </vbussw-service>
    )";
    std::vector<UbseMtiFeInfo> allFeInfos;
    allFeInfos.push_back({"1", "1", "1", "2"});
    allFeInfos.push_back({"1", "1", "1", "9"});
    allFeInfos.push_back({"1", "1", "1", "93"});
    auto ret = UbseLcneFeEid::GetInstance().ParseFeTypeListResponse(responseStr, allFeInfos);
    EXPECT_EQ(UBSE_OK, ret);
    EXPECT_EQ("2", allFeInfos[0].entityId);
    EXPECT_EQ(UbseMtiFeType::PHYSICAL_TYPE, allFeInfos[0].fetype);
    EXPECT_EQ("9", allFeInfos[1].entityId);
    EXPECT_EQ(UbseMtiFeType::PHYSICAL_TYPE, allFeInfos[1].fetype);
    EXPECT_EQ("93", allFeInfos[2].entityId);
    EXPECT_EQ(UbseMtiFeType::VIRTUAL_TYPE, allFeInfos[2].fetype);
    GlobalMockObject::verify();
}

TEST_F(TestUbseLcneFe, ParseGetFeEidResponse)
{
    const std::string responseStr = R"(<vbussw-service xmlns="urn:huawei:yang:huawei-vbussw-service">
    <entity-urma-communication-infos>
    <entity-urma-communication-info>
    <slot-id>1</slot-id>
    <ubpu-id>2</ubpu-id>
    <iou-id>3</iou-id>
    <urma-communication-entity-ids>
        <urma-communication-entity-id>
        <entity-id>2</entity-id>
        <urma-communication-infos>
            <urma-communication-info>
                <urma-eid>0000:0000:0000:0040:0010:0000:fd00:05c1</urma-eid>
                <upi>0x7FFF</upi>
                <interface-name>400GUB1/1/2</interface-name>
            </urma-communication-info>
            <urma-communication-info>
                <urma-eid>0000:0000:0000:0060:0010:0000:fd00:05c2</urma-eid>
                <upi>0x7FFF</upi>
                <port-group-id>1</port-group-id>
            </urma-communication-info>
            <urma-communication-info>
                <urma-eid>0000:0000:0000:0060:0010:0000:fd00:05c3</urma-eid>
                <upi>0x7FFF</upi>
                <interface-name>400GUB1/1/4</interface-name>
            </urma-communication-info>
        </urma-communication-infos>
        </urma-communication-entity-id>
        <urma-communication-entity-id>
        <entity-id>92</entity-id>
        <urma-communication-infos>
            <urma-communication-info>
                <urma-eid>0000:0000:0000:0060:0010:0000:fd00:05c4</urma-eid>
                <upi>0x7FFF</upi>
                <interface-name>400GUB1/1/2</interface-name>
            </urma-communication-info>
            <urma-communication-info>
                <urma-eid>0000:0000:0000:0060:0010:0000:fd00:05c5</urma-eid>
                <upi>0x7FFF</upi>
                <port-group-id>1</port-group-id>
            </urma-communication-info>
            <urma-communication-info>
                <urma-eid>0000:0000:0000:0060:0010:0000:fd00:05c6</urma-eid>
                <upi>0x7FFF</upi>
                <interface-name>400GUB1/1/4</interface-name>
            </urma-communication-info>
        </urma-communication-infos>
        </urma-communication-entity-id>
        <urma-communication-entity-id>
        <entity-id>93</entity-id>
        <urma-communication-infos>
            <urma-communication-info>
                <urma-eid>0000:0000:0000:0080:0010:0000:fd00:05c4</urma-eid>
                <upi>0x7FFF</upi>
                <interface-name>400GUB1/1/2</interface-name>
            </urma-communication-info>
            <urma-communication-info>
                <urma-eid>0000:0000:0000:0080:0010:0000:fd00:05c5</urma-eid>
                <upi>0x7FFF</upi>
                <port-group-id>1</port-group-id>
            </urma-communication-info>
            <urma-communication-info>
                <urma-eid>0000:0000:0000:0080:0010:0000:fd00:05c6</urma-eid>
                <upi>0x7FFF</upi>
                <interface-name>400GUB1/1/4</interface-name>
            </urma-communication-info>
        </urma-communication-infos>
        </urma-communication-entity-id>
    </urma-communication-entity-ids>
    </entity-urma-communication-info>
    </entity-urma-communication-infos>
    </vbussw-service>
    )";
    std::vector<UbseMtiFeInfo> allFeInfos;
    auto ret = UbseLcneFeEid::GetInstance().ParseGetFeEidResponse(responseStr, allFeInfos);
    EXPECT_EQ(UBSE_OK, ret);
    GlobalMockObject::verify();
}

TEST_F(TestUbseLcneFe, GetPortIdFromInterfaceName)
{
    std::string intfaceName = "400GUB1/1/2";
    uint32_t portId;
    auto ret = UbseLcneFeEid::GetInstance().GetPortIdFromInterfaceName(intfaceName, portId);
    EXPECT_EQ(UBSE_OK, ret);
    EXPECT_EQ(1, portId);
    intfaceName = "400GUB1/1/1";
    ret = UbseLcneFeEid::GetInstance().GetPortIdFromInterfaceName(intfaceName, portId);
    EXPECT_EQ(UBSE_OK, ret);
    EXPECT_EQ(0, portId);
    intfaceName = "400GUB1/1/";
    ret = UbseLcneFeEid::GetInstance().GetPortIdFromInterfaceName(intfaceName, portId);
    EXPECT_EQ(UBSE_ERROR, ret);
    intfaceName = "400GUB1/1/A";
    ret = UbseLcneFeEid::GetInstance().GetPortIdFromInterfaceName(intfaceName, portId);
    EXPECT_EQ(UBSE_ERROR, ret);
    GlobalMockObject::verify();
}

TEST_F(TestUbseLcneFe, FindVfeInVector)
{
    std::string entityId = "4";
    UbseMtiIouInfo iouInfo{"1", "1", "1"};
    std::vector<UbseMtiFeInfo> allFeInfos;
    UbseMtiFeInfo* ret = UbseLcneFeEid::GetInstance().FindVfeInVector(iouInfo, entityId, allFeInfos);
    EXPECT_EQ(nullptr, ret);
    UbseMtiFeInfo feInfo;
    feInfo.slotId = "1";
    feInfo.ubpuId = "2";
    feInfo.iouId = "3";
    feInfo.entityId = "1";
    feInfo.fetype = UbseMtiFeType::VIRTUAL_TYPE;
    allFeInfos.emplace_back(feInfo);
    ret = UbseLcneFeEid::GetInstance().FindVfeInVector(iouInfo, entityId, allFeInfos);
    EXPECT_EQ(nullptr, ret);
    GlobalMockObject::verify();
}

// ==================== urma_admin show 解析测试（ssu 场景） ====================

// urma_admin show -a 输出样例（参考真机 info3 格式）：
// 表头/分隔行/bonding_dev_0 跳过；port eid（0004 段）跳过；大写 eid 统一转小写
static std::string g_urmaAdminOutput;

static UbseResult MockUrmaAdminExecOk(const std::string& cmd, std::string& res)
{
    res = g_urmaAdminOutput;
    return UBSE_OK;
}

static UbseResult MockUrmaAdminExecFail(const std::string& cmd, std::string& res)
{
    return UBSE_ERROR;
}

static uint32_t MockGetServerIdxOk(adapter_plugins::smbios::UbseSmbios* self, uint32_t& serverIdx)
{
    serverIdx = 0;
    return UBSE_OK;
}

static uint32_t MockGetServerIdxFail(adapter_plugins::smbios::UbseSmbios* self, uint32_t& serverIdx)
{
    return UBSE_ERROR;
}

static const std::string URMA_ADMIN_NORMAL_OUTPUT =
    "num  ubep_dev            tp_type     eid                                             link\n"
    "---  ----------------    --------    --------------------------------------------    --------\n"
    "0    bonding_dev_0       UB          eid0 4245:4944:0000:0000:0000:0000:0100:0000    ACTIVE\n"
    "1    udmac0d0e2          UB          eid0 0000:0000:0004:0200:0010:0000:1400:0500    ACTIVE\n"
    "2    udmac0d0e2          UB          eid1 0000:0000:003f:0200:0010:0000:1000:0a80    ACTIVE\n"
    "3    udmac0d0e2          UB          eid2 0000:0000:003f:0200:0010:0000:1000:0a78    ACTIVE\n"
    "4    udmac0d0e3          UB          eid0 0000:0000:003f:0200:0010:0000:1000:0b80    ACTIVE\n"
    "5    udmac1d0e2          UB          eid0 0000:0000:0044:0200:0010:0000:1400:4500    ACTIVE\n"
    "6    udmac1d0e2          UB          eid1 0000:0000:003f:0200:0010:0000:1000:4a80    ACTIVE\n"
    "7    udmac1d0e2          UB          eid2 0000:0000:003F:0200:0010:0000:1000:4A78    ACTIVE\n"
    "8    udmac0d0e2          UB          eid3 0000:0000:003f:0200:0010:0000:1000          ACTIVE\n";

static const std::string URMA_ADMIN_SINGLE_CPU_OUTPUT =
    "num  ubep_dev            tp_type     eid                                             link\n"
    "0    udmac0d0e2          UB          eid0 0000:0000:003f:0200:0010:0000:1000:0a80    ACTIVE\n"
    "1    udmac1d0e3          UB          eid0 0000:0000:003f:0200:0010:0000:1000:4b80    ACTIVE\n";

static const std::string URMA_ADMIN_NO_ENTITY2_OUTPUT =
    "num  ubep_dev            tp_type     eid                                             link\n"
    "0    udmac0d0e3          UB          eid0 0000:0000:003f:0200:0010:0000:1000:0b80    ACTIVE\n"
    "1    udmac1d0e3          UB          eid0 0000:0000:003f:0200:0010:0000:1000:4b80    ACTIVE\n";

static const std::string URMA_ADMIN_NO_UDMA_OUTPUT =
    "num  ubep_dev            tp_type     eid                                             link\n"
    "0    bonding_dev_0       UB          eid0 4245:4944:0000:0000:0000:0000:0100:0000    ACTIVE\n";

// 正常输出解析：按 iou 分组、primary eid 提取、port eid/无效行跳过、大写转小写
TEST_F(TestUbseLcneFe, ParseUrmaAdminFeEidResponse_Success)
{
    std::map<UbseMtiIouInfo, std::vector<UbseMtiFeInfo>> iouFeInfos;
    auto ret = UbseLcneFeEid::GetInstance().ParseUrmaAdminFeEidResponse(URMA_ADMIN_NORMAL_OUTPUT, iouFeInfos);
    EXPECT_EQ(UBSE_OK, ret);
    EXPECT_EQ(2U, iouFeInfos.size());

    // udmac0d0e2 与 udmac0d0e3 同属 ubpu1/iou1，合并为一个 iou 的 fe 列表（entity2 + entity3）
    UbseMtiIouInfo iou1{"", "1", "1"};
    ASSERT_EQ(1U, iouFeInfos.count(iou1));
    auto& feInfos1 = iouFeInfos[iou1];
    ASSERT_EQ(2U, feInfos1.size());
    auto entity2 =
        std::find_if(feInfos1.begin(), feInfos1.end(), [](const UbseMtiFeInfo& fe) { return fe.entityId == "2"; });
    ASSERT_NE(feInfos1.end(), entity2);
    EXPECT_EQ(UbseMtiFeType::PHYSICAL_TYPE, entity2->fetype);
    EXPECT_EQ(2U, entity2->eidGroups.size());
    // ssu 场景只保留 primary eid，port eid 不赋值
    std::set<std::string> primaryEids;
    for (const auto& group : entity2->eidGroups) {
        EXPECT_TRUE(group.portEids.empty());
        primaryEids.insert(group.primaryEid);
    }
    EXPECT_EQ(2U, primaryEids.size());
    EXPECT_EQ(1U, primaryEids.count("0000:0000:003f:0200:0010:0000:1000:0a80"));
    EXPECT_EQ(1U, primaryEids.count("0000:0000:003f:0200:0010:0000:1000:0a78"));

    // ubpu2/iou1：eid 值大写统一转小写存储
    UbseMtiIouInfo iou2{"", "2", "1"};
    ASSERT_EQ(1U, iouFeInfos.count(iou2));
    auto& feInfos2 = iouFeInfos[iou2];
    ASSERT_EQ(1U, feInfos2.size());
    EXPECT_EQ(2U, feInfos2[0].eidGroups.size());
    std::set<std::string> primaryEids2;
    for (const auto& group : feInfos2[0].eidGroups) {
        primaryEids2.insert(group.primaryEid);
    }
    EXPECT_EQ(1U, primaryEids2.count("0000:0000:003f:0200:0010:0000:1000:4a78"));
}

// 退出条件：仅一个 CPU 的 entity2 上有 primary eid，不满足退出条件，判定失败交由上层重试
TEST_F(TestUbseLcneFe, ParseUrmaAdminFeEidResponse_SingleCpuEntity2)
{
    std::map<UbseMtiIouInfo, std::vector<UbseMtiFeInfo>> iouFeInfos;
    auto ret = UbseLcneFeEid::GetInstance().ParseUrmaAdminFeEidResponse(URMA_ADMIN_SINGLE_CPU_OUTPUT, iouFeInfos);
    EXPECT_EQ(UBSE_ERROR, ret);
}

// 退出条件：两个 CPU 均无 entity2 primary eid（仅其他实体），判定失败交由上层重试
TEST_F(TestUbseLcneFe, ParseUrmaAdminFeEidResponse_NoEntity2Primary)
{
    std::map<UbseMtiIouInfo, std::vector<UbseMtiFeInfo>> iouFeInfos;
    auto ret = UbseLcneFeEid::GetInstance().ParseUrmaAdminFeEidResponse(URMA_ADMIN_NO_ENTITY2_OUTPUT, iouFeInfos);
    EXPECT_EQ(UBSE_ERROR, ret);
}

// 无 udma 设备（仅 bonding_dev）：无 fe eid，判定失败
TEST_F(TestUbseLcneFe, ParseUrmaAdminFeEidResponse_NoUdmaDevice)
{
    std::map<UbseMtiIouInfo, std::vector<UbseMtiFeInfo>> iouFeInfos;
    auto ret = UbseLcneFeEid::GetInstance().ParseUrmaAdminFeEidResponse(URMA_ADMIN_NO_UDMA_OUTPUT, iouFeInfos);
    EXPECT_EQ(UBSE_ERROR, ret);
}

TEST_F(TestUbseLcneFe, GetAllFeEidByUrmaAdmin_ExecFailed)
{
    const auto execFunc = &UbseOsUtil::Exec;
    MOCKER_CPP(execFunc).stubs().will(invoke(MockUrmaAdminExecFail));

    std::map<UbseMtiIouInfo, std::vector<UbseMtiFeInfo>> iouFeInfos;
    EXPECT_EQ(UBSE_ERROR, UbseLcneFeEid::GetInstance().GetAllFeEidByUrmaAdmin(iouFeInfos));
}

TEST_F(TestUbseLcneFe, GetAllFeEidByUrmaAdmin_EmptyOutput)
{
    g_urmaAdminOutput = "";
    const auto execFunc = &UbseOsUtil::Exec;
    MOCKER_CPP(execFunc).stubs().will(invoke(MockUrmaAdminExecOk));

    std::map<UbseMtiIouInfo, std::vector<UbseMtiFeInfo>> iouFeInfos;
    EXPECT_EQ(UBSE_ERROR, UbseLcneFeEid::GetInstance().GetAllFeEidByUrmaAdmin(iouFeInfos));
}

TEST_F(TestUbseLcneFe, GetAllFeEidByUrmaAdmin_Success)
{
    g_urmaAdminOutput = URMA_ADMIN_NORMAL_OUTPUT;
    const auto execFunc = &UbseOsUtil::Exec;
    MOCKER_CPP(execFunc).stubs().will(invoke(MockUrmaAdminExecOk));

    std::map<UbseMtiIouInfo, std::vector<UbseMtiFeInfo>> iouFeInfos;
    EXPECT_EQ(UBSE_OK, UbseLcneFeEid::GetInstance().GetAllFeEidByUrmaAdmin(iouFeInfos));
    EXPECT_EQ(2U, iouFeInfos.size());
    UbseMtiIouInfo iou1{"", "1", "1"};
    EXPECT_EQ(1U, iouFeInfos.count(iou1));
}

// 全链路：解析 + CheckFeEid（slotId 转 nodeId）+ GetComEidInfo（最小 entityId 的 fe 中 primaryEid 最小的一组）
TEST_F(TestUbseLcneFe, GetAllComUrmaEidByUrmaAdmin_Success)
{
    g_urmaAdminOutput = URMA_ADMIN_NORMAL_OUTPUT;
    const auto execFunc = &UbseOsUtil::Exec;
    MOCKER_CPP(execFunc).stubs().will(invoke(MockUrmaAdminExecOk));
    MOCKER_CPP(&adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(true));
    MOCKER_CPP(&adapter_plugins::smbios::UbseSmbios::GetServerIdx).stubs().will(invoke(MockGetServerIdxOk));

    std::map<UbseMtiIouInfo, UbseMtiEidGroup> comEidMap;
    EXPECT_EQ(UBSE_OK, UbseLcneFeEid::GetInstance().GetAllComUrmaEidByUrmaAdmin(comEidMap));
    EXPECT_EQ(2U, comEidMap.size());

    // key 的 slotId 为 CheckFeEid 转换后的 nodeId（serverIdx + 1）
    UbseMtiIouInfo key1{"1", "1", "1"};
    ASSERT_EQ(1U, comEidMap.count(key1));
    // entity2 为最小实体，其 primaryEid 最小的一组（0a78 < 0a80）被选中
    EXPECT_EQ("2", comEidMap[key1].entityId);
    EXPECT_EQ("0000:0000:003f:0200:0010:0000:1000:0a78", comEidMap[key1].primaryEid);
    EXPECT_TRUE(comEidMap[key1].portEids.empty());

    UbseMtiIouInfo key2{"1", "2", "1"};
    ASSERT_EQ(1U, comEidMap.count(key2));
    EXPECT_EQ("2", comEidMap[key2].entityId);
    EXPECT_EQ("0000:0000:003f:0200:0010:0000:1000:4a78", comEidMap[key2].primaryEid);
}

// CheckFeEid 失败（smbios serverIdx 获取失败，slotId 无法转 nodeId）
TEST_F(TestUbseLcneFe, GetAllComUrmaEidByUrmaAdmin_CheckFeEidFailed)
{
    g_urmaAdminOutput = URMA_ADMIN_NORMAL_OUTPUT;
    const auto execFunc = &UbseOsUtil::Exec;
    MOCKER_CPP(execFunc).stubs().will(invoke(MockUrmaAdminExecOk));
    MOCKER_CPP(&adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(true));
    MOCKER_CPP(&adapter_plugins::smbios::UbseSmbios::GetServerIdx).stubs().will(invoke(MockGetServerIdxFail));

    std::map<UbseMtiIouInfo, UbseMtiEidGroup> comEidMap;
    EXPECT_EQ(UBSE_ERROR, UbseLcneFeEid::GetInstance().GetAllComUrmaEidByUrmaAdmin(comEidMap));
}
} // namespace ubse::lcne
