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

#ifndef UBSE_AGENT_EXECUTOR_TRAITS_HPP
#define UBSE_AGENT_EXECUTOR_TRAITS_HPP

#include <atomic>
#include <string>

#include "ubse_mem_advice.h"
#include "ubse_mem_util.h"
#include "ubse_mmi_interface.h"
#include "api/ubse_mem_controller_api_common.h"
#include "src/controllers/mem/mem_decoder_utils/ubse_mem_decoder_utils.h"

// 运行层级：Agent（逻辑履行角色）
// 职责与流向：通过 traits 封装各类对象在导入、导出及卸载时的 MMI 调用和审计差异。

namespace ubse::obj::executor::traits {
using ubse::adapter_plugins::mmi::UbseMemAddrBorrowExportObj;
using ubse::adapter_plugins::mmi::UbseMemAddrBorrowImportObj;
using ubse::adapter_plugins::mmi::UbseMemFdBorrowExportObj;
using ubse::adapter_plugins::mmi::UbseMemFdBorrowImportObj;
using ubse::adapter_plugins::mmi::UbseMemNumaBorrowExportObj;
using ubse::adapter_plugins::mmi::UbseMemNumaBorrowImportObj;
using ubse::adapter_plugins::mmi::UbseMmiInterface;
using ubse::common::def::UbseResult;
using ubse::mem::controller::MemFault;
using ubse::mem::controller::MemType;

using ubse::mem::util::GetAddrSize;

template <class Obj>
struct ImportTraits;

template <>
struct ImportTraits<UbseMemFdBorrowImportObj> {
    static constexpr MemType MEM_TYPE = MemType::FD;
    static constexpr auto DECODER_TYPE = mem::decoder::utils::DecoderBorrowType::FD;
    static constexpr const char* MISSING_NUMA_MESSAGE = "Fd import has no export numa info, name=";
    static constexpr const char* SUCCESS_MESSAGE = "Success to import fd, name=";
    static constexpr const char* AUDIT_NAME = "FdMemory Import ";
    static constexpr const char* AUDIT_SUFFIX = " Bytes Success";

    static size_t GetSize(const UbseMemFdBorrowImportObj& obj)
    {
        return obj.req.size;
    }
    static const std::string& GetExportNodeId(const UbseMemFdBorrowImportObj& obj)
    {
        return obj.algoResult.exportNumaInfos[0].nodeId;
    }
    static const std::string& GetAdviceImportNodeId(const UbseMemFdBorrowImportObj& obj, const std::string&)
    {
        return obj.req.importNodeId;
    }
    static const std::string& GetAdviceRequestNodeId(const UbseMemFdBorrowImportObj& obj, const std::string&)
    {
        return obj.req.requestNodeId;
    }
    static void ConfigureDecoder(mem::decoder::utils::ImportDecoderParam& param, const UbseMemFdBorrowImportObj&)
    {
        mem::decoder::utils::MemDecoderUtils::SetImportDecoderParam(param);
        param.flag |= UB_MEMORY_IMPORT_SHARE_TYPE;
    }
    static std::string GetAuditSizeText(const UbseMemFdBorrowImportObj& obj)
    {
        return std::to_string(obj.req.size);
    }
    static const std::string& GetMmiFailureRequestNodeId(const UbseMemFdBorrowImportObj& obj,
                                                         const std::string& adviceNodeId)
    {
        return GetAdviceRequestNodeId(obj, adviceNodeId);
    }
    static std::atomic<uint64_t>& FailedCount()
    {
        return mem::controller::g_fdUnimportFailedCount;
    }
    static UbseResult GetMmiResult(UbseMemFdBorrowImportObj& obj)
    {
        return UbseMmiInterface::GetInstance().FdImportExecutor(obj);
    }
};

template <>
struct ImportTraits<UbseMemNumaBorrowImportObj> {
    static constexpr MemType MEM_TYPE = MemType::NUMA;
    static constexpr auto DECODER_TYPE = mem::decoder::utils::DecoderBorrowType::NUMA;
    static constexpr const char* MISSING_NUMA_MESSAGE = "Numa import has no export numa info, name=";
    static constexpr const char* SUCCESS_MESSAGE = "Success to import numa, name=";
    static constexpr const char* AUDIT_NAME = "NumaMemory Import ";
    static constexpr const char* AUDIT_SUFFIX = " Bytes Success";

    static size_t GetSize(const UbseMemNumaBorrowImportObj& obj)
    {
        return obj.req.size;
    }
    static const std::string& GetExportNodeId(const UbseMemNumaBorrowImportObj& obj)
    {
        return obj.algoResult.exportNumaInfos[0].nodeId;
    }
    static const std::string& GetAdviceImportNodeId(const UbseMemNumaBorrowImportObj&, const std::string& nodeId)
    {
        return nodeId;
    }
    static const std::string& GetAdviceRequestNodeId(const UbseMemNumaBorrowImportObj&, const std::string& nodeId)
    {
        return nodeId;
    }
    static void ConfigureDecoder(mem::decoder::utils::ImportDecoderParam& param, const UbseMemNumaBorrowImportObj&)
    {
        mem::decoder::utils::MemDecoderUtils::SetImportDecoderParam(param);
    }
    static std::string GetAuditSizeText(const UbseMemNumaBorrowImportObj& obj)
    {
        return std::to_string(obj.req.size);
    }
    static const std::string& GetMmiFailureRequestNodeId(const UbseMemNumaBorrowImportObj& obj,
                                                         const std::string& adviceNodeId)
    {
        return GetAdviceRequestNodeId(obj, adviceNodeId);
    }
    static std::atomic<uint64_t>& FailedCount()
    {
        return mem::controller::g_numaUnimportFailedCount;
    }
    static UbseResult GetMmiResult(UbseMemNumaBorrowImportObj& obj)
    {
        return UbseMmiInterface::GetInstance().NumaImportExecutor(obj);
    }
};

template <>
struct ImportTraits<UbseMemAddrBorrowImportObj> {
    static constexpr MemType MEM_TYPE = MemType::ADDR;
    static constexpr auto DECODER_TYPE = mem::decoder::utils::DecoderBorrowType::ADDR;
    static constexpr const char* MISSING_NUMA_MESSAGE = "Addr import has no export numa info, name=";
    static constexpr const char* SUCCESS_MESSAGE = "Success to import addr, name=";
    static constexpr const char* AUDIT_NAME = "AddrMemory Import ";
    static constexpr const char* AUDIT_SUFFIX = "Success";

    static size_t GetSize(const UbseMemAddrBorrowImportObj& obj)
    {
        return GetAddrSize(obj.req);
    }
    static const std::string& GetExportNodeId(const UbseMemAddrBorrowImportObj& obj)
    {
        return obj.req.exportNodeId;
    }
    static const std::string& GetAdviceImportNodeId(const UbseMemAddrBorrowImportObj& obj, const std::string&)
    {
        return obj.req.importNodeId;
    }
    static const std::string& GetAdviceRequestNodeId(const UbseMemAddrBorrowImportObj&, const std::string& nodeId)
    {
        return nodeId;
    }
    static void ConfigureDecoder(mem::decoder::utils::ImportDecoderParam& param, const UbseMemAddrBorrowImportObj& obj)
    {
        mem::decoder::utils::MemDecoderUtils::SetImportDecoderParam(param, obj.req.ubseMemPrivData.wrDelayComp);
    }
    static std::string GetAuditSizeText(const UbseMemAddrBorrowImportObj&)
    {
        return "";
    }
    // 与 FD/NUMA 复用 GetAdviceRequestNodeId 不同：MMI 导入失败告警直接取导入节点，保持既有告警语义。
    static const std::string& GetMmiFailureRequestNodeId(const UbseMemAddrBorrowImportObj& obj, const std::string&)
    {
        return obj.req.importNodeId;
    }
    static std::atomic<uint64_t>& FailedCount()
    {
        return mem::controller::g_addrUnimportFailedCount;
    }
    static UbseResult GetMmiResult(UbseMemAddrBorrowImportObj& obj)
    {
        return UbseMmiInterface::GetInstance().AddrImportExecutor(obj);
    }
};

template <class Obj>
struct UnImportTraits;

template <>
struct UnImportTraits<UbseMemFdBorrowImportObj> {
    static constexpr MemType MEM_TYPE = MemType::FD;
    static constexpr MemFault SOCKET_FAILURE_FAULT = MemFault::RETURN_FAULT_IMPORT_INTERNAL;
    static constexpr const char* SUCCESS_MESSAGE = "Success to unimport fd, name=";
    static constexpr const char* AUDIT_NAME = "FdMemory UnImport ";
    static constexpr const char* AUDIT_SUFFIX = " Bytes Success";

    static std::string GetExportNodeId(const UbseMemFdBorrowImportObj& obj)
    {
        return obj.algoResult.exportNumaInfos.empty() ? "" : obj.algoResult.exportNumaInfos[0].nodeId;
    }
    static size_t GetAdviceSize(const UbseMemFdBorrowImportObj&)
    {
        return 0;
    }
    static const std::string& GetAdviceImportNodeId(const UbseMemFdBorrowImportObj& obj, const std::string&)
    {
        return obj.req.importNodeId;
    }
    static const std::string& GetAdviceRequestNodeId(const UbseMemFdBorrowImportObj& obj, const std::string&)
    {
        return obj.req.requestNodeId;
    }
    static std::string GetAuditSizeText(const UbseMemFdBorrowImportObj& obj)
    {
        return std::to_string(obj.req.size);
    }
    static UbseResult GetMmiResult(const UbseMemFdBorrowImportObj& obj)
    {
        return UbseMmiInterface::GetInstance().FdUnImportExecutor(obj);
    }
};

template <>
struct UnImportTraits<UbseMemNumaBorrowImportObj> {
    static constexpr MemType MEM_TYPE = MemType::NUMA;
    static constexpr MemFault SOCKET_FAILURE_FAULT = MemFault::RETURN_FAULT_IMPORT_INTERNAL;
    static constexpr const char* SUCCESS_MESSAGE = "Success to unimport numa, name=";
    static constexpr const char* AUDIT_NAME = "NumaMemory UnImport ";
    static constexpr const char* AUDIT_SUFFIX = " Bytes Success";

    static std::string GetExportNodeId(const UbseMemNumaBorrowImportObj& obj)
    {
        return obj.algoResult.exportNumaInfos.empty() ? "" : obj.algoResult.exportNumaInfos[0].nodeId;
    }
    static size_t GetAdviceSize(const UbseMemNumaBorrowImportObj&)
    {
        return 0;
    }
    static const std::string& GetAdviceImportNodeId(const UbseMemNumaBorrowImportObj&, const std::string& nodeId)
    {
        return nodeId;
    }
    static const std::string& GetAdviceRequestNodeId(const UbseMemNumaBorrowImportObj&, const std::string& nodeId)
    {
        return nodeId;
    }
    static std::string GetAuditSizeText(const UbseMemNumaBorrowImportObj& obj)
    {
        return std::to_string(obj.req.size);
    }
    static UbseResult GetMmiResult(const UbseMemNumaBorrowImportObj& obj)
    {
        return UbseMmiInterface::GetInstance().NumaUnImportExecutor(obj);
    }
};

template <>
struct UnImportTraits<UbseMemAddrBorrowImportObj> {
    static constexpr MemType MEM_TYPE = MemType::ADDR;
    static constexpr MemFault SOCKET_FAILURE_FAULT = MemFault::RETURN_FAULT_INTERNAL;
    static constexpr const char* SUCCESS_MESSAGE = "Success to unimport addr, name=";
    static constexpr const char* AUDIT_NAME = "AddrMemory UnImport ";
    static constexpr const char* AUDIT_SUFFIX = "Success";

    static const std::string& GetExportNodeId(const UbseMemAddrBorrowImportObj& obj)
    {
        return obj.req.exportNodeId;
    }
    static size_t GetAdviceSize(const UbseMemAddrBorrowImportObj& obj)
    {
        return GetAddrSize(obj.req);
    }
    static const std::string& GetAdviceImportNodeId(const UbseMemAddrBorrowImportObj& obj, const std::string&)
    {
        return obj.req.importNodeId;
    }
    // 与 FD/NUMA 取 requestNodeId 不同：ADDR 卸载告警的请求节点取导入节点，保持既有告警语义。
    static const std::string& GetAdviceRequestNodeId(const UbseMemAddrBorrowImportObj& obj, const std::string&)
    {
        return obj.req.importNodeId;
    }
    static std::string GetAuditSizeText(const UbseMemAddrBorrowImportObj&)
    {
        return "";
    }
    static UbseResult GetMmiResult(const UbseMemAddrBorrowImportObj& obj)
    {
        return UbseMmiInterface::GetInstance().AddrUnImportExecutor(obj);
    }
};

template <class Obj>
struct ExportTraits;

template <>
struct ExportTraits<UbseMemFdBorrowExportObj> {
    static constexpr bool CHECK_EXPORT_NUMA_INFO = true;
    static constexpr MemType MEM_TYPE = MemType::FD;
    static constexpr const char* MISSING_NUMA_MESSAGE = "Fd export has no export numa info, name=";
    static constexpr const char* SUCCESS_MESSAGE = "Success to export fd, name=";
    static constexpr const char* AUDIT_NAME = "FdMemory Export ";
    static constexpr const char* AUDIT_SUFFIX = " Bytes Success";
    static constexpr const char* SIGN_TYPE = "fd";

    static size_t GetSize(const UbseMemFdBorrowExportObj& obj)
    {
        return obj.req.size;
    }
    static const std::string& GetExportNodeId(const UbseMemFdBorrowExportObj& obj)
    {
        return obj.algoResult.exportNumaInfos[0].nodeId;
    }
    static const std::string& GetAdviceImportNodeId(const UbseMemFdBorrowExportObj& obj)
    {
        return obj.req.importNodeId;
    }
    static const std::string& GetAdviceRequestNodeId(const UbseMemFdBorrowExportObj& obj)
    {
        return obj.req.requestNodeId;
    }
    static std::string GetAuditSizeText(const UbseMemFdBorrowExportObj& obj)
    {
        return std::to_string(obj.req.size);
    }
    static UbseResult GetMmiResult(UbseMemFdBorrowExportObj& obj)
    {
        return UbseMmiInterface::GetInstance().FdExportExecutor(obj);
    }
    static UbseResult OnSignFailure(UbseMemFdBorrowExportObj& obj, UbseResult ret)
    {
        UbseMmiInterface::GetInstance().FdUnExportExecutor(obj);
        return ret;
    }
};

template <>
struct ExportTraits<UbseMemNumaBorrowExportObj> {
    static constexpr bool CHECK_EXPORT_NUMA_INFO = true;
    static constexpr MemType MEM_TYPE = MemType::NUMA;
    static constexpr const char* MISSING_NUMA_MESSAGE = "Numa export has no export numa info, name=";
    static constexpr const char* SUCCESS_MESSAGE = "Success to export numa, name=";
    static constexpr const char* AUDIT_NAME = "NumaMemory Export ";
    static constexpr const char* AUDIT_SUFFIX = " Bytes Success";
    static constexpr const char* SIGN_TYPE = "numa";

    static size_t GetSize(const UbseMemNumaBorrowExportObj& obj)
    {
        return obj.req.size;
    }
    static const std::string& GetExportNodeId(const UbseMemNumaBorrowExportObj& obj)
    {
        return obj.algoResult.exportNumaInfos[0].nodeId;
    }
    static const std::string& GetAdviceImportNodeId(const UbseMemNumaBorrowExportObj& obj)
    {
        return obj.req.importNodeId;
    }
    // 与 FD 取 requestNodeId 不同：NUMA 导出告警的请求节点取导入节点，保持既有告警语义。
    static const std::string& GetAdviceRequestNodeId(const UbseMemNumaBorrowExportObj& obj)
    {
        return obj.req.importNodeId;
    }
    static std::string GetAuditSizeText(const UbseMemNumaBorrowExportObj& obj)
    {
        return std::to_string(obj.req.size);
    }
    static UbseResult GetMmiResult(UbseMemNumaBorrowExportObj& obj)
    {
        return UbseMmiInterface::GetInstance().NumaExportExecutor(obj);
    }
    static UbseResult OnSignFailure(UbseMemNumaBorrowExportObj&, UbseResult ret)
    {
        return ret;
    }
};

template <>
struct ExportTraits<UbseMemAddrBorrowExportObj> {
    static constexpr bool CHECK_EXPORT_NUMA_INFO = false;
    static constexpr MemType MEM_TYPE = MemType::ADDR;
    static constexpr const char* SUCCESS_MESSAGE = "Success to export addr, name=";
    static constexpr const char* AUDIT_NAME = "AddrMemory Export ";
    static constexpr const char* AUDIT_SUFFIX = "Success";
    static constexpr const char* SIGN_TYPE = "addr";

    static size_t GetSize(const UbseMemAddrBorrowExportObj& obj)
    {
        return GetAddrSize(obj.req);
    }
    static const std::string& GetExportNodeId(const UbseMemAddrBorrowExportObj& obj)
    {
        return obj.req.exportNodeId;
    }
    static const std::string& GetAdviceImportNodeId(const UbseMemAddrBorrowExportObj& obj)
    {
        return obj.req.importNodeId;
    }
    static const std::string& GetAdviceRequestNodeId(const UbseMemAddrBorrowExportObj& obj)
    {
        return obj.req.requestNodeId;
    }
    static std::string GetAuditSizeText(const UbseMemAddrBorrowExportObj&)
    {
        return "";
    }
    static UbseResult GetMmiResult(UbseMemAddrBorrowExportObj& obj)
    {
        return UbseMmiInterface::GetInstance().AddrExportExecutor(obj);
    }
    static UbseResult OnSignFailure(UbseMemAddrBorrowExportObj&, UbseResult ret)
    {
        return ret;
    }
};

template <class Obj>
struct UnExportTraits;

template <>
struct UnExportTraits<UbseMemFdBorrowExportObj> {
    static constexpr MemType MEM_TYPE = MemType::FD;
    static constexpr const char* SUCCESS_MESSAGE = "Success to unexport fd, name=";
    static constexpr const char* AUDIT_NAME = "FdMemory UnExport ";
    static constexpr const char* AUDIT_SUFFIX = " Bytes Success";

    static std::string GetExportNodeId(const UbseMemFdBorrowExportObj& obj)
    {
        return obj.algoResult.exportNumaInfos.empty() ? "" : obj.algoResult.exportNumaInfos[0].nodeId;
    }
    static size_t GetAdviceSize(const UbseMemFdBorrowExportObj&)
    {
        return 0;
    }
    static const std::string& GetAdviceImportNodeId(const UbseMemFdBorrowExportObj& obj)
    {
        return obj.req.importNodeId;
    }
    static const std::string& GetAdviceRequestNodeId(const UbseMemFdBorrowExportObj& obj)
    {
        return obj.req.requestNodeId;
    }
    static std::string GetAuditSizeText(const UbseMemFdBorrowExportObj& obj)
    {
        return std::to_string(obj.req.size);
    }
    static uint64_t GetLogRequestId(const UbseMemFdBorrowExportObj& obj)
    {
        return obj.req.requestId;
    }
    static UbseResult GetMmiResult(const UbseMemFdBorrowExportObj& obj)
    {
        return UbseMmiInterface::GetInstance().FdUnExportExecutor(obj);
    }
};

template <>
struct UnExportTraits<UbseMemNumaBorrowExportObj> {
    static constexpr MemType MEM_TYPE = MemType::NUMA;
    static constexpr const char* SUCCESS_MESSAGE = "Success to unexport numa, name=";
    static constexpr const char* AUDIT_NAME = "NumaMemory UnExport ";
    static constexpr const char* AUDIT_SUFFIX = " Bytes Success";

    static std::string GetExportNodeId(const UbseMemNumaBorrowExportObj& obj)
    {
        return obj.algoResult.exportNumaInfos.empty() ? "" : obj.algoResult.exportNumaInfos[0].nodeId;
    }
    static size_t GetAdviceSize(const UbseMemNumaBorrowExportObj&)
    {
        return 0;
    }
    // 与 FD 取 importNodeId 不同：NUMA 卸载导出告警的导入节点取请求节点，保持既有告警语义。
    static const std::string& GetAdviceImportNodeId(const UbseMemNumaBorrowExportObj& obj)
    {
        return obj.req.requestNodeId;
    }
    static const std::string& GetAdviceRequestNodeId(const UbseMemNumaBorrowExportObj& obj)
    {
        return obj.req.requestNodeId;
    }
    static std::string GetAuditSizeText(const UbseMemNumaBorrowExportObj& obj)
    {
        return std::to_string(obj.req.size);
    }
    static uint64_t GetLogRequestId(const UbseMemNumaBorrowExportObj& obj)
    {
        return obj.req.requestId;
    }
    static UbseResult GetMmiResult(const UbseMemNumaBorrowExportObj& obj)
    {
        return UbseMmiInterface::GetInstance().NumaUnExportExecutor(obj);
    }
};

template <>
struct UnExportTraits<UbseMemAddrBorrowExportObj> {
    static constexpr MemType MEM_TYPE = MemType::ADDR;
    static constexpr const char* SUCCESS_MESSAGE = "Success to unexport addr, name=";
    static constexpr const char* AUDIT_NAME = "AddrMemory UnExport ";
    static constexpr const char* AUDIT_SUFFIX = "Success";

    static const std::string& GetExportNodeId(const UbseMemAddrBorrowExportObj& obj)
    {
        return obj.req.exportNodeId;
    }
    static size_t GetAdviceSize(const UbseMemAddrBorrowExportObj& obj)
    {
        return GetAddrSize(obj.req);
    }
    static const std::string& GetAdviceImportNodeId(const UbseMemAddrBorrowExportObj& obj)
    {
        return obj.req.importNodeId;
    }
    // 与 FD/NUMA 取 requestNodeId 不同：ADDR 卸载导出告警的请求节点取导入节点，保持既有告警语义。
    static const std::string& GetAdviceRequestNodeId(const UbseMemAddrBorrowExportObj& obj)
    {
        return obj.req.importNodeId;
    }
    static std::string GetAuditSizeText(const UbseMemAddrBorrowExportObj&)
    {
        return "";
    }
    // 与 FD/NUMA 取 req.requestId 不同：ADDR 卸载导出的请求号记录在 returnReq 上。
    static uint64_t GetLogRequestId(const UbseMemAddrBorrowExportObj& obj)
    {
        return obj.returnReq.requestId;
    }
    static UbseResult GetMmiResult(const UbseMemAddrBorrowExportObj& obj)
    {
        return UbseMmiInterface::GetInstance().AddrUnExportExecutor(obj);
    }
};
} // namespace ubse::obj::executor::traits

#endif // UBSE_AGENT_EXECUTOR_TRAITS_HPP
