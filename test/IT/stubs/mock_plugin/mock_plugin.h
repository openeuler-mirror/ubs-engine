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

#ifndef UBS_ENGINE_MOCK_PLUGIN_H
#define UBS_ENGINE_MOCK_PLUGIN_H

#include <cstdint>
#include <string>
#include "ubse_common_def.h"
#include "ubse_logger.h"
#include "ubse_mem_controller.h"
#include "ubse_ras.h"

#define MOCK_PLUGIN_MODULE_NAME "mock_plugin"
#define MOCK_PLUGIN_MODULE_CODE 333

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 插件初始化函数，由 PluginManager dlsym 后调用
 * @param modCode 模块代码
 * @return 0为成功，其他为失败
 */
uint32_t UbsePluginInit(uint16_t modCode);

/**
 * @brief 插件反初始化函数
 */
void UbsePluginDeInit(void);

#ifdef __cplusplus
}
#endif

/**
 * @brief 节点故障回调：PANIC/REBOOT/KERNEL_REBOOT 时执行 numa 内存迁移，
 *        模拟 mempooling (RMRS) 的行为
 */
uint32_t MockPluginFaultHandle(ubse::ras::ALARM_FAULT_TYPE alarmFaultEvent, std::string faultInfo);

/**
 * @brief OOM 回调：大页 OOM 时查询本节点借用账本，向其他节点新借内存，
 *        模拟 virt_agent 的逃逸借用行为
 */
uint32_t MockPluginOomHandle(ubse::ras::ALARM_FAULT_TYPE alarmFaultEvent, std::string faultInfo);

/**
 * @brief 测试命令入口：经 ALARM_MEM_FAULT(1013) 载荷调用 addr 借用相关插件面接口
 *
 * 支持命令（仅用 RAS 白名单字符）:
 *   ADDR_CREATE_{name:<n>,borrower:<nodeId>,slot:<slotId>,pid:<pid>,flag:<f>,mode:<m>,va0:<hexaddr>:<size>,...}
 *   ADDR_DELETE_{name:<n>,borrower:<nodeId>}
 *   ADDR_DEBT_{node:<nodeId>}
 * 执行结果写入 <workDir>/mock_plugin_addr_result（daemon CWD/UBSE_IT_SYSFS_DIR 推得）。
 */
uint32_t MockPluginAddrHandle(ubse::ras::ALARM_FAULT_TYPE alarmFaultEvent, std::string faultInfo);

/**
 * @brief ADDR 命令通道回调：复用 ALARM_MEM_FAULT(1013) 事件承载命令，在插件内调用 addr 借用/删除/账本查询接口
 *
 * IT 侧通过 ItXalarmHelper::InjectMemFaultEvent 下发命令（1013 路径不自动 ack，结果以文件回传）。
 *
 * faultInfo 格式（',' 分隔，固定 12 个字段，未使用字段留空）：
 *   addr_cmd,<seq>,<op>,<name>,<borrowNodeId>,<lenderSlotId>,<lenderSocketId>,<pid>,<flag>,<exportAccessMode>,<vaList>,<queryNodeId>
 * 分隔符与内容只能使用 sentry 白名单字符（字母数字与 _ {} ' " : [] , 空格 -），
 * 否则 sentry_observer 的 hasInvalidChars 会直接丢弃该事件（';'、'|'、换行均非法）。
 *
 * - <seq>              命令序号，用于结果文件名
 * - <op>               create / delete / query
 * - <name>             借用标识
 * - <borrowNodeId>     借入节点 nodeId
 * - <lenderSlotId>     借出节点标识，服务端按 nodeId 解析
 * - <lenderSocketId>   借出节点 socket，可留空(默认 -1)
 * - <pid>              借出进程 PID
 * - <flag>             借用属性，0 接力模式，1 非写接力
 * - <exportAccessMode> 导出端访问模式，0/1，其他值由服务端降级为 0
 * - <vaList>           地址段列表，格式 addr:size-addr:size（十进制或 0x 十六进制）
 * - <queryNodeId>      query 操作查询的节点 nodeId
 *
 * 结果文件：daemon CWD（节点 workDir）下的 ./it_addr_cmd_result_<seq>，先写 .tmp 再 rename。
 * 内容为 key=value 行：
 *   op=<op>
 *   ret=<返回码>
 *   count=<条目数>
 *   item<i>.name / .size / .numaId / .lenderSlotId / .lenderPid / .importSlotId
 */
uint32_t MockPluginAddrCmdHandle(ubse::ras::ALARM_FAULT_TYPE alarmFaultEvent, std::string faultInfo);

#endif // UBS_ENGINE_MOCK_PLUGIN_H
