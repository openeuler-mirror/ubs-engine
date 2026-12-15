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

#include "test_ubse_lcne_module.h"

#include <dlfcn.h>
#include <mockcpp/mokc.h>
#include <atomic>
#include <chrono>
#include <future>
#include <thread>
#include <vector>

#include "ubse_conf.h"
#include "ubse_conf_module.h"
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_lcne_module.h"
#include "ubse_mti_interface_default.h"
#include "ubse_net_util.h"
#include "ubse_smbios.h"
#include "ubse_str_util.h"
#include "adapter_plugins/mti/ubse_mti_def.h"
#include "adapter_plugins/mti/ubse_mti_eid_interface.h"
#include "adapter_plugins/mti/ubse_mti_interface.h"
#include "lcne/ubse_lcne_busInstance.h"
#include "lcne/ubse_lcne_fe_eid.h"
#include "lcne/ubse_lcne_host_info.h"
#include "lcne/ubse_lcne_node_info.h"
#include "lcne/ubse_lcne_urma_eid.h"
namespace ubse::mti {
using namespace ubse::context;
using namespace ubse::lcne;
using namespace ubse::config;
using namespace ubse::utils;
using namespace ubse::adapter_plugins::mti;
using namespace ubse::adapter_plugins::smbios;

using UvsSetTopoInfo = uint32_t (*)(void* topo, uint32_t topNum);

namespace {
std::atomic<uint32_t> g_lcneRefreshVersion{0};
std::atomic<int> g_activeLcneQueries{0};
std::atomic<int> g_maxConcurrentLcneQueries{0};
std::atomic<std::promise<void>*> g_lcneInitRetryEnteredPromise{nullptr};
std::atomic<bool> g_nextConcurrentSsuScenario{false};
std::atomic<int> g_closFeEidCallCount{0};

bool MockCheckSsuScenarioFromAtomic(UbseLcneModule*)
{
    return g_nextConcurrentSsuScenario.load(std::memory_order_acquire);
}

template <uint32_t Count>
UbseResult MockQueryClosIoDiesByCount(UbseLcneNodeInfo*, UbseLcneIODieInfoMap& ioMap)
{
    for (uint32_t i = 0; i < Count; ++i) {
        UbseLcneIODieInfo io{};
        io.guid = "guid_clos_" + std::to_string(i);
        io.primaryCna = "0x999" + std::to_string(i);
        io.chipType = UbseDevType::CPU;
        ioMap.emplace(UbseMtiIouInfo{"1", std::to_string(i), "0"}, io);
    }
    return UBSE_OK;
}

UbseResult MockClosGetComUrmaEidFailOnSecond(UbseLcneFeEid*, UbseMtiIouInfo& iouInfo, UbseMtiEidGroup& feInfo)
{
    if (g_closFeEidCallCount.fetch_add(1, std::memory_order_acq_rel) == 0) {
        feInfo.entityId = "entity_" + iouInfo.ubpuId;
        feInfo.primaryEid = "primary_" + iouInfo.ubpuId;
        feInfo.portEids["0"] = "port_" + iouInfo.ubpuId;
        return UBSE_OK;
    }
    return UBSE_ERROR_AGAIN;
}

UbseResult MockSsuGetAllComUrmaEidRefreshed(UbseLcneFeEid*, std::map<UbseMtiIouInfo, UbseMtiEidGroup>& eids)
{
    UbseMtiEidGroup group{};
    group.entityId = "4";
    group.primaryEid = "ssu_primary_refreshed";
    eids.emplace(UbseMtiIouInfo{"5", "0", "1"}, group);
    return UBSE_OK;
}

uint32_t MockSsuGetServerIdxRefreshed(UbseSmbios*, uint32_t& serverIdx)
{
    serverIdx = 4U;
    return UBSE_OK;
}

UbseResult MockGetLcneDataSignalAndFail(UbseLcneModule*, UbseLcneModule::ComUrmaSnapshot&)
{
    if (auto* entered = g_lcneInitRetryEnteredPromise.exchange(nullptr)) {
        entered->set_value();
    }
    return UBSE_ERROR;
}

UbseResult MockGetLcneDataMissingLocalNode(UbseLcneModule*, UbseLcneModule::ComUrmaSnapshot& data)
{
    data.bus.localNodeId = "1";
    data.bus.localSlotId = "slot_new";
    UbseMtiEidGroup group{};
    group.entityId = "entity_other";
    group.primaryEid = "primary_other";
    data.eids.emplace(UbseMtiIouInfo{"2", "0", "0"}, group);
    return UBSE_OK;
}

void UpdateMaxConcurrentQueries(int current)
{
    int prev = g_maxConcurrentLcneQueries.load(std::memory_order_relaxed);
    while (current > prev && !g_maxConcurrentLcneQueries.compare_exchange_weak(prev, current)) {}
}

UbseResult MockClosGetComUrmaEid(UbseLcneFeEid*, UbseMtiIouInfo& iouInfo, UbseMtiEidGroup& feInfo)
{
    feInfo.entityId = "entity_" + iouInfo.ubpuId;
    feInfo.primaryEid = "primary_" + iouInfo.ubpuId;
    feInfo.portEids["0"] = "port_" + iouInfo.ubpuId;
    return UBSE_OK;
}

template <bool Concurrent>
UbseResult MockQueryBusInstance(UbseLcneBusInstance*, UbseLcneBusInstanceInfo& bus)
{
    bus.localNodeId = "1";
    if constexpr (Concurrent) {
        const int active = g_activeLcneQueries.fetch_add(1, std::memory_order_acq_rel) + 1;
        UpdateMaxConcurrentQueries(active);
        const uint32_t ver = g_lcneRefreshVersion.fetch_add(1, std::memory_order_acq_rel) + 1;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        bus.localSlotId = std::to_string(ver);
        g_activeLcneQueries.fetch_sub(1, std::memory_order_acq_rel);
    } else {
        bus.localSlotId = "slot_new";
    }
    return UBSE_OK;
}

std::string RefreshVersion()
{
    return std::to_string(g_lcneRefreshVersion.load(std::memory_order_acquire));
}

template <bool Concurrent>
UbseResult MockQueryIoDie(UbseLcneNodeInfo*, UbseLcneIODieInfoMap& ioMap)
{
    const auto ver = RefreshVersion();
    UbseLcneIODieInfo io{};
    io.guid = Concurrent ? "ver_" + ver : "guid_new";
    io.primaryCna = Concurrent ? "cna_" + ver : "0x9999";
    io.chipType = UbseDevType::CPU;
    ioMap.emplace(UbseMtiIouInfo{"1", "0", "0"}, io);
    return UBSE_OK;
}

template <bool Concurrent>
UbseResult MockQueryHostInfo(UbseLcneHostInfo*, UbseLcneOSInfo& hostInfo)
{
    const auto eid = "ver_" + RefreshVersion();
    hostInfo.busInstanceEid = Concurrent ? eid : "bus_new";
    hostInfo.guid = Concurrent ? eid : "host_guid_new";
    hostInfo.logicEntityType = LogicEntityType::host;
    hostInfo.logicEntityStatus = LogicEntityStatus::online;
    return UBSE_OK;
}

template <bool Concurrent>
UbseResult MockGetUrmaEid(UbseLcneUrmaEid*, std::map<UbseMtiIouInfo, UbseMtiEidGroup>& eids)
{
    const auto ver = RefreshVersion();
    UbseMtiEidGroup group{};
    group.entityId = Concurrent ? "e0" : "entity_new";
    group.primaryEid = Concurrent ? "ver_" + ver : "primary_new";
    group.portEids["0"] = Concurrent ? "port_" + ver : "port_new";
    eids.emplace(UbseMtiIouInfo{"1", "0", "0"}, group);
    return UBSE_OK;
}

UbseResult MockRefreshGetUrmaEidMissingLocalNode(UbseLcneUrmaEid*, std::map<UbseMtiIouInfo, UbseMtiEidGroup>& eids)
{
    UbseMtiEidGroup group{};
    group.entityId = "entity_other";
    group.primaryEid = "primary_other";
    eids.emplace(UbseMtiIouInfo{"2", "0", "0"}, group);
    return UBSE_OK;
}

UbseResult MockSsuGetAllComUrmaEidByUrmaAdmin(UbseLcneFeEid*, std::map<UbseMtiIouInfo, UbseMtiEidGroup>& eids)
{
    UbseMtiEidGroup group{};
    group.entityId = "2";
    group.primaryEid = "ssu_primary_new";
    eids.emplace(UbseMtiIouInfo{"3", "1", "1"}, group);
    return UBSE_OK;
}

uint32_t MockSsuGetServerIdx(UbseSmbios*, uint32_t& serverIdx)
{
    serverIdx = 2U;
    return UBSE_OK;
}

void SeedLcneCache(UbseLcneModule& module, const std::string& tag)
{
    const bool cached = tag == "cached";
    const UbseMtiIouInfo key{"1", "0", "0"};
    module.ubseLcneBusInstanceInfo.localSlotId = "slot_" + tag;
    module.localBoardHostInfo = UbseLcneOSInfo{"bus_" + tag, cached ? "host_cached" : "host_guid_old",
                                               LogicEntityType::host, "h_" + tag, LogicEntityStatus::online};
    module.localBoardIOInfo[key].guid = cached ? "io_cached" : "guid_old";
    module.allSocketComEid[key].primaryEid = cached ? "eid_cached" : "primary_old";
    module.ubseNodeInfo_ = UbseMtiNodeInfo{"1", cached ? "node_eid_cached" : "eid_old"};
    module.ubseNodeInfos_ = {module.ubseNodeInfo_};
}

void AssertSeededCacheUnchanged(UbseLcneModule& module)
{
    EXPECT_EQ(module.GetCurSlotId(), "slot_cached");
    EXPECT_EQ(module.GetUbseLcneOSInfo().guid, "host_cached");
    EXPECT_EQ(module.GetLocalBoardIOInfo().at(UbseMtiIouInfo{"1", "0", "0"}).guid, "io_cached");
    EXPECT_EQ(module.GetMtiComEid().at(UbseMtiIouInfo{"1", "0", "0"}).primaryEid, "eid_cached");
    UbseMtiNodeInfo localNode{};
    std::vector<UbseMtiNodeInfo> allNodes;
    EXPECT_EQ(module.UbseGetLocalNodeInfo(localNode), UBSE_OK);
    EXPECT_EQ(module.UbseGetAllNodeInfos(allNodes), UBSE_OK);
    EXPECT_EQ(localNode.nodeId, "1");
    EXPECT_EQ(localNode.eid, "node_eid_cached");
    ASSERT_EQ(allNodes.size(), 1U);
    EXPECT_EQ(allNodes[0].eid, "node_eid_cached");
}

template <bool Concurrent = false>
void StubRefresh(decltype(&MockGetUrmaEid<Concurrent>) getEid = MockGetUrmaEid<Concurrent>)
{
    GlobalMockObject::verify();
    g_lcneRefreshVersion.store(0);
    g_activeLcneQueries.store(0);
    g_maxConcurrentLcneQueries.store(0);
    MOCKER_CPP(&UbseLcneTopology::RegHttpHandler).expects(never()).will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneTopology::Start).expects(never()).will(returnValue(UBSE_OK));
    if (getEid == nullptr) {
        MOCKER_CPP(&UbseLcneBusInstance::QueryBusinstance).stubs().will(returnValue(UBSE_ERROR));
        return;
    }
    MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
    MOCKER_CPP(&UbseLcneBusInstance::QueryBusinstance).stubs().will(invoke(MockQueryBusInstance<Concurrent>));
    MOCKER_CPP(&UbseLcneNodeInfo::QueryAllLcneIODieInfo).stubs().will(invoke(MockQueryIoDie<Concurrent>));
    MOCKER_CPP(&UbseLcneHostInfo::QueryLcneHostInfo).stubs().will(invoke(MockQueryHostInfo<Concurrent>));
    MOCKER_CPP(&UbseLcneUrmaEid::GetUrmaEid).stubs().will(invoke(getEid));
}
} // namespace

void TestUbseLcneModule::SetUp()
{
    g_globalStop.store(false);
    g_lcneRefreshVersion.store(0);
    g_activeLcneQueries.store(0);
    g_maxConcurrentLcneQueries.store(0);
    g_lcneInitRetryEnteredPromise = nullptr;
    g_nextConcurrentSsuScenario.store(false);
    g_closFeEidCallCount.store(0);
    Test::SetUp();
}

void TestUbseLcneModule::TearDown()
{
    g_globalStop.store(false);
    g_lcneInitRetryEnteredPromise = nullptr;
    g_nextConcurrentSsuScenario.store(false);
    g_closFeEidCallCount.store(0);
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestUbseLcneModule, TestUbseGetLocalNodeInfo)
{
    UbseLcneModule module;
    UbseMtiNodeInfo ubseNodeInfo;

    UbseResult ret = module.UbseGetLocalNodeInfo(ubseNodeInfo);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseLcneModule, UbseGetAllNodeInfos)
{
    UbseLcneModule module;
    std::vector<UbseMtiNodeInfo> ubseNodeInfos;

    UbseResult ret = module.UbseGetAllNodeInfos(ubseNodeInfos);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseLcneModule, UbseGetDevTopology)
{
    UbseLcneModule module;
    UbseDevTopology devTopology;

    UbseResult ret = module.UbseGetDevTopology(devTopology);
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseLcneModule, BuildNodeComInfo_DeduplicatesDuplicateSlots)
{
    MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
    UbseLcneModule::ComUrmaSnapshot data{};
    data.bus.localNodeId = "1";
    for (const auto& slot : {"1", "2"}) {
        data.eids.emplace(UbseMtiIouInfo{slot, "0", "0"}, UbseMtiEidGroup{});
        data.eids.emplace(UbseMtiIouInfo{slot, "1", "0"}, UbseMtiEidGroup{});
    }

    EXPECT_EQ(UbseLcneModule::BuildNodeComInfo(data), UBSE_OK);
    ASSERT_EQ(data.nodes.size(), 2U);
    EXPECT_EQ(data.localNode.nodeId, "1");
    EXPECT_EQ(data.nodes[0].nodeId, "1");
    EXPECT_EQ(data.nodes[1].nodeId, "2");
}

TEST_F(TestUbseLcneModule, GetMtiComEid)
{
    UbseLcneModule module;
    UbseMtiIouInfo devName{"1", "1", ""};
    adapter_plugins::mti::UbseMtiEidGroup info;
    info.primaryEid = "1234:5678:8765:4321:1234:5678:8765:4321";
    std::string urmaEid = "1234:5678:8765:4321:1234:5678:8765:4325";
    info.portEids.emplace("2", urmaEid);
    module.allSocketComEid.emplace(devName, info);

    auto ret = module.GetMtiComEid();
    EXPECT_EQ(ret.size(), 1);
    EXPECT_EQ(ret.at(devName).primaryEid, "1234:5678:8765:4321:1234:5678:8765:4321");
    EXPECT_EQ(ret.at(devName).portEids.at("2"), "1234:5678:8765:4321:1234:5678:8765:4325");
}

TEST_F(TestUbseLcneModule, GetLocalBoardIOInfo)
{
    UbseLcneModule module;
    UbseMtiIouInfo devName{"1", "1", ""};
    UbseLcneIODieInfo info;
    info.guid = "01-0101-0-1-0101-0101-010101-0101010101";
    info.primaryCna = "0x0085a7";
    info.chipType = UbseDevType::CPU;
    module.localBoardIOInfo.emplace(devName, info);

    auto ret = module.GetLocalBoardIOInfo();
    EXPECT_EQ(ret.size(), 1);
    EXPECT_EQ(ret.at(devName).guid, "01-0101-0-1-0101-0101-010101-0101010101");
    EXPECT_EQ(ret.at(devName).primaryCna, "0x0085a7");
    EXPECT_EQ(ret.at(devName).chipType, UbseDevType::CPU);
}

TEST_F(TestUbseLcneModule, GetLcneData)
{
    UbseLcneModule module;
    {
        SCOPED_TRACE("success");
        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
        MOCKER_CPP(&UbseLcneTopology::RegHttpHandler).expects(once()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneTopology::Start).expects(once()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneBusInstance::QueryBusinstance).expects(once()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneNodeInfo::QueryAllLcneIODieInfo).expects(once()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneHostInfo::QueryLcneHostInfo).expects(once()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneUrmaEid::GetUrmaEid).expects(once()).will(returnValue(UBSE_OK));

        UbseLcneModule::ComUrmaSnapshot data{};
        EXPECT_EQ(module.GetLcneData(data), UBSE_OK);
        GlobalMockObject::verify();
    }
    {
        SCOPED_TRACE("RegHttpHandler fails");
        MOCKER_CPP(&UbseLcneTopology::RegHttpHandler).expects(once()).will(returnValue(UBSE_ERROR_INVAL));
        MOCKER_CPP(&UbseLcneTopology::Start).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneBusInstance::QueryBusinstance).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneNodeInfo::QueryAllLcneIODieInfo).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneHostInfo::QueryLcneHostInfo).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneUrmaEid::GetUrmaEid).expects(never()).will(returnValue(UBSE_OK));

        UbseLcneModule::ComUrmaSnapshot data{};
        EXPECT_EQ(module.GetLcneData(data), UBSE_ERROR_INVAL);
        GlobalMockObject::verify();
    }
    {
        SCOPED_TRACE("topology Start fails");
        MOCKER_CPP(&UbseLcneTopology::RegHttpHandler).expects(once()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneTopology::Start).expects(once()).will(returnValue(UBSE_ERROR_AGAIN));
        MOCKER_CPP(&UbseLcneBusInstance::QueryBusinstance).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneNodeInfo::QueryAllLcneIODieInfo).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneHostInfo::QueryLcneHostInfo).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneUrmaEid::GetUrmaEid).expects(never()).will(returnValue(UBSE_OK));

        UbseLcneModule::ComUrmaSnapshot data{};
        EXPECT_EQ(module.GetLcneData(data), UBSE_ERROR_AGAIN);
        GlobalMockObject::verify();
    }
    {
        SCOPED_TRACE("QueryBusinstance fails");
        MOCKER_CPP(&UbseLcneTopology::RegHttpHandler).expects(once()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneTopology::Start).expects(once()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneBusInstance::QueryBusinstance).expects(once()).will(returnValue(UBSE_ERROR_IO));
        MOCKER_CPP(&UbseLcneNodeInfo::QueryAllLcneIODieInfo).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneHostInfo::QueryLcneHostInfo).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneUrmaEid::GetUrmaEid).expects(never()).will(returnValue(UBSE_OK));

        UbseLcneModule::ComUrmaSnapshot data{};
        EXPECT_EQ(module.GetLcneData(data), UBSE_ERROR_IO);
        GlobalMockObject::verify();
    }
    {
        SCOPED_TRACE("QueryAllLcneIODieInfo fails");
        MOCKER_CPP(&UbseLcneTopology::RegHttpHandler).expects(once()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneTopology::Start).expects(once()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneBusInstance::QueryBusinstance).expects(once()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneNodeInfo::QueryAllLcneIODieInfo).expects(once()).will(returnValue(UBSE_ERROR_NOMEM));
        MOCKER_CPP(&UbseLcneHostInfo::QueryLcneHostInfo).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneUrmaEid::GetUrmaEid).expects(never()).will(returnValue(UBSE_OK));

        UbseLcneModule::ComUrmaSnapshot data{};
        EXPECT_EQ(module.GetLcneData(data), UBSE_ERROR_NOMEM);
        GlobalMockObject::verify();
    }
    {
        SCOPED_TRACE("QueryLcneHostInfo fails");
        MOCKER_CPP(&UbseLcneTopology::RegHttpHandler).expects(once()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneTopology::Start).expects(once()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneBusInstance::QueryBusinstance).expects(once()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneNodeInfo::QueryAllLcneIODieInfo).expects(once()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneHostInfo::QueryLcneHostInfo).expects(once()).will(returnValue(UBSE_ERROR_CONF_INVALID));
        MOCKER_CPP(&UbseLcneUrmaEid::GetUrmaEid).expects(never()).will(returnValue(UBSE_OK));

        UbseLcneModule::ComUrmaSnapshot data{};
        EXPECT_EQ(module.GetLcneData(data), UBSE_ERROR_CONF_INVALID);
    }
}

TEST_F(TestUbseLcneModule, GetUbseLcneOSInfo)
{
    UbseLcneModule module;
    UbseLcneOSInfo info{"1", "2", LogicEntityType::host, "3", LogicEntityStatus::online};
    module.localBoardHostInfo = info;

    auto ret = module.GetUbseLcneOSInfo();
    EXPECT_EQ(ret.busInstanceEid, "1");
    EXPECT_EQ(ret.guid, "2");
    EXPECT_EQ(ret.logicEntityStatus, LogicEntityStatus::online);
}

TEST_F(TestUbseLcneModule, GetLcneConf)
{
    UbseLcneModule module;
    std::shared_ptr<UbseConfModule> Conf = std::make_shared<UbseConfModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseConfModule>).stubs().will(returnValue(Conf));
    MOCKER_CPP(&UbseConfModule::GetConf<std::string>).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(module.GetLcneConf(), UBSE_OK);
}

TEST_F(TestUbseLcneModule, GetLcneConf_ConfigFailed)
{
    UbseLcneModule module;
    EXPECT_EQ(module.GetLcneConf(), UBSE_ERROR_MODULE_LOAD_FAILED);

    std::shared_ptr<UbseConfModule> Conf = std::make_shared<UbseConfModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseConfModule>).stubs().will(returnValue(Conf));
    MOCKER_CPP(&UbseConfModule::GetConf<std::string>).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(module.GetLcneConf(), UBSE_OK);
}

TEST_F(TestUbseLcneModule, GetLcneConf_ConvertFailed2)
{
    UbseLcneModule module;
    std::shared_ptr<UbseConfModule> Conf = std::make_shared<UbseConfModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseConfModule>).stubs().will(returnValue(Conf));
    MOCKER_CPP(&UbseConfModule::GetConf<std::string>).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneModule::ConvertPortConfStrToInt).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(module.GetLcneConf(), UBSE_OK);
}

TEST_F(TestUbseLcneModule, ConvertPortConfStrToInt_Success)
{
    UbseLcneModule module;
    std::string s = "34256";
    int port;
    EXPECT_EQ(module.ConvertPortConfStrToInt(s, port), UBSE_OK);
    EXPECT_EQ(port, 34256);
}

TEST_F(TestUbseLcneModule, ConvertPortConfStrToInt_Failed)
{
    UbseLcneModule module;
    std::string s = "abc";
    int port;
    EXPECT_EQ(module.ConvertPortConfStrToInt(s, port), UBSE_ERROR);
}

TEST_F(TestUbseLcneModule, ConvertPortConfStrToInt_OutRange)
{
    UbseLcneModule module;
    std::string s = "123";
    int port;
    EXPECT_EQ(module.ConvertPortConfStrToInt(s, port), UBSE_ERROR);
}

TEST_F(TestUbseLcneModule, GetLcneConf_ConvertFailed)
{
    UbseLcneModule module;
    std::shared_ptr<UbseConfModule> Conf = std::make_shared<UbseConfModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseConfModule>).stubs().will(returnValue(Conf));
    MOCKER_CPP(&UbseConfModule::GetConf<std::string>).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneModule::ConvertPortConfStrToInt).stubs().will(returnValue(UBSE_ERROR));
    EXPECT_EQ(module.GetLcneConf(), UBSE_OK);
}

TEST_F(TestUbseLcneModule, UnInitialize)
{
    UbseLcneModule module;
    module.UnInitialize();
}

TEST_F(TestUbseLcneModule, Start)
{
    UbseLcneModule module;
    EXPECT_EQ(module.Start(), UBSE_OK);
}

TEST_F(TestUbseLcneModule, Stop)
{
    UbseLcneModule module;
    module.Stop();
}

TEST_F(TestUbseLcneModule, Initialize_Success)
{
    UbseLcneModule module;
    MOCKER_CPP(&UbseLcneModule::GetLcneConf).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneModule::GetLcneData).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneModule::BuildNodeComInfo).stubs().will(returnValue(UBSE_OK));
    UbseResult ret = module.Initialize();
    EXPECT_EQ(ret, UBSE_OK);
}

TEST_F(TestUbseLcneModule, Initialize_FillNodeComInfoFailed)
{
    UbseLcneModule module;
    MOCKER_CPP(&UbseLcneModule::GetLcneConf).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneModule::GetLcneData).stubs().will(returnValue(UBSE_ERROR)).then(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneModule::BuildNodeComInfo).stubs().will(returnValue(UBSE_ERROR_INVAL));
    MOCKER_CPP(WaitRetryOrStop).stubs().will(returnValue(false));
    UbseResult ret = module.Initialize();
    EXPECT_EQ(ret, UBSE_ERROR_INVAL);
}

TEST_F(TestUbseLcneModule, Initialize_GetLcneConfFailed)
{
    UbseLcneModule module;
    MOCKER_CPP(&UbseLcneModule::GetLcneConf).stubs().will(returnValue(UBSE_ERROR_MODULE_LOAD_FAILED));
    UbseResult ret = module.Initialize();
    EXPECT_EQ(ret, UBSE_ERROR_MODULE_LOAD_FAILED);
}

TEST_F(TestUbseLcneModule, Initialize_StopDuringRetryDoesNotPublish)
{
    {
        SCOPED_TRACE("stop during retry");
        UbseLcneModule module;
        SeedLcneCache(module, "cached");
        std::promise<void> enteredPromise;
        auto enteredFuture = enteredPromise.get_future();
        g_lcneInitRetryEnteredPromise = &enteredPromise;

        MOCKER_CPP(&UbseLcneModule::GetLcneConf).stubs().will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneModule::CheckSsuScenario).stubs().will(returnValue(false));
        MOCKER_CPP(&UbseLcneModule::GetLcneData).stubs().will(invoke(MockGetLcneDataSignalAndFail));
        MOCKER_CPP(&UbseLcneModule::BuildNodeComInfo).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneModule::PublishComUrmaInfo).expects(never()).will(ignoreReturnValue());
        MOCKER_CPP(&UbseLcneModule::UpdateClusterIpListAndLocalIp).expects(never()).will(ignoreReturnValue());

        UbseResult ret = UBSE_OK;
        std::thread worker([&]() { ret = module.Initialize(); });
        struct WorkerStopGuard {
            std::thread& t;
            ~WorkerStopGuard()
            {
                if (t.joinable()) {
                    RequestStopAndNotify(g_globalStop);
                    t.join();
                }
            }
        } guard{worker};

        ASSERT_EQ(enteredFuture.wait_for(std::chrono::seconds(5)), std::future_status::ready);
        std::this_thread::sleep_for(std::chrono::milliseconds(30));

        const auto stopBegin = std::chrono::steady_clock::now();
        RequestStopAndNotify(g_globalStop);
        worker.join();
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - stopBegin);

        EXPECT_EQ(ret, UBSE_ERROR);
        EXPECT_LT(elapsed.count(), 500);
        AssertSeededCacheUnchanged(module);
        GlobalMockObject::verify();
    }
    {
        SCOPED_TRACE("pre-set global stop");
        RequestStopAndNotify(g_globalStop);
        UbseLcneModule module;
        SeedLcneCache(module, "cached");

        MOCKER_CPP(&UbseLcneModule::GetLcneConf).stubs().will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneModule::CheckSsuScenario).stubs().will(returnValue(false));
        MOCKER_CPP(&UbseLcneModule::GetLcneData).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneModule::BuildNodeComInfo).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneModule::PublishComUrmaInfo).expects(never()).will(ignoreReturnValue());
        MOCKER_CPP(&UbseLcneModule::UpdateClusterIpListAndLocalIp).expects(never()).will(ignoreReturnValue());

        EXPECT_EQ(module.Initialize(), UBSE_ERROR);
        AssertSeededCacheUnchanged(module);
    }
}

TEST_F(TestUbseLcneModule, Initialize_MissingLocalNodeDoesNotPublish)
{
    UbseLcneModule module;
    SeedLcneCache(module, "cached");

    MOCKER_CPP(&UbseLcneModule::GetLcneConf).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneModule::CheckSsuScenario).stubs().will(returnValue(false));
    MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
    MOCKER_CPP(&UbseLcneModule::GetLcneData).expects(once()).will(invoke(MockGetLcneDataMissingLocalNode));
    MOCKER_CPP(&UbseLcneModule::PublishComUrmaInfo).expects(never()).will(ignoreReturnValue());
    MOCKER_CPP(&UbseLcneModule::UpdateClusterIpListAndLocalIp).expects(never()).will(ignoreReturnValue());

    EXPECT_EQ(module.Initialize(), UBSE_ERROR);
    AssertSeededCacheUnchanged(module);
}

TEST_F(TestUbseLcneModule, FillNodeComInfo_Success)
{
    MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
    UbseLcneModule::ComUrmaSnapshot data{};
    std::string localNodeId = "1";
    data.bus.localNodeId = localNodeId;
    data.eids.emplace(UbseMtiIouInfo{"1", "2", ""}, adapter_plugins::mti::UbseMtiEidGroup{});

    std::string expectedEid = "0000:0001:0000:0000:0000:0000:0000:0000";
    MOCKER_CPP(&utils::GenerateUrmaDevEid).stubs().with(any(), any(), any(), any()).will(returnValue(expectedEid));

    UbseResult ret = UbseLcneModule::BuildNodeComInfo(data);
    EXPECT_EQ(ret, UBSE_OK);

    EXPECT_EQ(data.localNode.nodeId, localNodeId);
    EXPECT_EQ(data.localNode.eid, expectedEid);
    ASSERT_EQ(data.nodes.size(), 1U);
    EXPECT_EQ(data.nodes.front().nodeId, localNodeId);
    EXPECT_EQ(data.nodes.front().eid, expectedEid);
}

TEST_F(TestUbseLcneModule, UpdateClusterIpListAndLocalIp_ConfigEmpty)
{
    UbseLcneModule module;
    auto confModule = std::make_shared<UbseConfModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseConfModule>).stubs().will(returnValue(confModule));
    MOCKER_CPP(&UbseConfModule::GetConf<std::string>).stubs().will(returnValue(UBSE_OK));
    module.UpdateClusterIpListAndLocalIp();
    EXPECT_EQ(module.clusterIpList.size(), 0);
    EXPECT_TRUE(module.localIp.empty());
}

TEST_F(TestUbseLcneModule, UpdateClusterIpListAndLocalIp_ParseIpRange)
{
    UbseLcneModule module;
    auto confModule = std::make_shared<UbseConfModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseConfModule>).stubs().will(returnValue(confModule));
    std::string section = "ubse.rpc";
    std::string configKey = "cluster.ipList";
    std::string configVal = "192.168.1.1-192.168.1.3,10.0.0.1";
    MOCKER_CPP(&UbseConfModule::GetConf<std::string>)
        .stubs()
        .with(eq(section), eq(configKey), outBound(configVal))
        .will(returnValue(UBSE_OK));

    MOCKER_CPP(&UbseNetUtil::ValidIpv4Addr).stubs().will(returnValue(true));
    std::vector<std::string> localIps;
    localIps.push_back("192.168.1.2");
    MOCKER_CPP(&UbseNetUtil::GetIpInfo).stubs().with(outBound(localIps)).will(returnValue(UBSE_OK));
    module.UpdateClusterIpListAndLocalIp();
    EXPECT_EQ(module.clusterIpList.size(), 4);
    EXPECT_EQ(module.clusterIpList[0], "10.0.0.1");
    EXPECT_EQ(module.localIp, "192.168.1.2");
}

TEST_F(TestUbseLcneModule, UpdateClusterIpListAndLocalIp_InvalidIp)
{
    UbseLcneModule module;
    auto confModule = std::make_shared<UbseConfModule>();
    std::string section = "ubse.rpc";
    std::string configKey = "cluster.ipList";
    std::string configVal = "invalid-ip";
    MOCKER_CPP(&UbseConfModule::GetConf<std::string>)
        .stubs()
        .with(eq(section), eq(configKey), outBound(configVal))
        .will(returnValue(UBSE_OK));

    MOCKER_CPP(&UbseNetUtil::ValidIpv4Addr).stubs().will(returnValue(false));
    MOCKER_CPP(&UbseNetUtil::ValidIpv6Addr).stubs().will(returnValue(false));
    module.UpdateClusterIpListAndLocalIp();
    EXPECT_TRUE(module.clusterIpList.empty());
}

TEST_F(TestUbseLcneModule, UpdateClusterIpListAndLocalIp_LocalIpNotFound)
{
    UbseLcneModule module;
    auto confModule = std::make_shared<UbseConfModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseConfModule>).stubs().will(returnValue(confModule));
    std::string section = "ubse.rpc";
    std::string configKey = "cluster.ipList";
    std::string configVal = "192.168.1.1";
    MOCKER_CPP(&UbseConfModule::GetConf<std::string>)
        .stubs()
        .with(eq(section), eq(configKey), outBound(configVal))
        .will(returnValue(UBSE_OK));

    MOCKER(&UbseNetUtil::ValidIpv4Addr).stubs().will(returnValue(true));
    std::vector<std::string> localIps;
    localIps.push_back("192.168.1.2");
    MOCKER_CPP(&UbseNetUtil::GetIpInfo).stubs().with(outBound(localIps)).will(returnValue(UBSE_OK));
    module.UpdateClusterIpListAndLocalIp();
    EXPECT_TRUE(module.GetClusterLocalIp().empty());
    EXPECT_TRUE(module.GetClusterIpList().empty());

    module.localIp = "10.0.0.2";
    module.clusterIpList = {"10.0.0.1", "10.0.0.2"};
    module.UpdateClusterIpListAndLocalIp();
    EXPECT_EQ(module.GetClusterLocalIp(), "10.0.0.2");
    EXPECT_EQ(module.GetClusterIpList(), (std::vector<std::string>{"10.0.0.1", "10.0.0.2"}));
}

// ==================== ssu 场景判断测试 ====================

// 未 Initialize 时默认非ssu 场景
TEST_F(TestUbseLcneModule, IsSsuScenario_DefaultFalse)
{
    UbseLcneModule module;
    EXPECT_FALSE(module.IsSsuScenario());
}

// 非 CLOS 组网：即使配置了 ssu_plugin，也非ssu 场景
TEST_F(TestUbseLcneModule, CheckSsuScenario_NotClosType)
{
    MOCKER_CPP(&adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(false));
    MOCKER_CPP(&ubse::config::UbseGetStr).stubs().will(returnValue(UBSE_OK));
    UbseLcneModule module;
    EXPECT_FALSE(module.CheckSsuScenario());
}

// CLOS 组网但 admission 未配置 ssu_plugin：非ssu 场景
TEST_F(TestUbseLcneModule, CheckSsuScenario_NotConfigured)
{
    MOCKER_CPP(&adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(true));
    MOCKER_CPP(&ubse::config::UbseGetStr).stubs().will(returnValue(UBSE_ERROR));
    UbseLcneModule module;
    EXPECT_FALSE(module.CheckSsuScenario());
}

// CLOS 组网，配置了 ssu_plugin 但动态库不存在（UT 环境 /usr/lib64/ubse_plugin/libssu_plugin.so 不存在）：非ssu 场景
TEST_F(TestUbseLcneModule, CheckSsuScenario_SoNotExist)
{
    MOCKER_CPP(&adapter_plugins::smbios::UbseSmbios::IsClosType).stubs().will(returnValue(true));
    MOCKER_CPP(&ubse::config::UbseGetStr).stubs().will(returnValue(UBSE_OK));
    UbseLcneModule module;
    EXPECT_FALSE(module.CheckSsuScenario());
}

// ssu 场景下 Initialize 走 urma_admin 路径（GetLocalUrmaEidByUrmaAdmin），不走 GetLcneData
TEST_F(TestUbseLcneModule, Initialize_Ssu)
{
    UbseLcneModule module;
    MOCKER_CPP(&UbseLcneModule::GetLcneConf).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneModule::CheckSsuScenario).stubs().will(returnValue(true));
    MOCKER_CPP(&UbseLcneModule::GetLocalUrmaEidByUrmaAdmin).expects(once()).will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneModule::GetLcneData).expects(never()).will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneModule::BuildNodeComInfo).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(UBSE_OK, module.Initialize());
    EXPECT_TRUE(module.IsSsuScenario());
}

TEST_F(TestUbseLcneModule, GetComUrmaEid_ClosRequiresTwoIous)
{
    for (uint32_t count : {0U, 1U, 2U, 4U}) {
        GlobalMockObject::verify();
        SCOPED_TRACE(count);
        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));

        UbseLcneModule::ComUrmaSnapshot data{};
        data.bus.localSlotId = "1";
        for (uint32_t i = 0; i < count; ++i) {
            data.ioInfo.emplace(UbseMtiIouInfo{"1", std::to_string(i), "0"}, UbseLcneIODieInfo{});
        }
        if (count != NO_2) {
            MOCKER_CPP(&UbseLcneFeEid::GetComUrmaEidClos).expects(never()).will(invoke(MockClosGetComUrmaEid));
            EXPECT_EQ(UbseLcneModule::GetComUrmaEid(data), UBSE_ERROR);
            EXPECT_TRUE(data.eids.empty());
            continue;
        }
        MOCKER_CPP(&UbseLcneFeEid::GetComUrmaEidClos).expects(exactly(2)).will(invoke(MockClosGetComUrmaEid));
        EXPECT_EQ(UbseLcneModule::GetComUrmaEid(data), UBSE_OK);
        ASSERT_EQ(data.eids.size(), NO_2);
        for (uint32_t i = 0; i < NO_2; ++i) {
            EXPECT_EQ(data.eids.at(UbseMtiIouInfo{"1", std::to_string(i), "0"}).primaryEid,
                      "primary_" + std::to_string(i));
        }
    }

    // RefreshComUrmaInfo in CLOS must also reject 0/1/4 IOUs without querying FE EIDs or replacing published cache.
    struct ClosInvalidCase {
        uint32_t count;
        UbseResult (*queryIoDies)(UbseLcneNodeInfo*, UbseLcneIODieInfoMap&);
    };
    const ClosInvalidCase invalidCases[] = {
        {0U, MockQueryClosIoDiesByCount<0U>},
        {1U, MockQueryClosIoDiesByCount<1U>},
        {4U, MockQueryClosIoDiesByCount<4U>},
    };
    for (const auto& invalidCase : invalidCases) {
        GlobalMockObject::verify();
        SCOPED_TRACE("refresh_clos_count_" + std::to_string(invalidCase.count));
        UbseLcneModule module;
        SeedLcneCache(module, "cached");
        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
        MOCKER_CPP(&UbseLcneBusInstance::QueryBusinstance).stubs().will(invoke(MockQueryBusInstance<false>));
        MOCKER_CPP(&UbseLcneNodeInfo::QueryAllLcneIODieInfo).stubs().will(invoke(invalidCase.queryIoDies));
        MOCKER_CPP(&UbseLcneHostInfo::QueryLcneHostInfo).stubs().will(invoke(MockQueryHostInfo<false>));
        MOCKER_CPP(&UbseLcneFeEid::GetComUrmaEidClos).expects(never()).will(invoke(MockClosGetComUrmaEid));

        EXPECT_EQ(module.RefreshComUrmaInfo(), UBSE_ERROR);
        AssertSeededCacheUnchanged(module);
    }
}

TEST_F(TestUbseLcneModule, RefreshComUrmaInfo_PublishesWithoutTopologySideEffectsAndPreservesCacheOnFailure)
{
    {
        SCOPED_TRACE("publish");
        UbseLcneModule module;
        SeedLcneCache(module, "old");
        StubRefresh();

        EXPECT_EQ(module.RefreshComUrmaInfo(), UBSE_OK);
        EXPECT_EQ(module.GetCurSlotId(), "slot_new");
        EXPECT_EQ(module.GetUbseLcneOSInfo().guid, "host_guid_new");
        EXPECT_EQ(module.GetUbseLcneOSInfo().busInstanceEid, "bus_new");

        const auto ioMap = module.GetLocalBoardIOInfo();
        ASSERT_EQ(ioMap.size(), 1U);
        EXPECT_EQ(ioMap.at(UbseMtiIouInfo{"1", "0", "0"}).guid, "guid_new");

        const auto eidMap = module.GetMtiComEid();
        ASSERT_EQ(eidMap.size(), 1U);
        EXPECT_EQ(eidMap.at(UbseMtiIouInfo{"1", "0", "0"}).primaryEid, "primary_new");

        std::map<UbseMtiIouInfo, UbseMtiEidGroup> topoEids;
        std::map<UbseMtiIouInfo, UbseLcneIODieInfo> topoIos;
        module.GetCpuTopoInputs(topoEids, topoIos);
        ASSERT_EQ(topoEids.size(), 1U);
        ASSERT_EQ(topoIos.size(), 1U);
        EXPECT_EQ(topoEids.at(UbseMtiIouInfo{"1", "0", "0"}).primaryEid, "primary_new");
        EXPECT_EQ(topoIos.at(UbseMtiIouInfo{"1", "0", "0"}).guid, "guid_new");

        UbseMtiNodeInfo localNode{};
        std::vector<UbseMtiNodeInfo> allNodes;
        EXPECT_EQ(module.UbseGetLocalNodeInfo(localNode), UBSE_OK);
        EXPECT_EQ(module.UbseGetAllNodeInfos(allNodes), UBSE_OK);
        EXPECT_EQ(localNode.nodeId, "1");
        EXPECT_EQ(localNode.eid, utils::GenerateUrmaDevEid(0, 1, 0, 0));
        ASSERT_EQ(allNodes.size(), 1U);
        EXPECT_EQ(allNodes[0].nodeId, "1");
    }
    GlobalMockObject::verify();
    g_globalStop.store(false);
    g_lcneRefreshVersion.store(0);
    g_activeLcneQueries.store(0);
    g_maxConcurrentLcneQueries.store(0);

    UbseLcneModule module;
    SeedLcneCache(module, "cached");

    {
        SCOPED_TRACE("query failure");
        StubRefresh(nullptr);
        EXPECT_EQ(module.RefreshComUrmaInfo(), UBSE_ERROR);
        AssertSeededCacheUnchanged(module);
    }
    {
        SCOPED_TRACE("build failure");
        StubRefresh();
        MOCKER_CPP(&UbseLcneModule::BuildNodeComInfo).stubs().will(returnValue(UBSE_ERROR));
        EXPECT_EQ(module.RefreshComUrmaInfo(), UBSE_ERROR);
        AssertSeededCacheUnchanged(module);
    }
    {
        SCOPED_TRACE("missing local node");
        StubRefresh(MockRefreshGetUrmaEidMissingLocalNode);
        EXPECT_EQ(module.RefreshComUrmaInfo(), UBSE_ERROR);
        AssertSeededCacheUnchanged(module);
    }
}

TEST_F(TestUbseLcneModule, RefreshComUrmaInfo_SsuUsesUrmaAdminAndPreservesCacheOnFailure)
{
    UbseLcneModule module;
    SeedLcneCache(module, "old");
    module.ubseLcneBusInstanceInfo.localNodeId = "node_old";
    module.isSsuScenario_.store(true, std::memory_order_release);

    const UbseMtiIouInfo oldIou{"1", "0", "0"};
    const UbseMtiIouInfo expectedIou{"3", "1", "1"};
    const std::string expectedNodeEid = utils::GenerateUrmaDevEid(0, 3, 0, 0);

    {
        MOCKER_CPP(&UbseLcneTopology::RegHttpHandler).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneTopology::Start).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneBusInstance::QueryBusinstance).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneNodeInfo::QueryAllLcneIODieInfo).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneHostInfo::QueryLcneHostInfo).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneUrmaEid::GetUrmaEid).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneFeEid::GetComUrmaEidClos).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneFeEid::GetAllComUrmaEidByUrmaAdmin)
            .expects(once())
            .will(invoke(MockSsuGetAllComUrmaEidByUrmaAdmin));
        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
        MOCKER_CPP(&UbseSmbios::GetServerIdx).stubs().will(invoke(MockSsuGetServerIdx));

        EXPECT_EQ(module.RefreshComUrmaInfo(), UBSE_OK);
        EXPECT_EQ(module.GetCurSlotId(), "slot_old");
        EXPECT_EQ(module.ubseLcneBusInstanceInfo.localNodeId, "node_old");
        const auto ioMap = module.GetLocalBoardIOInfo();
        ASSERT_EQ(ioMap.size(), 1U);
        ASSERT_EQ(ioMap.count(oldIou), 1U);
        EXPECT_EQ(ioMap.at(oldIou).guid, "guid_old");
        const auto osInfo = module.GetUbseLcneOSInfo();
        EXPECT_EQ(osInfo.busInstanceEid, "bus_old");
        EXPECT_EQ(osInfo.guid, "host_guid_old");

        const auto eidMap = module.GetMtiComEid();
        ASSERT_EQ(eidMap.size(), 1U);
        ASSERT_EQ(eidMap.count(expectedIou), 1U);
        EXPECT_EQ(eidMap.at(expectedIou).entityId, "2");
        EXPECT_EQ(eidMap.at(expectedIou).primaryEid, "ssu_primary_new");

        UbseMtiNodeInfo localNode{};
        std::vector<UbseMtiNodeInfo> allNodes;
        EXPECT_EQ(module.UbseGetLocalNodeInfo(localNode), UBSE_OK);
        EXPECT_EQ(module.UbseGetAllNodeInfos(allNodes), UBSE_OK);
        EXPECT_EQ(localNode.nodeId, "3");
        EXPECT_EQ(localNode.eid, expectedNodeEid);
        ASSERT_EQ(allNodes.size(), 1U);
        EXPECT_EQ(allNodes[0].nodeId, "3");
        EXPECT_EQ(allNodes[0].eid, expectedNodeEid);
    }
    GlobalMockObject::verify();

    {
        MOCKER_CPP(&UbseLcneTopology::RegHttpHandler).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneTopology::Start).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneBusInstance::QueryBusinstance).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneNodeInfo::QueryAllLcneIODieInfo).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneHostInfo::QueryLcneHostInfo).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneUrmaEid::GetUrmaEid).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneFeEid::GetComUrmaEidClos).expects(never()).will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneFeEid::GetAllComUrmaEidByUrmaAdmin).expects(once()).will(returnValue(UBSE_ERROR));

        EXPECT_EQ(module.RefreshComUrmaInfo(), UBSE_ERROR);
        EXPECT_EQ(module.GetCurSlotId(), "slot_old");
        EXPECT_EQ(module.ubseLcneBusInstanceInfo.localNodeId, "node_old");
        const auto ioMap = module.GetLocalBoardIOInfo();
        ASSERT_EQ(ioMap.size(), 1U);
        ASSERT_EQ(ioMap.count(oldIou), 1U);
        EXPECT_EQ(ioMap.at(oldIou).guid, "guid_old");
        const auto osInfo = module.GetUbseLcneOSInfo();
        EXPECT_EQ(osInfo.busInstanceEid, "bus_old");
        EXPECT_EQ(osInfo.guid, "host_guid_old");

        const auto eidMap = module.GetMtiComEid();
        ASSERT_EQ(eidMap.size(), 1U);
        ASSERT_EQ(eidMap.count(expectedIou), 1U);
        EXPECT_EQ(eidMap.at(expectedIou).entityId, "2");
        EXPECT_EQ(eidMap.at(expectedIou).primaryEid, "ssu_primary_new");

        UbseMtiNodeInfo localNode{};
        std::vector<UbseMtiNodeInfo> allNodes;
        EXPECT_EQ(module.UbseGetLocalNodeInfo(localNode), UBSE_OK);
        EXPECT_EQ(module.UbseGetAllNodeInfos(allNodes), UBSE_OK);
        EXPECT_EQ(localNode.nodeId, "3");
        EXPECT_EQ(localNode.eid, expectedNodeEid);
        ASSERT_EQ(allNodes.size(), 1U);
        EXPECT_EQ(allNodes[0].nodeId, "3");
        EXPECT_EQ(allNodes[0].eid, expectedNodeEid);
    }
}

TEST_F(TestUbseLcneModule, RefreshComUrmaInfo_ConcurrentWritersAndReadersAreRaceFree)
{
    SCOPED_TRACE("concurrent refresh");
    StubRefresh<true>();

    UbseLcneModule module;
    ASSERT_EQ(module.RefreshComUrmaInfo(), UBSE_OK);

    std::atomic<bool> stop{false};
    std::atomic<uint64_t> readAnomalies{0};
    std::atomic<uint64_t> readRounds{0};
    std::atomic<uint64_t> writeFailures{0};
    std::vector<std::thread> readers;
    std::vector<std::thread> writers;

    struct ThreadJoinGuard {
        std::atomic<bool>& stopFlag;
        std::vector<std::thread>& writerThreads;
        std::vector<std::thread>& readerThreads;
        void JoinAll()
        {
            for (auto& t : writerThreads) {
                if (t.joinable()) {
                    t.join();
                }
            }
            stopFlag.store(true, std::memory_order_release);
            for (auto& t : readerThreads) {
                if (t.joinable()) {
                    t.join();
                }
            }
        }
        ~ThreadJoinGuard()
        {
            JoinAll();
        }
    } joinGuard{stop, writers, readers};

    constexpr int readerCount = 4;
    for (int r = 0; r < readerCount; ++r) {
        readers.emplace_back([&]() {
            const UbseMtiIouInfo key{"1", "0", "0"};
            while (!stop.load(std::memory_order_acquire)) {
                const auto eids = module.GetMtiComEid();
                const auto ios = module.GetLocalBoardIOInfo();
                const auto osInfo = module.GetUbseLcneOSInfo();
                const auto slotId = module.GetCurSlotId();
                std::map<UbseMtiIouInfo, UbseMtiEidGroup> topoEids;
                std::map<UbseMtiIouInfo, UbseLcneIODieInfo> topoIos;
                module.GetCpuTopoInputs(topoEids, topoIos);

                const bool okEids = eids.count(key) == 1U && eids.at(key).primaryEid.rfind("ver_", 0) == 0;
                const bool okIos = ios.count(key) == 1U && ios.at(key).guid.rfind("ver_", 0) == 0;
                const bool okOs = osInfo.guid == osInfo.busInstanceEid && osInfo.guid.rfind("ver_", 0) == 0;
                const bool okSlot = !slotId.empty();
                const bool okTopo = topoEids.count(key) == 1U && topoIos.count(key) == 1U &&
                                    topoEids.at(key).primaryEid == topoIos.at(key).guid;
                if (!okEids || !okIos || !okOs || !okSlot || !okTopo) {
                    readAnomalies.fetch_add(1, std::memory_order_relaxed);
                } else {
                    readRounds.fetch_add(1, std::memory_order_relaxed);
                }
                std::this_thread::yield();
            }
        });
    }

    constexpr int writerCount = 3;
    constexpr int iterationsPerWriter = 10;
    for (int w = 0; w < writerCount; ++w) {
        writers.emplace_back([&]() {
            for (int i = 0; i < iterationsPerWriter; ++i) {
                if (module.RefreshComUrmaInfo() != UBSE_OK) {
                    writeFailures.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }

    joinGuard.JoinAll();
    EXPECT_EQ(writeFailures.load(), 0U);
    EXPECT_EQ(g_maxConcurrentLcneQueries.load(), 1);
    EXPECT_EQ(readAnomalies.load(), 0U);
    EXPECT_GT(readRounds.load(), 0U);
    EXPECT_EQ(g_lcneRefreshVersion.load(), static_cast<uint32_t>(1 + writerCount * iterationsPerWriter));
}

TEST_F(TestUbseLcneModule, MtiInterfaceDefault_RefreshMtiComEid_ModuleAbsentAndLoaded)
{
    UbseMtiInterfaceDefault mtiInterface;
    std::shared_ptr<UbseLcneModule> module;
    MOCKER_CPP(&UbseContext::GetModule<UbseLcneModule>).stubs().will(returnValue(module));
    EXPECT_EQ(mtiInterface.RefreshMtiComEid(), UBSE_ERROR_MODULE_LOAD_FAILED);
    GlobalMockObject::verify();

    module = std::make_shared<UbseLcneModule>();
    MOCKER_CPP(&UbseContext::GetModule<UbseLcneModule>).stubs().will(returnValue(module));
    MOCKER_CPP(&UbseLcneModule::RefreshComUrmaInfo).stubs().will(returnValue(UBSE_OK)).then(returnValue(UBSE_ERROR));
    EXPECT_EQ(mtiInterface.RefreshMtiComEid(), UBSE_OK);
    EXPECT_EQ(mtiInterface.RefreshMtiComEid(), UBSE_ERROR);
}

TEST_F(TestUbseLcneModule, MtiInterfaceBase_RefreshMtiComEid_ReturnsNotSupported)
{
    UbseMtiInterfaceDefault mtiInterface;
    EXPECT_EQ(mtiInterface.UbseMtiInterface::RefreshMtiComEid(), UBSE_ERR_NOT_SUPPORTED);
}

TEST_F(TestUbseLcneModule, RefreshComUrmaInfo_PropagatesEidQueryErrorCodesAndPreservesCache)
{
    {
        SCOPED_TRACE("non-CLOS GetUrmaEid error");
        UbseLcneModule module;
        SeedLcneCache(module, "cached");
        module.isSsuScenario_.store(false, std::memory_order_release);

        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
        MOCKER_CPP(&UbseLcneBusInstance::QueryBusinstance).stubs().will(invoke(MockQueryBusInstance<false>));
        MOCKER_CPP(&UbseLcneNodeInfo::QueryAllLcneIODieInfo).stubs().will(invoke(MockQueryIoDie<false>));
        MOCKER_CPP(&UbseLcneHostInfo::QueryLcneHostInfo).stubs().will(invoke(MockQueryHostInfo<false>));
        MOCKER_CPP(&UbseLcneUrmaEid::GetUrmaEid).expects(once()).will(returnValue(UBSE_ERROR_IO));

        EXPECT_EQ(module.RefreshComUrmaInfo(), UBSE_ERROR_IO);
        AssertSeededCacheUnchanged(module);
        GlobalMockObject::verify();
    }
    {
        SCOPED_TRACE("SSU GetAllComUrmaEidByUrmaAdmin error");
        UbseLcneModule module;
        SeedLcneCache(module, "cached");
        module.isSsuScenario_.store(true, std::memory_order_release);

        MOCKER_CPP(&UbseLcneFeEid::GetAllComUrmaEidByUrmaAdmin).expects(once()).will(returnValue(UBSE_ERROR_INVAL));

        EXPECT_EQ(module.RefreshComUrmaInfo(), UBSE_ERROR_INVAL);
        AssertSeededCacheUnchanged(module);
        GlobalMockObject::verify();
    }
    {
        SCOPED_TRACE("CLOS GetComUrmaEidClos fails on first IOU");
        UbseLcneModule module;
        SeedLcneCache(module, "cached");
        module.isSsuScenario_.store(false, std::memory_order_release);

        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
        MOCKER_CPP(&UbseLcneBusInstance::QueryBusinstance).stubs().will(invoke(MockQueryBusInstance<false>));
        MOCKER_CPP(&UbseLcneNodeInfo::QueryAllLcneIODieInfo).stubs().will(invoke(MockQueryClosIoDiesByCount<2U>));
        MOCKER_CPP(&UbseLcneHostInfo::QueryLcneHostInfo).stubs().will(invoke(MockQueryHostInfo<false>));
        MOCKER_CPP(&UbseLcneFeEid::GetComUrmaEidClos).expects(once()).will(returnValue(UBSE_ERROR_NOMEM));

        EXPECT_EQ(module.RefreshComUrmaInfo(), UBSE_ERROR_NOMEM);
        AssertSeededCacheUnchanged(module);
        GlobalMockObject::verify();
    }
    {
        SCOPED_TRACE("CLOS GetComUrmaEidClos fails on second IOU after first succeeds");
        g_closFeEidCallCount.store(0, std::memory_order_release);
        UbseLcneModule module;
        SeedLcneCache(module, "cached");
        module.isSsuScenario_.store(false, std::memory_order_release);

        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
        MOCKER_CPP(&UbseLcneBusInstance::QueryBusinstance).stubs().will(invoke(MockQueryBusInstance<false>));
        MOCKER_CPP(&UbseLcneNodeInfo::QueryAllLcneIODieInfo).stubs().will(invoke(MockQueryClosIoDiesByCount<2U>));
        MOCKER_CPP(&UbseLcneHostInfo::QueryLcneHostInfo).stubs().will(invoke(MockQueryHostInfo<false>));
        MOCKER_CPP(&UbseLcneFeEid::GetComUrmaEidClos)
            .expects(exactly(2))
            .will(invoke(MockClosGetComUrmaEidFailOnSecond));

        EXPECT_EQ(module.RefreshComUrmaInfo(), UBSE_ERROR_AGAIN);
        AssertSeededCacheUnchanged(module);
    }
}

TEST_F(TestUbseLcneModule, PublishComUrmaInfo_SsuPreservesLcneFieldsAndNonSsuReplacesAll)
{
    const UbseMtiIouInfo oldIou{"1", "0", "0"};
    {
        SCOPED_TRACE("SSU Initialize and RefreshComUrmaInfo preserve bus/ioInfo/hostInfo");
        UbseLcneModule module;
        SeedLcneCache(module, "old");
        module.ubseLcneBusInstanceInfo.localNodeId = "node_old";

        MOCKER_CPP(&UbseLcneModule::GetLcneConf).stubs().will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneModule::CheckSsuScenario).stubs().will(returnValue(true));
        MOCKER_CPP(&UbseLcneModule::UpdateClusterIpListAndLocalIp).stubs().will(ignoreReturnValue());
        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
        MOCKER_CPP(&UbseSmbios::GetServerIdx).stubs().will(invoke(MockSsuGetServerIdx));
        MOCKER_CPP(&UbseLcneFeEid::GetAllComUrmaEidByUrmaAdmin)
            .expects(once())
            .will(invoke(MockSsuGetAllComUrmaEidByUrmaAdmin));

        EXPECT_EQ(module.Initialize(), UBSE_OK);
        EXPECT_TRUE(module.IsSsuScenario());
        EXPECT_EQ(module.GetCurSlotId(), "slot_old");
        EXPECT_EQ(module.ubseLcneBusInstanceInfo.localNodeId, "node_old");
        ASSERT_EQ(module.GetLocalBoardIOInfo().size(), 1U);
        EXPECT_EQ(module.GetLocalBoardIOInfo().at(oldIou).guid, "guid_old");
        EXPECT_EQ(module.GetUbseLcneOSInfo().busInstanceEid, "bus_old");
        EXPECT_EQ(module.GetUbseLcneOSInfo().guid, "host_guid_old");
        EXPECT_EQ(module.GetUbseLcneOSInfo().upi, "h_old");

        const UbseMtiIouInfo initIou{"3", "1", "1"};
        ASSERT_EQ(module.GetMtiComEid().size(), 1U);
        ASSERT_EQ(module.GetMtiComEid().count(initIou), 1U);
        EXPECT_EQ(module.GetMtiComEid().at(initIou).primaryEid, "ssu_primary_new");
        UbseMtiNodeInfo localNode{};
        std::vector<UbseMtiNodeInfo> allNodes;
        EXPECT_EQ(module.UbseGetLocalNodeInfo(localNode), UBSE_OK);
        EXPECT_EQ(module.UbseGetAllNodeInfos(allNodes), UBSE_OK);
        EXPECT_EQ(localNode.nodeId, "3");
        EXPECT_EQ(localNode.eid, utils::GenerateUrmaDevEid(0, 3, 0, 0));
        ASSERT_EQ(allNodes.size(), 1U);
        EXPECT_EQ(allNodes[0].nodeId, "3");
        GlobalMockObject::verify();

        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
        MOCKER_CPP(&UbseSmbios::GetServerIdx).stubs().will(invoke(MockSsuGetServerIdxRefreshed));
        MOCKER_CPP(&UbseLcneFeEid::GetAllComUrmaEidByUrmaAdmin)
            .expects(once())
            .will(invoke(MockSsuGetAllComUrmaEidRefreshed));

        EXPECT_EQ(module.RefreshComUrmaInfo(), UBSE_OK);
        EXPECT_EQ(module.GetCurSlotId(), "slot_old");
        EXPECT_EQ(module.ubseLcneBusInstanceInfo.localNodeId, "node_old");
        ASSERT_EQ(module.GetLocalBoardIOInfo().size(), 1U);
        EXPECT_EQ(module.GetLocalBoardIOInfo().at(oldIou).guid, "guid_old");
        EXPECT_EQ(module.GetUbseLcneOSInfo().busInstanceEid, "bus_old");
        EXPECT_EQ(module.GetUbseLcneOSInfo().guid, "host_guid_old");
        EXPECT_EQ(module.GetUbseLcneOSInfo().upi, "h_old");

        const UbseMtiIouInfo refreshedIou{"5", "0", "1"};
        ASSERT_EQ(module.GetMtiComEid().size(), 1U);
        ASSERT_EQ(module.GetMtiComEid().count(refreshedIou), 1U);
        EXPECT_EQ(module.GetMtiComEid().at(refreshedIou).primaryEid, "ssu_primary_refreshed");
        EXPECT_EQ(module.UbseGetLocalNodeInfo(localNode), UBSE_OK);
        EXPECT_EQ(module.UbseGetAllNodeInfos(allNodes), UBSE_OK);
        EXPECT_EQ(localNode.nodeId, "5");
        EXPECT_EQ(localNode.eid, utils::GenerateUrmaDevEid(0, 5, 0, 0));
        ASSERT_EQ(allNodes.size(), 1U);
        EXPECT_EQ(allNodes[0].nodeId, "5");
        GlobalMockObject::verify();
    }
    {
        SCOPED_TRACE("Non-SSU Initialize and RefreshComUrmaInfo replace all six cache fields");
        UbseLcneModule module;
        SeedLcneCache(module, "old");
        module.ubseLcneBusInstanceInfo.localNodeId = "node_old";

        MOCKER_CPP(&UbseLcneModule::GetLcneConf).stubs().will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneModule::CheckSsuScenario).stubs().will(returnValue(false));
        MOCKER_CPP(&UbseLcneModule::UpdateClusterIpListAndLocalIp).stubs().will(ignoreReturnValue());
        MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(false));
        MOCKER_CPP(&UbseLcneTopology::RegHttpHandler).stubs().will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneTopology::Start).stubs().will(returnValue(UBSE_OK));
        MOCKER_CPP(&UbseLcneBusInstance::QueryBusinstance).stubs().will(invoke(MockQueryBusInstance<false>));
        MOCKER_CPP(&UbseLcneNodeInfo::QueryAllLcneIODieInfo).stubs().will(invoke(MockQueryIoDie<false>));
        MOCKER_CPP(&UbseLcneHostInfo::QueryLcneHostInfo).stubs().will(invoke(MockQueryHostInfo<false>));
        MOCKER_CPP(&UbseLcneUrmaEid::GetUrmaEid).stubs().will(invoke(MockGetUrmaEid<false>));

        EXPECT_EQ(module.Initialize(), UBSE_OK);
        EXPECT_FALSE(module.IsSsuScenario());
        EXPECT_EQ(module.GetCurSlotId(), "slot_new");
        EXPECT_EQ(module.ubseLcneBusInstanceInfo.localNodeId, "1");
        ASSERT_EQ(module.GetLocalBoardIOInfo().size(), 1U);
        EXPECT_EQ(module.GetLocalBoardIOInfo().at(oldIou).guid, "guid_new");
        EXPECT_EQ(module.GetUbseLcneOSInfo().busInstanceEid, "bus_new");
        EXPECT_EQ(module.GetUbseLcneOSInfo().guid, "host_guid_new");
        ASSERT_EQ(module.GetMtiComEid().size(), 1U);
        EXPECT_EQ(module.GetMtiComEid().at(oldIou).primaryEid, "primary_new");
        UbseMtiNodeInfo localNode{};
        std::vector<UbseMtiNodeInfo> allNodes;
        EXPECT_EQ(module.UbseGetLocalNodeInfo(localNode), UBSE_OK);
        EXPECT_EQ(module.UbseGetAllNodeInfos(allNodes), UBSE_OK);
        EXPECT_EQ(localNode.nodeId, "1");
        EXPECT_EQ(localNode.eid, utils::GenerateUrmaDevEid(0, 1, 0, 0));
        ASSERT_EQ(allNodes.size(), 1U);
        EXPECT_EQ(allNodes[0].nodeId, "1");

        SeedLcneCache(module, "cached");
        module.ubseLcneBusInstanceInfo.localNodeId = "node_cached";
        StubRefresh();
        EXPECT_EQ(module.RefreshComUrmaInfo(), UBSE_OK);
        EXPECT_EQ(module.GetCurSlotId(), "slot_new");
        EXPECT_EQ(module.ubseLcneBusInstanceInfo.localNodeId, "1");
        EXPECT_EQ(module.GetLocalBoardIOInfo().at(oldIou).guid, "guid_new");
        EXPECT_EQ(module.GetUbseLcneOSInfo().busInstanceEid, "bus_new");
        EXPECT_EQ(module.GetUbseLcneOSInfo().guid, "host_guid_new");
        EXPECT_EQ(module.GetMtiComEid().at(oldIou).primaryEid, "primary_new");
        EXPECT_EQ(module.UbseGetLocalNodeInfo(localNode), UBSE_OK);
        EXPECT_EQ(localNode.eid, utils::GenerateUrmaDevEid(0, 1, 0, 0));
        EXPECT_EQ(module.UbseGetAllNodeInfos(allNodes), UBSE_OK);
        ASSERT_EQ(allNodes.size(), 1U);
        EXPECT_EQ(allNodes[0].eid, utils::GenerateUrmaDevEid(0, 1, 0, 0));
    }
}

TEST_F(TestUbseLcneModule, Initialize_ConcurrentScenarioPublicationWithReadersAndRefresh)
{
    MOCKER_CPP(&UbseLcneModule::GetLcneConf).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneModule::CheckSsuScenario).stubs().will(invoke(MockCheckSsuScenarioFromAtomic));
    MOCKER_CPP(&UbseLcneModule::UpdateClusterIpListAndLocalIp).stubs().will(ignoreReturnValue());
    MOCKER_CPP(&UbseLcneTopology::RegHttpHandler).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneTopology::Start).stubs().will(returnValue(UBSE_OK));
    MOCKER_CPP(&UbseLcneBusInstance::QueryBusinstance).stubs().will(invoke(MockQueryBusInstance<false>));
    MOCKER_CPP(&UbseLcneNodeInfo::QueryAllLcneIODieInfo).stubs().will(invoke(MockQueryClosIoDiesByCount<2U>));
    MOCKER_CPP(&UbseLcneHostInfo::QueryLcneHostInfo).stubs().will(invoke(MockQueryHostInfo<false>));
    MOCKER_CPP(&UbseLcneFeEid::GetComUrmaEidClos).stubs().will(invoke(MockClosGetComUrmaEid));
    MOCKER_CPP(&UbseLcneFeEid::GetAllComUrmaEidByUrmaAdmin).stubs().will(invoke(MockSsuGetAllComUrmaEidByUrmaAdmin));
    MOCKER_CPP(&UbseSmbios::IsClosType).stubs().will(returnValue(true));
    MOCKER_CPP(&UbseSmbios::GetServerIdx).stubs().will(invoke(MockSsuGetServerIdx));

    UbseLcneModule module;
    SeedLcneCache(module, "old");
    EXPECT_FALSE(module.IsSsuScenario());

    std::atomic<bool> stop{false};
    std::atomic<int> readyWorkers{0};
    std::atomic<uint64_t> initFailures{0};
    std::atomic<uint64_t> refreshFailures{0};
    std::atomic<uint64_t> refreshRounds{0};
    std::atomic<uint64_t> ssuReads{0};
    std::atomic<uint64_t> readAnomalies{0};
    std::atomic<bool> sawTrue{false};
    std::vector<std::thread> readers;
    std::thread refresher;
    std::thread initializer;

    struct ConcurrentGuard {
        std::atomic<bool>& stopFlag;
        std::thread& initThread;
        std::thread& refreshThread;
        std::vector<std::thread>& readerThreads;
        void JoinAll()
        {
            if (initThread.joinable()) {
                initThread.join();
            }
            stopFlag.store(true, std::memory_order_release);
            if (refreshThread.joinable()) {
                refreshThread.join();
            }
            for (auto& t : readerThreads) {
                if (t.joinable()) {
                    t.join();
                }
            }
        }
        ~ConcurrentGuard()
        {
            JoinAll();
        }
    } guard{stop, initializer, refresher, readers};

    constexpr int readerCount = 2;
    for (int r = 0; r < readerCount; ++r) {
        readers.emplace_back([&]() {
            readyWorkers.fetch_add(1, std::memory_order_release);
            while (!stop.load(std::memory_order_acquire)) {
                if (module.IsSsuScenario()) {
                    sawTrue.store(true, std::memory_order_relaxed);
                }
                ssuReads.fetch_add(1, std::memory_order_relaxed);
                if (module.GetMtiComEid().empty()) {
                    readAnomalies.fetch_add(1, std::memory_order_relaxed);
                }
                std::this_thread::yield();
            }
        });
    }

    refresher = std::thread([&]() {
        readyWorkers.fetch_add(1, std::memory_order_release);
        while (!stop.load(std::memory_order_acquire)) {
            if (module.RefreshComUrmaInfo() != UBSE_OK) {
                refreshFailures.fetch_add(1, std::memory_order_relaxed);
            } else {
                refreshRounds.fetch_add(1, std::memory_order_relaxed);
            }
            std::this_thread::yield();
        }
    });

    const auto startDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (readyWorkers.load(std::memory_order_acquire) < (readerCount + 1) &&
           std::chrono::steady_clock::now() < startDeadline) {
        std::this_thread::yield();
    }
    ASSERT_EQ(readyWorkers.load(std::memory_order_acquire), readerCount + 1);

    initializer = std::thread([&]() {
        constexpr int rounds = 20;
        for (int i = 0; i < rounds; ++i) {
            g_nextConcurrentSsuScenario.store((i % 2) == 1, std::memory_order_release);
            if (module.Initialize() != UBSE_OK) {
                initFailures.fetch_add(1, std::memory_order_relaxed);
            }
            std::this_thread::yield();
        }
    });

    initializer.join();
    const auto observeDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while ((refreshRounds.load(std::memory_order_relaxed) == 0U || ssuReads.load(std::memory_order_relaxed) == 0U ||
            !sawTrue.load(std::memory_order_relaxed)) &&
           std::chrono::steady_clock::now() < observeDeadline) {
        std::this_thread::yield();
    }
    guard.JoinAll();
    EXPECT_EQ(initFailures.load(), 0U);
    EXPECT_EQ(refreshFailures.load(), 0U);
    EXPECT_GT(refreshRounds.load(), 0U);
    EXPECT_GT(ssuReads.load(), 0U);
    EXPECT_EQ(readAnomalies.load(), 0U);
    EXPECT_TRUE(sawTrue.load());
    EXPECT_TRUE(module.IsSsuScenario());
}
} // namespace ubse::mti
