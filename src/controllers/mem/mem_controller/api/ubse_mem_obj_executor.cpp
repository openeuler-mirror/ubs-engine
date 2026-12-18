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

#include "ubse_mem_obj_executor.hpp"
#include "traits/ubse_mem_obj_executor_traits.hpp"
#include "traits/ubse_obj_traits.hpp"

#include <shared_mutex>

#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_logger_audit.h"
#include "ubse_mem_advice.h"
#include "ubse_mem_controller_api_common.h"
#include "ubse_mem_sign_verifier.h"
#include "src/controllers/mem/mem_decoder_utils/ubse_mem_decoder_utils.h"

// 运行层级：Agent（逻辑履行角色），FD 的 AdviceSendFailed 见 ubse_mem_controller_fd_api.cpp
// 职责与流向：执行编解码和 MMI 操作，实现 NUMA、ADDR 的 CallbackPolicy::AdviceSendFailed。

namespace ubse::obj::executor {
UBSE_DEFINE_THIS_MODULE("ubse");
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::log;
using namespace ubse::mem::controller;

namespace {
// RUNNING 导入：解码器表项 + MMI 导入；钩子保留各类型的中间落账和失败清理时机。
template <class Obj, class AfterDecoder, class OnMmiFailure>
UbseResult DoImport(Obj& importObj, const std::string& adviceNodeId, AfterDecoder afterDecoder,
                    OnMmiFailure onMmiFailure)
{
    using Traits = traits::ImportTraits<Obj>;
    const std::string& name = importObj.req.name;
    const std::string& requestNodeId = adviceNodeId;
    if (importObj.algoResult.exportNumaInfos.empty()) {
        UBSE_LOG_ERROR << Traits::MISSING_NUMA_MESSAGE << name;
        BorrowFailedAdvice({MemFault::BORROW_FAULT_IMPORT_INTERNAL, name, Traits::MEM_TYPE, Traits::GetSize(importObj),
                            "", Traits::GetAdviceImportNodeId(importObj, adviceNodeId),
                            Traits::GetAdviceRequestNodeId(importObj, adviceNodeId)});
        return UBSE_ERR_INTERNAL;
    }
    std::string exportNodeId = Traits::GetExportNodeId(importObj);
    std::pair<uint32_t, uint32_t> chipDiePair{};
    std::pair<uint32_t, uint32_t> remoteChipDiePair{};
    auto res = mem::decoder::utils::MemDecoderUtils::GetChipAndDieId(importObj.algoResult.attachSocketId, chipDiePair);
    res |= mem::decoder::utils::MemDecoderUtils::GetChipAndDieId(importObj.algoResult.exportNumaInfos[0].socketId,
                                                                 remoteChipDiePair);
    if (res != UBSE_OK) {
        UBSE_LOG_ERROR << "GetChipAndDieId by socketId failed";
        BorrowFailedAdvice({MemFault::BORROW_FAULT_IMPORT_INTERNAL, name, Traits::MEM_TYPE, Traits::GetSize(importObj),
                            exportNodeId, Traits::GetAdviceImportNodeId(importObj, adviceNodeId),
                            Traits::GetAdviceRequestNodeId(importObj, adviceNodeId)});
        return UBSE_ERR_INTERNAL;
    }

    mem::decoder::utils::ImportDecoderParam importParam{};
    const uint8_t decoderId =
        mem::decoder::utils::MemDecoderUtils::GetDecoderIdByPrivData(importObj.req.ubseMemPrivData);
    Traits::ConfigureDecoder(importParam, importObj);
    importParam.decoderIdx = decoderId;
    importParam.isHighSafety = IsHighSafety();
    importParam.trustRingData = importObj.req.trustRingData;
    importParam.type = Traits::DECODER_TYPE;
    {
        std::shared_lock lock(GetDecoderImportMutex());
        res = ImportToAddDecoderEntry(chipDiePair, importObj.exportObmmInfo, importParam, importObj.status);
        if (res != UBSE_OK) {
            UBSE_LOG_ERROR << "ImportToAddDecoderEntry failed, res=" << res
                           << ", requestId=" << importObj.req.requestId;
            BorrowFailedAdvice({MemFault::BORROW_DECODE_FAILED, name, Traits::MEM_TYPE, Traits::GetSize(importObj),
                                exportNodeId, Traits::GetAdviceImportNodeId(importObj, adviceNodeId),
                                Traits::GetAdviceRequestNodeId(importObj, adviceNodeId)});
            UnimportToDelDecoderEntry(chipDiePair, importObj.status, decoderId);
            return UBSE_ERR_INTERNAL;
        }
        importObj.req.trustRingData.ClearLendSignedDataMemory();
        afterDecoder(importObj);
    }
    if (auto ret = Traits::GetMmiResult(importObj); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to import, name=" << name << ", requestNodeId=" << requestNodeId
                       << ", requestId=" << importObj.req.requestId;
        const auto& failureNodeId = Traits::GetMmiFailureRequestNodeId(importObj, adviceNodeId);
        BorrowFailedAdvice({MemFault::BORROW_OBMM_IMPORT_FAILED, name, Traits::MEM_TYPE, Traits::GetSize(importObj),
                            exportNodeId, Traits::GetAdviceImportNodeId(importObj, adviceNodeId), failureNodeId});
        UnimportToDelDecoderEntry(chipDiePair, importObj.status, decoderId);
        onMmiFailure(importObj);
        return ret;
    }
    UBSE_LOG_INFO << Traits::SUCCESS_MESSAGE << name << ", requestId=" << importObj.req.requestId;
    UBSE_AUDIT_RUNTIME_ALLOC << name << " on Node: " << importObj.req.importNodeId << " " << Traits::AUDIT_NAME
                             << Traits::GetAuditSizeText(importObj) << Traits::AUDIT_SUFFIX;
    return UBSE_OK;
}

// DESTROYING 卸载导入：MMI 卸载 + 解码器表项删除。回调层负责幂等和最终账本状态。
template <class Obj, class BeforeMmi>
UbseResult DoUnImport(Obj& importObj, const std::string& adviceNodeId, BeforeMmi beforeMmi)
{
    using Traits = traits::UnImportTraits<Obj>;
    const std::string& name = importObj.req.name;
    std::string exportNodeId = Traits::GetExportNodeId(importObj);
    std::pair<uint32_t, uint32_t> chipDiePair{};
    auto res = mem::decoder::utils::MemDecoderUtils::GetChipAndDieId(importObj.algoResult.attachSocketId, chipDiePair);
    if (res != UBSE_OK) {
        UBSE_LOG_ERROR << "GetChipAndDieId by socketId failed, requestId=" << importObj.req.requestId;
        BorrowFailedAdvice({Traits::SOCKET_FAILURE_FAULT, name, Traits::MEM_TYPE, Traits::GetAdviceSize(importObj),
                            exportNodeId, Traits::GetAdviceImportNodeId(importObj, adviceNodeId),
                            Traits::GetAdviceRequestNodeId(importObj, adviceNodeId)});
        return UBSE_MEMCONTROLLER_ERROR_UNIMPORT_FAILED;
    }
    beforeMmi(importObj);
    if (auto ret = Traits::GetMmiResult(importObj); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to unimport, name=" << name << ", requestId=" << importObj.req.requestId;
        BorrowFailedAdvice({MemFault::RETURN_OBMM_IMPORT_FAILED, name, Traits::MEM_TYPE,
                            Traits::GetAdviceSize(importObj), exportNodeId,
                            Traits::GetAdviceImportNodeId(importObj, adviceNodeId),
                            Traits::GetAdviceRequestNodeId(importObj, adviceNodeId)});
        return ret;
    }
    UBSE_LOG_INFO << Traits::SUCCESS_MESSAGE << name << ", requestId=" << importObj.req.requestId;
    UBSE_AUDIT_RUNTIME_DEALLOC << name << " on Node: " << importObj.req.importNodeId << " " << Traits::AUDIT_NAME
                               << Traits::GetAuditSizeText(importObj) << Traits::AUDIT_SUFFIX;
    const uint8_t decoderId =
        mem::decoder::utils::MemDecoderUtils::GetDecoderIdByPrivData(importObj.req.ubseMemPrivData);
    UnimportToDelDecoderEntry(chipDiePair, importObj.status, decoderId);
    if (!importObj.status.decoderResult.empty()) {
        UBSE_LOG_ERROR << "UnimportToDelDecoderEntry failed, requestId=" << importObj.req.requestId;
    }
    return UBSE_OK;
}

// RUNNING 导出：MMI 导出 + 高安签名；回调层负责状态和账本。
template <class Obj>
UbseResult DoExport(Obj& exportObj, bool* signFailed = nullptr)
{
    using Traits = traits::ExportTraits<Obj>;
    const std::string& name = exportObj.req.name;
    if constexpr (Traits::CHECK_EXPORT_NUMA_INFO) {
        if (exportObj.algoResult.exportNumaInfos.empty()) {
            UBSE_LOG_ERROR << Traits::MISSING_NUMA_MESSAGE << name;
            BorrowFailedAdvice({MemFault::BORROW_FAULT_EXPORT_INTERNAL, name, Traits::MEM_TYPE,
                                Traits::GetSize(exportObj), "", Traits::GetAdviceImportNodeId(exportObj),
                                Traits::GetAdviceRequestNodeId(exportObj)});
            return UBSE_ERR_INTERNAL;
        }
    }
    std::string exportNodeId = Traits::GetExportNodeId(exportObj);
    if (auto ret = Traits::GetMmiResult(exportObj); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to export, name=" << name << ", requestNodeId=" << exportObj.req.requestNodeId
                       << ", requestId=" << exportObj.req.requestId;
        BorrowFailedAdvice({MemFault::BORROW_OBMM_EXPORT_FAILED, name, Traits::MEM_TYPE, Traits::GetSize(exportObj),
                            exportNodeId, Traits::GetAdviceImportNodeId(exportObj),
                            Traits::GetAdviceRequestNodeId(exportObj)});
        return ret;
    }
    UBSE_LOG_INFO << Traits::SUCCESS_MESSAGE << name << ", requestId=" << exportObj.req.requestId;
    UBSE_AUDIT_RUNTIME_ALLOC << name << " on Node: " << exportNodeId << " " << Traits::AUDIT_NAME
                             << Traits::GetAuditSizeText(exportObj) << Traits::AUDIT_SUFFIX;
    // 高安配置下签名并验签
    if (IsHighSafety()) {
        UbseExportSignReq trustReq{exportObj.req.trustRingData.reqSignedData, Traits::SIGN_TYPE};
        trustReq.exportObmmInfo = exportObj.status.exportObmmInfo;
        trustReq.trustRingId = exportObj.req.trustRingData.trustRingId;
        if (const auto ret = UbseMemSignVerifier::SignAndVerify(trustReq, exportObj.req.trustRingData.lendSignedDatas);
            ret != UBSE_OK) {
            UBSE_LOG_ERROR << "Failed to sign for lend information, " << FormatRetCode(ret);
            if (signFailed != nullptr) {
                *signFailed = true;
            }
            return Traits::OnSignFailure(exportObj, ret);
        }
    }
    exportObj.req.trustRingData.ClearReqSignedDataMemory();
    return UBSE_OK;
}

// DESTROYING 卸载导出：MMI 卸载；回调层负责状态和账本。
template <class Obj>
UbseResult DoUnExport(Obj& exportObj)
{
    using Traits = traits::UnExportTraits<Obj>;
    const std::string& name = exportObj.req.name;
    std::string exportNodeId = Traits::GetExportNodeId(exportObj);
    const auto logRequestId = Traits::GetLogRequestId(exportObj);
    if (auto ret = Traits::GetMmiResult(exportObj); ret != UBSE_OK) {
        UBSE_LOG_ERROR << "Failed to unexport name=" << name << ", requestId=" << logRequestId;
        BorrowFailedAdvice({MemFault::RETURN_OBMM_EXPORT_FAILED, name, Traits::MEM_TYPE,
                            Traits::GetAdviceSize(exportObj), exportNodeId, Traits::GetAdviceImportNodeId(exportObj),
                            Traits::GetAdviceRequestNodeId(exportObj)});
        return ret;
    }
    UBSE_LOG_INFO << Traits::SUCCESS_MESSAGE << name << ", requestId=" << logRequestId;
    UBSE_AUDIT_RUNTIME_DEALLOC << name << " on Node: " << exportNodeId << " " << Traits::AUDIT_NAME
                               << Traits::GetAuditSizeText(exportObj) << Traits::AUDIT_SUFFIX;
    return UBSE_OK;
}
// All import types (FD/NUMA/ADDR) persist staged ledger state inside GetDecoderImportMutex()
// immediately after decoder entry installation, and clean it up on MMI failure.
template <class Obj>
void StoreImportState(Obj& obj, UbseMemState state)
{
    using ObjTraits = mem::traits::ObjTraits<Obj>;
    obj.status.state = state;
    debt::UbseMemDebtLedger::GetInstance().GetDebtMap<Obj>().PutResource(ObjTraits::GetNodeId(obj),
                                                                         ObjTraits::GetKey(obj), obj);
}

template <class Obj>
UbseResult ExecuteImportObject(Obj& obj)
{
    using ObjTraits = mem::traits::ObjTraits<Obj>;
    if (obj.status.state == UBSE_MEM_IMPORT_RUNNING) {
        return DoImport(
            obj, obj.req.requestNodeId, [](auto& current) { StoreImportState(current, UBSE_MEM_IMPORT_RUNNING); },
            [](const auto& current) {
                debt::UbseMemDebtLedger::GetInstance().GetDebtMap<Obj>().RemoveResource(ObjTraits::GetNodeId(current),
                                                                                        ObjTraits::GetKey(current));
            });
    }
    if (obj.status.state != UBSE_MEM_IMPORT_DESTROYING) {
        return UBSE_OK;
    }
    const auto& adviceNodeId = std::is_same_v<Obj, UbseMemAddrBorrowImportObj> ? obj.req.importNodeId :
                                                                                 obj.req.requestNodeId;
    auto ret = DoUnImport(obj, adviceNodeId, [](auto& current) {
        if constexpr (std::is_same_v<Obj, UbseMemNumaBorrowImportObj>) {
            // NUMA writes UBSE_MEM_EXPORT_DESTROYING here; ObjCallBackContext sets the final state.
            StoreImportState(current, UBSE_MEM_EXPORT_DESTROYING);
        } else if constexpr (std::is_same_v<Obj, UbseMemFdBorrowImportObj> ||
                             std::is_same_v<Obj, UbseMemAddrBorrowImportObj>) {
            StoreImportState(current, UBSE_MEM_IMPORT_DESTROYING);
        } else {
            static_assert(!std::is_same_v<Obj, Obj>, "Unsupported import object type in ExecuteImportObject");
        }
    });
    if (ret != UBSE_OK) {
        auto& failedCount = traits::ImportTraits<Obj>::FailedCount();
        UBSE_LOG_ERROR << ObjTraits::OBJ_NAME << " unimport failed, count=" << ++failedCount
                       << ". advice: Caller should clear memory and retry. "
                       << "If failures persist, migrate the workload and restart the host.";
    }
    return ret;
}

template <class Obj>
UbseResult ExecuteExportObject(Obj& obj)
{
    if (obj.status.state == UBSE_MEM_EXPORT_RUNNING) {
        bool signFailed = false;
        auto ret = DoExport(obj, &signFailed);
        if constexpr (std::is_same_v<Obj, UbseMemNumaBorrowExportObj>) {
            if (signFailed) {
                BorrowFailedAdvice({MemFault::BORROW_FAULT_EXPORT_INTERNAL, obj.req.name, MemType::NUMA, obj.req.size,
                                    traits::ExportTraits<Obj>::GetExportNodeId(obj), obj.req.importNodeId,
                                    obj.req.importNodeId});
            }
        }
        return ret;
    }
    return obj.status.state == UBSE_MEM_EXPORT_DESTROYING ? DoUnExport(obj) : UBSE_OK;
}
} // namespace

common::def::UbseResult AgentFdImportExecutor::DoExecute(UbseMemFdBorrowImportObj& obj)
{
    return ExecuteImportObject(obj);
}

common::def::UbseResult AgentFdExportExecutor::DoExecute(UbseMemFdBorrowExportObj& obj)
{
    return ExecuteExportObject(obj);
}

common::def::UbseResult AgentNumaImportExecutor::DoExecute(UbseMemNumaBorrowImportObj& obj)
{
    return ExecuteImportObject(obj);
}

common::def::UbseResult AgentNumaExportExecutor::DoExecute(UbseMemNumaBorrowExportObj& obj)
{
    return ExecuteExportObject(obj);
}

common::def::UbseResult AgentAddrImportExecutor::DoExecute(UbseMemAddrBorrowImportObj& obj)
{
    return ExecuteImportObject(obj);
}

common::def::UbseResult AgentAddrExportExecutor::DoExecute(UbseMemAddrBorrowExportObj& obj)
{
    return ExecuteExportObject(obj);
}
} // namespace ubse::obj::executor

namespace ubse::mem::traits {
namespace {
template <class Obj>
void AdviceObjectSendFailed(const Obj& obj, UbseMemState driveState)
{
    constexpr bool isImport = std::is_same_v<Obj, UbseMemNumaBorrowImportObj> ||
                              std::is_same_v<Obj, UbseMemAddrBorrowImportObj>;
    constexpr bool isAddr = std::is_same_v<Obj, UbseMemAddrBorrowImportObj> ||
                            std::is_same_v<Obj, UbseMemAddrBorrowExportObj>;
    const bool returning = driveState == ObjTraits<Obj>::DESTROYING_STATE;
    const auto fault = isImport ? (returning ? controller::MemFault::RETURN_IMPORT_SEND_FAILED :
                                               controller::MemFault::BORROW_IMPORT_SEND_FAILED) :
                                  (returning ? controller::MemFault::RETURN_EXPORT_SEND_FAILED :
                                               controller::MemFault::BORROW_EXPORT_SEND_FAILED);
    std::string exportNodeId;
    if constexpr (isAddr) {
        exportNodeId = obj.req.exportNodeId;
    } else {
        exportNodeId = obj.algoResult.exportNumaInfos.empty() ? "" : obj.algoResult.exportNumaInfos[0].nodeId;
    }
    const auto size = [&] {
        if constexpr (isAddr) {
            return ubse::mem::util::GetAddrSize(obj.req);
        } else {
            return returning ? size_t{0} : static_cast<size_t>(obj.req.size);
        }
    }();
    const auto& requestNodeId = !isAddr && isImport ? obj.req.requestNodeId : obj.req.importNodeId;
    controller::BorrowFailedAdvice({fault, obj.req.name, isAddr ? controller::MemType::ADDR : controller::MemType::NUMA,
                                    size, exportNodeId, requestNodeId, requestNodeId});
}
} // namespace

void CallbackPolicy<UbseMemNumaBorrowImportObj>::AdviceSendFailed(const UbseMemNumaBorrowImportObj& obj,
                                                                  UbseMemState driveState)
{
    AdviceObjectSendFailed(obj, driveState);
}

void CallbackPolicy<UbseMemNumaBorrowExportObj>::AdviceSendFailed(const UbseMemNumaBorrowExportObj& obj,
                                                                  UbseMemState driveState)
{
    AdviceObjectSendFailed(obj, driveState);
}

void CallbackPolicy<UbseMemAddrBorrowImportObj>::AdviceSendFailed(const UbseMemAddrBorrowImportObj& obj,
                                                                  UbseMemState driveState)
{
    AdviceObjectSendFailed(obj, driveState);
}

void CallbackPolicy<UbseMemAddrBorrowExportObj>::AdviceSendFailed(const UbseMemAddrBorrowExportObj& obj,
                                                                  UbseMemState driveState)
{
    AdviceObjectSendFailed(obj, driveState);
}
} // namespace ubse::mem::traits
