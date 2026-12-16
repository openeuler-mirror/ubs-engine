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

#include "ubse_sdk_audit_queue.h"

#include <cstring>

#include "ubse_error.h"
#include "ubse_ipc_log.h"

namespace ubse::ipc {
SdkAuditQueue::SdkAuditQueue(Sender sender, size_t maxQueueSize) : sender_(sender), maxQueueSize_(maxQueueSize) {}

SdkAuditQueue::~SdkAuditQueue() noexcept
{
    Stop(); // 未显式Stop的兜底: 保证后台线程在成员析构前退出
}

void* SdkAuditQueue::ThreadEntry(void* arg)
{
    static_cast<SdkAuditQueue*>(arg)->Run();
    return nullptr;
}

void SdkAuditQueue::Run()
{
    while (true) {
        ubse_audit_report_t report{};
        {
            std::unique_lock<std::mutex> lock(mtx_);
            cv_.wait(lock, [this]() { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) {
                return; // 停止且队列已排空
            }
            report = queue_.front();
            queue_.pop_front();
        }
        bool sent = false;
        try {
            sent = (sender_(report) == UBSE_OK);
        } catch (...) {
            // 后台线程入口不得让异常逃逸, 否则将terminate整个进程
            IPC_LOG_ERROR << "[AUDIT] sdk report sender threw exception";
        }
        if (!sent) {
            std::lock_guard<std::mutex> lock(mtx_);
            if (stopping_) {
                // 停止阶段发送链路不可用: 余下报文不再逐条等待超时, 丢弃并计数, 保证Stop有界返回
                dropped_ += queue_.size();
                queue_.clear();
                IPC_LOG_ERROR << "[AUDIT] sdk report dropped: send failed while stopping, droppedTotal=" << dropped_;
            }
        }
    }
}

void SdkAuditQueue::Enqueue(const ubse_audit_report_t& report)
{
    std::lock_guard<std::mutex> lock(mtx_);
    if (stopping_) {
        ++dropped_;
        IPC_LOG_ERROR << "[AUDIT] sdk report dropped: runtime stopping, droppedTotal=" << dropped_;
        return;
    }
    if (queue_.size() >= maxQueueSize_) {
        ++dropped_;
        IPC_LOG_ERROR << "[AUDIT] sdk report dropped: queue full, droppedTotal=" << dropped_;
        return;
    }
    queue_.push_back(report);
    if (!threadStarted_) {
        // 懒启动: 首条报文到达才创建后台线程, 未产生SDK审计的进程(如CLI)不会多出线程
        int rc = pthread_create(&thread_, nullptr, &SdkAuditQueue::ThreadEntry, this);
        if (rc != 0) {
            // 无法异步发送: 丢弃并计数, 审计失败不影响业务返回
            dropped_ += queue_.size();
            queue_.clear();
            IPC_LOG_ERROR << "[AUDIT] sdk report dropped: worker create failed, rc=" << rc
                          << ", droppedTotal=" << dropped_;
            return;
        }
        threadStarted_ = true;
    }
    cv_.notify_one();
}

void SdkAuditQueue::Stop()
{
    pthread_t worker{};
    bool needJoin = false;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        stopping_ = true;
        needJoin = threadStarted_;
        worker = thread_;
    }
    cv_.notify_all();
    if (needJoin) {
        (void)pthread_join(worker, nullptr); // 等待队列排空且线程退出
    }
    {
        std::lock_guard<std::mutex> lock(mtx_);
        threadStarted_ = false;
        stopping_ = false; // 复位: finalize后重新initialize时, 新报文可再次拉起线程
    }
}

uint64_t SdkAuditQueue::DroppedCount() const
{
    std::lock_guard<std::mutex> lock(mtx_);
    return dropped_;
}

void SdkAuditQueue::LockForFork()
{
    mtx_.lock();
}

void SdkAuditQueue::UnlockAfterForkInParent()
{
    mtx_.unlock();
}

void SdkAuditQueue::ResetAfterForkInChild()
{
    // 子进程无后台线程: 复位线程标记, 避免后续Stop误join父进程遗留的线程句柄; 残留报文无人发送, 丢弃计数
    dropped_ += queue_.size();
    queue_.clear();
    threadStarted_ = false;
    stopping_ = false;
    mtx_.unlock();
}
} // namespace ubse::ipc
