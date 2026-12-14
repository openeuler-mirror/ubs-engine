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

#ifndef UBSE_MEM_OBJ_EXECUTOR_TRAITS_HPP
#define UBSE_MEM_OBJ_EXECUTOR_TRAITS_HPP

#include <atomic>
#include <string>

#include "ubse_mem_advice.h"
#include "ubse_mem_util.h"
#include "ubse_mmi_interface.h"
#include "api/ubse_mem_controller_api_common.h"
#include "src/controllers/mem/mem_decoder_utils/ubse_mem_decoder_utils.h"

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

template <class Obj>
struct UnImportTraits;

template <class Obj>
struct ExportTraits;

template <class Obj>
struct UnExportTraits;

template <>
struct ImportTraits<UbseMemAddrBorrowImportObj> {
    static constexpr MemType MEM_TYPE = MemType::ADDR;
    static constexpr auto DECODER_TYPE = mem::decoder::utils::DecoderBorrowType::ADDR;
    static constexpr const char* MISSING_NUMA_MESSAGE = "Addr import has no export numa info, name=";
    static constexpr const char* SUCCESS_MESSAGE = "Success to import, name=";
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
    static const std::string& GetMmiFailureRequestNodeId(const UbseMemAddrBorrowImportObj& obj, const std::string&)
    {
        return obj.req.importNodeId;
    }
    static std::atomic<uint64_t>& FailedCount()
    {
        return mem::controller::g_addrUnimportFailedCount;
    }
    static std::string GetAuditSizeText(const UbseMemAddrBorrowImportObj&)
    {
        return "";
    }
    static void ConfigureDecoder(mem::decoder::utils::ImportDecoderParam& param, const UbseMemAddrBorrowImportObj& obj)
    {
        mem::decoder::utils::MemDecoderUtils::SetImportDecoderParam(param, obj.req.ubseMemPrivData.wrDelayComp);
    }
    static UbseResult GetMmiResult(UbseMemAddrBorrowImportObj& obj)
    {
        return UbseMmiInterface::GetInstance().AddrImportExecutor(obj);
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
    static const std::string& GetAdviceRequestNodeId(const UbseMemAddrBorrowExportObj& obj)
    {
        return obj.req.importNodeId;
    }
    static std::string GetAuditSizeText(const UbseMemAddrBorrowExportObj&)
    {
        return "";
    }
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

#endif // UBSE_MEM_OBJ_EXECUTOR_TRAITS_HPP
