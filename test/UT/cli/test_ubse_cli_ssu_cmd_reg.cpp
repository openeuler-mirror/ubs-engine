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

#include "test_ubse_cli_ssu_cmd_reg.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>

#include <mockcpp/mockcpp.hpp>

#include "ubse_cli_ssu_cmd_reg.h"
#include "ubse_cli_ssu_error.h"
#include "ubse_error.h"
#include "ubse_ipc_client.h"
#include "ubse_ipc_common.h"
#include "test_ubse_cli_ssu_mock_invoke.h"

namespace ubse::ut::cli {
using namespace ubse::cli::framework;
using namespace ubse::cli::reg;
using namespace ubse::plugin::service::ssu;
namespace {
constexpr uint64_t GIB = 1024ULL * 1024ULL * 1024ULL;
constexpr uint16_t SSU_MODULE_CODE = static_cast<uint16_t>(UBSE_SSU);
const std::string ALLOWED_NAME_CHARACTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.:-_";
const std::string ALLOWED_DEV_NAME_CHARACTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-";

constexpr uint16_t SsuOpCode(ubse_ipc_ssu_op_code_t opCode)
{
    return static_cast<uint16_t>(opCode);
}

// 期望文本与 ubse_cli_ssu_cmd_reg.cpp 中固定错误/提示信息逐字一致，任何文案改动都会被用例捕获。
const std::string ERR_NAME_REQUIRED = "ERROR: The option -n or --name is required.";
const std::string ERR_SIZE_REQUIRED = "ERROR: The option -s or --size is required.";
const std::string ERR_INVALID_NAME_PREFIX = "ERROR: Invalid name.";
const std::string ERR_INVALID_SIZE =
    "ERROR: Invalid size. The value must be an integer number of GiB with uppercase G suffix, minimum 1G.";
const std::string ERR_INVALID_LBA = "ERROR: Invalid lba. The value must be 512B or 4K.";
const std::string ERR_INVALID_STRATEGY = "ERROR: Invalid strategy. The value must be Linear or Striped.";
const std::string ERR_INVALID_HOST_NQN = "ERROR: Invalid host_nqn. The value must be 1-68 characters.";
const std::string ERR_INVALID_SRC_EID =
    "ERROR: Invalid src_eid. The value must be 1-" + std::to_string(SSU_CLI_MAX_SRC_EID_LENGTH) + " characters.";
const std::string ERR_INVALID_ATTACH_TYPE = "ERROR: Invalid type. The value must be Linear or Striped.";
const std::string ERR_ATTACH_AGGREGATION_REQUIRES_TYPE =
    "ERROR: The option --dev_name, --level or --chunk_size requires --type Linear or Striped.";
const std::string ERR_DETACH_DEV_NAME_REQUIRES_TYPE = "ERROR: The option --dev_name requires --type Linear or Striped.";
const std::string ERR_SUMMARY_REJECTS_NAME =
    "ERROR: The option -n or --name is only valid when --type is alloc_detail.";
const std::string ERR_LINEAR_DEV_NAME_REQUIRED =
    "ERROR: The option -d or --dev_name is required when --type is Linear.";
const std::string ERR_STRIPED_DEV_NAME_REQUIRED =
    "ERROR: The option -d or --dev_name is required when --type is Striped.";
const std::string ERR_INVALID_DEV_NAME =
    "ERROR: Invalid dev_name. The value must be 1-32 characters and contain only letters, digits, '_', '-' or '.'.";
const std::string ERR_INVALID_DEV_NAME_PREFIX = "ERROR: Invalid dev_name.";
const std::string ERR_STRIPED_ONLY_OPTIONS =
    "ERROR: The option --level or --chunk_size is only valid when --type is Striped.";
const std::string ERR_STRIPED_LEVEL_REQUIRED = "ERROR: The option -l or --level is required when --type is Striped.";
const std::string ERR_STRIPED_CHUNK_SIZE_REQUIRED =
    "ERROR: The option -c or --chunk_size is required when --type is Striped.";
const std::string ERR_INVALID_LEVEL = "ERROR: Invalid level. The value must be raid0 or raid5.";
const std::string ERR_INVALID_CHUNK_SIZE =
    "ERROR: Invalid chunk_size. The value must be 4K, 16K, 32K, 64K, 128K, 256K or 512K.";
const std::string ERR_STRIPED_NS_NUM_REQUIRED = "ERROR: Striped strategy requires ns_num to be at least 2.";
const std::string ERR_DESERIALIZATION = "ERROR: Deserialization failed in client.";
const std::string ERR_INVALID_ARG = "ERROR: The SSU request contains invalid arguments.";
const std::string ERR_ACCESS_DENIED = "ERROR: Access to the SSU allocation is denied.";
const std::string ERR_TIMED_OUT = "ERROR: The SSU operation timed out.";
const std::string ERR_ALREADY_ALLOCATED = "ERROR: The SSU allocation already exists.";
const std::string ERR_ALREADY_ATTACHED = "ERROR: The SSU allocation is already attached.";
const std::string ERR_NO_NEED_FREE = "ERROR: The SSU allocation does not exist or has already been deleted.";
const std::string ERR_NO_NEED_DETACH = "ERROR: The SSU allocation is already detached or has not been attached.";
const std::string INFO_SPACE_NOT_FOUND = "INFO: The SSU allocation does not exist.";
const std::string ERR_NEED_DETACH_BEFORE_FREE = "ERROR: The SSU allocation is attached. Detach it before deleting it.";
const std::string ERR_STRATEGY_MISMATCH =
    "ERROR: The SSU allocation strategy does not match the attach or detach type.";
const std::string ERR_ATTACHER_MISMATCH = "ERROR: The SSU allocation is attached by another node.";
const std::string ERR_SPACE_FAULTED =
    "ERROR: The SSU allocation is on a faulted device. It cannot be attached or detached; delete it to mitigate.";
const std::string INFO_MASTER_NOT_READY = "INFO: The SSU master ledger is not ready yet. Retry later.";
const std::string ERR_MOUNT_SUSPECTED =
    "ERROR: A stale local mount is suspected. Verify and clean up the local device, or delete the allocation.";
const std::string ERR_INSUFFICIENT_SPACE =
    "ERROR: Not enough free device space or tenant quota for the SSU allocation.";
const std::string ERR_NAME_DUPLICATED =
    "ERROR: Multiple allocations with the same name but different resource UUIDs exist. Specify a resource UUID to "
    "operate on a specific one.";
const std::string INFO_EMPTY = "INFO: No SSU allocation information found.";
const std::string INFO_EMPTY_CONNECT = "INFO: No SSU connect information found.";

// 捕获 UbseCliDisplayResult 写入 stdout 的文本，便于对回显内容做子串断言。
std::string Render(const std::shared_ptr<UbseCliResultEcho>& result)
{
    testing::internal::CaptureStdout();
    result->UbseCliDisplayResult();
    return testing::internal::GetCapturedStdout();
}

// 注册 SSU 命令并捕获指定命令的 -h 输出，直接覆盖命令注册提供给框架的帮助描述。
std::string RenderSsuHelp(const std::string& command)
{
    testing::internal::CaptureStdout();
    EXPECT_TRUE(UbseCliModuleRegistry::GetInstance().UbseCliHelpInfoParse({command, "ssu", "-h"}));
    return testing::internal::GetCapturedStdout();
}

void RegisterSsuCommandsForHelp()
{
    UbseCliModuleRegistry::GetInstance().UbseCliReset();
    UbseCliRegSsuModule module;
    module.UbseCliSignUp();
    module.UbseCliRegisterCmd();
}

// 帮助渲染会按终端宽度换行，折叠空白后再断言完整语义，避免换行位置影响测试。
std::string CollapseWhitespace(const std::string& text)
{
    std::string collapsed;
    collapsed.reserve(text.size());
    bool pendingSpace = false;
    for (unsigned char ch : text) {
        if (std::isspace(ch) != 0) {
            pendingSpace = !collapsed.empty();
            continue;
        }
        if (pendingSpace) {
            collapsed.push_back(' ');
        }
        collapsed.push_back(static_cast<char>(ch));
        pendingSpace = false;
    }
    return collapsed;
}

// 渲染结果并断言包含指定子串，用于错误信息/表格内容的正向校验。
void ExpectRenderedContains(const std::shared_ptr<UbseCliResultEcho>& result, const std::string& needle)
{
    const std::string output = Render(result);
    EXPECT_NE(output.find(needle), std::string::npos) << output;
}

// 与生产代码同构：ns_num 区间随契约常量动态拼接，保证用例期望与实际错误文案一致。
std::string InvalidNsNumError()
{
    return "ERROR: Invalid ns_num. The value must be an integer in range " + std::to_string(SSU_CLI_DEFAULT_NS_NUM) +
           "-" + std::to_string(SSU_CLI_MAX_NS_NUM) + ".";
}

// 与生产代码同构：name 上限随契约常量动态拼接，避免错误文案再次滞留在旧的 48 字符边界。
std::string InvalidNameError()
{
    return "ERROR: Invalid name. The value must be 1-" + std::to_string(SSU_CLI_MAX_NAME_LENGTH) +
           " characters and contain only letters, digits, '.', ':', '-' or '_'.";
}

// 测试侧按 ASCII 契约识别字母和数字，避免 locale 影响完整 ASCII 字符集的分类。
bool IsAsciiAlphaNumeric(char ch)
{
    return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
}

bool IsAllowedNameCharacter(char ch)
{
    return IsAsciiAlphaNumeric(ch) || std::string(".:-_").find(ch) != std::string::npos;
}

bool IsAllowedDevNameCharacter(char ch)
{
    return IsAsciiAlphaNumeric(ch) || std::string("._-").find(ch) != std::string::npos;
}

// 对 CLI 字符白名单逐字符执行正向路径，调用前重置 IPC 捕获，防止前一次成功掩盖当前字符失败。
template <typename CheckAccepted>
void ForEveryAllowedCharacter(const std::string& allowedCharacters, const std::string& fieldName,
                              CheckAccepted checkAccepted)
{
    for (const char ch : allowedCharacters) {
        SCOPED_TRACE(fieldName + " allowed ASCII code: " + std::to_string(static_cast<unsigned char>(ch)));
        ResetSsuMockCapture();
        checkAccepted(std::string(1, ch));
    }
}

// 构造 alloc_detail 子命令的入参，name 可覆盖以测试不同 name 校验场景。
std::map<std::string, std::string> DetailParams(const std::string& name = "alloc-space-1")
{
    return {{"type", "alloc_detail"}, {"name", name}};
}

// 构造 connect_info 子命令的入参（VM 模式新增），name 可覆盖以测试不同 name 校验场景。
std::map<std::string, std::string> ConnectInfoParams(const std::string& name = "alloc-space-1")
{
    return {{"type", "connect_info"}, {"name", name}};
}

// 构造 create ssu 的最小合法入参（仅必填项），可选参数由各用例按需追加。
std::map<std::string, std::string> CreateParams()
{
    return {{"name", "alloc-space-1"}, {"size", "10G"}};
}

// 构造 delete ssu 的合法入参，name 可覆盖以测试不同 name 校验场景。
std::map<std::string, std::string> DeleteParams(const std::string& name = "alloc-space-1")
{
    return {{"name", name}};
}

// 构造 attach ssu 的最小合法入参，可选参数由各用例按需追加。
std::map<std::string, std::string> AttachParams()
{
    return {{"name", "alloc-space-1"}};
}

std::map<std::string, std::string> DetachParams()
{
    return {{"name", "alloc-space-1"}};
}

void ExpectAttachOutput(const std::shared_ptr<UbseCliResultEcho>& result)
{
    const std::string output = Render(result);
    EXPECT_NE(output.find("ns_dev_paths: /dev/nvme0n1,/dev/nvme1n1"), std::string::npos);
    EXPECT_EQ(output.find("\ndev_path:"), std::string::npos);
}

void ExpectAggregatedAttachOutput(const std::shared_ptr<UbseCliResultEcho>& result)
{
    const std::string output = Render(result);
    const auto nsPathsPos = output.find("ns_dev_paths: /dev/nvme0n1,/dev/nvme1n1");
    const auto devPathPos = output.find("dev_path: /dev/ubse_ssu0");
    EXPECT_NE(nsPathsPos, std::string::npos);
    EXPECT_NE(devPathPos, std::string::npos);
    EXPECT_LT(nsPathsPos, devPathPos);
}

// 详情表正向断言：覆盖表头合并行、列标题与典型数据行，确保 create/detail 回显布局完整。
// 字段对齐服务层 UbseSsuNameSpaceInfo：不含 using_type，含 ns_dev_path/namespace_id，无 SrcNqnList 表尾。
void ExpectDetailOutput(const std::shared_ptr<UbseCliResultEcho>& result)
{
    const std::string output = Render(result);
    EXPECT_NE(output.find("Name: alloc-space-1"), std::string::npos);
    EXPECT_NE(output.find("Strategy:Linear"), std::string::npos);
    EXPECT_NE(output.find("ns_uuid"), std::string::npos);
    EXPECT_NE(output.find("tgt_eid"), std::string::npos);
    EXPECT_NE(output.find("tgt_nqn"), std::string::npos);
    EXPECT_NE(output.find("namespace_id"), std::string::npos);
    EXPECT_NE(output.find("ns_dev_path"), std::string::npos);
    EXPECT_NE(output.find("ns_size"), std::string::npos);
    EXPECT_NE(output.find("lba_format"), std::string::npos);
    EXPECT_NE(output.find("uuid-aa"), std::string::npos);
    EXPECT_NE(output.find("/dev/nvme0n1"), std::string::npos);
    // create/alloc_detail 共用的详情表应原样展示应答中的 nsSize 字节值。
    EXPECT_NE(output.find("5368709120"), std::string::npos);
    EXPECT_EQ(output.find("5G"), std::string::npos);
    EXPECT_NE(output.find("4K"), std::string::npos);
    // 旧字段不再属于当前契约：详情表不应出现 using_type 列与 SrcNqnList 表尾。
    EXPECT_EQ(output.find("using_type"), std::string::npos);
    EXPECT_EQ(output.find("SrcNqnList"), std::string::npos);
}
} // namespace

void TestUbseCliSsuCmdReg::SetUp()
{
    ResetSsuMockCapture(); // 每个用例起始清空上次捕获，避免用例间状态串扰
}

void TestUbseCliSsuCmdReg::TearDown()
{
    MOCKER(&ubse_invoke_call).reset(); // 复位 ubse_invoke_call 桩，防止影响后续用例
    GlobalMockObject::verify();        // 校验本用例 mock 期望并释放桩资源
    UnsetVmModeEnv();                  // 清除 VM 模式覆盖项，避免污染其他用例
    UbseCliModuleRegistry::GetInstance().UbseCliReset();
    UbseCliModuleRegistry::GetInstance().UbseCliGetParseTool().UbseCliReset();
}

// SSU 对外错误码使用固定英文文案，其他错误码继续保留数字错误码。
TEST_F(TestUbseCliSsuCmdReg, SsuErrorMessageMapsKnownCodesAndPreservesUnknownCode)
{
    EXPECT_EQ(GetSsuErrorMessage(UBSE_ERR_INVALID_ARG), ERR_INVALID_ARG);
    EXPECT_EQ(GetSsuErrorMessage(UBSE_ERR_ACCESS_DENIED), ERR_ACCESS_DENIED);
    EXPECT_EQ(GetSsuErrorMessage(UBSE_ERR_TIMED_OUT), ERR_TIMED_OUT);
    EXPECT_EQ(GetSsuErrorMessage(UBSE_ERR_ALREADY_ALLOCATED), ERR_ALREADY_ALLOCATED);
    EXPECT_EQ(GetSsuErrorMessage(UBSE_ERR_ALREADY_ATTACHED), ERR_ALREADY_ATTACHED);
    EXPECT_EQ(GetSsuErrorMessage(UBSE_ERR_NO_NEED_FREE), ERR_NO_NEED_FREE);
    EXPECT_EQ(GetSsuErrorMessage(UBSE_ERR_NO_NEED_DETACH), ERR_NO_NEED_DETACH);
    EXPECT_EQ(GetSsuErrorMessage(UBSE_SSU_ERROR_SPACE_NOT_FOUND), INFO_SPACE_NOT_FOUND);
    EXPECT_EQ(GetSsuErrorMessage(UBSE_SSU_ERROR_NEED_DETACH_BEFORE_FREE), ERR_NEED_DETACH_BEFORE_FREE);
    EXPECT_EQ(GetSsuErrorMessage(UBSE_SSU_ERROR_STRATEGY_MISMATCH), ERR_STRATEGY_MISMATCH);
    EXPECT_EQ(GetSsuErrorMessage(UBSE_SSU_ERROR_ATTACHER_MISMATCH), ERR_ATTACHER_MISMATCH);
    EXPECT_EQ(GetSsuErrorMessage(UBSE_SSU_ERROR_SPACE_FAULTED), ERR_SPACE_FAULTED);
    EXPECT_EQ(GetSsuErrorMessage(UBSE_SSU_ERROR_MASTER_NOT_READY), INFO_MASTER_NOT_READY);
    EXPECT_EQ(GetSsuErrorMessage(UBSE_SSU_ERROR_MOUNT_SUSPECTED), ERR_MOUNT_SUSPECTED);
    EXPECT_EQ(GetSsuErrorMessage(UBSE_SSU_ERROR_INSUFFICIENT_SPACE), ERR_INSUFFICIENT_SPACE);
    EXPECT_EQ(GetSsuErrorMessage(UBSE_SSU_ERROR_NAME_DUPLICATED), ERR_NAME_DUPLICATED);
    EXPECT_EQ(GetSsuErrorMessage(4321), "ERROR: Internal error with error code 4321.");
}

/*
 * 用例描述:SignUp 后框架应登记 display/create/delete/attach/detach ssu 五条命令
 * 测试步骤:
 * 1、SetVmModeEnv(false) 强制 host 模式
 * 2、实例化 UbseCliRegSsuModule 并调用 UbseCliSignUp 与 UbseCliRegisterCmd
 * 预期结果:
 * 1、注册表中存在 display_ssu/create_ssu/delete_ssu/attach_ssu/detach_ssu 五条命令
 */
TEST_F(TestUbseCliSsuCmdReg, SignUpRegistersAllSsuCommands)
{
    // 显式强制 host 模式，避免注册结果依赖测试机 /etc/ubse/ubse.conf 的 vm_mode 配置。
    SetVmModeEnv(false);
    UbseCliModuleRegistry::GetInstance().UbseCliReset();
    UbseCliRegSsuModule module;
    module.UbseCliSignUp();
    module.UbseCliRegisterCmd();

    EXPECT_TRUE(UbseCliModuleRegistry::GetInstance().UbseCliCommandExist("display_ssu"));
    EXPECT_TRUE(UbseCliModuleRegistry::GetInstance().UbseCliCommandExist("create_ssu"));
    EXPECT_TRUE(UbseCliModuleRegistry::GetInstance().UbseCliCommandExist("delete_ssu"));
    EXPECT_TRUE(UbseCliModuleRegistry::GetInstance().UbseCliCommandExist("attach_ssu"));
    EXPECT_TRUE(UbseCliModuleRegistry::GetInstance().UbseCliCommandExist("detach_ssu"));
    UbseCliModuleRegistry::GetInstance().UbseCliReset();
}

/*
 * 用例描述:帮助应完整列出 SSU 枚举,并明确区分可显式输入的值与省略参数时的默认行为
 * 测试步骤:
 * 1、SetVmModeEnv(true) 后注册 SSU 命令并渲染 display/attach/detach 帮助
 * 2、折叠空白后逐项检索枚举文案
 * 预期结果:
 * 1、display 帮助含 alloc_summary/alloc_detail/connect_info 三类取值
 * 2、attach/detach 帮助分别含类型、RAID 级别与 chunk size 的完整枚举
 */
TEST_F(TestUbseCliSsuCmdReg, HelpListsSsuEnumValuesAndDefaults)
{
    SetVmModeEnv(true);
    RegisterSsuCommandsForHelp();

    const std::string display = CollapseWhitespace(RenderSsuHelp("display"));
    EXPECT_NE(display.find("SSU display type: allowed values are alloc_summary, alloc_detail or connect_info"),
              std::string::npos);

    // create ssu 在 VM 模式下不注册，其帮助文案随 host 模式用例断言。
    const std::string attach = CollapseWhitespace(RenderSsuHelp("attach"));
    EXPECT_NE(attach.find("SSU attach type: explicitly set Linear or Striped; when omitted, performs the ordinary "
                          "Normal space operation"),
              std::string::npos);
    EXPECT_NE(attach.find("SSU RAID level: allowed values are raid0 or raid5"), std::string::npos);
    EXPECT_NE(attach.find("SSU chunk size: allowed values are 4K, 16K, 32K, 64K, 128K, 256K or 512K"),
              std::string::npos);

    const std::string detach = CollapseWhitespace(RenderSsuHelp("detach"));
    EXPECT_NE(detach.find("SSU detach type: explicitly set Linear or Striped; when omitted, performs the ordinary "
                          "Normal space operation"),
              std::string::npos);
}

/*
 * 用例描述:host 模式下 display 的 -t 帮助文案不应出现 connect_info,且覆盖 create 帮助文案
 * 测试步骤:
 * 1、SetVmModeEnv(false) 后注册 SSU 命令并渲染 display 与 create 帮助
 * 预期结果:
 * 1、display 帮助仅含 alloc_summary/alloc_detail 两类,不含 connect_info
 * 2、create 帮助含 LBA 与 strategy 的完整枚举
 */
TEST_F(TestUbseCliSsuCmdReg, HelpDisplayTypeExcludesConnectInfoInHostMode)
{
    SetVmModeEnv(false);
    RegisterSsuCommandsForHelp();

    const std::string display = CollapseWhitespace(RenderSsuHelp("display"));
    EXPECT_NE(display.find("SSU display type: allowed values are alloc_summary or alloc_detail"), std::string::npos);
    EXPECT_EQ(display.find("connect_info"), std::string::npos);

    const std::string create = CollapseWhitespace(RenderSsuHelp("create"));
    EXPECT_NE(create.find("SSU LBA format: allowed values are 512B or 4K"), std::string::npos);
    EXPECT_NE(create.find("SSU allocation strategy: explicitly set Linear or Striped; if omitted, defaults to Normal"),
              std::string::npos);
}

// display ssu 缺少 -t 应返回必选参数错误，不进入 IPC。
TEST_F(TestUbseCliSsuCmdReg, DisplaySummaryRejectsMissingType)
{
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDisplaySsuFunc({}),
                           "ERROR: The option -t or --type is required.");
}

/*
 * 用例描述:display ssu 的 -t 取值非法时应按模式返回对应的非法类型错误
 * 测试步骤:
 * 1、SetVmModeEnv(false) 传入 -t unknown
 * 2、SetVmModeEnv(true) 传入 -t unknown
 * 预期结果:
 * 1、host 模式提示取值须为 alloc_summary 或 alloc_detail
 * 2、VM 模式提示取值须为 alloc_summary、alloc_detail 或 connect_info
 */
TEST_F(TestUbseCliSsuCmdReg, DisplaySummaryRejectsUnsupportedType)
{
    SetVmModeEnv(false);
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDisplaySsuFunc({{"type", "unknown"}}),
                           "ERROR: Invalid type. The value must be alloc_summary or alloc_detail.");
    SetVmModeEnv(true);
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDisplaySsuFunc({{"type", "unknown"}}),
                           "ERROR: Invalid type. The value must be alloc_summary, alloc_detail or connect_info.");
}

// alloc_summary 不接受 -n：传入 -n 应显式报错，且不进入 IPC 路径。
TEST_F(TestUbseCliSsuCmdReg, DisplaySummaryRejectsName)
{
    ExpectRenderedContains(
        UbseCliRegSsuModule::UbseCliDisplaySsuFunc({{"type", "alloc_summary"}, {"name", "alloc-space-1"}}),
        ERR_SUMMARY_REJECTS_NAME);
    EXPECT_EQ(g_ssuMockLastModuleCode, 0);
    EXPECT_EQ(g_ssuMockLastOpCode, 0);
}

// 摘要查询返回空列表时应输出 INFO 提示，并验证实际发出的 module/op code 正确。
TEST_F(TestUbseCliSsuCmdReg, DisplaySummaryReturnsInfoWhenEmpty)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_summary_invoke_call_empty));
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDisplaySsuFunc({{"type", "alloc_summary"}}), INFO_EMPTY);
    EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
    EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_LIST_ALLOC_INFO));
}

// 摘要表正向内容校验：表头列名与各分配的 name/size/strategy/resource_uuid 均应出现在输出中。
// size 由 nameSpaceList[*].nsSize 求和得出，并以原始字节值展示；
// resource_uuid 用于区分同名多份分配（脑裂合并遗留）。
TEST_F(TestUbseCliSsuCmdReg, DisplaySummaryPrintsNameSizeStrategy)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_summary_invoke_call_normal));
    const std::string output = Render(UbseCliRegSsuModule::UbseCliDisplaySsuFunc({{"type", "alloc_summary"}}));
    EXPECT_NE(output.find("name"), std::string::npos);
    EXPECT_NE(output.find("size"), std::string::npos);
    EXPECT_NE(output.find("strategy"), std::string::npos);
    EXPECT_NE(output.find("resource_uuid"), std::string::npos);
    EXPECT_NE(output.find("alloc-space-1"), std::string::npos);
    EXPECT_NE(output.find("10737418240"), std::string::npos);
    EXPECT_NE(output.find("Linear"), std::string::npos);
    EXPECT_NE(output.find("resource-uuid-1"), std::string::npos);
    EXPECT_NE(output.find("alloc-space-2"), std::string::npos);
    EXPECT_NE(output.find("21474836480"), std::string::npos);
    EXPECT_NE(output.find("Striped"), std::string::npos);
}

// 摘要响应中的 NORMAL 策略应展示为 Normal。
TEST_F(TestUbseCliSsuCmdReg, DisplaySummaryPrintsNormalStrategy)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_summary_invoke_call_normal_strategy));
    const std::string output = Render(UbseCliRegSsuModule::UbseCliDisplaySsuFunc({{"type", "alloc_summary"}}));
    EXPECT_NE(output.find("Normal"), std::string::npos);
}

// 非整 GiB 的摘要容量也应原样展示求和后的字节值。
TEST_F(TestUbseCliSsuCmdReg, DisplaySummaryPrintsRawSize)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_summary_invoke_call_subgib));
    const std::string output = Render(UbseCliRegSsuModule::UbseCliDisplaySsuFunc({{"type", "alloc_summary"}}));
    EXPECT_NE(output.find("536870912"), std::string::npos);
    EXPECT_EQ(output.find("0G"), std::string::npos);
}

// 详情表的 ns_size 应原样展示应答值，包括非整 GiB 容量。
TEST_F(TestUbseCliSsuCmdReg, DisplayDetailPrintsRawResponseSize)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_detail_invoke_call_subgib));
    const std::string output = Render(UbseCliRegSsuModule::UbseCliDisplaySsuFunc(DetailParams()));
    EXPECT_NE(output.find("536870912"), std::string::npos);
    EXPECT_EQ(output.find("0G"), std::string::npos);
}

// 摘要查询 IPC 返回非零错误码时，应回显含错误码的 Internal error 文案。
TEST_F(TestUbseCliSsuCmdReg, DisplaySummaryReturnsInternalErrorWithCode)
{
    MOCKER(&ubse_invoke_call).stubs().will(returnValue(1234));
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDisplaySsuFunc({{"type", "alloc_summary"}}),
                           "ERROR: Internal error with error code 1234.");
}

// 摘要查询返回损坏报文时，应返回客户端反序列化失败错误。
TEST_F(TestUbseCliSsuCmdReg, DisplaySummaryReturnsDeserializationErrorForBadResponse)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_summary_invoke_call_bad_response));
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDisplaySsuFunc({{"type", "alloc_summary"}}),
                           ERR_DESERIALIZATION);
}

// IPC 返回成功但 summary 响应体为空时，不应当作空列表，而应报客户端反序列化失败。
TEST_F(TestUbseCliSsuCmdReg, DisplaySummaryReturnsDeserializationErrorForEmptySuccessResponse)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_summary_invoke_call_empty_body));
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDisplaySsuFunc({{"type", "alloc_summary"}}),
                           ERR_DESERIALIZATION);
}

// alloc_detail 缺少 -n 应返回 name 必选参数错误。
TEST_F(TestUbseCliSsuCmdReg, DisplayDetailRejectsMissingName)
{
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDisplaySsuFunc({{"type", "alloc_detail"}}), ERR_NAME_REQUIRED);
}

// alloc_detail 的 name 含非法字符应返回 name 格式错误。
TEST_F(TestUbseCliSsuCmdReg, DisplayDetailRejectsInvalidName)
{
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDisplaySsuFunc(DetailParams("bad/name")),
                           ERR_INVALID_NAME_PREFIX);
}

// 详情查询应使用 ALLOC_DETAIL 操作码发起 IPC，且 name 正确序列化到请求体。
TEST_F(TestUbseCliSsuCmdReg, DisplayDetailSerializesNameAndUsesDetailOpcode)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_detail_invoke_call_normal));
    auto result = UbseCliRegSsuModule::UbseCliDisplaySsuFunc(DetailParams());
    EXPECT_NE(result, nullptr);
    EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
    EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_GET_ALLOC_INFO_BY_NAME));
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastDetailReq.name, "alloc-space-1");
}

// alloc_detail 应接受 name 白名单中的每个 ASCII 字符，并将单字符名称原样序列化。
TEST_F(TestUbseCliSsuCmdReg, DisplayDetailAcceptsEveryAllowedNameCharacter)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_detail_invoke_call_normal));
    ForEveryAllowedCharacter(ALLOWED_NAME_CHARACTERS, "name", [](const std::string& name) {
        EXPECT_NE(UbseCliRegSsuModule::UbseCliDisplaySsuFunc(DetailParams(name)), nullptr);
        EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
        EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_GET_ALLOC_INFO_BY_NAME));
        EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
        EXPECT_EQ(g_ssuMockLastDetailReq.name, name);
    });
}

// 详情表正向内容校验：表头合并行、列标题与数据行均应完整呈现，且不含旧字段。
TEST_F(TestUbseCliSsuCmdReg, DisplayDetailPrintsDetailTable)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_detail_invoke_call_normal));
    ExpectDetailOutput(UbseCliRegSsuModule::UbseCliDisplaySsuFunc(DetailParams()));
}

// 详情响应中的 NORMAL 策略应展示为 Normal。
TEST_F(TestUbseCliSsuCmdReg, DisplayDetailPrintsNormalStrategy)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_detail_invoke_call_normal_strategy));
    const std::string output = Render(UbseCliRegSsuModule::UbseCliDisplaySsuFunc(DetailParams()));
    EXPECT_NE(output.find("Strategy:Normal"), std::string::npos);
}

// 详情查询返回空命名空间列表时，应输出 INFO 提示而非空表。
TEST_F(TestUbseCliSsuCmdReg, DisplayDetailReturnsInfoWhenNoNamespaces)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_detail_invoke_call_empty));
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDisplaySsuFunc(DetailParams()), INFO_EMPTY);
}

// 详情查询返回损坏报文时，应返回反序列化失败错误。
TEST_F(TestUbseCliSsuCmdReg, DisplayDetailReturnsDeserializationError)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_detail_invoke_call_bad_response));
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDisplaySsuFunc(DetailParams()), ERR_DESERIALIZATION);
}

// 详情查询找不到分配时，应回显公开的 SPACE_NOT_FOUND 业务文案。
TEST_F(TestUbseCliSsuCmdReg, DisplayDetailReturnsSpaceNotFoundMessage)
{
    MOCKER(&ubse_invoke_call).stubs().will(returnValue(UBSE_SSU_ERROR_SPACE_NOT_FOUND));
    const auto result = UbseCliRegSsuModule::UbseCliDisplaySsuFunc(DetailParams());
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(result->UbseCliGetResultStr(), INFO_SPACE_NOT_FOUND);
}

// connect_info 为 VM 模式新增类型，本组用例显式设置 VM 模式保证确定性。

/*
 * 用例描述:VM 模式下 connect_info 缺少 -n 应返回 name 必选参数错误
 * 测试步骤:
 * 1、SetVmModeEnv(true)
 * 2、仅携带 -t connect_info 调用 display 处理函数
 * 预期结果:
 * 1、返回 ERR_NAME_REQUIRED 文案,不进入 IPC
 */
TEST_F(TestUbseCliSsuCmdReg, DisplayConnectInfoRejectsMissingName)
{
    SetVmModeEnv(true);
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDisplaySsuFunc({{"type", "connect_info"}}), ERR_NAME_REQUIRED);
}

/*
 * 用例描述:connect_info 的 name 含非法字符应返回 name 格式错误
 * 测试步骤:
 * 1、SetVmModeEnv(true)
 * 2、以 name="bad/name" 调用 display 处理函数
 * 预期结果:
 * 1、返回以 ERR_INVALID_NAME_PREFIX 为前缀的错误文案,不进入 IPC
 */
TEST_F(TestUbseCliSsuCmdReg, DisplayConnectInfoRejectsInvalidName)
{
    SetVmModeEnv(true);
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDisplaySsuFunc(ConnectInfoParams("bad/name")),
                           ERR_INVALID_NAME_PREFIX);
}

/*
 * 用例描述:connect_info 应使用 GET_CONNECT_INFO 操作码发起 IPC,请求体为 name + hasVfe=0
 * 测试步骤:
 * 1、SetVmModeEnv(true) 并挂接 mock_ssu_connect_info_invoke_call_normal 桩
 * 2、携带合法 -n 调用 display 处理函数
 * 预期结果:
 * 1、module/op code 为 SSU/GET_CONNECT_INFO,请求体反序列化成功且 name 与入参一致
 */
TEST_F(TestUbseCliSsuCmdReg, DisplayConnectInfoSerializesNameAndUsesConnectInfoOpcode)
{
    SetVmModeEnv(true);
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_connect_info_invoke_call_normal));
    auto result = UbseCliRegSsuModule::UbseCliDisplaySsuFunc(ConnectInfoParams());
    EXPECT_NE(result, nullptr);
    EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
    EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_GET_CONNECT_INFO));
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastConnectInfoReq.name, "alloc-space-1");
}

/*
 * 用例描述:连接信息表应完整呈现 6 列表头与数据行
 * 测试步骤:
 * 1、SetVmModeEnv(true) 并挂接返回单条连接信息的 mock 桩
 * 2、渲染处理函数输出并逐项检索
 * 预期结果:
 * 1、输出包含 src_eid/tgt_eid/tgt_nqn/host_nqn/ns_uuid/ns_id 表头
 * 2、输出包含 mock 数据中的 tgtNqn/hostNqn/nsUuid 值
 */
TEST_F(TestUbseCliSsuCmdReg, DisplayConnectInfoPrintsConnectTable)
{
    SetVmModeEnv(true);
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_connect_info_invoke_call_normal));
    const std::string output = Render(UbseCliRegSsuModule::UbseCliDisplaySsuFunc(ConnectInfoParams()));
    EXPECT_NE(output.find("src_eid"), std::string::npos);
    EXPECT_NE(output.find("tgt_eid"), std::string::npos);
    EXPECT_NE(output.find("tgt_nqn"), std::string::npos);
    EXPECT_NE(output.find("host_nqn"), std::string::npos);
    EXPECT_NE(output.find("ns_uuid"), std::string::npos);
    EXPECT_NE(output.find("ns_id"), std::string::npos);
    EXPECT_NE(output.find("nqn.2024-01:target"), std::string::npos);
    EXPECT_NE(output.find("nqn.2026-07:host-a"), std::string::npos);
    EXPECT_NE(output.find("uuid-aa"), std::string::npos);
}

/*
 * 用例描述:connect_info 返回空列表时应输出 INFO 提示而非空表
 * 测试步骤:
 * 1、SetVmModeEnv(true) 并挂接返回空列表的 mock 桩
 * 2、渲染处理函数输出
 * 预期结果:
 * 1、输出包含 INFO_EMPTY_CONNECT 提示文案
 */
TEST_F(TestUbseCliSsuCmdReg, DisplayConnectInfoReturnsInfoWhenEmpty)
{
    SetVmModeEnv(true);
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_connect_info_invoke_call_empty));
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDisplaySsuFunc(ConnectInfoParams()), INFO_EMPTY_CONNECT);
}

/*
 * 用例描述:host 模式下 connect_info 为未定义类型,应按非法类型拒绝且不进入 IPC
 * 测试步骤:
 * 1、SetVmModeEnv(false) 后携带 -t connect_info 调用 display 处理函数
 * 预期结果:
 * 1、返回 host 模式非法类型错误文案
 * 2、mock 捕获的 module/op code 均为 0,证明未发起 IPC
 */
TEST_F(TestUbseCliSsuCmdReg, DisplayConnectInfoRejectedInHostMode)
{
    SetVmModeEnv(false);
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDisplaySsuFunc(ConnectInfoParams()),
                           "ERROR: Invalid type. The value must be alloc_summary or alloc_detail.");
    EXPECT_EQ(g_ssuMockLastModuleCode, 0);
    EXPECT_EQ(g_ssuMockLastOpCode, 0);
}

// create ssu 缺少 -n 应返回 name 必选参数错误。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsMissingName)
{
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc({{"size", "10G"}}), ERR_NAME_REQUIRED);
}

// create ssu 缺少 -s 应返回 size 必选参数错误。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsMissingSize)
{
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc({{"name", "alloc-space-1"}}), ERR_SIZE_REQUIRED);
}

// name 应拒绝白名单以外的全部 ASCII 以及常见 UTF-8 非 ASCII 输入。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsInvalidNameCharacters)
{
    for (int code = 0; code <= 0x7F; ++code) {
        const char ch = static_cast<char>(code);
        if (IsAllowedNameCharacter(ch)) {
            continue;
        }
        SCOPED_TRACE("invalid ASCII code: " + std::to_string(code));
        auto params = CreateParams();
        params["name"] = std::string("alloc") + ch + "space";
        ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), ERR_INVALID_NAME_PREFIX);
    }
    for (const std::string name : {"名称", "allocé"}) {
        SCOPED_TRACE("invalid non-ASCII name: " + name);
        auto params = CreateParams();
        params["name"] = name;
        ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), ERR_INVALID_NAME_PREFIX);
    }
}

// name 的显式空字符串应按 1 字符下限拒绝，并校验完整动态错误文案中的实际 47 字符上限。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsEmptyNameWithCurrentLengthContract)
{
    auto params = CreateParams();
    params["name"] = "";
    std::string output = Render(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params));
    std::replace(output.begin(), output.end(), '\n', ' ');
    EXPECT_NE(output.find(InvalidNameError()), std::string::npos) << output;
}

// create 应接受 name 白名单中的每个 ASCII 字符，并将单字符名称原样序列化。
TEST_F(TestUbseCliSsuCmdReg, CreateAcceptsEveryAllowedNameCharacter)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_create_invoke_call_normal));
    ForEveryAllowedCharacter(ALLOWED_NAME_CHARACTERS, "name", [](const std::string& name) {
        auto params = CreateParams();
        params["name"] = name;
        EXPECT_NE(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), nullptr);
        EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
        EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_ALLOC_SPACE));
        EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
        EXPECT_EQ(g_ssuMockLastCreateReq.name, name);
    });
}

// name 恰好达到常量定义的字符上限时应被接受。
TEST_F(TestUbseCliSsuCmdReg, CreateAcceptsNameAtLengthLimit)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_create_invoke_call_normal));
    auto params = CreateParams();
    params["name"] = std::string(SSU_CLI_MAX_NAME_LENGTH, 'a');
    auto result = UbseCliRegSsuModule::UbseCliCreateSsuFunc(params);
    EXPECT_NE(result, nullptr);
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastCreateReq.name, std::string(SSU_CLI_MAX_NAME_LENGTH, 'a'));
}

// name 超过常量定义的字符上限时应返回 name 格式错误。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsNameLongerThanLimit)
{
    auto params = CreateParams();
    params["name"] = std::string(SSU_CLI_MAX_NAME_LENGTH + 1, 'a');
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), ERR_INVALID_NAME_PREFIX);
}

// size 后缀必须为大写 G：小写 g 或缺后缀均应返回 size 格式错误。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsLowercaseOrMissingSizeSuffix)
{
    auto params = CreateParams();
    params["size"] = "10g";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), ERR_INVALID_SIZE);
    params["size"] = "10";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), ERR_INVALID_SIZE);
}

// size 为 0G 应返回 size 格式错误（低于 1G 下限）。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsZeroSize)
{
    auto params = CreateParams();
    params["size"] = "0G";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), ERR_INVALID_SIZE);
}

// size 数值超过 uint64_t 可承载的 GiB 上限（UINT64_MAX / 1GiB + 1）应返回 size 格式错误，
// 不进入 IPC：固化"先判溢出上界再乘"的写法，防止无符号回绕被误放行。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsSizeOverflowingUint64Bytes)
{
    constexpr uint64_t overflowGib = std::numeric_limits<uint64_t>::max() / GIB + 1;
    auto params = CreateParams();
    params["size"] = std::to_string(overflowGib) + "G";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), ERR_INVALID_SIZE);
    EXPECT_FALSE(g_ssuMockLastRequestDeserialized);
}

// size 数值超出 std::stoull 可表示范围（位数多于 uint64_t）应返回 size 格式错误，
// 由逐字符数字校验 + stoull 异常捕获共同拒绝，不进入 IPC。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsSizeBeyondStoullRange)
{
    auto params = CreateParams();
    params["size"] = "18446744073709551616G"; // UINT64_MAX + 1，超出 stoull 范围
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), ERR_INVALID_SIZE);
    EXPECT_FALSE(g_ssuMockLastRequestDeserialized);
}

// 1G 为最小下限，恰好 1G 应被接受；下限绑定 SSU_CLI_MIN_SIZE_BYTES 契约常量
TEST_F(TestUbseCliSsuCmdReg, CreateAcceptsMinimumOneGibSize)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_create_invoke_call_normal));
    auto params = CreateParams();
    params["size"] = "1G";
    auto result = UbseCliRegSsuModule::UbseCliCreateSsuFunc(params);
    EXPECT_NE(result, nullptr);
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastCreateReq.nsSize, SSU_CLI_MIN_SIZE_BYTES);
}

// UINT64_MAX / 1GiB 是 size 乘法不溢出的最大 GiB 整数，应被接受并精确转换为字节。
TEST_F(TestUbseCliSsuCmdReg, CreateAcceptsMaximumSafeGibSize)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_create_invoke_call_normal));
    constexpr uint64_t maxSafeGib = std::numeric_limits<uint64_t>::max() / GIB;
    auto params = CreateParams();
    params["size"] = std::to_string(maxSafeGib) + "G";
    auto result = UbseCliRegSsuModule::UbseCliCreateSsuFunc(params);
    EXPECT_NE(result, nullptr);
    ASSERT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastCreateReq.nsSize, maxSafeGib * GIB);
}

// size 数字部分中的字母、符号、小数点和空白均应命中逐字符非数字拒绝分支。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsNonDigitCharactersInSizeNumber)
{
    for (const std::string size : {"1xG", "+1G", "-1G", "1.5G", " 1G", "1 G"}) {
        auto params = CreateParams();
        params["size"] = size;
        ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), ERR_INVALID_SIZE);
    }
    EXPECT_FALSE(g_ssuMockLastRequestDeserialized);
}

// ns_num 超出 [1, MAX_NS_NUM] 区间（含 0 与越界值）应返回区间错误。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsInvalidNsNum)
{
    auto params = CreateParams();
    params["ns_num"] = "129";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), InvalidNsNumError());
    params["ns_num"] = "0";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), InvalidNsNumError());
}

// ns_num 数值超出 std::stoull 可表示范围（位数多于 uint64_t）应返回区间错误：
// 逐字符数字校验通过后由 stoull 异常捕获拒绝，不进入 IPC。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsNsNumBeyondStoullRange)
{
    auto params = CreateParams();
    params["ns_num"] = "18446744073709551616"; // UINT64_MAX + 1，超出 stoull 范围
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), InvalidNsNumError());
    EXPECT_FALSE(g_ssuMockLastRequestDeserialized);
}

// ns_num 的两个显式合法端点 1 和 128 都应被接受并以 uint32_t 原值序列化。
TEST_F(TestUbseCliSsuCmdReg, CreateAcceptsExplicitNsNumEndpoints)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_create_invoke_call_normal));
    for (const uint32_t nsNum : {SSU_CLI_DEFAULT_NS_NUM, SSU_CLI_MAX_NS_NUM}) {
        auto params = CreateParams();
        params["ns_num"] = std::to_string(nsNum);
        auto result = UbseCliRegSsuModule::UbseCliCreateSsuFunc(params);
        EXPECT_NE(result, nullptr);
        ASSERT_TRUE(g_ssuMockLastRequestDeserialized);
        EXPECT_EQ(g_ssuMockLastCreateReq.nsNum, nsNum);
    }
}

// ns_num 中的字母、正负号和首尾空白均应命中逐字符非数字拒绝分支。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsNonDigitCharactersInNsNum)
{
    for (const std::string nsNum : {"12a", "+1", "-1", " 1", "1 "}) {
        auto params = CreateParams();
        params["ns_num"] = nsNum;
        ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), InvalidNsNumError());
    }
    EXPECT_FALSE(g_ssuMockLastRequestDeserialized);
}

// lba 取非规范值（如纯数字 4096）应返回 lba 格式错误。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsInvalidLba)
{
    auto params = CreateParams();
    params["lba"] = "4096";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), ERR_INVALID_LBA);
}

// 精确枚举匹配路径应拒绝常见符号、空白、控制字符和非 ASCII 输入，而不为每个枚举重复机制测试。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsIllegalCharacterClassesInExactMatchEnum)
{
    for (const std::string lba : {"4K!", "4 K", "4K\n", "四K"}) {
        auto params = CreateParams();
        params["lba"] = lba;
        ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), ERR_INVALID_LBA);
    }
}

// lba 输入与输出统一为 512B / 4K
TEST_F(TestUbseCliSsuCmdReg, CreateAcceptsCanonicalLbaInput)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_create_invoke_call_normal));
    auto params = CreateParams();
    params["lba"] = "512B";
    auto result = UbseCliRegSsuModule::UbseCliCreateSsuFunc(params);
    EXPECT_NE(result, nullptr);
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastCreateReq.lbaFormat, UbseSsuLBAFormat::LBA_FORMAT_512);

    params["lba"] = "4K";
    result = UbseCliRegSsuModule::UbseCliCreateSsuFunc(params);
    EXPECT_NE(result, nullptr);
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastCreateReq.lbaFormat, UbseSsuLBAFormat::LBA_FORMAT_4K);
}

// 旧的纯数字 "512" 输入不再被接受（统一为 512B）
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsBareLba512Input)
{
    auto params = CreateParams();
    params["lba"] = "512";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), ERR_INVALID_LBA);
}

// strategy 取非规范值（如 roundrobin）应返回 strategy 格式错误。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsInvalidStrategy)
{
    auto params = CreateParams();
    params["strategy"] = "roundrobin";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), ERR_INVALID_STRATEGY);
}

// strategy 输入仅接受 Linear / Striped（首字母大写）；省略 strategy 时仍由请求默认 Normal。
TEST_F(TestUbseCliSsuCmdReg, CreateAcceptsCanonicalStrategyInput)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_create_invoke_call_normal));
    auto params = CreateParams();
    params["ns_num"] = "2";
    params["strategy"] = "Linear";
    auto result = UbseCliRegSsuModule::UbseCliCreateSsuFunc(params);
    EXPECT_NE(result, nullptr);
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastCreateReq.strategy, UbseSsuAllocStrategy::LINEAR);

    params["strategy"] = "Striped";
    result = UbseCliRegSsuModule::UbseCliCreateSsuFunc(params);
    EXPECT_NE(result, nullptr);
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastCreateReq.strategy, UbseSsuAllocStrategy::STRIPED);
}

// 纯小写 "normal"/"linear"/"striped" 输入不再被接受
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsLowercaseStrategyInput)
{
    auto params = CreateParams();
    params["ns_num"] = "2";
    for (const std::string strategy : {"normal", "linear", "striped"}) {
        params["strategy"] = strategy;
        ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), ERR_INVALID_STRATEGY);
    }
}

// --using_type 已从命令契约移除：若解析阶段透传未知参数，处理函数不再识别该参数，
// 不会触发 using_type 校验错误，命令按其余合法参数正常进入 IPC。
TEST_F(TestUbseCliSsuCmdReg, CreateIgnoresLegacyUsingTypeOption)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_create_invoke_call_normal));
    auto params = CreateParams();
    params["using_type"] = "shared";
    auto result = UbseCliRegSsuModule::UbseCliCreateSsuFunc(params);
    EXPECT_NE(result, nullptr);
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    // using_type 不再进入请求体，create 仍按默认路径成功发起 IPC。
}

// 仅传必填项时，可选字段应取默认值（nsNum=1、512B、Normal、tenant 为空），并使用 ALLOC_CREATE 操作码。
TEST_F(TestUbseCliSsuCmdReg, CreateAppliesDefaults)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_create_invoke_call_normal_strategy));
    auto result = UbseCliRegSsuModule::UbseCliCreateSsuFunc(CreateParams());
    EXPECT_NE(result, nullptr);
    EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
    EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_ALLOC_SPACE));
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastCreateReq.name, "alloc-space-1");
    EXPECT_EQ(g_ssuMockLastCreateReq.nsSize, 10ULL * GIB);
    EXPECT_EQ(g_ssuMockLastCreateReq.nsNum, 1);
    EXPECT_EQ(g_ssuMockLastCreateReq.lbaFormat, UbseSsuLBAFormat::LBA_FORMAT_512);
    EXPECT_EQ(g_ssuMockLastCreateReq.strategy, UbseSsuAllocStrategy::NORMAL);
    EXPECT_EQ(g_ssuMockLastCreateReq.tenant, "");
    EXPECT_NE(Render(result).find("Strategy:Normal"), std::string::npos);
}

// Striped 策略省略 ns_num 或显式设置为 1 时应在 IPC 前拒绝。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsStripedWithMissingOrOneNsNumWithoutIpc)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_create_invoke_call_normal));
    for (const auto& nsNum : {std::string(), std::string("1")}) {
        ResetSsuMockCapture();
        auto params = CreateParams();
        params["strategy"] = "Striped";
        if (!nsNum.empty()) {
            params["ns_num"] = nsNum;
        }
        ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), ERR_STRIPED_NS_NUM_REQUIRED);
        EXPECT_FALSE(g_ssuMockLastRequestDeserialized);
    }
}

// Linear 在 ns_num=1 时不受 Striped 的组合约束。
TEST_F(TestUbseCliSsuCmdReg, CreateAllowsLinearWithOneNsNum)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_create_invoke_call_normal));
    auto params = CreateParams();
    params["strategy"] = "Linear";
    params["ns_num"] = "1";
    EXPECT_NE(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), nullptr);
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastCreateReq.nsNum, 1U);
}

// Striped 在 ns_num=2 及更大合法值时允许发送请求。
TEST_F(TestUbseCliSsuCmdReg, CreateAllowsStripedWithAtLeastTwoNsNum)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_create_invoke_call_normal));
    for (const std::string nsNum : {"2", "3"}) {
        ResetSsuMockCapture();
        auto params = CreateParams();
        params["strategy"] = "Striped";
        params["ns_num"] = nsNum;
        EXPECT_NE(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), nullptr);
        EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
        EXPECT_EQ(g_ssuMockLastCreateReq.nsNum, std::stoul(nsNum));
        EXPECT_EQ(g_ssuMockLastCreateReq.strategy, UbseSsuAllocStrategy::STRIPED);
    }
}

// 显式传入全部可选参数时，各值应被正确解析并序列化到请求体（覆盖默认值）。
TEST_F(TestUbseCliSsuCmdReg, CreateSerializesAllExplicitOptions)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_create_invoke_call_normal));
    auto params = CreateParams();
    params["size"] = "20G";
    params["ns_num"] = "2";
    params["lba"] = "4K";
    params["strategy"] = "Striped";
    auto result = UbseCliRegSsuModule::UbseCliCreateSsuFunc(params);
    EXPECT_NE(result, nullptr);
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastCreateReq.nsSize, 20ULL * GIB);
    EXPECT_EQ(g_ssuMockLastCreateReq.nsNum, 2);
    EXPECT_EQ(g_ssuMockLastCreateReq.lbaFormat, UbseSsuLBAFormat::LBA_FORMAT_4K);
    EXPECT_EQ(g_ssuMockLastCreateReq.strategy, UbseSsuAllocStrategy::STRIPED);
}

// 分配成功应回显详情表，内容与详情查询布局一致。
TEST_F(TestUbseCliSsuCmdReg, CreatePrintsAllocatedDetailTable)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_create_invoke_call_normal));
    ExpectDetailOutput(UbseCliRegSsuModule::UbseCliCreateSsuFunc(CreateParams()));
}

// create 显式使用 Normal 策略时应在 IPC 前拒绝，省略 strategy 的默认路径负责 NORMAL 请求与回显覆盖。
TEST_F(TestUbseCliSsuCmdReg, CreateRejectsExplicitNormalStrategyWithoutIpc)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_create_invoke_call_normal_strategy));
    auto params = CreateParams();
    params["strategy"] = "Normal";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(params), ERR_INVALID_STRATEGY);
    EXPECT_FALSE(g_ssuMockLastRequestDeserialized);
}

// create 返回损坏报文时，应返回反序列化失败错误。
TEST_F(TestUbseCliSsuCmdReg, CreateReturnsDeserializationError)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_detail_invoke_call_bad_response));
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(CreateParams()), ERR_DESERIALIZATION);
}

// create 的 IPC 返回非零错误码时，应回显含错误码的 Internal error 文案。
TEST_F(TestUbseCliSsuCmdReg, CreateReturnsInternalErrorWithCode)
{
    MOCKER(&ubse_invoke_call).stubs().will(returnValue(1234));
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliCreateSsuFunc(CreateParams()),
                           "ERROR: Internal error with error code 1234.");
}

// 重复分配使用固定业务错误文案，不向用户打印错误码 2000。
TEST_F(TestUbseCliSsuCmdReg, CreateReturnsAlreadyAllocatedMessageWithoutCode)
{
    MOCKER(&ubse_invoke_call).stubs().will(returnValue(UBSE_ERR_ALREADY_ALLOCATED));
    const auto result = UbseCliRegSsuModule::UbseCliCreateSsuFunc(CreateParams());
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(result->UbseCliGetResultStr(), ERR_ALREADY_ALLOCATED);
}

// delete ssu 缺少 -n 应返回 name 必选参数错误。
TEST_F(TestUbseCliSsuCmdReg, DeleteRejectsMissingName)
{
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDeleteSsuFunc({}), ERR_NAME_REQUIRED);
    EXPECT_EQ(g_ssuMockLastModuleCode, 0);
}

// 与 create 使用相同的 name 契约：遍历拒绝白名单以外的全部 ASCII 以及常见 UTF-8 非 ASCII 输入。
TEST_F(TestUbseCliSsuCmdReg, DeleteRejectsInvalidNameCharacters)
{
    for (int code = 0; code <= 0x7F; ++code) {
        const char ch = static_cast<char>(code);
        if (IsAllowedNameCharacter(ch)) {
            continue;
        }
        SCOPED_TRACE("invalid ASCII code: " + std::to_string(code));
        ExpectRenderedContains(
            UbseCliRegSsuModule::UbseCliDeleteSsuFunc(DeleteParams(std::string("alloc") + ch + "space")),
            ERR_INVALID_NAME_PREFIX);
    }
    for (const std::string name : {"名称", "allocé"}) {
        SCOPED_TRACE("invalid non-ASCII name: " + name);
        ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDeleteSsuFunc(DeleteParams(name)), ERR_INVALID_NAME_PREFIX);
    }
    // 检查最近一次 IPC 调用是否未发生，避免误放行。
    EXPECT_EQ(g_ssuMockLastModuleCode, 0);
}

// CLI name 白名单中的每个 ASCII 字符都应能单独构成合法名称并原样进入释放请求。
TEST_F(TestUbseCliSsuCmdReg, DeleteAcceptsEveryAllowedNameCharacter)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_free_space_invoke_call_normal));
    ForEveryAllowedCharacter(ALLOWED_NAME_CHARACTERS, "name", [](const std::string& name) {
        EXPECT_TRUE(Render(UbseCliRegSsuModule::UbseCliDeleteSsuFunc(DeleteParams(name))).empty());
        EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
        EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_FREE_SPACE));
        EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
        EXPECT_EQ(g_ssuMockLastFreeSpaceReq.name, name);
    });
}

// delete ssu 的 name 为空或超过长度上限时，应在本地拒绝请求且不进入 IPC。
TEST_F(TestUbseCliSsuCmdReg, DeleteRejectsEmptyOrTooLongName)
{
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDeleteSsuFunc(DeleteParams("")), ERR_INVALID_NAME_PREFIX);
    ExpectRenderedContains(
        UbseCliRegSsuModule::UbseCliDeleteSsuFunc(DeleteParams(std::string(SSU_CLI_MAX_NAME_LENGTH + 1, 'a'))),
        ERR_INVALID_NAME_PREFIX);
    EXPECT_EQ(g_ssuMockLastModuleCode, 0);
}

// 合法 delete 请求应只序列化 name，使用 FREE_SPACE 操作码，成功时不输出内容。
TEST_F(TestUbseCliSsuCmdReg, DeleteSerializesNameUsesFreeSpaceOpcodeAndReturnsEmptyOutput)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_free_space_invoke_call_normal));
    EXPECT_TRUE(Render(UbseCliRegSsuModule::UbseCliDeleteSsuFunc({{"name", "alloc-space-1"}})).empty());
    EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
    EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_FREE_SPACE));
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastFreeSpaceReq.name, "alloc-space-1");
    EXPECT_EQ(g_ssuMockLastFreeSpaceReq.resourceUuid, "");
    EXPECT_EQ(g_ssuMockLastRequestPayload.size(), sizeof(uint32_t) + std::string("alloc-space-1").size());
}

// delete 指定 resource_uuid 时应透传到释放请求，payload 追加 uuid 字段（精确删除其中一份分配）。
TEST_F(TestUbseCliSsuCmdReg, DeleteSerializesOptionalResourceUuid)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_free_space_invoke_call_normal));
    const std::string uuid = "550e8400-e29b-41d4-a716-446655440000";
    const std::map<std::string, std::string> params{{"name", "alloc-space-1"}, {"resource_uuid", uuid}};
    EXPECT_TRUE(Render(UbseCliRegSsuModule::UbseCliDeleteSsuFunc(params)).empty());
    EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
    EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_FREE_SPACE));
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastFreeSpaceReq.name, "alloc-space-1");
    EXPECT_EQ(g_ssuMockLastFreeSpaceReq.resourceUuid, uuid);
    EXPECT_EQ(g_ssuMockLastRequestPayload.size(),
              sizeof(uint32_t) + std::string("alloc-space-1").size() + sizeof(uint32_t) + uuid.size());
}

// delete 的 resource_uuid 超过长度上限时应在本地拒绝且不进入 IPC。
TEST_F(TestUbseCliSsuCmdReg, DeleteRejectsOverlongResourceUuid)
{
    const std::map<std::string, std::string> params{{"name", "alloc-space-1"},
                                                    {"resource_uuid", std::string(SSU_CLI_MAX_UUID_LENGTH + 1, 'r')}};
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDeleteSsuFunc(params), "ERROR: Invalid resource_uuid.");
    EXPECT_EQ(g_ssuMockLastModuleCode, 0);
}

// delete 的 resource_uuid 含非法字符（大写十六进制/其他字符）时应在本地拒绝且不进入 IPC。
TEST_F(TestUbseCliSsuCmdReg, DeleteRejectsInvalidResourceUuidCharset)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_free_space_invoke_call_normal));
    ExpectRenderedContains(
        UbseCliRegSsuModule::UbseCliDeleteSsuFunc({{"name", "alloc-space-1"}, {"resource_uuid", "resource-uuid-1"}}),
        "ERROR: Invalid resource_uuid.");
    ExpectRenderedContains(
        UbseCliRegSsuModule::UbseCliDeleteSsuFunc({{"name", "alloc-space-1"}, {"resource_uuid", "ABC-123"}}),
        "ERROR: Invalid resource_uuid.");
    EXPECT_EQ(g_ssuMockLastModuleCode, 0);
}

// IPC 调用失败时，delete ssu 应在回显中保留服务返回的错误码。
TEST_F(TestUbseCliSsuCmdReg, DeleteReturnsInternalErrorWithCode)
{
    MOCKER(&ubse_invoke_call).stubs().will(returnValue(2468));
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDeleteSsuFunc({{"name", "alloc-space-1"}}),
                           "ERROR: Internal error with error code 2468.");
}

// 释放不存在或已释放的分配使用固定业务错误文案，不向用户打印错误码 2002。
TEST_F(TestUbseCliSsuCmdReg, DeleteReturnsNoNeedFreeMessageWithoutCode)
{
    MOCKER(&ubse_invoke_call).stubs().will(returnValue(UBSE_ERR_NO_NEED_FREE));
    const auto result = UbseCliRegSsuModule::UbseCliDeleteSsuFunc(DeleteParams());
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(result->UbseCliGetResultStr(), ERR_NO_NEED_FREE);
}

// 释放仍处于挂载状态的分配时，应回显公开的 NEED_DETACH_BEFORE_FREE 业务文案。
TEST_F(TestUbseCliSsuCmdReg, DeleteReturnsNeedDetachBeforeFreeMessage)
{
    MOCKER(&ubse_invoke_call).stubs().will(returnValue(UBSE_SSU_ERROR_NEED_DETACH_BEFORE_FREE));
    const auto result = UbseCliRegSsuModule::UbseCliDeleteSsuFunc(DeleteParams());
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(result->UbseCliGetResultStr(), ERR_NEED_DETACH_BEFORE_FREE);
}

// 摘要查询使用合法的 0 字节请求体，mock 应显式捕获成功。
TEST_F(TestUbseCliSsuCmdReg, DisplaySummaryRequestUsesEmptyBody)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_summary_invoke_call_empty));
    UbseCliRegSsuModule::UbseCliDisplaySsuFunc({{"type", "alloc_summary"}});
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);

    ResetSsuMockCapture();
    uint8_t nonEmptyRequest = 0;
    ubse_api_buffer_t reqBuffer{&nonEmptyRequest, sizeof(nonEmptyRequest)};
    ubse_api_buffer_t resBuffer{};
    EXPECT_EQ(mock_ssu_alloc_summary_invoke_call_empty(SSU_MODULE_CODE, SsuOpCode(UBSE_IPC_SSU_LIST_ALLOC_INFO),
                                                       &reqBuffer, &resBuffer),
              UBSE_OK);
    EXPECT_FALSE(g_ssuMockLastRequestDeserialized);
    std::free(resBuffer.buffer);
}

// 详情查询请求体只携带 name。
TEST_F(TestUbseCliSsuCmdReg, DisplayDetailRequestCarriesName)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_alloc_detail_invoke_call_normal));
    UbseCliRegSsuModule::UbseCliDisplaySsuFunc(DetailParams());
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastDetailReq.name, "alloc-space-1");
    ASSERT_GE(g_ssuMockLastRequestPayload.size(), sizeof(uint32_t));
    uint32_t firstField = 0;
    std::memcpy(&firstField, g_ssuMockLastRequestPayload.data(), sizeof(firstField));
    EXPECT_EQ(firstField, std::string("alloc-space-1").size());
    EXPECT_EQ(g_ssuMockLastRequestPayload.size(), sizeof(uint32_t) + std::string("alloc-space-1").size());
}

// attach ssu 缺少 -n 应返回 name 必选参数错误。
TEST_F(TestUbseCliSsuCmdReg, AttachRejectsMissingName)
{
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc({}), ERR_NAME_REQUIRED);
}

// attach ssu 的 name 复用既有 name 契约，非法字符应被拒绝。
TEST_F(TestUbseCliSsuCmdReg, AttachRejectsInvalidName)
{
    auto params = AttachParams();
    params["name"] = "bad/name";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_INVALID_NAME_PREFIX);
}

// 普通 attach 应接受 name 白名单中的每个 ASCII 字符，并将单字符名称原样序列化。
TEST_F(TestUbseCliSsuCmdReg, AttachAcceptsEveryAllowedNameCharacter)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_space_invoke_call_normal));
    ForEveryAllowedCharacter(ALLOWED_NAME_CHARACTERS, "name", [](const std::string& name) {
        auto params = AttachParams();
        params["name"] = name;
        EXPECT_NE(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), nullptr);
        EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
        EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_ATTACH_SPACE));
        EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
        EXPECT_EQ(g_ssuMockLastAttachSpaceReq.name, name);
    });
}

// 普通 attach 不传 host_nqn/src_eid 时，请求体对应字段应为空字符串。
TEST_F(TestUbseCliSsuCmdReg, AttachSpaceSerializesEmptyOptionalHostNqnAndSrcEid)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_space_invoke_call_normal));
    ExpectAttachOutput(UbseCliRegSsuModule::UbseCliAttachSsuFunc(AttachParams()));
    EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
    EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_ATTACH_SPACE));
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastAttachSpaceReq.name, "alloc-space-1");
    EXPECT_EQ(g_ssuMockLastAttachSpaceReq.hostNqn, "");
    EXPECT_EQ(g_ssuMockLastAttachSpaceReq.srcEid, "");
}

// 普通 attach 显式传入 host_nqn/src_eid 时，应原样进入请求体。
TEST_F(TestUbseCliSsuCmdReg, AttachSpaceSerializesExplicitHostNqnAndSrcEid)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_space_invoke_call_normal));
    auto params = AttachParams();
    params["host_nqn"] = "nqn.2026-07.com.huawei:host1";
    params["src_eid"] = "eid-1234";
    auto result = UbseCliRegSsuModule::UbseCliAttachSsuFunc(params);
    EXPECT_NE(result, nullptr);
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastAttachSpaceReq.hostNqn, "nqn.2026-07.com.huawei:host1");
    EXPECT_EQ(g_ssuMockLastAttachSpaceReq.srcEid, "eid-1234");
}

// 显式 --type Normal 应在 IPC 前拒绝；省略 type 的用例覆盖普通 ATTACH_SPACE 请求。
TEST_F(TestUbseCliSsuCmdReg, AttachRejectsExplicitNormalTypeWithoutIpc)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_space_invoke_call_normal));
    auto params = AttachParams();
    params["type"] = "Normal";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_INVALID_ATTACH_TYPE);
    EXPECT_FALSE(g_ssuMockLastRequestDeserialized);
}

// host_nqn 显式空值或超过 68 字符均应返回格式错误；未传入时才允许置空上线。
TEST_F(TestUbseCliSsuCmdReg, AttachRejectsEmptyOrTooLongHostNqnWhenExplicit)
{
    auto params = AttachParams();
    params["host_nqn"] = "";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_INVALID_HOST_NQN);
    params["host_nqn"] = std::string(69, 'a');
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_INVALID_HOST_NQN);
}

// src_eid 显式空值或超过 SSU_CLI_MAX_SRC_EID_LENGTH 字符均应返回格式错误；未传入时才允许置空上线。
TEST_F(TestUbseCliSsuCmdReg, AttachRejectsEmptyOrTooLongSrcEidWhenExplicit)
{
    auto params = AttachParams();
    params["src_eid"] = "";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_INVALID_SRC_EID);
    params["src_eid"] = std::string(SSU_CLI_MAX_SRC_EID_LENGTH + 1, 'a');
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_INVALID_SRC_EID);
}

// host_nqn/src_eid 显式提供时的 1 字符下限和各自长度上限都应被接受并原样序列化。
TEST_F(TestUbseCliSsuCmdReg, AttachAcceptsOptionalStringLengthEndpoints)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_space_invoke_call_normal));
    for (const auto& values : std::vector<std::pair<std::string, std::string>>{
             {"h", "e"},
             {std::string(SSU_CLI_MAX_HOST_NQN_LENGTH, 'h'), std::string(SSU_CLI_MAX_SRC_EID_LENGTH, 'e')}}) {
        auto params = AttachParams();
        params["host_nqn"] = values.first;
        params["src_eid"] = values.second;
        auto result = UbseCliRegSsuModule::UbseCliAttachSsuFunc(params);
        EXPECT_NE(result, nullptr);
        ASSERT_TRUE(g_ssuMockLastRequestDeserialized);
        EXPECT_EQ(g_ssuMockLastAttachSpaceReq.hostNqn, values.first);
        EXPECT_EQ(g_ssuMockLastAttachSpaceReq.srcEid, values.second);
    }
}

// --type 仅支持 Linear 和 Striped；省略时走普通挂载。
TEST_F(TestUbseCliSsuCmdReg, AttachRejectsInvalidType)
{
    auto params = AttachParams();
    params["type"] = "Mirror";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_INVALID_ATTACH_TYPE);
}

// 普通 attach 未指定 --type 时不得携带聚合参数。
TEST_F(TestUbseCliSsuCmdReg, AttachSpaceRejectsAggregationOptionsWithoutType)
{
    auto params = AttachParams();
    params["dev_name"] = "ssu0";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_ATTACH_AGGREGATION_REQUIRES_TYPE);
    params = AttachParams();
    params["level"] = "raid0";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_ATTACH_AGGREGATION_REQUIRES_TYPE);
    params = AttachParams();
    params["chunk_size"] = "64K";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_ATTACH_AGGREGATION_REQUIRES_TYPE);
}

// 显式 Normal 已不是合法 type，携带任何聚合专属参数时仍必须在本地拒绝且不发送 IPC。
TEST_F(TestUbseCliSsuCmdReg, AttachNormalRejectsAggregationOptionsWithoutIpc)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_space_invoke_call_normal));
    for (const auto& option : std::vector<std::pair<std::string, std::string>>{
             {"dev_name", "ssu0"}, {"level", "raid0"}, {"chunk_size", "64K"}}) {
        ResetSsuMockCapture();
        auto params = AttachParams();
        params["type"] = "Normal";
        params[option.first] = option.second;
        ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_INVALID_ATTACH_TYPE);
        EXPECT_FALSE(g_ssuMockLastRequestDeserialized);
    }
}

// Linear attach 必须携带合法 dev_name，并拒绝白名单外 ASCII 及常见 UTF-8 非 ASCII 输入。
TEST_F(TestUbseCliSsuCmdReg, AttachLinearRejectsMissingOrInvalidDevName)
{
    auto params = AttachParams();
    params["type"] = "Linear";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_LINEAR_DEV_NAME_REQUIRED);
    for (int code = 0; code <= 0x7F; ++code) {
        const char ch = static_cast<char>(code);
        if (IsAllowedDevNameCharacter(ch)) {
            continue;
        }
        SCOPED_TRACE("invalid ASCII code: " + std::to_string(code));
        params["dev_name"] = std::string("bad") + ch + "dev";
        ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_INVALID_DEV_NAME_PREFIX);
    }
    for (const std::string devName : {"设备", "devé"}) {
        SCOPED_TRACE("invalid non-ASCII dev_name: " + devName);
        params["dev_name"] = devName;
        ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_INVALID_DEV_NAME_PREFIX);
    }
    params["dev_name"] = std::string(33, 'a');
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_INVALID_DEV_NAME_PREFIX);
}

// Linear attach 的 dev_name 显式空值应按格式非法拒绝，1 字符和 32 字符端点应成功进入请求体。
TEST_F(TestUbseCliSsuCmdReg, AttachLinearEnforcesDevNameLengthEndpoints)
{
    auto params = AttachParams();
    params["type"] = "Linear";
    params["dev_name"] = "";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_INVALID_DEV_NAME_PREFIX);

    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_linear_invoke_call_normal));
    for (const std::string& devName : {std::string("d"), std::string(SSU_CLI_MAX_DEV_NAME_LENGTH, 'd')}) {
        params["dev_name"] = devName;
        auto result = UbseCliRegSsuModule::UbseCliAttachSsuFunc(params);
        EXPECT_NE(result, nullptr);
        ASSERT_TRUE(g_ssuMockLastRequestDeserialized);
        EXPECT_EQ(g_ssuMockLastAttachLinearReq.devName, devName);
    }
}

// Linear attach 应接受 dev_name 白名单中的每个 ASCII 字符，并原样序列化。
TEST_F(TestUbseCliSsuCmdReg, AttachLinearAcceptsEveryAllowedDevNameCharacter)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_linear_invoke_call_normal));
    ForEveryAllowedCharacter(ALLOWED_DEV_NAME_CHARACTERS, "dev_name", [](const std::string& devName) {
        auto params = AttachParams();
        params["type"] = "Linear";
        params["dev_name"] = devName;
        EXPECT_NE(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), nullptr);
        EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_ATTACH_LINEAR_SPACE));
        EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
        EXPECT_EQ(g_ssuMockLastAttachLinearReq.devName, devName);
    });
}

// Linear attach 不允许携带条带化专用参数 level/chunk_size。
TEST_F(TestUbseCliSsuCmdReg, AttachLinearRejectsStripedOnlyOptions)
{
    auto params = AttachParams();
    params["type"] = "Linear";
    params["dev_name"] = "ssu-linear.0";
    params["level"] = "raid0";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_STRIPED_ONLY_OPTIONS);
    params.erase("level");
    params["chunk_size"] = "64K";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_STRIPED_ONLY_OPTIONS);
}

// Linear attach 成功时应使用 ATTACH_LINEAR 操作码，序列化所有字段并输出命名空间路径和聚合设备路径。
TEST_F(TestUbseCliSsuCmdReg, AttachLinearSerializesRequestAndPrintsPaths)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_linear_invoke_call_normal));
    auto params = AttachParams();
    params["type"] = "Linear";
    params["dev_name"] = "ssu-linear.0";
    params["host_nqn"] = "nqn.2026-07.com.huawei:host1";
    params["src_eid"] = "eid-1234";
    ExpectAggregatedAttachOutput(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params));
    EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
    EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_ATTACH_LINEAR_SPACE));
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastAttachLinearReq.name, "alloc-space-1");
    EXPECT_EQ(g_ssuMockLastAttachLinearReq.hostNqn, "nqn.2026-07.com.huawei:host1");
    EXPECT_EQ(g_ssuMockLastAttachLinearReq.srcEid, "eid-1234");
    EXPECT_EQ(g_ssuMockLastAttachLinearReq.devName, "ssu-linear.0");
}

// Striped attach 必须携带 dev_name/level/chunk_size。
TEST_F(TestUbseCliSsuCmdReg, AttachStripedRejectsMissingRequiredOptions)
{
    auto params = AttachParams();
    params["type"] = "Striped";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_STRIPED_DEV_NAME_REQUIRED);
    params["dev_name"] = "ssu-striped0";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_STRIPED_LEVEL_REQUIRED);
    params["level"] = "raid0";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_STRIPED_CHUNK_SIZE_REQUIRED);
}

// Striped attach 的 level/chunk_size 只接受契约枚举值。
TEST_F(TestUbseCliSsuCmdReg, AttachStripedRejectsInvalidLevelOrChunkSize)
{
    auto params = AttachParams();
    params["type"] = "Striped";
    params["dev_name"] = "ssu-striped0";
    params["level"] = "raid1";
    params["chunk_size"] = "64K";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_INVALID_LEVEL);
    params["level"] = "raid5";
    params["chunk_size"] = "8K";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), ERR_INVALID_CHUNK_SIZE);
}

// Striped attach 应接受 dev_name 白名单中的每个 ASCII 字符，并原样序列化。
TEST_F(TestUbseCliSsuCmdReg, AttachStripedAcceptsEveryAllowedDevNameCharacter)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_striped_invoke_call_normal));
    ForEveryAllowedCharacter(ALLOWED_DEV_NAME_CHARACTERS, "dev_name", [](const std::string& devName) {
        auto params = AttachParams();
        params["type"] = "Striped";
        params["dev_name"] = devName;
        params["level"] = "raid0";
        params["chunk_size"] = "4K";
        EXPECT_NE(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params), nullptr);
        EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_ATTACH_STRIPED_SPACE));
        EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
        EXPECT_EQ(g_ssuMockLastAttachStripedReq.devName, devName);
    });
}

// Striped attach 成功时应映射 RAID/chunk 枚举，使用 ATTACH_STRIPED 操作码并输出聚合设备路径。
TEST_F(TestUbseCliSsuCmdReg, AttachStripedSerializesRequestAndPrintsPaths)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_striped_invoke_call_normal));
    auto params = AttachParams();
    params["type"] = "Striped";
    params["dev_name"] = "ssu-striped0";
    params["level"] = "raid5";
    params["chunk_size"] = "256K";
    params["host_nqn"] = "nqn.2026-07.com.huawei:host1";
    params["src_eid"] = "eid-1234";
    ExpectAggregatedAttachOutput(UbseCliRegSsuModule::UbseCliAttachSsuFunc(params));
    EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
    EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_ATTACH_STRIPED_SPACE));
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastAttachStripedReq.name, "alloc-space-1");
    EXPECT_EQ(g_ssuMockLastAttachStripedReq.hostNqn, "nqn.2026-07.com.huawei:host1");
    EXPECT_EQ(g_ssuMockLastAttachStripedReq.srcEid, "eid-1234");
    EXPECT_EQ(g_ssuMockLastAttachStripedReq.devName, "ssu-striped0");
    EXPECT_EQ(g_ssuMockLastAttachStripedReq.level, UbseSsuAggregationRaidLevel::RAID5);
    EXPECT_EQ(g_ssuMockLastAttachStripedReq.chunkSize, UbseSsuChunkSize::CHUNK_SIZE_256K);
}

// attach 返回损坏响应时，应返回客户端反序列化失败错误。
TEST_F(TestUbseCliSsuCmdReg, AttachReturnsDeserializationError)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_space_invoke_call_bad_response));
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(AttachParams()), ERR_DESERIALIZATION);
}

// attach 的 IPC 返回非零错误码时，应回显含错误码的 Internal error 文案。
TEST_F(TestUbseCliSsuCmdReg, AttachReturnsInternalErrorWithCode)
{
    MOCKER(&ubse_invoke_call).stubs().will(returnValue(4321));
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliAttachSsuFunc(AttachParams()),
                           "ERROR: Internal error with error code 4321.");
}

// 挂载方式与分配策略不匹配时，应回显公开的 STRATEGY_MISMATCH 业务文案。
TEST_F(TestUbseCliSsuCmdReg, AttachReturnsStrategyMismatchMessage)
{
    MOCKER(&ubse_invoke_call).stubs().will(returnValue(UBSE_SSU_ERROR_STRATEGY_MISMATCH));
    const auto result = UbseCliRegSsuModule::UbseCliAttachSsuFunc(AttachParams());
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(result->UbseCliGetResultStr(), ERR_STRATEGY_MISMATCH);
}

// 普通重复挂载响应携带命名空间路径时，CLI 先输出路径，再输出固定错误文案。
TEST_F(TestUbseCliSsuCmdReg, AttachAlreadyAttachedPrintsPathsBeforeError)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_space_invoke_call_already_attached));
    const auto result = UbseCliRegSsuModule::UbseCliAttachSsuFunc(AttachParams());
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(result->UbseCliGetResultStr(), "ns_dev_paths: /dev/nvme0n1,/dev/nvme1n1\n" + ERR_ALREADY_ATTACHED);
}

// Linear 重复挂载响应携带聚合设备信息时，CLI 按成功格式输出两个字段后再输出错误。
TEST_F(TestUbseCliSsuCmdReg, AttachLinearAlreadyAttachedPrintsPathsBeforeError)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_linear_invoke_call_already_attached));
    auto params = AttachParams();
    params["type"] = "Linear";
    params["dev_name"] = "ssu-linear.0";
    const auto result = UbseCliRegSsuModule::UbseCliAttachSsuFunc(params);
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(result->UbseCliGetResultStr(),
              "ns_dev_paths: /dev/nvme0n1,/dev/nvme1n1\ndev_path: /dev/ubse_ssu0\n" + ERR_ALREADY_ATTACHED);
}

// Striped 重复挂载与 Linear 使用相同的聚合响应布局和输出顺序。
TEST_F(TestUbseCliSsuCmdReg, AttachStripedAlreadyAttachedPrintsPathsBeforeError)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_striped_invoke_call_already_attached));
    auto params = AttachParams();
    params["type"] = "Striped";
    params["dev_name"] = "ssu-striped0";
    params["level"] = "raid0";
    params["chunk_size"] = "64K";
    const auto result = UbseCliRegSsuModule::UbseCliAttachSsuFunc(params);
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(result->UbseCliGetResultStr(),
              "ns_dev_paths: /dev/nvme0n1,/dev/nvme1n1\ndev_path: /dev/ubse_ssu0\n" + ERR_ALREADY_ATTACHED);
}

// IPC handler 尚未携带重复挂载响应体时，CLI 只输出明确业务错误，不误报反序列化失败。
TEST_F(TestUbseCliSsuCmdReg, AttachAlreadyAttachedWithoutResponseFallsBackToBusinessError)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_space_invoke_call_already_attached_without_response));
    const auto result = UbseCliRegSsuModule::UbseCliAttachSsuFunc(AttachParams());
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(result->UbseCliGetResultStr(), ERR_ALREADY_ATTACHED);
    EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_ATTACH_SPACE));
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
}

// 重复挂载响应体损坏时同样回退到固定业务错误。
TEST_F(TestUbseCliSsuCmdReg, AttachAlreadyAttachedWithBadResponseFallsBackToBusinessError)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_space_invoke_call_bad_already_attached));
    const auto result = UbseCliRegSsuModule::UbseCliAttachSsuFunc(AttachParams());
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(result->UbseCliGetResultStr(), ERR_ALREADY_ATTACHED);
}

// 聚合重复挂载响应体损坏时同样回退到固定业务错误。
TEST_F(TestUbseCliSsuCmdReg, AttachLinearAlreadyAttachedWithBadResponseFallsBackToBusinessError)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_attach_linear_invoke_call_bad_already_attached));
    auto params = AttachParams();
    params["type"] = "Linear";
    params["dev_name"] = "ssu-linear.0";
    const auto result = UbseCliRegSsuModule::UbseCliAttachSsuFunc(params);
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(result->UbseCliGetResultStr(), ERR_ALREADY_ATTACHED);
}

// detach_ssu 缺少 name 或 name 不符合字符、长度约束时，应在本地拒绝请求。
TEST_F(TestUbseCliSsuCmdReg, DetachRejectsMissingOrInvalidName)
{
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDetachSsuFunc({}), ERR_NAME_REQUIRED);
    auto params = DetachParams();
    params["name"] = "bad/name";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params), ERR_INVALID_NAME_PREFIX);
    params["name"] = std::string(SSU_CLI_MAX_NAME_LENGTH + 1, 'a');
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params), ERR_INVALID_NAME_PREFIX);
}

// 普通 detach 应接受 name 白名单中的每个 ASCII 字符，并将单字符名称原样序列化。
TEST_F(TestUbseCliSsuCmdReg, DetachAcceptsEveryAllowedNameCharacter)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_detach_invoke_call_normal));
    ForEveryAllowedCharacter(ALLOWED_NAME_CHARACTERS, "name", [](const std::string& name) {
        auto params = DetachParams();
        params["name"] = name;
        EXPECT_TRUE(Render(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params)).empty());
        EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
        EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_DETACH_SPACE));
        EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
        EXPECT_EQ(g_ssuMockLastDetachSpaceReq.name, name);
    });
}

// 显式提供的 host_nqn 为空或超出长度限制时，应返回 host_nqn 参数错误。
TEST_F(TestUbseCliSsuCmdReg, DetachRejectsInvalidExplicitHostNqn)
{
    auto params = DetachParams();
    params["host_nqn"] = "";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params), ERR_INVALID_HOST_NQN);
    params["host_nqn"] = std::string(69, 'a');
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params), ERR_INVALID_HOST_NQN);
}

// 普通空间解绑应发送 DETACH_SPACE 请求，序列化 name、host_nqn 和当前用户身份且不输出内容。
TEST_F(TestUbseCliSsuCmdReg, DetachSpaceSerializesRequestAndReturnsEmptyOutput)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_detach_invoke_call_normal));
    auto params = DetachParams();
    params["host_nqn"] = "nqn.2026-07.com.huawei:host1";
    EXPECT_TRUE(Render(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params)).empty());
    EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
    EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_DETACH_SPACE));
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastDetachSpaceReq.name, "alloc-space-1");
    EXPECT_EQ(g_ssuMockLastDetachSpaceReq.hostNqn, "nqn.2026-07.com.huawei:host1");
    EXPECT_TRUE(g_ssuMockLastDetachSpaceReq.srcEid.empty());
}

// 未传 host_nqn 时，普通空间解绑请求应将该字段序列化为空字符串。
TEST_F(TestUbseCliSsuCmdReg, DetachSpaceDefaultsHostNqnToEmpty)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_detach_invoke_call_normal));
    UbseCliRegSsuModule::UbseCliDetachSsuFunc(DetachParams());
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_TRUE(g_ssuMockLastDetachSpaceReq.hostNqn.empty());
}

// detach 指定 resource_uuid 时应透传到卸载请求，payload 追加 uuid 字段（精确卸载其中一份分配）。
TEST_F(TestUbseCliSsuCmdReg, DetachSpaceSerializesOptionalResourceUuid)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_detach_invoke_call_normal));
    const std::string uuid = "550e8400-e29b-41d4-a716-446655440000";
    auto params = DetachParams();
    params["resource_uuid"] = uuid;
    EXPECT_TRUE(Render(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params)).empty());
    EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
    EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_DETACH_SPACE));
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastDetachSpaceReq.name, "alloc-space-1");
    EXPECT_EQ(g_ssuMockLastDetachSpaceReq.resourceUuid, uuid);
}

// detach 的 resource_uuid 超长或含非法字符时应在本地拒绝且不进入 IPC。
TEST_F(TestUbseCliSsuCmdReg, DetachRejectsInvalidResourceUuid)
{
    auto overlong = DetachParams();
    overlong["resource_uuid"] = std::string(SSU_CLI_MAX_UUID_LENGTH + 1, 'r');
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDetachSsuFunc(overlong), "ERROR: Invalid resource_uuid.");
    auto badCharset = DetachParams();
    badCharset["resource_uuid"] = "ABC-123";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDetachSsuFunc(badCharset), "ERROR: Invalid resource_uuid.");
    EXPECT_EQ(g_ssuMockLastModuleCode, 0);
}

// 未指定聚合类型时携带 dev_name，应拒绝该仅适用于聚合解绑的参数组合。
TEST_F(TestUbseCliSsuCmdReg, DetachSpaceRejectsDevNameWithoutType)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_detach_invoke_call_normal));
    auto params = DetachParams();
    params["dev_name"] = "ssu0";
    ResetSsuMockCapture();
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params), ERR_DETACH_DEV_NAME_REQUIRES_TYPE);
    EXPECT_FALSE(g_ssuMockLastRequestDeserialized);
    params["type"] = "Normal";
    ResetSsuMockCapture();
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params), ERR_INVALID_ATTACH_TYPE);
    EXPECT_FALSE(g_ssuMockLastRequestDeserialized);
}

// 显式 --type Normal 应在 IPC 前拒绝；省略 type 的用例覆盖普通 DETACH_SPACE 请求。
TEST_F(TestUbseCliSsuCmdReg, DetachRejectsExplicitNormalTypeWithoutIpc)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_detach_invoke_call_normal));
    auto params = DetachParams();
    params["type"] = "Normal";
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params), ERR_INVALID_ATTACH_TYPE);
    EXPECT_FALSE(g_ssuMockLastRequestDeserialized);
}

// type 仅接受精确的 Linear 或 Striped，大小写、Normal 或其他策略值均应被拒绝。
TEST_F(TestUbseCliSsuCmdReg, DetachRejectsInvalidOrNonCanonicalType)
{
    for (const std::string type : {"Normal", "Mirror", "normal", "linear", "striped"}) {
        auto params = DetachParams();
        params["type"] = type;
        ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params), ERR_INVALID_ATTACH_TYPE);
    }
}

// Linear/Striped 聚合解绑必须提供格式合法的 dev_name。
TEST_F(TestUbseCliSsuCmdReg, DetachAggregatedRejectsMissingOrInvalidDevName)
{
    for (const auto& entry : std::vector<std::pair<std::string, std::string>>{
             {"Linear", ERR_LINEAR_DEV_NAME_REQUIRED}, {"Striped", ERR_STRIPED_DEV_NAME_REQUIRED}}) {
        auto params = DetachParams();
        params["type"] = entry.first;
        ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params), entry.second);
        params["dev_name"] = "bad/dev";
        ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params), ERR_INVALID_DEV_NAME_PREFIX);
        params["dev_name"] = std::string(33, 'a');
        ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params), ERR_INVALID_DEV_NAME_PREFIX);
    }
}

// Linear detach 应接受 dev_name 白名单中的每个 ASCII 字符，并原样序列化。
TEST_F(TestUbseCliSsuCmdReg, DetachLinearAcceptsEveryAllowedDevNameCharacter)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_detach_invoke_call_normal));
    ForEveryAllowedCharacter(ALLOWED_DEV_NAME_CHARACTERS, "dev_name", [](const std::string& devName) {
        auto params = DetachParams();
        params["type"] = "Linear";
        params["dev_name"] = devName;
        EXPECT_TRUE(Render(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params)).empty());
        EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_DETACH_LINEAR_SPACE));
        EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
        EXPECT_EQ(g_ssuMockLastDetachLinearReq.devName, devName);
    });
}

// Striped detach 应接受 dev_name 白名单中的每个 ASCII 字符，并原样序列化。
TEST_F(TestUbseCliSsuCmdReg, DetachStripedAcceptsEveryAllowedDevNameCharacter)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_detach_invoke_call_normal));
    ForEveryAllowedCharacter(ALLOWED_DEV_NAME_CHARACTERS, "dev_name", [](const std::string& devName) {
        auto params = DetachParams();
        params["type"] = "Striped";
        params["dev_name"] = devName;
        EXPECT_TRUE(Render(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params)).empty());
        EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_DETACH_STRIPED_SPACE));
        EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
        EXPECT_EQ(g_ssuMockLastDetachStripedReq.devName, devName);
    });
}

// Linear 聚合解绑应发送 DETACH_LINEAR 操作码，并携带设备名和调用用户身份。
TEST_F(TestUbseCliSsuCmdReg, DetachLinearUsesLinearOpcodeAndReturnsEmptyOutput)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_detach_invoke_call_normal));
    auto params = DetachParams();
    params["type"] = "Linear";
    params["dev_name"] = "ssu-linear.0";
    EXPECT_TRUE(Render(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params)).empty());
    EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
    EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_DETACH_LINEAR_SPACE));
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastDetachLinearReq.devName, "ssu-linear.0");
    EXPECT_TRUE(g_ssuMockLastDetachLinearReq.srcEid.empty());
}

// Striped 聚合解绑应发送 DETACH_STRIPED 操作码，并正确序列化各请求字段。
TEST_F(TestUbseCliSsuCmdReg, DetachStripedUsesStripedOpcodeAndReturnsEmptyOutput)
{
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ssu_detach_invoke_call_normal));
    auto params = DetachParams();
    params["type"] = "Striped";
    params["dev_name"] = "ssu-striped0";
    params["host_nqn"] = "nqn.2026-07.com.huawei:host1";
    EXPECT_TRUE(Render(UbseCliRegSsuModule::UbseCliDetachSsuFunc(params)).empty());
    EXPECT_EQ(g_ssuMockLastModuleCode, SSU_MODULE_CODE);
    EXPECT_EQ(g_ssuMockLastOpCode, SsuOpCode(UBSE_IPC_SSU_DETACH_STRIPED_SPACE));
    EXPECT_TRUE(g_ssuMockLastRequestDeserialized);
    EXPECT_EQ(g_ssuMockLastDetachStripedReq.name, "alloc-space-1");
    EXPECT_EQ(g_ssuMockLastDetachStripedReq.hostNqn, "nqn.2026-07.com.huawei:host1");
    EXPECT_TRUE(g_ssuMockLastDetachStripedReq.srcEid.empty());
    EXPECT_EQ(g_ssuMockLastDetachStripedReq.devName, "ssu-striped0");
    EXPECT_EQ(g_ssuMockLastDetachStripedReq.level, UbseSsuAggregationRaidLevel::RAID0);
    EXPECT_EQ(g_ssuMockLastDetachStripedReq.chunkSize, UbseSsuChunkSize::CHUNK_SIZE_4K);
}

// IPC 调用失败时，detach_ssu 应在回显中保留服务返回的错误码。
TEST_F(TestUbseCliSsuCmdReg, DetachReturnsInternalErrorWithCode)
{
    MOCKER(&ubse_invoke_call).stubs().will(returnValue(9876));
    ExpectRenderedContains(UbseCliRegSsuModule::UbseCliDetachSsuFunc(DetachParams()),
                           "ERROR: Internal error with error code 9876.");
}

// 三类重复卸载均使用固定业务错误文案，不向用户打印错误码 2003。
TEST_F(TestUbseCliSsuCmdReg, DetachReturnsNoNeedDetachMessageWithoutCode)
{
    MOCKER(&ubse_invoke_call).stubs().will(returnValue(UBSE_ERR_NO_NEED_DETACH));
    const std::vector<std::pair<std::string, std::map<std::string, std::string>>> cases = {
        {"Space", DetachParams()},
        {"Linear", {{"name", "alloc-space-1"}, {"type", "Linear"}, {"dev_name", "ssu-linear.0"}}},
        {"Striped", {{"name", "alloc-space-1"}, {"type", "Striped"}, {"dev_name", "ssu-striped0"}}},
    };
    for (const auto& [type, params] : cases) {
        SCOPED_TRACE("detach type: " + type);
        const auto result = UbseCliRegSsuModule::UbseCliDetachSsuFunc(params);
        ASSERT_NE(result, nullptr);
        EXPECT_EQ(result->UbseCliGetResultStr(), ERR_NO_NEED_DETACH);
    }
}
} // namespace ubse::ut::cli
