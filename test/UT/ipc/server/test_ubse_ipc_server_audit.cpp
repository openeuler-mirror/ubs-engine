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

#include "test_ubse_ipc_server_audit.h"

#include <dlfcn.h>
#include <errno.h>
#include <gmock/gmock.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mockcpp/mockcpp.hpp>
#include <mutex>
#include <thread>

#include "ubse_api_server.h"
#include "ubse_api_server_auth_manager.h"
#include "ubse_api_server_module.h"
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_ipc_client.h"
#include "ubse_ipc_common.h"
#include "ubse_ipc_common_def.h"
#include "ubse_ipc_log.h"
#include "ubse_logger_audit.h"
#include "ubse_os_util.h"
#include "ubse_security_module.h"
#include "ubse_thread_pool_module.h"
#include "src/framework/ipc/client/ubse_uds_client.h"

namespace ubse::ut::ipc {
using namespace testing;
using namespace ubse::security;

static std::string GetAuditSocketPath()
{
    return "/tmp/ubse_ipc_audit_" + std::to_string(getpid()) + ".sock";
}

constexpr uint32_t AUDIT_INVOKE_TIMEOUT_MS = 10 * 1000;
// CLI聚合记录在进程最后一次调用后空闲1s、且扫描线程(周期2s)运行时落盘
constexpr int AUDIT_RECORD_WAIT_MS = 8 * 1000;

static std::mutex g_recordsMutex;
static std::vector<std::string> g_records;
static std::string g_auditStubUserName = "root";

static UbseResult StubUserName(uid_t, std::string& userName)
{
    userName = g_auditStubUserName;
    return UBSE_OK;
}

// 假的libaudit: 审计模块初始化后, daemon写出的记录经FakeAuditLogUserMessage进入g_records
static int FakeAuditOpen()
{
    return 42; // 任意有效描述符, 使审计模块认为审计通道可用
}

static void FakeAuditClose(int) {}

static int FakeAuditLogUserMessage(int, int, const char* message, const char*, const char*, const char*, int)
{
    TestUbseIpcServerAudit::AppendRecord(message);
    return 0;
}

static int g_fakeAuditLibHandle = 0;

static void* FakeDlsym(void*, const char* name)
{
    if (strcmp(name, "audit_open") == 0) {
        return reinterpret_cast<void*>(&FakeAuditOpen);
    }
    if (strcmp(name, "audit_close") == 0) {
        return reinterpret_cast<void*>(&FakeAuditClose);
    }
    if (strcmp(name, "audit_log_user_message") == 0) {
        return reinterpret_cast<void*>(&FakeAuditLogUserMessage);
    }
    return nullptr;
}

void TestUbseIpcServerAudit::SetUp()
{
    // 复位审计模块后以假的libaudit重新初始化; 若此前真实初始化过, 复位时先走真实的dlclose
    ubse::log::AuditDestroy();
    MOCKER(dlopen).stubs().will(returnValue(static_cast<void*>(&g_fakeAuditLibHandle)));
    MOCKER(dlsym).stubs().will(invoke(FakeDlsym));
    MOCKER(dlclose).stubs().will(returnValue(0));
    ubse::log::InitializeAuditFunctions();
    {
        std::lock_guard<std::mutex> lock(g_recordsMutex);
        g_records.clear();
    }
    g_auditStubUserName = "root";
    MOCKER(&security::UbseSecurityModule::ModifyEffectiveCapabilities).stubs().will(returnValue(UBSE_OK));
    context::UbseContext::GetInstance().moduleMap_[typeid(ubse::task_executor::UbseTaskExecutorModule)] =
        std::make_shared<ubse::task_executor::UbseTaskExecutorModule>();
    context::UbseContext::GetInstance().moduleMap_[typeid(ubse::security::UbseSecurityModule)] =
        std::make_shared<ubse::security::UbseSecurityModule>();
    api::server::UbseApiServerAuthManager::GetInstance().clear();
    api::server::UbseApiServerAuthManager::GetInstance().AddObjectMapping(UBSE_MEM, UBSE_MEM_FD_LIST, "test.ipc.audit");
    context::UbseContext::GetInstance().allModulesReady_.store(true);
    MOCKER_CPP(&ubse::utils::UbseOsUtil::GetUserNameById).stubs().will(invoke(StubUserName));
    server = std::make_unique<UbseIpcServer>(UbseUDSConfig{.socketPath = GetAuditSocketPath()});
    UbseUDSClient::GetInstance().Disconnect();
    ubse_socket_path_set(GetAuditSocketPath().c_str());
    Test::SetUp();
}

void TestUbseIpcServerAudit::TearDown()
{
    server->Stop();
    unlink(GetAuditSocketPath().c_str());
    // 先经假的dlclose释放审计模块, 再撤销mock, 避免对假句柄调用真实的dlclose
    ubse::log::AuditDestroy();
    context::UbseContext::GetInstance().moduleMap_.clear();
    context::UbseContext::GetInstance().allModulesReady_.store(false);
    api::server::UbseApiServerAuthManager::GetInstance().clear();
    GlobalMockObject::verify();
    Test::TearDown();
}

void TestUbseIpcServerAudit::AppendRecord(const std::string& record)
{
    std::lock_guard<std::mutex> lock(g_recordsMutex);
    g_records.push_back(record);
}

std::vector<std::string> TestUbseIpcServerAudit::RecordsWithPrefix(const std::string& prefix) const
{
    std::vector<std::string> matched;
    std::lock_guard<std::mutex> lock(g_recordsMutex);
    for (const auto& record : g_records) {
        if (record.compare(0, prefix.size(), prefix) == 0) {
            std::string line = record;
            if (!line.empty() && line.back() == '\n') {
                line.pop_back();
            }
            matched.push_back(line);
        }
    }
    return matched;
}

bool TestUbseIpcServerAudit::WaitRecords(const std::string& prefix, size_t count, int timeoutMs)
{
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (RecordsWithPrefix(prefix).size() >= count) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return RecordsWithPrefix(prefix).size() >= count;
}

// 发起一次mem.fd_list请求(请求体10字节), 返回SDK侧状态码
static uint32_t CallFdList()
{
    uint32_t len = 10;
    auto* data = new uint8_t[len];
    ubse_api_buffer_t requestData{data, len};
    ubse_api_buffer_t responseData{};
    auto ret =
        ubse_invoke_call_timeout(UBSE_MEM, UBSE_MEM_FD_LIST, &requestData, &responseData, AUDIT_INVOKE_TIMEOUT_MS);
    ubse_api_buffer_free(&responseData);
    delete[] data;
    return ret;
}

// 注册成功应答的handler(应答体10字节)
static void RegisterOkHandler(UbseIpcServer& server)
{
    EXPECT_EQ(server.RegisterHandler(UBSE_MEM, UBSE_MEM_FD_LIST,
                                     [&server](const UbseIpcMessage&, const UbseRequestContext& ctx) {
                                         uint32_t len = 10;
                                         auto* data = new uint8_t[len];
                                         UbseIpcMessage response{data, len};
                                         auto ret = server.SendResponse(UBSE_OK, ctx.requestId, response);
                                         delete[] data;
                                         return ret;
                                     }),
              UBSE_OK);
}

static void StartServer(UbseIpcServer& server)
{
    EXPECT_EQ(server.Start(), UBSE_OK);
    sleep(1); // 等待传输层完成监听
}

static std::string AuditApiFields()
{
    return "api=mem.fd_list, module=" + std::to_string(UBSE_MEM) + ", opCode=" + std::to_string(UBSE_MEM_FD_LIST);
}

static std::string AuditPeerFields()
{
    return ", uid=" + std::to_string(getuid()) + ", pid=" + std::to_string(getpid()) + ", bodyLen=10";
}

static std::string FailResult(int errCode)
{
    return "[result=fail][errCode=" + std::to_string(errCode) + "]";
}

// 已受理且成功回包的请求: 落一条[IpcRequest]成功记录, 带daemon侧可信字段; 非CLI来源不带cmd
TEST_F(TestUbseIpcServerAudit, AcceptedRequestWritesOneSuccessRecord)
{
    RegisterOkHandler(*server);
    StartServer(*server);
    EXPECT_EQ(CallFdList(), UBSE_OK);
    auto records = RecordsWithPrefix("[IpcRequest]");
    ASSERT_EQ(records.size(), 1);
    EXPECT_THAT(records[0], HasSubstr("[IpcRequest][type: OperateLog][result=success] " + AuditApiFields()));
    EXPECT_THAT(records[0], HasSubstr(AuditPeerFields()));
    EXPECT_EQ(records[0].find("errCode="), std::string::npos);
    EXPECT_EQ(records[0].find("cmd="), std::string::npos);
}

// handler返回失败: 框架回错误响应, 记录为失败并带错误码
TEST_F(TestUbseIpcServerAudit, HandlerFailureWritesFailRecord)
{
    EXPECT_EQ(server->RegisterHandler(UBSE_MEM, UBSE_MEM_FD_LIST,
                                      [](const UbseIpcMessage&, const UbseRequestContext&) {
                                          return static_cast<uint32_t>(UBSE_ERR_NOT_EXIST);
                                      }),
              UBSE_OK);
    StartServer(*server);
    EXPECT_EQ(CallFdList(), UBSE_ERR_NOT_EXIST);
    auto records = RecordsWithPrefix("[IpcRequest]");
    ASSERT_EQ(records.size(), 1);
    EXPECT_THAT(records[0],
                HasSubstr("[IpcRequest][type: OperateLog]" + FailResult(UBSE_ERR_NOT_EXIST) + " " + AuditApiFields()));
    EXPECT_THAT(records[0], HasSubstr(AuditPeerFields()));
}

// 未注册接口: 请求仍被受理, 以daemon不可达失败落审计
TEST_F(TestUbseIpcServerAudit, UnregisteredApiWritesFailRecord)
{
    StartServer(*server);
    EXPECT_EQ(CallFdList(), UBSE_ERR_DAEMON_UNREACHABLE);
    auto records = RecordsWithPrefix("[IpcRequest]");
    ASSERT_EQ(records.size(), 1);
    EXPECT_THAT(records[0], HasSubstr("[IpcRequest][type: OperateLog]" + FailResult(UBSE_ERR_DAEMON_UNREACHABLE)));
    EXPECT_THAT(records[0], HasSubstr(AuditPeerFields()));
}

// 权限拒绝发生在受理之后: 同样落审计, 失败码为权限拒绝
TEST_F(TestUbseIpcServerAudit, PermissionDeniedWritesFailRecord)
{
    RegisterOkHandler(*server);
    g_auditStubUserName = "unauthorized_user";
    StartServer(*server);
    EXPECT_EQ(CallFdList(), UBSE_ERR_PERMISSION_DENIED);
    auto records = RecordsWithPrefix("[IpcRequest]");
    ASSERT_EQ(records.size(), 1);
    EXPECT_THAT(records[0], HasSubstr("[IpcRequest][type: OperateLog]" + FailResult(UBSE_ERR_PERMISSION_DENIED)));
    EXPECT_THAT(records[0], HasSubstr(AuditPeerFields()));
}

// handler返回成功但异步回包为失败: 审计以最终响应状态码为准
TEST_F(TestUbseIpcServerAudit, AsyncFailureResponseWritesFailRecord)
{
    EXPECT_EQ(server->RegisterHandler(UBSE_MEM, UBSE_MEM_FD_LIST,
                                      [serverPtr = server.get()](const UbseIpcMessage&, const UbseRequestContext& ctx) {
                                          std::thread([serverPtr, requestId = ctx.requestId]() {
                                              std::this_thread::sleep_for(std::chrono::milliseconds(200));
                                              uint32_t len = 10;
                                              auto* data = new uint8_t[len];
                                              UbseIpcMessage response{data, len};
                                              (void)serverPtr->SendResponse(UBSE_ERR_NOT_EXIST, requestId, response);
                                              delete[] data;
                                          }).detach();
                                          return static_cast<uint32_t>(UBSE_OK);
                                      }),
              UBSE_OK);
    StartServer(*server);
    EXPECT_EQ(CallFdList(), UBSE_ERR_NOT_EXIST);
    auto records = RecordsWithPrefix("[IpcRequest]");
    ASSERT_EQ(records.size(), 1);
    EXPECT_THAT(records[0], HasSubstr("[IpcRequest][type: OperateLog]" + FailResult(UBSE_ERR_NOT_EXIST)));
    EXPECT_THAT(records[0], HasSubstr(AuditPeerFields()));
}

// 应答体超过UBSE_MESSAGE_SIZE: 传输层改写为UBSE_ERROR_INVAL之后才收口审计, 不能按handler原状态码记成成功
TEST_F(TestUbseIpcServerAudit, OversizedResponseWritesFailRecordWithInval)
{
    EXPECT_EQ(server->RegisterHandler(UBSE_MEM, UBSE_MEM_FD_LIST,
                                      [serverPtr = server.get()](const UbseIpcMessage&, const UbseRequestContext& ctx) {
                                          UbseIpcMessage response{nullptr, UBSE_MESSAGE_SIZE + 1};
                                          return serverPtr->SendResponse(UBSE_OK, ctx.requestId, response);
                                      }),
              UBSE_OK);
    StartServer(*server);
    EXPECT_EQ(CallFdList(), UBSE_ERROR_INVAL);
    auto records = RecordsWithPrefix("[IpcRequest]");
    ASSERT_EQ(records.size(), 1);
    EXPECT_THAT(records[0], HasSubstr("[IpcRequest][type: OperateLog]" + FailResult(UBSE_ERROR_INVAL)));
    EXPECT_THAT(records[0], HasSubstr(AuditPeerFields()));
}

// handler已返回但尚未回包(异步接口在途)时服务停止: 已受理请求须按daemon不可达收口落审计, 不能静默丢失
TEST_F(TestUbseIpcServerAudit, StopClosesPendingAcceptedRequestWithDaemonUnreachableRecord)
{
    EXPECT_EQ(server->RegisterHandler(UBSE_MEM, UBSE_MEM_FD_LIST,
                                      [](const UbseIpcMessage&, const UbseRequestContext&) {
                                          return static_cast<uint32_t>(UBSE_OK); // 不回包, 模拟在途请求
                                      }),
              UBSE_OK);
    StartServer(*server);
    // 客户端socket路径为thread_local, 业务调用须在主线程; 辅助线程等待请求受理并暂存后停止服务, 主线程调用在连接关闭后返回
    std::thread stopper([this]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        EXPECT_TRUE(RecordsWithPrefix("[IpcRequest]").empty());
        server->Stop();
    });
    (void)CallFdList();
    stopper.join();
    auto records = RecordsWithPrefix("[IpcRequest]");
    ASSERT_EQ(records.size(), 1);
    EXPECT_THAT(records[0], HasSubstr("[IpcRequest][type: OperateLog]" + FailResult(UBSE_ERR_DAEMON_UNREACHABLE)));
    EXPECT_THAT(records[0], HasSubstr(AuditPeerFields()));
}

// ====================== 审计上报(客户端入口层) ======================
// 审计上报handler只在UbseApiServerModule::Start()内注册, 而Start绑定的是正式socket路径;
// 这里把Start的外部依赖打桩, 仅截获其注册的handler, 截获后立即还原桩, 不影响用例自己的服务实例
static UbseIpcHandler g_capturedAuditReportHandler;

static uint32_t CaptureRegisterHandler(UbseIpcServer*, uint16_t moduleCode, uint16_t opCode, UbseIpcHandler handler)
{
    if (moduleCode == UBSE_AUDIT && opCode == UBSE_AUDIT_REPORT) {
        g_capturedAuditReportHandler = std::move(handler);
    }
    return static_cast<uint32_t>(UBSE_OK);
}

// handler应答经api::server::SendResponse发送; 正式环境发往模块持有的服务实例, 用例中转发到用例自己的服务实例
static UbseIpcServer* g_responseServer = nullptr;

static uint32_t ForwardSendResponse(uint32_t statusCode, uint64_t requestId, UbseIpcMessage& response)
{
    return g_responseServer->SendResponse(statusCode, requestId, response);
}

// 取出daemon侧审计上报handler并注册到用例的服务实例
static bool RegisterAuditReportHandler(UbseIpcServer& server)
{
    g_capturedAuditReportHandler = nullptr;
    MOCKER(&UbseIpcServer::Start).stubs().will(returnValue(UBSE_OK));
    MOCKER(&api::server::UbseApiServerAuthManager::LoadAuthConfig).stubs().will(returnValue(UBSE_OK));
    MOCKER(&UbseIpcServer::RegisterHandler).stubs().will(invoke(CaptureRegisterHandler));
    api::server::UbseApiServerModule module;
    bool started = module.Start() == UBSE_OK;
    module.Stop();
    MOCKER(&UbseIpcServer::Start).reset();
    MOCKER(&api::server::UbseApiServerAuthManager::LoadAuthConfig).reset();
    MOCKER(&UbseIpcServer::RegisterHandler).reset();
    if (!started || !g_capturedAuditReportHandler) {
        return false;
    }
    api::server::UbseApiServerAuthManager::GetInstance().AddObjectMapping(UBSE_AUDIT, UBSE_AUDIT_REPORT,
                                                                          "test.ipc.audit");
    g_responseServer = &server;
    MOCKER(&api::server::SendResponse).stubs().will(invoke(ForwardSendResponse));
    return server.RegisterHandler(UBSE_AUDIT, UBSE_AUDIT_REPORT, g_capturedAuditReportHandler) == UBSE_OK;
}

static std::string AuditClientFields()
{
    return "source=client, clientUid=" + std::to_string(getuid()) + ", clientPid=" + std::to_string(getpid()) +
           ", requestId=";
}

// 审计上报请求本身不产生请求级审计(不递归): 仅写出一条命令级[ubsectl]记录, 身份取连接凭证;
// 内容中的换行等控制字符与方括号被daemon过滤, 不能借参数伪造审计记录行或字段
TEST_F(TestUbseIpcServerAudit, AuditReportIsAcceptedWithoutRecursiveRecord)
{
    ASSERT_TRUE(RegisterAuditReportHandler(*server));
    StartServer(*server);
    EXPECT_EQ(ubse_audit_report(UBSE_AUDIT_TYPE_OPERATE, UBSE_AUDIT_REPORTER_CLI, 1, 0,
                                "cmd=ubsectl mem list\r\n--detail][result=success], stage=validate"),
              UBSE_OK);
    auto records = RecordsWithPrefix("[ubsectl]");
    ASSERT_EQ(records.size(), 1);
    EXPECT_THAT(records[0], HasSubstr("[ubsectl][type: OperateLog][result=success] " + AuditClientFields()));
    EXPECT_THAT(records[0], HasSubstr(", cmd=ubsectl mem list  --detail)(result=success), stage=validate"));
    EXPECT_EQ(records[0].find_first_of("\r\n"), std::string::npos);
    EXPECT_TRUE(RecordsWithPrefix("[IpcRequest]").empty());
    EXPECT_TRUE(RecordsWithPrefix("[AuditReport]").empty());
}

// 安全类上报(证书/密钥变更)落安全审计, 失败时带错误码
TEST_F(TestUbseIpcServerAudit, SecurityAuditReportWritesSecurityLog)
{
    ASSERT_TRUE(RegisterAuditReportHandler(*server));
    StartServer(*server);
    EXPECT_EQ(ubse_audit_report(UBSE_AUDIT_TYPE_SECURITY, UBSE_AUDIT_REPORTER_CLI, 0, UBSE_ERR_INVALID_ARG,
                                "cmd=ubsectl cert import"),
              UBSE_OK);
    auto records = RecordsWithPrefix("[ubsectl]");
    ASSERT_EQ(records.size(), 1);
    EXPECT_THAT(records[0], HasSubstr("[ubsectl][type: SecurityLog]" + FailResult(UBSE_ERR_INVALID_ARG) + " " +
                                      AuditClientFields()));
    EXPECT_THAT(records[0], HasSubstr(", cmd=ubsectl cert import"));
    EXPECT_TRUE(RecordsWithPrefix("[IpcRequest]").empty());
}

// 非白名单来源的上报被拒绝并留痕: 上报方不能自选接口名伪装成daemon侧审计记录
TEST_F(TestUbseIpcServerAudit, AuditReportFromUnknownReporterIsRejected)
{
    ASSERT_TRUE(RegisterAuditReportHandler(*server));
    StartServer(*server);
    EXPECT_EQ(ubse_audit_report(UBSE_AUDIT_TYPE_OPERATE, "x][result=success]", 1, 0, "cmd=ut"), UBSE_ERR_INVALID_ARG);
    auto records = RecordsWithPrefix("[AuditReport]");
    ASSERT_EQ(records.size(), 1);
    EXPECT_THAT(records[0],
                HasSubstr("[AuditReport][type: SecurityLog]" + FailResult(UBSE_ERR_INVALID_ARG) +
                          " source=daemon, reason=unsupportedReporter, reporter=x)(result=success), clientUid=" +
                          std::to_string(getuid()) + ", clientPid=" + std::to_string(getpid()) + ", requestId="));
    EXPECT_TRUE(RecordsWithPrefix("[ubsectl]").empty());
    EXPECT_TRUE(RecordsWithPrefix("[IpcRequest]").empty());
}

// 非可信用户不能提交审计记录: 在受理层即被拒绝, 不写出任何命令级记录
TEST_F(TestUbseIpcServerAudit, AuditReportFromUnauthorizedUserIsRejected)
{
    ASSERT_TRUE(RegisterAuditReportHandler(*server));
    g_auditStubUserName = "unauthorized_user";
    StartServer(*server);
    EXPECT_EQ(ubse_audit_report(UBSE_AUDIT_TYPE_OPERATE, UBSE_AUDIT_REPORTER_CLI, 1, 0, "cmd=ubsectl mem list"),
              UBSE_ERR_PERMISSION_DENIED);
    EXPECT_TRUE(RecordsWithPrefix("[ubsectl]").empty());
}

// ====================== CLI来源聚合 ======================
// 以ubsectl为可执行文件名链接一份UT二进制: daemon按/proc/<pid>/exe识别CLI来源
static std::string PrepareCliExecutable()
{
    char exePath[PATH_MAX] = {0};
    auto len = readlink("/proc/self/exe", exePath, sizeof(exePath) - 1);
    if (len <= 0) {
        return {};
    }
    exePath[len] = '\0';
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = fs::path(exePath).parent_path() / ("ubse_ut_cli_" + std::to_string(getpid()));
    const fs::path cliExe = dir / UBSE_AUDIT_REPORTER_CLI;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    fs::create_hard_link(exePath, cliExe, ec); // 优先硬链接, 不占额外空间
    if (ec) {
        fs::copy_file(exePath, cliExe, fs::copy_options::overwrite_existing, ec);
    }
    if (ec) {
        ADD_FAILURE() << "Prepare cli executable failed: " << ec.message();
        fs::remove_all(dir, ec);
        return {};
    }
    return cliExe.string();
}

static void RemoveCliExecutable(const std::string& cliExe)
{
    if (!cliExe.empty()) {
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path(cliExe).parent_path(), ec);
    }
}

static void IgnoreIpcLog(uint32_t, const char*) {}

// CLI辅助用例: 仅在以ubsectl为名的子进程中执行(socket路径与调用次数经环境变量传入), 常规运行时跳过
TEST(TestUbseIpcServerAuditCli, Run)
{
    const char* socketPath = getenv("UBSE_UT_CLI_SOCKET_PATH");
    const char* calls = getenv("UBSE_UT_CLI_CALLS");
    if (socketPath == nullptr || calls == nullptr) {
        GTEST_SKIP() << "Only runs in the ubsectl child process";
    }
    UbseIpcLog::SetLogFunc(IgnoreIpcLog);
    ubse_socket_path_set(socketPath);
    int total = atoi(calls);
    for (int i = 0; i < total; ++i) {
        ASSERT_EQ(CallFdList(), static_cast<uint32_t>(UBSE_OK));
    }
}

// 启动CLI子进程对用例的服务实例发起calls次调用; 子进程环境在fork前构建, fork后仅调用execve
static pid_t RunCliProcess(const std::string& cliExe, const std::string& socketPath, int calls)
{
    std::vector<std::string> envStore;
    for (char** e = environ; *e != nullptr; ++e) {
        envStore.emplace_back(*e);
    }
    envStore.push_back("UBSE_UT_CLI_SOCKET_PATH=" + socketPath);
    envStore.push_back("UBSE_UT_CLI_CALLS=" + std::to_string(calls));
    std::vector<char*> envPointers;
    for (auto& e : envStore) {
        envPointers.push_back(e.data());
    }
    envPointers.push_back(nullptr);
    std::string arg0 = UBSE_AUDIT_REPORTER_CLI;
    std::string filter = "--gtest_filter=TestUbseIpcServerAuditCli.Run";
    std::vector<char*> args{arg0.data(), filter.data(), nullptr};
    pid_t pid = fork();
    if (pid == 0) {
        execve(cliExe.c_str(), args.data(), envPointers.data());
        _exit(127);
    }
    int status = 0;
    if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        return -1;
    }
    return pid;
}

// CLI来源的多次调用聚合为一条[ubsectl]记录: 多次调用带calls汇总, 单次调用不带; 不逐条落[IpcRequest]
TEST_F(TestUbseIpcServerAudit, CliCallsAreAggregatedIntoOneRecord)
{
    RegisterOkHandler(*server);
    StartServer(*server);
    std::string cliExe = PrepareCliExecutable();
    ASSERT_FALSE(cliExe.empty());
    std::string socketPath = GetAuditSocketPath();

    pid_t cliPid = RunCliProcess(cliExe, socketPath, 2);
    ASSERT_GT(cliPid, 0);
    ASSERT_TRUE(WaitRecords("[ubsectl]", 1, AUDIT_RECORD_WAIT_MS));
    auto records = RecordsWithPrefix("[ubsectl]");
    ASSERT_EQ(records.size(), 1);
    EXPECT_THAT(records[0],
                HasSubstr("[ubsectl][type: OperateLog][result=success] " + AuditApiFields() + ", requestId="));
    EXPECT_THAT(
        records[0],
        HasSubstr(", uid=" + std::to_string(getuid()) + ", pid=" + std::to_string(cliPid) +
                  ", bodyLen=10, calls=mem.fd_list:2, cmd=ubsectl --gtest_filter=TestUbseIpcServerAuditCli.Run"));

    pid_t singleCliPid = RunCliProcess(cliExe, socketPath, 1);
    ASSERT_GT(singleCliPid, 0);
    ASSERT_TRUE(WaitRecords("[ubsectl]", 2, AUDIT_RECORD_WAIT_MS));
    records = RecordsWithPrefix("[ubsectl]");
    ASSERT_EQ(records.size(), 2);
    EXPECT_THAT(records[1], HasSubstr(", pid=" + std::to_string(singleCliPid) +
                                      ", bodyLen=10, cmd=ubsectl --gtest_filter=TestUbseIpcServerAuditCli.Run"));
    EXPECT_EQ(records[1].find("calls="), std::string::npos);
    EXPECT_TRUE(RecordsWithPrefix("[IpcRequest]").empty());
    RemoveCliExecutable(cliExe);
}

} // namespace ubse::ut::ipc
