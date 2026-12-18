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

#include "ubse_mem_controller_api_common.h"

#include <cstdint>
#include <optional>
#include <shared_mutex>

#include "ubse_com_module.h"
#include "ubse_conf.h"
#include "ubse_context.h"
#include "ubse_election.h"
#include "ubse_error.h"
#include "ubse_init_ledger_state.h"
#include "ubse_logger.h"
#include "ubse_mem_configuration.h"
#include "ubse_mem_controller_helper.h"
#include "ubse_mem_controller_pre_online.h"
#include "ubse_mem_sign_verifier.h"
#include "ubse_mmi_interface.h"
#include "ubse_node_controller.h"
#include "ubse_node_mgr.h"
#include "ubse_sign_token_bucket.h"
#include "ubse_smbios.h"
#include "../message/node_mem_debtInfo_query_req_simpo.h"
#include "../message/ubse_mem_operation_resp_forward_simpo.h"
#include "../message/ubse_mem_operation_resp_simpo.h"
#include "../ubse_mem_account.h"
#include "../ubse_mem_residual_decoder.h"
#include "../ubse_mem_rpc_processor.h"
#include "adapter_plugins/mti/ubse_mti_interface.h"
#include "src/controllers/mem/mem_decoder_utils/ubse_mem_decoder_utils.h"
#include "src/controllers/mem/mem_decoder_utils/ubse_mem_prehandle_manager.h"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");
using namespace ubse::log;
using namespace ubse::common::def;
using namespace ubse::context;
using namespace ubse::task_executor;
using namespace ubse::com;
using namespace message;
using namespace ubse::mem::strategy;
using namespace adapter_plugins::mti::mami;
using namespace adapter_plugins::mti;
using namespace ubse::utils;
using namespace ubse::config;
static uint32_t MAX_WAIT_TIME(ubse::mem::strategy::API_TIME_OUT); // 单位:second
std::atomic<uint64_t> g_fdUnimportFailedCount{0};
std::atomic<uint64_t> g_numaUnimportFailedCount{0};
std::atomic<uint64_t> g_shareUnimportFailedCount{0};
std::atomic<uint64_t> g_addrUnimportFailedCount{0};
const std::string MEM_FEATURE_NOT_SUPPORTED_MSG = "Memory feature is unsupported.";

std::shared_mutex g_decoderImportMutex;

std::shared_mutex& GetDecoderImportMutex()
{
    return g_decoderImportMutex;
}

bool IsSdkRequest(uint64_t requestId)
{
    return UbseRequestIdUtil::ParseRequestType(requestId) == ubse::utils::UbseRequestType::SDK_REQUEST;
}

bool IsMemBorrowFeatureSupported()
{
    if (UbseIsMemBorrowSupported()) {
        return true;
    }
    UBSE_LOG_WARN << "Memory borrow feature is unsupported.";
    return false;
}

bool IsMemShareFeatureSupported()
{
    if (UbseIsMemShareSupported()) {
        return true;
    }
    UBSE_LOG_WARN << "Memory share feature is unsupported.";
    return false;
}

bool IsMemShareModeFeatureSupported(uint16_t cacheableFlag)
{
    const bool supported = cacheableFlag == 1 ? UbseIsMemShareCcSupported() : UbseIsMemShareNcSupported();
    if (supported) {
        return true;
    }
    UBSE_LOG_WARN << "Memory share mode is unsupported, cacheableFlag=" << cacheableFlag;
    return false;
}

UbseResult SetDefaultMemBorrowPrivData(UbseMemPrivData& privData, uint16_t wrDelayComp)
{
    if (wrDelayComp > 1) {
        UBSE_LOG_WARN << "Memory borrow wrDelayComp is invalid, wrDelayComp=" << wrDelayComp;
        return UBSE_ERROR_INVAL;
    }
    privData.onePth = 0;
    privData.wrDelayComp = wrDelayComp;
    privData.reduceDelayComp = 0;
    privData.cmoDelayComp = 0;
    privData.so = 0;
    privData.adTrOchip = 1;
    if (UbseIsMemBorrowCcSupported()) {
        privData.cacheableFlag = 1;
    } else if (UbseIsMemBorrowNcSupported()) {
        privData.cacheableFlag = 0;
    } else {
        UBSE_LOG_WARN << "Memory borrow mode is unsupported.";
        return UBSE_ERR_NOT_SUPPORTED;
    }
    privData.marId = 0;
    privData.rsv0 = 0;
    return UBSE_OK;
}

uint32_t BuildMemFeatureNotSupportedResp(UbseMemOperationResp& resp, const std::string& name,
                                         const std::string& requestNodeId, MemOperationType type)
{
    return BuildOperationRespWhenFail(resp, name, requestNodeId, MEM_FEATURE_NOT_SUPPORTED_MSG, UBSE_ERR_NOT_SUPPORTED,
                                      type);
}

void SendParamSwitcher(const MemOperationType& type, SendParam& sendParam)
{
    switch (type) {
        case MemOperationType::SHARED_BORROW:
            sendParam.SetOpCode(static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_SHARE_BORROW_RESP));
            break;
        case MemOperationType::SHARED_ATTACH:
            sendParam.SetOpCode(static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_SHARE_ATTACH_RESP));
            break;
        case MemOperationType::SHARED_DETACH:
            sendParam.SetOpCode(static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_SHARE_DETACH_RESP));
            break;
        case MemOperationType::FD_BORROW:
            sendParam.SetOpCode(static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_FD_BORROW_RESP));
            break;
        case MemOperationType::NUMA_BORROW:
            sendParam.SetOpCode(static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_NUMA_BORROW_RESP));
            break;
        case MemOperationType::SHARED_RETURN:
        case MemOperationType::NUMA_RETURN:
        case MemOperationType::FD_RETURN:
        case MemOperationType::COMMON_RETURN:
            sendParam.SetOpCode(static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_COMMON_RETURN_RESP));
            break;
        default:
            sendParam.SetOpCode(static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_BORROW_RESULT_NOTIFY));
    }
}

bool IsAllowedBorrowResultNotifyForwardOpCode(uint32_t forwardOpCode)
{
    switch (forwardOpCode) {
        case static_cast<uint32_t>(UbseMemRespCtrlOpCode::UBSE_MEM_BORROW_RESULT_NOTIFY):
        case static_cast<uint32_t>(UbseMemRespCtrlOpCode::UBSE_MEM_SHARE_BORROW_RESP):
        case static_cast<uint32_t>(UbseMemRespCtrlOpCode::UBSE_MEM_SHARE_ATTACH_RESP):
        case static_cast<uint32_t>(UbseMemRespCtrlOpCode::UBSE_MEM_SHARE_DETACH_RESP):
        case static_cast<uint32_t>(UbseMemRespCtrlOpCode::UBSE_MEM_FD_BORROW_RESP):
        case static_cast<uint32_t>(UbseMemRespCtrlOpCode::UBSE_MEM_NUMA_BORROW_RESP):
        case static_cast<uint32_t>(UbseMemRespCtrlOpCode::UBSE_MEM_COMMON_RETURN_RESP):
            return true;
        default:
            return false;
    }
}

// In hierarchical CLOS, reply directly to same-group agents without consulting the global topology.
// For other groups, forward via the request node's cascade master and fail closed if it cannot be resolved.
static UbseResult NeedForwardRespToCascadeMaster(const std::string& requestNodeId, const std::string& currNodeId,
                                                 std::string& cascadeMasterNodeId, bool& needForward)
{
    cascadeMasterNodeId.clear();
    needForward = false;
    if (!adapter_plugins::smbios::UbseSmbios::GetInstance().IsClosType() ||
        !nodeController::UbseNodeController::GetInstance().IsHierarchical()) {
        return UBSE_OK;
    }
    if (requestNodeId.empty()) {
        UBSE_LOG_ERROR << "Request node ID is empty.";
        return UBSE_ERROR;
    }
    if (requestNodeId == currNodeId) {
        return UBSE_OK;
    }
    const auto reqNode = nodeMgr::GetUbseNodeById(requestNodeId);
    if (reqNode.nodeId.empty()) {
        UBSE_LOG_ERROR << "Unknown request node, requestNodeId=" << requestNodeId;
        return UBSE_ERROR;
    }
    const auto currNode = nodeMgr::GetUbseNodeById(currNodeId);
    if (!currNode.nodeId.empty() && reqNode.groupId != 0 && reqNode.groupId == currNode.groupId) {
        return UBSE_OK;
    }
    if (UbseGetCascadeMasterNodeIdByAgentNodeId(requestNodeId, cascadeMasterNodeId) != UBSE_OK ||
        cascadeMasterNodeId.empty()) {
        UBSE_LOG_ERROR << "Failed to get cascade master, requestNodeId=" << requestNodeId;
        return UBSE_ERROR;
    }
    needForward = (cascadeMasterNodeId != currNodeId);
    return UBSE_OK;
}

// 借用/归还结果通知经级联主转发（全局主→级联主）：
// agent的HA校验只放行本地主消息，全局主直发跨组agent会被拒收，需先发级联主，
// 由级联主以原opcode异步转发给发起agent。SYNC_SUCCESS 仅表示校验通过且任务已入队，
// 不表示 agent 已收到通知；SYNC_FAILED 触发全局主重试。
static UbseResult SendOperationRespToCascadeMaster(const std::shared_ptr<UbseComModule>& comModule,
                                                   const std::string& cascadeMasterNodeId, uint32_t forwardOpCode,
                                                   const UbseMemOperationResp& resp)
{
    UbseMemOperationRespForwardSimpoPtr ptr = new (std::nothrow) UbseMemOperationRespForwardSimpo();
    if (ptr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr, requestId=" << resp.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    ptr->SetForwardOpCode(forwardOpCode);
    ptr->SetUbseMemOperationResp(resp);
    UbseMemCallbackMessagePtr callbackResp = new (std::nothrow) UbseMemCallbackMessage();
    if (callbackResp == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr, requestId=" << resp.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    auto ubseResponsePtr = UbseBaseMessage::Convert<UbseMemCallbackMessage>(callbackResp);
    SendParam sendParam(cascadeMasterNodeId, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP),
                        static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_BORROW_RESULT_NOTIFY_TO_CASCADE));
    UbseResult ret = UBSE_ERROR;
    for (int i = 0; i < RPC_RETRY_TIMES; ++i) {
        callbackResp->data.clear();
        ret = comModule->RpcSend(sendParam, ptr, ubseResponsePtr);
        if (ret == UBSE_OK && callbackResp->data == SYNC_SUCCESS) {
            UBSE_LOG_INFO << "Cascade master accepted resp forward, name=" << resp.name
                          << ", cascadeMasterNodeId=" << cascadeMasterNodeId << ", requestNodeId=" << resp.requestNodeId
                          << ", requestId=" << resp.requestId;
            return UBSE_OK;
        }
        if (ret == UBSE_OK) {
            UBSE_LOG_ERROR << "Cascade master rejected or failed to enqueue resp forward, name=" << resp.name
                           << ", cascadeMasterNodeId=" << cascadeMasterNodeId
                           << ", requestNodeId=" << resp.requestNodeId << ", requestId=" << resp.requestId
                           << ", respData=" << callbackResp->data;
            ret = UBSE_ERROR;
        }
    }
    UBSE_LOG_ERROR << "Failed to send resp via cascade master, name=" << resp.name
                   << ", cascadeMasterNodeId=" << cascadeMasterNodeId << ", requestNodeId=" << resp.requestNodeId
                   << ", requestId=" << resp.requestId;
    return ret;
}

uint32_t BuildOperationRespWhenFail(UbseMemOperationResp& resp, const std::string& name,
                                    const std::string& requestNodeId, std::string errMsg, uint32_t errorCode,
                                    MemOperationType type)
{
    election::UbseRoleInfo currNodeInfo;
    if (election::UbseGetCurrentNodeInfo(currNodeInfo) != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get current node info, requestId=" << resp.requestId;
        return UBSE_ERROR;
    }
    if (currNodeInfo.nodeRole != election::ELECTION_ROLE_MASTER) {
        UBSE_LOG_WARN << "currNode is not master, stop send response";
        return UBSE_ERROR;
    }
    UBSE_LOG_INFO << "Build response when fail, name=" << name << ", type=" << static_cast<uint32_t>(type)
                  << ", requestId=" << resp.requestId;
    auto comModule = UbseContext::GetInstance().GetModule<UbseComModule>();
    if (comModule == nullptr) {
        UBSE_LOG_ERROR << "Failed to get com module.";
        return UBSE_ERROR_NULLPTR;
    }
    UBSE_LOG_ERROR << errMsg << ", requestId=" << resp.requestId;
    resp.errMsg = errMsg;
    resp.name = name;
    resp.requestNodeId = requestNodeId;
    // 兜底：调用方可能以 errorCode=0 传入（对象中间态未携带错误码），失败响应必须携带明确非零错误码
    if (errorCode == 0) {
        UBSE_LOG_WARN << "Fail response built with errorCode=0, name=" << name << ", requestId=" << resp.requestId;
    }
    resp.errorCode = (errorCode != 0) ? errorCode : UBSE_ERROR;
    SendParam sendParam(resp.requestNodeId, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP),
                        static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_BORROW_RESULT_NOTIFY));
    if (IsSdkRequest(resp.requestId)) {
        SendParamSwitcher(type, sendParam);
    }
    // Hierarchical CLOS: forward through the cascade master (see SendOperationRespToCascadeMaster).
    std::string cascadeMasterNodeId;
    bool needForward = false;
    if (NeedForwardRespToCascadeMaster(resp.requestNodeId, currNodeInfo.nodeId, cascadeMasterNodeId, needForward) !=
        UBSE_OK) {
        return UBSE_ERROR;
    }
    if (needForward) {
        return SendOperationRespToCascadeMaster(comModule, cascadeMasterNodeId, sendParam.GetOpCode(), resp);
    }
    UbseMemOperationRespSimpoPtr ptr = new (std::nothrow) UbseMemOperationRespSimpo();
    if (ptr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr, requestId=" << resp.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    ptr->SetUbseMemOperationResp(resp);
    UbseBaseMessagePtr ubseResponsePtr = new (std::nothrow) UbseMemCallbackMessage();
    if (ubseResponsePtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr, requestId=" << resp.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    UbseResult ret = UBSE_OK;
    for (int i = 0; i < RPC_RETRY_TIMES; ++i) {
        ret = comModule->RpcSend(sendParam, ptr, ubseResponsePtr);
        if (ret == UBSE_OK) {
            UBSE_LOG_INFO << "Success to send resp when action is successful, name=" << resp.name
                          << ", requestId=" << resp.requestId;
            return ret;
        }
    }
    UBSE_LOG_ERROR << "Failed to send resp, name=" << resp.name << ", requestId=" << resp.requestId;
    return ret;
}

uint32_t BuildOperationRespWhenSuccess(UbseMemOperationResp& resp, UbseResult errorCode, MemOperationType type)
{
    election::UbseRoleInfo currNodeInfo;
    if (election::UbseGetCurrentNodeInfo(currNodeInfo) != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to get current node info, requestId=" << resp.requestId;
        return UBSE_ERROR;
    }
    if (currNodeInfo.nodeRole != election::ELECTION_ROLE_MASTER) {
        UBSE_LOG_WARN << "currNode is not master, stop send response";
        return UBSE_ERROR;
    }
    auto comModule = UbseContext::GetInstance().GetModule<UbseComModule>();
    if (comModule == nullptr) {
        UBSE_LOG_ERROR << "Failed to get com module, requestId=" << resp.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    resp.errorCode = errorCode;
    SendParam sendParam(resp.requestNodeId, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP),
                        static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_BORROW_RESULT_NOTIFY));
    if (IsSdkRequest(resp.requestId)) {
        resp.errorCode = UBSE_OK;
        SendParamSwitcher(type, sendParam);
    }
    // Hierarchical CLOS: forward through the cascade master (see SendOperationRespToCascadeMaster).
    std::string cascadeMasterNodeId;
    bool needForward = false;
    if (NeedForwardRespToCascadeMaster(resp.requestNodeId, currNodeInfo.nodeId, cascadeMasterNodeId, needForward) !=
        UBSE_OK) {
        return UBSE_ERROR;
    }
    if (needForward) {
        return SendOperationRespToCascadeMaster(comModule, cascadeMasterNodeId, sendParam.GetOpCode(), resp);
    }
    UbseMemOperationRespSimpoPtr ptr = new (std::nothrow) UbseMemOperationRespSimpo();
    if (ptr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr, requestId=" << resp.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    ptr->SetUbseMemOperationResp(resp);
    UbseBaseMessagePtr ubseResponsePtr = new (std::nothrow) UbseMemCallbackMessage();
    if (ubseResponsePtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr, requestId=" << resp.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    UbseResult ret = UBSE_OK;
    for (int i = 0; i < RPC_RETRY_TIMES; ++i) {
        ret = comModule->RpcSend(sendParam, ptr, ubseResponsePtr);
        if (ret == UBSE_OK) {
            UBSE_LOG_INFO << "Success to send resp when action is successful, name=" << resp.name
                          << ", requestId=" << resp.requestId;
            return ret;
        }
    }
    UBSE_LOG_ERROR << "Failed to send resp, name=" << resp.name << ", requestId=" << resp.requestId;
    return ret;
}

void InitializeResponse(const UbseMemReturnReq& req, UbseMemOperationResp& resp)
{
    resp.name = req.name;
    resp.requestNodeId = req.requestNodeId;
    resp.requestId = req.requestId;
}

UbseResult CascadeMasterForwardBorrowResultNotifyToAgent(uint32_t forwardOpCode, const UbseMemOperationResp& memResp)
{
    if (!IsAllowedBorrowResultNotifyForwardOpCode(forwardOpCode)) {
        UBSE_LOG_ERROR << "Disallowed borrow result notify forwardOpCode=" << forwardOpCode
                       << ", requestNodeId=" << memResp.requestNodeId << ", requestId=" << memResp.requestId;
        return UBSE_ERROR;
    }
    if (memResp.requestNodeId.empty()) {
        UBSE_LOG_ERROR << "Borrow result notify forward message has empty requestNodeId, requestId="
                       << memResp.requestId;
        return UBSE_ERROR;
    }
    auto comModule = UbseContext::GetInstance().GetModule<UbseComModule>();
    if (comModule == nullptr) {
        UBSE_LOG_ERROR << "Failed to get com module, requestId=" << memResp.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    UbseMemOperationRespSimpoPtr ptr = new (std::nothrow) UbseMemOperationRespSimpo();
    if (ptr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr, requestId=" << memResp.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    ptr->SetUbseMemOperationResp(memResp);
    UbseBaseMessagePtr ubseResponsePtr = new (std::nothrow) UbseMemCallbackMessage();
    if (ubseResponsePtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new ptr, requestId=" << memResp.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    // This node is the agent's local master.
    SendParam sendParam(memResp.requestNodeId, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP),
                        static_cast<uint16_t>(forwardOpCode));
    UbseResult ret = UBSE_ERROR;
    for (int i = 0; i < RPC_RETRY_TIMES; ++i) {
        ret = comModule->RpcSend(sendParam, ptr, ubseResponsePtr);
        if (ret == UBSE_OK) {
            UBSE_LOG_INFO << "Success to forward borrow result notify, name=" << memResp.name
                          << ", requestNodeId=" << memResp.requestNodeId << ", requestId=" << memResp.requestId;
            return ret;
        }
    }
    UBSE_LOG_ERROR << "Failed to forward borrow result notify, name=" << memResp.name
                   << ", requestNodeId=" << memResp.requestNodeId << ", requestId=" << memResp.requestId
                   << ", forwardOpCode=" << forwardOpCode << ", " << FormatRetCode(ret);
    return ret;
}

void SetMamiImportInfoByDecoderParam(const std::pair<uint32_t, uint32_t>& chipDiePair,
                                     const decoder::utils::ImportDecoderParam& importDecoderParam,
                                     UbseMamiMemImportInfo& mamiImportInfo)
{
    mamiImportInfo.ubpuId = chipDiePair.first;
    mamiImportInfo.iouId = chipDiePair.second;
    mamiImportInfo.importType = importDecoderParam.importType;
    mamiImportInfo.decoderId = importDecoderParam.decoderIdx;
    mamiImportInfo.handle = importDecoderParam.handle;
    mamiImportInfo.flag = importDecoderParam.flag;
    mamiImportInfo.lb = 0;
}

void SetMamiImportInfoByExportInfo(const UbseMemObmmInfo& exportInfo, UbseMamiMemImportInfo& mamiImportInfo)
{
    mamiImportInfo.size = exportInfo.desc.length;
    mamiImportInfo.tokenId = exportInfo.desc.tokenid;
    mamiImportInfo.dstCNA = exportInfo.desc.dcna;
    mamiImportInfo.uba = exportInfo.desc.addr;
    mamiImportInfo.marId = exportInfo.desc.marId;
}

void SetDecoderLocByMamiImportInfo(const UbseMamiMemImportInfo& mamiImportInfo, service::mem::DecoderEntryLoc& loc)
{
    loc.ubpuId = mamiImportInfo.ubpuId;
    loc.iouId = mamiImportInfo.iouId;
    loc.decoderId = mamiImportInfo.decoderId;
    loc.marId = mamiImportInfo.marId;
}

UbseResult AddDecoderEntryByPreOnline(const service::mem::DecoderEntryLoc& loc, UbseMamiMemImportInfo& mamiImportInfo,
                                      UbseMemImportStatus& status,
                                      const ubse::adapter_plugins::mti::UbseDecoderTrustRingData& trustRingData)
{
    UbseMamiMemImportResult importResult{};
    auto res = decoder::utils::UbseMemPrehandleManager::GetInstance().GetPreHandleByDcna(loc, mamiImportInfo.dstCNA,
                                                                                         importResult);
    if (res != UBSE_OK) {
        UBSE_LOG_ERROR << "all hanlde is used, preImport size is not enough";
        return res;
    }
    mamiImportInfo.handle = importResult.handle;
    res = adapter_plugins::mti::UbseMtiInterface::GetInstance().AddDecoderEntry(mamiImportInfo, importResult,
                                                                                trustRingData);
    if (res != UBSE_OK) {
        mamiImportInfo.handle = 0;
        UBSE_LOG_ERROR << "ImportToAddDecoderEntry failed";
        return res;
    }
    importResult.staticHandle = mamiImportInfo.handle;
    status.decoderResult.emplace_back(importResult);
    return UBSE_OK;
}

UbseResult ImportToAddDecoderEntry(const std::pair<uint32_t, uint32_t>& chipDiePair,
                                   const std::vector<UbseMemObmmInfo>& exportObmmInfo,
                                   const decoder::utils::ImportDecoderParam& importDecoderParam,
                                   UbseMemImportStatus& status)
{
    status.decoderResult.clear();
    UbseMamiMemImportInfo mamiImportInfo{};
    SetMamiImportInfoByDecoderParam(chipDiePair, importDecoderParam, mamiImportInfo);
    service::mem::DecoderEntryLoc loc{};
    SetDecoderLocByMamiImportInfo(mamiImportInfo, loc);
    if (importDecoderParam.isHighSafety &&
        exportObmmInfo.size() != importDecoderParam.trustRingData.lendSignedDatas.size()) {
        UBSE_LOG_ERROR << "The size of of signed data is illegal.";
        return UBSE_ERROR;
    }
    bool usePreOnline = IsPreOnLineEnable();
    for (int i = 0; i < exportObmmInfo.size(); i++) {
        std::optional<UbseSignTokenBucket::TokenGuard> token;
        if (IsHighSafety()) {
            token.emplace(UbseSignTokenBucket::GetInstance().Acquire());
        }
        SetMamiImportInfoByExportInfo(exportObmmInfo[i], mamiImportInfo);
        UbseMamiMemImportResult importResult{};
        ubse::adapter_plugins::mti::UbseDecoderTrustRingData trustRingData{importDecoderParam.isHighSafety};
        if (importDecoderParam.isHighSafety) {
            trustRingData.trustRingId = importDecoderParam.trustRingData.trustRingId;
            trustRingData.signedData = importDecoderParam.trustRingData.lendSignedDatas[i];
            trustRingData.type = importDecoderParam.type;
        }
        if (usePreOnline && importDecoderParam.type == decoder::utils::DecoderBorrowType::NUMA) {
            auto res = AddDecoderEntryByPreOnline(loc, mamiImportInfo, status, trustRingData);
            if (res == UBSE_OK) {
                continue;
            }
            usePreOnline = false;
            UBSE_LOG_ERROR << "PreImportToAddDecoderEntry failed, use normal preImport";
        }
        int retry = 3;
        uint32_t res = TryCleanResidualDecoderEntry(chipDiePair.first, chipDiePair.second, mamiImportInfo.marId,
                                                    importDecoderParam.decoderIdx);
        if (res != UBSE_OK) {
            UBSE_LOG_ERROR << "Delete residual decoder entry failed";
            return res;
        }
        while (retry > 0) {
            res = UbseMtiInterface::GetInstance().AddDecoderEntry(mamiImportInfo, importResult, trustRingData);
            if (res == UBSE_OK) {
                break;
            }
            retry--;
        }
        if (res != UBSE_OK) {
            UBSE_LOG_ERROR << "ImportToAddDecoderEntry failed";
            return res;
        }
        status.decoderResult.emplace_back(importResult);
    }
    UBSE_LOG_INFO << "Add decoder entry, marId=" << mamiImportInfo.marId << ", dstCNA=" << mamiImportInfo.dstCNA
                  << ", flag=" << mamiImportInfo.flag;
    return UBSE_OK;
}

static bool IsRetryableHttpError(uint32_t errCode)
{
    return errCode == UBSE_HTTP_ERROR_CONNECTION || errCode == UBSE_HTTP_ERROR_CONNECTION_TIMEOUT ||
           errCode == UBSE_HTTP_ERROR_READ || errCode == UBSE_HTTP_ERROR_WRITE ||
           errCode == UBSE_HTTP_ERROR_SSL_CONNECTION || errCode == UBSE_HTTP_ERROR_PROXY_CONNECTION;
}

void UnimportToDelDecoderEntry(const std::pair<uint32_t, uint32_t>& chipDiePair, UbseMemImportStatus& status,
                               uint8_t decoderId)
{
    std::vector<UbseMamiMemImportResult> failedDecoderResult{};
    for (const auto& decoderVal : status.decoderResult) {
        UbseMamiMemWithdraw mamiDelInfo{chipDiePair.first, chipDiePair.second, decoderVal.marId, decoderId,
                                        decoderVal.handle};
        int retry = 3;
        auto res = UBSE_OK;
        while (retry > 0) {
            res = adapter_plugins::mti::UbseMtiInterface::GetInstance().DeleteDecoderEntry(mamiDelInfo);
            if (res == UBSE_OK) {
                break;
            }
            if (!IsRetryableHttpError(res)) {
                break;
            }
            retry--;
            sleep(1);
        }
        if (res != UBSE_OK) {
            UBSE_LOG_ERROR << "UnimportToDelDecoderEntry failed, handle=" << decoderVal.handle
                           << ", hpa=" << decoderVal.hpa << ", marId=" << decoderVal.marId;
            failedDecoderResult.push_back(decoderVal);
            AddToResidualDecoderSet(chipDiePair.first, chipDiePair.second, decoderVal.marId, decoderId,
                                    decoderVal.handle);
        }
    }

    status.decoderResult = failedDecoderResult;
}

uint32_t AgentInvalidateDecoderEntry(uint32_t attachSocketId, UbseMemImportStatus& status, uint8_t decoderId)
{
    std::pair<uint32_t, uint32_t> chipDiePair{attachSocketId, attachSocketId};
    auto res = decoder::utils::MemDecoderUtils::GetChipAndDieId(attachSocketId, chipDiePair);
    if (res != UBSE_OK) {
        UBSE_LOG_ERROR << "GetChipAndDieId failed, decoderId=" << decoderId;
        return res;
    }
    for (auto& decoderVal : status.decoderResult) {
        if (decoderVal.valid) {
            continue;
        }
        UbseMamiMemWithdraw mamiDelInfo{chipDiePair.first, chipDiePair.second, decoderVal.marId, decoderId,
                                        decoderVal.handle};
        auto res = adapter_plugins::mti::UbseMtiInterface::GetInstance().InvalidateDecoderEntry(mamiDelInfo);
        if (res != UBSE_OK) {
            UBSE_LOG_ERROR << "InvalidateDecoderEntry failed, handle=" << decoderVal.handle
                           << ", hpa=" << decoderVal.hpa << ", marId=" << decoderVal.marId;
            return res;
        }
        decoderVal.valid = true;
    }
    return res;
}

UbseMemStage GetMemStageByShareImportObjState(const UbseMemShareBorrowImportObj& importObj, const bool& importObjExist)
{
    if (!importObjExist) {
        return UbseMemStage::UBSE_NOT_EXIST;
    }
    if (importObj.status.state == UBSE_MEM_IMPORT_RUNNING) {
        return UbseMemStage::UBSE_CREATING;
    }

    if (importObj.status.state == UBSE_MEM_IMPORT_DESTROYING) {
        return UbseMemStage::UBSE_DELETING;
    }

    return UbseMemStage::UBSE_EXIST;
}

void InitAgentMaxWaitTime(uint32_t timeout)
{
    MAX_WAIT_TIME = timeout;
}

uint32_t GetWaitTimeOut()
{
    return MAX_WAIT_TIME;
}

bool CheckMemBelongToReqUds(const UbseUdsInfo& memUds, const UbseUdsInfo& reqUds)
{
    if (!memUds.username.empty()) {
        return memUds.username == reqUds.username;
    }
    return memUds.uid == reqUds.uid;
}

bool isRequestNodeIdValid(const std::string& realRequestNodeId, const std::vector<std::string>& roleIds)
{
    for (const auto& roleId : roleIds) {
        if (!roleId.empty() && (roleId == realRequestNodeId)) {
            return true;
        }
    }
    return false;
}

bool CheckHasMemOwnerPermission(const UbseUdsInfo& memUds, const UbseUdsInfo& reqUds,
                                const std::string& realRequestNodeId, const std::vector<std::string>& commonRoleIds)
{
    if (!CheckMemBelongToReqUds(memUds, reqUds)) {
        return false;
    }
    return isRequestNodeIdValid(realRequestNodeId, commonRoleIds);
}

bool CheckHasRootPermission(const UbseUdsInfo& reqUds, const std::string& realRequestNodeId,
                            const std::vector<std::string>& rootRoleIds)
{
    if (reqUds.username == "root" || reqUds.username == "ubse" || reqUds.uid == 0) {
        if (isRequestNodeIdValid(realRequestNodeId, rootRoleIds)) {
            return true;
        }
    }
    return false;
}

bool CheckCommonReturnPermission(const UbseUdsInfo& memUds, const UbseUdsInfo& reqUds,
                                 const std::string& realRequestNodeId, const std::string& importNodeId,
                                 const std::string& exportNodeId)
{
    if (realRequestNodeId.empty()) {
        return false;
    }
    std::string masterId;
    if (ubse::election::UbseGetMasterNodeId(masterId) != UBSE_OK) {
        return false;
    }
    std::vector<std::string> commonRoleIds{importNodeId, exportNodeId};
    if (CheckHasMemOwnerPermission(memUds, reqUds, realRequestNodeId, commonRoleIds)) {
        return true;
    }
    std::vector<std::string> rootRoleIds{masterId, importNodeId};
    if (CheckHasRootPermission(reqUds, realRequestNodeId, rootRoleIds)) {
        return true;
    }
    return false;
}

bool CheckShareReturnPermission(const UbseUdsInfo& memUds, const UbseUdsInfo& reqUds,
                                const std::string& realRequestNodeId, const UbseShmRegionDesc& shareRegion)
{
    std::string masterId;
    if (ubse::election::UbseGetMasterNodeId(masterId) != UBSE_OK) {
        return false;
    }
    std::vector<std::string> commonRoleIds{};
    for (const auto& node : shareRegion.nodelist) {
        commonRoleIds.push_back(node.nodeId);
    }
    if (isRequestNodeIdValid(realRequestNodeId, commonRoleIds)) {
        return true;
    }
    std::vector<std::string> rootRoleIds{masterId};
    if (CheckHasRootPermission(reqUds, realRequestNodeId, rootRoleIds)) {
        return true;
    }
    return false;
}

bool CheckShareDetachPermission(const UbseUdsInfo& memUds, const UbseUdsInfo& reqUds,
                                const std::string& realRequestNodeId, const std::string& importNodeId)
{
    std::vector<std::string> commonRoleIds{importNodeId};
    if (CheckHasMemOwnerPermission(memUds, reqUds, realRequestNodeId, commonRoleIds)) {
        return true;
    }
    std::string masterId;
    if (ubse::election::UbseGetMasterNodeId(masterId) != UBSE_OK) {
        return false;
    }
    std::vector<std::string> rootRoleIds{masterId, importNodeId};
    if (CheckHasRootPermission(reqUds, realRequestNodeId, rootRoleIds)) {
        return true;
    }
    return false;
}

uint32_t WaitInitLedgerSuccess(const std::string& importNode)
{
    auto nodeInfo = nodeController::UbseNodeController::GetInstance().GetNodeById(importNode);
    if (nodeInfo.nodeId.empty()) {
        UBSE_LOG_ERROR << "nodeId:" << importNode << "is not found";
        return UBSE_ERR_NODE_NOT_EXIST;
    }
    if (UbseInitLedgerState::GetInstance().WaitInitLedgerDone(importNode, MAX_WAIT_TIME_MS)) {
        return UBSE_OK;
    }
    nodeInfo = nodeController::UbseNodeController::GetInstance().GetNodeById(importNode);
    UBSE_LOG_WARN << "nodeId=" << importNode << ", state=" << static_cast<int32_t>(nodeInfo.clusterState);
    return UBSE_MEMCONTROLLER_ERROR_PAR_SUCCESS;
}
} // namespace ubse::mem::controller
