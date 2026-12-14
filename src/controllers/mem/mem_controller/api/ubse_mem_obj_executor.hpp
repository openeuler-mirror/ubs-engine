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

#ifndef UBSE_MEM_OBJ_EXECUTOR_H
#define UBSE_MEM_OBJ_EXECUTOR_H

#include "ubse_common_def.h"
#include "ubse_mmi_def.h"

// 对象执行器抽象（CRTP）：agent 侧收到履行对象后，由 Executor 完成真正的编解码/MMI 执行。
// ObjCallBackContext 统一维护最终账本状态；Executor 保留解码器/MMI 阶段所需的中间落账。
namespace ubse::obj::executor {
template <class BorrowType, class ObjType>
class ObjExecutor {
public:
    common::def::UbseResult Execute(ObjType& obj)
    {
        return static_cast<BorrowType*>(this)->DoExecute(obj);
    }
};

/**
 * @brief 宏定义：生成一个 Executor 类
 *
 * @param ClassName   要生成的类名 (例如: FdImportExecutor)
 * @param ObjType     数据对象类型 (例如: adapter_plugins::mmi::UbseMemFdBorrowImportObj)
 */
#define DEFINE_EXECUTOR(ClassName, ObjType)                                         \
    class ClassName : public ubse::obj::executor::ObjExecutor<ClassName, ObjType> { \
    public:                                                                         \
        common::def::UbseResult DoExecute(ObjType& obj);                            \
    };

DEFINE_EXECUTOR(FdImportExecutor, adapter_plugins::mmi::UbseMemFdBorrowImportObj)
DEFINE_EXECUTOR(FdExportExecutor, adapter_plugins::mmi::UbseMemFdBorrowExportObj)

DEFINE_EXECUTOR(NumaImportExecutor, adapter_plugins::mmi::UbseMemNumaBorrowImportObj)
DEFINE_EXECUTOR(NumaExportExecutor, adapter_plugins::mmi::UbseMemNumaBorrowExportObj)
DEFINE_EXECUTOR(AddrImportExecutor, adapter_plugins::mmi::UbseMemAddrBorrowImportObj)
DEFINE_EXECUTOR(AddrExportExecutor, adapter_plugins::mmi::UbseMemAddrBorrowExportObj)

#undef DEFINE_EXECUTOR

} // namespace ubse::obj::executor

#endif // UBSE_MEM_OBJ_EXECUTOR_H
