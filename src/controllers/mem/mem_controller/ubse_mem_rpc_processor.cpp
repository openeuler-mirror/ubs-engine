// Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.

#include "ubse_mem_rpc_processor.h"

#include <memory>

#include "message/ubse_mem_operation_resp_forward_simpo.h"
#include "message/ubse_mem_operation_resp_simpo.h"
#include "message/ubse_mem_return_req_simpo.h"
#include "message/ubse_mem_share_attach_req_simpo.h"
#include "message/ubse_mem_share_borrow_exportobj_simpo.h"
#include "message/ubse_mem_share_borrow_importobj_simpo.h"
#include "message/ubse_mem_share_borrow_req_simpo.h"
#include "message/ubse_mem_share_delete_import_ledger_req_simpo.h"
#include "message/ubse_mem_share_detach_req_simpo.h"
#include "message/ubse_mem_simpo_types.h"
#include "traits/ubse_obj_traits.hpp"
#include "ubse_mem_clos_cb_handler.hpp"

namespace ubse::mem::controller {
UBSE_DEFINE_THIS_MODULE("ubse");
using namespace ubse::com;
using namespace ubse::mem::controller::message;
using namespace ubse::context;
using namespace ubse::mem::traits;

UbseResult MemScheduleHandler::RegHandler()
{
    auto comModule = UbseContext::GetInstance().GetModule<ubse::com::UbseComModule>();
    if (comModule == nullptr) {
        return UBSE_ERROR;
    }

    auto ret = RegisterFdBorrowHandlers(comModule);
    if (ret != UBSE_OK) {
        return UBSE_ERROR;
    }

    ret = RegisterNumaBorrowHandlers(comModule);
    if (ret != UBSE_OK) {
        return UBSE_ERROR;
    }

    ret = RegisterAddrBorrowHandlers(comModule);
    if (ret != UBSE_OK) {
        return UBSE_ERROR;
    }

    ret = RegisterShareBorrowHandlers(comModule);
    if (ret != UBSE_OK) {
        return UBSE_ERROR;
    }

    ret = RegisterReturnHandler(comModule);
    if (ret != UBSE_OK) {
        return UBSE_ERROR;
    }
    ret = RegisterShmCreateRespHandlers(comModule);
    if (ret != UBSE_OK) {
        return UBSE_ERROR;
    }
    ret = RegisterShmAttachRespHandlers(comModule);
    if (ret != UBSE_OK) {
        return UBSE_ERROR;
    }
    ret = RegisterShmDetachRespHandlers(comModule);
    if (ret != UBSE_OK) {
        return UBSE_ERROR;
    }
    ret = RegisterClosShmMemHandlers(comModule);
    if (ret != UBSE_OK) {
        return UBSE_ERROR;
    }
    ret = RegisterClosFdMemHandlers(comModule);
    if (ret != UBSE_OK) {
        return UBSE_ERROR;
    }
    ret = RegisterClosNumaMemHandlers(comModule);
    if (ret != UBSE_OK) {
        return UBSE_ERROR;
    }
    ret = RegisterClosMemHandlers(comModule);
    if (ret != UBSE_OK) {
        return UBSE_ERROR;
    }

    return UBSE_OK;
}

namespace {
template <typename ObjType>
UbseResult RegisterObjCbHandler(const std::shared_ptr<UbseComModule>& comModule)
{
    using Traits = traits::ObjTraits<ObjType>;
    UbseComBaseMessageHandlerPtr handler = new (std::nothrow) ObjCbHandler<ObjType>();
    if (handler == nullptr) {
        UBSE_LOG_WARN << "Unable to allocate " << Traits::OBJ_NAME << " callback handler";
        return UBSE_ERROR_NULLPTR;
    }
    auto ret = comModule->RegRpcService<typename Traits::SimpoType, UbseMemCallbackMessage>(handler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register " << Traits::OBJ_NAME << " callback handler";
    }
    return ret;
}
} // namespace

UbseResult MemScheduleHandler::RegisterFdBorrowHandlers(const std::shared_ptr<UbseComModule>& comModule)
{
    UbseComBaseMessageHandlerPtr hdl = new (std::nothrow) UbseMemFdBorrowMessageHandler();
    auto ret =
        comModule->RegRpcService<ubse::simpo::util::UbseAutoSimpo<UbseMemFdBorrowReq>, UbseMemCallbackMessage>(hdl);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemFdBorrowMessageHandler";
        return ret;
    }

    if (ret = RegisterObjCbHandler<UbseMemFdBorrowExportObj>(comModule); ret != UBSE_OK) {
        return ret;
    }
    if (ret = RegisterObjCbHandler<UbseMemFdBorrowImportObj>(comModule); ret != UBSE_OK) {
        return ret;
    }

    UbseComBaseMessageHandlerPtr importForPermissionHandler = new (std::nothrow)
        UbseMemFdBorrowImportObjForPermissionCallbackMessageHandler();
    ret =
        comModule->RegRpcService<ubse::simpo::util::UbseAutoSimpo<UbseMemFdBorrowImportObj>, UbseMemOperationRespSimpo>(
            importForPermissionHandler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemFdBorrowImportObjForPermissionCallbackMessageHandler";
        return ret;
    }

    UbseComBaseMessageHandlerPtr fdPermissionHandler = new (std::nothrow) UbseMemFdPermissionHandler();
    ret = comModule->RegRpcService<UbseMemFdPermissionReqMessage, UbseMemFdPermissionRespMessage>(fdPermissionHandler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemFdPermissionHandler";
        return ret;
    }

    UbseComBaseMessageHandlerPtr fdBorrowRespHandler = new (std::nothrow) UbseMemFdBorrowRespMessageHandler();
    ret = comModule->RegRpcService<UbseMemOperationRespSimpo, UbseMemCallbackMessage>(fdBorrowRespHandler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemFdBorrowRespMessageHandler";
        return ret;
    }
    UbseComBaseMessageHandlerPtr fdReturnRespHandler = new (std::nothrow) UbseMemFdReturnRespMessageHandler();
    ret = comModule->RegRpcService<UbseMemOperationRespSimpo, UbseMemCallbackMessage>(fdReturnRespHandler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemFdReturnRespMessageHandler";
        return ret;
    }
    return UBSE_OK;
}

UbseResult MemScheduleHandler::RegisterNumaBorrowHandlers(const std::shared_ptr<UbseComModule>& comModule)
{
    UbseComBaseMessageHandlerPtr handler = new (std::nothrow) UbseMemNumaBorrowMessageHandler();
    auto ret = comModule->RegRpcService<ubse::simpo::util::UbseAutoSimpo<UbseMemNumaBorrowReq>, UbseMemCallbackMessage>(
        handler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemNumaBorrowMessageHandler";
        return ret;
    }

    if (ret = RegisterObjCbHandler<UbseMemNumaBorrowExportObj>(comModule); ret != UBSE_OK) {
        return ret;
    }
    if (ret = RegisterObjCbHandler<UbseMemNumaBorrowImportObj>(comModule); ret != UBSE_OK) {
        return ret;
    }

    UbseComBaseMessageHandlerPtr numaBorrowRespHandler = new (std::nothrow) UbseMemNumaBorrowRespMessageHandler();
    ret = comModule->RegRpcService<UbseMemOperationRespSimpo, UbseMemCallbackMessage>(numaBorrowRespHandler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemFdBorrowRespMessageHandler";
        return ret;
    }
    UbseComBaseMessageHandlerPtr numaReturnRespHandler = new (std::nothrow) UbseMemNumaReturnRespMessageHandler();
    ret = comModule->RegRpcService<UbseMemOperationRespSimpo, UbseMemCallbackMessage>(numaReturnRespHandler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemFdReturnRespMessageHandler";
        return ret;
    }
    return UBSE_OK;
}

UbseResult MemScheduleHandler::RegisterAddrBorrowHandlers(const std::shared_ptr<UbseComModule>& comModule)
{
    UbseComBaseMessageHandlerPtr handler = new (std::nothrow) UbseMemAddrBorrowMessageHandler();
    auto ret = comModule->RegRpcService<ubse::simpo::util::UbseAutoSimpo<UbseMemAddrBorrowReq>, UbseMemCallbackMessage>(
        handler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemAddrBorrowMessageHandler";
        return ret;
    }

    if (ret = RegisterObjCbHandler<UbseMemAddrBorrowExportObj>(comModule); ret != UBSE_OK) {
        return ret;
    }
    if (ret = RegisterObjCbHandler<UbseMemAddrBorrowImportObj>(comModule); ret != UBSE_OK) {
        return ret;
    }

    return UBSE_OK;
}

UbseResult MemScheduleHandler::RegisterShareBorrowHandlers(const std::shared_ptr<UbseComModule>& comModule)
{
    UbseComBaseMessageHandlerPtr borrowHandler = new (std::nothrow) UbseMemShareBorrowMessageHandler();
    auto ret = comModule->RegRpcService<UbseMemShareBorrowReqSimpo, UbseMemCallbackMessage>(borrowHandler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemShareBorrowMessageHandler";
        return ret;
    }

    UbseComBaseMessageHandlerPtr attachHandler = new (std::nothrow) UbseMemShareAttachMessageHandler();
    ret = comModule->RegRpcService<UbseMemShareAttachReqSimpo, UbseMemCallbackMessage>(attachHandler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemShareAttachMessageHandler";
        return ret;
    }

    UbseComBaseMessageHandlerPtr detachHandler = new (std::nothrow) UbseMemShareDetachMessageHandler();
    ret = comModule->RegRpcService<UbseMemShareDetachReqSimpo, UbseMemCallbackMessage>(detachHandler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemShareDetachMessageHandler";
        return ret;
    }

    if (ret = RegisterObjCbHandler<UbseMemShareBorrowExportObj>(comModule); ret != UBSE_OK) {
        return ret;
    }

    if (ret = RegisterObjCbHandler<UbseMemShareBorrowImportObj>(comModule); ret != UBSE_OK) {
        return ret;
    }

    return UBSE_OK;
}

UbseResult MemScheduleHandler::RegisterReturnHandler(const std::shared_ptr<UbseComModule>& comModule)
{
    UbseComBaseMessageHandlerPtr fdHandler = new (std::nothrow) UbseMemFdReturnHandler();
    auto ret = comModule->RegRpcService<UbseMemReturnReqSimpo, UbseMemCallbackMessage>(fdHandler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemFdReturnHandler";
        return ret;
    }
    UbseComBaseMessageHandlerPtr numaHandler = new (std::nothrow) UbseMemNumaReturnHandler();
    ret = comModule->RegRpcService<UbseMemReturnReqSimpo, UbseMemCallbackMessage>(numaHandler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemNumaReturnHandler";
        return ret;
    }
    UbseComBaseMessageHandlerPtr shareHandler = new (std::nothrow) UbseMemShareReturnHandler();
    ret = comModule->RegRpcService<UbseMemReturnReqSimpo, UbseMemCallbackMessage>(shareHandler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemShareReturnHandler";
        return ret;
    }
    UbseComBaseMessageHandlerPtr addrHandler = new (std::nothrow) UbseMemAddrReturnHandler();
    ret = comModule->RegRpcService<UbseMemReturnReqSimpo, UbseMemCallbackMessage>(addrHandler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemAddrReturnHandler";
        return ret;
    }
    UbseComBaseMessageHandlerPtr respHandler = new (std::nothrow) UbseMemReturnRespHandler();
    ret = comModule->RegRpcService<UbseMemOperationRespSimpo, UbseMemCallbackMessage>(respHandler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemReturnRespHandler";
        return ret;
    }
    return UBSE_OK;
}

UbseResult MemScheduleHandler::RegisterShmCreateRespHandlers(const std::shared_ptr<UbseComModule>& comModule)
{
    UbseComBaseMessageHandlerPtr handler = new (std::nothrow) UbseMemShmCreateRespMessageHandler();
    auto ret = comModule->RegRpcService<UbseMemOperationRespSimpo, UbseMemCallbackMessage>(handler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemReturnMessageHandler";
        return ret;
    }
    return UBSE_OK;
}

UbseResult MemScheduleHandler::RegisterShmAttachRespHandlers(const std::shared_ptr<UbseComModule>& comModule)
{
    UbseComBaseMessageHandlerPtr handler = new (std::nothrow) UbseMemShmAttachRespMessageHandler();
    auto ret = comModule->RegRpcService<UbseMemOperationRespSimpo, UbseMemCallbackMessage>(handler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemReturnMessageHandler";
        return ret;
    }
    return UBSE_OK;
}

UbseResult MemScheduleHandler::RegisterShmDetachRespHandlers(const std::shared_ptr<UbseComModule>& comModule)
{
    UbseComBaseMessageHandlerPtr handler = new (std::nothrow) UbseMemShmDetachRespMessageHandler();
    auto ret = comModule->RegRpcService<UbseMemOperationRespSimpo, UbseMemCallbackMessage>(handler);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemReturnMessageHandler";
        return ret;
    }
    return UBSE_OK;
}

namespace {
template <typename Flow>
UbseResult RegisterClosCbHandler(const std::shared_ptr<UbseComModule>& comModule)
{
    UbseComBaseMessageHandlerPtr handler = new (std::nothrow) ClosCbHandler<Flow>();
    if (handler == nullptr) {
        return UBSE_ERROR_NULLPTR;
    }
    return comModule->RegRpcService<typename Flow::SimpoType, UbseMemCallbackMessage>(handler);
}
} // namespace

// 流程清单展开注册
#define UBSE_REGISTER_CLOS_FLOW(Flow)                                                \
    if (auto ret = RegisterClosCbHandler<traits::Flow>(comModule); ret != UBSE_OK) { \
        UBSE_LOG_WARN << "Unable to register " #Flow;                                \
        return ret;                                                                  \
    }

UbseResult MemScheduleHandler::RegisterClosFdMemHandlers(const std::shared_ptr<UbseComModule>& comModule)
{
    UBSE_CLOS_FD_FLOWS(UBSE_REGISTER_CLOS_FLOW)
    return UBSE_OK;
}

UbseResult MemScheduleHandler::RegisterClosNumaMemHandlers(const std::shared_ptr<UbseComModule>& comModule)
{
    UBSE_CLOS_NUMA_FLOWS(UBSE_REGISTER_CLOS_FLOW)
    return UBSE_OK;
}

UbseResult MemScheduleHandler::RegisterClosMemHandlers(const std::shared_ptr<UbseComModule>& comModule)
{
    UBSE_CLOS_ADDR_FLOWS(UBSE_REGISTER_CLOS_FLOW)
    UbseComBaseMessageHandlerPtr borrowResultNotifyForward = new (std::nothrow)
        UbseMemBorrowResultNotifyForwardMessageHandler();
    if (borrowResultNotifyForward == nullptr) {
        UBSE_LOG_WARN << "Unable to allocate UbseMemBorrowResultNotifyForwardMessageHandler";
        return UBSE_ERROR_NULLPTR;
    }
    auto ret =
        comModule->RegRpcService<UbseMemOperationRespForwardSimpo, UbseMemCallbackMessage>(borrowResultNotifyForward);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemBorrowResultNotifyForwardMessageHandler";
        return ret;
    }
    return UBSE_OK;
}

#undef UBSE_REGISTER_CLOS_FLOW

UbseResult MemScheduleHandler::RegisterClosShmMemHandlers(const std::shared_ptr<UbseComModule>& comModule)
{
    UbseComBaseMessageHandlerPtr borrowGlobalMaster = new (std::nothrow) UbseMemShareBorrowGlobalMasterMessageHandler();
    auto ret = comModule->RegRpcService<UbseMemShareBorrowReqSimpo, UbseMemCallbackMessage>(borrowGlobalMaster);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemShareBorrowGlobalMasterMessageHandler";
        return ret;
    }

    UbseComBaseMessageHandlerPtr attachGlobalMaster = new (std::nothrow) UbseMemShareAttachGlobalMasterMessageHandler();
    ret = comModule->RegRpcService<UbseMemShareAttachReqSimpo, UbseMemCallbackMessage>(attachGlobalMaster);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemShareAttachGlobalMasterMessageHandler";
        return ret;
    }

    UbseComBaseMessageHandlerPtr returnGlobalMaster = new (std::nothrow) UbseMemShareReturnGlobalMasterMessageHandler();
    ret = comModule->RegRpcService<UbseMemReturnReqSimpo, UbseMemCallbackMessage>(returnGlobalMaster);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemShareReturnGlobalMasterMessageHandler";
        return ret;
    }

    UbseComBaseMessageHandlerPtr borrowGlobalToExportCascadeMaster = new (std::nothrow)
        UbseMemShareBorrowGlobalToCascadeMessageHandler();
    ret = comModule->RegRpcService<UbseMemShareBorrowExportobjSimpo, UbseMemCallbackMessage>(
        borrowGlobalToExportCascadeMaster);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemShareBorrowGlobalToCascadeMessageHandler";
        return ret;
    }

    UbseComBaseMessageHandlerPtr exportCascadeMasterToGlobal = new (std::nothrow)
        UbseMemShareBorrowCascadeToGlobalMessageHandler();
    ret =
        comModule->RegRpcService<UbseMemShareBorrowExportobjSimpo, UbseMemCallbackMessage>(exportCascadeMasterToGlobal);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemShareBorrowCascadeToGlobalMessageHandler";
        return ret;
    }

    UbseComBaseMessageHandlerPtr deleteCascadeMaster = new (std::nothrow)
        UbseMemShareDeleteCascadeMasterMessageHandler();
    ret = comModule->RegRpcService<UbseMemShareBorrowExportobjSimpo, UbseMemCallbackMessage>(deleteCascadeMaster);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemShareDeleteCascadeMasterMessageHandler";
        return ret;
    }

    UbseComBaseMessageHandlerPtr deleteImportLedgerCascadeMaster = new (std::nothrow)
        UbseMemCascadeDeleteShareImportDebtsMessageHandler();
    ret = comModule->RegRpcService<UbseMemShareDeleteImportLedgerReqSimpo, UbseMemCallbackMessage>(
        deleteImportLedgerCascadeMaster);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemCascadeDeleteShareImportDebtsMessageHandler";
        return ret;
    }

    UbseComBaseMessageHandlerPtr deleteCascadeMasterToGlobal = new (std::nothrow)
        UbseMemShareDeleteCascadeToGlobalMessageHandler();
    ret =
        comModule->RegRpcService<UbseMemShareBorrowExportobjSimpo, UbseMemCallbackMessage>(deleteCascadeMasterToGlobal);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemShareDeleteCascadeToGlobalMessageHandler";
        return ret;
    }

    UbseComBaseMessageHandlerPtr attachGlobalToImportCascadeMaster = new (std::nothrow)
        UbseMemShareAttachGlobalToCascadeMessageHandler();
    ret = comModule->RegRpcService<UbseMemShareBorrowImportobjSimpo, UbseMemCallbackMessage>(
        attachGlobalToImportCascadeMaster);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemShareAttachGlobalToCascadeMessageHandler";
        return ret;
    }

    UbseComBaseMessageHandlerPtr importCascadeMasterToGlobal = new (std::nothrow)
        UbseMemShareAttachCascadeToGlobalMessageHandler();
    ret =
        comModule->RegRpcService<UbseMemShareBorrowImportobjSimpo, UbseMemCallbackMessage>(importCascadeMasterToGlobal);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemShareAttachCascadeToGlobalMessageHandler";
        return ret;
    }

    UbseComBaseMessageHandlerPtr detachPdMaster = new (std::nothrow) UbseMemShareDetachManageMessageHandler();
    ret = comModule->RegRpcService<UbseMemShareDetachReqSimpo, UbseMemCallbackMessage>(detachPdMaster);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemShareDetachManageMessageHandler";
        return ret;
    }

    UbseComBaseMessageHandlerPtr detachGlobalMaster = new (std::nothrow) UbseMemShareDetachGlobalMessageHandler();
    ret = comModule->RegRpcService<UbseMemShareDetachReqSimpo, UbseMemCallbackMessage>(detachGlobalMaster);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemShareDetachGlobalMessageHandler";
        return ret;
    }

    UbseComBaseMessageHandlerPtr detachCascadeMaster = new (std::nothrow) UbseMemShareDetachCascadeMessageHandler();
    ret = comModule->RegRpcService<UbseMemShareDetachReqSimpo, UbseMemCallbackMessage>(detachCascadeMaster);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemShareDetachCascadeMessageHandler";
        return ret;
    }

    UbseComBaseMessageHandlerPtr detachCascadeMasterToGlobal = new (std::nothrow)
        UbseMemShareDetachCascadeToGlobalMessageHandler();
    ret =
        comModule->RegRpcService<UbseMemShareBorrowImportobjSimpo, UbseMemCallbackMessage>(detachCascadeMasterToGlobal);
    if (ret != UBSE_OK) {
        UBSE_LOG_WARN << "Unable to register UbseMemShareDetachCascadeToGlobalMessageHandler";
        return ret;
    }

    return UBSE_OK;
}
} // namespace ubse::mem::controller
