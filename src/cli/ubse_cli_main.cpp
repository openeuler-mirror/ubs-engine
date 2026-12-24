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
#include "ubse_ipc_common.h"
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

// CLI命令级审计: 进入daemon的命令由daemon在请求级审计中统一记录(含内核视角的命令行与真实结果), CLI不重复上报;
// CLI仅上报daemon看不到的两类命令, 并以stage标注:
// - validate/setup: 未进入daemon就被拒绝的命令(参数校验/白名单/定时器设置失败)
// - local:          未向daemon发送业务请求、仅在本进程内完成的命令(如证书文件导入/删除), 按真实结果上报
// 审计为旁路, 上报失败不改变命令退出码; CLI已关闭IPC日志, 需显式向stderr提示(不走stdout, 防止污染命令输出)
// auditType: 取值ubse_audit_type_t, 证书等安全配置变更命令传UBSE_AUDIT_TYPE_SECURITY, 其余为操作审计
void ReportCliAudit(const std::string& cmdArgs, uint8_t auditType, const char* stage, bool success, int errCode)
{
    std::string content = "cmd=" + cmdArgs + ", stage=" + stage;
    if (ubse_audit_report(auditType, UBSE_AUDIT_REPORTER_CLI, success ? 1 : 0, errCode, content.c_str()) != UBSE_OK) {
        std::cerr << "WARNING: Command executed but audit report may be lost." << std::endl;
    }
}

void SignalHandler(int signum)
{
    // 信号处理函数内仅允许异步信号安全(async-signal-safe)操作：
    // std::cout与exit均非信号安全，exit执行静态对象析构时等待指示器线程可能持有io_mutex_导致死锁，
    // 此处使用write直接输出并以_Exit终止（不执行析构与atexit）。
    // 超时被杀时CLI无法上报结果; 命令已进入daemon的, daemon按处理超时收口落审计; 未进入daemon的已在拒绝阶段上报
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

    // 取消ipc日志: 早期校验失败的路径也要上报审计, 日志静默必须先于任何IPC调用
    ubse::ipc::UbseIpcLog::SetLogFunc([]([[maybe_unused]] uint32_t level, [[maybe_unused]] const char* message) {});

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
            // 非法请求也要留痕: 记录被拒绝的命令(含触发拒绝的参数)
            ReportCliAudit(UbseCliJoinAuditArgs(args) + " " + argv[i], UBSE_AUDIT_TYPE_OPERATE, "validate", false,
                           UBSE_ERROR);
            return UBSE_ERROR;
        }
        args.emplace_back(argv[i]);
    }
    if (UbseCliModuleRegistry::GetInstance().UbseCliHelpInfoParse(args)) {
        return UBSE_OK;
    }
    // 未通过校验、不会执行的命令同样记录审计, 并标注拒绝阶段
    auto rejectBeforeExec = [&args](const char* reason) {
        ReportCliAudit(UbseCliJoinAuditArgs(args), UBSE_AUDIT_TYPE_OPERATE, reason, false, UBSE_ERROR);
        return UBSE_ERROR;
    };
    if (args.size() < CHECK_PARAM_NUMS) {
        UbseCliDisplayOnScreen::UbseCliDisplayWordsWithoutSeparation(
            "ERROR: Unrecognized command.Please try 'ubsectl --help' for more info.\n");
        return rejectBeforeExec("validate");
    }
    if (!UbseCliModuleRegistry::GetInstance().UbseCliGetParseTool().UbseCliArgsParse(args)) {
        return rejectBeforeExec("validate");
    }
    if (signal(SIGALRM, SignalHandler) == SIG_ERR) {
        UbseCliDisplayOnScreen::UbseCliDisplayWordsWithoutSeparation("ERROR: signal=SIGALRM error=register_failed\n");
        return rejectBeforeExec("setup");
    }
    struct itimerval timer = {};
    timer.it_value.tv_sec = TIMEOUT_SECONDS;
    if (setitimer(ITIMER_REAL, &timer, nullptr) != 0) {
        UbseCliDisplayOnScreen::UbseCliDisplayWordsWithoutSeparation("ERROR: Set timer failed. " +
                                                                     std::string(strerror(errno)) + "\n");
        return rejectBeforeExec("setup");
    }
    // 进入daemon的命令由daemon的请求级审计记录(含命令行与真实结果), CLI不重复上报
    auto cmdResult = UbseCliModuleRegistry::GetInstance().UbseCliGetMatchCommand().commandFunc(
        UbseCliModuleRegistry::GetInstance().UbseCliGetParseTool().UbseCliGetInputOptionMap());
    bool cmdSuccess = false;
    int cmdErrCode = 0;
    if (cmdResult != nullptr) {
        cmdResult->UbseCliDisplayResult();
        cmdSuccess = cmdResult->UbseCliIsSuccess();
        cmdErrCode = cmdResult->UbseCliGetErrCode();
    } else {
        // 命令未返回结果对象属于CLI内部错误: 显式提示并以非零码收口, 不能静默按成功退出
        UbseCliDisplayOnScreen::UbseCliDisplayWordsWithoutSeparation("ERROR: Command returned no result.\n");
        cmdErrCode = UBSE_ERR_INTERNAL;
    }
    int timerRet = setitimer(ITIMER_REAL, nullptr, nullptr);
    if (timerRet != 0) {
        UbseCliDisplayOnScreen::UbseCliDisplayWordsWithoutSeparation("ERROR: Set timer failed. " +
                                                                     std::string(strerror(errno)) + "\n");
        return UBSE_ERROR;
    }
    // 未向daemon发送任何业务请求的命令(如证书文件导入/删除, 仅在本进程内完成)没有daemon侧记录, 由CLI上报真实结果
    if (ubse_ipc_has_sent_request() == 0) {
        uint8_t auditType = UbseCliModuleRegistry::GetInstance().UbseCliGetMatchCommand().auditType;
        ReportCliAudit(UbseCliJoinAuditArgs(args), auditType, "local", cmdSuccess, cmdErrCode);
    }
    return (cmdResult == nullptr || !cmdSuccess) ? UBSE_ERROR : UBSE_OK;
}
