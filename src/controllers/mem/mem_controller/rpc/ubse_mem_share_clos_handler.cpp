// Copyright (c) Huawei Technologies Co., Ltd. 2026-2026. All rights reserved.

#include "ubse_mem_rpc_processor.h"

#include <string>
#include <utility>

#include "ubse_mem_async_processor.h"
#include "ubse_mem_controller_api.h"
#include "ubse_mem_controller_api_common.h"
#include "agent_executor/ubse_mem_obj_call_back.hpp"
#include "api/ubse_mem_controller_helper.h"
#include "message/ubse_mem_return_req_simpo.h"
#include "message/ubse_mem_share_attach_req_simpo.h"
#include "message/ubse_mem_share_borrow_exportobj_simpo.h"
#include "message/ubse_mem_share_borrow_importobj_simpo.h"
#include "message/ubse_mem_share_borrow_req_simpo.h"
#include "message/ubse_mem_share_delete_import_ledger_req_simpo.h"
#include "message/ubse_mem_share_detach_req_simpo.h"
#include "message/ubse_mem_simpo_types.h"
#include "trace_context.h"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");
using namespace ubse::com;
using namespace ubse::mem::controller::message;
using namespace ubse::context;
using namespace ubse::mem::util;

UbseResult UbseMemShareBorrowGlobalMasterMessageHandler::Handle(const UbseBaseMessagePtr& req,
                                                                const UbseBaseMessagePtr& rsp,
                                                                UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemShareBorrowReqSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto resourceExecutor = GetExecutor("ubseMemController");
    if (resourceExecutor == nullptr) {
        UBSE_LOG_ERROR << "Get ubseMemController fail";
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    std::string traceId = TraceContext::GetTraceId();
    resourceExecutor->Execute([request, traceId]() {
        TraceContext::SetTraceId(traceId);
        UbseMemOperationResp resp{};
        auto borrowReq = request->GetUbseMemShareBorrowReq();
        UbseMemShareBorrowClos(borrowReq, resp);
        TraceContext::Clear();
    });
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemShareBorrowGlobalMasterMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

uint16_t UbseMemShareBorrowGlobalMasterMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW);
}

UbseResult UbseMemShareAttachGlobalMasterMessageHandler::Handle(const UbseBaseMessagePtr& req,
                                                                const UbseBaseMessagePtr& rsp,
                                                                UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemShareAttachReqSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto resourceExecutor = GetExecutor("ubseMemController");
    if (resourceExecutor == nullptr) {
        UBSE_LOG_ERROR << "Get ubseMemController fail";
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    std::string traceId = TraceContext::GetTraceId();
    resourceExecutor->Execute([request, traceId]() {
        TraceContext::SetTraceId(traceId);
        UbseMemOperationResp resp{};
        UbseMemShareAttachClos(request->GetUbseMemShareAttachReq(), resp);
        TraceContext::Clear();
    });
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemShareAttachGlobalMasterMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_ATTACH_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

uint16_t UbseMemShareAttachGlobalMasterMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW);
}

UbseResult UbseMemShareReturnGlobalMasterMessageHandler::Handle(const UbseBaseMessagePtr& req,
                                                                const UbseBaseMessagePtr& rsp,
                                                                UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemReturnReqSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto resourceExecutor = GetExecutor("ubseMemController");
    if (resourceExecutor == nullptr) {
        UBSE_LOG_ERROR << "Get ubseMemController fail";
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    std::string traceId = TraceContext::GetTraceId();
    resourceExecutor->Execute([request, traceId]() {
        TraceContext::SetTraceId(traceId);
        UbseMemOperationResp resp{};
        UbseMemShareReturnClos(request->GetUbseMemReturnReq(), resp);
        TraceContext::Clear();
    });
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemShareReturnGlobalMasterMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_RETURN_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

uint16_t UbseMemShareReturnGlobalMasterMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW);
}

uint16_t UbseMemShareBorrowGlobalToCascadeMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_GLOBAL_MASTER_TO_EXPORT_CASCADE_MASTER);
}

uint16_t UbseMemShareBorrowGlobalToCascadeMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW);
}

UbseResult UbseMemShareBorrowGlobalToCascadeMessageHandler::Handle(const UbseBaseMessagePtr& req,
                                                                   const UbseBaseMessagePtr& rsp,
                                                                   UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemShareBorrowExportobjSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto exportObj = request->GetUbseMemShareBorrowExportObj();
    if (auto ret = ShareBorrowRpcObjCheck(exportObj); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Share borrow exportObj is invalid, please check the exportObj, name: " << exportObj.req.name;
        response->data = SYNC_FAILED;
        return ret;
    }
    auto resourceExecutor = GetExecutor("ubseMemController");
    if (resourceExecutor == nullptr) {
        UBSE_LOG_ERROR << "Get ubseMemController fail";
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    std::string traceId = TraceContext::GetTraceId();
    resourceExecutor->Execute([traceId, exportObj]() {
        TraceContext::SetTraceId(traceId);
        CascadeMasterHandlerGlobalBorrowExportCallback(exportObj);
        TraceContext::Clear();
    });
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemShareBorrowCascadeToGlobalMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_EXPORT_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

uint16_t UbseMemShareBorrowCascadeToGlobalMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW);
}

UbseResult UbseMemShareBorrowCascadeToGlobalMessageHandler::Handle(const UbseBaseMessagePtr& req,
                                                                   const UbseBaseMessagePtr& rsp,
                                                                   UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemShareBorrowExportobjSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto exportObj = request->GetUbseMemShareBorrowExportObj();
    if (auto ret = ShareBorrowRpcObjCheck(exportObj); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Share borrow exportObj is invalid, please check the exportObj, name: " << exportObj.req.name;
        response->data = SYNC_FAILED;
        return ret;
    }
    auto resourceExecutor = GetExecutor("ubseMemController");
    if (resourceExecutor == nullptr) {
        UBSE_LOG_ERROR << "Get ubseMemController fail";
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    std::string traceId = TraceContext::GetTraceId();
    resourceExecutor->Execute([traceId, exportObj]() {
        TraceContext::SetTraceId(traceId);
        GlobalMasterHandlerBorrowExportCallback(exportObj);
        TraceContext::Clear();
    });
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemShareDeleteCascadeMasterMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_DELETE_CASCADE_MASTER_HANDLE);
}

uint16_t UbseMemShareDeleteCascadeMasterMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW);
}

UbseResult UbseMemShareDeleteCascadeMasterMessageHandler::Handle(const UbseBaseMessagePtr& req,
                                                                 const UbseBaseMessagePtr& rsp,
                                                                 UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemShareBorrowExportobjSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto exportObj = request->GetUbseMemShareBorrowExportObj();
    if (auto ret = ShareBorrowRpcObjCheck(exportObj); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Share borrow exportObj is invalid, please check the exportObj, name: " << exportObj.req.name;
        response->data = SYNC_FAILED;
        return ret;
    }
    auto resourceExecutor = GetExecutor("ubseMemController");
    if (resourceExecutor == nullptr) {
        UBSE_LOG_ERROR << "Get ubseMemController fail";
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    std::string traceId = TraceContext::GetTraceId();
    resourceExecutor->Execute([traceId, exportObj]() {
        TraceContext::SetTraceId(traceId);
        CascadeMasterHandlerGlobalDeleteCallback(exportObj);
        TraceContext::Clear();
    });
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemCascadeDeleteShareImportDebtsMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_DELETE_IMPORT_DEBT_CASCADE_HANDLE);
}

uint16_t UbseMemCascadeDeleteShareImportDebtsMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW);
}

UbseResult UbseMemCascadeDeleteShareImportDebtsMessageHandler::Handle(const UbseBaseMessagePtr& req,
                                                                      const UbseBaseMessagePtr& rsp,
                                                                      UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemShareDeleteImportLedgerReqSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr (delete import ledger)";
        return UBSE_ERROR_NULLPTR;
    }
    auto faultNodeId = request->GetNodeId();
    UBSE_LOG_INFO << "Received delete import ledger request, faultNodeId=" << faultNodeId;

    auto result = CascadeHandlerDeleteFaultImportDebt(faultNodeId);
    if (result != UBSE_OK) {
        response->data = SYNC_FAILED;
        return result;
    }
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemShareDeleteCascadeToGlobalMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_DELETE_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

uint16_t UbseMemShareDeleteCascadeToGlobalMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW);
}

UbseResult UbseMemShareDeleteCascadeToGlobalMessageHandler::Handle(const UbseBaseMessagePtr& req,
                                                                   const UbseBaseMessagePtr& rsp,
                                                                   UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemShareBorrowExportobjSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr (delete callback to GlobalMaster)";
        return UBSE_ERROR_NULLPTR;
    }
    auto exportObj = request->GetUbseMemShareBorrowExportObj();
    if (auto ret = ShareBorrowRpcObjCheck(exportObj); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Share borrow exportObj is invalid (delete callback), name: " << exportObj.req.name;
        response->data = SYNC_FAILED;
        return ret;
    }
    auto resourceExecutor = GetExecutor("ubseMemController");
    if (resourceExecutor == nullptr) {
        UBSE_LOG_ERROR << "Get ubseMemController fail (delete callback)";
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    std::string traceId = TraceContext::GetTraceId();
    resourceExecutor->Execute([traceId, exportObj]() {
        TraceContext::SetTraceId(traceId);
        GlobalMasterHandlerDeleteExportCallback(exportObj);
        TraceContext::Clear();
    });
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemShareDetachCascadeToGlobalMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_DETACH_IMPORT_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

uint16_t UbseMemShareDetachCascadeToGlobalMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW);
}

UbseResult UbseMemShareDetachCascadeToGlobalMessageHandler::Handle(const UbseBaseMessagePtr& req,
                                                                   const UbseBaseMessagePtr& rsp,
                                                                   UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemShareBorrowImportobjSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr (detach callback to GlobalMaster)";
        return UBSE_ERROR_NULLPTR;
    }
    auto importObj = request->GetUbseMemShareBorrowImportObj();
    if (auto ret = ShareBorrowRpcObjCheck(importObj); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Share borrow importObj is invalid (detach callback), name: " << importObj.req.name;
        response->data = SYNC_FAILED;
        return ret;
    }
    auto resourceExecutor = GetExecutor("ubseMemController");
    if (resourceExecutor == nullptr) {
        UBSE_LOG_ERROR << "Get ubseMemController fail (detach callback)";
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    std::string traceId = TraceContext::GetTraceId();
    resourceExecutor->Execute([traceId, importObj]() {
        TraceContext::SetTraceId(traceId);
        GlobalMasterHandlerDetachImportCallback(importObj);
        TraceContext::Clear();
    });
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemShareAttachGlobalToCascadeMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_ATTACH_GLOBAL_MASTER_TO_IMPORT_CASCADE_MASTER);
}

uint16_t UbseMemShareAttachGlobalToCascadeMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW);
}

UbseResult UbseMemShareAttachGlobalToCascadeMessageHandler::Handle(const UbseBaseMessagePtr& req,
                                                                   const UbseBaseMessagePtr& rsp,
                                                                   UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemShareBorrowImportobjSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto importObj = request->GetUbseMemShareBorrowImportObj();
    if (auto ret = ShareBorrowRpcObjCheck(importObj); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Share borrow importObj is invalid, please check the importObj";
        response->data = SYNC_FAILED;
        return ret;
    }
    auto resourceExecutor = GetExecutor("ubseMemController");
    if (resourceExecutor == nullptr) {
        UBSE_LOG_ERROR << "Get ubseMemController fail";
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    // 使用线程池异步执行
    std::string traceId = TraceContext::GetTraceId();
    resourceExecutor->Execute([importObj, traceId]() {
        TraceContext::SetTraceId(traceId);
        CascadeMasterHandleGlobalAttachImportCallback(importObj);
        TraceContext::Clear();
    });
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemShareAttachCascadeToGlobalMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(
        UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_ATTACH_IMPORT_CASCADE_MASTER_TO_GLOBAL_MASTER);
}

uint16_t UbseMemShareAttachCascadeToGlobalMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW);
}

UbseResult UbseMemShareAttachCascadeToGlobalMessageHandler::Handle(const UbseBaseMessagePtr& req,
                                                                   const UbseBaseMessagePtr& rsp,
                                                                   UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemShareBorrowImportobjSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto importObj = request->GetUbseMemShareBorrowImportObj();
    if (auto ret = ShareBorrowRpcObjCheck(importObj); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Share borrow importObj is invalid, please check the importObj";
        response->data = SYNC_FAILED;
        return ret;
    }
    auto resourceExecutor = GetExecutor("ubseMemController");
    if (resourceExecutor == nullptr) {
        UBSE_LOG_ERROR << "Get ubseMemController fail";
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    // 使用线程池异步执行
    std::string traceId = TraceContext::GetTraceId();
    resourceExecutor->Execute([importObj, traceId]() {
        TraceContext::SetTraceId(traceId);
        GlobalMasterHandlerAttachImportObjCallback(importObj);
        TraceContext::Clear();
    });
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemShareDetachManageMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_DETACH_CASCADE_MASTER_TO_MANAGE_MASTER);
}

uint16_t UbseMemShareDetachManageMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW);
}

UbseResult UbseMemShareDetachManageMessageHandler::Handle(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp,
                                                          UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemShareDetachReqSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto shareDetachReq = request->GetUbseMemShareDetachReq();
    auto resourceExecutor = GetExecutor("ubseMemController");
    if (resourceExecutor == nullptr) {
        UBSE_LOG_ERROR << "Get ubseMemController fail";
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    // 使用线程池异步执行
    std::string traceId = TraceContext::GetTraceId();
    resourceExecutor->Execute([shareDetachReq, traceId, realRequestNodeId = ctx->GetDstId()]() {
        TraceContext::SetTraceId(traceId);
        UbseMemOperationResp resp{};
        UbseMemShareManageDetach(shareDetachReq, resp, realRequestNodeId);
        TraceContext::Clear();
    });
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemShareDetachGlobalMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_DETACH_MANAGE_MASTER_TO_GLOBAL_MASTER);
}

uint16_t UbseMemShareDetachGlobalMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW);
}

UbseResult UbseMemShareDetachGlobalMessageHandler::Handle(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp,
                                                          UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemShareDetachReqSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto shareDetachReq = request->GetUbseMemShareDetachReq();
    auto resourceExecutor = GetExecutor("ubseMemController");
    if (resourceExecutor == nullptr) {
        UBSE_LOG_ERROR << "Get ubseMemController fail";
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    // 使用线程池异步执行
    std::string traceId = TraceContext::GetTraceId();
    resourceExecutor->Execute([shareDetachReq, traceId, realRequestNodeId = ctx->GetDstId()]() {
        TraceContext::SetTraceId(traceId);
        UbseMemOperationResp resp{};
        UbseMemShareGlobalDetach(shareDetachReq, resp, realRequestNodeId);
        TraceContext::Clear();
    });
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}

uint16_t UbseMemShareDetachCascadeMessageHandler::GetOpCode()
{
    return static_cast<uint16_t>(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_DETACH_CASCADE_MASTER_HANDLE);
}

uint16_t UbseMemShareDetachCascadeMessageHandler::GetModuleCode()
{
    return static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_BORROW);
}

UbseResult UbseMemShareDetachCascadeMessageHandler::Handle(const UbseBaseMessagePtr& req, const UbseBaseMessagePtr& rsp,
                                                           UbseComBaseMessageHandlerCtxPtr ctx)
{
    auto request = UbseBaseMessage::DeConvert<UbseMemShareDetachReqSimpo>(req);
    auto response = UbseBaseMessage::DeConvert<UbseMemCallbackMessage>(rsp);
    if (request == nullptr || response == nullptr) {
        UBSE_LOG_ERROR << "Failed to convert ptr";
        return UBSE_ERROR_NULLPTR;
    }
    auto shareDetachReq = request->GetUbseMemShareDetachReq();
    auto resourceExecutor = GetExecutor("ubseMemController");
    if (resourceExecutor == nullptr) {
        UBSE_LOG_ERROR << "Get ubseMemController fail";
        response->data = SYNC_FAILED;
        return UBSE_ERROR;
    }
    std::string traceId = TraceContext::GetTraceId();
    resourceExecutor->Execute([shareDetachReq, traceId]() {
        TraceContext::SetTraceId(traceId);
        CascadeMasterHandleGlobalDetachImportCallback(shareDetachReq);
        TraceContext::Clear();
    });
    response->data = SYNC_SUCCESS;
    return UBSE_OK;
}
} // namespace ubse::mem::controller
