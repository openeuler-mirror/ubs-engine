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

#include "ubse_mem_repair_guard.h"

#include <map>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include "ubse_base_message.h"
#include "ubse_com_base.h"
#include "ubse_com_module.h"
#include "ubse_com_op_code.h"
#include "ubse_context.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_logger_module.h"
#include "ubse_mem_cabinet_ledger_util.h"
#include "ubse_mem_controller_helper.h"
#include "ubse_mem_controller_msg.h"
#include "ubse_node_controller.h"
#include "ubse_node_controller_util.h"
#include "ubse_pointer_process.h"
#include "message/ubse_mem_cabinet_ledger_serial.h"
#include "message/ubse_mem_controller_def_simpo.h"
#include "message/ubse_mem_simpo_types.h"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");
using ubse::adapter_plugins::mmi::UbseMemAddrBorrowExportObj;
using ubse::adapter_plugins::mmi::UbseMemAddrBorrowImportObj;
using ubse::adapter_plugins::mmi::UbseMemFdBorrowExportObj;
using ubse::adapter_plugins::mmi::UbseMemFdBorrowImportObj;
using ubse::adapter_plugins::mmi::UbseMemNumaBorrowExportObj;
using ubse::adapter_plugins::mmi::UbseMemNumaBorrowImportObj;
using namespace ubse::com;
using namespace ubse::common::def;
using namespace ubse::context;
using namespace ubse::log;
using namespace ubse::mem::serial;
using namespace ubse::mem::controller::message;
using namespace ubse::nodeController;
using namespace ubse::serial;

namespace {
// 序列化结果拷贝到 com 层响应缓冲区（与 msg.cpp CreateRespBuffer 同构，该函数为文件内不外露）
UbseResult PackSimpoToResp(const UbseBaseMessage& simpo, UbseByteBuffer& resp)
{
    const size_t size = simpo.SerializedDataSize();
    auto ptr = new (std::nothrow) uint8_t[size];
    if (ptr == nullptr) {
        UBSE_LOG_ERROR << "[CLOS_CAB] action=pack_resp result=alloc_failed";
        return UBSE_ERROR_NULLPTR;
    }
    resp = {ptr, size, [size](uint8_t* p) noexcept {
                SafeDeleteArray(p, size);
            }};
    if (memcpy_s(resp.data, resp.len, simpo.SerializedData(), size) != EOK) {
        UBSE_LOG_ERROR << "[CLOS_CAB] action=pack_resp result=memcpy_failed";
        // 复位为空 buffer：com 框架不检查 handler 返回值仍会回发，避免未初始化内容被回给对端
        resp.freeFunc(resp.data);
        resp = {nullptr, 0, nullptr};
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

// 跨柜点查转发应答：柜内直达目标节点实时拉取后原样回包，复用既有 0x000E~0x0013 直发函数，不读柜主副本
template <typename Obj>
UbseResult ForwardPointQueryAndPack(UbseResult (*queryFn)(def::UbseMemDebtQueryRequest, Obj&, bool),
                                    const def::UbseMemDebtQueryRequest& request, UbseByteBuffer& resp)
{
    Obj obj{};
    const auto ret = queryFn(request, obj, false);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "[CLOS_CAB] action=forward_query result=query_failed, " << FormatRetCode(ret);
        return ret;
    }
    std::unique_ptr<ubse::simpo::util::UbseAutoSimpo<Obj>> simpo(new (std::nothrow)
                                                                     ubse::simpo::util::UbseAutoSimpo<Obj>());
    if (simpo == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    simpo->SetUbseMesgInfo(obj);
    const auto serializeRet = simpo->Serialize();
    if (serializeRet != UBSE_OK) {
        UBSE_LOG_ERROR << "[CLOS_CAB] action=forward_query result=serialize_failed, " << FormatRetCode(serializeRet);
        return serializeRet;
    }
    return PackSimpoToResp(*simpo, resp);
}

// 逐条转发既有 0x0017 单导入失效通道并统计失败条数；失败不回滚、无副作用
UbseResult ForwardInvalidateItems(const std::vector<UbseCabinetInvalidateItem>& items, uint32_t& failCount)
{
    failCount = 0;
    for (const auto& item : items) {
        if (item.nodeId.empty() || item.debtName.empty()) {
            ++failCount;
            UBSE_LOG_WARN << "[CLOS_CAB] action=invalidate result=invalid_item nodeId=" << item.nodeId;
            continue;
        }
        const auto ret = SendInvalidateSingleImportDebtRpc(item.nodeId, item.debtName, item.borrowType);
        if (ret != UBSE_OK) {
            // 0x0017 对不存在的记录返回失败且无副作用，按"已失效"计入 failCount，交周期对账兜底
            ++failCount;
            UBSE_LOG_WARN << "[CLOS_CAB] action=invalidate nodeId=" << item.nodeId << " name=" << item.debtName
                          << " result=forward_failed, " << FormatRetCode(ret);
        }
    }
    return (items.empty() || failCount < items.size()) ? UBSE_OK : UBSE_ERROR;
}

// 请求方向单个对端柜主发送一次 0x0019 批量失效转发，返回失败条数
uint32_t SendInvalidateForwardToMaster(const std::string& cabinetMasterId,
                                       const std::vector<UbseCabinetInvalidateItem>& items)
{
    UbseCabinetInvalidateForwardReq request{};
    request.requesterMasterNodeId = UbseNodeController::GetInstance().GetCurrentNodeId();
    request.items = items;
    UbseSerialization out;
    UbseCabinetInvalidateForwardReqSerialization(out, request);
    if (!out.Check()) {
        UBSE_LOG_ERROR << "[CLOS_CAB] action=invalidate result=req_serialize_failed";
        return static_cast<uint32_t>(items.size());
    }
    auto comModule = UbseContext::GetInstance().GetModule<UbseComModule>();
    if (comModule == nullptr) {
        UBSE_LOG_ERROR << "[CLOS_CAB] action=invalidate result=com_module_null";
        return static_cast<uint32_t>(items.size());
    }
    SendParam sendParam{cabinetMasterId, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_RESP),
                        static_cast<uint16_t>(UbseMemRespCtrlOpCode::UBSE_MEM_CABINET_INVALIDATE_FORWARD)};
    UbseComBaseBufferMessagePtr requestMsg = new (std::nothrow)
        UbseComBaseBufferMessage(out.GetBuffer(false), static_cast<uint32_t>(out.GetLength()));
    UbseComBaseBufferMessagePtr responseMsg = new (std::nothrow) UbseComBaseBufferMessage();
    if (requestMsg == nullptr || responseMsg == nullptr) {
        UBSE_LOG_ERROR << "[CLOS_CAB] action=invalidate result=alloc_failed";
        return static_cast<uint32_t>(items.size());
    }
    responseMsg->SetIsNeedFreeData(true);
    const auto ret = comModule->RpcSend(sendParam, requestMsg, responseMsg);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "[CLOS_CAB] action=invalidate master=" << cabinetMasterId << " result=send_failed, "
                      << FormatRetCode(ret);
        return static_cast<uint32_t>(items.size());
    }
    if (responseMsg->GetData() == nullptr || responseMsg->GetDataLen() == 0) {
        UBSE_LOG_WARN << "[CLOS_CAB] action=invalidate master=" << cabinetMasterId << " result=empty_response";
        return static_cast<uint32_t>(items.size());
    }
    UbseDeSerialization in(responseMsg->GetData(), responseMsg->GetDataLen());
    UbseCabinetInvalidateForwardResp response{};
    if (!UbseCabinetInvalidateForwardRespDeserialization(in, response)) {
        UBSE_LOG_WARN << "[CLOS_CAB] action=invalidate master=" << cabinetMasterId << " result=resp_deserialize_failed";
        return static_cast<uint32_t>(items.size());
    }
    if (response.ret != UBSE_OK) {
        // 应答方整包未处理（空请求/反序列化失败）时 failCount 不可信可能为 0：
        // 按全失败上报，禁止把"整包被丢弃"记成 0 条失败，交对端周期对账兜底
        UBSE_LOG_WARN << "[CLOS_CAB] action=invalidate master=" << cabinetMasterId << " result=peer_rejected, "
                      << FormatRetCode(response.ret);
        return static_cast<uint32_t>(items.size());
    }
    return response.failCount;
}

// 对端记录实时状态，二次确认的判定输入
struct PeerRecordState {
    std::string name;
    UbseMemState state{UBSE_MEM_STATE_INIT};
};

// 请求方经对端柜主路由 CLOS 点查：本柜柜主 -> 对端柜柜主 -> 柜内目标节点实时拉取
template <typename Obj>
UbseResult SendClosPointQuery(uint16_t opCode, const std::string& cabinetMasterId, const std::string& peerNodeId,
                              const def::UbseMemDebtQueryRequest& request, PeerRecordState& record)
{
    // 路由目标为对端柜主(经其转发至柜内目标节点实时拉取), peerNodeId 仅用于点查内容与日志, 不作为路由目标
    SendParam sendParam{cabinetMasterId, static_cast<uint16_t>(UbseModuleCode::UBSE_MEM_QUERY), opCode};
    UbseMemDebtQueryRequestSimpoPtr reqSimpo = new (std::nothrow) UbseMemDebtQueryRequestSimpo();
    UbseBaseMessagePtr respSimpo = new (std::nothrow) ubse::simpo::util::UbseAutoSimpo<Obj>();
    if (reqSimpo == nullptr || respSimpo == nullptr) {
        UBSE_LOG_ERROR << "[CLOS_CAB] action=confirm_query result=alloc_failed";
        return UBSE_ERROR_NULLPTR;
    }
    reqSimpo->SetUbseMemDebtQueryRequest(request);
    auto comModule = UbseContext::GetInstance().GetModule<UbseComModule>();
    if (comModule == nullptr) {
        UBSE_LOG_ERROR << "[CLOS_CAB] action=confirm_query result=com_module_null";
        return UBSE_ERROR_MODULE_LOAD_FAILED;
    }
    const auto ret = comModule->RpcSend(sendParam, reqSimpo, respSimpo);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "[CLOS_CAB] action=confirm_query peer=" << peerNodeId << " result=send_failed, "
                      << FormatRetCode(ret);
        return ret;
    }
    auto converted = UbseBaseMessage::DeConvert<ubse::simpo::util::UbseAutoSimpo<Obj>>(respSimpo);
    if (converted == nullptr) {
        UBSE_LOG_ERROR << "[CLOS_CAB] action=confirm_query peer=" << peerNodeId << " result=convert_failed";
        return UBSE_ERROR_NULLPTR;
    }
    const Obj obj = converted->GetUbseMesgInfo();
    record.name = obj.req.name;
    record.state = obj.status.state;
    return UBSE_OK;
}

// 按借用类型与点查方向选择 CLOS 变体（0x001B~0x0020）
template <typename ImportObj, typename ExportObj>
UbseResult QueryPeerRecordStateBySide(bool queryImportSide, uint16_t importOpCode, uint16_t exportOpCode,
                                      const std::string& cabinetMasterId, const std::string& peerNodeId,
                                      const def::UbseMemDebtQueryRequest& request, PeerRecordState& record)
{
    return queryImportSide ? SendClosPointQuery<ImportObj>(importOpCode, cabinetMasterId, peerNodeId, request, record) :
                             SendClosPointQuery<ExportObj>(exportOpCode, cabinetMasterId, peerNodeId, request, record);
}

UbseResult QueryPeerRecordState(UbseMemBorrowType borrowType, UbseRepairQuerySide side,
                                const std::string& cabinetMasterId, const std::string& peerNodeId,
                                const def::UbseMemDebtQueryRequest& request, PeerRecordState& record)
{
    // 点查方向由 side 显式决定，不从 opcode 取值反推，避免枚举重排后静默反转
    const bool queryImport = (side == UbseRepairQuerySide::QUERY_PEER_IMPORT);
    switch (borrowType) {
        case UbseMemBorrowType::FD_BORROW:
            return QueryPeerRecordStateBySide<UbseMemFdBorrowImportObj, UbseMemFdBorrowExportObj>(
                queryImport, static_cast<uint16_t>(UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_FD_IMPORT),
                static_cast<uint16_t>(UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_FD_EXPORT), cabinetMasterId, peerNodeId,
                request, record);
        case UbseMemBorrowType::NUMA_BORROW:
            return QueryPeerRecordStateBySide<UbseMemNumaBorrowImportObj, UbseMemNumaBorrowExportObj>(
                queryImport, static_cast<uint16_t>(UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_NUMA_IMPORT),
                static_cast<uint16_t>(UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_NUMA_EXPORT), cabinetMasterId, peerNodeId,
                request, record);
        case UbseMemBorrowType::ADDR_BORROW:
            return QueryPeerRecordStateBySide<UbseMemAddrBorrowImportObj, UbseMemAddrBorrowExportObj>(
                queryImport, static_cast<uint16_t>(UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_ADDR_IMPORT),
                static_cast<uint16_t>(UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_ADDR_EXPORT), cabinetMasterId, peerNodeId,
                request, record);
        default:
            UBSE_LOG_ERROR << "[CLOS_CAB] action=confirm_query borrowType=" << static_cast<uint32_t>(borrowType)
                           << " result=unsupported_type";
            return UBSE_ERROR;
    }
}
} // namespace

UbseResult CabinetInvalidateForwardHandler(const UbseByteBuffer& req, UbseByteBuffer& resp)
{
    UbseCabinetInvalidateForwardResp result{};
    result.ret = UBSE_ERROR;

    UbseCabinetInvalidateForwardReq request{};
    const bool reqValid = (req.data != nullptr && req.len > 0);
    if (!reqValid) {
        UBSE_LOG_ERROR << "[CLOS_CAB] action=invalidate result=empty_request";
    } else {
        UbseDeSerialization in(req.data, static_cast<uint32_t>(req.len));
        if (!UbseCabinetInvalidateForwardReqDeserialization(in, request)) {
            UBSE_LOG_ERROR << "[CLOS_CAB] action=invalidate result=deserialize_failed";
        } else if (!IsServingMasterRole()) {
            UBSE_LOG_ERROR << "[CLOS_CAB] action=invalidate result=not_cabinet_master";
            result.failCount = static_cast<uint32_t>(request.items.size());
        } else {
            result.ret = ForwardInvalidateItems(request.items, result.failCount);
        }
    }

    UbseSerialization out;
    UbseCabinetInvalidateForwardRespSerialization(out, result);
    return UbseCabinetRespBuffer(out, resp);
}

UbseResult CrossCabinetQueryForwardHandler(uint16_t opCode, const UbseByteBuffer& req, UbseByteBuffer& resp)
{
    resp = {nullptr, 0, nullptr};
    if (req.data == nullptr || req.len == 0) {
        UBSE_LOG_ERROR << "[CLOS_CAB] action=forward_query opcode=" << opCode << " result=empty_request";
        return UBSE_ERROR;
    }
    if (!IsServingMasterRole()) {
        UBSE_LOG_ERROR << "[CLOS_CAB] action=forward_query opcode=" << opCode << " result=not_cabinet_master";
        return UBSE_ERROR;
    }
    UbseMemDebtQueryRequestSimpo simpo{req.data, static_cast<uint32_t>(req.len)};
    const auto ret = simpo.Deserialize();
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "[CLOS_CAB] action=forward_query opcode=" << opCode << " result=deserialize_failed, "
                       << FormatRetCode(ret);
        return ret;
    }
    const auto request = simpo.GetUbseMemDebtQueryRequest();
    switch (static_cast<UbseMemQueryOpCode>(opCode)) {
        case UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_FD_EXPORT:
            return ForwardPointQueryAndPack<UbseMemFdBorrowExportObj>(QueryFdExport, request, resp);
        case UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_FD_IMPORT:
            return ForwardPointQueryAndPack<UbseMemFdBorrowImportObj>(QueryFdImport, request, resp);
        case UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_NUMA_EXPORT:
            return ForwardPointQueryAndPack<UbseMemNumaBorrowExportObj>(QueryNumaExport, request, resp);
        case UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_NUMA_IMPORT:
            return ForwardPointQueryAndPack<UbseMemNumaBorrowImportObj>(QueryNumaImport, request, resp);
        case UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_ADDR_EXPORT:
            return ForwardPointQueryAndPack<UbseMemAddrBorrowExportObj>(QueryAddrExport, request, resp);
        case UbseMemQueryOpCode::UBSE_MEM_QUERY_CLOS_ADDR_IMPORT:
            return ForwardPointQueryAndPack<UbseMemAddrBorrowImportObj>(QueryAddrImport, request, resp);
        default:
            UBSE_LOG_ERROR << "[CLOS_CAB] action=forward_query opcode=" << opCode << " result=unknown_opcode";
            return UBSE_ERROR;
    }
}

UbseRepairConfirmResult ConfirmBeforeDestructiveRepair(UbseMemBorrowType borrowType, UbseRepairQuerySide side,
                                                       const def::UbseMemDebtQueryRequest& request)
{
    const auto& peerNodeId = (side == UbseRepairQuerySide::QUERY_PEER_IMPORT) ? request.importNodeId :
                                                                                request.exportNodeId;
    if (peerNodeId.empty()) {
        UBSE_LOG_WARN << "[CLOS_CAB] action=confirm result=empty_peer";
        return UbseRepairConfirmResult::CONFIRM_FAILED;
    }
    const auto nodeInfo = UbseNodeController::GetInstance().GetNodeById(peerNodeId);
    if (!nodeInfo.nodeId.empty() && IsConfirmedFaultClusterState(nodeInfo.clusterState)) {
        UBSE_LOG_INFO << "[CLOS_CAB] action=confirm peer=" << peerNodeId << " result=peer_confirmed_fault";
        return UbseRepairConfirmResult::CONFIRM_FAULT;
    }
    std::string cabinetMasterId;
    if (UbseGetCascadeMasterNodeIdByAgentNodeId(peerNodeId, cabinetMasterId) != UBSE_OK) {
        UBSE_LOG_WARN << "[CLOS_CAB] action=confirm peer=" << peerNodeId << " result=master_not_found";
        return UbseRepairConfirmResult::CONFIRM_FAILED;
    }
    PeerRecordState record{};
    if (QueryPeerRecordState(borrowType, side, cabinetMasterId, peerNodeId, request, record) != UBSE_OK) {
        return UbseRepairConfirmResult::CONFIRM_FAILED;
    }
    if (record.name.empty()) {
        // 点查协议约定: 记录不存在时对端回空对象(name为空), 确认不存在即放行破坏性动作(孤儿清理);
        // 查询链路失败/超时已在 QueryPeerRecordState 非 OK 分支按不可信阻断, 不流入此处
        UBSE_LOG_INFO << "[CLOS_CAB] action=confirm peer=" << peerNodeId << " result=record_missing";
        return UbseRepairConfirmResult::CONFIRM_MISSING;
    }
    if (record.state == UBSE_MEM_EXPORT_DESTROYED || record.state == UBSE_MEM_IMPORT_DESTROYED) {
        UBSE_LOG_INFO << "[CLOS_CAB] action=confirm peer=" << peerNodeId << " name=" << record.name
                      << " result=record_missing";
        return UbseRepairConfirmResult::CONFIRM_MISSING;
    }
    UBSE_LOG_INFO << "[CLOS_CAB] action=confirm peer=" << peerNodeId << " name=" << record.name
                  << " state=" << static_cast<uint32_t>(record.state) << " result=record_alive";
    return UbseRepairConfirmResult::CONFIRM_ALIVE;
}

UbseResult ForwardCrossCabinetInvalidate(const std::vector<UbseCabinetInvalidateItem>& items, uint32_t& failCount)
{
    failCount = 0;
    if (items.empty()) {
        return UBSE_OK;
    }
    // 按对端柜主分组：同一柜的失效通知合并为一次 0x0019 转发，避免跨柜 RPC 放大
    std::map<std::string, std::vector<UbseCabinetInvalidateItem>> itemsByMaster;
    for (const auto& item : items) {
        if (item.nodeId.empty() || item.debtName.empty()) {
            ++failCount;
            UBSE_LOG_WARN << "[CLOS_CAB] action=invalidate result=invalid_item nodeId=" << item.nodeId;
            continue;
        }
        std::string cabinetMasterId;
        if (UbseGetCascadeMasterNodeIdByAgentNodeId(item.nodeId, cabinetMasterId) != UBSE_OK) {
            ++failCount;
            UBSE_LOG_WARN << "[CLOS_CAB] action=invalidate nodeId=" << item.nodeId << " result=master_not_found";
            continue;
        }
        itemsByMaster[cabinetMasterId].push_back(item);
    }
    for (const auto& entry : itemsByMaster) {
        failCount += SendInvalidateForwardToMaster(entry.first, entry.second);
    }
    return failCount == 0 ? UBSE_OK : UBSE_ERROR; // 失败不回滚本侧清理，交对端周期对账兜底
}
} // namespace ubse::mem::controller
