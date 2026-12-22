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

#include "ubse_mem_controller_common_api.hpp"

#include <unistd.h>

#include "ubse_com_module.h"
#include "ubse_context.h"
#include "ubse_election.h"
#include "ubse_election_module.h"
#include "ubse_logger.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_rpc_processor.h"
#include "ubse_smbios.h"
#include "traits/ubse_obj_traits.hpp"

// 运行层级：多层共用（LocalMaster / CascadeMaster 与 Agent）
// 职责与流向：主节点向执行侧下发对象，执行侧向主节点回告执行结果。

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");
using namespace ubse::utils;
using namespace common::def;
using namespace adapter_plugins::mmi;

namespace {
UbseResult GetCallbackMasterNodeId(std::string& masterId)
{
    if (!adapter_plugins::smbios::UbseSmbios::GetInstance().IsClosType()) {
        return election::UbseGetMasterNodeId(masterId);
    }
    // CLOS agent 回告本组级联主，由级联主维护全量账本并上报全局主。
    auto electionModule = context::UbseContext::GetInstance().GetModule<election::UbseElectionModule>();
    if (electionModule == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    election::Node localMaster{};
    auto ret = electionModule->GetLocalMasterNode(localMaster);
    if (ret != UBSE_OK) {
        return ret;
    }
    if (localMaster.id.empty()) {
        return UBSE_ERR_NODE_NOT_EXIST;
    }
    masterId = localMaster.id;
    return UBSE_OK;
}

template <class Obj>
UbseResult MasterSendObj(const std::shared_ptr<com::UbseComModule>& comModule, com::SendParam& sendParam,
                         typename traits::ObjTraits<Obj>::RefSimpoType& ptr, UbseBaseMessagePtr& ubseResponsePtr,
                         const Obj& borrowObj)
{
    auto ret = UBSE_OK;
    for (uint32_t i = 0; i < SEND_RETRY_TIMES; i++) {
        ret = comModule->RpcSend(sendParam, ptr, ubseResponsePtr);
        if (ret == UBSE_OK) {
            UBSE_LOG_INFO << "Success to send obj, name=" << borrowObj.req.name
                          << ", requestNodeId=" << borrowObj.req.requestNodeId
                          << ", requestId=" << borrowObj.req.requestId;
            return UBSE_OK;
        }
        UBSE_LOG_ERROR << "Failed to send obj, name=" << borrowObj.req.name
                       << ", requestNodeId=" << borrowObj.req.requestNodeId << ", requestId=" << borrowObj.req.requestId
                       << ", attempt=" << (i + 1) << "/" << SEND_RETRY_TIMES;
        if (i + 1 < SEND_RETRY_TIMES) {
            sleep(SEND_RETRY_DURATION);
        }
    }
    UBSE_LOG_ERROR << "Failed to send obj, name=" << borrowObj.req.name
                   << ", requestNodeId=" << borrowObj.req.requestNodeId << ", requestId=" << borrowObj.req.requestId;
    return ret;
}

template <class Obj>
UbseResult AgentSendObj(const std::shared_ptr<com::UbseComModule>& comModule, com::SendParam& sendParam,
                        typename traits::ObjTraits<Obj>::RefSimpoType& ptr, UbseBaseMessagePtr& ubseResponsePtr,
                        const Obj& borrowObj)
{
    const uint32_t maxRetryTimes = GetWaitTimeOut() / SEND_RETRY_DURATION;
    auto ret = UBSE_ERROR;
    uint32_t retryCount = 0;
    while (ret != UBSE_OK && retryCount < maxRetryTimes) {
        std::string masterId{};
        ret = GetCallbackMasterNodeId(masterId);
        if (ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Get callback master nodeId failed, name=" << borrowObj.req.name
                           << ", requestId=" << borrowObj.req.requestId << ", " << log::FormatRetCode(ret);
            retryCount++;
            sleep(SEND_RETRY_DURATION);
            continue;
        }
        sendParam.SetRemoteId(masterId);
        ret = comModule->RpcSend(sendParam, ptr, ubseResponsePtr);
        if (ret == UBSE_OK) {
            break;
        }
        retryCount++;
        sleep(SEND_RETRY_DURATION);
        UBSE_LOG_ERROR << "Send obj to master failed, name=" << borrowObj.req.name
                       << ", requestNodeId=" << borrowObj.req.requestNodeId << ", requestId=" << borrowObj.req.requestId
                       << ", masterNodeId=" << sendParam.GetRemoteId() << ", " << log::FormatRetCode(ret);
    }
    return ret;
}

template <class Obj, class Sender>
UbseResult SendObjMessage(const std::string& nodeId, const Obj& borrowObj,
                          com::UbseMemBorrowCallbackOpCode opCode, Sender send)
{
    using namespace ubse::mem::traits;
    auto comModule = context::UbseContext::GetInstance().GetModule<com::UbseComModule>();
    if (comModule == nullptr) {
        UBSE_LOG_ERROR << "Failed to get comModule, requestId=" << borrowObj.req.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    com::SendParam sendParam(nodeId, static_cast<uint16_t>(ObjTraits<Obj>::MODULE_CODE),
                             static_cast<uint16_t>(opCode));
    auto ptr = MakeRef<typename ObjTraits<Obj>::SimpoType>();
    if (ptr == nullptr) {
        UBSE_LOG_ERROR << "Failed to make ptr, requestId=" << borrowObj.req.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    ObjTraits<Obj>::ToSimpo(*ptr.Get(), borrowObj);
    UbseBaseMessagePtr ubseResponsePtr = new (std::nothrow) UbseMemCallbackMessage();
    if (ubseResponsePtr == nullptr) {
        UBSE_LOG_ERROR << "Failed to new response ptr, requestId=" << borrowObj.req.requestId;
        return UBSE_ERROR_NULLPTR;
    }
    return send(comModule, sendParam, ptr, ubseResponsePtr, borrowObj);
}
} // namespace

template <class Obj>
UbseResult SendObjToExecutor(const std::string& nodeId, const Obj& borrowObj)
{
    return SendObjMessage(nodeId, borrowObj, traits::ObjTraits<Obj>::EXECUTE_OP_CODE, MasterSendObj<Obj>);
}

template <class Obj>
UbseResult ReportObjResultToMaster(const Obj& borrowObj)
{
    // 回告时每次重试前动态解析主节点，选举切换窗口内可跟随新主。
    return SendObjMessage({}, borrowObj, traits::ObjTraits<Obj>::OP_CODE, AgentSendObj<Obj>);
}

// 显式实例化：类型清单见 UBSE_MEM_OBJ_TYPES
#define UBSE_INSTANTIATE_SEND_OBJ(ObjType)                                             \
    template UbseResult SendObjToExecutor<ObjType>(const std::string&, const ObjType&); \
    template UbseResult ReportObjResultToMaster<ObjType>(const ObjType&);
UBSE_MEM_OBJ_TYPES(UBSE_INSTANTIATE_SEND_OBJ)
#undef UBSE_INSTANTIATE_SEND_OBJ

} // namespace ubse::mem::controller
