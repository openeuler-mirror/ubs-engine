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

#ifndef UBSE_CLI_REG_BUILDER_H
#define UBSE_CLI_REG_BUILDER_H

#include <map>
#include <memory>
#include <string>
#include <vector>
#include "ubse_cli_res_builder.h"

namespace ubse::cli::framework {
using UbseCliCommandFunc =
    std::shared_ptr<UbseCliResultEcho> (*)([[maybe_unused]] const std::map<std::string, std::string>&);

struct UbseCliOptionsInfo {
    std::string shortOpt;
    std::string longOpt;
    std::string desc;
    bool isFlag = false;

    bool operator==(const UbseCliOptionsInfo& other) const
    {
        return shortOpt == other.shortOpt && longOpt == other.longOpt && desc == other.desc;
    }
};

struct UbseCliCommandInfo {
    std::string command;
    std::string type;
    std::vector<UbseCliOptionsInfo> options;
    UbseCliCommandFunc commandFunc;
    uint8_t auditType = 0; // 命令级审计类型, 取值ubse_audit_type_t: 0=操作审计, 1=安全审计(证书/密钥变更)

    bool operator==(const UbseCliCommandInfo& other) const
    {
        return command == other.command && type == other.type && options == other.options &&
               commandFunc == other.commandFunc;
    }
};

class UbseCliRegBuilder {
public:
    UbseCliRegBuilder();

    UbseCliRegBuilder& UbseCliSetCommand(const std::string& command);

    UbseCliRegBuilder& UbseCliSetType(const std::string& type);

    // 标记命令为安全审计类(证书/密钥等安全配置变更), 审计日志落AUDIT_SECURITY类型
    UbseCliRegBuilder& UbseCliSetSecurityAudit();

    UbseCliRegBuilder& UbseCliAddOption(const std::string& shortOpt, const std::string& longOpt,
                                        const std::string& desc);

    UbseCliRegBuilder& UbseCliAddFlagOption(const std::string& shortOpt, const std::string& longOpt,
                                            const std::string& desc);

    UbseCliRegBuilder& UbseCliSetFunc(UbseCliCommandFunc func);

    UbseCliCommandInfo UbseCliBuild();

private:
    UbseCliCommandInfo commandInfo_;
};
} // namespace ubse::cli::framework
#endif