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

#include "test_ubse_ssu_adapter_impl.h"

#include <securec.h>
#include <cstdlib>
#include <cstring>
#include <map>

#include "ubse_common_def.h"
#include "ubse_error.h"
#include "ubse_node_mgr.h"
#include "adapter_plugins/mti/ubse_mti_interface.h"

namespace ubse::adapter_plugins::ssu::ut {
using namespace ubse::common::def;
using namespace ubse::adapter_plugins::ssu::def;

std::string TestUbseSsuAdapterImpl::MakeEid(char c)
{
    // 8段4位小写hex冒号分隔（39字符），16字节每字节均为c的ASCII值，与适配器EidToHex输出形态一致
    static const char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(static_cast<size_t>(EID_SIZE) * 2 + EID_SIZE / 2 - 1);
    for (int i = 0; i < EID_SIZE; ++i) {
        if (i != 0 && i % 2 == 0) {
            out.push_back(':');
        }
        out.push_back(hex[(static_cast<unsigned char>(c) >> 4) & 0x0F]);
        out.push_back(hex[static_cast<unsigned char>(c) & 0x0F]);
    }
    return out;
}

std::string TestUbseSsuAdapterImpl::EidHexToBytes(const std::string& eid)
{
    auto nibble = [](char ch) -> int {
        return ch <= '9' ? ch - '0' : (ch >= 'a' ? ch - 'a' : ch - 'A') + 10;
    };
    std::string hex;
    for (char ch : eid) {
        if (ch != ':') {
            hex.push_back(ch);
        }
    }
    std::string bytes;
    bytes.reserve(hex.size() / 2);
    for (size_t i = 0; i + 1 < hex.size(); i += 2) {
        bytes.push_back(static_cast<char>((nibble(hex[i]) << 4) | nibble(hex[i + 1])));
    }
    return bytes;
}

UbseSsuDevInfo TestUbseSsuAdapterImpl::MakeDevInfo(const std::string& eid, const std::string& subNqn)
{
    UbseSsuDevInfo info;
    info.subSystem.eid = eid;
    info.subSystem.subNqn = subNqn;
    return info;
}

UbseSsuDevNameSpace TestUbseSsuAdapterImpl::MakeNameSpaceForCreate(const std::string& eid, const std::string& subNqn,
                                                                   uint64_t nsze, uint64_t ncap)
{
    UbseSsuDevNameSpace ns;
    ns.subSystem.eid = eid;
    ns.subSystem.subNqn = subNqn;
    ns.nsze = nsze;
    ns.ncap = ncap;
    return ns;
}

UbseSsuDevNameSpace TestUbseSsuAdapterImpl::MakeNameSpaceForBasic(const std::string& eid, const std::string& subNqn,
                                                                  uint32_t namespaceId, const std::string& guid)
{
    UbseSsuDevNameSpace ns;
    ns.subSystem.eid = eid;
    ns.subSystem.subNqn = subNqn;
    ns.namespaceId = namespaceId;
    ns.guid = guid;
    return ns;
}

DevInfoT TestUbseSsuAdapterImpl::MakeDevInfoT(const std::string& eid, const std::string& subNqn, DevStatusT state,
                                              uint32_t nsCount)
{
    DevInfoT devInfo{};
    devInfo.state = state;
    devInfo.nsCount = nsCount;
    devInfo.tnvmcap = 1000;
    devInfo.unvmcap = 200;
    devInfo.cntlId = 1;
    strncpy_s(devInfo.devPath, DEV_PATH_SIZE, "/dev/nvme0", strlen("/dev/nvme0"));
    strncpy_s(devInfo.sn, SN_SIZE, "SN12345", strlen("SN12345"));
    strncpy_s(devInfo.mn, MN_SIZE, "MN67890", strlen("MN67890"));
    // eid 为冒号格式（39字符）时还原为对应 16 字节二进制注入（与适配器 HexToEid 语义一致），
    // 非法长度 eids（"short" 等）不注入，raw 保持全零
    if (eid.size() == static_cast<size_t>(EID_SIZE) * 2 + 7) {
        std::string bytes = EidHexToBytes(eid);
        memcpy_s(devInfo.devAddr.tgtEid.raw, EID_SIZE, bytes.c_str(), EID_SIZE);
    }
    if (!subNqn.empty()) {
        strncpy_s(devInfo.devAddr.subNqn, SUBNQN_SIZE, subNqn.c_str(), subNqn.size());
    }
    return devInfo;
}

void TestUbseSsuAdapterImpl::SetUp()
{
    Test::SetUp();
}

void TestUbseSsuAdapterImpl::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

// ==================== BuildDevAddrList ====================

TEST_F(TestUbseSsuAdapterImpl, BuildDevAddrList_EmptyList)
{
    // 空输入批量查询已由 acquire_all_dev_info 承担，BuildDevAddrList 仅处理非空输入：
    // 空列表直接返回成功且不产生条目
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<UbseSsuDevInfo> ssuInfoList;
    std::vector<DevAddrT> devList;
    uint32_t ret = impl.BuildDevAddrList(ssuInfoList, devList);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_TRUE(devList.empty());
}

TEST_F(TestUbseSsuAdapterImpl, BuildDevAddrList_SingleValidDev)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('A');
    std::vector<UbseSsuDevInfo> ssuInfoList = {MakeDevInfo(eid, "nqn.test")};
    std::vector<DevAddrT> devList;
    uint32_t ret = impl.BuildDevAddrList(ssuInfoList, devList);
    EXPECT_EQ(ret, UBSE_OK);
    ASSERT_EQ(devList.size(), 1u);
    // 32 位 hex eid 应还原为对应的 16 字节二进制
    std::string expectedBytes = EidHexToBytes(eid);
    EXPECT_EQ(memcmp(devList[0].tgtEid.raw, expectedBytes.c_str(), EID_SIZE), 0);
    EXPECT_EQ(std::string(devList[0].subNqn), "nqn.test");
    // devIp 是固定数组；缓存无此 eid 时 devIp 保持空字符串
    EXPECT_EQ(devList[0].devIp[0], 0);
    EXPECT_FALSE(devList[0].useUb);
}

TEST_F(TestUbseSsuAdapterImpl, BuildDevAddrList_MultipleValidDevs)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid1 = MakeEid('A');
    std::string eid2 = MakeEid('B');
    std::vector<UbseSsuDevInfo> ssuInfoList = {
        MakeDevInfo(eid1, "nqn.test1"),
        MakeDevInfo(eid2, "nqn.test2"),
    };
    std::vector<DevAddrT> devList;
    uint32_t ret = impl.BuildDevAddrList(ssuInfoList, devList);
    EXPECT_EQ(ret, UBSE_OK);
    ASSERT_EQ(devList.size(), 2u);
    EXPECT_EQ(memcmp(devList[0].tgtEid.raw, EidHexToBytes(eid1).c_str(), EID_SIZE), 0);
    EXPECT_EQ(memcmp(devList[1].tgtEid.raw, EidHexToBytes(eid2).c_str(), EID_SIZE), 0);
}

TEST_F(TestUbseSsuAdapterImpl, BuildDevAddrList_InvalidEidRejected)
{
    // eid 非 32 位 hex（长度不足/含非 hex 字符）时直接拒绝，不再按旧语义截断拷贝
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string shortEid = "short_eid";
    std::vector<UbseSsuDevInfo> ssuInfoList = {MakeDevInfo(shortEid, "nqn.test")};
    std::vector<DevAddrT> devList;
    EXPECT_EQ(impl.BuildDevAddrList(ssuInfoList, devList), UBSE_ERROR_INVAL);

    std::string badChars(32, 'g'); // 长度合法但含非 hex 字符
    std::vector<UbseSsuDevInfo> badList = {MakeDevInfo(badChars, "nqn.test")};
    EXPECT_EQ(impl.BuildDevAddrList(badList, devList), UBSE_ERROR_INVAL);
}

// 注：BuildDevAddrList 不再校验 EID 长度/subNqn 是否为空（校验已移至 BuildNamespaceInfoForCreate/Basic，
// 由对应的 *InvalidEidLength*/*EmptySubNqn* 等用例覆盖），故不再保留此类用例。

// ==================== BuildNamespaceInfoForCreate ====================

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForCreate_ValidInput)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('C');
    auto ns = MakeNameSpaceForCreate(eid, "nqn.create", 1024, 512);
    ns.nsOptions.flbas = 1;
    ns.nsOptions.dps = 0;
    ns.nsOptions.anagrpid = 2;
    ns.nsOptions.nvmsetid = 3;
    ns.nsOptions.nmic = 1;
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForCreate(ns, nsInfo);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(memcmp(nsInfo.devAddr.tgtEid.raw, EidHexToBytes(eid).c_str(), EID_SIZE), 0);
    EXPECT_EQ(std::string(nsInfo.devAddr.subNqn), "nqn.create");
    EXPECT_EQ(nsInfo.baseAttr.nsze, 1024u);
    EXPECT_EQ(nsInfo.baseAttr.ncap, 512u);
    EXPECT_EQ(nsInfo.baseAttr.flbas, 1u);
    EXPECT_EQ(nsInfo.baseAttr.dps, 0u);
    EXPECT_EQ(nsInfo.baseAttr.anagrpid, 2u);
    EXPECT_EQ(nsInfo.baseAttr.nvmsetid, 3u);
    EXPECT_TRUE(nsInfo.baseAttr.nmic);
    // devIp 是固定数组；缓存无此 eid 时 devIp 保持空字符串
    EXPECT_EQ(nsInfo.devAddr.devIp[0], 0);
    EXPECT_FALSE(nsInfo.devAddr.useUb);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForCreate_InvalidEidLength)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    auto ns = MakeNameSpaceForCreate("short", "nqn.create", 1024, 512);
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForCreate(ns, nsInfo);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForCreate_ExplicitSrcEidFilled)
{
    // 显式srcEid（来自挂载/卸载请求）优先：应按冒号格式还原为16字节填充，优先于本节点自证
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('C');
    std::string srcEid = MakeEid('E');
    auto ns = MakeNameSpaceForCreate(eid, "nqn.create", 1024, 512);
    ns.srcEid = srcEid;
    DevNamespaceInfoT nsInfo{};
    EXPECT_EQ(impl.BuildNamespaceInfoForCreate(ns, nsInfo), UBSE_OK);
    EXPECT_EQ(memcmp(nsInfo.devAddr.srcEid.raw, EidHexToBytes(srcEid).c_str(), EID_SIZE), 0);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForCreate_InvalidExplicitSrcEidRejected)
{
    // 显式srcEid格式非法（长度不足/含非hex字符）时拒绝，返回UBSE_ERROR_INVAL
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('C');
    auto ns = MakeNameSpaceForCreate(eid, "nqn.create", 1024, 512);
    DevNamespaceInfoT nsInfo{};

    ns.srcEid = "bad_src_eid";
    EXPECT_EQ(impl.BuildNamespaceInfoForCreate(ns, nsInfo), UBSE_ERROR_INVAL);

    ns.srcEid = std::string(static_cast<size_t>(EID_SIZE) * 2 + 7, 'g'); // 39字符冒号格式长度，但含非hex字符
    EXPECT_EQ(impl.BuildNamespaceInfoForCreate(ns, nsInfo), UBSE_ERROR_INVAL);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForCreate_EmptySubNqn)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('C');
    auto ns = MakeNameSpaceForCreate(eid, "", 1024, 512);
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForCreate(ns, nsInfo);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForCreate_ZeroNsze)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('C');
    auto ns = MakeNameSpaceForCreate(eid, "nqn.create", 0, 512);
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForCreate(ns, nsInfo);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForCreate_ZeroNcap)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('C');
    auto ns = MakeNameSpaceForCreate(eid, "nqn.create", 1024, 0);
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForCreate(ns, nsInfo);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForCreate_EidTooLong)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid(EID_SIZE + 5, 'X');
    auto ns = MakeNameSpaceForCreate(eid, "nqn.create", 1024, 512);
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForCreate(ns, nsInfo);
    EXPECT_NE(ret, UBSE_OK);
}

// ==================== BuildNamespaceInfoForBasic ====================

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForBasic_ValidInput)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('D');
    std::string guid(GUID_SIZE, 'G');
    auto ns = MakeNameSpaceForBasic(eid, "nqn.basic", 1, guid);
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForBasic(ns, nsInfo);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(nsInfo.namespaceId, 1u);
    EXPECT_EQ(memcmp(nsInfo.devAddr.tgtEid.raw, EidHexToBytes(eid).c_str(), EID_SIZE), 0);
    // devIp 是固定数组；缓存无此 eid 时 devIp 保持空字符串
    EXPECT_EQ(nsInfo.devAddr.devIp[0], 0);
    EXPECT_FALSE(nsInfo.devAddr.useUb);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForBasic_InvalidEidLength)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    auto ns = MakeNameSpaceForBasic("short", "nqn.basic", 1, "guid");
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForBasic(ns, nsInfo);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForBasic_ExplicitSrcEidFilled)
{
    // attach/detach请求显式srcEid优先：按冒号格式还原为16字节填充
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('D');
    std::string srcEid = MakeEid('F');
    std::string guid(GUID_SIZE, 'G');
    auto ns = MakeNameSpaceForBasic(eid, "nqn.basic", 1, guid);
    ns.srcEid = srcEid;
    DevNamespaceInfoT nsInfo{};
    EXPECT_EQ(impl.BuildNamespaceInfoForBasic(ns, nsInfo), UBSE_OK);
    EXPECT_EQ(memcmp(nsInfo.devAddr.srcEid.raw, EidHexToBytes(srcEid).c_str(), EID_SIZE), 0);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForBasic_InvalidExplicitSrcEidRejected)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('D');
    auto ns = MakeNameSpaceForBasic(eid, "nqn.basic", 1, "guid");
    DevNamespaceInfoT nsInfo{};

    ns.srcEid = "bad_src_eid";
    EXPECT_EQ(impl.BuildNamespaceInfoForBasic(ns, nsInfo), UBSE_ERROR_INVAL);

    ns.srcEid = std::string(static_cast<size_t>(EID_SIZE) * 2 + 7, 'g');
    EXPECT_EQ(impl.BuildNamespaceInfoForBasic(ns, nsInfo), UBSE_ERROR_INVAL);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForBasic_ZeroNamespaceId)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('D');
    auto ns = MakeNameSpaceForBasic(eid, "nqn.basic", 0, "guid");
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForBasic(ns, nsInfo);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForBasic_EidTooLong)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid(EID_SIZE + 5, 'X');
    auto ns = MakeNameSpaceForBasic(eid, "nqn.basic", 1, "guid");
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForBasic(ns, nsInfo);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForBasic_WithGuid)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('D');
    std::string guid(GUID_SIZE, 'G');
    auto ns = MakeNameSpaceForBasic(eid, "nqn.basic", 5, guid);
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForBasic(ns, nsInfo);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(memcmp(nsInfo.guid, guid.c_str(), GUID_SIZE), 0);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForBasic_EmptyGuid)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('D');
    auto ns = MakeNameSpaceForBasic(eid, "nqn.basic", 5, "");
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForBasic(ns, nsInfo);
    EXPECT_EQ(ret, UBSE_OK);
}

// ==================== ConvertDevInfo ====================

TEST_F(TestUbseSsuAdapterImpl, ConvertDevInfo_OnlineDevice)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('E');
    DevInfoT devInfo = MakeDevInfoT(eid, "nqn.convert", DevStatusT::DEV_ONLINE, 0);
    UbseSsuDevInfo info;
    impl.ConvertDevInfo(devInfo, info);
    EXPECT_EQ(info.subSystem.eid, eid);
    EXPECT_EQ(info.subSystem.subNqn, "nqn.convert");
    EXPECT_EQ(info.serialNumber, "SN12345");
    EXPECT_EQ(info.firmware, "MN67890");
    EXPECT_EQ(info.totalBytes, 1000u);
    EXPECT_EQ(info.usedBytes, 800u);
    EXPECT_EQ(info.state, UbseSsuState::ONLINE);
    ASSERT_EQ(info.ctrlList.size(), 1u);
    EXPECT_EQ(info.ctrlList[0].eid, eid);
    EXPECT_EQ(info.ctrlList[0].devPath, "/dev/nvme0");
    EXPECT_EQ(info.ctrlList[0].cntlid, 1u);
}

TEST_F(TestUbseSsuAdapterImpl, ConvertDevInfo_OfflineDevice)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('E');
    DevInfoT devInfo = MakeDevInfoT(eid, "nqn.convert", DevStatusT::DEV_CONNECT_ERROR, 0);
    UbseSsuDevInfo info;
    impl.ConvertDevInfo(devInfo, info);
    EXPECT_EQ(info.state, UbseSsuState::OFFLINE);
}

TEST_F(TestUbseSsuAdapterImpl, ConvertDevInfo_DiscoverError)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('E');
    DevInfoT devInfo = MakeDevInfoT(eid, "nqn.convert", DevStatusT::DEV_DISCOVER_ERROR, 0);
    UbseSsuDevInfo info;
    impl.ConvertDevInfo(devInfo, info);
    EXPECT_EQ(info.state, UbseSsuState::OFFLINE);
}

TEST_F(TestUbseSsuAdapterImpl, ConvertDevInfo_IdentifyError)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('E');
    DevInfoT devInfo = MakeDevInfoT(eid, "nqn.convert", DevStatusT::DEV_IDENTIFY_ERROR, 0);
    UbseSsuDevInfo info;
    impl.ConvertDevInfo(devInfo, info);
    EXPECT_EQ(info.state, UbseSsuState::OFFLINE);
}

TEST_F(TestUbseSsuAdapterImpl, ConvertDevInfo_WithNamespaces)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('E');
    DevInfoT devInfo = MakeDevInfoT(eid, "nqn.convert", DevStatusT::DEV_ONLINE, 2);

    auto& ns0 = devInfo.namespaces[0];
    ns0.namespaceId = 1;
    ns0.baseAttr.nsze = 100;
    ns0.baseAttr.ncap = 80;
    // usedBytes为字节，flbas=1对应4K LBA，nuse应换算为LBA数量：8192/4096=2
    ns0.usedBytes = 8192;
    strncpy_s(ns0.devPath, DEV_PATH_SIZE, "/dev/nvme0n1", strlen("/dev/nvme0n1"));
    memset(ns0.guid, 0xAA, GUID_SIZE);
    memset(ns0.uuid, 0xBB, UUID_SIZE);
    ns0.baseAttr.flbas = 1;
    ns0.baseAttr.dps = 0;
    ns0.baseAttr.anagrpid = 3;
    ns0.baseAttr.nvmsetid = 4;
    ns0.baseAttr.nmic = true;

    auto& ns1 = devInfo.namespaces[1];
    ns1.namespaceId = 2;
    ns1.baseAttr.nsze = 200;
    ns1.baseAttr.ncap = 160;
    // usedBytes为字节，flbas默认0对应512B LBA，nuse应换算为LBA数量：51200/512=100
    ns1.usedBytes = 51200;
    strncpy_s(ns1.devPath, DEV_PATH_SIZE, "/dev/nvme0n2", strlen("/dev/nvme0n2"));
    ns1.baseAttr.nmic = false;

    UbseSsuDevInfo info;
    impl.ConvertDevInfo(devInfo, info);
    ASSERT_EQ(info.nameSpaces.size(), 2u);

    EXPECT_EQ(info.nameSpaces[0].namespaceId, 1u);
    EXPECT_EQ(info.nameSpaces[0].nsze, 100u);
    EXPECT_EQ(info.nameSpaces[0].ncap, 80u);
    // 8192字节 / 4096 LBA Size = 2 LBA
    EXPECT_EQ(info.nameSpaces[0].nuse, 2u);
    EXPECT_EQ(info.nameSpaces[0].nsDevPath, "/dev/nvme0n1");
    EXPECT_EQ(info.nameSpaces[0].nsOptions.flbas, 1u);
    EXPECT_EQ(info.nameSpaces[0].nsOptions.dps, 0u);
    EXPECT_EQ(info.nameSpaces[0].nsOptions.anagrpid, 3u);
    EXPECT_EQ(info.nameSpaces[0].nsOptions.nvmsetid, 4u);
    EXPECT_EQ(info.nameSpaces[0].nsOptions.nmic, 1u);
    EXPECT_EQ(info.nameSpaces[0].subSystem.eid, eid);

    EXPECT_EQ(info.nameSpaces[1].namespaceId, 2u);
    EXPECT_EQ(info.nameSpaces[1].nsze, 200u);
    EXPECT_EQ(info.nameSpaces[1].ncap, 160u);
    // 51200字节 / 512 LBA Size = 100 LBA
    EXPECT_EQ(info.nameSpaces[1].nuse, 100u);
    EXPECT_EQ(info.nameSpaces[1].nsDevPath, "/dev/nvme0n2");
    EXPECT_EQ(info.nameSpaces[1].nsOptions.nmic, 0u);
}

TEST_F(TestUbseSsuAdapterImpl, ConvertDevInfo_ZeroNamespaces)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('E');
    DevInfoT devInfo = MakeDevInfoT(eid, "nqn.convert", DevStatusT::DEV_ONLINE, 0);
    UbseSsuDevInfo info;
    impl.ConvertDevInfo(devInfo, info);
    EXPECT_EQ(info.nameSpaces.size(), 0u);
}

TEST_F(TestUbseSsuAdapterImpl, ConvertDevInfo_NamespaceGuidUuid)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('E');
    DevInfoT devInfo = MakeDevInfoT(eid, "nqn.guidtest", DevStatusT::DEV_ONLINE, 1);
    auto& ns0 = devInfo.namespaces[0];
    ns0.namespaceId = 5;
    ns0.baseAttr.nsze = 200;
    ns0.baseAttr.ncap = 150;
    ns0.usedBytes = 80;
    memset(ns0.guid, 0xAA, GUID_SIZE);
    memset(ns0.uuid, 0xBB, UUID_SIZE);
    UbseSsuDevInfo info;
    impl.ConvertDevInfo(devInfo, info);
    ASSERT_EQ(info.nameSpaces.size(), 1u);
    EXPECT_EQ(info.nameSpaces[0].namespaceId, 5u);
    EXPECT_EQ(info.nameSpaces[0].guid.size(), GUID_SIZE);
    EXPECT_EQ(info.nameSpaces[0].uuid.size(), UUID_SIZE);
    EXPECT_EQ(memcmp(info.nameSpaces[0].guid.c_str(), ns0.guid, GUID_SIZE), 0);
    EXPECT_EQ(memcmp(info.nameSpaces[0].uuid.c_str(), ns0.uuid, UUID_SIZE), 0);
}

// ==================== GetSrcEid ====================

// GetMtiComEid 打桩返回两条表项，slotId="1"（与预置当前节点nodeId一致）且ubpuId/iouId均为"1"的为命中项
static uint32_t MockGetMtiComEid(
    ubse::adapter_plugins::mti::UbseMtiInterface* _mockClass,
    std::map<ubse::adapter_plugins::mti::UbseMtiIouInfo, ubse::adapter_plugins::mti::UbseMtiEidGroup>& comUrmaInfoMap)
{
    (void)_mockClass;
    comUrmaInfoMap.emplace(
        ubse::adapter_plugins::mti::UbseMtiIouInfo("2", "1", "1"),
        ubse::adapter_plugins::mti::UbseMtiEidGroup{"entity_2", "2222:2222:2222:2222:2222:2222:2222:2222", {}});
    comUrmaInfoMap.emplace(
        ubse::adapter_plugins::mti::UbseMtiIouInfo("1", "1", "1"),
        ubse::adapter_plugins::mti::UbseMtiEidGroup{"entity_1", "0000:0000:003f:0200:0010:0000:1000:0a80", {}});
    return UBSE_OK;
}

static uint32_t MockGetMtiComEidFailed(
    ubse::adapter_plugins::mti::UbseMtiInterface* _mockClass,
    std::map<ubse::adapter_plugins::mti::UbseMtiIouInfo, ubse::adapter_plugins::mti::UbseMtiEidGroup>& comUrmaInfoMap)
{
    (void)_mockClass;
    (void)comUrmaInfoMap;
    return UBSE_ERROR;
}

TEST_F(TestUbseSsuAdapterImpl, GetSrcEid_NodeNotReadyReturnsError)
{
    // 节点静态信息未就绪（nodeId为空）时置零并返回UBSE_ERR_INTERNAL
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    DevEidT srcEid{};
    memset_s(srcEid.raw, EID_SIZE, 0xFF, EID_SIZE);
    uint32_t ret = impl.GetSrcEid(srcEid);
    EXPECT_EQ(ret, UBSE_ERR_INTERNAL);
    for (int i = 0; i < EID_SIZE; ++i) {
        EXPECT_EQ(srcEid.raw[i], 0);
    }
}

TEST_F(TestUbseSsuAdapterImpl, GetSrcEid_PrimaryEidParsed)
{
    // 命中 slotId=nodeId、ubpuId=1、iouId=1 的 primaryEid（冒号格式）解析为 16 字节二进制，按显示序大端存放
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    ubse::nodeMgr::UbseNodeStaticInfo currentNode{};
    currentNode.nodeId = "1";
    MOCKER_CPP(&ubse::nodeMgr::GetCurrentNode).stubs().will(returnValue(currentNode));
    auto& mtiInterface = ubse::adapter_plugins::mti::UbseMtiInterface::GetInstance();
    MOCKER_CPP_VIRTUAL(mtiInterface, &ubse::adapter_plugins::mti::UbseMtiInterface::GetMtiComEid)
        .stubs()
        .will(invoke(MockGetMtiComEid));
    DevEidT srcEid{};
    memset_s(srcEid.raw, EID_SIZE, 0xFF, EID_SIZE);
    uint32_t ret = impl.GetSrcEid(srcEid);
    GlobalMockObject::verify();
    const uint8_t expect[EID_SIZE] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x3f, 0x02, 0x00,
                                      0x00, 0x10, 0x00, 0x00, 0x10, 0x00, 0x0a, 0x80};
    EXPECT_EQ(ret, UBSE_OK);
    for (int i = 0; i < EID_SIZE; ++i) {
        EXPECT_EQ(srcEid.raw[i], expect[i]) << "byte " << i;
    }
}

TEST_F(TestUbseSsuAdapterImpl, GetSrcEid_MtiUnavailableReturnsZeros)
{
    // mti 接口失败时置零并透传错误码（尽力而为语义由调用方降级保障）
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    ubse::nodeMgr::UbseNodeStaticInfo currentNode{};
    currentNode.nodeId = "1";
    MOCKER_CPP(&ubse::nodeMgr::GetCurrentNode).stubs().will(returnValue(currentNode));
    auto& mtiInterface = ubse::adapter_plugins::mti::UbseMtiInterface::GetInstance();
    MOCKER_CPP_VIRTUAL(mtiInterface, &ubse::adapter_plugins::mti::UbseMtiInterface::GetMtiComEid)
        .stubs()
        .will(invoke(MockGetMtiComEidFailed));
    DevEidT srcEid{};
    memset_s(srcEid.raw, EID_SIZE, 0xFF, EID_SIZE);
    uint32_t ret = impl.GetSrcEid(srcEid);
    GlobalMockObject::verify();
    EXPECT_EQ(ret, UBSE_ERROR);
    for (int i = 0; i < EID_SIZE; ++i) {
        EXPECT_EQ(srcEid.raw[i], 0) << "byte " << i;
    }
}

// ==================== ValidatePersistentPaths ====================

TEST_F(TestUbseSsuAdapterImpl, ValidatePersistentPaths_ValidByPaths)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<std::string> paths = {
        "/dev/disk/by-id/nvme-uuid.00112233-4455-6666-7777-888888999999",
        "/dev/disk/by-id/nvme-uuid.aaaabbbb-cccc-dddd-eeee-ffff00001111",
    };
    uint32_t ret = impl.ValidatePersistentPaths(paths);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, ValidatePersistentPaths_SingleValidPath)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<std::string> paths = {"/dev/disk/by-id/nvme-uuid.00112233-4455-6666-7777-888888999999"};
    uint32_t ret = impl.ValidatePersistentPaths(paths);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, ValidatePersistentPaths_EmptyList)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<std::string> paths;
    uint32_t ret = impl.ValidatePersistentPaths(paths);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, ValidatePersistentPaths_InvalidPathDevNvme)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<std::string> paths = {"/dev/nvme0n1"};
    uint32_t ret = impl.ValidatePersistentPaths(paths);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, ValidatePersistentPaths_MixedValidInvalid)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<std::string> paths = {
        "/dev/disk/by-id/nvme-uuid.00112233-4455-6666-7777-888888999999",
        "/dev/nvme0n1",
    };
    uint32_t ret = impl.ValidatePersistentPaths(paths);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, ValidatePersistentPaths_ByPathInsteadOfById)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<std::string> paths = {"/dev/disk/by-path/pci-0000:01:00.0-nvme-1"};
    uint32_t ret = impl.ValidatePersistentPaths(paths);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, ValidatePersistentPaths_RelativePath)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<std::string> paths = {"relative/path"};
    uint32_t ret = impl.ValidatePersistentPaths(paths);
    EXPECT_NE(ret, UBSE_OK);
}

// ==================== DlOpenLib ====================

TEST_F(TestUbseSsuAdapterImpl, DlOpenLib_FailWhenLibNotFound)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    impl.dlManager_.Close();
    impl.acquireDevInfo_ = nullptr;
    impl.acquireAllDevInfo_ = nullptr;
    impl.freeAllDevInfoListMem_ = nullptr;
    impl.createNamespace_ = nullptr;
    impl.deleteNamespace_ = nullptr;
    impl.attachNamespace_ = nullptr;
    impl.detachNamespace_ = nullptr;
    impl.addNamespaceAllowHost_ = nullptr;
    impl.removeNamespaceAllowHost_ = nullptr;
    impl.getNamespaceAllowHosts_ = nullptr;
    impl.freeAllowHostsMem_ = nullptr;

    MOCKER_CPP(&dlopen).stubs().will(returnValue(static_cast<void*>(nullptr)));
    char dlerrorMsg[] = "mock dlopen failed";
    MOCKER_CPP(dlerror).stubs().will(returnValue(static_cast<char*>(dlerrorMsg)));

    UbseResult ret = impl.DlOpenLib();
    EXPECT_NE(ret, UBSE_OK);
}

// ==================== GetDevList ====================

namespace {
constexpr int ACQUIRE_ALL_DEV_COUNT = 2;

int MockAcquireAllOk(const char* adminNqn, int* devCount, DevInfoT** outDevInfoList)
{
    (void)adminNqn;
    static DevInfoT devList[ACQUIRE_ALL_DEV_COUNT];
    devList[0] = TestUbseSsuAdapterImpl::MakeDevInfoT(TestUbseSsuAdapterImpl::MakeEid('A'), "nqn.all.dev0",
                                                      DevStatusT::DEV_ONLINE, 0);
    devList[1] = TestUbseSsuAdapterImpl::MakeDevInfoT(TestUbseSsuAdapterImpl::MakeEid('B'), "nqn.all.dev1",
                                                      DevStatusT::DEV_CONNECT_ERROR, 0);
    // 模拟 server 响应回填的寻址信息（jettyId=HTTP端口）
    strncpy_s(devList[0].devAddr.devIp, DEV_IP_SIZE, "192.168.1.10", strlen("192.168.1.10"));
    devList[0].devAddr.jettyId = 8080;
    *devCount = ACQUIRE_ALL_DEV_COUNT;
    *outDevInfoList = devList;
    return 0;
}

int MockAcquireAllFail(const char* adminNqn, int* devCount, DevInfoT** outDevInfoList)
{
    (void)adminNqn;
    *devCount = 0;
    *outDevInfoList = nullptr;
    return -1;
}

int g_freeAllCallCount = 0;

void MockFreeAllNoOp(DevInfoT* devInfoList)
{
    (void)devInfoList;
    ++g_freeAllCallCount;
}

// 库异常：返回count>0但列表指针为空
int MockAcquireAllCountWithoutList(const char* adminNqn, int* devCount, DevInfoT** outDevInfoList)
{
    (void)adminNqn;
    *devCount = 1;
    *outDevInfoList = nullptr;
    return 0;
}

// 错误码风格：调用返回0但devCount为负值
int MockAcquireAllNegativeCount(const char* adminNqn, int* devCount, DevInfoT** outDevInfoList)
{
    (void)adminNqn;
    *devCount = -1;
    *outDevInfoList = nullptr;
    return 0;
}

// 无设备场景：count=0且未分配列表
int MockAcquireAllZeroCount(const char* adminNqn, int* devCount, DevInfoT** outDevInfoList)
{
    (void)adminNqn;
    *devCount = 0;
    *outDevInfoList = nullptr;
    return 0;
}

// 模拟libssu回填恰好填满DEV_IP_SIZE且无NUL结尾的异常路径（适配器应按边界截断，不越界读）
int MockAcquireAllDevIpNoNul(const char* adminNqn, int* devCount, DevInfoT** outDevInfoList)
{
    (void)adminNqn;
    static DevInfoT devInfo = TestUbseSsuAdapterImpl::MakeDevInfoT(TestUbseSsuAdapterImpl::MakeEid('C'),
                                                                   "nqn.all.dev.nonul", DevStatusT::DEV_ONLINE, 0);
    memset_s(devInfo.devAddr.devIp, DEV_IP_SIZE, 'x', DEV_IP_SIZE);
    devInfo.devAddr.jettyId = 8080;
    *devCount = 1;
    *outDevInfoList = &devInfo;
    return 0;
}

int MockAcquireDevInfoOk(const char* adminNqn, const DevAddrT* devList, const int devCount, DevInfoT* outDevInfo)
{
    (void)adminNqn;
    if (devCount != 1 || devList == nullptr || outDevInfo == nullptr) {
        return -1;
    }
    outDevInfo[0] = TestUbseSsuAdapterImpl::MakeDevInfoT(TestUbseSsuAdapterImpl::MakeEid('A'), "nqn.single.dev",
                                                         DevStatusT::DEV_ONLINE, 0);
    return 0;
}

uint32_t MockUbseGetStrAdminNqn(const std::string& section, const std::string& configKey, std::string& configVal)
{
    (void)section;
    (void)configKey;
    configVal = "nqn.2024-01.org.nvmexpress:uuid:ut-admin-nqn";
    return UBSE_OK;
}

// 打桩 UbseGetStr 返回合法 adminNqn，GetDevList 相关用例共用
void StubAdminNqnConfig()
{
    MOCKER_CPP(&ubse::config::UbseGetStr)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(invoke(MockUbseGetStrAdminNqn));
}
} // namespace

TEST_F(TestUbseSsuAdapterImpl, GetDevList_EmptyInputList)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<UbseSsuDevInfo> ssuInfoList;
    uint32_t ret = impl.GetDevList(ssuInfoList);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, GetDevList_EmptyInputAcquireAllSuccess)
{
    // 空输入走 acquire_all_dev_info：校验设备转换与 free 回调被调用
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    impl.dlManager_.handle_ = reinterpret_cast<void*>(1); // 绕过 dlopen，保持注入指针生效
    impl.acquireAllDevInfo_ = MockAcquireAllOk;
    impl.freeAllDevInfoListMem_ = MockFreeAllNoOp;
    StubAdminNqnConfig();

    g_freeAllCallCount = 0;
    std::vector<UbseSsuDevInfo> ssuInfoList;
    uint32_t ret = impl.GetDevList(ssuInfoList);
    EXPECT_EQ(ret, UBSE_OK);
    ASSERT_EQ(ssuInfoList.size(), static_cast<size_t>(ACQUIRE_ALL_DEV_COUNT));
    EXPECT_EQ(ssuInfoList[0].subSystem.eid, TestUbseSsuAdapterImpl::MakeEid('A'));
    EXPECT_EQ(ssuInfoList[0].subSystem.subNqn, "nqn.all.dev0");
    EXPECT_EQ(ssuInfoList[0].state, UbseSsuState::ONLINE);
    EXPECT_EQ(ssuInfoList[1].subSystem.eid, TestUbseSsuAdapterImpl::MakeEid('B'));
    EXPECT_EQ(ssuInfoList[1].state, UbseSsuState::OFFLINE);
    EXPECT_EQ(g_freeAllCallCount, 1);

    impl.dlManager_.handle_ = nullptr;
}

TEST_F(TestUbseSsuAdapterImpl, GetDevList_EmptyInputAcquireAllFail)
{
    // 空输入时 acquire_all_dev_info 失败应返回 1360
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    impl.dlManager_.handle_ = reinterpret_cast<void*>(1);
    impl.acquireAllDevInfo_ = MockAcquireAllFail;
    impl.freeAllDevInfoListMem_ = MockFreeAllNoOp;
    StubAdminNqnConfig();

    std::vector<UbseSsuDevInfo> ssuInfoList;
    uint32_t ret = impl.GetDevList(ssuInfoList);
    EXPECT_EQ(ret, UBSE_SSU_ERROR_ACQUIRE_DEV_INFO_FAILED);

    impl.dlManager_.handle_ = nullptr;
}

TEST_F(TestUbseSsuAdapterImpl, GetDevList_AcquireAllCountWithoutList)
{
    // acquire_all返回count>0但列表指针为空：视为采集失败返回1360，避免上层拿到空列表却当采集成功
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    impl.dlManager_.handle_ = reinterpret_cast<void*>(1);
    impl.acquireAllDevInfo_ = MockAcquireAllCountWithoutList;
    impl.freeAllDevInfoListMem_ = MockFreeAllNoOp;
    StubAdminNqnConfig();

    g_freeAllCallCount = 0;
    std::vector<UbseSsuDevInfo> ssuInfoList;
    uint32_t ret = impl.GetDevList(ssuInfoList);
    EXPECT_EQ(ret, UBSE_SSU_ERROR_ACQUIRE_DEV_INFO_FAILED);
    EXPECT_TRUE(ssuInfoList.empty());
    // 列表指针为空，释放前判空，不应误调释放函数
    EXPECT_EQ(g_freeAllCallCount, 0);

    impl.dlManager_.handle_ = nullptr;
}

TEST_F(TestUbseSsuAdapterImpl, GetDevList_AcquireAllNegativeCount)
{
    // acquire_all返回0但devCount为负值（错误码风格）：视为采集失败返回1360
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    impl.dlManager_.handle_ = reinterpret_cast<void*>(1);
    impl.acquireAllDevInfo_ = MockAcquireAllNegativeCount;
    impl.freeAllDevInfoListMem_ = MockFreeAllNoOp;
    StubAdminNqnConfig();

    g_freeAllCallCount = 0;
    std::vector<UbseSsuDevInfo> ssuInfoList;
    uint32_t ret = impl.GetDevList(ssuInfoList);
    EXPECT_EQ(ret, UBSE_SSU_ERROR_ACQUIRE_DEV_INFO_FAILED);
    EXPECT_TRUE(ssuInfoList.empty());
    EXPECT_EQ(g_freeAllCallCount, 0);

    impl.dlManager_.handle_ = nullptr;
}

TEST_F(TestUbseSsuAdapterImpl, GetDevList_AcquireAllZeroCount)
{
    // 无设备场景（count=0且未分配列表）：返回OK空列表，释放前判空不误调
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    impl.dlManager_.handle_ = reinterpret_cast<void*>(1);
    impl.acquireAllDevInfo_ = MockAcquireAllZeroCount;
    impl.freeAllDevInfoListMem_ = MockFreeAllNoOp;
    StubAdminNqnConfig();

    g_freeAllCallCount = 0;
    std::vector<UbseSsuDevInfo> ssuInfoList;
    uint32_t ret = impl.GetDevList(ssuInfoList);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_TRUE(ssuInfoList.empty());
    EXPECT_EQ(g_freeAllCallCount, 0);

    impl.dlManager_.handle_ = nullptr;
}

TEST_F(TestUbseSsuAdapterImpl, GetDevList_AcquireAllDevIpNoNulTerminated)
{
    // libssu回填恰好填满DEV_IP_SIZE且无NUL结尾：strnlen边界截断构造，不越界读且长度确定
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    impl.dlManager_.handle_ = reinterpret_cast<void*>(1);
    impl.acquireAllDevInfo_ = MockAcquireAllDevIpNoNul;
    impl.freeAllDevInfoListMem_ = MockFreeAllNoOp;
    StubAdminNqnConfig();

    impl.devAddrCache_.clear();
    std::vector<UbseSsuDevInfo> ssuInfoList;
    uint32_t ret = impl.GetDevList(ssuInfoList);
    EXPECT_EQ(ret, UBSE_OK);
    ASSERT_EQ(ssuInfoList.size(), 1u);
    // 46字节满长devIp按DEV_IP_SIZE-1截断，保证下游C字符串路径可NUL结尾
    EXPECT_EQ(ssuInfoList[0].subSystem.devIp.size(), static_cast<size_t>(DEV_IP_SIZE - 1));
    // 同一份数据应写入寻址缓存（jettyId非0），可按eid取回45字节有效IP文本
    char devIp[DEV_IP_SIZE] = {0};
    uint32_t jettyId = 0;
    EXPECT_TRUE(impl.GetDevAddrFromCache(MakeEid('C'), devIp, jettyId));
    EXPECT_EQ(std::string(devIp), std::string(DEV_IP_SIZE - 1, 'x'));
    EXPECT_EQ(jettyId, 8080u);

    impl.dlManager_.handle_ = nullptr;
}

TEST_F(TestUbseSsuAdapterImpl, GetDevAddrFromCache_CaseInsensitive)
{
    // 缓存key由EidToHex生成恒为小写，而入口hex大小写均合法（与HexToEid一致）；
    // 大写EID查询必须命中，避免每次全量刷新且寻址信息丢失
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    impl.devAddrCache_.clear();
    impl.devAddrCache_[MakeEid(static_cast<char>(0xAB))] = {"192.168.1.10", 8080};

    std::string upperEid = MakeEid(static_cast<char>(0xAB));
    for (auto& ch : upperEid) {
        if (ch >= 'a' && ch <= 'f') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    ASSERT_NE(upperEid, MakeEid(static_cast<char>(0xAB)));

    char devIp[DEV_IP_SIZE] = {0};
    uint32_t jettyId = 0;
    EXPECT_TRUE(impl.GetDevAddrFromCache(upperEid, devIp, jettyId));
    EXPECT_EQ(std::string(devIp), "192.168.1.10");
    EXPECT_EQ(jettyId, 8080u);

    impl.devAddrCache_.clear();
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForCreate_FallsBackToAddrCache)
{
    // GetDevList 缓存的 server 地址（devIp/jettyId）应被 BuildNamespaceInfoForCreate 回退使用
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    impl.dlManager_.handle_ = reinterpret_cast<void*>(1);
    impl.acquireAllDevInfo_ = MockAcquireAllOk; // eid 'A'，devAddr 带回 192.168.1.10:8080
    impl.freeAllDevInfoListMem_ = MockFreeAllNoOp;
    StubAdminNqnConfig();

    impl.devAddrCache_.clear();
    std::vector<UbseSsuDevInfo> ssuInfoList;
    EXPECT_EQ(impl.GetDevList(ssuInfoList), UBSE_OK);

    std::string eid = MakeEid('A');
    auto ns = MakeNameSpaceForCreate(eid, "nqn.all.dev0", 100, 100);
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForCreate(ns, nsInfo);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(std::string(nsInfo.devAddr.devIp), "192.168.1.10");
    EXPECT_EQ(nsInfo.devAddr.jettyId, 8080u);
    // 未带回寻址信息的设备（jettyId=0）不入缓存：eid 'B' 回退后保持空/0
    auto nsB = MakeNameSpaceForCreate(MakeEid('B'), "nqn.all.dev1", 100, 100);
    DevNamespaceInfoT nsInfoB{};
    ret = impl.BuildNamespaceInfoForCreate(nsB, nsInfoB);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(nsInfoB.devAddr.devIp[0], 0);
    EXPECT_EQ(nsInfoB.devAddr.jettyId, 0u);

    impl.devAddrCache_.clear();
    impl.dlManager_.handle_ = nullptr;
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForCreate_LazyRefreshOnColdCache)
{
    // 冷缓存（如 HA 非主节点从未做过全量查询）：缓存未命中应触发一次全量刷新后重查
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    impl.dlManager_.handle_ = reinterpret_cast<void*>(1);
    impl.acquireAllDevInfo_ = MockAcquireAllOk; // eid 'A'，devAddr 带回 192.168.1.10:8080
    impl.freeAllDevInfoListMem_ = MockFreeAllNoOp;
    StubAdminNqnConfig();

    impl.devAddrCache_.clear();
    std::string eid = MakeEid('A');
    auto ns = MakeNameSpaceForCreate(eid, "nqn.all.dev0", 100, 100);
    DevNamespaceInfoT nsInfo{};
    EXPECT_EQ(impl.BuildNamespaceInfoForCreate(ns, nsInfo), UBSE_OK);
    EXPECT_EQ(std::string(nsInfo.devAddr.devIp), "192.168.1.10");
    EXPECT_EQ(nsInfo.devAddr.jettyId, 8080u);
    // 刷新成功但设备未回填寻址信息（eid 'B'，jettyId=0 不入缓存）：保持空/0
    auto nsB = MakeNameSpaceForCreate(MakeEid('B'), "nqn.all.dev1", 100, 100);
    DevNamespaceInfoT nsInfoB{};
    EXPECT_EQ(impl.BuildNamespaceInfoForCreate(nsB, nsInfoB), UBSE_OK);
    EXPECT_EQ(nsInfoB.devAddr.devIp[0], 0);
    EXPECT_EQ(nsInfoB.devAddr.jettyId, 0u);

    impl.devAddrCache_.clear();
    impl.dlManager_.handle_ = nullptr;
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForBasic_ExplicitDevAddrPriority)
{
    // 上层显式携带 devIp+jettyId（master 经 verify 回传）时直接使用，
    // 不触发惰性全量刷新（acquire_all 失败 mock 保证未被调用）
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    impl.dlManager_.handle_ = reinterpret_cast<void*>(1);
    impl.acquireAllDevInfo_ = MockAcquireAllFail;
    impl.freeAllDevInfoListMem_ = MockFreeAllNoOp;

    impl.devAddrCache_.clear();
    std::string eid = MakeEid('E');
    auto ns = MakeNameSpaceForBasic(eid, "nqn.explicit.dev", 3, "guid-explicit");
    ns.subSystem.devIp = "10.0.0.5";
    ns.subSystem.jettyId = 9090;
    DevNamespaceInfoT nsInfo{};
    EXPECT_EQ(impl.BuildNamespaceInfoForBasic(ns, nsInfo), UBSE_OK);
    EXPECT_EQ(std::string(nsInfo.devAddr.devIp), "10.0.0.5");
    EXPECT_EQ(nsInfo.devAddr.jettyId, 9090u);
    // devIp为空时保持既有回退链（此处 env/缓存均未命中）：保持空/0
    auto ns2 = MakeNameSpaceForBasic(eid, "nqn.explicit.dev", 4, "guid-explicit");
    DevNamespaceInfoT nsInfo2{};
    EXPECT_EQ(impl.BuildNamespaceInfoForBasic(ns2, nsInfo2), UBSE_OK);
    EXPECT_EQ(nsInfo2.devAddr.devIp[0], 0);
    EXPECT_EQ(nsInfo2.devAddr.jettyId, 0u);

    impl.devAddrCache_.clear();
    impl.dlManager_.handle_ = nullptr;
}

TEST_F(TestUbseSsuAdapterImpl, GetDevList_NonEmptyInputStillUsesAcquireDevInfo)
{
    // 非空输入（按eid指定查询）仍走 acquire_dev_info，不调用 acquire_all
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    impl.dlManager_.handle_ = reinterpret_cast<void*>(1);
    impl.acquireAllDevInfo_ = MockAcquireAllFail; // 若被误调用将返回失败
    impl.freeAllDevInfoListMem_ = MockFreeAllNoOp;
    impl.acquireDevInfo_ = MockAcquireDevInfoOk;
    StubAdminNqnConfig();

    std::string eid = MakeEid('A');
    std::vector<UbseSsuDevInfo> ssuInfoList = {MakeDevInfo(eid, "nqn.single.dev")};
    uint32_t ret = impl.GetDevList(ssuInfoList);
    EXPECT_EQ(ret, UBSE_OK);
    ASSERT_EQ(ssuInfoList.size(), 1u);
    EXPECT_EQ(ssuInfoList[0].subSystem.eid, eid);
    EXPECT_EQ(ssuInfoList[0].subSystem.subNqn, "nqn.single.dev");

    impl.dlManager_.handle_ = nullptr;
}

// ==================== AttachDevNameSpace ====================

TEST_F(TestUbseSsuAdapterImpl, AttachDevNameSpace_EmptyHostNqn)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('F');
    auto ns = MakeNameSpaceForBasic(eid, "nqn.attach", 1, "guid");
    uint32_t ret = impl.AttachDevNameSpace("", ns);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, AttachDevNameSpace_InvalidEid)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    auto ns = MakeNameSpaceForBasic("short", "nqn.attach", 1, "guid");
    uint32_t ret = impl.AttachDevNameSpace("hostNqn", ns);
    EXPECT_NE(ret, UBSE_OK);
}

// ==================== DetachDevNameSpace ====================

TEST_F(TestUbseSsuAdapterImpl, DetachDevNameSpace_EmptyHostNqn)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('F');
    auto ns = MakeNameSpaceForBasic(eid, "nqn.detach", 1, "guid");
    uint32_t ret = impl.DetachDevNameSpace("", ns);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, DetachDevNameSpace_InvalidEid)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    auto ns = MakeNameSpaceForBasic("short", "nqn.detach", 1, "guid");
    uint32_t ret = impl.DetachDevNameSpace("hostNqn", ns);
    EXPECT_NE(ret, UBSE_OK);
}

// ==================== AddNameSpaceAllowHost ====================

TEST_F(TestUbseSsuAdapterImpl, AddNameSpaceAllowHost_EmptyHostNqn)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('F');
    auto ns = MakeNameSpaceForBasic(eid, "nqn.allow", 1, "guid");
    uint32_t ret = impl.AddNameSpaceAllowHost(ns, "");
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, AddNameSpaceAllowHost_InvalidEid)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    auto ns = MakeNameSpaceForBasic("short", "nqn.allow", 1, "guid");
    uint32_t ret = impl.AddNameSpaceAllowHost(ns, "hostNqn");
    EXPECT_NE(ret, UBSE_OK);
}

// ==================== RemoveNameSpaceAllowHost ====================

TEST_F(TestUbseSsuAdapterImpl, RemoveNameSpaceAllowHost_EmptyHostNqn)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('F');
    auto ns = MakeNameSpaceForBasic(eid, "nqn.allow", 1, "guid");
    uint32_t ret = impl.RemoveNameSpaceAllowHost(ns, "");
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, RemoveNameSpaceAllowHost_InvalidEid)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    auto ns = MakeNameSpaceForBasic("short", "nqn.allow", 1, "guid");
    uint32_t ret = impl.RemoveNameSpaceAllowHost(ns, "hostNqn");
    EXPECT_NE(ret, UBSE_OK);
}

// ==================== GetNameSpaceAllowHostList ====================

TEST_F(TestUbseSsuAdapterImpl, GetNameSpaceAllowHostList_InvalidEid)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    auto ns = MakeNameSpaceForBasic("short", "nqn.allow", 1, "guid");
    std::vector<std::string> allowHostList;
    uint32_t ret = impl.GetNameSpaceAllowHostList(ns, allowHostList);
    EXPECT_NE(ret, UBSE_OK);
}

// ==================== CreateBlockDevice ====================

TEST_F(TestUbseSsuAdapterImpl, CreateBlockDevice_InvalidPathNotById)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<std::string> paths = {"/dev/nvme0n1"};
    UbseCreateBlockDeviceOptions opts;
    std::string devicePath;
    uint32_t ret = impl.CreateBlockDevice("testdev", paths, opts, devicePath);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, CreateBlockDevice_LinearModeInvalidPath)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<std::string> paths = {"/dev/nvme0n1"};
    UbseCreateBlockDeviceOptions opts;
    opts.addressingType = UbseSsuAddressingType::LINEAR;
    std::string devicePath;
    uint32_t ret = impl.CreateBlockDevice("testdev_linear", paths, opts, devicePath);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, CreateBlockDevice_EmptyPathList)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<std::string> paths;
    UbseCreateBlockDeviceOptions opts;
    std::string devicePath;
    uint32_t ret = impl.CreateBlockDevice("testdev", paths, opts, devicePath);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, CreateBlockDevice_StripedModeInvalidPath)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<std::string> paths = {"/dev/nvme0n1", "/dev/nvme0n2"};
    UbseCreateBlockDeviceOptions opts;
    opts.addressingType = UbseSsuAddressingType::STRIPED;
    opts.raidLevel = UbseSsuRaidLevel::RAID0;
    std::string devicePath;
    uint32_t ret = impl.CreateBlockDevice("testdev_striped", paths, opts, devicePath);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, CreateBlockDevice_Raid5InvalidPath)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<std::string> paths = {"/dev/nvme0n1", "/dev/nvme0n2", "/dev/nvme0n3"};
    UbseCreateBlockDeviceOptions opts;
    opts.addressingType = UbseSsuAddressingType::STRIPED;
    opts.raidLevel = UbseSsuRaidLevel::RAID5;
    std::string devicePath;
    uint32_t ret = impl.CreateBlockDevice("testdev_raid5", paths, opts, devicePath);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, CreateBlockDevice_InvalidDeviceNameRejected)
{
    // deviceName 含 shell 元字符应被白名单校验拦截，防止命令注入
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<std::string> paths = {"/dev/disk/by-id/nvme-uuid.00112233-4455-6666-7777-888888999999"};
    UbseCreateBlockDeviceOptions opts;
    std::string devicePath;
    uint32_t ret = impl.CreateBlockDevice("test;rm -rf /", paths, opts, devicePath);
    EXPECT_NE(ret, UBSE_OK);
}

// ==================== DeleteBlockDevice ====================

TEST_F(TestUbseSsuAdapterImpl, DeleteBlockDevice_NonExistentDevice)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    uint32_t ret = impl.DeleteBlockDevice("nonexistent_device_12345");
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, DeleteBlockDevice_InvalidDeviceNameRejected)
{
    // deviceName 含 shell 元字符应被白名单校验拦截，防止命令注入
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    uint32_t ret = impl.DeleteBlockDevice("test;rm -rf /");
    EXPECT_NE(ret, UBSE_OK);
}

// ==================== VerifyNamespaceUuid ====================

TEST_F(TestUbseSsuAdapterImpl, VerifyNamespaceUuid_EmptyEid)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    UbseSsuDevNameSpace ns;
    ns.subSystem.eid = "";
    ns.uuid = "someuuid";
    uint32_t ret = impl.VerifyNamespaceUuid(ns);
    EXPECT_EQ(ret, UBSE_ERROR_INVAL);
}

TEST_F(TestUbseSsuAdapterImpl, VerifyNamespaceUuid_EmptyUuid)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    UbseSsuDevNameSpace ns;
    ns.subSystem.eid = MakeEid('V');
    ns.uuid = "";
    uint32_t ret = impl.VerifyNamespaceUuid(ns);
    EXPECT_EQ(ret, UBSE_ERROR_INVAL);
}

TEST_F(TestUbseSsuAdapterImpl, VerifyNamespaceUuid_BothEidAndUuidEmpty)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    UbseSsuDevNameSpace ns;
    ns.subSystem.eid = "";
    ns.uuid = "";
    uint32_t ret = impl.VerifyNamespaceUuid(ns);
    EXPECT_EQ(ret, UBSE_ERROR_INVAL);
}

// ==================== ConvertDevInfo Edge Cases ====================

TEST_F(TestUbseSsuAdapterImpl, ConvertDevInfo_EmptyEidInRaw)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    DevInfoT devInfo{};
    devInfo.state = DevStatusT::DEV_ONLINE;
    devInfo.nsCount = 0;
    devInfo.tnvmcap = 500;
    devInfo.unvmcap = 100;
    devInfo.cntlId = 2;
    strncpy_s(devInfo.devPath, DEV_PATH_SIZE, "/dev/nvme1", strlen("/dev/nvme1"));
    strncpy_s(devInfo.sn, SN_SIZE, "SN_EMPTY", strlen("SN_EMPTY"));
    strncpy_s(devInfo.mn, MN_SIZE, "MN_EMPTY", strlen("MN_EMPTY"));
    memset(devInfo.devAddr.tgtEid.raw, 0, EID_SIZE);
    strncpy_s(devInfo.devAddr.subNqn, SUBNQN_SIZE, "nqn.empty_eid", strlen("nqn.empty_eid"));
    UbseSsuDevInfo info;
    impl.ConvertDevInfo(devInfo, info);
    // 全零 raw 是合法二进制，可视化后为 32 个 '0'（不再有"空 eid"形态）
    EXPECT_EQ(info.subSystem.eid, "0000:0000:0000:0000:0000:0000:0000:0000");
    EXPECT_EQ(info.subSystem.subNqn, "nqn.empty_eid");
    EXPECT_EQ(info.totalBytes, 500u);
    EXPECT_EQ(info.usedBytes, 400u);
}

TEST_F(TestUbseSsuAdapterImpl, ConvertDevInfo_LargeCapacity)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    DevInfoT devInfo{};
    devInfo.state = DevStatusT::DEV_ONLINE;
    devInfo.nsCount = 0;
    devInfo.tnvmcap = 1099511627776ULL;
    devInfo.unvmcap = 109951162777ULL;
    devInfo.cntlId = 3;
    strncpy_s(devInfo.devPath, DEV_PATH_SIZE, "/dev/nvme2", strlen("/dev/nvme2"));
    strncpy_s(devInfo.devAddr.subNqn, SUBNQN_SIZE, "nqn.large", strlen("nqn.large"));
    UbseSsuDevInfo info;
    impl.ConvertDevInfo(devInfo, info);
    EXPECT_EQ(info.totalBytes, 1099511627776ULL);
    EXPECT_EQ(info.usedBytes, 1099511627776ULL - 109951162777ULL);
}

// ==================== BuildDevAddrList Edge Cases ====================

TEST_F(TestUbseSsuAdapterImpl, BuildDevAddrList_SubNqnAtMaxSize)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('M');
    std::string maxSubNqn(SUBNQN_SIZE - 1, 'n');
    std::vector<UbseSsuDevInfo> ssuInfoList = {MakeDevInfo(eid, maxSubNqn)};
    std::vector<DevAddrT> devList;
    uint32_t ret = impl.BuildDevAddrList(ssuInfoList, devList);
    EXPECT_EQ(ret, UBSE_OK);
    ASSERT_EQ(devList.size(), 1u);
    EXPECT_EQ(std::string(devList[0].subNqn), maxSubNqn);
}

TEST_F(TestUbseSsuAdapterImpl, BuildDevAddrList_SrcEidZeroed)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('S');
    std::vector<UbseSsuDevInfo> ssuInfoList = {MakeDevInfo(eid, "nqn.src")};
    std::vector<DevAddrT> devList;
    uint32_t ret = impl.BuildDevAddrList(ssuInfoList, devList);
    EXPECT_EQ(ret, UBSE_OK);
    for (int i = 0; i < EID_SIZE; ++i) {
        EXPECT_EQ(devList[0].srcEid.raw[i], 0);
    }
}

// ==================== BuildNamespaceInfoForCreate Edge Cases ====================

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForCreate_SrcEidZeroed)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('C');
    auto ns = MakeNameSpaceForCreate(eid, "nqn.srccheck", 100, 50);
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForCreate(ns, nsInfo);
    EXPECT_EQ(ret, UBSE_OK);
    for (int i = 0; i < EID_SIZE; ++i) {
        EXPECT_EQ(nsInfo.devAddr.srcEid.raw[i], 0);
    }
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForCreate_NmicFalse)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('C');
    auto ns = MakeNameSpaceForCreate(eid, "nqn.nmic", 100, 50);
    ns.nsOptions.nmic = 0;
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForCreate(ns, nsInfo);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_FALSE(nsInfo.baseAttr.nmic);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForCreate_CustomDataCopied)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('C');
    auto ns = MakeNameSpaceForCreate(eid, "nqn.custom", 100, 50);
    memset(&ns.customData, 0xAB, sizeof(ns.customData));
    ns.customData.version = 1;
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForCreate(ns, nsInfo);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(nsInfo.userData[0], 1);
    EXPECT_EQ(nsInfo.userData[1], 0xAB);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForCreate_SubNqnAtMaxSize)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('C');
    std::string maxSubNqn(SUBNQN_SIZE - 1, 'n');
    auto ns = MakeNameSpaceForCreate(eid, maxSubNqn, 100, 50);
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForCreate(ns, nsInfo);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(std::string(nsInfo.devAddr.subNqn), maxSubNqn);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForCreate_NmicNonZero)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('C');
    auto ns = MakeNameSpaceForCreate(eid, "nqn.nmic", 100, 50);
    ns.nsOptions.nmic = 42;
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForCreate(ns, nsInfo);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_TRUE(nsInfo.baseAttr.nmic);
}

// ==================== BuildNamespaceInfoForBasic Edge Cases ====================

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForBasic_SrcEidZeroed)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('D');
    auto ns = MakeNameSpaceForBasic(eid, "nqn.srccheck", 3, "guid");
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForBasic(ns, nsInfo);
    EXPECT_EQ(ret, UBSE_OK);
    for (int i = 0; i < EID_SIZE; ++i) {
        EXPECT_EQ(nsInfo.devAddr.srcEid.raw[i], 0);
    }
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForBasic_GuidShorterThanMaxSize)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('D');
    std::string shortGuid = "short";
    auto ns = MakeNameSpaceForBasic(eid, "nqn.basic", 5, shortGuid);
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForBasic(ns, nsInfo);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(memcmp(nsInfo.guid, shortGuid.c_str(), shortGuid.size()), 0);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForBasic_GuidLongerThanMaxSize)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('D');
    std::string longGuid(GUID_SIZE + 10, 'G');
    auto ns = MakeNameSpaceForBasic(eid, "nqn.basic", 5, longGuid);
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForBasic(ns, nsInfo);
    EXPECT_EQ(ret, UBSE_OK);
    EXPECT_EQ(memcmp(nsInfo.guid, longGuid.c_str(), GUID_SIZE), 0);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForBasic_EmptySubNqn)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('D');
    auto ns = MakeNameSpaceForBasic(eid, "", 1, "guid");
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForBasic(ns, nsInfo);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, BuildNamespaceInfoForBasic_SubNqnAtMaxSize)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('D');
    std::string maxSubNqn(SUBNQN_SIZE - 1, 'n');
    auto ns = MakeNameSpaceForBasic(eid, maxSubNqn, 5, "guid");
    DevNamespaceInfoT nsInfo{};
    uint32_t ret = impl.BuildNamespaceInfoForBasic(ns, nsInfo);
    EXPECT_EQ(ret, UBSE_OK);
}

// ==================== ValidatePersistentPaths Edge Cases ====================

TEST_F(TestUbseSsuAdapterImpl, ValidatePersistentPaths_EmptyString)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<std::string> paths = {""};
    uint32_t ret = impl.ValidatePersistentPaths(paths);
    EXPECT_NE(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, ValidatePersistentPaths_OnlyByIdPrefix)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<std::string> paths = {"/dev/disk/by-id/"};
    uint32_t ret = impl.ValidatePersistentPaths(paths);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseSsuAdapterImpl, ValidatePersistentPaths_UnsafeCharsRejected)
{
    // 前缀合法但含 shell 元字符（;）应被拒绝，防止命令注入
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::vector<std::string> paths = {"/dev/disk/by-id/nvme-eui.0011223344556677;rm -rf /"};
    uint32_t ret = impl.ValidatePersistentPaths(paths);
    EXPECT_NE(ret, UBSE_OK);
}

// ==================== ConvertDevInfo Namespace with userData ====================

TEST_F(TestUbseSsuAdapterImpl, ConvertDevInfo_NamespaceUserDataCopied)
{
    auto& impl = UbseSsuAdapterImpl::GetInstance();
    std::string eid = MakeEid('E');
    DevInfoT devInfo = MakeDevInfoT(eid, "nqn.userdata", DevStatusT::DEV_ONLINE, 1);
    auto& ns0 = devInfo.namespaces[0];
    ns0.namespaceId = 10;
    ns0.baseAttr.nsze = 50;
    ns0.baseAttr.ncap = 40;
    ns0.usedBytes = 30;
    memset(ns0.userData, 0xCD, USER_DATA_SIZE);
    UbseSsuDevInfo info;
    impl.ConvertDevInfo(devInfo, info);
    ASSERT_EQ(info.nameSpaces.size(), 1u);
    EXPECT_EQ(info.nameSpaces[0].namespaceId, 10u);
    EXPECT_EQ(memcmp(&info.nameSpaces[0].customData, ns0.userData, sizeof(info.nameSpaces[0].customData)), 0);
}

} // namespace ubse::adapter_plugins::ssu::ut
