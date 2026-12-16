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

#ifndef UBSE_SDK_AUDIT_QUEUE_H
#define UBSE_SDK_AUDIT_QUEUE_H

#include <pthread.h>
#include <stdint.h>

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>

#include "ubse_ipc_common.h"

namespace ubse::ipc {
// SDK调用级审计异步上报队列: 业务线程仅入队后立即返回(有界队列, 满则丢弃并计数告警, 不反压业务路径),
// 报文由单个后台线程串行交给注入的发送函数, 业务调用延迟不受审计链路影响。
// 发送函数以构造入参注入, 便于UT以假发送器替代真实IPC发送做确定性验证
class SdkAuditQueue {
public:
    using Sender = uint32_t (*)(const ubse_audit_report_t& report);

    SdkAuditQueue(Sender sender, size_t maxQueueSize);
    ~SdkAuditQueue() noexcept;

    // 入队一条审计报文并立即返回; 队列已满或正在停止时丢弃并计数
    void Enqueue(const ubse_audit_report_t& report);

    // 停止后台线程: 通知其排空队列后退出并join, 返回后不再有审计报文发送。再次Enqueue会重新拉起线程
    void Stop();

    // 累计丢弃条数(队列满/停止中入队/停止阶段发送失败/线程创建失败)
    uint64_t DroppedCount() const;

    // fork防御: 按pthread_atfork的prepare/parent/child阶段依次调用, 需在注册atfork前完成本对象构造。
    // 子进程仅保留fork调用线程(后台线程未被复制), 复位线程标记并清空残留队列
    void LockForFork();
    void UnlockAfterForkInParent();
    void ResetAfterForkInChild();

private:
    static void* ThreadEntry(void* arg);
    void Run();

    Sender sender_;
    size_t maxQueueSize_;
    mutable std::mutex mtx_;
    std::condition_variable cv_;
    std::deque<ubse_audit_report_t> queue_;
    uint64_t dropped_ = 0;
    bool stopping_ = false;
    bool threadStarted_ = false;
    pthread_t thread_{};
};
} // namespace ubse::ipc

#endif // UBSE_SDK_AUDIT_QUEUE_H
