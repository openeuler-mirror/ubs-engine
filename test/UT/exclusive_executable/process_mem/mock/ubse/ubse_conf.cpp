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

#include <map>
#include <stdexcept>
#include <string>

#include "ubse_conf.h"

#include "ubse_error.h"
namespace ubse::config {
namespace {
// 测试期默认保持过滤开启（与真实配置 filter_root_process=true 一致）；
// 需要以 root 进程作为受管对象时，通过 MockSetFilterRootProcess 临时关闭。
bool gFilterRootProcess = true;

// 插件配置项桩: section -> (key -> 原始字符串)。按 (section, key) 匹配, 读错 section 能被用例检出;
// 不在表内的 (section, key) 等价键缺失(含取值为空, 真实框架解析时空值条目被直接丢弃),
// 返回对应错误码且不改写入参, 与 UbseConfModule::GetNumConf/GetBoolConf 行为一致
std::map<std::string, std::map<std::string, std::string>> gConfValues;

uint32_t MockGetConfString(const std::string& section, const std::string& configKey, std::string& configValue)
{
    auto secIt = gConfValues.find(section);
    if (secIt == gConfValues.end()) {
        return UBSE_CONF_ERROR_KEY_OFFSETCONFIG_NO_SECTION;
    }
    auto it = secIt->second.find(configKey);
    if (it == secIt->second.end()) {
        return UBSE_CONF_ERROR_KEY_OFFSETCONFIG_NO_KEY;
    }
    configValue = it->second;
    return UBSE_OK;
}

bool MockIsNumber(const std::string& value)
{
    return !value.empty() && value.find_first_not_of("0123456789") == std::string::npos;
}

// 与真实框架 GetNumConf 一致: 非数字按类型无法转化; 数字串超出 uint64 范围按数值越界返回, 不向外抛异常
uint32_t MockToULong(const std::string& rawValue, uint64_t& configValue)
{
    if (!MockIsNumber(rawValue)) {
        return UBSE_CONF_ERROR_KEY_OFFSETCONVERT_ERROR;
    }
    try {
        configValue = std::stoull(rawValue);
    } catch (const std::out_of_range&) {
        return UBSE_CONF_ERROR_KEY_OFFSETVALUE_OUT_OF_RANGE;
    }
    return UBSE_OK;
}
} // namespace

void MockSetFilterRootProcess(bool enabled)
{
    gFilterRootProcess = enabled;
}

void MockSetConfValues(const std::map<std::string, std::map<std::string, std::string>>& values)
{
    gConfValues = values;
}

void MockClearConfValues()
{
    gConfValues.clear();
}

uint32_t UbseGetUInt(const std::string& section, const std::string& configKey, uint32_t& configValue)
{
    if (configKey == "log.max.fileSize") {
        configValue = 30;
        return 0;
    }
    if (configKey == "log.fileNums") {
        configValue = 20;
        return 0;
    }
    if (configKey == "log.queue.maxItem") {
        configValue = 1024;
        return 0;
    }
    uint64_t value = 0;
    auto ret = UbseGetULong(section, configKey, value);
    if (ret == UBSE_OK) {
        configValue = static_cast<uint32_t>(value);
    }
    return ret;
}

uint32_t UbseGetFloat(const std::string& section, const std::string& configKey, float& configValue)
{
    return 0;
}

uint32_t UbseGetStr(const std::string& section, const std::string& configKey, std::string& configValue)
{
    if (configKey == "nodeId") {
        configValue = "NODE0";
    } else if (configKey == "log.level") {
        configValue = "DEBUG";
    }
    return 0;
}

uint32_t UbseGetBool(const std::string& section, const std::string& configKey, bool& configValue)
{
    if (configKey == "filter_root_process") {
        configValue = gFilterRootProcess;
        return 0;
    }
    std::string rawValue;
    auto ret = MockGetConfString(section, configKey, rawValue);
    if (ret != UBSE_OK) {
        return ret;
    }
    if (rawValue == "true") {
        configValue = true;
        return UBSE_OK;
    }
    if (rawValue == "false") {
        configValue = false;
        return UBSE_OK;
    }
    return UBSE_CONF_ERROR_KEY_OFFSETCONVERT_ERROR;
}

uint32_t UbseGetULong(const std::string& section, const std::string& configKey, uint64_t& configValue)
{
    std::string rawValue;
    auto ret = MockGetConfString(section, configKey, rawValue);
    if (ret != UBSE_OK) {
        return ret;
    }
    return MockToULong(rawValue, configValue);
}

bool UbseIsUbFeatureSupported(uint64_t featureMask)
{
    return false;
}

bool UbseIsUrmaSupported()
{
    return false;
}

bool UbseIsMemBorrowNcSupported()
{
    return false;
}

bool UbseIsMemBorrowCcSupported()
{
    return false;
}

bool UbseIsMemShareNcSupported()
{
    return false;
}

bool UbseIsMemShareCcSupported()
{
    return false;
}

bool UbseIsMemBorrowSupported()
{
    return false;
}

bool UbseIsMemShareSupported()
{
    return false;
}

bool UbseIsMemSupported()
{
    return false;
}

uint32_t UbseGetUBEnable(bool& ubEnable)
{
    ubEnable = false;
    return 0;
}

void RackGetConfigEventId(const std::string& section, std::string& eventId)
{
    return;
}
} // namespace ubse::config
