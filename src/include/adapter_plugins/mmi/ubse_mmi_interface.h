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

#ifndef UBSE_MMI_INTERFACE_H
#define UBSE_MMI_INTERFACE_H
#include "ubse_def.h"
#include "ubse_common_def.h"
#include "ubse_mmi_def.h"

namespace ubse::adapter_plugins::mmi {
using ubse::common::def::UbseResult;
class UbseMmiInterface {
public:
    virtual ~UbseMmiInterface() = default;

    static UbseMmiInterface& GetInstance();

    /**
    * @brief   从obmm恢复对象数据
    *
    * @param memBorrowObj      [IN]/[OUT] 该节点所有的对象数据
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult GetObjData(NodeMemDebtInfo& memBorrowObj) = 0;

    /**
    * @brief   fd借用import permission操作执行器
    *
    * @param importObj      [IN]/[OUT] fd类型借用内存导入对象
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult FdImportPermissionExecutor(UbseMemFdBorrowImportObj& importObj) = 0;

    /**
    * @brief   fd借用import操作执行器
    *
    * @param importObj      [IN]/[OUT] fd类型借用内存导入对象
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult FdImportExecutor(UbseMemFdBorrowImportObj& importObj) = 0;

    /**
    * @brief   fd借用unimport操作执行器
    *
    * @param importObj      [IN] fd类型借用内存导入对象
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult FdUnImportExecutor(const UbseMemFdBorrowImportObj& importObj) = 0;

    /**
    * @brief   fd借用export对象的执行器
    *
    * @param exportObj      [IN]/[OUT] fd类型借用内存导出对象
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult FdExportExecutor(UbseMemFdBorrowExportObj& exportObj) = 0;

    /**
    * @brief   fd借用export对象的unexport操作执行器
    *
    * @param exportObj      [IN] fd类型借用内存导出对象
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult FdUnExportExecutor(const UbseMemFdBorrowExportObj& exportObj) = 0;

    /**
    * @brief   numa借用import对象的执行器
    *
    * @param importObj      [IN]/[OUT] numa类型借用内存导入对象
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult NumaImportExecutor(UbseMemNumaBorrowImportObj& importObj) = 0;

    /**
    * @brief   numa借用import对象的unimport操作执行器
    *
    * @param importObj      [IN] numa类型借用内存导入对象
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult NumaUnImportExecutor(const UbseMemNumaBorrowImportObj& importObj) = 0;

    /**
    * @brief   numa借用export对象的执行器
    *
    * @param exportObj      [IN]/[OUT] numa类型借用内存导出对象
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult NumaExportExecutor(UbseMemNumaBorrowExportObj& exportObj) = 0;

    /**
    * @brief   numa借用export对象的unexport操作执行器
    *
    * @param exportObj      [IN] numa类型借用内存导出对象
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult NumaUnExportExecutor(const UbseMemNumaBorrowExportObj& exportObj) = 0;

    /**
    * @brief   shm借用import对象的执行器
    *
    * @param importObj      [IN]/[OUT] shm类型借用内存导入对象
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult ShmImportExecutor(UbseMemShareBorrowImportObj& importObj) = 0;

    /**
    * @brief   shm借用import对象的unimport执行器
    *
    * @param importObj      [IN] shm类型借用内存导入对象
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult ShmUnImportExecutor(const UbseMemShareBorrowImportObj& importObj) = 0;

    /**
    * @brief   shm借用export对象的执行器
    *
    * @param exportObj      [IN]/[OUT] shm类型借用内存导出对象
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult ShmExportExecutor(UbseMemShareBorrowExportObj& exportObj) = 0;

    /**
    * @brief   shm类型借用内存导出对象的unexport操作执行器
    *
    * @param exportObj      [IN] shm类型借用内存导出对象的unexport操作执行器
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult ShmUnExportExecutor(const UbseMemShareBorrowExportObj& exportObj) = 0;

    /**
    * @brief   shm类型故障迁移块级切换begin_import执行器（导入节点侧）
    *
    * @param switchObj      [IN] 迁移切换入参，由Agent按本地导入账本及当前目标块组装
    * @return UbseResult    0：操作成功；非0：失败
    */
    virtual UbseResult ShmSwitchBeginImportExecutor(const UbseMemShmSwitchObj& switchObj) = 0;

    // 目标节点已导入时执行begin_export：复用导入memId，desc输出当前块临时导出描述，仅供本轮迁移内部使用。
    virtual UbseResult ShmSwitchBeginExportExecutor(const UbseMemShmSwitchExportObj& switchObj,
                                                    ubse_mem_obmm_mem_desc& desc) = 0;

    /**
    * @brief   shm类型故障迁移块级切换end执行器（导入节点设备及迁移目标节点的原导入设备共用）
    *
    * @param switchObj      [IN] 迁移切换入参（复用 name/oldImportMemId 供日志与定位）
    * @param success        [IN] 迁移是否成功，映射为 obmm 的 int（1/0）
    * @return UbseResult    0：成功；UBSE_ERROR_AGAIN：内核收尾中可重试；UBSE_MMI_OBMM_SWITCH_NOT_EXIST：切换已不存在
    */
    virtual UbseResult ShmSwitchEndExecutor(const UbseMemShmSwitchObj& switchObj, bool success) = 0;

    /**
    * @brief   按本地memId读取obmm设备内核切换状态(sysfs switch_state)，gap内可正常读取
    *
    * @param memId           [IN]  本地设备memId
    * @param switchState     [OUT] obmm切换状态(ObmmSwitchState)
    * @return UbseResult    0：读取成功；非0：失败(不能当成IDLE)
    */
    virtual UbseResult ReadShmSwitchState(uint64_t memId, ObmmSwitchState& switchState) = 0;

    /**
    * @brief   shm类型故障迁移块级双后端映射拷贝执行器
    *
    * @param memId          [IN] 切换间隙内的设备ID
    * @param size           [IN] 块大小(字节)，对SWITCH_OLD/SWITCH_NEW双映射执行整块拷贝
    * @param srcCacheable   [IN] 源访问属性；本地源(自attach自己导出)恒为true(CC)，远端源跟随源导出侧实际cacheable模式(true(CC)/false(NC))
    * @param dstCacheable   [IN] 目标访问属性；由调用方按导入请求携带的cacheableFlag决定，true(CC)，false(NC)
    * @return UbseResult    0：操作成功；非0：失败
    */
    virtual UbseResult ShmMigrateCopyExecutor(uint64_t memId, uint64_t size, bool srcCacheable, bool dstCacheable) = 0;

    // end后读取已生效的单块信息；gap返回UBSE_ERR_MIGRATE_IN_PROGRESS，不扫描或卸载其他设备。
    virtual UbseResult ReadShmMigrationBlock(uint64_t localMemId, const UbseMemMigrateRpcInfo& info,
                                             UbseMemMigrateBlockData& block) = 0;

    /**
    * @brief   addr借用import对象的执行器
    *
    * @param importObj      [IN]/[OUT] addr类型借用内存导入对象
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult AddrImportExecutor(UbseMemAddrBorrowImportObj& importObj) = 0;

    /**
    * @brief   addr借用import对象的unimport操作执行器
    *
    * @param importObj      [IN] addr类型借用内存导入对象
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult AddrUnImportExecutor(const UbseMemAddrBorrowImportObj& importObj) = 0;

    /**
    * @brief   addr借用export对象的执行器
    *
    * @param exportObj      [IN]/[OUT] addr类型借用内存导出对象
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult AddrExportExecutor(UbseMemAddrBorrowExportObj& exportObj) = 0;

    /**
    * @brief   addr借用export对象unexport操作的执行器
    *
    * @param exportObj      [IN] addr类型借用内存导出对象
    * @return UbseResult    0：操作成功；非0：获取失败
    */
    virtual UbseResult AddrUnExportExecutor(const UbseMemAddrBorrowExportObj& exportObj) = 0;

    /**
    * @brief   预上线远端内存，以远端numa的形式呈现
    *
    * @param cnaTopoInfos      [IN] cna的连线关系
    * @param preImportSize      [IN] 预上线内存的大小,单位是字节
    * @return UbseResult    0：操作成功；非0：操作失败
    */
    virtual UbseResult PreOnline(const std::vector<SocketCnaInfo>& cnaTopoInfos, uint64_t preImportSize) = 0;

    /**
    * @brief   下线预上线的内存
    *
    * @return UbseResult    0：操作成功；非0：操作失败
    */
    virtual UbseResult UnPreOnline() = 0;

    // 新增虚函数统一追加在接口末尾，避免改变既有虚函数的 vtable 槽位（插件 so 混合版本加载安全）
    /**
    * @brief   查询本节点 libobmm 是否具备 shm 故障迁移块级切换能力（obmm_switch_* 符号是否已加载）
    *
    * @return bool    true：支持迁移切换；false：不支持（旧版本 libobmm 未导出切换符号）
    */
    virtual bool IsShmSwitchSupported() = 0;
};
} // namespace ubse::adapter_plugins::mmi
#endif // UBSE_MMI_INTERFACE_H
