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

#include "ubse_mem_share_forward.h"

#include <unistd.h>
#include <chrono>
#include <functional>
#include <string>
#include <thread>

#include "ubse_com_module.h"
#include "ubse_com_op_code.h"
#include "ubse_context.h"
#include "ubse_election_module.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_controller_helper.h"
#include "ubse_mem_forward_base.h"
#include "ubse_mem_rpc_processor.h"
#include "message/ubse_mem_return_req_simpo.h"
#include "message/ubse_mem_share_attach_req_simpo.h"
#include "message/ubse_mem_share_borrow_exportobj_simpo.h"
#include "message/ubse_mem_share_borrow_importobj_simpo.h"
#include "message/ubse_mem_share_borrow_req_simpo.h"
#include "message/ubse_mem_share_delete_import_ledger_req_simpo.h"
#include "message/ubse_mem_share_detach_req_simpo.h"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");

using ubse::com::SendParam;
using ubse::com::UbseComModule;
using ubse::com::UbseMemBorrowCallbackOpCode;
using ubse::com::UbseModuleCode;
using ubse::context::UbseContext;
using ubse::election::Node;
using ubse::election::UbseElectionModule;
using ubse::log::FormatRetCode;
using ubse::mem::controller::message::UbseMemReturnReqSimpo;
using ubse::mem::controller::message::UbseMemShareAttachReqSimpo;
using ubse::mem::controller::message::UbseMemShareBorrowExportobjSimpo;
using ubse::mem::controller::message::UbseMemShareBorrowImportobjSimpo;
using ubse::mem::controller::message::UbseMemShareBorrowReqSimpo;
using ubse::mem::controller::message::UbseMemShareDeleteImportLedgerReqSimpo;
using ubse::mem::controller::message::UbseMemShareDetachReqSimpo;

namespace {

// -------------------- 操作码 --------------------

// 操作码统一转 uint16_t：收发双方与流向由枚举名表达，调用点不再包一层转发函数。
constexpr uint16_t OpCode(UbseMemBorrowCallbackOpCode opCode)
{
    return static_cast<uint16_t>(opCode);
}

// -------------------- 发送底座 --------------------

// 上报本地主：目标为本地组内主，每次重试动态解析；不校验回包 data（agent 上报专用）。
template <typename TSimpo, typename TPayload, typename TSetter>
UbseResult SendToLocalMasterWithRetry(const TPayload& payload, TSetter&& setter, uint16_t opCode,
                                      const std::string& logTag)
{
    auto electionModule = UbseContext::GetInstance().GetModule<UbseElectionModule>();
    if (electionModule == nullptr) {
        UBSE_LOG_ERROR << "[ELECTION] Getting the election module failed.";
        return UBSE_ERROR_NULLPTR;
    }
    SendRetryPolicy policy;
    policy.maxRetryTimes = GetWaitTimeOut() / SEND_RETRY_DURATION;
    policy.requireSyncSuccess = false;
    return SendWithRetryCore<TSimpo, TPayload>(
        [&electionModule](std::string& nodeId) -> UbseResult {
            Node masterNode{};
            auto ret = electionModule->GetLocalMasterNode(masterNode);
            if (ret != UBSE_OK) {
                UBSE_LOG_ERROR << "Get local master nodeId failed, " << FormatRetCode(ret);
                return ret;
            }
            nodeId = masterNode.id;
            return UBSE_OK;
        },
        opCode, payload, std::forward<TSetter>(setter), logTag, policy);
}

// -------------------- simpo setter --------------------

void SetExportObj(UbseMemShareBorrowExportobjSimpo* simpo, const UbseMemShareBorrowExportObj& obj)
{
    simpo->SetUbseMemShareBorrowExportobj(obj);
}

void SetImportObj(UbseMemShareBorrowImportobjSimpo* simpo, const UbseMemShareBorrowImportObj& obj)
{
    simpo->SetUbseMemShareBorrowImportobj(obj);
}

void SetBorrowReq(UbseMemShareBorrowReqSimpo* simpo, const UbseMemShareBorrowReq& req)
{
    simpo->SetUbseMemShareBorrowReq(req);
}

void SetAttachReq(UbseMemShareAttachReqSimpo* simpo, const UbseMemShareAttachReq& req)
{
    simpo->SetUbseMemShareAttachReq(req);
}

void SetReturnReq(UbseMemReturnReqSimpo* simpo, const UbseMemReturnReq& req)
{
    simpo->SetUbseMemReturnReq(req);
}

void SetDetachReq(UbseMemShareDetachReqSimpo* simpo, const UbseMemShareDetachReq& req)
{
    simpo->SetUbseMemShareDetachReq(req);
}

void SetDeleteImportLedgerReq(UbseMemShareDeleteImportLedgerReqSimpo* simpo, const std::string& nodeId)
{
    simpo->SetNodeId(nodeId);
}

// 导出对象发往 cascade master 的公共部分：校验导出节点后转发，仅操作码与日志不同。
UbseResult ForwardExportObjToCascadeMaster(uint16_t opCode, const UbseMemShareBorrowExportObj& exportObj,
                                           const std::string& logTag)
{
    if (exportObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_ERROR << "empty exportNumaInfos, name=" << exportObj.req.name;
        return UBSE_ERROR;
    }
    return SendToCascadeMasterWithRetry<UbseMemShareBorrowExportobjSimpo, UbseMemShareBorrowExportObj>(
        exportObj.algoResult.exportNumaInfos[0].nodeId, opCode, exportObj, SetExportObj, logTag);
}

} // namespace

// ==================== 下发到执行者（agent） ====================

UbseResult ForwardExportObjToExecutor(const UbseMemShareBorrowExportObj& exportObj, const std::string& executorNodeId)
{
    return SendWithRetry<UbseMemShareBorrowExportobjSimpo, UbseMemShareBorrowExportObj>(
        executorNodeId, OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_EXPORT_OBJ_EXECUTE), exportObj,
        SetExportObj, BuildLogTag("exportObj to executor", exportObj));
}

UbseResult ForwardImportObjToExecutor(const UbseMemShareBorrowImportObj& importObj, const std::string& executorNodeId)
{
    return SendWithRetry<UbseMemShareBorrowImportobjSimpo, UbseMemShareBorrowImportObj>(
        executorNodeId, OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_IMPORT_OBJ_EXECUTE), importObj,
        SetImportObj, BuildLogTag("importObj to executor", importObj));
}

// ==================== 全局主下发到 cascade master（内部解析 cascade master） ====================

UbseResult ForwardExportObjToCascade(const UbseMemShareBorrowExportObj& exportObj)
{
    return ForwardExportObjToCascadeMaster(
        OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_GLOBAL_MASTER_TO_EXPORT_CASCADE_MASTER), exportObj,
        BuildLogTag("exportObj to cascade master", exportObj));
}

UbseResult ForwardImportObjToCascade(const UbseMemShareBorrowImportObj& importObj)
{
    return SendToCascadeMasterWithRetry<UbseMemShareBorrowImportobjSimpo, UbseMemShareBorrowImportObj>(
        importObj.importNodeId,
        OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_ATTACH_GLOBAL_MASTER_TO_IMPORT_CASCADE_MASTER), importObj,
        SetImportObj, BuildLogTag("importObj to cascade master", importObj));
}

UbseResult ForwardDetachReqToCascade(const UbseMemShareDetachReq& req)
{
    return SendToCascadeMasterWithRetry<UbseMemShareDetachReqSimpo, UbseMemShareDetachReq>(
        req.unImportNodeId, OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_DETACH_CASCADE_MASTER_HANDLE), req,
        SetDetachReq, BuildReqLogTag("detach to import Cascade Master", req));
}

UbseResult ForwardDeleteToCascade(const UbseMemShareBorrowExportObj& exportObj)
{
    return ForwardExportObjToCascadeMaster(
        OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_DELETE_CASCADE_MASTER_HANDLE), exportObj,
        BuildLogTag("delete to export Cascade Master", exportObj));
}

// ==================== 执行者（agent）上报本地主 ====================

UbseResult ReportExportObjToLocalMaster(const UbseMemShareBorrowExportObj& exportObj)
{
    return SendToLocalMasterWithRetry<UbseMemShareBorrowExportobjSimpo, UbseMemShareBorrowExportObj>(
        exportObj, SetExportObj, OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_EXPORT_OBJ_CALLBACK),
        BuildLogTag("exportObj to local master", exportObj));
}

UbseResult ReportImportObjToLocalMaster(const UbseMemShareBorrowImportObj& importObj)
{
    return SendToLocalMasterWithRetry<UbseMemShareBorrowImportobjSimpo, UbseMemShareBorrowImportObj>(
        importObj, SetImportObj, OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_IMPORT_OBJ_CALLBACK),
        BuildLogTag("importObj to local master", importObj));
}

// ==================== cascade master 请求上转到全局主（内部解析全局主节点） ====================

UbseResult ForwardBorrowReqToGlobal(const UbseMemShareBorrowReq& req)
{
    return SendToGlobalMasterWithRetry<UbseMemShareBorrowReqSimpo, UbseMemShareBorrowReq>(
        OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER), req,
        SetBorrowReq, BuildReqLogTag("borrow req to Global Master", req));
}

UbseResult ForwardAttachReqToGlobal(const UbseMemShareAttachReq& req)
{
    return SendToGlobalMasterWithRetry<UbseMemShareAttachReqSimpo, UbseMemShareAttachReq>(
        OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_ATTACH_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER), req,
        SetAttachReq, BuildReqLogTag("attach req to Global Master", req));
}

UbseResult ForwardReturnReqToGlobal(const UbseMemReturnReq& req)
{
    return SendToGlobalMasterWithRetry<UbseMemReturnReqSimpo, UbseMemReturnReq>(
        OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_RETURN_FORWARD_CASCADE_MASTER_TO_GLOBAL_MASTER), req,
        SetReturnReq, BuildReqLogTag("return req to Global Master", req));
}

// ==================== cascade master 回调上报到全局主（内部解析全局主节点） ====================

UbseResult ForwardExportCallbackToGlobal(const UbseMemShareBorrowExportObj& exportObj)
{
    return SendToGlobalMasterWithRetry<UbseMemShareBorrowExportobjSimpo, UbseMemShareBorrowExportObj>(
        OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_BORROW_EXPORT_CASCADE_MASTER_TO_GLOBAL_MASTER), exportObj,
        SetExportObj, BuildLogTag("export callback to Global Master", exportObj));
}

UbseResult ForwardImportCallbackToGlobal(const UbseMemShareBorrowImportObj& importObj)
{
    return SendToGlobalMasterWithRetry<UbseMemShareBorrowImportobjSimpo, UbseMemShareBorrowImportObj>(
        OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_ATTACH_IMPORT_CASCADE_MASTER_TO_GLOBAL_MASTER), importObj,
        SetImportObj, BuildLogTag("import callback to Global Master", importObj));
}

UbseResult ForwardDeleteCallbackToGlobal(const UbseMemShareBorrowExportObj& exportObj)
{
    return SendToGlobalMasterWithRetry<UbseMemShareBorrowExportobjSimpo, UbseMemShareBorrowExportObj>(
        OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_DELETE_CASCADE_MASTER_TO_GLOBAL_MASTER), exportObj,
        SetExportObj, BuildLogTag("delete callback to Global Master", exportObj));
}

UbseResult ForwardDetachCallbackToGlobal(const UbseMemShareBorrowImportObj& importObj)
{
    return SendToGlobalMasterWithRetry<UbseMemShareBorrowImportobjSimpo, UbseMemShareBorrowImportObj>(
        OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_DETACH_IMPORT_CASCADE_MASTER_TO_GLOBAL_MASTER), importObj,
        SetImportObj, BuildLogTag("detach callback to Global Master", importObj));
}

// ==================== detach 三级链 ====================

UbseResult ForwardDetachReqToPd(const UbseMemShareDetachReq& req)
{
    std::string managerMasterNodeId;
    if (auto ret = UbseGetCurManagerMasterNodeId(managerMasterNodeId); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get manager master node id, name=" << req.name << ", requestId=" << req.requestId
                       << ", " << FormatRetCode(ret);
        return ret;
    }
    return SendWithRetry<UbseMemShareDetachReqSimpo, UbseMemShareDetachReq>(
        managerMasterNodeId, OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_DETACH_CASCADE_MASTER_TO_MANAGE_MASTER),
        req, SetDetachReq, BuildReqLogTag("detach to manager Master", req));
}

UbseResult ForwardDetachReqToGlobal(const UbseMemShareDetachReq& req)
{
    return SendToGlobalMasterWithRetry<UbseMemShareDetachReqSimpo, UbseMemShareDetachReq>(
        OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_DETACH_MANAGE_MASTER_TO_GLOBAL_MASTER), req, SetDetachReq,
        BuildReqLogTag("detach to Global Master", req));
}

// ==================== 故障触发删除导入账本（global master → cascade master） ====================
UbseResult ForwardDeleteImportLedgerToCascade(const std::string& faultNodeId, const std::string& cascadeMasterNodeId)
{
    std::string logTag = "delete import ledger to cascade master, faultNodeId=" + faultNodeId;
    return SendWithRetry<UbseMemShareDeleteImportLedgerReqSimpo, std::string>(
        cascadeMasterNodeId, OpCode(UbseMemBorrowCallbackOpCode::UBSE_MEM_SHARE_DELETE_IMPORT_DEBT_CASCADE_HANDLE),
        faultNodeId, SetDeleteImportLedgerReq, logTag);
}

} // namespace ubse::mem::controller
