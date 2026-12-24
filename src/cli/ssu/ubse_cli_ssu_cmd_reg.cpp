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

#include "ubse_cli_ssu_cmd_reg.h"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <sstream>
#include <utility>

#include "ubse_cli_buffer_guard.h"
#include "ubse_cli_ssu_error.h"
#include "ubse_cli_ssu_limits.h"
#include "ubse_cli_ssu_struct.h"
#include "ubse_error.h"
#include "ubse_ipc_common.h"
#include "ubse_str_util.h"

namespace ubse::cli::reg {
// 向 CLI 框架注册 SSU 模块：框架在加载期通过宏收集模块类，统一调度命令字分发。
// "CLI_SSU_MODULE" 为模块唯一标识，UbseCliRegSsuModule 为负责 display/create ssu 命令的实现类。
UBSE_CLI_REGISTER_MODULE("CLI_SSU_MODULE", UbseCliRegSsuModule);

namespace {
// 参数名统一以长选项形式对外，短选项由命令注册处映射；此处常量是 params 字典的键。
const std::string TYPE_OPT = "type";
const std::string NAME_OPT = "name";
const std::string SIZE_OPT = "size";
const std::string LBA_OPT = "lba";
const std::string NS_NUM_OPT = "ns_num";
const std::string STRATEGY_OPT = "strategy";
const std::string HOST_NQN_OPT = "host_nqn";
const std::string SRC_EID_OPT = "src_eid";
const std::string DEV_NAME_OPT = "dev_name";
const std::string LEVEL_OPT = "level";
const std::string CHUNK_SIZE_OPT = "chunk_size";
const std::string RESOURCE_UUID_OPT = "resource_uuid";

// display ssu 的 -t 取值，区分摘要、详情、连接信息三类子命令。
// connect_info 为 VM 模式新增,查询已直通的 namespace 连接参数。
const std::string ALLOC_SUMMARY_TYPE = "alloc_summary";
const std::string ALLOC_DETAIL_TYPE = "alloc_detail";
const std::string CONNECT_INFO_TYPE = "connect_info";

// VM 模式配置:CLI 与守护进程统一读取同一配置源 ubse.conf 的 [ubse.ssu] vm_mode
// (守护进程见 ubse_ssu_controller_module.cpp ReadVmModeConfig → UbseGetBool,部署路径 /etc/ubse/ubse.conf;
// CLI 为轻量客户端不加载框架配置模块,按同一节/键/取值语义直接解析同一文件)。
// 环境变量覆盖项 UBSE_SSU_VM_MODE_ENV(语义见 ubse_cli_ssu_cmd_reg.h)优先级高于配置文件,
// 测试通过显式设值保证确定性,不依赖测试机 /etc/ubse/ubse.conf 的实际内容。
constexpr const char* SSU_CONF_DEFAULT_PATH = "/etc/ubse/ubse.conf";
constexpr const char* SSU_CONF_SECTION = "ubse.ssu";
constexpr const char* SSU_CONF_VM_MODE_KEY = "vm_mode";
constexpr const char* SSU_CONF_VM_MODE_TRUE = "true";

// 检测 CLI 是否运行在 VM 模式
// 返回 true 时 UbseCliSignUp 仅注册 display/attach/detach 命令子集;否则注册全部命令
bool IsVmMode()
{
    // 环境变量覆盖项每次即时读取,不做缓存,保证部署/测试场景可动态切换。
    const char* value = std::getenv(UBSE_SSU_VM_MODE_ENV);
    if (value != nullptr) {
        return value[0] == '1' && value[1] == '\0';
    }
    // 配置文件解析结果进程内首次读取后缓存(与守护进程 "vm_mode 配置单次读取,后续只读" 语义一致):
    // 避免 UbseCliSignUp/UbseCliDisplaySsu/UbseCliDisplaySsuFunc 各自读盘,
    // 并防止注册命令集与帮助文案/类型校验因两次读取间配置变化而脱节。
    static const bool vmModeConf = IsSsuVmModeConf(SSU_CONF_DEFAULT_PATH);
    return vmModeConf;
}

// 枚举的规范字符串字面量：输入校验与表格输出共用同一份，避免大小写/拼写漂移导致输入输出不一致。
const std::string STRATEGY_LINEAR = "Linear";
const std::string STRATEGY_STRIPED = "Striped";
const std::string STRATEGY_NORMAL = "Normal";
const std::string LBA_512B = "512B";
const std::string LBA_4K = "4K";
const std::string RAID0 = "raid0";
const std::string RAID5 = "raid5";
const std::string CHUNK_SIZE_4K = "4K";
const std::string CHUNK_SIZE_16K = "16K";
const std::string CHUNK_SIZE_32K = "32K";
const std::string CHUNK_SIZE_64K = "64K";
const std::string CHUNK_SIZE_128K = "128K";
const std::string CHUNK_SIZE_256K = "256K";
const std::string CHUNK_SIZE_512K = "512K";

// 固定文本的客户端错误/提示信息
const std::string ERR_NAME_REQUIRED = "ERROR: The option -n or --name is required.";
const std::string ERR_SIZE_REQUIRED = "ERROR: The option -s or --size is required.";
const std::string ERR_INVALID_NAME = "ERROR: Invalid name. The value must be 1-" +
                                     std::to_string(SSU_CLI_MAX_NAME_LENGTH) +
                                     " characters and contain only letters, digits, '.', ':', '-' or '_'.";
const std::string ERR_INVALID_SIZE =
    "ERROR: Invalid size. The value must be an integer number of GiB with uppercase G suffix, minimum " +
    std::to_string(SSU_CLI_MIN_SIZE_BYTES / SSU_CLI_BYTES_PER_GIB) + "G.";
const std::string ERR_INVALID_LBA = "ERROR: Invalid lba. The value must be 512B or 4K.";
const std::string ERR_INVALID_STRATEGY = "ERROR: Invalid strategy. The value must be Linear or Striped.";
const std::string ERR_INVALID_HOST_NQN =
    "ERROR: Invalid host_nqn. The value must be 1-" + std::to_string(SSU_CLI_MAX_HOST_NQN_LENGTH) + " characters.";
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
const std::string ERR_INVALID_DEV_NAME = "ERROR: Invalid dev_name. The value must be 1-" +
                                         std::to_string(SSU_CLI_MAX_DEV_NAME_LENGTH) +
                                         " characters and contain only letters, digits, '_', '-' or '.'.";
const std::string ERR_STRIPED_ONLY_OPTIONS =
    "ERROR: The option --level or --chunk_size is only valid when --type is Striped.";
const std::string ERR_STRIPED_LEVEL_REQUIRED = "ERROR: The option -l or --level is required when --type is Striped.";
const std::string ERR_STRIPED_CHUNK_SIZE_REQUIRED =
    "ERROR: The option -c or --chunk_size is required when --type is Striped.";
const std::string ERR_INVALID_LEVEL = "ERROR: Invalid level. The value must be raid0 or raid5.";
const std::string ERR_INVALID_CHUNK_SIZE =
    "ERROR: Invalid chunk_size. The value must be 4K, 16K, 32K, 64K, 128K, 256K or 512K.";
const std::string ERR_STRIPED_NS_NUM_REQUIRED = "ERROR: Striped strategy requires ns_num to be at least 2.";
const std::string ERR_SERIALIZATION = "ERROR: Serialization failed in client.";
const std::string ERR_DESERIALIZATION = "ERROR: Deserialization failed in client.";
const std::string ERR_INVALID_RESOURCE_UUID =
    "ERROR: Invalid resource_uuid. The value must be 1-" + std::to_string(SSU_CLI_MAX_UUID_LENGTH) +
    " characters and contain only lowercase hexadecimal digits (0-9, a-f) or '-'.";
const std::string INFO_EMPTY = "INFO: No SSU allocation information found.";
const std::string INFO_EMPTY_CONNECT = "INFO: No SSU connect information found.";

// display ssu 的 -t 非法取值错误文案：VM 模式含 connect_info，
// host 模式仅 alloc_summary/alloc_detail 两类，与该模式下注册的命令集保持一致。
const std::string ERR_INVALID_DISPLAY_TYPE_HOST =
    "ERROR: Invalid type. The value must be alloc_summary or alloc_detail.";
const std::string ERR_INVALID_DISPLAY_TYPE_VM =
    "ERROR: Invalid type. The value must be alloc_summary, alloc_detail or connect_info.";

// ns_num 的合法区间随 SSU_CLI_DEFAULT_NS_NUM/SSU_CLI_MAX_NS_NUM 变化，故区间按常量动态拼接，
// 避免改契约时错误文案与实际校验脱节（与 ParseNsNum 的判定保持单一来源）。
std::string InvalidNsNumError()
{
    return "ERROR: Invalid ns_num. The value must be an integer in range " + std::to_string(SSU_CLI_DEFAULT_NS_NUM) +
           "-" + std::to_string(SSU_CLI_MAX_NS_NUM) + ".";
}

// 枚举 → 规范字符串：与 Parse* 函数反向对应，输入输出共用同一份字面量，保证往返一致。
std::string StrategyToString(UbseSsuAllocStrategy strategy)
{
    if (strategy == UbseSsuAllocStrategy::NORMAL) {
        return STRATEGY_NORMAL;
    }
    return strategy == UbseSsuAllocStrategy::STRIPED ? STRATEGY_STRIPED : STRATEGY_LINEAR;
}

std::string LbaToString(UbseSsuLBAFormat lbaFormat)
{
    return lbaFormat == UbseSsuLBAFormat::LBA_FORMAT_4K ? LBA_4K : LBA_512B;
}

// 摘要表 size 列由该分配下所有命名空间 nsSize 求和得出，与服务层 UbseSsuAllocResult 模型一致：
// 摘要不再由独立的 sizeBytes 字段承载，而是从 nameSpaceList 聚合。
uint64_t SumNameSpaceSize(const UbseCliSsuAllocResult& allocation)
{
    uint64_t total = 0;
    for (const auto& nameSpace : allocation.nameSpaceList) {
        total += nameSpace.nsSize;
    }
    return total;
}

std::shared_ptr<UbseCliResultEcho> BuildSummaryTable(const UbseCliSsuAllocListRsp& response);
std::shared_ptr<UbseCliResultEcho> BuildDetailTable(const UbseCliSsuAllocResult& response);
void AppendDetailTable(UbseCliResBuilder& builder, const UbseCliSsuAllocResult& response);
std::shared_ptr<UbseCliResultEcho> BuildDetailOutput(const UbseCliSsuAllocResult& response);
std::shared_ptr<UbseCliResultEcho> BuildDetailListOutput(const UbseCliSsuAllocListRsp& response);
std::shared_ptr<UbseCliResultEcho> BuildConnectInfoOutput(const UbseCliSsuConnectInfoRsp& response);
bool IsValidName(const std::string& name);
bool ParseSize(const std::string& value, uint64_t& sizeBytes);
bool ParseNsNum(const std::string& value, uint32_t& nsNum);
bool ParseLba(const std::string& value, UbseSsuLBAFormat& lbaFormat);
bool ParseStrategy(const std::string& value, UbseSsuAllocStrategy& strategy);
bool IsValidLengthIfPresent(const std::map<std::string, std::string>& params, const std::string& key,
                            uint32_t maxLength);
bool IsValidDevName(const std::string& devName);
bool IsValidResourceUuid(const std::string& resourceUuid);
bool ParseLevel(const std::string& value, UbseSsuAggregationRaidLevel& level);
bool ParseChunkSize(const std::string& value, UbseSsuChunkSize& chunkSize);
std::string GetOptionalValue(const std::map<std::string, std::string>& params, const std::string& key);
std::string FormatAttachOutput(const UbseCliSsuAttachSpaceRsp& response);
std::string FormatAttachOutput(const UbseCliSsuAttachAggregatedRsp& response);

/**
 * @brief 调用底层 SSU IPC，并将返回码和原始响应缓冲区交给回调处理。
 *
 * @tparam PostCall 回调类型，签名应兼容 `(uint32_t, const ubse_api_buffer_t &)`。
 * @param [IN] module IPC 模块码。
 * @param [IN] op SSU 操作码。
 * @param [IN] reqBuffer 已序列化的请求缓冲区，须在同步调用返回前保持有效。
 * @param [IN] postCall IPC 调用完成后的处理回调；响应缓冲区仅在回调执行期间有效。
 * @return CLI 回显结果，具体成功或错误内容由 postCall 生成。
 */
template <typename PostCall>
std::shared_ptr<UbseCliResultEcho> InvokeSsuIpcRaw(ubse_ipc_module_code_t module, ubse_ipc_ssu_op_code_t op,
                                                   const ubse_api_buffer_t& reqBuffer, PostCall postCall)
{
    ubse_api_buffer_t resBuffer{};
    uint32_t ret = ubse_invoke_call(static_cast<uint16_t>(module), static_cast<uint16_t>(op), &reqBuffer, &resBuffer);
    UbseCliBufferGuard guard(resBuffer);
    return postCall(ret, resBuffer);
}

/**
 * @brief 调用 SSU IPC，统一拦截非零返回码，并在成功时将原始响应交给回调处理。
 *
 * 使用场景：请求缓冲区已经完成序列化，且调用方需要自行处理成功响应的原始字节；同时作为其他InvokeSsuIpc 重载复用的公共入口
 * 该重载适用于普通 IPC 语义，即非零返回码直接转换为 CLI 错误，
 *
 * @tparam PostCall 成功回调类型，签名应兼容 `(const ubse_api_buffer_t &)`。
 * @param [IN] module IPC 模块码。
 * @param [IN] op SSU 操作码。
 * @param [IN] reqBuffer 已序列化的请求缓冲区，须在同步调用返回前保持有效。
 * @param [IN] postCall IPC 成功后的响应处理回调；响应缓冲区仅在回调执行期间有效。
 * @return CLI 回显结果；IPC 失败时包含错误信息，成功时返回 postCall 生成的结果。
 */
template <typename PostCall>
std::shared_ptr<UbseCliResultEcho> InvokeSsuIpc(ubse_ipc_module_code_t module, ubse_ipc_ssu_op_code_t op,
                                                const ubse_api_buffer_t& reqBuffer, PostCall postCall)
{
    return InvokeSsuIpcRaw(module, op, reqBuffer,
                           [postCall = std::move(postCall)](uint32_t ret, const ubse_api_buffer_t& resBuffer) mutable {
                               if (ret != UBSE_OK) {
                                   return UbseCliRegModule::UbseCliStringPromptReply(GetSsuErrorMessage(ret));
                               }
                               return postCall(resBuffer);
                           });
}

/**
 * @brief 序列化请求并调用 SSU IPC，在成功后反序列化响应并构造 CLI 输出。
 *
 * 使用场景：同时具有请求体和响应体的常规命令
 *
 * 请求 payload 在同步 ubse_invoke_call 返回前由本函数的 vector 持有。
 *
 * @tparam ReqT 请求类型，须提供 Serialize 接口。
 * @tparam RspT 响应类型，须提供 Deserialize 接口。
 * @tparam BuildOutput 输出构造回调类型，签名应兼容 `(const RspT &)`。
 * @param [IN] module IPC 模块码。
 * @param [IN] op SSU 操作码。
 * @param [IN] request 待序列化的请求对象。
 * @param [IN] buildOutput 响应反序列化成功后的 CLI 输出构造回调。
 * @return CLI 回显结果；可能包含序列化、IPC 或反序列化错误，也可能是 buildOutput 生成的成功结果。
 */
template <typename ReqT, typename RspT, typename BuildOutput>
std::shared_ptr<UbseCliResultEcho> InvokeSsuIpc(ubse_ipc_module_code_t module, ubse_ipc_ssu_op_code_t op,
                                                const ReqT& request, BuildOutput buildOutput)
{
    std::vector<uint8_t> payload;
    if (!request.Serialize(payload)) {
        return UbseCliRegModule::UbseCliStringPromptReply(ERR_SERIALIZATION);
    }
    const ubse_api_buffer_t reqBuffer{payload.data(), static_cast<uint32_t>(payload.size())};
    return InvokeSsuIpc(module, op, reqBuffer,
                        [buildOutput = std::move(buildOutput)](const ubse_api_buffer_t& resBuffer) mutable {
                            RspT response;
                            if (!response.Deserialize(resBuffer.buffer, resBuffer.length)) {
                                return UbseCliRegModule::UbseCliStringPromptReply(ERR_DESERIALIZATION);
                            }
                            return buildOutput(response);
                        });
}

/**
 * @brief 序列化 attach 请求并调用 SSU IPC，同时处理成功响应和重复挂载响应中的设备路径。
 *
 * 使用场景：仅用于 attach 命令。UBSE_ERR_ALREADY_ATTACHED 可携带与成功响应相同的路径信息，
 * 因此该错误码需要继续反序列化响应；其他非零返回码仍直接转换为 CLI 错误。若重复挂载响应体
 * 尚未提供或已损坏，则保留明确的重复挂载错误，不将其覆盖为客户端反序列化错误。
 *
 * @tparam ReqT attach 请求类型，须提供 Serialize 接口。
 * @tparam RspT attach 响应类型，须提供 Deserialize 接口和对应的 FormatAttachOutput 重载。
 * @param [IN] module IPC 模块码。
 * @param [IN] op SSU attach 操作码。
 * @param [IN] request 待序列化的 attach 请求对象。
 * @return CLI 回显结果；成功时包含设备路径，重复挂载时包含可用设备路径和业务错误，
 *         其他失败场景包含对应的序列化、IPC 或反序列化错误。
 */
template <typename ReqT, typename RspT>
std::shared_ptr<UbseCliResultEcho> InvokeSsuAttachIpc(ubse_ipc_module_code_t module, ubse_ipc_ssu_op_code_t op,
                                                      const ReqT& request)
{
    std::vector<uint8_t> payload;
    if (!request.Serialize(payload)) {
        return UbseCliRegModule::UbseCliStringPromptReply(ERR_SERIALIZATION);
    }
    const ubse_api_buffer_t reqBuffer{payload.data(), static_cast<uint32_t>(payload.size())};
    return InvokeSsuIpcRaw(module, op, reqBuffer, [](uint32_t ret, const ubse_api_buffer_t& resBuffer) {
        if (ret != UBSE_OK && ret != UBSE_ERR_ALREADY_ATTACHED) {
            return UbseCliRegModule::UbseCliStringPromptReply(GetSsuErrorMessage(ret));
        }

        RspT response;
        // 反序列化失败但返回码为"已挂载"时，优先显示已挂载的明确报错，避免被反序列化错误掩盖。
        if (!response.Deserialize(resBuffer.buffer, resBuffer.length)) {
            const std::string message = ret == UBSE_ERR_ALREADY_ATTACHED ? GetSsuErrorMessage(ret) :
                                                                           ERR_DESERIALIZATION;
            return UbseCliRegModule::UbseCliStringPromptReply(message);
        }

        std::string output = FormatAttachOutput(response);
        if (ret == UBSE_ERR_ALREADY_ATTACHED) {
            output += "\n" + GetSsuErrorMessage(ret);
        }
        return UbseCliRegModule::UbseCliStringPromptReply(output);
    });
}

/**
 * @brief 调用无请求体、有响应体的 SSU IPC，并在成功后反序列化响应和构造 CLI 输出。
 *
 * 使用场景：命令无需向 service 传递业务参数，但需要消费响应体
 *
 * 内部生成长度为 0 的请求，不创建伪序列化协议头。
 *
 * @tparam RspT 响应类型，须提供 Deserialize 接口。
 * @tparam BuildOutput 输出构造回调类型，签名应兼容 `(const RspT &)`。
 * @param [IN] module IPC 模块码。
 * @param [IN] op SSU 操作码。
 * @param [IN] buildOutput 响应反序列化成功后的 CLI 输出构造回调。
 * @return CLI 回显结果；可能包含 IPC 或反序列化错误，也可能是 buildOutput 生成的成功结果。
 */
template <typename RspT, typename BuildOutput>
std::shared_ptr<UbseCliResultEcho> InvokeSsuIpc(ubse_ipc_module_code_t module, ubse_ipc_ssu_op_code_t op,
                                                BuildOutput buildOutput)
{
    const ubse_api_buffer_t reqBuffer{nullptr, 0};
    return InvokeSsuIpc(module, op, reqBuffer,
                        [buildOutput = std::move(buildOutput)](const ubse_api_buffer_t& resBuffer) mutable {
                            RspT response;
                            if (!response.Deserialize(resBuffer.buffer, resBuffer.length)) {
                                return UbseCliRegModule::UbseCliStringPromptReply(ERR_DESERIALIZATION);
                            }
                            return buildOutput(response);
                        });
}

/**
 * @brief 调用有请求体、无响应体的 SSU IPC，成功后返回空的 CLI 输出。
 *
 * 使用场景：service 成功时无需返回业务数据的操作
 *
 * @tparam ReqT 请求类型，须提供 Serialize 接口。
 * @param [IN] module IPC 模块码。
 * @param [IN] op SSU 操作码。
 * @param [IN] request 待序列化的请求对象。
 * @return CLI 回显结果；序列化或 IPC 失败时包含错误信息，成功时内容为空。
 */
template <typename ReqT>
std::shared_ptr<UbseCliResultEcho> InvokeSsuIpc(ubse_ipc_module_code_t module, ubse_ipc_ssu_op_code_t op,
                                                const ReqT& request)
{
    std::vector<uint8_t> payload;
    if (!request.Serialize(payload)) {
        return UbseCliRegModule::UbseCliStringPromptReply(ERR_SERIALIZATION);
    }
    const ubse_api_buffer_t reqBuffer{payload.data(), static_cast<uint32_t>(payload.size())};
    return InvokeSsuIpc(module, op, reqBuffer, []([[maybe_unused]] const ubse_api_buffer_t& resBuffer) {
        return UbseCliRegModule::UbseCliStringPromptReply("");
    });
}

std::shared_ptr<UbseCliResultEcho> HandleAttachSpace(const std::map<std::string, std::string>& params)
{
    if (params.count(DEV_NAME_OPT) != 0 || params.count(LEVEL_OPT) != 0 || params.count(CHUNK_SIZE_OPT) != 0) {
        return UbseCliRegModule::UbseCliStringPromptReply(ERR_ATTACH_AGGREGATION_REQUIRES_TYPE);
    }

    UbseCliSsuAttachSpaceReq request;
    request.name = params.at(NAME_OPT);
    request.hostNqn = GetOptionalValue(params, HOST_NQN_OPT);
    request.srcEid = GetOptionalValue(params, SRC_EID_OPT);
    return InvokeSsuAttachIpc<UbseCliSsuAttachSpaceReq, UbseCliSsuAttachSpaceRsp>(UBSE_SSU, UBSE_IPC_SSU_ATTACH_SPACE,
                                                                                  request);
}

std::shared_ptr<UbseCliResultEcho> HandleAttachLinear(const std::map<std::string, std::string>& params)
{
    auto devName = params.find(DEV_NAME_OPT);
    if (devName == params.end()) {
        return UbseCliRegModule::UbseCliStringPromptReply(ERR_LINEAR_DEV_NAME_REQUIRED);
    }
    if (!IsValidDevName(devName->second)) {
        return UbseCliRegModule::UbseCliStringPromptReply(ERR_INVALID_DEV_NAME);
    }
    if (params.count(LEVEL_OPT) != 0 || params.count(CHUNK_SIZE_OPT) != 0) {
        return UbseCliRegModule::UbseCliStringPromptReply(ERR_STRIPED_ONLY_OPTIONS);
    }

    UbseCliSsuAttachLinearReq request;
    request.name = params.at(NAME_OPT);
    request.hostNqn = GetOptionalValue(params, HOST_NQN_OPT);
    request.srcEid = GetOptionalValue(params, SRC_EID_OPT);
    request.devName = devName->second;
    return InvokeSsuAttachIpc<UbseCliSsuAttachLinearReq, UbseCliSsuAttachAggregatedRsp>(
        UBSE_SSU, UBSE_IPC_SSU_ATTACH_LINEAR_SPACE, request);
}

std::shared_ptr<UbseCliResultEcho> HandleAttachStriped(const std::map<std::string, std::string>& params)
{
    auto devName = params.find(DEV_NAME_OPT);
    if (devName == params.end()) {
        return UbseCliRegModule::UbseCliStringPromptReply(ERR_STRIPED_DEV_NAME_REQUIRED);
    }
    if (!IsValidDevName(devName->second)) {
        return UbseCliRegModule::UbseCliStringPromptReply(ERR_INVALID_DEV_NAME);
    }

    auto level = params.find(LEVEL_OPT);
    if (level == params.end()) {
        return UbseCliRegModule::UbseCliStringPromptReply(ERR_STRIPED_LEVEL_REQUIRED);
    }
    auto chunkSize = params.find(CHUNK_SIZE_OPT);
    if (chunkSize == params.end()) {
        return UbseCliRegModule::UbseCliStringPromptReply(ERR_STRIPED_CHUNK_SIZE_REQUIRED);
    }

    UbseCliSsuAttachStripedReq request;
    request.name = params.at(NAME_OPT);
    request.hostNqn = GetOptionalValue(params, HOST_NQN_OPT);
    request.srcEid = GetOptionalValue(params, SRC_EID_OPT);
    request.devName = devName->second;
    if (!ParseLevel(level->second, request.level)) {
        return UbseCliRegModule::UbseCliStringPromptReply(ERR_INVALID_LEVEL);
    }
    if (!ParseChunkSize(chunkSize->second, request.chunkSize)) {
        return UbseCliRegModule::UbseCliStringPromptReply(ERR_INVALID_CHUNK_SIZE);
    }
    return InvokeSsuAttachIpc<UbseCliSsuAttachStripedReq, UbseCliSsuAttachAggregatedRsp>(
        UBSE_SSU, UBSE_IPC_SSU_ATTACH_STRIPED_SPACE, request);
}

std::shared_ptr<UbseCliResultEcho> HandleDetachSpace(const std::map<std::string, std::string>& params)
{
    if (params.count(DEV_NAME_OPT) != 0) {
        return UbseCliRegModule::UbseCliStringPromptReply(ERR_DETACH_DEV_NAME_REQUIRES_TYPE);
    }

    UbseCliSsuDetachSpaceReq request;
    request.name = params.at(NAME_OPT);
    request.hostNqn = GetOptionalValue(params, HOST_NQN_OPT);
    request.resourceUuid = GetOptionalValue(params, RESOURCE_UUID_OPT);
    return InvokeSsuIpc(UBSE_SSU, UBSE_IPC_SSU_DETACH_SPACE, request);
}

std::shared_ptr<UbseCliResultEcho> HandleDetachAggregated(const std::map<std::string, std::string>& params,
                                                          const std::string& type)
{
    auto devName = params.find(DEV_NAME_OPT);
    if (devName == params.end()) {
        return UbseCliRegModule::UbseCliStringPromptReply(type == STRATEGY_LINEAR ? ERR_LINEAR_DEV_NAME_REQUIRED :
                                                                                    ERR_STRIPED_DEV_NAME_REQUIRED);
    }
    if (!IsValidDevName(devName->second)) {
        return UbseCliRegModule::UbseCliStringPromptReply(ERR_INVALID_DEV_NAME);
    }

    if (type == STRATEGY_LINEAR) {
        UbseCliSsuDetachLinearReq request;
        request.name = params.at(NAME_OPT);
        request.hostNqn = GetOptionalValue(params, HOST_NQN_OPT);
        request.devName = devName->second;
        request.resourceUuid = GetOptionalValue(params, RESOURCE_UUID_OPT);
        return InvokeSsuIpc(UBSE_SSU, UBSE_IPC_SSU_DETACH_LINEAR_SPACE, request);
    }

    UbseCliSsuDetachStripedReq request;
    request.name = params.at(NAME_OPT);
    request.hostNqn = GetOptionalValue(params, HOST_NQN_OPT);
    request.devName = devName->second;
    request.resourceUuid = GetOptionalValue(params, RESOURCE_UUID_OPT);
    return InvokeSsuIpc(UBSE_SSU, UBSE_IPC_SSU_DETACH_STRIPED_SPACE, request);
}
} // namespace

// 解析 ubse.conf 内容,提取 [ubse.ssu] vm_mode(解析规则与守护进程 UbseConfigManager 对齐:
// 逐行 trim 后跳过空行与 ';'/'#' 注释行,识别 [section] 行与 key=value 行,同键后值覆盖先值)。
// 仅字面量 "true" 视为 VM 模式,"false" 或非法值按 host 模式处理(与 UbseConfModule::GetBoolConf 一致)。
bool ParseSsuVmModeConf(const std::string& confContent)
{
    std::istringstream stream(confContent);
    std::string line;
    bool inSsuSection = false;
    bool found = false;
    std::string vmModeValue;
    while (std::getline(stream, line)) {
        line = ubse::utils::Trim(line);
        if (line.empty() || line.front() == ';' || line.front() == '#') {
            continue;
        }
        if (line.front() == '[' && line.back() == ']' && line.size() >= 2) {
            inSsuSection = ubse::utils::Trim(line.substr(1, line.size() - 2)) == SSU_CONF_SECTION;
            continue;
        }
        const auto equalPos = line.find('=');
        if (equalPos == std::string::npos || equalPos == 0 || equalPos == line.size() - 1) {
            continue;
        }
        if (!inSsuSection || ubse::utils::Trim(line.substr(0, equalPos)) != SSU_CONF_VM_MODE_KEY) {
            continue;
        }
        vmModeValue = ubse::utils::Trim(line.substr(equalPos + 1));
        found = true;
    }
    return found && vmModeValue == SSU_CONF_VM_MODE_TRUE;
}

// 读取指定路径的 ubse.conf 并解析 vm_mode;文件不存在或不可读返回 false(回落 host 模式)
bool IsSsuVmModeConf(const std::string& confPath)
{
    std::ifstream confFile(confPath);
    if (!confFile.is_open()) {
        return false;
    }
    std::ostringstream buffer;
    buffer << confFile.rdbuf();
    return ParseSsuVmModeConf(buffer.str());
}

void UbseCliRegSsuModule::UbseCliSignUp()
{
    // VM 模式:仅注册 display/attach/detach 命令子集
    // 不注册 create/delete(盘由 openstack 分配)
    if (IsVmMode()) {
        this->cmd_.emplace_back(UbseCliDisplaySsu());
        this->cmd_.emplace_back(UbseCliAttachSsu());
        this->cmd_.emplace_back(UbseCliDetachSsu());
        return;
    }
    // host 模式:注册顺序即命令进入模块命令列表的顺序，框架据此生成补全与帮助。
    this->cmd_.emplace_back(UbseCliDisplaySsu());
    this->cmd_.emplace_back(UbseCliCreateSsu());
    this->cmd_.emplace_back(UbseCliDeleteSsu());
    this->cmd_.emplace_back(UbseCliAttachSsu());
    this->cmd_.emplace_back(UbseCliDetachSsu());
}

// display ssu：仅 -t 必填，按 alloc_summary / alloc_detail / connect_info 分流到不同子处理。
// -n 仅 alloc_detail 与 connect_info 需要:摘要路径显式拒绝 -n,详情/连接信息路径在子处理中校验。
// connect_info 为 VM 模式新增类型,host 模式下帮助文案不含该值,与命令集保持一致。
UbseCliCommandInfo UbseCliRegSsuModule::UbseCliDisplaySsu()
{
    // 帮助文案与 UbseCliDisplaySsuFunc 的类型校验保持同源：host 仅两类，VM 额外含 connect_info。
    const std::string typeHelp =
        std::string("SSU display type: allowed values are ") +
        (IsVmMode() ? "alloc_summary, alloc_detail or connect_info." : "alloc_summary or alloc_detail.");
    UbseCliRegBuilder builder;
    builder.UbseCliSetCommand("display")
        .UbseCliSetType("ssu")
        .UbseCliAddOption("t", TYPE_OPT, typeHelp)
        .UbseCliAddOption("n", NAME_OPT, "SSU allocation name.")
        .UbseCliSetFunc(UbseCliDisplaySsuFunc);
    return builder.UbseCliBuild();
}

// attach ssu：-n 必填；-t 为空、Linear、Striped 时进入不同 IPC op code，聚合参数按类型约束校验。
UbseCliCommandInfo UbseCliRegSsuModule::UbseCliAttachSsu()
{
    UbseCliRegBuilder builder;
    builder.UbseCliSetCommand("attach")
        .UbseCliSetType("ssu")
        .UbseCliAddOption("n", NAME_OPT, "SSU allocation name.")
        .UbseCliAddOption("q", HOST_NQN_OPT, "SSU host NQN.")
        .UbseCliAddOption("e", SRC_EID_OPT, "SSU source EID.")
        .UbseCliAddOption("t", TYPE_OPT,
                          "SSU attach type: explicitly set Linear or Striped; when omitted, performs the ordinary "
                          "Normal space operation.")
        .UbseCliAddOption("d", DEV_NAME_OPT, "SSU aggregated device name.")
        .UbseCliAddOption("l", LEVEL_OPT, "SSU RAID level: allowed values are raid0 or raid5.")
        .UbseCliAddOption("c", CHUNK_SIZE_OPT,
                          "SSU chunk size: allowed values are 4K, 16K, 32K, 64K, 128K, 256K or 512K.")
        .UbseCliSetFunc(UbseCliAttachSsuFunc);
    return builder.UbseCliBuild();
}

// detach ssu：仅注册卸载所需的选项；src_eid/level/chunk_size 由框架作为未注册参数拒绝。
// resource_uuid 可选：同名多份分配（脑裂合并遗留）时精确卸载其中一份，省略时按name解析（同名多份时拒绝）。
UbseCliCommandInfo UbseCliRegSsuModule::UbseCliDetachSsu()
{
    UbseCliRegBuilder builder;
    builder.UbseCliSetCommand("detach")
        .UbseCliSetType("ssu")
        .UbseCliAddOption("n", NAME_OPT, "SSU allocation name.")
        .UbseCliAddOption("q", HOST_NQN_OPT, "SSU host NQN.")
        .UbseCliAddOption("u", RESOURCE_UUID_OPT,
                          "SSU allocation resource uuid: detach only the space matching this uuid; "
                          "when omitted, the name must resolve to a single allocation.")
        .UbseCliAddOption("t", TYPE_OPT,
                          "SSU detach type: explicitly set Linear or Striped; when omitted, performs the ordinary "
                          "Normal space operation.")
        .UbseCliAddOption("d", DEV_NAME_OPT, "SSU aggregated device name.")
        .UbseCliSetFunc(UbseCliDetachSsuFunc);
    return builder.UbseCliBuild();
}

// create ssu：-n/-s 必填，其余选项可选并带缺省值；短选项字母与长选项一一映射，供 bash completion 使用。
UbseCliCommandInfo UbseCliRegSsuModule::UbseCliCreateSsu()
{
    UbseCliRegBuilder builder;
    builder.UbseCliSetCommand("create")
        .UbseCliSetType("ssu")
        .UbseCliAddOption("n", NAME_OPT, "SSU allocation name.")
        .UbseCliAddOption("s", SIZE_OPT, "SSU allocation size.")
        .UbseCliAddOption("l", LBA_OPT, "SSU LBA format: allowed values are 512B or 4K.")
        .UbseCliAddOption("m", NS_NUM_OPT, "SSU namespace count.")
        .UbseCliAddOption("r", STRATEGY_OPT,
                          "SSU allocation strategy: explicitly set Linear or Striped; if omitted, defaults to Normal.")
        .UbseCliSetFunc(UbseCliCreateSsuFunc);
    return builder.UbseCliBuild();
}

// delete ssu：分配名称必填；resource_uuid 可选（同 name 存在多份分配时精确清理其中一份），
// 省略时服务端删除该 name 下全部空间。
UbseCliCommandInfo UbseCliRegSsuModule::UbseCliDeleteSsu()
{
    UbseCliRegBuilder builder;
    builder.UbseCliSetCommand("delete")
        .UbseCliSetType("ssu")
        .UbseCliAddOption("n", NAME_OPT, "SSU allocation name.")
        .UbseCliAddOption("u", RESOURCE_UUID_OPT,
                          "SSU allocation resource uuid: free only the space matching this uuid; "
                          "when omitted, all spaces under the name are freed.")
        .UbseCliSetFunc(UbseCliDeleteSsuFunc);
    return builder.UbseCliBuild();
}

// display ssu 入口：先按 -t 分流，缺失或非法 -t 直接返回错误，不进入 IPC 路径；
// alloc_summary 不接受 -n，显式报错避免用户误以为 -n 生效。
// connect_info 为 VM 模式新增类型,host 模式下按非法类型拒绝,不进入 IPC。
std::shared_ptr<UbseCliResultEcho> UbseCliRegSsuModule::UbseCliDisplaySsuFunc(
    [[maybe_unused]] const std::map<std::string, std::string>& params)
{
    auto type = params.find(TYPE_OPT);
    if (type == params.end()) {
        return UbseCliStringPromptReply("ERROR: The option -t or --type is required.");
    }
    if (type->second == ALLOC_SUMMARY_TYPE) {
        if (params.find(NAME_OPT) != params.end()) {
            return UbseCliStringPromptReply(ERR_SUMMARY_REJECTS_NAME);
        }
        return DisplayAllocSummary();
    }
    if (type->second == ALLOC_DETAIL_TYPE) {
        return DisplayAllocDetail(params);
    }
    const bool vmMode = IsVmMode();
    if (type->second == CONNECT_INFO_TYPE) {
        if (!vmMode) {
            return UbseCliStringPromptReply(ERR_INVALID_DISPLAY_TYPE_HOST);
        }
        return DisplayConnectInfo(params);
    }
    return UbseCliStringPromptReply(vmMode ? ERR_INVALID_DISPLAY_TYPE_VM : ERR_INVALID_DISPLAY_TYPE_HOST);
}

// 摘要查询：空列表返回 INFO 提示而非空表，避免用户误判为故障。
std::shared_ptr<UbseCliResultEcho> UbseCliRegSsuModule::DisplayAllocSummary()
{
    return InvokeSsuIpc<UbseCliSsuAllocListRsp>(UBSE_SSU, UBSE_IPC_SSU_LIST_ALLOC_INFO,
                                                [](const UbseCliSsuAllocListRsp& response) {
                                                    if (response.allocations.empty()) {
                                                        return UbseCliRegModule::UbseCliStringPromptReply(INFO_EMPTY);
                                                    }
                                                    return BuildSummaryTable(response);
                                                });
}

// 详情查询：name 必填且需通过格式校验后再序列化发起 IPC，避免非法 name 打到服务端。
std::shared_ptr<UbseCliResultEcho> UbseCliRegSsuModule::DisplayAllocDetail(
    const std::map<std::string, std::string>& params)
{
    auto name = params.find(NAME_OPT);
    if (name == params.end()) {
        return UbseCliStringPromptReply(ERR_NAME_REQUIRED);
    }
    if (!IsValidName(name->second)) {
        return UbseCliStringPromptReply(ERR_INVALID_NAME);
    }

    UbseCliSsuAllocDetailReq request;
    request.name = name->second;
    // 服务端对同名多 resourceUuid（脑裂合并遗留）按列表应答，响应须按列表格式解包
    return InvokeSsuIpc<UbseCliSsuAllocDetailReq, UbseCliSsuAllocListRsp>(UBSE_SSU, UBSE_IPC_SSU_GET_ALLOC_INFO_BY_NAME,
                                                                          request, BuildDetailListOutput);
}

// 连接信息查询:VM 模式新增,查询已直通 namespace 的连接参数(nqn/eid/connection id 等)。
// name 必填,通过 UBSE_IPC_SSU_GET_CONNECT_INFO 调用 VM 侧 UbseSsuServiceImp::GetConnectInfo(走本地缓存)。
std::shared_ptr<UbseCliResultEcho> UbseCliRegSsuModule::DisplayConnectInfo(
    const std::map<std::string, std::string>& params)
{
    auto name = params.find(NAME_OPT);
    if (name == params.end()) {
        return UbseCliStringPromptReply(ERR_NAME_REQUIRED);
    }
    if (!IsValidName(name->second)) {
        return UbseCliStringPromptReply(ERR_INVALID_NAME);
    }

    UbseCliSsuConnectInfoReq request;
    request.name = name->second;
    return InvokeSsuIpc<UbseCliSsuConnectInfoReq, UbseCliSsuConnectInfoRsp>(UBSE_SSU, UBSE_IPC_SSU_GET_CONNECT_INFO,
                                                                            request, BuildConnectInfoOutput);
}

// create ssu 入口：按"必填校验 → 格式校验 → 序列化 → IPC → 回显"顺序推进，
// 任一校验失败即固定错误信息提前返回，不进入 IPC。可选参数缺省时沿用 request 的默认成员值。
std::shared_ptr<UbseCliResultEcho> UbseCliRegSsuModule::UbseCliCreateSsuFunc(
    [[maybe_unused]] const std::map<std::string, std::string>& params)
{
    auto name = params.find(NAME_OPT);
    if (name == params.end()) {
        return UbseCliStringPromptReply(ERR_NAME_REQUIRED);
    }
    if (!IsValidName(name->second)) {
        return UbseCliStringPromptReply(ERR_INVALID_NAME);
    }

    auto size = params.find(SIZE_OPT);
    if (size == params.end()) {
        return UbseCliStringPromptReply(ERR_SIZE_REQUIRED);
    }

    UbseCliSsuAllocCreateReq request;
    request.name = name->second;
    if (!ParseSize(size->second, request.nsSize)) {
        return UbseCliStringPromptReply(ERR_INVALID_SIZE);
    }
    // 可选参数仅在用户传入时校验并覆盖默认值；find 命中后短路调用对应 Parse*，失败即返回。
    if (auto nsNum = params.find(NS_NUM_OPT); nsNum != params.end() && !ParseNsNum(nsNum->second, request.nsNum)) {
        return UbseCliStringPromptReply(InvalidNsNumError());
    }
    if (auto lba = params.find(LBA_OPT); lba != params.end() && !ParseLba(lba->second, request.lbaFormat)) {
        return UbseCliStringPromptReply(ERR_INVALID_LBA);
    }
    if (auto strategy = params.find(STRATEGY_OPT);
        strategy != params.end() && !ParseStrategy(strategy->second, request.strategy)) {
        return UbseCliStringPromptReply(ERR_INVALID_STRATEGY);
    }
    if (request.strategy == UbseSsuAllocStrategy::STRIPED && request.nsNum < 2) {
        return UbseCliStringPromptReply(ERR_STRIPED_NS_NUM_REQUIRED);
    }
    return InvokeSsuIpc<UbseCliSsuAllocCreateReq, UbseCliSsuAllocResult>(UBSE_SSU, UBSE_IPC_SSU_ALLOC_SPACE, request,
                                                                         BuildDetailOutput);
}

// delete ssu 入口：复用分配名称校验，resource_uuid 可选（同 name 存在多份分配时精确清理其中一份），
// 空串=删 name 下全部；序列化后调用无响应体的释放 IPC。
std::shared_ptr<UbseCliResultEcho> UbseCliRegSsuModule::UbseCliDeleteSsuFunc(
    [[maybe_unused]] const std::map<std::string, std::string>& params)
{
    auto name = params.find(NAME_OPT);
    if (name == params.end()) {
        return UbseCliStringPromptReply(ERR_NAME_REQUIRED);
    }
    if (!IsValidName(name->second)) {
        return UbseCliStringPromptReply(ERR_INVALID_NAME);
    }
    auto resourceUuid = params.find(RESOURCE_UUID_OPT);
    if (resourceUuid != params.end() && !IsValidResourceUuid(resourceUuid->second)) {
        return UbseCliStringPromptReply(ERR_INVALID_RESOURCE_UUID);
    }

    UbseCliSsuFreeSpaceReq request;
    request.name = name->second;
    request.resourceUuid = GetOptionalValue(params, RESOURCE_UUID_OPT);
    return InvokeSsuIpc(UBSE_SSU, UBSE_IPC_SSU_FREE_SPACE, request);
}

// attach ssu 入口：通用参数先校验，随后按省略/Linear/Striped 的 --type 选择请求和响应。
std::shared_ptr<UbseCliResultEcho> UbseCliRegSsuModule::UbseCliAttachSsuFunc(
    [[maybe_unused]] const std::map<std::string, std::string>& params)
{
    auto name = params.find(NAME_OPT);
    if (name == params.end()) {
        return UbseCliStringPromptReply(ERR_NAME_REQUIRED);
    }
    if (!IsValidName(name->second)) {
        return UbseCliStringPromptReply(ERR_INVALID_NAME);
    }
    if (!IsValidLengthIfPresent(params, HOST_NQN_OPT, SSU_CLI_MAX_HOST_NQN_LENGTH)) {
        return UbseCliStringPromptReply(ERR_INVALID_HOST_NQN);
    }
    if (!IsValidLengthIfPresent(params, SRC_EID_OPT, SSU_CLI_MAX_SRC_EID_LENGTH)) {
        return UbseCliStringPromptReply(ERR_INVALID_SRC_EID);
    }

    auto type = params.find(TYPE_OPT);
    if (type == params.end()) {
        return HandleAttachSpace(params);
    }
    if (type->second == STRATEGY_LINEAR) {
        return HandleAttachLinear(params);
    }
    if (type->second == STRATEGY_STRIPED) {
        return HandleAttachStriped(params);
    }
    return UbseCliStringPromptReply(ERR_INVALID_ATTACH_TYPE);
}

// detach ssu 入口：通用字段先校验，再按省略/Linear/Striped 的 --type 选择请求布局和 op code。
std::shared_ptr<UbseCliResultEcho> UbseCliRegSsuModule::UbseCliDetachSsuFunc(
    [[maybe_unused]] const std::map<std::string, std::string>& params)
{
    auto name = params.find(NAME_OPT);
    if (name == params.end()) {
        return UbseCliStringPromptReply(ERR_NAME_REQUIRED);
    }
    if (!IsValidName(name->second)) {
        return UbseCliStringPromptReply(ERR_INVALID_NAME);
    }
    if (!IsValidLengthIfPresent(params, HOST_NQN_OPT, SSU_CLI_MAX_HOST_NQN_LENGTH)) {
        return UbseCliStringPromptReply(ERR_INVALID_HOST_NQN);
    }
    auto resourceUuid = params.find(RESOURCE_UUID_OPT);
    if (resourceUuid != params.end() && !IsValidResourceUuid(resourceUuid->second)) {
        return UbseCliStringPromptReply(ERR_INVALID_RESOURCE_UUID);
    }

    auto type = params.find(TYPE_OPT);
    if (type == params.end()) {
        return HandleDetachSpace(params);
    }
    if (type->second != STRATEGY_LINEAR && type->second != STRATEGY_STRIPED) {
        return UbseCliStringPromptReply(ERR_INVALID_ATTACH_TYPE);
    }

    return HandleDetachAggregated(params, type->second);
}

namespace {
std::shared_ptr<UbseCliResultEcho> BuildDetailOutput(const UbseCliSsuAllocResult& response)
{
    if (response.nameSpaceList.empty()) {
        return UbseCliRegModule::UbseCliStringPromptReply(INFO_EMPTY);
    }
    return BuildDetailTable(response);
}

// alloc_detail 展示：服务端 GetAllocInfoByName 按列表应答（count + N×AllocResult），
// 同名多 resourceUuid（脑裂合并遗留）时逐条渲染详情表。
// 空列表、或唯一分配无命名空间时提示无数据（与旧单结果格式行为一致）。
std::shared_ptr<UbseCliResultEcho> BuildDetailListOutput(const UbseCliSsuAllocListRsp& response)
{
    if (response.allocations.empty() ||
        (response.allocations.size() == 1 && response.allocations.front().nameSpaceList.empty())) {
        return UbseCliRegModule::UbseCliStringPromptReply(INFO_EMPTY);
    }
    if (response.allocations.size() == 1) {
        return BuildDetailTable(response.allocations.front());
    }
    UbseCliResBuilder builder(UBSE_CLI_NUM_7, UBSE_CLI_NUM_8 * UBSE_CLI_NUM_10);
    for (const auto& allocation : response.allocations) {
        AppendDetailTable(builder, allocation);
    }
    return UbseCliRegModule::UbseCliVariableCelReply(builder.UbseCliVariableCellBuild());
}

// 摘要表：4 列（name/size/strategy/resource_uuid），列宽按 UBSE_CLI_NUM_8*10 固定，与 ubse_cli_ssu.md 示例输出对齐。
// resource_uuid 用于区分同名多份分配（脑裂合并遗留），可作为 detach/free -u 的入参。
// size 由每个分配下 nameSpaceList[*].nsSize 求和得出，并直接展示原始字节值。
std::shared_ptr<UbseCliResultEcho> BuildSummaryTable(const UbseCliSsuAllocListRsp& response)
{
    UbseCliResBuilder builder(UBSE_CLI_NUM_4, UBSE_CLI_NUM_8 * UBSE_CLI_NUM_10);
    size_t row = builder.UbseCliAddRow();
    builder.UbseCliAddlineSeparate(row);
    builder.UbseCliSetCellData(row, UBSE_CLI_NUM_1, "name");
    builder.UbseCliSetCellData(row, UBSE_CLI_NUM_2, "size");
    builder.UbseCliSetCellData(row, UBSE_CLI_NUM_3, "strategy");
    builder.UbseCliSetCellData(row, UBSE_CLI_NUM_4, "resource_uuid");
    builder.UbseCliAddBottomlineSeparate();
    for (const auto& allocation : response.allocations) {
        row = builder.UbseCliAddRow();
        builder.UbseCliSetCellData(row, UBSE_CLI_NUM_1, allocation.name);
        builder.UbseCliSetCellData(row, UBSE_CLI_NUM_2, std::to_string(SumNameSpaceSize(allocation)));
        builder.UbseCliSetCellData(row, UBSE_CLI_NUM_3, StrategyToString(allocation.strategy));
        builder.UbseCliSetCellData(row, UBSE_CLI_NUM_4, allocation.resourceUuid);
    }
    builder.UbseCliAddBottomlineSeparate();
    return UbseCliRegModule::UbseCliVariableCelReply(builder.UbseCliVariableCellBuild());
}

// 详情表：7 列命名空间信息 + 表头合并行（Name/ResourceUuid/Strategy），列顺序与 ubse_cli_ssu.md 输出信息说明一致；
// 向builder追加一张详情表：标题合并行（Name/ResourceUuid/Strategy）+ 7列表头 + ns数据行。
// alloc/create 两类命令共用此布局。字段对齐服务层 UbseSsuNameSpaceInfo，不再展示 using_type 与 SrcNqnList。
// ns_size 直接展示应答中的原始字节值，不做 GiB 换算或取整。
void AppendDetailTable(UbseCliResBuilder& builder, const UbseCliSsuAllocResult& response)
{
    std::map<size_t, std::string> title{{UBSE_CLI_NUM_7, "Name: " + response.name +
                                                             "  ResourceUuid:" + response.resourceUuid +
                                                             "  Strategy:" + StrategyToString(response.strategy)}};
    builder.UbseCliAddlineSeparate(UBSE_CLI_NUM_1);
    builder.UbseCliAddMergeRow(title);
    builder.UbseCliAddBottomlineSeparate();

    size_t row = builder.UbseCliAddRow();
    builder.UbseCliSetCellData(row, UBSE_CLI_NUM_1, "ns_uuid");
    builder.UbseCliSetCellData(row, UBSE_CLI_NUM_2, "tgt_eid");
    builder.UbseCliSetCellData(row, UBSE_CLI_NUM_3, "tgt_nqn");
    builder.UbseCliSetCellData(row, UBSE_CLI_NUM_4, "namespace_id");
    builder.UbseCliSetCellData(row, UBSE_CLI_NUM_5, "ns_dev_path");
    builder.UbseCliSetCellData(row, UBSE_CLI_NUM_6, "ns_size");
    builder.UbseCliSetCellData(row, UBSE_CLI_NUM_7, "lba_format");
    builder.UbseCliAddBottomlineSeparate();

    for (const auto& nameSpace : response.nameSpaceList) {
        row = builder.UbseCliAddRow();
        builder.UbseCliSetCellData(row, UBSE_CLI_NUM_1, nameSpace.nsUuid);
        builder.UbseCliSetCellData(row, UBSE_CLI_NUM_2, nameSpace.tgtEid);
        builder.UbseCliSetCellData(row, UBSE_CLI_NUM_3, nameSpace.tgtNqn);
        builder.UbseCliSetCellData(row, UBSE_CLI_NUM_4, std::to_string(nameSpace.namespaceId));
        builder.UbseCliSetCellData(row, UBSE_CLI_NUM_5, nameSpace.nsDevPath);
        builder.UbseCliSetCellData(row, UBSE_CLI_NUM_6, std::to_string(nameSpace.nsSize));
        builder.UbseCliSetCellData(row, UBSE_CLI_NUM_7, LbaToString(nameSpace.lbaFormat));
    }
    builder.UbseCliAddBottomlineSeparate();
}

std::shared_ptr<UbseCliResultEcho> BuildDetailTable(const UbseCliSsuAllocResult& response)
{
    UbseCliResBuilder builder(UBSE_CLI_NUM_7, UBSE_CLI_NUM_8 * UBSE_CLI_NUM_10);
    AppendDetailTable(builder, response);
    return UbseCliRegModule::UbseCliVariableCelReply(builder.UbseCliVariableCellBuild());
}

// 连接信息表：6 列（src_eid/tgt_eid/tgt_nqn/host_nqn/ns_uuid/ns_id），列宽与摘要/详情表一致；
// 字段对齐服务层 UbseSsuConnectInfo，由 display ssu -t connect_info 使用。
std::shared_ptr<UbseCliResultEcho> BuildConnectInfoOutput(const UbseCliSsuConnectInfoRsp& response)
{
    if (response.connectInfoList.empty()) {
        return UbseCliRegModule::UbseCliStringPromptReply(INFO_EMPTY_CONNECT);
    }
    UbseCliResBuilder builder(UBSE_CLI_NUM_6, UBSE_CLI_NUM_8 * UBSE_CLI_NUM_10);
    size_t row = builder.UbseCliAddRow();
    builder.UbseCliAddlineSeparate(row);
    builder.UbseCliSetCellData(row, UBSE_CLI_NUM_1, "src_eid");
    builder.UbseCliSetCellData(row, UBSE_CLI_NUM_2, "tgt_eid");
    builder.UbseCliSetCellData(row, UBSE_CLI_NUM_3, "tgt_nqn");
    builder.UbseCliSetCellData(row, UBSE_CLI_NUM_4, "host_nqn");
    builder.UbseCliSetCellData(row, UBSE_CLI_NUM_5, "ns_uuid");
    builder.UbseCliSetCellData(row, UBSE_CLI_NUM_6, "ns_id");
    builder.UbseCliAddBottomlineSeparate();

    for (const auto& info : response.connectInfoList) {
        row = builder.UbseCliAddRow();
        builder.UbseCliSetCellData(row, UBSE_CLI_NUM_1, info.srcEid);
        builder.UbseCliSetCellData(row, UBSE_CLI_NUM_2, info.tgtEid);
        builder.UbseCliSetCellData(row, UBSE_CLI_NUM_3, info.tgtNqn);
        builder.UbseCliSetCellData(row, UBSE_CLI_NUM_4, info.hostNqn);
        builder.UbseCliSetCellData(row, UBSE_CLI_NUM_5, info.nsUuid);
        builder.UbseCliSetCellData(row, UBSE_CLI_NUM_6, std::to_string(info.nsId));
    }
    builder.UbseCliAddBottomlineSeparate();
    return UbseCliRegModule::UbseCliVariableCelReply(builder.UbseCliVariableCellBuild());
}

// name 格式契约：[1, SSU_CLI_MAX_NAME_LENGTH] 字符，仅字母/数字/./:/-/_；unsigned char 转型避免 char 为负时 isalnum 未定义行为。
bool IsValidName(const std::string& name)
{
    if (name.empty() || name.size() > SSU_CLI_MAX_NAME_LENGTH) {
        return false;
    }
    for (unsigned char ch : name) {
        if (std::isalnum(ch) || ch == '.' || ch == ':' || ch == '-' || ch == '_') {
            continue;
        }
        return false;
    }
    return true;
}

// size 解析：仅接受大写 G 后缀的正整数字符串；先逐字符判数字防 stoull 隐式截断，
// 再绑定 SSU_CLI_MIN_SIZE_BYTES 下限与 SSU_CLI_BYTES_PER_GIB 溢出上限，二者均失败才拒绝。
bool ParseSize(const std::string& value, uint64_t& sizeBytes)
{
    if (value.size() < SSU_CLI_MIN_SIZE_ARG_LENGTH || value.back() != 'G') {
        return false;
    }
    const std::string number = value.substr(0, value.size() - 1);
    if (number.empty()) {
        return false;
    }
    for (unsigned char ch : number) {
        if (!std::isdigit(ch)) {
            return false;
        }
    }
    try {
        const uint64_t gib = std::stoull(number);
        // 先判溢出上界再乘，避免无符号回绕干扰静态分析/sanitizer；gib == 0 由下限兜底拒绝
        if (gib > std::numeric_limits<uint64_t>::max() / SSU_CLI_BYTES_PER_GIB) {
            return false;
        }
        const uint64_t bytes = gib * SSU_CLI_BYTES_PER_GIB;
        if (bytes < SSU_CLI_MIN_SIZE_BYTES) {
            return false;
        }
        sizeBytes = bytes;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// ns_num 解析：仅正整数字符串，区间 [SSU_CLI_DEFAULT_NS_NUM, SSU_CLI_MAX_NS_NUM]，
// 逐字符判数字后再 stoull，超大输入由区间判定拒绝而非依赖异常。
bool ParseNsNum(const std::string& value, uint32_t& nsNum)
{
    if (value.empty()) {
        return false;
    }
    for (unsigned char ch : value) {
        if (!std::isdigit(ch)) {
            return false;
        }
    }
    try {
        uint64_t parsed = std::stoull(value);
        if (parsed < SSU_CLI_DEFAULT_NS_NUM || parsed > SSU_CLI_MAX_NS_NUM) {
            return false;
        }
        nsNum = static_cast<uint32_t>(parsed);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// 以下 Parse* 为字符串 → 枚举的精确匹配，仅接受规范字面量（与 *ToString 共用常量），
// 拒绝大小写变体与旧拼写，保证输入输出往返一致。
bool ParseLba(const std::string& value, UbseSsuLBAFormat& lbaFormat)
{
    if (value == LBA_512B) {
        lbaFormat = UbseSsuLBAFormat::LBA_FORMAT_512;
        return true;
    }
    if (value == LBA_4K) {
        lbaFormat = UbseSsuLBAFormat::LBA_FORMAT_4K;
        return true;
    }
    return false;
}

bool ParseStrategy(const std::string& value, UbseSsuAllocStrategy& strategy)
{
    if (value == STRATEGY_LINEAR) {
        strategy = UbseSsuAllocStrategy::LINEAR;
        return true;
    }
    if (value == STRATEGY_STRIPED) {
        strategy = UbseSsuAllocStrategy::STRIPED;
        return true;
    }
    return false;
}

bool IsValidLengthIfPresent(const std::map<std::string, std::string>& params, const std::string& key,
                            uint32_t maxLength)
{
    auto item = params.find(key);
    if (item == params.end()) {
        return true;
    }
    return !item->second.empty() && item->second.size() <= static_cast<size_t>(maxLength);
}

bool IsValidDevName(const std::string& devName)
{
    if (devName.empty() || devName.size() > SSU_CLI_MAX_DEV_NAME_LENGTH) {
        return false;
    }
    for (unsigned char ch : devName) {
        if (std::isalnum(ch) || ch == '_' || ch == '-' || ch == '.') {
            continue;
        }
        return false;
    }
    return true;
}

// resource_uuid 与服务端 GenerateUuid 输出格式对齐：仅允许小写十六进制与连字符
bool IsValidResourceUuid(const std::string& resourceUuid)
{
    if (resourceUuid.empty() || resourceUuid.size() > SSU_CLI_MAX_UUID_LENGTH) {
        return false;
    }
    for (char ch : resourceUuid) {
        if ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || ch == '-') {
            continue;
        }
        return false;
    }
    return true;
}

bool ParseLevel(const std::string& value, UbseSsuAggregationRaidLevel& level)
{
    if (value == RAID0) {
        level = UbseSsuAggregationRaidLevel::RAID0;
        return true;
    }
    if (value == RAID5) {
        level = UbseSsuAggregationRaidLevel::RAID5;
        return true;
    }
    return false;
}

bool ParseChunkSize(const std::string& value, UbseSsuChunkSize& chunkSize)
{
    if (value == CHUNK_SIZE_4K) {
        chunkSize = UbseSsuChunkSize::CHUNK_SIZE_4K;
        return true;
    }
    if (value == CHUNK_SIZE_16K) {
        chunkSize = UbseSsuChunkSize::CHUNK_SIZE_16K;
        return true;
    }
    if (value == CHUNK_SIZE_32K) {
        chunkSize = UbseSsuChunkSize::CHUNK_SIZE_32K;
        return true;
    }
    if (value == CHUNK_SIZE_64K) {
        chunkSize = UbseSsuChunkSize::CHUNK_SIZE_64K;
        return true;
    }
    if (value == CHUNK_SIZE_128K) {
        chunkSize = UbseSsuChunkSize::CHUNK_SIZE_128K;
        return true;
    }
    if (value == CHUNK_SIZE_256K) {
        chunkSize = UbseSsuChunkSize::CHUNK_SIZE_256K;
        return true;
    }
    if (value == CHUNK_SIZE_512K) {
        chunkSize = UbseSsuChunkSize::CHUNK_SIZE_512K;
        return true;
    }
    return false;
}

std::string GetOptionalValue(const std::map<std::string, std::string>& params, const std::string& key)
{
    // 区分“未传入”与必填参数：attach 的 host_nqn/src_eid 未传入时以空字符串上线。
    auto item = params.find(key);
    return item == params.end() ? std::string() : item->second;
}

std::string JoinNsDevPaths(const std::vector<std::string>& paths)
{
    std::string output;
    for (const auto& path : paths) {
        if (!output.empty()) {
            output += ',';
        }
        output += path;
    }
    return output;
}

std::string FormatAttachOutput(const UbseCliSsuAttachSpaceRsp& response)
{
    return "ns_dev_paths: " + JoinNsDevPaths(response.nsDevPaths);
}

std::string FormatAttachOutput(const UbseCliSsuAttachAggregatedRsp& response)
{
    return "ns_dev_paths: " + JoinNsDevPaths(response.nsDevPaths) + "\ndev_path: " + response.devPath;
}

} // namespace
} // namespace ubse::cli::reg
