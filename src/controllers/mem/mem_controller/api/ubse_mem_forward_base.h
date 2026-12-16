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

#ifndef UBSE_MEM_FORWARD_BASE_H
#define UBSE_MEM_FORWARD_BASE_H

#include <chrono>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "ubse_com_module.h"
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_controller_helper.h"
#include "../ubse_mem_rpc_processor.h"

namespace ubse::mem::controller {

using ubse::com::SendParam;
using ubse::com::UbseComModule;
using ubse::com::UbseModuleCode;
using ubse::context::UbseContext;
using ubse::log::FormatRetCode;
using ubse::utils::Ref;

// 定点发送：目标节点已知，固定次数重试。
template <typename TSimpo, typename TPayload, typename TSetter>
UbseResult SendWithRetry(const std::string& remoteNodeId, uint16_t opCode, const TPayload& payload, TSetter&& setter,
                         const std::string& logTag = {})
{
    auto comModule = UbseContext::GetInstance().GetModule<UbseComModule>();
    if (comModule == nullptr) {
        UBSE_LOGGER_ERROR("ubse", 0) << "Failed to get comModule, tag=" << logTag;
        return UBSE_ERROR_NULLPTR;
    }
    SendParam sendParam(remoteNodeId, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW), opCode);
    Ref<TSimpo> ptr = new (std::nothrow) TSimpo();
    if (ptr == nullptr) {
        UBSE_LOGGER_ERROR("ubse", 0) << "Failed to new simpo, tag=" << logTag;
        return UBSE_ERROR_NULLPTR;
    }
    std::forward<TSetter>(setter)(ptr.Get(), payload);
    UbseMemCallbackMessagePtr callbackRsp = new (std::nothrow) UbseMemCallbackMessage();
    if (callbackRsp == nullptr) {
        UBSE_LOGGER_ERROR("ubse", 0) << "Failed to new response, tag=" << logTag;
        return UBSE_ERROR_NULLPTR;
    }
    auto rspPtr = UbseBaseMessage::Convert<UbseMemCallbackMessage>(callbackRsp);
    UbseResult ret = UBSE_ERROR;
    for (uint32_t i = 0; i < SEND_RETRY_TIMES; i++) {
        callbackRsp->data.clear();
        ret = comModule->RpcSend(sendParam, ptr, rspPtr);
        if (ret == UBSE_OK && callbackRsp->data == SYNC_SUCCESS) {
            UBSE_LOGGER_INFO("ubse", 0) << "Success to send " << logTag << ", remoteNodeId=" << sendParam.GetRemoteId();
            return UBSE_OK;
        }
        if (ret == UBSE_OK) {
            UBSE_LOGGER_ERROR("ubse", 0) << "Rejected " << logTag << ", remoteNodeId=" << sendParam.GetRemoteId()
                                         << ", respData=" << callbackRsp->data;
            ret = UBSE_ERROR;
        } else {
            UBSE_LOGGER_ERROR("ubse", 0) << "Failed to send " << logTag << ", " << FormatRetCode(ret);
        }
        if (i + 1 < SEND_RETRY_TIMES) {
            std::this_thread::sleep_for(std::chrono::seconds(SEND_RETRY_DURATION));
        }
    }
    return ret;
}

// 级联主向全局主转发：先解析目标节点，再复用定点发送与重试策略。
// Keep the trailing flag for existing callers. SendWithRetry already logs each failure.
template <typename TSimpo, typename TPayload, typename TSetter>
UbseResult SendToGlobalMasterWithRetry(uint16_t opCode, const TPayload& payload, TSetter&& setter,
                                       const std::string& logTag, bool /*logSendFailure*/ = false)
{
    std::string globalMasterNodeId;
    if (auto ret = UbseGetGlobalMasterNodeId(globalMasterNodeId); ret != UBSE_OK) {
        return ret;
    }
    return SendWithRetry<TSimpo, TPayload>(globalMasterNodeId, opCode, payload, std::forward<TSetter>(setter), logTag);
}

template <typename TSimpo, typename TPayload, typename TSetter>
UbseResult SendToCascadeMasterWithRetry(const std::string& agentNodeId, uint16_t opCode, const TPayload& payload,
                                        TSetter&& setter, const std::string& logTag, const char* nodeKind = "agent")
{
    std::string cascadeMasterNodeId;
    if (auto ret = UbseGetCascadeMasterNodeIdByAgentNodeId(agentNodeId, cascadeMasterNodeId); ret != UBSE_OK) {
        UBSE_LOGGER_ERROR("ubse", 0) << "Failed to get cascade master for "
                                     << (nodeKind != nullptr ? nodeKind : "agent") << " node=" << agentNodeId << ", "
                                     << FormatRetCode(ret);
        return ret;
    }
    return SendWithRetry<TSimpo, TPayload>(cascadeMasterNodeId, opCode, payload, std::forward<TSetter>(setter), logTag);
}

template <typename TReq>
std::string BuildReqLogTag(const std::string& action, const TReq& req)
{
    constexpr std::string_view nameTag = ", name=";
    constexpr std::string_view nodeTag = ", requestNodeId=";
    constexpr std::string_view idTag = ", requestId=";
    const auto requestId = std::to_string(req.requestId);
    std::string tag;
    tag.reserve(action.size() + nameTag.size() + req.name.size() + nodeTag.size() + req.requestNodeId.size() +
                idTag.size() + requestId.size());
    tag.append(action).append(nameTag).append(req.name);
    tag.append(nodeTag).append(req.requestNodeId);
    tag.append(idTag).append(requestId);
    return tag;
}

template <typename TObj>
std::string BuildLogTag(const std::string& action, const TObj& obj)
{
    return BuildReqLogTag(action, obj.req);
}

} // namespace ubse::mem::controller

#endif // UBSE_MEM_FORWARD_BASE_H
