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

#ifndef UBSE_MANAGER_UBSE_LOGGER_AUDIT_H
#define UBSE_MANAGER_UBSE_LOGGER_AUDIT_H

#include <iostream>
#include <sstream>
#include <unordered_map>
// UBSE_AUDIT_LOGGING_OFF用于需要关闭审计日志输出文件场景，如UT场景
#ifdef UBSE_AUDIT_LOGGING_OFF
#include <fstream>

#define UBSE_AUDIT_OPERATE_RESULT(interface, success, errCode) std::ofstream("/dev/null")
#define UBSE_AUDIT_RUNTIME_ALLOC_RESULT(success, errCode) std::ofstream("/dev/null")
#define UBSE_AUDIT_RUNTIME_DEALLOC_RESULT(success, errCode) std::ofstream("/dev/null")
#define UBSE_AUDIT_SECURITY_RESULT(interface, success, errCode) std::ofstream("/dev/null")

#define UBSE_AUDIT_OPERATE(interface) UBSE_AUDIT_OPERATE_RESULT(interface, true, 0)
#define UBSE_AUDIT_RUNTIME_ALLOC UBSE_AUDIT_RUNTIME_ALLOC_RESULT(true, 0)
#define UBSE_AUDIT_RUNTIME_DEALLOC UBSE_AUDIT_RUNTIME_DEALLOC_RESULT(true, 0)
#define UBSE_AUDIT_SECURITY(interface) UBSE_AUDIT_SECURITY_RESULT(interface, true, 0)

#else
namespace ubse::log {

constexpr int AUDIT_RESULT_SUCCESS = 1; // 审计结果：成功
constexpr int AUDIT_RESULT_FAIL = 0;    // 审计结果：失败

/**
 * @brief 创建单条审计操作日志，记入系统审计日志
 * @param interface [in] 接口名，执行该操作的接口名称
 * @param success [in] 操作是否成功
 * @param errCode [in] 失败时的错误码，成功时传0
 */
#define UBSE_AUDIT_OPERATE_RESULT(interface, success, errCode)                        \
    ubse::log::UbseAuditlog(static_cast<bool>(success), static_cast<int>(errCode)) == \
        ubse::log::OperateLoggerEntry(interface, ubse::log::RecordType::AUDIT_OPERATE)

/**
 * @brief 创建单条审计运行日志（资源分配），记入系统审计日志
 * @param success [in] 操作是否成功
 * @param errCode [in] 失败时的错误码，成功时传0
 */
#define UBSE_AUDIT_RUNTIME_ALLOC_RESULT(success, errCode)                             \
    ubse::log::UbseAuditlog(static_cast<bool>(success), static_cast<int>(errCode)) == \
        ubse::log::RuntimeLoggerEntry(ubse::log::RecordType::AUDIT_RUNTIME_ALLOC)

/**
 * @brief 创建单条审计运行日志（资源释放），记入系统审计日志
 * @param success [in] 操作是否成功
 * @param errCode [in] 失败时的错误码，成功时传0
 */
#define UBSE_AUDIT_RUNTIME_DEALLOC_RESULT(success, errCode)                           \
    ubse::log::UbseAuditlog(static_cast<bool>(success), static_cast<int>(errCode)) == \
        ubse::log::RuntimeLoggerEntry(ubse::log::RecordType::AUDIT_RUNTIME_DEALLOC)

/**
 * @brief 创建单条审计安全日志，记入审计日志
 * @param interface [in] 接口名，执行该操作的接口名称
 * @param success [in] 操作是否成功
 * @param errCode [in] 失败时的错误码，成功时传0
 */
#define UBSE_AUDIT_SECURITY_RESULT(interface, success, errCode)                       \
    ubse::log::UbseAuditlog(static_cast<bool>(success), static_cast<int>(errCode)) == \
        ubse::log::SecurityLoggerEntry(interface, ubse::log::RecordType::AUDIT_SECURITY)

/* 兼容存量调用：默认按成功记录，后续逐项替换为带结果码的宏 */
#define UBSE_AUDIT_OPERATE(interface) UBSE_AUDIT_OPERATE_RESULT(interface, true, 0)
#define UBSE_AUDIT_RUNTIME_ALLOC UBSE_AUDIT_RUNTIME_ALLOC_RESULT(true, 0)
#define UBSE_AUDIT_RUNTIME_DEALLOC UBSE_AUDIT_RUNTIME_DEALLOC_RESULT(true, 0)
#define UBSE_AUDIT_SECURITY(interface) UBSE_AUDIT_SECURITY_RESULT(interface, true, 0)

enum class RecordType : uint8_t
{
    AUDIT_OPERATE = 0,     // 操作日志记录,0
    AUDIT_RUNTIME_ALLOC,   // 运行日志记录,1
    AUDIT_RUNTIME_DEALLOC, // 运行日志记录,2
    AUDIT_SECURITY         // 安全日志记录,3
};

void InitializeAuditFunctions();
void AuditDestroy();

class AuditLoggerEntry {
public:
    AuditLoggerEntry() = default;
    virtual ~AuditLoggerEntry();
    AuditLoggerEntry& operator<<(const std::string& data)
    {
        os_ << data;
        return *this;
    }
    // 通用流式输出：支持 int/size_t/bool 等任意可流式类型，避免调用方逐个转字符串
    template <typename T>
    AuditLoggerEntry& operator<<(const T& data)
    {
        os_ << data;
        return *this;
    }
    std::string Str() const
    {
        return os_.str();
    }

    /**
     * @brief 设置本条审计记录的执行结果
     * @param success [in] 操作是否成功
     * @param errCode [in] 失败时的错误码，成功时传0
     */
    void SetResult(bool success, int errCode)
    {
        result_ = success ? AUDIT_RESULT_SUCCESS : AUDIT_RESULT_FAIL;
        errCode_ = errCode;
    }

    virtual void Sendlog(AuditLoggerEntry& auditLoggerEntry) = 0;

protected:
    void SendAuditMessage(RecordType type, const std::string& logMessage, int result);
    std::string RecordToString(RecordType& recordType);
    int RecordToAudit(RecordType& recordType);
    // 将执行结果与错误码写入审计消息前缀：可信字段先于调用方内容，避免内容伪造结果
    void AppendResult(std::ostringstream& oss);
    // 审计事件类型映射表(对应audit—records.h中的定义)
    std::unordered_map<std::string, int> AuditType_ = {{"AUDIT_USER_CMD", 1123},
                                                       {"AUDIT_DEV_ALLOC", 2307},
                                                       {"AUDIT_DEV_DEALLOC", 2308},
                                                       {"AUDIT_CRYPTO_PARAM_CHANGE_USER", 2401}};
    std::ostringstream os_;
    int result_{AUDIT_RESULT_SUCCESS};
    int errCode_{0};
};
class OperateLoggerEntry : public AuditLoggerEntry {
public:
    explicit OperateLoggerEntry(std::string interface, RecordType type);

    void Sendlog(AuditLoggerEntry& auditLoggerEntry) override;

private:
    std::string interface_;
    RecordType type_;
};
class RuntimeLoggerEntry : public AuditLoggerEntry {
public:
    explicit RuntimeLoggerEntry(RecordType type);

    void Sendlog(AuditLoggerEntry& auditLoggerEntry) override;

private:
    RecordType type_;
};
class SecurityLoggerEntry : public AuditLoggerEntry {
public:
    explicit SecurityLoggerEntry(std::string interface, RecordType type);

    void Sendlog(AuditLoggerEntry& auditLoggerEntry) override;

private:
    std::string interface_;
    RecordType type_;
};

struct UbseAuditlog {
    UbseAuditlog() = default;
    explicit UbseAuditlog(bool success, int errCode = 0) : success_(success), errCode_(errCode) {}
    bool operator==(AuditLoggerEntry& auditloggerEntry);

private:
    bool success_{true};
    int errCode_{0};
};
} // namespace ubse::log
#endif
#endif // UBSE_MANAGER_UBSE_LOGGER_AUDIT_H
