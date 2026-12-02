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

#include "test_process_mem_pid_config_manager.h"

#include "mock/ubse/mock_control.h"

namespace ubse::ut::process_mem {
using namespace ::process_mem::manager;
using namespace ::process_mem::def;

void TestProcessMemPidConfigManager::SetUp()
{
    ubse::storage::MockResetStorageErrors();
    ubse::config::MockClearConfValues();
    ubse::log::MockClearLogs();
}

void TestProcessMemPidConfigManager::TearDown()
{
    ubse::storage::MockResetStorageErrors();
    ubse::config::MockClearConfValues();
    ubse::log::MockClearLogs();
}

TEST_F(TestProcessMemPidConfigManager, GetExactStartTimeInvalidPid)
{
    auto startTime = ProcessMemPidConfigManager::GetExactStartTime(-1);
    EXPECT_EQ(startTime, 0u);
}

TEST_F(TestProcessMemPidConfigManager, GetExactStartTimeNonExistentPid)
{
    auto startTime = ProcessMemPidConfigManager::GetExactStartTime(99999999);
    EXPECT_EQ(startTime, 0u);
}

TEST_F(TestProcessMemPidConfigManager, PersistProcMemConfigPidMode)
{
    ProcessMemNewConfigInfo config{};
    config.isPid = true;
    config.identifier = "1234";
    config.maxMemory = 1024000;
    config.remoteRatio = 0.5;
    config.startTime = 9999;

    auto ret = ProcessMemPidConfigManager::PersistProcMemConfig(config);
    EXPECT_EQ(ret, UBSE_OK);

    ProcessMemPidConfigManager::DeleteProcMemConfig(true, "1234");
}

TEST_F(TestProcessMemPidConfigManager, PersistProcMemConfigNameMode)
{
    ProcessMemNewConfigInfo config{};
    config.isPid = false;
    config.identifier = "myproc";
    config.maxMemory = 2048000;
    config.remoteRatio = 0.3;

    auto ret = ProcessMemPidConfigManager::PersistProcMemConfig(config);
    EXPECT_EQ(ret, UBSE_OK);

    ProcessMemPidConfigManager::DeleteProcMemConfig(false, "myproc");
}

TEST_F(TestProcessMemPidConfigManager, PersistProcMemConfigStoragePutError)
{
    ubse::storage::MockSetStoragePutError(UBSE_ERROR);

    ProcessMemNewConfigInfo config{};
    config.isPid = true;
    config.identifier = "4001";
    config.maxMemory = 1024000;

    auto ret = ProcessMemPidConfigManager::PersistProcMemConfig(config);
    EXPECT_EQ(ret, UBSE_ERROR);
}

TEST_F(TestProcessMemPidConfigManager, DeleteProcMemConfigNonExistent)
{
    EXPECT_NO_THROW(ProcessMemPidConfigManager::DeleteProcMemConfig(true, "99999999"));
}

TEST_F(TestProcessMemPidConfigManager, DeleteProcMemConfigStorageDeleteError)
{
    ubse::storage::MockSetStorageDeleteError(UBSE_ERROR);
    EXPECT_NO_THROW(ProcessMemPidConfigManager::DeleteProcMemConfig(true, "4002"));
}

TEST_F(TestProcessMemPidConfigManager, GetAllPersistedProcMemConfigsEmpty)
{
    std::vector<ProcessMemNewConfigInfo> configs;
    EXPECT_NO_THROW(ProcessMemPidConfigManager::GetAllPersistedProcMemConfigs(configs));
    EXPECT_TRUE(configs.empty());
}

TEST_F(TestProcessMemPidConfigManager, GetAllPersistedProcMemConfigsStorageListError)
{
    ubse::storage::MockSetStorageListError(UBSE_ERROR);

    std::vector<ProcessMemNewConfigInfo> configs;
    EXPECT_NO_THROW(ProcessMemPidConfigManager::GetAllPersistedProcMemConfigs(configs));
    EXPECT_TRUE(configs.empty());
}

TEST_F(TestProcessMemPidConfigManager, QueryProcMemConfigCallbackNullBuffer)
{
    UbseByteBuffer buff{};
    buff.data = nullptr;
    buff.len = 0;
    std::vector<ProcessMemNewConfigInfo> configs;
    EXPECT_NO_THROW(ProcessMemPidConfigManager::QueryProcMemConfigCallback("prefix", "key", buff, &configs));
    EXPECT_TRUE(configs.empty());
}

TEST_F(TestProcessMemPidConfigManager, QueryProcMemConfigCallbackValidBuffer)
{
    ProcessMemNewConfigInfo config{};
    config.isPid = true;
    config.identifier = "3333";
    config.maxMemory = 3072000;
    config.remoteRatio = 0.6;
    config.startTime = 3000;

    ubse::serial::UbseSerialization serializer;
    auto ret = config.Serialize(serializer);
    EXPECT_EQ(ret, UBSE_OK);

    UbseByteBuffer buff{};
    buff.data = serializer.GetBuffer();
    buff.len = serializer.GetLength();

    std::vector<ProcessMemNewConfigInfo> configs;
    EXPECT_NO_THROW(ProcessMemPidConfigManager::QueryProcMemConfigCallback("prefix", "3333", buff, &configs));
    ASSERT_EQ(configs.size(), 1u);
    EXPECT_TRUE(configs[0].isPid);
    EXPECT_EQ(configs[0].identifier, "3333");
    EXPECT_EQ(configs[0].maxMemory, 3072000u);
    EXPECT_DOUBLE_EQ(configs[0].remoteRatio, 0.6);
    EXPECT_EQ(configs[0].startTime, 3000u);
}

TEST_F(TestProcessMemPidConfigManager, QueryProcMemConfigCallbackInvalidData)
{
    UbseByteBuffer buff{};
    uint8_t badData = 0xFF;
    buff.data = &badData;
    buff.len = 1;

    std::vector<ProcessMemNewConfigInfo> configs;
    EXPECT_NO_THROW(ProcessMemPidConfigManager::QueryProcMemConfigCallback("prefix", "key", buff, &configs));
    EXPECT_TRUE(configs.empty());
}

TEST_F(TestProcessMemPidConfigManager, LoadUIntConfigKeyMissingFallsBackToDefaultWithWarnLog)
{
    // 键不在配置表中(含取值为空被框架丢弃): 回退默认值, 且插件日志有 config invalid 提示
    auto value = ProcessMemPidConfigManager::LoadUIntConfig("process_mem", "schedule_interval", 5, 1, 3600, "s");
    EXPECT_EQ(value, 5u);
    EXPECT_TRUE(ubse::log::MockHasLogContaining("config invalid: schedule_interval missing or invalid value"));
    EXPECT_TRUE(ubse::log::MockHasLogContaining("fallback to default 5s"));
}

TEST_F(TestProcessMemPidConfigManager, LoadUIntConfigNonNumericValueFallsBackToDefaultWithWarnLog)
{
    ubse::config::MockSetConfValues({{"process_mem", {{"schedule_interval", "abc"}, {"borrow.timeout", ""}}}});
    auto interval = ProcessMemPidConfigManager::LoadUIntConfig("process_mem", "schedule_interval", 5, 1, 3600, "s");
    auto timeout = ProcessMemPidConfigManager::LoadUIntConfig("process_mem", "borrow.timeout", 1000, 1, 1800000, "ms");
    EXPECT_EQ(interval, 5u);
    EXPECT_EQ(timeout, 1000u);
    EXPECT_TRUE(ubse::log::MockHasLogContaining("config invalid: borrow.timeout missing or invalid value"));
    EXPECT_TRUE(ubse::log::MockHasLogContaining("fallback to default 1000ms"));
}

TEST_F(TestProcessMemPidConfigManager, LoadUIntConfigOutOfRangeFallsBackToDefaultWithRangeLog)
{
    ubse::config::MockSetConfValues(
        {{"process_mem", {{"schedule_interval", "0"}}}, {"process_mem.oom", {{"collect_node_interval", "49"}}}});
    auto interval = ProcessMemPidConfigManager::LoadUIntConfig("process_mem", "schedule_interval", 5, 1, 3600, "s");
    auto fastPoll =
        ProcessMemPidConfigManager::LoadUIntConfig("process_mem.oom", "collect_node_interval", 200, 50, 60000, "ms");
    EXPECT_EQ(interval, 5u);
    EXPECT_EQ(fastPoll, 200u);
    EXPECT_TRUE(ubse::log::MockHasLogContaining(
        "config invalid: schedule_interval=0s out of range [1, 3600], fallback to default 5s"));
    EXPECT_TRUE(ubse::log::MockHasLogContaining(
        "config invalid: collect_node_interval=49ms out of range [50, 60000], fallback to default 200ms"));
}

TEST_F(TestProcessMemPidConfigManager, LoadUIntConfigValidValueAppliedWithoutWarnLog)
{
    ubse::config::MockSetConfValues(
        {{"process_mem", {{"schedule_interval", "30"}, {"pressing_free_threshold", "64"}}}});
    auto interval = ProcessMemPidConfigManager::LoadUIntConfig("process_mem", "schedule_interval", 5, 1, 3600, "s");
    auto threshold =
        ProcessMemPidConfigManager::LoadUIntConfig("process_mem", "pressing_free_threshold", 15, 1, 4096, "GB");
    EXPECT_EQ(interval, 30u);
    EXPECT_EQ(threshold, 64u);
    EXPECT_FALSE(ubse::log::MockHasLogContaining("config invalid"));
}

TEST_F(TestProcessMemPidConfigManager, LoadBoolConfigMissingOrInvalidFallsBackToDefaultWithWarnLog)
{
    EXPECT_TRUE(ProcessMemPidConfigManager::LoadBoolConfig("process_mem", "borrow.must_same_plane", true));
    ubse::config::MockSetConfValues({{"process_mem", {{"borrow.must_same_plane", "yes"}}}});
    EXPECT_FALSE(ProcessMemPidConfigManager::LoadBoolConfig("process_mem", "borrow.must_same_plane", false));
    EXPECT_TRUE(ubse::log::MockHasLogContaining("config invalid: borrow.must_same_plane missing or invalid value"));
    EXPECT_TRUE(ubse::log::MockHasLogContaining("fallback to default true"));
    EXPECT_TRUE(ubse::log::MockHasLogContaining("fallback to default false"));
}

TEST_F(TestProcessMemPidConfigManager, LoadBoolConfigValidValueAppliedWithoutWarnLog)
{
    ubse::config::MockSetConfValues({{"process_mem", {{"borrow.must_same_plane", "true"}}}});
    EXPECT_TRUE(ProcessMemPidConfigManager::LoadBoolConfig("process_mem", "borrow.must_same_plane", false));
    EXPECT_FALSE(ubse::log::MockHasLogContaining("config invalid"));
}

TEST_F(TestProcessMemPidConfigManager, LoadUIntConfigWrongSectionFallsBackToDefaultWithWarnLog)
{
    // 键存在但 section 不对: 视同键缺失(框架返回 section 不存在), 不会读到其它段的同名配置
    ubse::config::MockSetConfValues({{"process_mem", {{"observe_cycles", "100"}}}});
    auto value = ProcessMemPidConfigManager::LoadUIntConfig("process_mem.return", "observe_cycles", 300, 1, 4096, "");
    EXPECT_EQ(value, 300u);
    EXPECT_TRUE(ubse::log::MockHasLogContaining("config invalid: observe_cycles missing or invalid value"));
}

TEST_F(TestProcessMemPidConfigManager, LoadUIntConfigValueExceedsUint64FallsBackToDefaultWithoutThrow)
{
    // 数字串超出 uint64 范围: 框架按数值越界返回而不抛异常, 插件回退默认值
    ubse::config::MockSetConfValues({{"process_mem", {{"schedule_interval", "99999999999999999999999"}}}});
    uint64_t value = 0;
    EXPECT_NO_THROW(
        value = ProcessMemPidConfigManager::LoadUIntConfig("process_mem", "schedule_interval", 5, 1, 3600, "s"));
    EXPECT_EQ(value, 5u);
    EXPECT_TRUE(ubse::log::MockHasLogContaining("config invalid: schedule_interval missing or invalid value"));
}
} // namespace ubse::ut::process_mem
