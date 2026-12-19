// Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.

#include "ubse_mem_rpc_processor.h"

#include <memory>
#include <string>
#include <utility>

#include "ubse_api_server_module.h"
#include "ubse_election.h"
#include "ubse_mem_async_processor.h"
#include "ubse_mem_buffer_convert.h"
#include "ubse_mem_controller_api.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_controller_query_api.h"
#include "ubse_str_util.h"
#include "api/ubse_mem_controller_helper.h"
#include "message/ubse_mem_operation_resp_forward_simpo.h"
#include "message/ubse_mem_operation_resp_simpo.h"
#include "message/ubse_mem_simpo_types.h"
#include "trace_context.h"
#include "ubse_mem_obj_call_back.hpp"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");
using namespace ubse::com;
using namespace ubse::election;
using namespace ubse::mem::controller::message;
using namespace ubse::context;
using namespace api::server;
using namespace ubse::mem::util;
using namespace ubse::mem::serial;

UbseMemCallbackMessage::UbseMemCallbackMessage() {}

UbseMemCallbackMessage::UbseMemCallbackMessage(std::string dataRaw) : data(dataRaw) {}

UbseResult UbseMemCallbackMessage::Serialize()
{
    mOutputRawDataSize = data.size();
    mOutputRawData = std::make_unique<uint8_t[]>(mOutputRawDataSize);
    if (mOutputRawDataSize == 0) {
        return UBSE_OK;
    }
    if (auto ret = memcpy_s(mOutputRawData.get(), mOutputRawDataSize, data.data(), mOutputRawDataSize); ret != 0) {
        UBSE_LOG_ERROR << "Serialize failed with memcpy_s ret=" << ret;
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

UbseResult UbseMemCallbackMessage::Deserialize()
{
    data.clear();
    const uint8_t* inputBuffer = mInputRawData.get();
    if (inputBuffer == nullptr) {
        return UBSE_OK;
    }
    for (uint32_t i = 0; i < mInputRawDataSize; i++) {
        data.push_back(static_cast<char>(inputBuffer[i]));
    }
    return UBSE_OK;
}

UbseResult UbseMemFdBorrowImportObjForPermissionCallbackMessageHandler::Handle(const UbseBaseMessagePtr& req,
                                                                               const UbseBaseMessagePtr& rsp,
                                                                               UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<ubse::simpo::util::UbseAutoSimpo<UbseMemFdBorrowImportObj>>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemOperationRespSimpo>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto memFdBorrowImportObj = request->GetUbseMesgInfo();
    UBSE_LOG_INFO << "Received FdImportObjForPermission, name=" << memFdBorrowImportObj.req.name;
    UbseMemOperationResp resp{};
    resp.errorCode = UbseMemFdBorrowImportObjForPermissionCallback(memFdBorrowImportObj);
    resp.requestId = memFdBorrowImportObj.req.requestId;
    response->SetUbseMemOperationResp(resp);
    return UBSE_OK;
}

uint16_t UbseMemFdBorrowImportObjForPermissionCallbackMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_FD_BORROW_IMPORT_OBJ_FOR_PERMISSION_CALLBACK);
}

uint16_t UbseMemFdBorrowImportObjForPermissionCallbackMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP);
}

UbseResult UbseMemBorrowResultNotifyForwardMessageHandler::Handle(const UbseBaseMessagePtr& req,
                                                                  const UbseBaseMessagePtr& rsp,
                                                                  UbseComBaseMessageHandlerCtxPtr ctx)
{
    (void)ctx;
    auto request = UbseBaseMessage::DeConvert<UbseMemOperationRespForwardSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr for borrow result notify forward";
        if (response != nullptr) {
            response->data = SYNC_FAILED;
        }
        return UBSE_ERROR_NULLPTR;
    }
    const uint32_t forwardOpCode = request->GetForwardOpCode();
    const auto& memResp = request->GetUbseMemOperationResp();
    if (memResp.requestNodeId.empty()) {
        UBSE_LOG_ERROR << "Borrow result notify forward message has empty requestNodeId, requestId="
                       << memResp.requestId;
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    if (!IsAllowedBorrowResultNotifyForwardOpCode(forwardOpCode)) {
        UBSE_LOG_ERROR << "Disallowed borrow result notify forwardOpCode=" << forwardOpCode
                       << ", requestNodeId=" << memResp.requestNodeId << ", requestId=" << memResp.requestId;
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    election::UbseRoleInfo currNodeInfo;
    if (election::UbseGetCurrentNodeInfo(currNodeInfo) != UBSE_OK ||
        currNodeInfo.nodeRole != election::ELECTION_ROLE_MASTER) {
        UBSE_LOG_ERROR << "Cannot confirm master role for borrow result notify forward, requestId="
                       << memResp.requestId;
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    auto resourceExecutor = GetExecutor("ubseMemController");
    if (resourceExecutor == nullptr) {
        UBSE_LOG_ERROR << "Failed to get ubseMemController for borrow result notify forward, requestId="
                       << memResp.requestId;
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    // SYNC_SUCCESS 仅表示校验通过并已入队 ubseMemController。
    // 避免转发阻塞 ComExecutor 的 4 个线程；检查 Execute 返回值，防止队列满时静默丢弃任务。
    std::string traceId = TraceContext::GetTraceId();
    const bool submitted = resourceExecutor->Execute([request, traceId = std::move(traceId), forwardOpCode]() {
        TraceContext::SetTraceId(traceId);
        CascadeMasterForwardBorrowResultNotifyToAgent(forwardOpCode, request->GetUbseMemOperationResp());
        TraceContext::Clear();
    });
    if (!submitted) {
        UBSE_LOG_ERROR << "Failed to submit borrow result notify forward task to ubseMemController, name="
                       << memResp.name << ", requestNodeId=" << memResp.requestNodeId
                       << ", requestId=" << memResp.requestId;
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemBorrowResultNotifyForwardMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_BORROW_RESULT_NOTIFY_TO_CASCADE);
}

uint16_t UbseMemBorrowResultNotifyForwardMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP);
}

UbseResult UbseMemShmCreateRespMessageHandler::Handle(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp,
                                                      UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemOperationRespSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto ret = AsyncMemShmBorrowRespProcessor(request);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "do numa borrow resp async failed. " << FormatRetCode(ret);
        response->data = SYNC_FAILED;
        return ret;
    }
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemShmCreateRespMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_SHARE_BORROW_RESP);
}

uint16_t UbseMemShmCreateRespMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP);
}

UbseResult UbseMemShmAttachRespMessageHandler::Handle(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp,
                                                      UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemOperationRespSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto ret = AsyncMemShmAttachRespProcessor(request);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "do numa borrow resp async failed. " << FormatRetCode(ret);
        response->data = SYNC_FAILED;
        return ret;
    }
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemShmAttachRespMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_SHARE_ATTACH_RESP);
}

uint16_t UbseMemShmAttachRespMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP);
}

UbseResult UbseMemShmDetachRespMessageHandler::Handle(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp,
                                                      UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemOperationRespSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto ret = AsyncMemShmDetachRespProcessor(request);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "do numa borrow resp async failed. " << FormatRetCode(ret);
        response->data = SYNC_FAILED;
        return ret;
    }
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemShmDetachRespMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_SHARE_DETACH_RESP);
}

uint16_t UbseMemShmDetachRespMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP);
}

UbseResult UbseMemReturnRespHandler::Handle(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp,
                                            UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemOperationRespSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto ret = AsyncMemCommonReturnRespProcessor(request);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "do numa borrow resp async failed. " << FormatRetCode(ret);
        response->data = SYNC_FAILED;
        return ret;
    }
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemReturnRespHandler::GetOpCode()
{
    return static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_COMMON_RETURN_RESP);
}

uint16_t UbseMemReturnRespHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP);
}
UbseResult UbseMemFdPermissionHandler::Handle(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp,
                                              UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemFdPermissionReqMessage>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemFdPermissionRespMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto ret = UbseMemFdPermission(request->fdPermissionReq, ctx->GetDstId());
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "ubse mem fd permission set failed. " << FormatRetCode(ret);
    }
    response->fdPermissionResp = {ret, request->fdPermissionReq.requestId};
    return UBSE_OK;
}

uint16_t UbseMemFdPermissionHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP);
    ;
}

uint16_t UbseMemFdPermissionHandler::GetOpCode()
{
    return static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_FD_PERMISSION);
    ;
}

UbseMemFdPermissionReqMessage::UbseMemFdPermissionReqMessage(UbseMemFdPermissionReq fdPermissionReq)
    : fdPermissionReq(std::move(fdPermissionReq))
{
}

UbseResult UbseMemFdPermissionReqMessage::Serialize()
{
    UbseSerialization out;
    if (!serial::UbseMemFdPermissionReqSerialize(out, fdPermissionReq)) {
        return UBSE_ERROR;
    }
    mOutputRawDataSize = out.GetLength();
    mOutputRawData = std::unique_ptr<uint8_t[]>(out.GetBuffer(true));
    return UBSE_OK;
}

UbseResult UbseMemFdPermissionReqMessage::Deserialize()
{
    if (mInputRawData == nullptr) {
        UBSE_LOG_ERROR << "InputRawData is null.";
        return UBSE_ERROR;
    }
    UbseDeSerialization in(mInputRawData.get(), mInputRawDataSize);
    if (!serial::UbseMemFdPermissionReqDeserialize(in, fdPermissionReq)) {
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

UbseMemFdPermissionRespMessage::UbseMemFdPermissionRespMessage(UbseMemFdPermissionResp fdPermissionResp)
    : fdPermissionResp(fdPermissionResp)
{
}

UbseResult UbseMemFdPermissionRespMessage::Serialize()
{
    UbseSerialization out;
    out << fdPermissionResp.result << fdPermissionResp.requestId;
    if (!out.Check()) {
        UBSE_LOG_ERROR << "Failed to serialize.";
        return UBSE_ERROR;
    }
    mOutputRawDataSize = out.GetLength();
    mOutputRawData = std::unique_ptr<uint8_t[]>(out.GetBuffer(true));
    return UBSE_OK;
}

UbseResult UbseMemFdPermissionRespMessage::Deserialize()
{
    if (mInputRawData == nullptr) {
        UBSE_LOG_ERROR << "InputRawData is null.";
        return UBSE_ERROR;
    }
    UbseDeSerialization in(mInputRawData.get(), mInputRawDataSize);
    in >> fdPermissionResp.result >> fdPermissionResp.requestId;
    if (!in.Check()) {
        UBSE_LOG_ERROR << "Failed to deserialize.";
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

def::UbseMemFdDesc ConvertOperationRespToFdDesc(const UbseMemOperationResp& resp)
{
    def::UbseMemFdDesc fdDesc{};
    fdDesc.name = resp.name;
    uint64_t size;
    auto ret = ConvertStrToUint64(resp.realSize, size);
    if (ret == UBSE_OK) {
        fdDesc.totalMemSize = size;
    }
    uint32_t importSlotId;
    ret = ConvertStrToUint32(resp.requestNodeId, importSlotId);
    if (ret == UBSE_OK) {
        fdDesc.importNode.slotId = importSlotId;
    }
    fdDesc.memIds = resp.memIdList;
    return fdDesc;
};

UbseResult UbseMemFdBorrowRespMessageHandler::Handle(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp,
                                                     UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemOperationRespSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    response->data = SYNC_SUCCESS;
    auto operationResp = request->GetUbseMemOperationResp();
    UBSE_LOG_INFO << "Receive fd borrow resp. name=" << operationResp.name << ", requestId=" << operationResp.requestId
                  << ", response errorcode=" << operationResp.errorCode;

    auto apiServer = UbseContext::GetInstance().GetModule<UbseApiServerModule>();
    if (apiServer == nullptr) {
        UBSE_LOG_ERROR << "Failed to get api server";
        return UBSE_ERROR_NULLPTR;
    }
    UbseIpcMessage message{nullptr, 0};
    auto requestId = operationResp.requestId;
    uint32_t status = operationResp.errorCode;
    if (status != UBSE_OK) {
        return apiServer->SendResponse(status, requestId, message);
    }
    auto fdDesc = def::UbseMemFdDesc();
    auto ret = UbseMemFdGet(operationResp.name, fdDesc, nullptr);
    if (ret != UBSE_OK) {
        // 获取借用信息失败, 使用UbseMemOperationResp构建返回信息
        UBSE_LOG_ERROR << "Failed to get fd desc, " << FormatRetCode(ret);
        fdDesc = ConvertOperationRespToFdDesc(operationResp);
    }
    // 使用借用信息构建返回信息
    auto packRet = UbseMemFdDescPack(fdDesc, message);
    if (packRet != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to pack UbseMemFdDesc, " << FormatRetCode(ret);
        status = UBSE_ERROR_SERIALIZE_FAILED;
    }
    ret = apiServer->SendResponse(status, requestId, message);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to send response, response errorcode=" << operationResp.errorCode
                       << ", requestId=" << requestId;
    }
    delete[] message.buffer;
    message.buffer = nullptr;
    return ret;
}

uint16_t UbseMemFdBorrowRespMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_FD_BORROW_RESP);
}
uint16_t UbseMemFdBorrowRespMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP);
}

UbseResult UbseMemFdReturnRespMessageHandler::Handle(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp,
                                                     UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemOperationRespSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    response->data = SYNC_SUCCESS;
    auto operationResp = request->GetUbseMemOperationResp();
    UBSE_LOG_INFO << "Receive fd return resp. name=" << operationResp.name << ", requestId=" << operationResp.requestId
                  << ", response errorcode=" << operationResp.errorCode;
    auto apiServer = UbseContext::GetInstance().GetModule<api::server::UbseApiServerModule>();
    if (apiServer == nullptr) {
        UBSE_LOG_ERROR << "Failed to get api server";
        return UBSE_ERROR_NULLPTR;
    }
    ubse::ipc::UbseIpcMessage message{};
    auto requestId = operationResp.requestId;
    message.buffer = nullptr;
    message.length = 0;
    auto ret = apiServer->SendResponse(operationResp.errorCode, requestId, message);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to send response, response errorcode=" << operationResp.errorCode
                       << ", requestId=" << requestId;
    }
    return ret;
}

uint16_t UbseMemFdReturnRespMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_FD_RETURN_RESP);
}
uint16_t UbseMemFdReturnRespMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP);
}

UbseResult UbseMemNumaBorrowRespMessageHandler::Handle(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp,
                                                       UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemOperationRespSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto ret = DoNumaBorrowRespAsync(request->GetUbseMemOperationResp());
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "do numa borrow resp async failed. " << FormatRetCode(ret);
        response->data = SYNC_FAILED;
        return ret;
    }
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemNumaBorrowRespMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_NUMA_BORROW_RESP);
}

uint16_t UbseMemNumaBorrowRespMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP);
}

UbseResult UbseMemNumaReturnRespMessageHandler::Handle(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp,
                                                       UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemOperationRespSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto ret = DoReturnRespAsync(request->GetUbseMemOperationResp());
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "do return resp async failed. " << FormatRetCode(ret);
        response->data = SYNC_FAILED;
        return ret;
    }
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemNumaReturnRespMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_NUMA_RETURN_RESP);
}

uint16_t UbseMemNumaReturnRespMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP);
}
} // namespace ubse::mem::controller
