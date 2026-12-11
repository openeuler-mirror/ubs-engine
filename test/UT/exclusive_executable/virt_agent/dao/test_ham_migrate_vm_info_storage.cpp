/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2024-2024. All rights reserved.
 */
#include "test_ham_migrate_vm_info_storage.h"
#include <mockcpp/GlobalMockObject.h>
#include "ham_migrate_vm_info_storage.h"

#include <ham_migrate_vm_info_message.h>
#include <mockcpp/mokc.h>

using namespace vm;

namespace ubse::ut::vm {
static const int PID = 123;
static const std::string NODE = "Node0";
static const std::string HAM_MIGRATE_KEY_PREFIX = "ubse_";
static const std::string HAM_MIGRATE_KEY = "ham_migrate_";
static const int OLD_INDEX = 5;
static const int NEW_INDEX = OLD_INDEX + 1;

void TestHamMigrateVmInfoStorage::SetUp()
{
    Test::SetUp();
    HamMigrateVmInfoStorage::hamMigrateCache.clear();
}

void TestHamMigrateVmInfoStorage::TearDown()
{
    Test::TearDown();
    GlobalMockObject::verify();
}

uint32_t UbseStorageQueryData(const std::string& keyPrefix, const std::string& key, void* ctx,
                              UbseStorageDealDataFunc func)
{
    auto* hamMigrateVmInfos = static_cast<std::vector<HamMigrateVmInfo>*>(ctx);
    HamMigrateVmInfo hamMigrateVmInfo;
    hamMigrateVmInfos->emplace_back(hamMigrateVmInfo);
    return VM_OK;
}

TEST_F(TestHamMigrateVmInfoStorage, SetHamMigrateVmInfo)
{
    GTEST_SKIP();
    std::string keyPrefix;
    std::string key;
    std::string nodeId = NODE;
    int pid = PID;
    HamMigrateVmInfo hamMigrateVmInfo{};
    hamMigrateVmInfo.nodeId = nodeId;
    hamMigrateVmInfo.socketId = 1;
    hamMigrateVmInfo.numaId = 1;
    hamMigrateVmInfo.pid = pid;
    hamMigrateVmInfo.uuid = "test-uuid";
    hamMigrateVmInfo.borrowName = "borrowName";
    hamMigrateVmInfo.vmState = VmState::BORROWED_MIGRATED;
    hamMigrateVmInfo.vmOpState = VmOpState::BORROWED_ADDRESS;
    std::vector<HamMigrateVmInfo> hamMigrateVmInfo_;
    hamMigrateVmInfo_.emplace_back(hamMigrateVmInfo);
    HamMigrateVmInfoMessage hamMigrateVmInfoMessage{};
    hamMigrateVmInfoMessage.SetData(hamMigrateVmInfo_);
    hamMigrateVmInfoMessage.Serialize();
    UbseByteBuffer data{.data = hamMigrateVmInfoMessage.SerializedData(),
                        .len = hamMigrateVmInfoMessage.SerializedDataSize(),
                        .freeFunc = nullptr};
    MOCKER(ubse::storage::UbseStoragePutData).stubs().with(spy(keyPrefix), spy(key), any()).will(returnValue(VM_OK));
    VmResult ret = HamMigrateVmInfoStorage::SetHamMigrateVmInfo(hamMigrateVmInfo);
    EXPECT_EQ(ret, VM_OK);
    EXPECT_EQ(keyPrefix + key, HAM_MIGRATE_KEY_PREFIX + HAM_MIGRATE_KEY);
    std::vector<HamMigrateVmInfo> hamMigrateVmInfos;
    HamMigrateVmInfoStorage::QueryHandler(HAM_MIGRATE_KEY_PREFIX, key, data, &hamMigrateVmInfos);
    auto _hamMigrateVmInfo = hamMigrateVmInfos[0];
    bool isHamMigrateVmInfoEq = hamMigrateVmInfo.nodeId == _hamMigrateVmInfo.nodeId &&
                                hamMigrateVmInfo.socketId == _hamMigrateVmInfo.socketId &&
                                hamMigrateVmInfo.numaId == _hamMigrateVmInfo.numaId &&
                                hamMigrateVmInfo.pid == _hamMigrateVmInfo.pid &&
                                hamMigrateVmInfo.uuid == _hamMigrateVmInfo.uuid &&
                                hamMigrateVmInfo.borrowName == _hamMigrateVmInfo.borrowName &&
                                hamMigrateVmInfo.vmState == _hamMigrateVmInfo.vmState &&
                                hamMigrateVmInfo.vmOpState == _hamMigrateVmInfo.vmOpState;
    EXPECT_TRUE(isHamMigrateVmInfoEq);
    GlobalMockObject::verify();

    MOCKER(ubse::storage::UbseStoragePutData).stubs().will(returnValue(VM_ERROR));
    ret = HamMigrateVmInfoStorage::SetHamMigrateVmInfo(hamMigrateVmInfo);
    EXPECT_EQ(ret, VM_ERROR);
    GlobalMockObject::verify();
}

TEST_F(TestHamMigrateVmInfoStorage, GetHamMigrateVmInfo)
{
    GTEST_SKIP();
    std::string nodeId = NODE;
    int pid = PID;
    HamMigrateVmInfo vmInfo;
    VmResult ret = HamMigrateVmInfoStorage::GetHamMigrateVmInfo(nodeId, pid, vmInfo);
    EXPECT_EQ(ret, VM_OK);
    EXPECT_EQ(vmInfo.vmOpState, VmOpState::BORROWED_ADDRESS);

    ret = HamMigrateVmInfoStorage::GetHamMigrateVmInfo(nodeId, 0, vmInfo);
    EXPECT_EQ(ret, VM_ERROR);
}

TEST_F(TestHamMigrateVmInfoStorage, GetHamMigrateVmInfos)
{
    GTEST_SKIP();
    std::string nodeId = NODE;
    std::vector<HamMigrateVmInfo> hamMigrateVmInfos;
    HamMigrateVmInfoStorage::GetHamMigrateVmInfos(nodeId, hamMigrateVmInfos);
    EXPECT_EQ(hamMigrateVmInfos[0].vmOpState, VmOpState::BORROWED_ADDRESS);

    HamMigrateVmInfoStorage::GetAllHamMigrateVmInfos(hamMigrateVmInfos);
    EXPECT_EQ(hamMigrateVmInfos[0].vmOpState, VmOpState::BORROWED_ADDRESS);
}

TEST_F(TestHamMigrateVmInfoStorage, DelHamMigrateVmInfo)
{
    GTEST_SKIP();
    std::string keyPrefix;
    std::string key;
    std::string nodeId = NODE;
    int pid = PID;

    VmResult ret = HamMigrateVmInfoStorage::DelHamMigrateVmInfo(nodeId, pid);
    EXPECT_NE(ret, VM_OK);

    MOCKER(ubse::storage::UbseStoragePutData).stubs().will(returnValue(VM_OK));
    ret = HamMigrateVmInfoStorage::DelHamMigrateVmInfo(nodeId, pid);
    EXPECT_NE(ret, VM_OK);

    ret = HamMigrateVmInfoStorage::DelHamMigrateVmInfo(nodeId, pid);
    EXPECT_NE(ret, VM_OK);

    MOCKER(ubse::storage::UbseStoragePutData).reset();
    MOCKER(ubse::storage::UbseStoragePutData)
        .stubs()
        .with(spy(keyPrefix), spy(key), any(), any())
        .will(returnValue(VM_OK));
    HamMigrateVmInfo hamMigrateVmInfo;
    ret = HamMigrateVmInfoStorage::DelHamMigrateVmInfo(nodeId, pid);
    EXPECT_EQ(ret, VM_OK);
    EXPECT_EQ(keyPrefix + key, HAM_MIGRATE_KEY_PREFIX + HAM_MIGRATE_KEY);
    GlobalMockObject::verify();
}

TEST_F(TestHamMigrateVmInfoStorage, QueryHandler)
{
    UbseByteBuffer buffer;
    std::vector<HamMigrateVmInfo> hamMigrateVmInfos;
    HamMigrateVmInfoStorage::QueryHandler(HAM_MIGRATE_KEY_PREFIX, HAM_MIGRATE_KEY, buffer, &hamMigrateVmInfos);
    EXPECT_TRUE(hamMigrateVmInfos.empty());

    buffer.len = 0;
    HamMigrateVmInfoStorage::QueryHandler(HAM_MIGRATE_KEY_PREFIX, HAM_MIGRATE_KEY, buffer, &hamMigrateVmInfos);
    EXPECT_TRUE(hamMigrateVmInfos.empty());
}

TEST_F(TestHamMigrateVmInfoStorage, ToString)
{
    std::vector<HamMigrateVmInfo> hamMigrateVmInfos;
    HamMigrateVmInfo hamMigrateVmInfo;
    hamMigrateVmInfos.emplace_back(hamMigrateVmInfo);
    auto json = HamMigrateVmInfoStorage::ToString(hamMigrateVmInfos);
    EXPECT_FALSE(json.empty());
}

namespace {
HamMigrateVmInfo MakeStorageVmInfo(const std::string& nodeId, int pid, const std::string& dstNodeId, VmState vmState)
{
    HamMigrateVmInfo info{};
    info.nodeId = nodeId;
    info.pid = pid;
    info.dstNodeId = dstNodeId;
    info.uuid = "uuid-" + std::to_string(pid);
    info.borrowName = "ham_" + std::to_string(pid);
    info.vmState = vmState;
    info.vmOpState = VmOpState::PROCESS_TRACKING;
    return info;
}

uint32_t MockStorageQueryData(const std::string& keyPrefix, const std::string& key, void* ctx,
                              UbseStorageDealDataFunc func)
{
    std::vector<HamMigrateVmInfo> infos;
    infos.push_back(MakeStorageVmInfo("Node0", PID, "Node1", VmState::BORROWED_NOMIGRATE));
    HamMigrateVmInfoMessage message{};
    message.SetData(infos);
    if (message.Serialize() != VM_OK) {
        return VM_ERROR;
    }
    UbseByteBuffer buff{.data = message.SerializedData(), .len = message.SerializedDataSize(), .freeFunc = nullptr};
    if (func) {
        func(keyPrefix, key, buff, ctx);
    }
    return VM_OK;
}
} // namespace

TEST_F(TestHamMigrateVmInfoStorage, SetHamMigrateVmInfos_StoresAll)
{
    MOCKER(ubse::storage::UbseStoragePutData).stubs().will(returnValue(VM_OK));
    std::vector<HamMigrateVmInfo> infos;
    infos.push_back(MakeStorageVmInfo(NODE, PID, "Node1", VmState::BORROWED_NOMIGRATE));
    infos.push_back(MakeStorageVmInfo(NODE, PID + 1, "Node2", VmState::NOBORROW_NOMIGRATE));
    EXPECT_EQ(HamMigrateVmInfoStorage::SetHamMigrateVmInfos(infos), VM_OK);

    std::vector<HamMigrateVmInfo> queried;
    HamMigrateVmInfoStorage::GetHamMigrateVmInfos(NODE, queried);
    EXPECT_EQ(queried.size(), 2U);
    HamMigrateVmInfo single;
    EXPECT_EQ(HamMigrateVmInfoStorage::GetHamMigrateVmInfo(NODE, PID, single), VM_OK);
    EXPECT_EQ(single.uuid, "uuid-" + std::to_string(PID));
    EXPECT_EQ(single.vmState, VmState::BORROWED_NOMIGRATE);
    MOCKER(ubse::storage::UbseStoragePutData).reset();
}

TEST_F(TestHamMigrateVmInfoStorage, SetHamMigrateVmInfos_PutFailed)
{
    MOCKER(ubse::storage::UbseStoragePutData).stubs().will(returnValue(VM_ERROR));
    std::vector<HamMigrateVmInfo> infos;
    infos.push_back(MakeStorageVmInfo(NODE, PID, "Node1", VmState::BORROWED_NOMIGRATE));
    EXPECT_EQ(HamMigrateVmInfoStorage::SetHamMigrateVmInfos(infos), VM_ERROR);
    MOCKER(ubse::storage::UbseStoragePutData).reset();
}

TEST_F(TestHamMigrateVmInfoStorage, DelHamMigrateVmInfo_RemovesExisting)
{
    MOCKER(ubse::storage::UbseStoragePutData).stubs().will(returnValue(VM_OK));
    std::vector<HamMigrateVmInfo> infos;
    infos.push_back(MakeStorageVmInfo(NODE, PID, "Node1", VmState::BORROWED_NOMIGRATE));
    EXPECT_EQ(HamMigrateVmInfoStorage::SetHamMigrateVmInfos(infos), VM_OK);

    EXPECT_EQ(HamMigrateVmInfoStorage::DelHamMigrateVmInfo(NODE, PID), VM_OK);
    HamMigrateVmInfo queried;
    EXPECT_EQ(HamMigrateVmInfoStorage::GetHamMigrateVmInfo(NODE, PID, queried), VM_ERROR);
    std::vector<HamMigrateVmInfo> remaining;
    HamMigrateVmInfoStorage::GetHamMigrateVmInfos(NODE, remaining);
    EXPECT_TRUE(remaining.empty());
    MOCKER(ubse::storage::UbseStoragePutData).reset();
}

TEST_F(TestHamMigrateVmInfoStorage, GetHamMigrateVmInfosByDstNodeId_Filters)
{
    MOCKER(ubse::storage::UbseStoragePutData).stubs().will(returnValue(VM_OK));
    std::vector<HamMigrateVmInfo> infos;
    infos.push_back(MakeStorageVmInfo(NODE, PID, "DstA", VmState::BORROWED_NOMIGRATE));
    infos.push_back(MakeStorageVmInfo(NODE, PID + 1, "DstB", VmState::BORROWED_NOMIGRATE));
    EXPECT_EQ(HamMigrateVmInfoStorage::SetHamMigrateVmInfos(infos), VM_OK);

    std::vector<HamMigrateVmInfo> matched;
    HamMigrateVmInfoStorage::GetHamMigrateVmInfosByDstNodeId("DstA", matched);
    ASSERT_EQ(matched.size(), 1U);
    EXPECT_EQ(matched[0].pid, PID);
    EXPECT_EQ(matched[0].dstNodeId, "DstA");

    std::vector<HamMigrateVmInfo> none;
    HamMigrateVmInfoStorage::GetHamMigrateVmInfosByDstNodeId("DstC", none);
    EXPECT_TRUE(none.empty());
    MOCKER(ubse::storage::UbseStoragePutData).reset();
}

TEST_F(TestHamMigrateVmInfoStorage, GetAllHamMigrateVmInfos_Success)
{
    MOCKER(ubse::storage::UbseStorageQueryData).stubs().will(invoke(MockStorageQueryData));
    std::vector<HamMigrateVmInfo> infos;
    EXPECT_EQ(HamMigrateVmInfoStorage::GetAllHamMigrateVmInfos(infos), VM_OK);
    ASSERT_EQ(infos.size(), 1U);
    EXPECT_EQ(infos[0].nodeId, NODE);
    EXPECT_EQ(infos[0].pid, PID);
    EXPECT_EQ(HamMigrateVmInfoStorage::hamMigrateCache.size(), 1U);
    MOCKER(ubse::storage::UbseStorageQueryData).reset();
}

TEST_F(TestHamMigrateVmInfoStorage, GetAllHamMigrateVmInfos_QueryFailed)
{
    MOCKER(ubse::storage::UbseStorageQueryData).stubs().will(returnValue(VM_ERROR));
    std::vector<HamMigrateVmInfo> infos;
    EXPECT_EQ(HamMigrateVmInfoStorage::GetAllHamMigrateVmInfos(infos), VM_ERROR);
    MOCKER(ubse::storage::UbseStorageQueryData).reset();
}

TEST_F(TestHamMigrateVmInfoStorage, QueryHandler_ValidData)
{
    std::vector<HamMigrateVmInfo> infos;
    infos.push_back(MakeStorageVmInfo(NODE, PID, "Node1", VmState::BORROWED_NOMIGRATE));
    HamMigrateVmInfoMessage message{};
    message.SetData(infos);
    ASSERT_EQ(message.Serialize(), VM_OK);
    UbseByteBuffer buff{.data = message.SerializedData(), .len = message.SerializedDataSize(), .freeFunc = nullptr};

    std::vector<HamMigrateVmInfo> decoded;
    HamMigrateVmInfoStorage::QueryHandler(HAM_MIGRATE_KEY_PREFIX, HAM_MIGRATE_KEY, buff, &decoded);
    ASSERT_EQ(decoded.size(), 1U);
    EXPECT_EQ(decoded[0].nodeId, NODE);
    EXPECT_EQ(decoded[0].pid, PID);
    EXPECT_EQ(decoded[0].borrowName, "ham_" + std::to_string(PID));
}

TEST_F(TestHamMigrateVmInfoStorage, QueryHandler_InvalidArguments)
{
    std::vector<HamMigrateVmInfo> decoded;
    UbseByteBuffer emptyBuff{};
    HamMigrateVmInfoStorage::QueryHandler(HAM_MIGRATE_KEY_PREFIX, HAM_MIGRATE_KEY, emptyBuff, nullptr);
    HamMigrateVmInfoStorage::QueryHandler(HAM_MIGRATE_KEY_PREFIX, HAM_MIGRATE_KEY, emptyBuff, &decoded);
    EXPECT_TRUE(decoded.empty());
}

TEST_F(TestHamMigrateVmInfoStorage, ToString_EmptyAndNonEmpty)
{
    std::vector<HamMigrateVmInfo> empty;
    EXPECT_EQ(HamMigrateVmInfoStorage::ToString(empty), "[]");

    std::vector<HamMigrateVmInfo> infos;
    infos.push_back(MakeStorageVmInfo(NODE, PID, "Node1", VmState::BORROWED_NOMIGRATE));
    const auto text = HamMigrateVmInfoStorage::ToString(infos);
    EXPECT_NE(text.find(NODE), std::string::npos);
    EXPECT_NE(text.find(std::to_string(PID)), std::string::npos);
}
} // namespace ubse::ut::vm