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

#include "test_ham_migrate.h"

#include <gmock/gmock-function-mocker.h>
#include <securec.h>
#include <fstream>
#include <regex>

#include <mockcpp/GlobalMockObject.h>
#include <mockcpp/mokc.h>
#include <ubse_api_server.h>
#include <ubse_com.h>
#include <ubse_election.h>
#include <ubse_error.h>
#include <ubse_mem_controller.h>
#include <ubse_node.h>
#include <ubse_ras.h>
#include <ubse_ut_dir.h>
#include "src/framework/security/ubse_security_module.h"
#define private public
#include "ham_migrate.h"
#include "ham_migrate_vm_info_storage.h"
#undef private
#include "../test_virtagent_exit_guard.h"
#include "ham_migrate_dst_info_message.h"
#include "libvirt_helper.h"
#include "migrate_strategy.h"
#include "resource_query.h"
#include "response_info_message.h"
#include "vm_configuration.h"
#include "vm_migrate_handler.h"

using namespace vm;
using namespace ubse::mem::controller;
using namespace api::server;
using namespace ubse::security;

namespace ubse::vm::ut {
static const int PID = 123;
static const std::string NODE = "Node0";
static const int DST_PID = 789;
static const int WAIT_TIME = 10;
static const int CLEAR_WAIT_TIME = 300;
static const int NUMAID_ONE = 1;
static const int NUMAID_TWO = 2;
static const int UBSE_HTTP_STATUS_CODE_OK = 200;
static const int UBSE_HTTP_STATUS_CODE_INTERNAL_SVR_ERR = 500;

TestHamMigrate::TestHamMigrate() = default;

UbseIpcMessage response{};
static std::mutex responseMutex;

uint32_t GetSendResponse(uint32_t statusCode, uint64_t requestId, UbseIpcMessage& sendResponse)
{
    std::lock_guard<std::mutex> lock(responseMutex);
    if (response.buffer != nullptr) {
        delete[] response.buffer;
        response.buffer = nullptr;
    }
    response.length = sendResponse.length;
    response.buffer = new (std::nothrow) uint8_t[sendResponse.length];
    if (response.buffer == nullptr) {
        return VM_ERROR;
    }
    memcpy_s(response.buffer, response.length, sendResponse.buffer, sendResponse.length);
    return VM_OK;
}

void freeResponse()
{
    std::lock_guard<std::mutex> lock(responseMutex);
    if (response.buffer != nullptr) {
        delete[] response.buffer;
        response.buffer = nullptr;
        response.length = 0;
    }
}

std::string GetSendResponseString()
{
    std::lock_guard<std::mutex> lock(responseMutex);
    if (response.buffer == nullptr) {
        return "";
    }
    return std::string{response.buffer, response.buffer + response.length};
}

static std::thread gClearThread;

void ClearHamMigrateState()
{
    {
        std::lock_guard<std::mutex> lock(HamMigrate::clearMutex);
        while (!HamMigrate::clearQueue.Empty()) {
            HamMigrate::clearQueue.Pop();
        }
    }
    HamMigrateVmInfoStorage::hamMigrateCache.clear();
}

void TestHamMigrate::SetUp()
{
    Test::SetUp();
    InstallVirtAgentExitGuard();
    ClearHamMigrateState();
    VmConfiguration::GetInstance().LoadConfig();
    MOCKER(UbseStoragePutData).stubs().will(returnValue(VM_OK));
    MOCKER(SendResponse).stubs().will(invoke(GetSendResponse));
    MOCKER(HamMigrateVmInfoStorage::GetAllHamMigrateVmInfos).stubs().will(returnValue(VM_ERROR));
}

void TestHamMigrate::TearDown()
{
    if (gClearThread.joinable()) {
        gClearThread.join();
    }
    ClearHamMigrateState();
    Test::TearDown();
    GlobalMockObject::verify();
}

VmResult ReadJsonFile(const std::string& filename, std::string& jsonString)
{
    std::string caseDir = std::string(UT_DIRECTORY) + "/exclusive_executable/virt_agent/migrate/case/";
    std::ifstream file(caseDir + filename);
    if (!file.is_open()) {
        UBSE_LOGGER_ERROR(VM_MODULE_NAME, VM_MODULE_CODE) << "Failed to open file: " << filename;
        return VM_ERROR;
    }
    std::string line;
    while (std::getline(file, line)) {
        jsonString += line;
    }
    file.close();
    return VM_OK;
}

VmResult setUbseByteBuffer(const std::string& bodyString, UbseByteBuffer& resp)
{
    size_t len = bodyString.size();
    auto* body = new (std::nothrow) uint8_t[len];
    if (body == nullptr) {
        UBSE_LOGGER_ERROR(VM_MODULE_NAME, VM_MODULE_CODE) << "new response body error";
        return VM_ERROR;
    }
    auto ret = memcpy_s(body, len, bodyString.data(), len);
    if (ret != VM_OK) {
        delete[] body;
        return VM_ERROR;
    }
    resp.data = body;
    resp.len = len;
    resp.freeFunc = [](uint8_t* data) {
        if (data != nullptr) {
            delete[] data;
        }
    };
    return VM_OK;
}

uint32_t UbseNodeGetNodeIdByHostname(const std::string& hostname, std::string& nodeId)
{
    nodeId = hostname;
    return VM_OK;
}

UbseResult UbseNodeGetDebt(const std::string& nodeId, std::vector<UbseMemAddrDesc>& debtInfos)
{
    UbseMemAddrDesc memDebtInfoMap;
    UbseTopoNode ubseTopoNode;
    memDebtInfoMap.name = "ham_asdfdasf";
    ubseTopoNode.slotId = 4;
    memDebtInfoMap.importNode = ubseTopoNode;
    debtInfos.push_back(memDebtInfoMap);
    return UBSE_OK;
}

VmResult GetHostVmDomainInfo(const uint64_t& remoteUsedMem, HostVmDomainInfo& hostVmDomainInfo)
{
    VmDomainInfo vmDomainInfo;
    mempooling::VmDomainNumaInfo vmDomainNumaInfo{0, 0, 0, 0, 0};
    vmDomainInfo.pid = PID;
    vmDomainInfo.nodeId = NODE;
    vmDomainInfo.numaMemInfo.emplace(0, vmDomainNumaInfo);
    vmDomainInfo.uuid = "test-uuid";
    vmDomainInfo.remoteUsedMem = remoteUsedMem;
    std::vector<VmDomainInfo> vmDomainInfos;
    vmDomainInfos.emplace_back(vmDomainInfo);
    hostVmDomainInfo.vmDomainInfos = vmDomainInfos;
    return VM_OK;
}

VmResult GetHostVmDomainInfoBorrow(HostVmDomainInfo& hostVmDomainInfo)
{
    GetHostVmDomainInfo(SPECS_4G, hostVmDomainInfo);
    return VM_OK;
}

VmResult GetHostVmDomainInfoNoBorrow(HostVmDomainInfo& hostVmDomainInfo)
{
    GetHostVmDomainInfo(0, hostVmDomainInfo);
    return VM_OK;
}

VmResult GetHamMigrateVmInfo(HamMigrateVmInfo& hamMigrateVmInfo, const std::string& nodeId, int pid, VmState vmState)
{
    hamMigrateVmInfo.pid = pid;
    hamMigrateVmInfo.nodeId = nodeId;
    hamMigrateVmInfo.socketId = 0;
    hamMigrateVmInfo.numaId = 0;
    hamMigrateVmInfo.uuid = "test-uuid";
    hamMigrateVmInfo.borrowName = "Node0/0/0";
    hamMigrateVmInfo.vmState = vmState;
    hamMigrateVmInfo.vmOpState = VmOpState::BORROWED_ADDRESS;
    return VM_OK;
}

VmResult GetHamMigrateVmInfoBorrow(const std::string& nodeId, int pid, HamMigrateVmInfo& hamMigrateVmInfo)
{
    GetHamMigrateVmInfo(hamMigrateVmInfo, NODE, PID, VmState::BORROWED_NOMIGRATE);
    return VM_OK;
}

VmResult GetHamMigrateVmInfoNoBorrow(const std::string& nodeId, int pid, HamMigrateVmInfo& hamMigrateVmInfo)
{
    GetHamMigrateVmInfo(hamMigrateVmInfo, NODE, PID, VmState::NOBORROW_NOMIGRATE);
    return VM_OK;
}

VmResult GetHamMigrateVmInfos(const std::string& nodeId, std::vector<HamMigrateVmInfo>& hamMigrateVmInfos)
{
    HamMigrateVmInfo hamMigrateVmInfo1;
    GetHamMigrateVmInfo(hamMigrateVmInfo1, NODE, PID, VmState::BORROWED_NOMIGRATE);
    HamMigrateVmInfo hamMigrateVmInfo2;
    GetHamMigrateVmInfo(hamMigrateVmInfo2, NODE, DST_PID, VmState::NOBORROW_NOMIGRATE);
    hamMigrateVmInfo1.timeout = system_clock::now() + milliseconds(WAIT_TIME);
    hamMigrateVmInfo2.timeout = hamMigrateVmInfo1.timeout + milliseconds(WAIT_TIME);
    hamMigrateVmInfos.emplace_back(hamMigrateVmInfo1);
    hamMigrateVmInfos.emplace_back(hamMigrateVmInfo2);
    return VM_OK;
}

VmResult GetAllHamMigrateVmInfos(std::vector<HamMigrateVmInfo>& hamMigrateVmInfos)
{
    return GetHamMigrateVmInfos("", hamMigrateVmInfos);
}

VmResult GetHamMigrateVmInfoByUUID(const std::string& uuid, HamMigrateVmInfo& hamMigrateVmInfo)
{
    hamMigrateVmInfo.vmState = VmState::BORROWED_NOMIGRATE;
    return VM_OK;
}

VmResult VmInfosByDstNodeIdNotMigrating(const std::string& dstNodeId, std::vector<HamMigrateVmInfo>& hamMigrateVmInfos)
{
    HamMigrateVmInfo hamMigrateVmInfo;
    hamMigrateVmInfo.vmOpState = VmOpState::BORROWED_ADDRESS;
    hamMigrateVmInfo.opState = OpState::START;
    hamMigrateVmInfos.emplace_back(hamMigrateVmInfo);
    return VM_OK;
}

VmResult VmInfosByDstNodeIdMigrating(const std::string& dstNodeId, std::vector<HamMigrateVmInfo>& hamMigrateVmInfos)
{
    HamMigrateVmInfo hamMigrateVmInfo;
    hamMigrateVmInfo.uuid = "vm-uuid";
    hamMigrateVmInfo.vmOpState = VmOpState::BORROWED_ADDRESS;
    hamMigrateVmInfo.opState = OpState::END;
    hamMigrateVmInfo.vmState = VmState::NOBORROW_NOMIGRATE;
    hamMigrateVmInfos.emplace_back(hamMigrateVmInfo);
    return VM_OK;
}

VmResult DoUbseBorrowAddress(const BorrowInfo& borrowInfo, BorrowResponse& borrowResponse)
{
    borrowResponse.name = "Node0/0/0";
    std::vector<int16_t> numaList;
    numaList.emplace_back(NUMAID_ONE);
    numaList.emplace_back(NUMAID_TWO);
    borrowResponse.numaIds = numaList;
    borrowResponse.scna = 1;
    return VM_OK;
}

struct CheckNodeId {
    explicit CheckNodeId(const std::string& mNodeId) : nodeId(mNodeId) {}

    std::string nodeId;

    bool operator()(const std::string& checkNodeId)
    {
        return nodeId == checkNodeId;
    }
};

struct CheckPid {
    explicit CheckPid(const int& mPid) : pid(mPid) {}

    int pid;

    bool operator()(const int& checkPid)
    {
        return pid == checkPid;
    }
};

struct CheckVmInfo {
    CheckVmInfo(const VmState& mVmState, const VmOpState& mVmOpState) : vmState(mVmState), vmOpstate(mVmOpState) {}

    VmState vmState;
    VmOpState vmOpstate;

    bool operator()(const HamMigrateVmInfo& hamMigrateVmInfo)
    {
        return hamMigrateVmInfo.vmState == vmState && hamMigrateVmInfo.vmOpState == vmOpstate;
    }
};

void mock_migrate_fail_without_rollback()
{
    UbseIpcMessage req{};
    UbseByteBuffer reqTmp{};
    std::string borrowJson;
    ReadJsonFile("borrowInfo.json", borrowJson);
    HttpUtil::ToUbseByteBuffer(borrowJson, reqTmp);
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;

    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo).expects(never());
    MOCKER(HamMigrate::EnterClearQueue, void(HamMigrateVmInfo & hamMigrateVmInfo, const bool& isUpdate))
        .expects(never());
    MOCKER(HamMigrate::EnterClearQueue, void(std::vector<HamMigrateVmInfo> & hamMigrateVmInfos, const bool& isUpdate))
        .expects(never());

    UbseRequestContext context;
    HamMigrate::HamMigrateNorth(req, context);

    EXPECT_EQ(GetSendResponseString(), "");
    freeResponse();
}

void mock_migrate_fail_clear_success(uint64_t sleep_ms)
{
    UbseIpcMessage req{};
    UbseByteBuffer reqTmp{};
    UbseByteBuffer resp{};
    std::string clearJson = R"({"action": "clear", "type": 2, "srcHostname": "Node0", "srcPid": 123})";
    HttpUtil::ToUbseByteBuffer(clearJson, reqTmp);
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;

    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(UbseNodeGetNodeIdByHostname));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(invoke(GetHamMigrateVmInfoBorrow));

    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckVmInfo(VmState::BORROWED_NOMIGRATE, VmOpState::BORROWED_ADDRESS)))
        .will(returnValue(VM_OK))
        .id("0");
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckVmInfo(VmState::BORROWED_NOMIGRATE, VmOpState::PROCESS_TRACKING)))
        .after("0")
        .will(returnValue(VM_OK))
        .id("1");
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckVmInfo(VmState::BORROWED_NOMIGRATE, VmOpState::DISABLE_PROCESS_MIGRATE)))
        .after("1")
        .will(returnValue(VM_OK))
        .id("2");
    MOCKER(HamMigrateVmInfoStorage::DelHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckNodeId(NODE)), checkWith(CheckPid(PID)))
        .after("2")
        .will(returnValue(VM_OK))
        .id("3");

    gClearThread = std::thread(&HamMigrate::ClearQueueOperation);

    HamMigrateVmInfo hamMigrateVmInfo;
    hamMigrateVmInfo.nodeId = NODE;
    hamMigrateVmInfo.pid = PID;
    hamMigrateVmInfo.timeout = system_clock::now() + minutes(WAIT_TIME);
    HamMigrate::EnterClearQueue(hamMigrateVmInfo);

    UbseRequestContext context;
    HamMigrate::HamMigrateNorth(req, context);
    RespInfo respInfo;
    respInfo.code = static_cast<int>(UBSE_HTTP_STATUS_CODE_OK);
    EXPECT_EQ(GetSendResponseString().substr(0, GetSendResponseString().length() - 1), respInfo.ToJson());
    freeResponse();
    std::this_thread::sleep_for(milliseconds(sleep_ms));
    HamMigrate::Stop();
}

void mock_noborrow_migrate_fail_clear_success(uint64_t sleep_ms)
{
    UbseIpcMessage req{};
    UbseByteBuffer reqTmp{};
    UbseByteBuffer resp{};
    std::string clearJson = R"({"action": "clear", "type": 2, "srcHostname": "Node0", "srcPid": 123})";
    setUbseByteBuffer(clearJson, reqTmp);
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;

    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(UbseNodeGetNodeIdByHostname));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(invoke(GetHamMigrateVmInfoNoBorrow));
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckVmInfo(VmState::NOBORROW_NOMIGRATE, VmOpState::BORROWED_ADDRESS)))
        .will(returnValue(VM_OK))
        .id("0");
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckVmInfo(VmState::NOBORROW_NOMIGRATE, VmOpState::PROCESS_TRACKING)))
        .after("0")
        .will(returnValue(VM_OK))
        .id("1");
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckVmInfo(VmState::NOBORROW_NOMIGRATE, VmOpState::NOPE)))
        .after("1")
        .will(returnValue(VM_OK))
        .id("2");
    MOCKER(HamMigrateVmInfoStorage::DelHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckNodeId(NODE)), checkWith(CheckPid(PID)))
        .after("2")
        .will(returnValue(VM_OK))
        .id("3");

    gClearThread = std::thread(&HamMigrate::ClearQueueOperation);

    HamMigrateVmInfo hamMigrateVmInfo;
    hamMigrateVmInfo.nodeId = NODE;
    hamMigrateVmInfo.pid = PID;
    hamMigrateVmInfo.timeout = system_clock::now() + minutes(WAIT_TIME);
    HamMigrate::EnterClearQueue(hamMigrateVmInfo);

    UbseRequestContext context;
    HamMigrate::HamMigrateNorth(req, context);
    RespInfo respInfo;
    respInfo.code = static_cast<int>(UBSE_HTTP_STATUS_CODE_OK);
    EXPECT_EQ(GetSendResponseString().substr(0, GetSendResponseString().length() - 1), respInfo.ToJson());
    freeResponse();
    std::this_thread::sleep_for(milliseconds(sleep_ms));
    HamMigrate::Stop();
}

/*
 * Borrow_EnableProcessMigrate_failed
 * 3. code=500
 */

TEST_F(TestHamMigrate, Borrow_EnableProcessMigrate_failed)
{
    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(UbseNodeGetNodeIdByHostname));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(returnValue(VM_ERROR));
    MOCKER(ResourceQuery::GetLocalHostVmDomainInfo).stubs().will(invoke(GetHostVmDomainInfoBorrow));
    MOCKER(HttpUtil::EnableProcessMigrate).stubs().will(returnValue(VM_ERROR));
    mock_migrate_fail_without_rollback();
}

/*
* Borrow_AddProcessTracking_failed
* 3. code=500
* code=500
*/

constexpr int64_t srcPid = 123;

std::unordered_map<int16_t, mempooling::VmDomainNumaInfo> globalNumaMemInfoBorrow = {{
                                                                                         0,
                                                                                         {0, 0, 0, 0, false},
                                                                                     },
                                                                                     {
                                                                                         1,
                                                                                         {1, 1, 1, 1, true},
                                                                                     }};

VmResult MockGetVmDomainInfosFromGlobalOne(HostVmDomainInfo& hostVmDomainInfo)
{
    VmDomainInfo vmDomainInfo{.remoteUsedMem = 1, .pid = srcPid};
    vmDomainInfo.numaMemInfo = globalNumaMemInfoBorrow;
    hostVmDomainInfo.vmDomainInfos.push_back(vmDomainInfo);
    return VM_OK;
}

std::unordered_map<int16_t, mempooling::VmDomainNumaInfo> globalNumaMemInfoNoBorrow = {{0, {0, 0, 0, 0, true}}};

VmResult MockGetVmDomainInfosFromGlobalZero(HostVmDomainInfo& hostVmDomainInfo)
{
    VmDomainInfo vmDomainInfo{.remoteUsedMem = 0, .pid = srcPid};
    vmDomainInfo.numaMemInfo = globalNumaMemInfoNoBorrow;
    hostVmDomainInfo.vmDomainInfos.push_back(vmDomainInfo);
    return VM_OK;
}

TEST_F(TestHamMigrate, Borrow_AddProcessTracking_failed)
{
    UbseIpcMessage req{};
    UbseByteBuffer reqTmp{};
    std::string borrowJson;
    ReadJsonFile("borrowInfo.json", borrowJson);
    HttpUtil::ToUbseByteBuffer(borrowJson, reqTmp);
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;

    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(UbseNodeGetNodeIdByHostname));
    MOCKER(ResourceQuery::GetVmDomainInfosFromGlobal).stubs().will(invoke(MockGetVmDomainInfosFromGlobalOne));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(returnValue(VM_ERROR));
    MOCKER(ResourceQuery::GetLocalHostVmDomainInfo).stubs().will(invoke(GetHostVmDomainInfoBorrow));
    MOCKER(HttpUtil::EnableProcessMigrate).stubs().will(returnValue(VM_OK));
    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_ERROR));

    gClearThread = std::thread(&HamMigrate::ClearQueueOperation);

    UbseRequestContext context;
    HamMigrate::HamMigrateNorth(req, context);
    EXPECT_EQ(GetSendResponseString(), "");
    freeResponse();
    std::this_thread::sleep_for(milliseconds(CLEAR_WAIT_TIME));
    HamMigrate::Stop();
}

/*
* Borrow_BorrowAddress_failed
* 3. code=500
*/

TEST_F(TestHamMigrate, Borrow_BorrowAddress_failed)
{
    UbseIpcMessage req{};
    UbseByteBuffer reqTmp{};
    std::string borrowJson;
    ReadJsonFile("borrowInfo.json", borrowJson);
    HttpUtil::ToUbseByteBuffer(borrowJson, reqTmp);
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;

    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(UbseNodeGetNodeIdByHostname));
    MOCKER(ResourceQuery::GetVmDomainInfosFromGlobal).stubs().will(invoke(MockGetVmDomainInfosFromGlobalOne));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(returnValue(VM_ERROR));
    MOCKER(ResourceQuery::GetLocalHostVmDomainInfo).stubs().will(invoke(GetHostVmDomainInfoBorrow));
    MOCKER(HttpUtil::EnableProcessMigrate).stubs().will(returnValue(VM_OK));
    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::DoUbseBorrowAddress).stubs().will(returnValue(VM_ERROR));
    MOCKER(HamMigrate::CheckPid).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(atLeast(1))
        .with(checkWith(CheckVmInfo(VmState::BORROWED_NOMIGRATE, VmOpState::DISABLE_PROCESS_MIGRATE)))
        .will(returnValue(VM_OK))
        .id("0");

    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(atLeast(1))
        .with(checkWith(CheckVmInfo(VmState::BORROWED_NOMIGRATE, VmOpState::PROCESS_TRACKING)))
        .after("0")
        .will(returnValue(VM_OK))
        .id("1");

    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(atLeast(1))
        .with(checkWith(CheckVmInfo(VmState::BORROWED_NOMIGRATE, VmOpState::BORROWED_ADDRESS)))
        .after("1")
        .will(returnValue(VM_OK))
        .id("2");

    MOCKER(HamMigrate::EnterClearQueue, void(HamMigrateVmInfo & hamMigrateVmInfo, const bool& isUpdate))
        .expects(atLeast(1))
        .with(checkWith(CheckVmInfo(VmState::BORROWED_NOMIGRATE, VmOpState::BORROWED_ADDRESS)));

    gClearThread = std::thread(&HamMigrate::ClearQueueOperation);

    UbseRequestContext context;
    HamMigrate::HamMigrateNorth(req, context);
    EXPECT_EQ(GetSendResponseString(), "");
    freeResponse();
    std::this_thread::sleep_for(milliseconds(CLEAR_WAIT_TIME));
    HamMigrate::Stop();
}

/*
* Borrow_httpSend_failed
* E2. code=500
*/

TEST_F(TestHamMigrate, Borrow_httpSend_failed)
{
    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(UbseNodeGetNodeIdByHostname));
    MOCKER(ResourceQuery::GetVmDomainInfosFromGlobal).stubs().will(invoke(MockGetVmDomainInfosFromGlobalOne));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(returnValue(VM_ERROR));
    MOCKER(ResourceQuery::GetLocalHostVmDomainInfo).stubs().will(invoke(GetHostVmDomainInfoBorrow));
    mock_migrate_fail_without_rollback();
}

/*
* Borrow_ExportQuery_failed
* E2. code=500
*/

TEST_F(TestHamMigrate, Borrow_ExportQuery_failed)
{
    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(UbseNodeGetNodeIdByHostname));
    MOCKER(ResourceQuery::GetVmDomainInfosFromGlobal).stubs().will(invoke(MockGetVmDomainInfosFromGlobalOne));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(returnValue(VM_ERROR));
    mock_migrate_fail_without_rollback();
}

/*
* Borrow_SyncData_failed
* E2. code=500
*/

TEST_F(TestHamMigrate, Borrow_SyncData_failed)
{
    UbseIpcMessage req{};
    UbseByteBuffer reqTmp{};
    std::string borrowJson;
    ReadJsonFile("borrowInfo.json", borrowJson);
    HttpUtil::ToUbseByteBuffer(borrowJson, reqTmp);
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;

    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(UbseNodeGetNodeIdByHostname));
    MOCKER(ResourceQuery::GetVmDomainInfosFromGlobal).stubs().will(invoke(MockGetVmDomainInfosFromGlobalOne));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(returnValue(VM_ERROR));
    MOCKER(ResourceQuery::GetLocalHostVmDomainInfo).stubs().will(invoke(GetHostVmDomainInfoBorrow));
    MOCKER(HttpUtil::EnableProcessMigrate).expects(atLeast(1)).will(returnValue(VM_OK));
    MOCKER(UbseStoragePutData).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::CheckPid).stubs().will(returnValue(VM_OK));

    gClearThread = std::thread(&HamMigrate::ClearQueueOperation);

    UbseRequestContext context;
    HamMigrate::HamMigrateNorth(req, context);
    EXPECT_EQ(GetSendResponseString(), "");
    freeResponse();
    std::this_thread::sleep_for(milliseconds(CLEAR_WAIT_TIME));

    std::vector<HamMigrateVmInfo> hamMigrateVmInfos;
    HamMigrateVmInfoStorage::GetHamMigrateVmInfos(NODE, hamMigrateVmInfos);
    EXPECT_TRUE(hamMigrateVmInfos.empty());
    HamMigrate::Stop();
}

/*
* Borrow_success
*/

TEST_F(TestHamMigrate, Borrow_success)
{
    UbseIpcMessage req{};
    UbseByteBuffer reqTmp{};
    std::string borrowJson;
    ReadJsonFile("borrowInfo.json", borrowJson);
    HttpUtil::ToUbseByteBuffer(borrowJson, reqTmp);
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;

    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(UbseNodeGetNodeIdByHostname));
    MOCKER(ResourceQuery::GetVmDomainInfosFromGlobal).stubs().will(invoke(MockGetVmDomainInfosFromGlobalOne));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(returnValue(VM_ERROR));
    MOCKER(ResourceQuery::GetLocalHostVmDomainInfo).stubs().will(invoke(GetHostVmDomainInfoBorrow));
    MOCKER(HttpUtil::EnableProcessMigrate).stubs().will(returnValue(VM_OK));
    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::DoUbseBorrowAddress).stubs().will(invoke(DoUbseBorrowAddress));
    MOCKER(HamMigrate::CheckPid).stubs().will(returnValue(VM_OK));

    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(atLeast(1))
        .with(checkWith(CheckVmInfo(VmState::BORROWED_NOMIGRATE, VmOpState::DISABLE_PROCESS_MIGRATE)))
        .will(returnValue(VM_OK))
        .id("0");
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(atLeast(1))
        .with(checkWith(CheckVmInfo(VmState::BORROWED_NOMIGRATE, VmOpState::PROCESS_TRACKING)))
        .after("0")
        .will(returnValue(VM_OK))
        .id("1");
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(atLeast(1))
        .with(checkWith(CheckVmInfo(VmState::BORROWED_NOMIGRATE, VmOpState::BORROWED_ADDRESS)))
        .after("1")
        .will(returnValue(VM_OK))
        .id("2");

    UbseRequestContext context;
    HamMigrate::HamMigrateNorth(req, context);
    BorrowResponse borrowResponse;
    borrowResponse.name = "Node0/0/0";
    std::vector<int16_t> numaList;
    numaList.emplace_back(NUMAID_ONE);
    numaList.emplace_back(NUMAID_TWO);
    borrowResponse.numaIds = numaList;
    borrowResponse.scna = 1;
    RespInfo respInfo;
    respInfo.code = static_cast<int>(UBSE_HTTP_STATUS_CODE_OK);
    respInfo.message = borrowResponse.ToJson();
    EXPECT_EQ(GetSendResponseString().substr(0, GetSendResponseString().length() - 1), respInfo.ToJson());
    freeResponse();
}

TEST_F(TestHamMigrate, Borrow_CheckPid_Failed)
{
    UbseIpcMessage req{};
    UbseByteBuffer reqTmp{};
    std::string borrowJson;
    ReadJsonFile("borrowInfo.json", borrowJson);
    HttpUtil::ToUbseByteBuffer(borrowJson, reqTmp);
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;

    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(UbseNodeGetNodeIdByHostname));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(returnValue(VM_ERROR));
    MOCKER(HamMigrate::CheckPid).stubs().will(returnValue(VM_ERROR));
    UbseRequestContext context;
    HamMigrate::HamMigrateNorth(req, context);
    EXPECT_EQ(GetSendResponseString(), "");
    freeResponse();
}

/*
* Migrate_success_clear_success
* 3. code=200
*/

TEST_F(TestHamMigrate, Migrate_success_clear_success)
{
    UbseIpcMessage req{};
    UbseByteBuffer reqTmp{};
    std::string clearJson = R"({"action": "clear", "type": 1, "srcHostname": "Node0", "srcPid": 123})";
    setUbseByteBuffer(clearJson, reqTmp);
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;

    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(UbseNodeGetNodeIdByHostname));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(invoke(GetHamMigrateVmInfoBorrow));
    MOCKER(HttpUtil::EnableProcessMigrate).stubs().will(returnValue(VM_OK));
    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::UbseRollbackBorrowAddress).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::CheckPid).stubs().will(returnValue(VM_OK));

    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckVmInfo(VmState::BORROWED_MIGRATED, VmOpState::BORROWED_ADDRESS)))
        .will(returnValue(VM_OK))
        .id("0");

    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckVmInfo(VmState::BORROWED_MIGRATED, VmOpState::PROCESS_TRACKING)))
        .after("0")
        .will(returnValue(VM_OK))
        .id("1");

    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckVmInfo(VmState::BORROWED_MIGRATED, VmOpState::NOPE)))
        .after("1")
        .will(returnValue(VM_OK))
        .id("2");

    MOCKER(HamMigrateVmInfoStorage::DelHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckNodeId(NODE)), checkWith(CheckPid(PID)))
        .after("2")
        .will(returnValue(VM_OK))
        .id("3");

    HamMigrateVmInfo hamMigrateVmInfo;
    hamMigrateVmInfo.nodeId = NODE;
    hamMigrateVmInfo.pid = PID;
    hamMigrateVmInfo.timeout = system_clock::now() + minutes(WAIT_TIME);
    HamMigrate::EnterClearQueue(hamMigrateVmInfo);

    gClearThread = std::thread(&HamMigrate::ClearQueueOperation);

    UbseRequestContext context;
    HamMigrate::HamMigrateNorth(req, context);
    RespInfo respInfo;
    respInfo.code = static_cast<int>(UBSE_HTTP_STATUS_CODE_OK);
    EXPECT_EQ(GetSendResponseString().substr(0, GetSendResponseString().length() - 1), respInfo.ToJson());
    freeResponse();
    std::this_thread::sleep_for(milliseconds(CLEAR_WAIT_TIME));
    HamMigrate::Stop();
}

/*
* Migrate_fail_returnMem_fail_retry_success
*/

TEST_F(TestHamMigrate, Migrate_fail_returnMem_fail_retry_success)
{
    MOCKER(HamMigrate::UbseRollbackBorrowAddress).stubs().will(returnValue(VM_ERROR)).then(returnValue(VM_OK));
    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HttpUtil::EnableProcessMigrate).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::CheckPid).stubs().will(returnValue(VM_OK));
    mock_migrate_fail_clear_success(WAIT_TIME * CLEAR_WAIT_TIME);
}

/*
* Migrate_fail_AddProcessTracking_fail_retry_success
*/

TEST_F(TestHamMigrate, Migrate_fail_AddProcessTracking_fail_retry_success)
{
    MOCKER(HamMigrate::UbseRollbackBorrowAddress).stubs().will(returnValue(VM_OK));
    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_ERROR)).then(returnValue(VM_OK));
    MOCKER(HttpUtil::EnableProcessMigrate).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::CheckPid).stubs().will(returnValue(VM_OK));
    mock_migrate_fail_clear_success(WAIT_TIME * CLEAR_WAIT_TIME);
}

/*
* Migrate_fail_EnableProcessMigrate_fail_retry_success
*/

TEST_F(TestHamMigrate, Migrate_fail_EnableProcessMigrate_fail_retry_success)
{
    MOCKER(HamMigrate::UbseRollbackBorrowAddress).stubs().will(returnValue(VM_OK));
    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HttpUtil::EnableProcessMigrate).stubs().will(returnValue(VM_ERROR)).then(returnValue(VM_OK));
    MOCKER(HamMigrate::CheckPid).stubs().will(returnValue(VM_OK));
    mock_migrate_fail_clear_success(WAIT_TIME * CLEAR_WAIT_TIME);
}

/*
* Migrate_fail_clear_success
* 3. code=200
*/

TEST_F(TestHamMigrate, Migrate_fail_clear_success)
{
    MOCKER(HttpUtil::EnableProcessMigrate).stubs().will(returnValue(VM_OK));
    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::UbseRollbackBorrowAddress).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::CheckPid).stubs().will(returnValue(VM_OK));
    mock_migrate_fail_clear_success(CLEAR_WAIT_TIME);
}

/*
* NoBorrow_BorrowAddress_failed
* 3. code=500
*/

TEST_F(TestHamMigrate, NoBorrow_BorrowAddress_failed)
{
    UbseIpcMessage req{};
    UbseByteBuffer reqTmp{};
    std::string borrowJson;
    ReadJsonFile("borrowInfo.json", borrowJson);
    HttpUtil::ToUbseByteBuffer(borrowJson, reqTmp);
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;

    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(UbseNodeGetNodeIdByHostname));
    MOCKER(ResourceQuery::GetVmDomainInfosFromGlobal).stubs().will(invoke(MockGetVmDomainInfosFromGlobalZero));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(returnValue(VM_ERROR));
    MOCKER(ResourceQuery::GetLocalHostVmDomainInfo).stubs().will(invoke(GetHostVmDomainInfoNoBorrow));
    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::DoUbseBorrowAddress).stubs().will(returnValue(VM_ERROR));
    MOCKER(HamMigrate::DoProcessMigrate).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::CheckPid).stubs().will(returnValue(VM_OK));

    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(atLeast(1))
        .with(checkWith(CheckVmInfo(VmState::NOBORROW_NOMIGRATE, VmOpState::PROCESS_TRACKING)))
        .will(returnValue(VM_OK))
        .id("1");

    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(atLeast(1))
        .with(checkWith(CheckVmInfo(VmState::NOBORROW_NOMIGRATE, VmOpState::BORROWED_ADDRESS)))
        .will(returnValue(VM_OK))
        .id("1");

    MOCKER(HamMigrate::EnterClearQueue, void(HamMigrateVmInfo & hamMigrateVmInfo, const bool& isUpdate))
        .expects(atLeast(1))
        .with(checkWith(CheckVmInfo(VmState::NOBORROW_NOMIGRATE, VmOpState::BORROWED_ADDRESS)));

    gClearThread = std::thread(&HamMigrate::ClearQueueOperation);

    UbseRequestContext context;
    HamMigrate::HamMigrateNorth(req, context);
    EXPECT_EQ(GetSendResponseString(), "");
    freeResponse();
    HamMigrate::Stop();
}

/*
* NoBorrow_Borrow_success
*/

TEST_F(TestHamMigrate, NoBorrow_Borrow_success)
{
    UbseIpcMessage req{};
    UbseByteBuffer reqTmp{};
    std::string borrowJson;
    ReadJsonFile("borrowInfo.json", borrowJson);
    HttpUtil::ToUbseByteBuffer(borrowJson, reqTmp);
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;

    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(UbseNodeGetNodeIdByHostname));
    MOCKER(ResourceQuery::GetVmDomainInfosFromGlobal).stubs().will(invoke(MockGetVmDomainInfosFromGlobalZero));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(returnValue(VM_ERROR));
    MOCKER(ResourceQuery::GetLocalHostVmDomainInfo).stubs().will(invoke(GetHostVmDomainInfoNoBorrow));
    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::DoUbseBorrowAddress).stubs().will(invoke(DoUbseBorrowAddress));
    MOCKER(HamMigrate::DoProcessMigrate).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::CheckPid).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(atLeast(1))
        .with(checkWith(CheckVmInfo(VmState::NOBORROW_NOMIGRATE, VmOpState::PROCESS_TRACKING)))
        .will(returnValue(VM_OK))
        .id("1");
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(atLeast(1))
        .with(checkWith(CheckVmInfo(VmState::NOBORROW_NOMIGRATE, VmOpState::BORROWED_ADDRESS)))
        .after("1")
        .will(returnValue(VM_OK))
        .id("2");

    gClearThread = std::thread(&HamMigrate::ClearQueueOperation);

    UbseRequestContext context;
    HamMigrate::HamMigrateNorth(req, context);
    BorrowResponse borrowResponse;
    borrowResponse.name = "Node0/0/0";
    std::vector<int16_t> numaList;
    numaList.emplace_back(NUMAID_ONE);
    numaList.emplace_back(NUMAID_TWO);
    borrowResponse.numaIds = numaList;
    borrowResponse.scna = 1;
    RespInfo respInfo;
    respInfo.code = static_cast<int>(UBSE_HTTP_STATUS_CODE_OK);
    respInfo.message = borrowResponse.ToJson();
    EXPECT_EQ(GetSendResponseString().substr(0, GetSendResponseString().length() - 1), respInfo.ToJson());
    freeResponse();
    HamMigrate::Stop();
}

/*
* NoBorrow_Migrate_success_clear_success
* 3. code=200
*/

TEST_F(TestHamMigrate, NoBorrow_Migrate_success_clear_success)
{
    UbseIpcMessage req{};
    UbseByteBuffer reqTmp{};
    std::string clearJson = R"({"action": "clear", "type": 1, "srcHostname": "Node0", "srcPid": 123})";
    setUbseByteBuffer(clearJson, reqTmp);
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;

    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(UbseNodeGetNodeIdByHostname));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(invoke(GetHamMigrateVmInfoNoBorrow));
    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::UbseRollbackBorrowAddress).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::CheckPid).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckVmInfo(VmState::NOBORROW_MIGRATED, VmOpState::BORROWED_ADDRESS)))
        .will(returnValue(VM_OK))
        .id("0");
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckVmInfo(VmState::NOBORROW_MIGRATED, VmOpState::PROCESS_TRACKING)))
        .after("0")
        .will(returnValue(VM_OK))
        .id("1");
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckVmInfo(VmState::NOBORROW_MIGRATED, VmOpState::NOPE)))
        .after("1")
        .will(returnValue(VM_OK))
        .id("2");
    MOCKER(HamMigrateVmInfoStorage::DelHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckNodeId(NODE)), checkWith(CheckPid(PID)))
        .after("2")
        .will(returnValue(VM_OK))
        .id("3");

    gClearThread = std::thread(&HamMigrate::ClearQueueOperation);
    HamMigrateVmInfo hamMigrateVmInfo;
    hamMigrateVmInfo.nodeId = NODE;
    hamMigrateVmInfo.pid = PID;
    hamMigrateVmInfo.timeout = system_clock::now() + minutes(WAIT_TIME);
    HamMigrate::EnterClearQueue(hamMigrateVmInfo);

    UbseRequestContext context;
    HamMigrate::HamMigrateNorth(req, context);
    RespInfo respInfo;
    respInfo.code = static_cast<int>(UBSE_HTTP_STATUS_CODE_OK);
    EXPECT_EQ(GetSendResponseString().substr(0, GetSendResponseString().length() - 1), respInfo.ToJson());
    freeResponse();
    std::this_thread::sleep_for(milliseconds(CLEAR_WAIT_TIME));
    HamMigrate::Stop();
}

/*
* NoBorrow_Migrate_fail_returnMem_fail_retry_success
*/

TEST_F(TestHamMigrate, NoBorrow_Migrate_fail_returnMem_fail_retry_success)
{
    MOCKER(HamMigrate::UbseRollbackBorrowAddress).stubs().will(returnValue(VM_ERROR)).then(returnValue(VM_OK));
    MOCKER(HttpUtil::RemoveProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::CheckPid).stubs().will(returnValue(VM_OK));
    mock_noborrow_migrate_fail_clear_success(WAIT_TIME * CLEAR_WAIT_TIME);
}

/*
* NoBorrow_Migrate_fail_RemoveProcessTracking_fail_retry_success
*/

TEST_F(TestHamMigrate, NoBorrow_Migrate_fail_RemoveProcessTracking_fail_retry_success)
{
    MOCKER(HamMigrate::UbseRollbackBorrowAddress).stubs().will(returnValue(VM_OK));
    MOCKER(HttpUtil::RemoveProcessTracking).stubs().will(returnValue(VM_ERROR)).then(returnValue(VM_OK));
    MOCKER(HamMigrate::CheckPid).stubs().will(returnValue(VM_OK));
    mock_noborrow_migrate_fail_clear_success(WAIT_TIME * CLEAR_WAIT_TIME);
}

/*
* NoBorrow_Migrate_fail_clear_success
* 3. code=200
*/

TEST_F(TestHamMigrate, NoBorrow_Migrate_fail_clear_success)
{
    MOCKER(HttpUtil::RemoveProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::UbseRollbackBorrowAddress).stubs().will(returnValue(VM_OK));
    mock_noborrow_migrate_fail_clear_success(CLEAR_WAIT_TIME);
}

/*
* restart_clear_success
* 3. code=200
*/

TEST_F(TestHamMigrate, restart_clear_success)
{
    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(UbseNodeGetNodeIdByHostname));
    MOCKER(HamMigrateVmInfoStorage::GetAllHamMigrateVmInfos).reset();
    MOCKER(HamMigrateVmInfoStorage::GetAllHamMigrateVmInfos).stubs().will(invoke(GetAllHamMigrateVmInfos));
    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HttpUtil::RemoveProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HttpUtil::EnableProcessMigrate).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::UbseRollbackBorrowAddress).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckVmInfo(VmState::BORROWED_NOMIGRATE, VmOpState::PROCESS_TRACKING)))
        .will(returnValue(VM_OK))
        .id("1");

    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckVmInfo(VmState::BORROWED_NOMIGRATE, VmOpState::DISABLE_PROCESS_MIGRATE)))
        .after("1")
        .will(returnValue(VM_OK))
        .id("2");

    MOCKER(HamMigrateVmInfoStorage::DelHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckNodeId(NODE)), checkWith(CheckPid(PID)))
        .after("2")
        .will(returnValue(VM_OK))
        .id("3");

    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckVmInfo(VmState::NOBORROW_NOMIGRATE, VmOpState::PROCESS_TRACKING)))
        .after("3")
        .will(returnValue(VM_OK))
        .id("4");

    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckVmInfo(VmState::NOBORROW_NOMIGRATE, VmOpState::NOPE)))
        .after("4")
        .will(returnValue(VM_OK))
        .id("5");

    MOCKER(HamMigrateVmInfoStorage::DelHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(CheckNodeId(NODE)), checkWith(CheckPid(DST_PID)))
        .after("5")
        .will(returnValue(VM_OK))
        .id("6");

    gClearThread = std::thread(&HamMigrate::ClearQueueOperation);

    std::this_thread::sleep_for(milliseconds(CLEAR_WAIT_TIME));
    HamMigrate::Stop();
}

/*
* libvirt_restart_clear_success
* 2. code=200
*/

TEST_F(TestHamMigrate, libvirt_restart_clear_success)
{
    UbseIpcMessage req{};
    UbseByteBuffer reqTmp{};
    UbseByteBuffer resp{};
    std::string clearJson = R"({"action": "clear", "type": 0, "srcHostname": "Node0"})";
    setUbseByteBuffer(clearJson, reqTmp);
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;

    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(UbseNodeGetNodeIdByHostname));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfos).stubs().will(invoke(GetHamMigrateVmInfos));
    MOCKER(HamMigrateVmInfoStorage::GetAllHamMigrateVmInfos).reset();
    MOCKER(HamMigrateVmInfoStorage::GetAllHamMigrateVmInfos).stubs().will(invoke(GetAllHamMigrateVmInfos));
    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HttpUtil::RemoveProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HttpUtil::EnableProcessMigrate).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::UbseRollbackBorrowAddress).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::CheckPid).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrateVmInfoStorage::DelHamMigrateVmInfo)
        .expects(atLeast(1))
        .with(checkWith(CheckNodeId(NODE)), checkWith(CheckPid(PID)))
        .will(returnValue(VM_OK));
    MOCKER(HamMigrateVmInfoStorage::DelHamMigrateVmInfo)
        .expects(atLeast(1))
        .with(checkWith(CheckNodeId(NODE)), checkWith(CheckPid(DST_PID)))
        .will(returnValue(VM_OK));

    gClearThread = std::thread(&HamMigrate::ClearQueueOperation);

    UbseRequestContext context;
    HamMigrate::HamMigrateNorth(req, context);
    RespInfo respInfo;
    respInfo.code = static_cast<int>(UBSE_HTTP_STATUS_CODE_OK);
    EXPECT_EQ(GetSendResponseString().substr(0, GetSendResponseString().length() - 1), respInfo.ToJson());
    freeResponse();
    std::this_thread::sleep_for(milliseconds(CLEAR_WAIT_TIME));
    HamMigrate::Stop();
}

/*
 * start_stop
 */

TEST_F(TestHamMigrate, start_stop)
{
    MOCKER(RegisterIpcHandler).stubs().will(returnValue(VM_OK));
    auto ret = HamMigrate::Start();
    EXPECT_NE(ret, VM_OK);
    MOCKER(com::UbseRegRpcService).stubs().will(returnValue(VM_OK));
    MOCKER(RegisterAlarmFaultHandler, uint32_t(ALARM_FAULT_TYPE alarmFaultEvent, std::string name,
                                               AlarmFaultHandler handler, AlarmHandlerPriority priority))
        .stubs()
        .will(returnValue(VM_ERROR));
    ret = HamMigrate::Start();
    EXPECT_NE(ret, VM_OK);
    MOCKER(RegisterAlarmFaultHandler, uint32_t(ALARM_FAULT_TYPE alarmFaultEvent, std::string name,
                                               AlarmFaultHandler handler, AlarmHandlerPriority priority))
        .reset();
    MOCKER(RegisterAlarmFaultHandler, uint32_t(ALARM_FAULT_TYPE alarmFaultEvent, std::string name,
                                               AlarmFaultHandler handler, AlarmHandlerPriority priority))
        .stubs()
        .will(returnValue(VM_OK));
    MOCKER(RegisterIpcHandler).stubs().will(returnValue(VM_OK));
    ret = HamMigrate::Start();
    EXPECT_EQ(ret, VM_OK);
    HamMigrateVmInfo hamMigrateVmInfo;
    hamMigrateVmInfo.nodeId = NODE;
    hamMigrateVmInfo.pid = PID;
    hamMigrateVmInfo.vmOpState = VmOpState::BORROWED_ADDRESS;
    HamMigrate::EnterClearQueue(hamMigrateVmInfo);
    ret = HamMigrate::Run();
    EXPECT_EQ(ret, VM_OK);
    ret = HamMigrate::Stop();
    VmMigrateHandler::Stop();
    std::this_thread::sleep_for(milliseconds(CLEAR_WAIT_TIME));
    EXPECT_EQ(ret, VM_OK);
}

/*
 * HamMigrateNorth
 */

TEST_F(TestHamMigrate, HamMigrateNorth)
{
    UbseIpcMessage req{};
    UbseByteBuffer reqTmp{};
    UbseByteBuffer resp{};
    std::string reJson = "hello world";
    setUbseByteBuffer(reJson, reqTmp);
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;
    UbseRequestContext context;
    HamMigrate::HamMigrateNorth(req, context);
    RespInfo respInfo;
    respInfo.code = static_cast<int>(UBSE_HTTP_STATUS_CODE_INTERNAL_SVR_ERR);
    std::string respString{resp.data, resp.data + resp.len};
    EXPECT_EQ(GetSendResponseString(), "");
    freeResponse();

    reJson = "{}";
    setUbseByteBuffer(reJson, reqTmp);
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;
    HamMigrate::HamMigrateNorth(req, context);
    std::string respErrorString{resp.data, resp.data + resp.len};
    EXPECT_EQ(GetSendResponseString(), "");
    freeResponse();

    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(invoke(GetHamMigrateVmInfoNoBorrow));
    reJson = R"({"action": "borrow", "srcHostname": "Node0", "srcPid": 123})";
    setUbseByteBuffer(reJson, reqTmp);
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;
    HamMigrate::HamMigrateNorth(req, context);
    std::string respBorrowString{resp.data, resp.data + resp.len};
    EXPECT_EQ(GetSendResponseString(), "");
    freeResponse();
}

TEST_F(TestHamMigrate, HasTask)
{
    UbseIpcMessage req{};
    UbseByteBuffer reqTmp{};
    std::string borrowJson;
    ReadJsonFile("borrowInfo.json", borrowJson);
    HttpUtil::ToUbseByteBuffer(borrowJson, reqTmp);
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;

    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(UbseNodeGetNodeIdByHostname));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(returnValue(VM_OK));
    UbseRequestContext context;
    HamMigrate::HamMigrateNorth(req, context);
    RespInfo respInfo;
    respInfo.code = 500;
    EXPECT_EQ(GetSendResponseString(), "");
    freeResponse();
}

TEST_F(TestHamMigrate, HamMigrateCancel)
{
    std::string uuid = "abcd-1234";
    std::string uuid_expect;
    UbseByteBuffer req{};
    UbseByteBuffer resp{};
    LibvirtHelper::GetInstance().DeInit();
    HttpUtil::ToUbseByteBuffer(uuid, req);
    HamMigrate::HamMigrateCancel(req, resp);
}

void MockGetHamMigrateVmInfosByDstNodeIdForCancel(const std::string& dstNodeId, std::vector<HamMigrateVmInfo>& infos)
{
    HamMigrateVmInfo info{};
    info.uuid = "test-uuid-1234";
    info.dstNodeId = dstNodeId;
    infos.push_back(info);
}

TEST_F(TestHamMigrate, HamMigrateCancel_PersistsPanicOnSuccess)
{
    std::string uuid = "abcd-1234";
    UbseByteBuffer req{};
    UbseByteBuffer resp{};
    HttpUtil::ToUbseByteBuffer(uuid, req);

    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfosByDstNodeId)
        .stubs()
        .will(invoke(MockGetHamMigrateVmInfosByDstNodeIdForCancel));
    MOCKER(&LibvirtHelper::DomainAbortJobFlags).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo).expects(once()).will(returnValue(VM_OK));

    HamMigrate::HamMigrateCancel(req, resp);

    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfosByDstNodeId).reset();
    MOCKER(&LibvirtHelper::DomainAbortJobFlags).reset();
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo).reset();
}

TEST_F(TestHamMigrate, HamMigrateCancelReply)
{
    UbseByteBuffer resp;
    std::string uuid = "abcd-1234";
    HamMigrate::HamMigrateCancelReply(nullptr, resp, VM_ERROR);
    HamMigrate::HamMigrateCancelReply(nullptr, resp, VM_OK);
    HttpUtil::SetResp(resp, VM_OK, uuid);
    HamMigrate::HamMigrateCancelReply(nullptr, resp, VM_OK);
}

TEST_F(TestHamMigrate, PanicEventHandler)
{
    auto panicEvent = NUMAID_ONE;
    std::string node = "Node2";
    MOCKER(UbseGetAddrMemDebtInfoWithNode).stubs().will(returnValue(UBSE_OK));
    auto ret = HamMigrate::PanicEventHandler(panicEvent, node);
    EXPECT_EQ(ret, VM_OK);
    MOCKER(UbseGetAddrMemDebtInfoWithNode).reset();
    MOCKER(UbseGetAddrMemDebtInfoWithNode).stubs().will(invoke(UbseNodeGetDebt));
    MOCKER(com::UbseRpcAsyncSend).stubs().will(returnValue(VM_OK));
    ret = HamMigrate::PanicEventHandler(panicEvent, node);
    EXPECT_EQ(ret, VM_OK);
}

TEST_F(TestHamMigrate, Second_DoUbseBorrowAddress)
{
    BorrowInfo borrowInfo{.srcNodeId = "1", .dstNodeId = "2", .dstPid = 0, .dstSocket = 1, .valist = {{1, 2}}};
    BorrowResponse borrowResponse{};
    MOCKER(UbseMemAddrCreate).stubs().will(returnValue(UBSE_ERR_AUTH_FAILED)).then(returnValue(UBSE_OK));
    EXPECT_EQ(HamMigrate::DoUbseBorrowAddress(borrowInfo, borrowResponse), VM_ERROR);
    EXPECT_EQ(HamMigrate::DoUbseBorrowAddress(borrowInfo, borrowResponse), VM_OK);
}

TEST_F(TestHamMigrate, GetMasterNodeId_Success)
{
    MOCKER(election::UbseGetMasterInfo).stubs().will(returnValue(VM_OK));
    std::string masterNodeId = HamMigrate::GetMasterNodeId();
    EXPECT_FALSE(masterNodeId.empty());
}

TEST_F(TestHamMigrate, GetMasterNodeId_Failed)
{
    MOCKER(election::UbseGetMasterInfo).stubs().will(returnValue(VM_ERROR));
    std::string masterNodeId = HamMigrate::GetMasterNodeId();
    EXPECT_TRUE(masterNodeId.empty());
}

TEST_F(TestHamMigrate, CheckPid_Serialize_Failed)
{
    BorrowInfo borrowInfo;
    borrowInfo.dstPid = 123;
    borrowInfo.dstNodeId = "node01";

    VmResult result = HamMigrate::CheckPid(borrowInfo);
    EXPECT_EQ(result, VM_ERROR);
}

TEST_F(TestHamMigrate, SrcNodeInfoReplyHandler_Success)
{
    unsigned int result = VM_ERROR;
    void* ctx = &result;
    ResponseInfoMessage response;
    response.SetResponseInfo(VM_OK, "");
    response.Serialize();
    const UbseByteBuffer respData = {.data = response.SerializedData(), .len = response.SerializedDataSize()};

    HamMigrate::SrcNodeInfoReplyHandler(ctx, respData, VM_OK);
    EXPECT_EQ(result, VM_OK);
}

TEST_F(TestHamMigrate, SrcNodeInfoReplyHandler_Failed)
{
    unsigned int result = VM_ERROR;
    void* ctx = &result;
    const UbseByteBuffer respData = {.data = nullptr, .len = 0};

    HamMigrate::SrcNodeInfoReplyHandler(ctx, respData, VM_ERROR);
    EXPECT_EQ(result, VM_ERROR);
}

TEST_F(TestHamMigrate, MasterDstInfoReplyHandler_Success)
{
    unsigned int result = VM_ERROR;
    void* ctx = &result;
    ResponseInfoMessage response;
    response.SetResponseInfo(VM_OK, "");
    response.Serialize();
    const UbseByteBuffer respData = {.data = response.SerializedData(), .len = response.SerializedDataSize()};

    HamMigrate::MasterDstInfoReplyHandler(ctx, respData, VM_OK);
    EXPECT_EQ(result, VM_OK);
}

TEST_F(TestHamMigrate, MasterDstInfoReplyHandler_Failed)
{
    unsigned int result = VM_ERROR;
    void* ctx = &result;
    const UbseByteBuffer respData = {.data = nullptr, .len = 0};

    HamMigrate::MasterDstInfoReplyHandler(ctx, respData, VM_ERROR);
    EXPECT_EQ(result, VM_ERROR);
}

TEST_F(TestHamMigrate, MasterDstInfoHandler_Request)
{
    HamMigrateDstInfoMessage hamMigrateDstInfoMessage;
    hamMigrateDstInfoMessage.SetHamMigrateDstInfo(1234, "1");
    hamMigrateDstInfoMessage.Serialize();
    const UbseByteBuffer respData = {.data = hamMigrateDstInfoMessage.SerializedData(),
                                     .len = hamMigrateDstInfoMessage.SerializedDataSize()};
    UbseByteBuffer resp;
    MOCKER(com::UbseRpcSend).stubs().will(returnValue(VM_OK));
    HamMigrate::MasterDstInfoHandler(respData, resp);
    ResponseInfoMessage responseInfoSimpo(resp.data, resp.len);
    responseInfoSimpo.Deserialize();
    const auto [code, message] = responseInfoSimpo.GetResponseInfo();
    EXPECT_EQ(code, VM_ERROR);
}

TEST_F(TestHamMigrate, AgentDstInfoHandler_Request)
{
    uint64_t pid = 123;
    const UbseByteBuffer respData = {.data = (uint8_t*)&pid, .len = sizeof(uint64_t)};
    UbseByteBuffer resp;
    MOCKER(&ubse::security::UbseSecurityModule::ModifyEffectiveCapabilities).stubs().will(returnValue(VM_OK));
    HamMigrate::AgentDstInfoHandler(respData, resp);
    MOCKER(HamMigrate::PidIsVm).stubs().will(returnValue(VM_OK));
    ResponseInfoMessage responseInfoSimpo(resp.data, resp.len);
    responseInfoSimpo.Deserialize();
    const auto [code, message] = responseInfoSimpo.GetResponseInfo();
    EXPECT_EQ(code, VM_ERROR);
}

TEST_F(TestHamMigrate, PidIsVm_NoHugePage)
{
    uint64_t pid = 456;
    MOCKER(&ubse::security::UbseSecurityModule::ModifyEffectiveCapabilities).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::PidIsVm(pid), VM_ERROR);
}

} // namespace ubse::vm::ut

namespace ubse::ut::vm {
using namespace ubse::mem::controller;

namespace {
constexpr int COVER_PID = 321;
constexpr int COVER_DST_PID = 654;
constexpr const char* COVER_NODE = "NodeA";
constexpr const char* COVER_DST_NODE = "NodeB";

uint32_t MockNodeIdByHostname(const std::string& hostname, std::string& nodeId)
{
    nodeId = hostname;
    return VM_OK;
}

VmResult MockDoProcessMigrateSetTracking(HamMigrateVmInfo& info)
{
    info.vmOpState = VmOpState::PROCESS_TRACKING;
    return VM_OK;
}

UbseResult MockDebtInfoHamNodes(const std::string& nodeId, std::vector<UbseMemAddrDesc>& debtInfos)
{
    UbseMemAddrDesc first{};
    first.name = "ham_first";
    first.importNode.slotId = 7;
    debtInfos.push_back(first);
    UbseMemAddrDesc second{};
    second.name = "ham_second";
    second.importNode.slotId = 8;
    debtInfos.push_back(second);
    return UBSE_OK;
}

UbseResult MockDebtInfoNoHamNodes(const std::string& nodeId, std::vector<UbseMemAddrDesc>& debtInfos)
{
    UbseMemAddrDesc first{};
    first.name = "other_first";
    first.importNode.slotId = 7;
    debtInfos.push_back(first);
    return UBSE_OK;
}

UbseResult MockDebtInfoFailed(const std::string& nodeId, std::vector<UbseMemAddrDesc>& debtInfos)
{
    return UBSE_ERR_INTERNAL;
}

VmResult MockGetHamMigrateVmInfoFound(const std::string& nodeId, int pid, HamMigrateVmInfo& info)
{
    info.nodeId = nodeId;
    info.pid = pid;
    info.vmState = VmState::BORROWED_NOMIGRATE;
    info.vmOpState = VmOpState::BORROWED_ADDRESS;
    return VM_OK;
}

VmResult MockGetHamMigrateVmInfoNoBorrow(const std::string& nodeId, int pid, HamMigrateVmInfo& info)
{
    info.nodeId = nodeId;
    info.pid = pid;
    info.vmState = VmState::NOBORROW_NOMIGRATE;
    info.vmOpState = VmOpState::BORROWED_ADDRESS;
    return VM_OK;
}

void MockGetHamMigrateVmInfosTwo(const std::string& nodeId, std::vector<HamMigrateVmInfo>& infos)
{
    HamMigrateVmInfo first;
    first.nodeId = nodeId;
    first.pid = COVER_PID;
    HamMigrateVmInfo second;
    second.nodeId = nodeId;
    second.pid = COVER_DST_PID;
    infos.push_back(first);
    infos.push_back(second);
}

uint32_t MockGetAllMigratingInfos(std::vector<HamMigrateVmInfo>& infos)
{
    HamMigrateVmInfo info;
    info.nodeId = COVER_NODE;
    info.pid = COVER_PID;
    info.vmState = VmState::BORROWED_NOMIGRATE;
    info.vmOpState = VmOpState::BORROWED_ADDRESS;
    info.opState = OpState::END;
    info.timeout = system_clock::now() + seconds(10);
    infos.push_back(info);
    return VM_OK;
}

uint32_t MockGetAllIdleInfos(std::vector<HamMigrateVmInfo>& infos)
{
    HamMigrateVmInfo info;
    info.nodeId = COVER_NODE;
    info.pid = COVER_PID;
    info.vmState = VmState::NOBORROW_NOMIGRATE;
    info.vmOpState = VmOpState::NOPE;
    info.opState = OpState::NOPE;
    info.timeout = system_clock::now() + seconds(10);
    infos.push_back(info);
    return VM_OK;
}

mempooling::VmDomainNumaInfo MakeNumaInfo(int16_t numaId, int16_t socketId, bool isLocal)
{
    mempooling::VmDomainNumaInfo info{};
    info.numaId = numaId;
    info.socketId = socketId;
    info.isLocal = isLocal;
    return info;
}
} // namespace

class TestHamMigrateCoverage : public testing::Test {
public:
    void SetUp() override
    {
        Test::SetUp();
        ClearState();
        MOCKER(UbseStoragePutData).stubs().will(returnValue(VM_OK));
    }

    void TearDown() override
    {
        ClearState();
        Test::TearDown();
        GlobalMockObject::verify();
    }

    static void ClearState()
    {
        std::lock_guard<std::mutex> lock(HamMigrate::clearMutex);
        while (!HamMigrate::clearQueue.Empty()) {
            HamMigrate::clearQueue.Pop();
        }
        HamMigrateVmInfoStorage::hamMigrateCache.clear();
    }
};

TEST_F(TestHamMigrateCoverage, ConvertToVaList_InvalidAndValid)
{
    std::vector<VirtualAddress> valist;
    Document notArray;
    notArray.Parse("1");
    EXPECT_EQ(HamMigrate::ConvertToVaList(notArray, valist), VM_ERROR);
    EXPECT_TRUE(valist.empty());

    Document nullItem;
    nullItem.Parse(R"([null])");
    EXPECT_EQ(HamMigrate::ConvertToVaList(nullItem, valist), VM_ERROR);

    Document missingField;
    missingField.Parse(R"([{"start": 1}])");
    EXPECT_EQ(HamMigrate::ConvertToVaList(missingField, valist), VM_ERROR);

    Document valid;
    valid.Parse(R"([{"start": 11, "length": 22}])");
    EXPECT_EQ(HamMigrate::ConvertToVaList(valid, valist), VM_OK);
    ASSERT_EQ(valist.size(), 1U);
    EXPECT_EQ(valist[0].start, 11U);
    EXPECT_EQ(valist[0].length, 22U);
}

TEST_F(TestHamMigrateCoverage, ConvertToBorrow_ValidAndInvalid)
{
    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(MockNodeIdByHostname));
    Document valid;
    valid.Parse(R"({"srcPid": 321, "srcHostname": "NodeA", "dstPid": 654, "dstHostname": "NodeB",
                     "valist": [{"start": 1, "length": 2}]})");
    BorrowInfo borrowInfo;
    EXPECT_EQ(HamMigrate::ConvertToBorrow(valid, borrowInfo), VM_OK);
    EXPECT_EQ(borrowInfo.srcPid, COVER_PID);
    EXPECT_EQ(borrowInfo.dstPid, COVER_DST_PID);
    EXPECT_EQ(borrowInfo.srcNodeId, "NodeA");
    EXPECT_EQ(borrowInfo.dstNodeId, "NodeB");
    ASSERT_EQ(borrowInfo.valist.size(), 1U);

    Document noVaList;
    noVaList.Parse(R"({"srcPid": 321, "srcHostname": "NodeA", "dstPid": 654, "dstHostname": "NodeB"})");
    BorrowInfo noVaBorrow;
    EXPECT_EQ(HamMigrate::ConvertToBorrow(noVaList, noVaBorrow), VM_ERROR);

    Document negativePid;
    negativePid.Parse(R"({"srcPid": -1, "srcHostname": "NodeA", "dstPid": 654, "dstHostname": "NodeB",
                          "valist": []})");
    BorrowInfo negBorrow;
    EXPECT_EQ(HamMigrate::ConvertToBorrow(negativePid, negBorrow), VM_ERROR);
}

TEST_F(TestHamMigrateCoverage, ConvertToClear_Branches)
{
    MOCKER(ubse::nodeController::UbseNodeGetNodeIdByHostname).stubs().will(invoke(MockNodeIdByHostname));
    Document nodeType;
    nodeType.Parse(R"({"type": 0, "srcHostname": "NodeA"})");
    ClearInfo nodeInfo;
    EXPECT_EQ(HamMigrate::ConvertToClear(nodeType, nodeInfo), VM_OK);
    EXPECT_EQ(nodeInfo.state, ClearType::NODE);
    EXPECT_EQ(nodeInfo.srcNodeId, "NodeA");

    Document migrated;
    migrated.Parse(R"({"type": 1, "srcHostname": "NodeA", "srcPid": 321})");
    ClearInfo migratedInfo;
    EXPECT_EQ(HamMigrate::ConvertToClear(migrated, migratedInfo), VM_OK);
    EXPECT_EQ(migratedInfo.state, ClearType::MIGRATED_CLEAR);
    EXPECT_EQ(migratedInfo.srcPid, COVER_PID);

    Document fracPid;
    fracPid.Parse(R"({"type": 1, "srcHostname": "NodeA", "srcPid": 1.5})");
    ClearInfo fracInfo;
    EXPECT_EQ(HamMigrate::ConvertToClear(fracPid, fracInfo), VM_ERROR);

    Document overPid;
    overPid.Parse(R"({"type": 2, "srcHostname": "NodeA", "srcPid": 2147483648})");
    ClearInfo overInfo;
    EXPECT_EQ(HamMigrate::ConvertToClear(overPid, overInfo), VM_ERROR);
}

TEST_F(TestHamMigrateCoverage, IsMigrating_StateMatrix)
{
    HamMigrateVmInfo info;
    info.vmOpState = VmOpState::BORROWED_ADDRESS;
    info.opState = OpState::END;
    info.vmState = VmState::BORROWED_NOMIGRATE;
    EXPECT_TRUE(HamMigrate::IsMigrating(info));

    info.vmState = VmState::NOBORROW_NOMIGRATE;
    EXPECT_TRUE(HamMigrate::IsMigrating(info));

    info.opState = OpState::START;
    EXPECT_FALSE(HamMigrate::IsMigrating(info));

    info.opState = OpState::END;
    info.vmState = VmState::BORROWED_MIGRATED;
    EXPECT_FALSE(HamMigrate::IsMigrating(info));
}

TEST_F(TestHamMigrateCoverage, GetLocalNumaInfoFromNumaMemInfo_FoundAndMissing)
{
    MemNumaInfo numaMemInfo;
    numaMemInfo[0] = MakeNumaInfo(0, 1, false);
    numaMemInfo[1] = MakeNumaInfo(1, 2, true);
    int numaId = -1;
    int socketId = -1;
    EXPECT_EQ(HamMigrate::GetLocalNumaInfoFromNumaMemInfo(numaMemInfo, numaId, socketId), VM_OK);
    EXPECT_EQ(numaId, 1);
    EXPECT_EQ(socketId, 2);

    MemNumaInfo noLocal;
    noLocal[0] = MakeNumaInfo(0, 1, false);
    numaId = -1;
    socketId = -1;
    EXPECT_EQ(HamMigrate::GetLocalNumaInfoFromNumaMemInfo(noLocal, numaId, socketId), VM_ERROR);
    EXPECT_EQ(numaId, -1);
    EXPECT_EQ(socketId, -1);
}

TEST_F(TestHamMigrateCoverage, UpdateHamMigrateVmInfo_StateAndNuma)
{
    BorrowInfo borrowInfo;
    borrowInfo.dstNodeId = COVER_DST_NODE;
    VmDomainInfo domain;
    domain.nodeId = COVER_NODE;
    domain.pid = COVER_PID;
    domain.uuid = "uuid-a";
    domain.numaMemInfo[0] = MakeNumaInfo(0, 1, false);
    domain.numaMemInfo[1] = MakeNumaInfo(1, 2, true);
    HamMigrateVmInfo info;
    HamMigrate::UpdateHamMigrateVmInfo(borrowInfo, domain, info);
    EXPECT_EQ(info.vmState, VmState::BORROWED_NOMIGRATE);
    EXPECT_EQ(info.socketId, 2);
    EXPECT_EQ(info.numaId, 1);
    EXPECT_EQ(info.dstNodeId, COVER_DST_NODE);

    domain.numaMemInfo.clear();
    domain.numaMemInfo[1] = MakeNumaInfo(1, 2, true);
    HamMigrate::UpdateHamMigrateVmInfo(borrowInfo, domain, info);
    EXPECT_EQ(info.vmState, VmState::NOBORROW_NOMIGRATE);

    domain.numaMemInfo.clear();
    domain.numaMemInfo[0] = MakeNumaInfo(0, 1, false);
    HamMigrate::UpdateHamMigrateVmInfo(borrowInfo, domain, info);
    EXPECT_EQ(info.socketId, -1);
    EXPECT_EQ(info.numaId, -1);
}

TEST_F(TestHamMigrateCoverage, UpdateDstNodeState_HitAndMiss)
{
    HamMigrateVmInfo stored;
    stored.nodeId = COVER_NODE;
    stored.pid = COVER_PID;
    stored.dstNodeState = NodeState::PANIC;
    HamMigrateVmInfoStorage::hamMigrateCache.push_back(stored);

    HamMigrateVmInfo info;
    info.nodeId = COVER_NODE;
    info.pid = COVER_PID;
    HamMigrate::UpdateDstNodeState(info);
    EXPECT_EQ(info.dstNodeState, NodeState::PANIC);

    HamMigrateVmInfo miss;
    miss.nodeId = "missing";
    miss.pid = 999;
    HamMigrate::UpdateDstNodeState(miss);
    EXPECT_EQ(miss.dstNodeState, NodeState::NOPE);
}

TEST_F(TestHamMigrateCoverage, DoProcessMigrate_Branches)
{
    HamMigrateVmInfo info;
    info.nodeId = COVER_NODE;
    info.pid = COVER_PID;

    MOCKER(HttpUtil::EnableProcessMigrate).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(HamMigrate::DoProcessMigrate(info), VM_ERROR);
    MOCKER(HttpUtil::EnableProcessMigrate).reset();

    HamMigrateVmInfo panicStored = info;
    panicStored.dstNodeState = NodeState::PANIC;
    HamMigrateVmInfoStorage::hamMigrateCache.push_back(panicStored);
    MOCKER(HttpUtil::EnableProcessMigrate).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::DoProcessMigrate(info), VM_ERROR);
    MOCKER(HttpUtil::EnableProcessMigrate).reset();
    HamMigrateVmInfoStorage::hamMigrateCache.clear();
    info.dstNodeState = NodeState::NOPE;

    MOCKER(HttpUtil::EnableProcessMigrate).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::DoProcessMigrate(info), VM_OK);
    EXPECT_EQ(info.vmOpState, VmOpState::DISABLE_PROCESS_MIGRATE);
    MOCKER(HttpUtil::EnableProcessMigrate).reset();
}

TEST_F(TestHamMigrateCoverage, DoProcessTracking_Branches)
{
    HamMigrateVmInfo info;
    info.nodeId = COVER_NODE;
    info.pid = COVER_PID;

    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(HamMigrate::DoProcessTracking(info), VM_ERROR);
    MOCKER(HttpUtil::AddProcessTracking).reset();

    HamMigrateVmInfo panicStored = info;
    panicStored.dstNodeState = NodeState::PANIC;
    HamMigrateVmInfoStorage::hamMigrateCache.push_back(panicStored);
    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::DoProcessTracking(info), VM_ERROR);
    MOCKER(HttpUtil::AddProcessTracking).reset();
    HamMigrateVmInfoStorage::hamMigrateCache.clear();
    info.dstNodeState = NodeState::NOPE;

    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::DoProcessTracking(info), VM_OK);
    EXPECT_EQ(info.vmOpState, VmOpState::PROCESS_TRACKING);
    MOCKER(HttpUtil::AddProcessTracking).reset();
}

TEST_F(TestHamMigrateCoverage, DoBorrowAddress_Branches)
{
    BorrowInfo borrowInfo;
    borrowInfo.srcNodeId = COVER_NODE;
    borrowInfo.dstNodeId = COVER_DST_NODE;
    borrowInfo.srcPid = COVER_PID;
    borrowInfo.dstPid = COVER_DST_PID;
    HamMigrateVmInfo info;
    info.nodeId = COVER_NODE;
    info.pid = COVER_PID;
    BorrowResponse response;

    HamMigrateVmInfo panicStored = info;
    panicStored.dstNodeState = NodeState::PANIC;
    HamMigrateVmInfoStorage::hamMigrateCache.push_back(panicStored);
    EXPECT_EQ(HamMigrate::DoBorrowAddress(borrowInfo, info, response), VM_ERROR);
    HamMigrateVmInfoStorage::hamMigrateCache.clear();
    info.dstNodeState = NodeState::NOPE;

    MOCKER(HamMigrate::DoUbseBorrowAddress).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(HamMigrate::DoBorrowAddress(borrowInfo, info, response), VM_ERROR);
    MOCKER(HamMigrate::DoUbseBorrowAddress).reset();
    info.dstNodeState = NodeState::NOPE;

    MOCKER(HamMigrate::DoUbseBorrowAddress).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::DoBorrowAddress(borrowInfo, info, response), VM_OK);
    EXPECT_EQ(borrowInfo.name.rfind("ham_", 0), 0U);
    EXPECT_EQ(info.borrowName, borrowInfo.name);
    MOCKER(HamMigrate::DoUbseBorrowAddress).reset();
}

TEST_F(TestHamMigrateCoverage, UbseRollbackBorrowAddress_FailAndSuccess)
{
    HamMigrateVmInfo info;
    info.nodeId = COVER_NODE;
    info.borrowName = "ham_test";
    MOCKER(UbseMemAddrDelete).stubs().will(returnValue(UBSE_ERR_INTERNAL));
    EXPECT_EQ(HamMigrate::UbseRollbackBorrowAddress(info), VM_ERROR);
    MOCKER(UbseMemAddrDelete).reset();
    MOCKER(UbseMemAddrDelete).stubs().will(returnValue(UBSE_OK));
    EXPECT_EQ(HamMigrate::UbseRollbackBorrowAddress(info), VM_OK);
    MOCKER(UbseMemAddrDelete).reset();
}

TEST_F(TestHamMigrateCoverage, RollbackBorrowAddress_Branches)
{
    HamMigrateVmInfo skip;
    skip.vmOpState = VmOpState::PROCESS_TRACKING;
    MOCKER(HamMigrate::UbseRollbackBorrowAddress).expects(never());
    EXPECT_EQ(HamMigrate::RollbackBorrowAddress(skip), VM_OK);
    GlobalMockObject::verify();
    MOCKER(UbseStoragePutData).stubs().will(returnValue(VM_OK));

    HamMigrateVmInfo info;
    info.nodeId = COVER_NODE;
    info.pid = COVER_PID;
    info.vmOpState = VmOpState::BORROWED_ADDRESS;
    info.count = 5;
    MOCKER(HamMigrate::UbseRollbackBorrowAddress).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(HamMigrate::RollbackBorrowAddress(info), VM_ERROR);
    MOCKER(HamMigrate::UbseRollbackBorrowAddress).reset();

    MOCKER(HamMigrate::UbseRollbackBorrowAddress).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::RollbackBorrowAddress(info), VM_OK);
    EXPECT_EQ(info.vmOpState, VmOpState::PROCESS_TRACKING);
    EXPECT_EQ(info.count, 1);
    MOCKER(HamMigrate::UbseRollbackBorrowAddress).reset();
}

TEST_F(TestHamMigrateCoverage, RollbackProcessTracking_Branches)
{
    HamMigrateVmInfo skip;
    skip.vmOpState = VmOpState::NOPE;
    EXPECT_EQ(HamMigrate::RollbackProcessTracking(skip), VM_OK);

    HamMigrateVmInfo borrowed;
    borrowed.nodeId = COVER_NODE;
    borrowed.pid = COVER_PID;
    borrowed.vmOpState = VmOpState::PROCESS_TRACKING;
    borrowed.vmState = VmState::BORROWED_NOMIGRATE;
    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(HamMigrate::RollbackProcessTracking(borrowed), VM_ERROR);
    MOCKER(HttpUtil::AddProcessTracking).reset();
    MOCKER(HttpUtil::AddProcessTracking).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::RollbackProcessTracking(borrowed), VM_OK);
    EXPECT_EQ(borrowed.vmOpState, VmOpState::DISABLE_PROCESS_MIGRATE);
    MOCKER(HttpUtil::AddProcessTracking).reset();

    HamMigrateVmInfo noBorrow = skip;
    noBorrow.vmOpState = VmOpState::PROCESS_TRACKING;
    noBorrow.vmState = VmState::NOBORROW_NOMIGRATE;
    MOCKER(HttpUtil::RemoveProcessTracking).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(HamMigrate::RollbackProcessTracking(noBorrow), VM_ERROR);
    MOCKER(HttpUtil::RemoveProcessTracking).reset();
    MOCKER(HttpUtil::RemoveProcessTracking).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::RollbackProcessTracking(noBorrow), VM_OK);
    EXPECT_EQ(noBorrow.vmOpState, VmOpState::NOPE);
    MOCKER(HttpUtil::RemoveProcessTracking).reset();
}

TEST_F(TestHamMigrateCoverage, RollbackProcessMigrate_Branches)
{
    HamMigrateVmInfo skip;
    skip.vmOpState = VmOpState::NOPE;
    EXPECT_EQ(HamMigrate::RollbackProcessMigrate(skip), VM_OK);

    HamMigrateVmInfo info;
    info.pid = COVER_PID;
    info.vmOpState = VmOpState::DISABLE_PROCESS_MIGRATE;
    MOCKER(HttpUtil::EnableProcessMigrate).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(HamMigrate::RollbackProcessMigrate(info), VM_ERROR);
    MOCKER(HttpUtil::EnableProcessMigrate).reset();
    MOCKER(HttpUtil::EnableProcessMigrate).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::RollbackProcessMigrate(info), VM_OK);
    MOCKER(HttpUtil::EnableProcessMigrate).reset();
}

TEST_F(TestHamMigrateCoverage, Rollback_Branches)
{
    HamMigrateVmInfo info;
    info.nodeId = COVER_NODE;
    info.pid = COVER_PID;
    info.vmOpState = VmOpState::BORROWED_ADDRESS;

    MOCKER(HamMigrate::RollbackBorrowAddress).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::RollbackProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::RollbackProcessMigrate).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrateVmInfoStorage::DelHamMigrateVmInfo).expects(once()).will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::Rollback(info), VM_OK);
    GlobalMockObject::verify();
    MOCKER(UbseStoragePutData).stubs().will(returnValue(VM_OK));

    HamMigrateVmInfo maxRetryBorrow = info;
    maxRetryBorrow.count = 10;
    maxRetryBorrow.vmOpState = VmOpState::BORROWED_ADDRESS;
    MOCKER(HamMigrate::RollbackBorrowAddress).stubs().will(returnValue(VM_ERROR));
    MOCKER(HamMigrate::RollbackProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::RollbackProcessMigrate).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::Rollback(maxRetryBorrow), VM_ERROR);
    EXPECT_EQ(maxRetryBorrow.vmOpState, VmOpState::PROCESS_TRACKING);
    EXPECT_EQ(maxRetryBorrow.count, 1);
    GlobalMockObject::verify();
    MOCKER(UbseStoragePutData).stubs().will(returnValue(VM_OK));

    HamMigrateVmInfo maxRetryOther = info;
    maxRetryOther.count = 10;
    maxRetryOther.vmOpState = VmOpState::PROCESS_TRACKING;
    MOCKER(HamMigrate::RollbackBorrowAddress).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::RollbackProcessTracking).stubs().will(returnValue(VM_ERROR));
    MOCKER(HamMigrate::RollbackProcessMigrate).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrateVmInfoStorage::DelHamMigrateVmInfo).expects(once()).will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::Rollback(maxRetryOther), VM_OK);
    GlobalMockObject::verify();
    MOCKER(UbseStoragePutData).stubs().will(returnValue(VM_OK));

    HamMigrateVmInfo normal = info;
    normal.count = 2;
    MOCKER(HamMigrate::RollbackBorrowAddress).stubs().will(returnValue(VM_ERROR));
    MOCKER(HamMigrate::RollbackProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::RollbackProcessMigrate).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::Rollback(normal), VM_ERROR);
}

TEST_F(TestHamMigrateCoverage, ReSetReTry_ResetsCountAndTimeout)
{
    HamMigrateVmInfo info;
    info.count = 7;
    info.timeout = system_clock::now() + seconds(30);
    HamMigrate::ReSetReTry(info);
    EXPECT_EQ(info.count, 1);
    EXPECT_EQ(info.timeout, time_point<system_clock>());
}

TEST_F(TestHamMigrateCoverage, HandleBorrowFailure_UpdatesStorageAndQueue)
{
    HamMigrateVmInfo info;
    info.nodeId = COVER_NODE;
    info.pid = COVER_PID;
    info.timeout = system_clock::now() + seconds(30);
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo).expects(once()).will(returnValue(VM_OK));
    MOCKER(HamMigrate::EnterClearQueue, void(HamMigrateVmInfo & hamMigrateVmInfo, const bool& isUpdate))
        .expects(once());
    HamMigrate::HandleBorrowFailure(info);
    EXPECT_EQ(info.timeout, time_point<system_clock>());
}

TEST_F(TestHamMigrateCoverage, MigrateAndTracking_Branches)
{
    BorrowInfo borrowInfo;
    borrowInfo.srcPid = COVER_PID;
    BorrowResponse response;
    HostVmDomainInfo host;
    VmDomainInfo domain;
    domain.nodeId = COVER_NODE;
    domain.pid = COVER_PID;
    domain.numaMemInfo[0] = MakeNumaInfo(0, 0, true);
    host.vmDomainInfos.push_back(domain);

    BorrowInfo mismatch = borrowInfo;
    mismatch.srcPid = COVER_PID + 1;
    EXPECT_EQ(HamMigrate::MigrateAndTracking(host, mismatch, response), VM_ERROR);

    MOCKER(HamMigrate::DoProcessMigrate).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(HamMigrate::MigrateAndTracking(host, borrowInfo, response), VM_ERROR);
    MOCKER(HamMigrate::DoProcessMigrate).reset();

    MOCKER(HamMigrate::DoProcessMigrate).stubs().will(invoke(MockDoProcessMigrateSetTracking));
    MOCKER(HamMigrate::DoProcessTracking).stubs().will(returnValue(VM_ERROR));
    MOCKER(HamMigrate::EnterClearQueue, void(HamMigrateVmInfo & hamMigrateVmInfo, const bool& isUpdate))
        .expects(once());
    EXPECT_EQ(HamMigrate::MigrateAndTracking(host, borrowInfo, response), VM_ERROR);
    MOCKER(HamMigrate::DoProcessMigrate).reset();
    MOCKER(HamMigrate::DoProcessTracking).reset();
    GlobalMockObject::verify();
    MOCKER(UbseStoragePutData).stubs().will(returnValue(VM_OK));

    HostVmDomainInfo noLocalHost;
    VmDomainInfo noLocalDomain;
    noLocalDomain.pid = COVER_PID;
    noLocalDomain.numaMemInfo[0] = MakeNumaInfo(0, 0, false);
    noLocalHost.vmDomainInfos.push_back(noLocalDomain);
    MOCKER(HamMigrate::DoProcessMigrate).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::DoProcessTracking).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::MigrateAndTracking(noLocalHost, borrowInfo, response), VM_ERROR);
    MOCKER(HamMigrate::DoProcessMigrate).reset();
    MOCKER(HamMigrate::DoProcessTracking).reset();

    MOCKER(HamMigrate::DoProcessMigrate).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::DoProcessTracking).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::DoBorrowAddress).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(HamMigrate::MigrateAndTracking(host, borrowInfo, response), VM_ERROR);
    MOCKER(HamMigrate::DoBorrowAddress).reset();

    MOCKER(HamMigrate::DoBorrowAddress).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::MigrateAndTracking(host, borrowInfo, response), VM_OK);
    MOCKER(HamMigrate::DoProcessMigrate).reset();
    MOCKER(HamMigrate::DoProcessTracking).reset();
    MOCKER(HamMigrate::DoBorrowAddress).reset();
}

TEST_F(TestHamMigrateCoverage, Borrow_Branches)
{
    BorrowInfo borrowInfo;
    borrowInfo.srcNodeId = COVER_NODE;
    borrowInfo.srcPid = COVER_PID;
    borrowInfo.dstNodeId = COVER_DST_NODE;
    borrowInfo.dstPid = COVER_DST_PID;
    BorrowResponse response;

    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(invoke(MockGetHamMigrateVmInfoFound));
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::EnterClearQueue, void(HamMigrateVmInfo & hamMigrateVmInfo, const bool& isUpdate)).stubs();
    EXPECT_EQ(HamMigrate::Borrow(borrowInfo, response), VM_ERROR);
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).reset();
    MOCKER(HamMigrate::EnterClearQueue, void(HamMigrateVmInfo & hamMigrateVmInfo, const bool& isUpdate)).reset();

    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(returnValue(VM_ERROR));
    MOCKER(HamMigrate::CheckPid).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(HamMigrate::Borrow(borrowInfo, response), VM_ERROR);
    MOCKER(HamMigrate::CheckPid).reset();

    MOCKER(HamMigrate::CheckPid).stubs().will(returnValue(VM_OK));
    MOCKER(ResourceQuery::GetVmDomainInfosFromGlobal).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(HamMigrate::Borrow(borrowInfo, response), VM_ERROR);
    MOCKER(ResourceQuery::GetVmDomainInfosFromGlobal).reset();

    MOCKER(ResourceQuery::GetVmDomainInfosFromGlobal).stubs().will(returnValue(VM_OK));
    MOCKER(HamMigrate::MigrateAndTracking).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(HamMigrate::Borrow(borrowInfo, response), VM_ERROR);
    MOCKER(HamMigrate::MigrateAndTracking).reset();

    MOCKER(HamMigrate::MigrateAndTracking).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::Borrow(borrowInfo, response), VM_OK);
    MOCKER(ResourceQuery::GetVmDomainInfosFromGlobal).reset();
    MOCKER(HamMigrate::CheckPid).reset();
    MOCKER(HamMigrate::MigrateAndTracking).reset();
}

TEST_F(TestHamMigrateCoverage, HasTask_HitAndMiss)
{
    BorrowInfo borrowInfo;
    borrowInfo.srcNodeId = COVER_NODE;
    borrowInfo.srcPid = COVER_PID;

    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(returnValue(VM_ERROR));
    EXPECT_FALSE(HamMigrate::HasTask(borrowInfo));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).reset();

    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(invoke(MockGetHamMigrateVmInfoFound));
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo).expects(once()).will(returnValue(VM_OK));
    MOCKER(HamMigrate::EnterClearQueue, void(HamMigrateVmInfo & hamMigrateVmInfo, const bool& isUpdate))
        .expects(once());
    EXPECT_TRUE(HamMigrate::HasTask(borrowInfo));
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).reset();
}

TEST_F(TestHamMigrateCoverage, Clear_Branches)
{
    ClearInfo nodeEmpty;
    nodeEmpty.state = ClearType::NODE;
    nodeEmpty.srcNodeId = COVER_NODE;
    EXPECT_EQ(HamMigrate::Clear(nodeEmpty), VM_OK);

    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfos).stubs().will(invoke(MockGetHamMigrateVmInfosTwo));
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfos).expects(once()).will(returnValue(VM_OK));
    MOCKER(HamMigrate::EnterClearQueue, void(std::vector<HamMigrateVmInfo> & hamMigrateVmInfos, const bool& isUpdate))
        .expects(once());
    EXPECT_EQ(HamMigrate::Clear(nodeEmpty), VM_OK);
    GlobalMockObject::verify();
    MOCKER(UbseStoragePutData).stubs().will(returnValue(VM_OK));

    ClearInfo migrated;
    migrated.state = ClearType::MIGRATED_CLEAR;
    migrated.srcNodeId = COVER_NODE;
    migrated.srcPid = COVER_PID;
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(HamMigrate::Clear(migrated), VM_OK);
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).reset();

    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(invoke(MockGetHamMigrateVmInfoFound));
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(ubse::vm::ut::CheckVmInfo(VmState::BORROWED_MIGRATED, VmOpState::BORROWED_ADDRESS)))
        .will(returnValue(VM_OK));
    MOCKER(HamMigrate::EnterClearQueue, void(HamMigrateVmInfo & hamMigrateVmInfo, const bool& isUpdate))
        .expects(once());
    EXPECT_EQ(HamMigrate::Clear(migrated), VM_OK);
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).reset();
    GlobalMockObject::verify();
    MOCKER(UbseStoragePutData).stubs().will(returnValue(VM_OK));

    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).stubs().will(invoke(MockGetHamMigrateVmInfoNoBorrow));
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfo)
        .expects(once())
        .with(checkWith(ubse::vm::ut::CheckVmInfo(VmState::NOBORROW_MIGRATED, VmOpState::BORROWED_ADDRESS)))
        .will(returnValue(VM_OK));
    MOCKER(HamMigrate::EnterClearQueue, void(HamMigrateVmInfo & hamMigrateVmInfo, const bool& isUpdate))
        .expects(once());
    EXPECT_EQ(HamMigrate::Clear(migrated), VM_OK);
    MOCKER(HamMigrateVmInfoStorage::GetHamMigrateVmInfo).reset();
}

TEST_F(TestHamMigrateCoverage, LoadData_ChangeAndNoChange)
{
    MOCKER(HamMigrateVmInfoStorage::GetAllHamMigrateVmInfos).reset();
    MOCKER(HamMigrateVmInfoStorage::GetAllHamMigrateVmInfos).stubs().will(invoke(MockGetAllIdleInfos));
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfos).expects(once()).will(returnValue(VM_OK));
    MOCKER(HamMigrate::EnterClearQueue, void(std::vector<HamMigrateVmInfo> & hamMigrateVmInfos, const bool& isUpdate))
        .expects(once());
    HamMigrate::LoadData();
    GlobalMockObject::verify();
    MOCKER(UbseStoragePutData).stubs().will(returnValue(VM_OK));

    MOCKER(HamMigrateVmInfoStorage::GetAllHamMigrateVmInfos).reset();
    MOCKER(HamMigrateVmInfoStorage::GetAllHamMigrateVmInfos).stubs().will(invoke(MockGetAllMigratingInfos));
    MOCKER(HamMigrateVmInfoStorage::SetHamMigrateVmInfos).expects(never());
    MOCKER(HamMigrate::EnterClearQueue, void(std::vector<HamMigrateVmInfo> & hamMigrateVmInfos, const bool& isUpdate))
        .expects(once());
    HamMigrate::LoadData();
}

TEST_F(TestHamMigrateCoverage, HamMigrateNorth_InvalidRequest)
{
    UbseRequestContext context{};
    UbseIpcMessage nullReq{};
    EXPECT_EQ(HamMigrate::HamMigrateNorth(nullReq, context), VM_ERROR);

    UbseByteBuffer reqTmp{};
    std::string unknown = R"({"action": "unknown"})";
    HttpUtil::ToUbseByteBuffer(unknown, reqTmp);
    UbseIpcMessage req{};
    req.buffer = reqTmp.data;
    req.length = reqTmp.len;
    EXPECT_EQ(HamMigrate::HamMigrateNorth(req, context), VM_ERROR);
}

TEST_F(TestHamMigrateCoverage, PanicEventHandler_Branches)
{
    MOCKER(UbseGetAddrMemDebtInfoWithNode).stubs().will(invoke(MockDebtInfoFailed));
    EXPECT_EQ(HamMigrate::PanicEventHandler(ALARM_PANIC_EVENT, "2"), VM_ERROR);
    MOCKER(UbseGetAddrMemDebtInfoWithNode).reset();

    MOCKER(UbseGetAddrMemDebtInfoWithNode).stubs().will(invoke(MockDebtInfoNoHamNodes));
    EXPECT_EQ(HamMigrate::PanicEventHandler(ALARM_PANIC_EVENT, "2"), VM_OK);
    MOCKER(UbseGetAddrMemDebtInfoWithNode).reset();

    MOCKER(UbseGetAddrMemDebtInfoWithNode).stubs().will(invoke(MockDebtInfoHamNodes));
    MOCKER(com::UbseRpcAsyncSend).stubs().will(returnValue(VM_OK));
    EXPECT_EQ(HamMigrate::PanicEventHandler(ALARM_PANIC_EVENT, "2"), VM_OK);
    MOCKER(com::UbseRpcAsyncSend).reset();

    MOCKER(com::UbseRpcAsyncSend).stubs().will(returnValue(VM_ERROR));
    EXPECT_EQ(HamMigrate::PanicEventHandler(ALARM_PANIC_EVENT, "2"), VM_ERROR);
    MOCKER(UbseGetAddrMemDebtInfoWithNode).reset();
    MOCKER(com::UbseRpcAsyncSend).reset();
}

} // namespace ubse::ut::vm