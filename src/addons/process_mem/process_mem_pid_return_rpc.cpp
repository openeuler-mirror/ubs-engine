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

#include "process_mem_pid_bridge.h"

#include <cstdint>
#include <new>
#include <string>

#include "ubse_com_base.h"
#include "ubse_com_module.h"
#include "ubse_com_op_code.h"
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_logger.h"

namespace process_mem::pid::bridge {
UBSE_DEFINE_THIS_MODULE("process_mem");
// 将归还处理结果回填 RPC 响应体(与 node_controller 的 WriteSyncResp 方式一致), 回包不能为空
ubse::common::def::UbseResult WriteReturnAck(const ubse::message::UbseBaseMessagePtr& rsp, UbseByteBuffer& respData)
{
    auto respPtr = ubse::message::UbseBaseMessage::DeConvert<ubse::com::UbseComBaseBufferMessage>(rsp);
    if (respPtr.Get() == nullptr) {
        UBSE_LOG_ERROR << "ProcessMemReturnRequest: deconvert response failed";
        if (respData.freeFunc != nullptr) {
            respData.freeFunc(respData.data);
        }
        return UBSE_ERROR_NULLPTR;
    }
    if (respData.data == nullptr || respData.len == 0) {
        std::string tmpData = ubse::com::UbseReplyResultToString(ubse::com::UbseReplyResult::ERR_NO_REPLY);
        respPtr->SetInputRawData(reinterpret_cast<uint8_t*>(tmpData.data()),
                                 static_cast<uint32_t>(tmpData.size())); // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
    } else {
        respPtr->SetInputRawData(respData.data, static_cast<uint32_t>(respData.len));
    }
    respPtr->Deserialize();
    if (respData.freeFunc != nullptr) {
        respData.freeFunc(respData.data);
    }
    return UBSE_OK;
}

// 归还请求处理器: 类式注册以便在 Handle 中经 ctx->GetDstId() 获取发送方节点Id(TLS场景由证书绑定,
// 通信层按对端 channel 解析), 供中继/目标侧校验; 语义与 node_controller 的 SYNC/FULL 处理器一致
class ProcessMemReturnMessageHandler : public ubse::com::UbseComBaseMessageHandler {
public:
    ubse::common::def::UbseResult Handle(const ubse::message::UbseBaseMessagePtr& req,
                                         const ubse::message::UbseBaseMessagePtr& rsp,
                                         ubse::com::UbseComBaseMessageHandlerCtxPtr ctx) override
    {
        if (ctx == nullptr) {
            UBSE_LOG_ERROR << "ProcessMemReturnRequest: null handler ctx";
            return UBSE_ERROR_NULLPTR;
        }
        auto reqPtr = ubse::message::UbseBaseMessage::DeConvert<ubse::com::UbseComBaseBufferMessage>(req);
        if (reqPtr.Get() == nullptr) {
            UBSE_LOG_ERROR << "ProcessMemReturnRequest: deconvert request failed";
            return UBSE_ERROR_NULLPTR;
        }
        UbseByteBuffer reqData{reqPtr->GetData(), reqPtr->GetDataLen(), nullptr};
        UbseByteBuffer respData{};
        ProcessMemPidBridge::ProcessMemReturnRequestHandler(reqData, respData, ctx->GetDstId());
        return WriteReturnAck(rsp, respData);
    }

    uint16_t GetOpCode() override
    {
        return static_cast<uint16_t>(ubse::com::UbseMemFaultOpCode::UBSE_PROCESS_MEM_RETURN_REQUEST);
    }

    uint16_t GetModuleCode() override
    {
        return static_cast<uint16_t>(ubse::com::UbseModuleCode::UBSE_MEM_FAULT);
    }
};

uint32_t ProcessMemPidBridge::RegisterProcessMemReturnRpc()
{
    // 归还请求采用类式注册: Handle 中经 ctx->GetDstId() 获取发送方节点Id(TLS证书绑定)供校验,
    // 功能性 UbseRegRpcService 会丢弃 ctx, 无法获得发送方身份
    auto comModule = ubse::context::UbseContext::GetInstance().GetModule<ubse::com::UbseComModule>();
    if (comModule == nullptr) {
        UBSE_LOG_ERROR << "get com module failed";
        return UBSE_ERROR_NULLPTR;
    }
    ubse::com::UbseComBaseMessageHandlerPtr returnHandler = new (std::nothrow) ProcessMemReturnMessageHandler();
    if (returnHandler == nullptr) {
        UBSE_LOG_ERROR << "new process mem return handler failed";
        return UBSE_ERROR_NULLPTR;
    }
    auto rpcRet = comModule->RegRpcService<ubse::com::UbseComBaseBufferMessage, ubse::com::UbseComBaseBufferMessage>(
        returnHandler);
    if (rpcRet != UBSE_OK) {
        UBSE_LOG_ERROR << "Register ProcessMemReturnRequest RPC handler failed, " << ubse::log::FormatRetCode(rpcRet);
        return rpcRet;
    }
    return UBSE_OK;
}
} // namespace process_mem::pid::bridge
