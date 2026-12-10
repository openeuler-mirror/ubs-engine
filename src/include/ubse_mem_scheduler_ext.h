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

#ifndef UBSE_MEM_SCHEDULER_EXT_H
#define UBSE_MEM_SCHEDULER_EXT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 调度扩展接口返回码: 0 成功, 非 0 失败 */
#define UBSE_SCHED_EXT_OK 0
#define UBSE_SCHED_EXT_INVALID_ARG 1
#define UBSE_SCHED_EXT_NAME_CONFLICT 2
#define UBSE_SCHED_EXT_NOT_SUPPORTED 3

/* 扩展名缓冲区上限(含 '\0'); 合法名最长 63 字符, 校验为长度 >= 64 即拒绝 */
#define UBSE_SCHED_EXT_NAME_MAX 64
#define UBSE_SCHED_EXT_REASON_MAX 256
/* 单个插件指标载荷上限: 随节点信息按 2 秒周期上报, 过大会放大广播开销 */
#define UBSE_SCHED_EXT_METRIC_MAX_BYTES 256

/* 插件指标值: 随节点信息上报, 供调度扩展回调按 moduleCode 读取; 载荷由插件自行编解码 */
typedef struct UbseSchedExtNumaMetric {
    uint16_t moduleCode;
    const char* payload; /* 不透明字节载荷, 仅在回调执行期间有效 */
    size_t payloadLen;
} UbseSchedExtNumaMetric;

/* 回调视角的 NUMA 只读视图, 由 ubse 在回调期间构造并持有, 回调返回后失效 */
typedef struct UbseSchedExtNumaView {
    uint32_t numaId;
    uint64_t memTotal; /* 本 NUMA 可借出内存总量(allocator 池容量, 按 pmd 映射比例折算), 单位 byte */
    uint64_t memUsed;  /* 已使用量, 单位 byte */
    uint64_t memFree;  /* 可借出空闲量, 单位 byte */
    uint64_t memLent;  /* 已借出量, 单位 byte */
    uint64_t memShared;                    /* 共享借出量, 单位 byte */
    const UbseSchedExtNumaMetric* metrics; /* 本 NUMA 上报的插件指标数组 */
    size_t metricCount;
} UbseSchedExtNumaView;

/* 回调视角的候选 socket 只读视图 */
typedef struct UbseSchedExtSocketView {
    const char* nodeId;
    uint32_t socketId;
    uint64_t maxLentSize;    /* socket 可借出上限, 单位 byte, 0 表示不限制 */
    uint64_t lentCount;      /* socket 已借出笔数 */
    uint32_t maxExportTimes; /* socket 导出次数上限 */
    const UbseSchedExtNumaView* numas;
    size_t numaCount;
} UbseSchedExtSocketView;

/* 请求参数类型: params 数组条目的类型标记, 值一律为扁平文本编码, 编码约定见 UbseSchedExtParam */
typedef enum UbseSchedExtParamType
{
    UBSE_SCHED_EXT_PARAM_UNKNOWN = 0,          /* 核心未识别的参数类型, 不出现在视图 */
    UBSE_SCHED_EXT_PARAM_BOOL = 1,             /* "0" 或 "1" */
    UBSE_SCHED_EXT_PARAM_INT = 2,              /* 十进制有符号整数 */
    UBSE_SCHED_EXT_PARAM_UINT64 = 3,           /* 十进制无符号整数 */
    UBSE_SCHED_EXT_PARAM_STR = 4,              /* 原始字符串 */
    UBSE_SCHED_EXT_PARAM_STR_LIST = 5,         /* 元素以 '\n' 连接的字符串列表 */
    UBSE_SCHED_EXT_PARAM_LENDER_INFO_LIST = 6, /* 借出方信息列表, 编码见下 */
    UBSE_SCHED_EXT_PARAM_LINK_INFO = 7         /* 指定链路信息, 编码见下 */
} UbseSchedExtParamType;

/*
 * 请求参数条目: 调度请求全量参数的扁平视图。key 为参数名, value 为扁平文本编码,
 * 仅在回调执行期间有效。编码约定:
 * - LENDER_INFO_LIST: 每条记录以 '\n' 分隔, 字段以 '\t' 分隔,
 *   顺序为 nodeId\tsocketId\tnumaId\tportId\tsize, socketId/numaId/portId
 *   为 UINT32_MAX(无效)时对应字段为空;
 * - LINK_INFO: 单个记录, 字段以 '\t' 分隔, 顺序为 lenderNode\tlenderSocketId\tlenderPort,
 *   无效整数对应字段为空。
 */
typedef struct UbseSchedExtParam {
    const char* key;
    int type; /* UbseSchedExtParamType */
    const char* value;
    size_t valueLen;
} UbseSchedExtParam;

/* 回调视角的调度请求只读视图: 决策相关请求参数以 params 数组提供(扁平编码),
 * 已暴露在标量字段的(requestMode/requestNodeId/importNodeId/requestSize/highWatermark)
 * 不再重复出现在 params 中。 */
typedef struct UbseSchedExtRequestView {
    int requestMode; /* 0=BORROW, 1=SHARE */
    const char* requestNodeId;
    const char* importNodeId;
    uint64_t requestSize;            /* 单位 byte */
    size_t highWatermark;            /* 借入方高水位百分比 [0,100] */
    const UbseSchedExtParam* params; /* 请求参数数组, 按键升序, 回调期间有效 */
    size_t paramCount;
} UbseSchedExtRequestView;

/*
 * 自定义过滤器回调: 返回 0 保留该 socket, 非 0 剔除;
 * reason 为可选的剔除原因, 由 ubse 记录到调度日志。
 */
typedef int (*UbseSchedExtFilterFn)(void* ctx, const UbseSchedExtRequestView* request,
                                    const UbseSchedExtSocketView* socket, char* reason, size_t reasonLen);

/*
 * 自定义评分器回调: 返回 0 且写入 cost(越小越优, 须归一化到 [0,1], 越界会被 clamp 并告警);
 * 返回非 0 表示评分失败, 调度请求失败。权重取注册时传入的 defaultWeight。
 */
typedef int (*UbseSchedExtScoreFn)(void* ctx, const UbseSchedExtRequestView* request,
                                   const UbseSchedExtSocketView* socket, double* cost, char* reason, size_t reasonLen);

/*
 * 自定义 NUMA 评分器回调: 按单个 NUMA 视图评分, 返回 0 且写入 cost(越小越优, 须归一化到 [0,1],
 * 越界会被 clamp 并告警); 返回非 0 表示评分失败, 调度请求失败。用于影响 socket 内 NUMA 的选择顺序,
 * 权重取注册时传入的 defaultWeight, numa 视图的 metrics 为插件自身上报的数据。
 */
typedef int (*UbseSchedExtNumaScoreFn)(void* ctx, const UbseSchedExtRequestView* request,
                                       const UbseSchedExtSocketView* socket, const UbseSchedExtNumaView* numa,
                                       double* cost, char* reason, size_t reasonLen);

/* 通用 NUMA 指标提供者入参: ubse 节点采集本节点 NUMA 信息时逐 NUMA 回调 */
typedef struct UbseSchedExtLenderNumaInput {
    const char* nodeId;
    uint32_t numaId;
    uint64_t numaTotalKb; /* 本 NUMA 总内存, 单位 KB */
    uint64_t nodeTotalKb; /* 本节点各 NUMA 总内存之和, 单位 KB, 用于按占比拆分阈值 */
    uint64_t numaFreeKb;  /* 本 NUMA 空闲内存, 单位 KB */
} UbseSchedExtLenderNumaInput;

/*
 * 通用 NUMA 指标提供者: 将插件自定义编码的载荷写入 buf 并返回写入长度(不得超过 bufLen),
 * 随节点信息上报后由调度扩展回调通过 NumaView.metrics 按 moduleCode 读取;
 * 返回 0 表示本 NUMA 无该指标。buf 容量为 UBSE_SCHED_EXT_METRIC_MAX_BYTES。
 * 数据分级提示: 载荷随节点信息上报到主节点并广播到集群其他节点, 属全集群可见面,
 * 只应编码数值/度量等非敏感数据, 不得放入进程名、路径、身份标识等敏感信息。
 */
typedef uint32_t (*UbseSchedExtNumaPayloadFn)(void* ctx, const UbseSchedExtLenderNumaInput* numa, char* buf,
                                              size_t bufLen);

/*
 * 注册自定义过滤器/评分器/NUMA 评分器/通用 NUMA 指标提供者。
 * moduleCode 为 UbsePluginInit 入参, ubse 在 dlclose 插件前会按 moduleCode
 * 自动调用 UbseSchedExtUnregisterAll 注销该插件的全部回调。
 * 过滤器/评分器/NUMA 评分器需由请求方通过 UbseMemNumaCreateOpt.extraFilterNames/
 * extraScoreNames/extraNumaScoreNames opt-in 后才参与对应请求; NUMA 评分器在
 * 请求 opt-in 后影响已选 socket 内各 NUMA 的选择顺序。指标提供者的载荷在本节点
 * 逐 NUMA 采集时以 moduleCode 为键写入节点信息 extMetrics, 随节点信息上报主节点并广播到
 * 集群其他节点(全集群可见面), ubse 只透传不解释, 由插件自己的过滤器/评分器读回使用;
 * 注册后即生效, 无需请求 opt-in。
 * 回调的 request 视图携带决策相关全量请求参数(params 数组, 扁平编码见 UbseSchedExtParam),
 * 插件可按 key 读取, 例如 affinitySocketId/samePlanePrefer/lenderInfos/linkInfo/schedulerMode 等。
 * 回调在 ubse 调度/采集线程执行, 回调契约(违反会导致调度/采集停摆或错误):
 *   1. 回调必须非阻塞、快速返回; 框架无超时保护, 一次卡死即拖停调度与节点状态处理;
 *   2. 过滤器/评分器/NUMA 评分器与指标提供者可能被调度线程与采集线程并发调用,
 *      ctx 指向的插件数据需插件自行加锁;
 *   3. 禁止在回调内调用任何 ubse 借用/调度/注册/注销/查询集群状态接口; 调度入口已做
 *      重入保护(重入返回错误而非死锁), 但插件不应依赖该保护。
 */
uint32_t UbseSchedExtRegisterFilter(uint16_t moduleCode, const char* name, UbseSchedExtFilterFn fn, void* ctx);
uint32_t UbseSchedExtRegisterScore(uint16_t moduleCode, const char* name, double defaultWeight, UbseSchedExtScoreFn fn,
                                   void* ctx);
uint32_t UbseSchedExtRegisterNumaScore(uint16_t moduleCode, const char* name, double defaultWeight,
                                       UbseSchedExtNumaScoreFn fn, void* ctx);
uint32_t UbseSchedExtRegisterNumaPayload(uint16_t moduleCode, UbseSchedExtNumaPayloadFn fn, void* ctx);
uint32_t UbseSchedExtUnregisterAll(uint16_t moduleCode);

#ifdef __cplusplus
}
#endif
#endif // UBSE_MEM_SCHEDULER_EXT_H
