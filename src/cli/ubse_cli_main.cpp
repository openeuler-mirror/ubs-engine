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
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cstring>
#include <iostream>

#include "ubse_cli_reg.h"
#include "ubse_cli_whitelist.h"
#include "ubse_common_def.h"
#include "ubse_conf_module.h"
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_ipc_client.h"
#include "ubse_ipc_log.h"

using namespace ubse::cli::reg;
using namespace ubse::cli::framework;

constexpr size_t TIMEOUT_SECONDS = 30;
constexpr size_t MIN_NUM_PARAMS = 1;
constexpr size_t MAX_NUM_PARAMS = 43;
constexpr size_t CHECK_PARAM_NUMS = 2;
constexpr size_t ODD_CHECK_INTERVAL = 2;

namespace {
// 拼接命令参数用于命令级审计内容
std::string UbseCliJoinAuditArgs(const std::vector<std::string>& args)
{
    std::string joined{};
    for (size_t i = 0; i < args.size(); ++i) {
        if (i != 0) {
            joined += " ";
        }
        joined += args[i];
    }
    return joined;
}

void SignalHandler(int signum)
{
    // 信号处理函数内仅允许异步信号安全(async-signal-safe)操作：
    // std::cout与exit均非信号安全，exit执行静态对象析构时等待指示器线程可能持有io_mutex_导致死锁，
    // 此处使用write直接输出并以_Exit终止（不执行析构与atexit）
    if (signum == SIGALRM) {
        // 文案中的超时秒数需与TIMEOUT_SECONDS保持一致
        constexpr char msg[] = "ERROR: Timeout 30s.\n";
        auto unused = write(STDERR_FILENO, msg, sizeof(msg) - 1);
        (void)unused;
    }
    _Exit(signum);
}
} // namespace

int ValidateStartupConditions(int argc, char* argv[])
{
    if (static_cast<size_t>(argc) < MIN_NUM_PARAMS || static_cast<size_t>(argc) > MAX_NUM_PARAMS) {
        UbseCliDisplayOnScreen::UbseCliDisplayWordsWithoutSeparation("ERROR: Unsupported number of parameters");
        return UBSE_ERROR;
    }
    if (argv == nullptr) {
        UbseCliDisplayOnScreen::UbseCliDisplayWordsWithoutSeparation("ERROR: System input data is empty.");
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

int main(int argc, char* argv[])
{
    auto validRet = ValidateStartupConditions(argc, argv);
    if (validRet != UBSE_OK) {
        return validRet;
    }

    UbseCliModuleRegistry::GetInstance().UbseCliCallAllModuleSignUp();

    // UDS场景下socket路径存在时不需要初始化配置模块；仅vsock场景需要读取配置
    struct stat socketStat = {};
    if (stat(ubse::common::def::UBSE_UDS_SOCKET_PATH.c_str(), &socketStat) != 0) {
        auto& ctx = ubse::context::UbseContext::GetInstance();
        auto confModule = std::make_shared<ubse::config::UbseConfModule>();
        if (confModule != nullptr) {
            confModule->Initialize();
            confModule->Start();
            ctx.template RegisterModuleInstance<ubse::config::UbseConfModule>(confModule);
        }
    }

    UbseCliWhitelist whitelist;
    std::vector<std::string> args;
    args.reserve(static_cast<unsigned long>(argc));
    for (size_t i = 1; i < static_cast<size_t>(argc); ++i) {
        if ((i <= CHECK_PARAM_NUMS && !whitelist.UbseCliIsAllowed(std::string(argv[i]))) ||
            (i % ODD_CHECK_INTERVAL == 1 && !whitelist.UbseCliIsAllowed(std::string(argv[i])))) {
            UbseCliDisplayOnScreen::UbseCliDisplayWordsWithoutSeparation("ERROR: Invalid characters in the whitelist.");
            return UBSE_ERROR;
        }
        args.emplace_back(argv[i]);
    }
    if (UbseCliModuleRegistry::GetInstance().UbseCliHelpInfoParse(args)) {
        return UBSE_OK;
    }
    if (args.size() < CHECK_PARAM_NUMS) {
        UbseCliDisplayOnScreen::UbseCliDisplayWordsWithoutSeparation(
            "ERROR: Unrecognized command.Please try 'ubsectl --help' for more info.\n");
        return UBSE_ERROR;
    }
    if (!UbseCliModuleRegistry::GetInstance().UbseCliGetParseTool().UbseCliArgsParse(args)) {
        return UBSE_ERROR;
    }
    if (signal(SIGALRM, SignalHandler) == SIG_ERR) {
        UbseCliDisplayOnScreen::UbseCliDisplayWordsWithoutSeparation("ERROR: signal=SIGALRM error=register_failed\n");
        return UBSE_ERROR;
    }
    struct itimerval timer = {};
    timer.it_value.tv_sec = TIMEOUT_SECONDS;
    if (setitimer(ITIMER_REAL, &timer, nullptr) != 0) {
        UbseCliDisplayOnScreen::UbseCliDisplayWordsWithoutSeparation("ERROR: Set timer failed. " +
                                                                     std::string(strerror(errno)) + "\n");
        return UBSE_ERROR;
    }
    // 取消ipc日志
    ubse::ipc::UbseIpcLog::SetLogFunc([]([[maybe_unused]] uint32_t level, [[maybe_unused]] const char* message) {});
    // 关闭SDK调用级审计，保证一条CLI命令只产生一条命令级审计日志
    ubse_audit_suppress_set(1);
    auto cmdResult = UbseCliModuleRegistry::GetInstance().UbseCliGetMatchCommand().commandFunc(
        UbseCliModuleRegistry::GetInstance().UbseCliGetParseTool().UbseCliGetInputOptionMap());
    bool cmdSuccess = false;
    int cmdErrCode = 0;
    if (cmdResult != nullptr) {
        cmdResult->UbseCliDisplayResult();
        cmdSuccess = cmdResult->UbseCliIsSuccess();
        cmdErrCode = cmdResult->UbseCliGetErrCode();
    }
    int timerRet = setitimer(ITIMER_REAL, nullptr, nullptr);
    if (timerRet != 0) {
        UbseCliDisplayOnScreen::UbseCliDisplayWordsWithoutSeparation("ERROR: Set timer failed. " +
                                                                     std::string(strerror(errno)) + "\n");
        return UBSE_ERROR;
    }
    // 命令级审计：一条CLI命令对应一条审计日志（置于setitimer错误处理之后，避免socket调用覆盖errno）
    std::string auditContent = "cmd=" + UbseCliJoinAuditArgs(args);
    // 审计为旁路，失败不改变命令退出码；CLI已关闭IPC日志，需显式向stderr提示，避免审计无感丢失（不走stdout，防止污染命令输出）
    if (ubse_audit_report("ubsectl", cmdSuccess ? 1 : 0, cmdErrCode, auditContent.c_str()) != UBSE_OK) {
        std::cerr << "WARNING: Command executed but audit report may be lost." << std::endl;
    }
    return UBSE_OK;
}