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

#ifndef UBSE_IPC_COMMON_H
#define UBSE_IPC_COMMON_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
    UBSE_MEM = 0x0001,
    UBSE_ELECTION = 0x0002,
    UBSE_NODE = 0x0003,
    UBSE_LONG_LINK_REGISTER = 0x0004, // moduleCode 为向服务端注册监听长连接事件
    UBSE_URMA = 0x0005,
    UBSE_NPU = 0x0006,
    UBSE_AUDIT = 0x0007, // moduleCode 为客户端入口层(CLI)命令级审计上报
} ubse_ipc_module_code_t;

/* 审计去重权归daemon: clientRequestId不承载任何"已审计"语义, daemon对每个业务请求都在分发层落审计,
 * 不采信客户端自报的任何标记(被审计方不得关闭审计) */

#define UBSE_AUDIT_INTERFACE_MAX_LEN 64
#define UBSE_AUDIT_CONTENT_MAX_LEN 512
/* 允许上报命令级审计的入口层工具名(daemon侧白名单): 上报方不能自选接口名伪装成daemon侧接口的审计记录 */
#define UBSE_AUDIT_REPORTER_CLI "ubsectl"

/* 客户端入口层审计上报消息体：一条CLI命令级审计对应一条上报 */
typedef enum
{
    UBSE_AUDIT_TYPE_OPERATE = 0,  /* 操作审计 */
    UBSE_AUDIT_TYPE_SECURITY = 1, /* 安全审计: 证书/密钥等安全配置变更 */
} ubse_audit_type_t;

typedef struct {
    // 业务请求模块号，命令级审计填0
    uint16_t moduleCode;
    // 业务请求操作码，命令级审计填0
    uint16_t opCode;
    // 操作结果码，成功为0
    int32_t errCode;
    // 1：成功，0：失败
    uint8_t success;
    // ubse_audit_type_t, daemon按此选择审计日志类型
    uint8_t auditType;
    // 对齐保留
    uint8_t reserved[2];
    // 审计接口名, 须为daemon允许的上报来源(如UBSE_AUDIT_REPORTER_CLI)
    char interfaceName[UBSE_AUDIT_INTERFACE_MAX_LEN];
    // 审计内容
    char content[UBSE_AUDIT_CONTENT_MAX_LEN];
} ubse_audit_report_t;

typedef enum
{
    UBSE_AUDIT_REPORT = 0x0001,
} ubse_ipc_audit_op_code_t;

typedef enum
{
    UBSE_LONGLINK_FAULT_SHM = 0x0001,
    UBSE_LONGLINK_FAULT_FD = 0x0002,
    UBSE_LONGLINK_FAULT_NUMA = 0x0003,
} ubse_ipc_long_link_op_code_t;

typedef enum
{
    UBSE_MEM_FD_CREATE = 0x0001,
    UBSE_MEM_FD_WITH_LEND_INFO = 0x0002,
    UBSE_MEM_FD_CREATE_WITH_CANDIDATE = 0x0003,
    UBSE_MEM_FD_PERMISSION = 0x0004,
    UBSE_MEM_FD_GET = 0x0005,
    UBSE_MEM_FD_LIST = 0x0006,
    UBSE_MEM_FD_DELETE = 0x0007,
    UBSE_MEM_FD_GET_MEM_ID_BY_IMPORT = 0x0008,

    UBSE_MEM_NUMA_CREATE = 0x0010,
    UBSE_MEM_NUMA_WITH_LEND_INFO = 0x0011,
    UBSE_MEM_NUMA_CREATE_WITH_CANDIDATE = 0x0012,
    UBSE_MEM_NUMA_GET = 0x0013,
    UBSE_MEM_NUMA_LIST = 0x0014,
    UBSE_MEM_NUMA_DELETE = 0x0015,
    UBSE_MEM_NUMA_GET_MEM_ID_BY_IMPORT = 0x0016,

    UBSE_MEM_SHM_CREATE = 0x0020,
    UBSE_MEM_SHM_ATTACH = 0x0021,
    UBSE_MEM_SHM_GET = 0x0022,
    UBSE_MEM_SHM_LIST = 0x0023,
    UBSE_MEM_SHM_DETACH = 0x0024,
    UBSE_MEM_SHM_DELETE = 0x0025,
    UBSE_MEM_SHM_MEMID_STATUS_GET = 0x0026,
    UBSE_MEM_SHM_CREATE_WITH_AFFINITY = 0x0027,
    UBSE_MEM_SHM_LIST_WITH_PREFIX = 0x0028,
    UBSE_MEM_SHM_CREATE_WITH_LENDER = 0x0029,
    UBSE_MEM_SHM_GET_MEM_ID_BY_IMPORT = 0x002A,
    UBSE_MEM_SHM_MIGRATE = 0x002B,        // SHM故障迁移受理(SDK)
    UBSE_MEM_SHM_MIGRATE_GET = 0x002C,    // SHM故障迁移查询(SDK)
    UBSE_MEM_SHM_MIGRATE_CANCEL = 0x002D, // SHM故障迁移取消(SDK)

    UBSE_MEM_CLI_NODE_BORROW = 0x0030,
    UBSE_MEM_CLI_NODE_LEND = 0x0031,
    UBSE_MEM_CLI_BORROW_DETAIL_DEBT_PARTIAL_FETCH = 0x0032,
    UBSE_MEM_CLI_CHECK_STATUS = 0x0033,
    UBSE_MEM_CLI_CONFIG = 0x0034,
    UBSE_MEM_CLI_NUMA_STATUS = 0x0035,

    // todo 改名，删除接口简单，提供了type参数，可以合一，仅整改客户端代码
    UBSE_MEM_CLI_DELETE_MEMORY = 0x0037,
    // todo 删除,创建和查询过程不同，各类型查询结构体和接口不同，需拆分
    UBSE_MEM_CLI_NUMA_STATE_QUERY = 0x0038,

    UBSE_MEM_CLI_NUMA_CREATE = 0x0039,                // NUMA创建(CLI)
    UBSE_MEM_CLI_NUMA_INFO_GET_BY_NAME = 0x0040,      // NUMA借用关系查询(CLI)
    UBSE_MEM_CLI_FD_CREATE = 0x0041,                  // FD创建(CLI)
    UBSE_MEM_CLI_FD_INFO_GET_BY_NAME = 0x0042,        // FD借用关系查询(CLI)
    UBSE_MEM_CLI_SHM_CREATE = 0x0043,                 // SHM创建(CLI)
    UBSE_MEM_CLI_SHM_INFO_GET_BY_NAME = 0x0044,       // SHM借用关系查询(CLI)
    UBSE_MEM_CLI_SHM_ATTACH = 0x0045,                 // SHM链接(CLI)
    UBSE_MEM_CLI_SHM_DETACH = 0x0046,                 // SHM释放(CLI)
    UBSE_MEM_CLI_MEMORY_DELETE_BY_NAME_TYPE = 0x0047, // 内存删除(聚合接口)(CLI)
    // 0x0048~0x0050 已废弃(旧PID阈值模型), 0x0051~0x0052 为其他特性预留, 禁止复用
    UBSE_MEM_CLI_PROC_MEM_SET = 0x0053,            // process-mem新模型设置(CLI)
    UBSE_MEM_CLI_PROC_MEM_REMOVE = 0x0054,         // process-mem新模型删除(CLI)
    UBSE_MEM_CLI_PROC_MEM_DISPLAY_CONFIG = 0x0055, // process-mem新模型配置展示(CLI)
    UBSE_MEM_CLI_PROC_MEM_DISPLAY_DETAIL = 0x0056, // process-mem新模型进程详情展示(CLI)
} ubse_ipc_mem_op_code_t;

typedef enum
{
    UBSE_NODE_LIST = 0x0001,
    UBSE_NODE_CPU_TOPO_LIST = 0x0002,
    UBSE_NODE_NUMA_MEM_GET = 0x0003,
    UBSE_NODE_GET = 0x0004,
    UBSE_NODE_CLI_NODE_INFO = 0x0005,
    UBSE_NODE_CLI_CPU_TOPO_LIST = 0x0006,
    UBSE_CLUSTER_INFO = 0x0007,
} ubse_ipc_node_op_code_t;

typedef enum
{
    UBSE_ELECTION_QUERY_NODE_ID = 0x0001,
} ubse_ipc_election_op_code_t;

typedef enum
{
    UBSE_URMA_QOS_CREATE = 0x0001,
    UBSE_URMA_QOS_DELETE = 0x0002,
    UBSE_URMA_CLI_QOS_GET = 0x0003,
    UBSE_URMA_DEV_GET = 0x0004,
    UBSE_URMA_DEV_ALLOC = 0x0005,
    UBSE_URMA_DEV_FREE = 0x0006,
    UBSE_URMA_CLI_DEV_GET = 0x0007,
    UBSE_URMA_CLI_QOS_CREATE = 0x0008,
    UBSE_URMA_CLI_QOS_DELETE = 0x0009,
    UBSE_URMA_QOS_GET = 0x000A,
    UBSE_URMA_BUTT
} ubse_ipc_urma_op_code_t;

typedef enum
{
    UBSE_NPU_TEST = 0x0001,
    UBSE_NPU_GET_HOST_DEVICES = 0x0002,
    UBSE_NPU_ALLOC_UB_DEVICES = 0x0003,
    UBSE_NPU_FREE_UB_DEVICES = 0x0004,
    UBSE_NPU_QUERY_UBA_TID_SIZE = 0x0005,
    UBSE_NPU_QUERY_PRODUCT_TYPE = 0x0006,
} ubse_ipc_npu_op_code_t;

/* 返回(moduleCode, opCode)对应的可读接口名(如"mem.fd_create"), 未收录的组合返回"unknown";
 * 仅用于审计日志, SDK调用级与daemon直连IPC审计共用; 新增操作码时需同步维护ubse_ipc_common.cpp中的映射表 */
const char* UbseIpcApiName(uint16_t moduleCode, uint16_t opCode);

#ifdef __cplusplus
}
#endif
#endif // UBSE_IPC_COMMON_H
