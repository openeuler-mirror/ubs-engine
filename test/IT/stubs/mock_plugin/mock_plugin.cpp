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

#include "mock_plugin.h"

#include <securec.h>

#include <dlfcn.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "ubse_error.h"
#include "ubse_mem_controller.h"
#include "ubse_node_controller.h"
#include "ubse_ras.h"

using namespace ubse::ras;
using namespace ubse::log;
using namespace ubse::mem::controller;
using namespace ubse::nodeController;
using namespace ubse::common::def;

// ==================== 故障迁移辅助函数 (模拟 mempooling/RMRS) ====================

/**
 * @brief 等待集群中非故障节点进入平稳状态
 */
static UbseResult WaitWorking(const std::string& faultNodeId)
{
    std::set<uint32_t> staticNodeInfoList = UbseNodeController::GetInstance().UbseGetAllDeployedNode();
    auto nodeMap = UbseNodeController::GetInstance().GetAllNodes();
    for (const auto& nodeId : staticNodeInfoList) {
        std::string tmpNodeId = std::to_string(nodeId);
        if (tmpNodeId == faultNodeId) {
            continue;
        }
        auto it = nodeMap.find(tmpNodeId);
        if (it == nodeMap.end()) {
            UBSE_LOGGER_WARN(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "Node not found: " << tmpNodeId;
            continue;
        }
        if (it->second.clusterState == UbseNodeClusterState::UBSE_NODE_INIT ||
            it->second.clusterState == UbseNodeClusterState::UBSE_NODE_SMOOTHING) {
            UBSE_LOGGER_WARN(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
                << "Node:" << tmpNodeId
                << " not smoothing, clusterState:" << static_cast<uint32_t>(it->second.clusterState);
        }
        UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
            << "Node:" << tmpNodeId << " clusterState=" << static_cast<uint32_t>(it->second.clusterState);
    }
    return UBSE_OK;
}

/**
 * @brief 获取故障节点的 numa 借用账本信息
 */
static UbseResult GetDebtInfo(const std::string& faultNodeId, std::vector<UbseNumaMemoryDebtInfo>& debtInfos)
{
    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "GetDebtInfo for node: " << faultNodeId;
    auto ret = UbseGetNumaMemDebtInfoWithNode(faultNodeId, debtInfos);
    if (ret != UBSE_OK) {
        UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "GetDebtInfo failed, ret=" << ret;
        return UBSE_ERROR_AGAIN;
    }
    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
        << "GetDebtInfo success, count=" << debtInfos.size();
    return UBSE_OK;
}

/**
 * @brief 在非故障节点上借用 numa 内存（故障迁移场景）
 */
static UbseResult BorrowMem(const std::string& faultNodeId, const UbseNumaMemoryDebtInfo& info)
{
    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
        << "BorrowMem, name=" << info.name << ", size=" << info.size;

    UbseMemBorrower borrower;
    borrower.nodeId = info.borrowNodeId;

    std::vector<UbseMemNumaLender> lenders;
    for (size_t i = 0; i < info.lentNumaIdList.size() && i < info.lentNumaSizeList.size(); ++i) {
        UbseMemNumaLender lender{};
        auto nodeMap = UbseNodeController::GetInstance().GetAllNodes();
        auto it = nodeMap.find(info.lentNodeId);
        if (it != nodeMap.end()) {
            lender.slotId = it->second.slotId;
        } else {
            UBSE_LOGGER_WARN(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
                << "Lent node not found in nodeMap: " << info.lentNodeId << ", skip";
            continue;
        }
        lender.socketId = static_cast<uint32_t>(info.lentSocketIdList.empty() ? 0 : info.lentSocketIdList[i]);
        lender.numaId = static_cast<uint64_t>(info.lentNumaIdList[i]);
        lender.size = info.lentNumaSizeList[i];
        lenders.push_back(lender);
    }

    if (lenders.empty()) {
        UBSE_LOGGER_WARN(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
            << "No valid lender for " << info.name << ", skip borrow";
        return UBSE_OK;
    }

    std::string borrowName = info.name + "_fault";

    uint8_t usrInfo[UBSE_MAX_USR_INFO_LEN] = {0};
    if (memcpy_s(usrInfo, sizeof(usrInfo), info.usrInfo, sizeof(info.usrInfo)) != EOK) {
        UBSE_LOGGER_WARN(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "memcpy_s usrInfo failed";
    }

    UbseMemNumaDesc desc;
    auto ret = UbseMemNumaCreateWithLender(borrowName, borrower, lenders, usrInfo, desc);
    if (ret != UBSE_OK) {
        UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
            << "BorrowMem failed, name=" << borrowName << ", ret=" << ret;
        return ret;
    }

    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
        << "BorrowMem success, name=" << borrowName << ", numaId=" << desc.numaId;
    return UBSE_OK;
}

/**
 * @brief 删除与故障节点相关的 numa 借用
 */
static UbseResult DeleteMem(const std::string& faultNodeId, const UbseNumaMemoryDebtInfo& info)
{
    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "DeleteMem, name=" << info.name;

    UbseMemBorrower borrower;
    borrower.nodeId = info.borrowNodeId;

    auto ret = UbseMemNumaDelete(info.name, borrower);
    if (ret != UBSE_OK) {
        UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
            << "DeleteMem failed, name=" << info.name << ", ret=" << ret;
        return ret;
    }

    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "DeleteMem success, name=" << info.name;
    return UBSE_OK;
}

// ==================== OOM 辅助函数 (模拟 virt_agent 接收 OOM 回调) ====================

static constexpr uint16_t HUGEPAGE_OOM = 2;

/**
 * @brief 解析 OOM faultInfo 中的 numaId 列表和 reason
 *
 * faultInfo 格式: "nrNid_numaId1_numaId2_..._reason"
 * 例如: "2_0_1_2" 表示 nr_nid=2, numaId=[0,1], reason=2(大页OOM)
 */
static UbseResult ParseOomFaultInfo(const std::string& faultInfo, std::vector<uint16_t>& numaIds, uint16_t& reason)
{
    std::vector<std::string> parts;
    std::stringstream ss(faultInfo);
    std::string token;
    while (std::getline(ss, token, '_')) {
        parts.push_back(token);
    }
    if (parts.size() < 3) {
        UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
            << "OOM faultInfo format invalid: " << faultInfo;
        return UBSE_ERROR_INVAL;
    }
    try {
        uint16_t nrNid = static_cast<uint16_t>(std::stoi(parts[0]));
        if (nrNid < 1 || nrNid + 2 != parts.size()) {
            UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
                << "OOM nrNid mismatch, nrNid=" << nrNid << ", parts=" << parts.size();
            return UBSE_ERROR_INVAL;
        }
        for (uint16_t i = 1; i <= nrNid; ++i) {
            numaIds.push_back(static_cast<uint16_t>(std::stoi(parts[i])));
        }
        reason = static_cast<uint16_t>(std::stoi(parts.back()));
    } catch (const std::exception& e) {
        UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
            << "Parse OOM faultInfo exception: " << e.what();
        return UBSE_ERROR_INVAL;
    }
    return UBSE_OK;
}

// ==================== addr 测试命令辅助函数 ====================

static constexpr char ADDR_RESULT_FILE_NAME[] = "/mock_plugin_addr_result";

static std::string GetMockPluginAddrResultPath()
{
    const char* sysfsDir = getenv("UBSE_IT_SYSFS_DIR");
    std::string base = ".";
    if (sysfsDir != nullptr && sysfsDir[0] != '\0') {
        base = sysfsDir;
        const std::string suffix = "/sysfs";
        if (base.size() >= suffix.size() && base.compare(base.size() - suffix.size(), suffix.size(), suffix) == 0) {
            base.resize(base.size() - suffix.size());
        }
    }
    return base + ADDR_RESULT_FILE_NAME;
}

static void WriteMockPluginAddrResult(const std::string& content)
{
    const std::string path = GetMockPluginAddrResultPath();
    const std::string tmpPath = path + ".tmp";
    {
        std::ofstream ofs(tmpPath, std::ios::trunc);
        if (!ofs.is_open()) {
            UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
                << "Open addr result file failed: " << tmpPath;
            return;
        }
        ofs << content;
    }
    std::error_code ec;
    std::filesystem::rename(tmpPath, path, ec);
    if (ec) {
        UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
            << "Rename addr result file failed: " << path << ", " << ec.message();
    }
}

static bool ParseAddrCommand(const std::string& faultInfo, std::string& op, std::map<std::string, std::string>& kv)
{
    const std::string ops[] = {"ADDR_CREATE", "ADDR_DELETE", "ADDR_DEBT"};
    for (const auto& candidate : ops) {
        const std::string marker = candidate + "_{";
        if (faultInfo.size() < marker.size() + 1 || faultInfo.rfind(marker, 0) != 0 || faultInfo.back() != '}') {
            continue;
        }
        op = candidate;
        const std::string body = faultInfo.substr(marker.size(), faultInfo.size() - marker.size() - 1);
        std::stringstream ss(body);
        std::string item;
        while (std::getline(ss, item, ',')) {
            if (item.empty()) {
                continue;
            }
            const size_t pos = item.find(':');
            if (pos == std::string::npos) {
                UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
                    << "Invalid addr cmd item: " << item;
                return false;
            }
            kv[item.substr(0, pos)] = item.substr(pos + 1);
        }
        return true;
    }
    return false;
}

static bool ParseKvStr(const std::map<std::string, std::string>& kv, const std::string& key, std::string& out)
{
    auto it = kv.find(key);
    if (it == kv.end() || it->second.empty()) {
        return false;
    }
    out = it->second;
    return true;
}

static bool ParseKvUint(const std::map<std::string, std::string>& kv, const std::string& key, uint64_t& out,
                        int base = 10)
{
    auto it = kv.find(key);
    if (it == kv.end() || it->second.empty()) {
        return false;
    }
    try {
        size_t pos = 0;
        out = std::stoull(it->second, &pos, base);
        return pos == it->second.size();
    } catch (const std::exception&) {
        return false;
    }
}

static uint32_t HandleAddrCreate(const std::map<std::string, std::string>& kv)
{
    std::string name;
    std::string borrowerNodeId;
    uint64_t slotId = 0;
    uint64_t pid = 0;
    uint64_t flag = 0;
    uint64_t mode = 0;
    if (!ParseKvStr(kv, "name", name) || !ParseKvStr(kv, "borrower", borrowerNodeId) ||
        !ParseKvUint(kv, "slot", slotId) || !ParseKvUint(kv, "pid", pid) || !ParseKvUint(kv, "flag", flag) ||
        !ParseKvUint(kv, "mode", mode)) {
        WriteMockPluginAddrResult("ret=" + std::to_string(UBSE_ERROR_INVAL) + "\n");
        return UBSE_ERROR_INVAL;
    }

    UbseMemBorrower borrower;
    borrower.nodeId = borrowerNodeId;
    UbseMemProcessLender lender{};
    lender.slotId = static_cast<uint32_t>(slotId);
    lender.pid = pid;
    for (size_t i = 0;; ++i) {
        auto it = kv.find("va" + std::to_string(i));
        if (it == kv.end()) {
            break;
        }
        const size_t sep = it->second.find(':');
        if (sep == std::string::npos) {
            WriteMockPluginAddrResult("ret=" + std::to_string(UBSE_ERROR_INVAL) + "\n");
            return UBSE_ERROR_INVAL;
        }
        std::map<std::string, std::string> segKv{
            {"addr", it->second.substr(0, sep)},
            {"size", it->second.substr(sep + 1)},
        };
        uint64_t addr = 0;
        uint64_t size = 0;
        if (!ParseKvUint(segKv, "addr", addr, 16) || !ParseKvUint(segKv, "size", size)) {
            WriteMockPluginAddrResult("ret=" + std::to_string(UBSE_ERROR_INVAL) + "\n");
            return UBSE_ERROR_INVAL;
        }
        lender.vaLists.push_back(UbseMemAddrBorrowLocAndSizeByPid{addr, size});
    }
    if (lender.vaLists.empty()) {
        WriteMockPluginAddrResult("ret=" + std::to_string(UBSE_ERROR_INVAL) + "\n");
        return UBSE_ERROR_INVAL;
    }

    UbseMemAddrDesc desc{};
    auto ret = UbseMemAddrCreate(name, borrower, lender, static_cast<uint32_t>(flag), static_cast<uint8_t>(mode), desc);
    std::ostringstream oss;
    oss << "ret=" << ret << "\n";
    if (ret == UBSE_OK) {
        oss << "name=" << desc.name << "\n"
            << "numaId=" << desc.numaId << "\n"
            << "size=" << desc.size << "\n"
            << "slotId=" << desc.lender.slotId << "\n"
            << "socketId=" << desc.lender.socketId << "\n"
            << "pid=" << desc.lender.pid << "\n"
            << "vaCount=" << desc.lender.vaLists.size() << "\n";
        for (size_t i = 0; i < desc.lender.vaLists.size(); ++i) {
            oss << "va" << i << "=" << desc.lender.vaLists[i].addr << ":" << desc.lender.vaLists[i].size << "\n";
        }
    }
    WriteMockPluginAddrResult(oss.str());
    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
        << "MockPluginAddrHandle ADDR_CREATE done, name=" << name << ", ret=" << ret;
    return UBSE_OK;
}

static uint32_t HandleAddrDelete(const std::map<std::string, std::string>& kv)
{
    std::string name;
    std::string borrowerNodeId;
    if (!ParseKvStr(kv, "name", name) || !ParseKvStr(kv, "borrower", borrowerNodeId)) {
        WriteMockPluginAddrResult("ret=" + std::to_string(UBSE_ERROR_INVAL) + "\n");
        return UBSE_ERROR_INVAL;
    }
    UbseMemBorrower borrower;
    borrower.nodeId = borrowerNodeId;
    auto ret = UbseMemAddrDelete(name, borrower);
    std::ostringstream oss;
    oss << "ret=" << ret << "\n";
    WriteMockPluginAddrResult(oss.str());
    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
        << "MockPluginAddrHandle ADDR_DELETE done, name=" << name << ", ret=" << ret;
    return UBSE_OK;
}

static uint32_t HandleAddrDebt(const std::map<std::string, std::string>& kv)
{
    std::string nodeId;
    if (!ParseKvStr(kv, "node", nodeId)) {
        WriteMockPluginAddrResult("ret=" + std::to_string(UBSE_ERROR_INVAL) + "\n");
        return UBSE_ERROR_INVAL;
    }
    std::vector<UbseMemAddrDesc> debtInfos;
    auto ret = UbseGetAddrMemDebtInfoWithNode(nodeId, debtInfos);
    std::ostringstream oss;
    oss << "ret=" << ret << "\n"
        << "count=" << debtInfos.size() << "\n";
    for (size_t i = 0; i < debtInfos.size(); ++i) {
        const auto& info = debtInfos[i];
        oss << "item" << i << "=" << info.name << ":" << info.numaId << ":" << info.size << ":" << info.lender.slotId
            << ":" << info.lender.socketId << ":" << info.lender.pid << "\n";
    }
    WriteMockPluginAddrResult(oss.str());
    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
        << "MockPluginAddrHandle ADDR_DEBT done, node=" << nodeId << ", ret=" << ret << ", count=" << debtInfos.size();
    return UBSE_OK;
}

uint32_t MockPluginAddrHandle(ALARM_FAULT_TYPE alarmFaultEvent, std::string faultInfo)
{
    std::string op;
    std::map<std::string, std::string> kv;
    if (!ParseAddrCommand(faultInfo, op, kv)) {
        // 非 addr 测试命令（如生产内存故障告警）不处理
        return UBSE_OK;
    }
    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
        << "MockPluginAddrHandle, op=" << op << ", event=" << alarmFaultEvent << ", faultInfo=" << faultInfo;
    if (op == "ADDR_CREATE") {
        return HandleAddrCreate(kv);
    }
    if (op == "ADDR_DELETE") {
        return HandleAddrDelete(kv);
    }
    return HandleAddrDebt(kv);
}

// ==================== 故障处理主函数 ====================

uint32_t MockPluginFaultHandle(ALARM_FAULT_TYPE alarmFaultEvent, std::string faultInfo)
{
    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
        << "MockPluginFaultHandle, event=" << alarmFaultEvent << ", faultInfo=" << faultInfo;

    const std::string& faultNodeId = faultInfo;

    if (auto ret = WaitWorking(faultNodeId); ret != UBSE_OK) {
        UBSE_LOGGER_WARN(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "WaitWorking failed, continue anyway";
    }

    std::vector<UbseNumaMemoryDebtInfo> debtInfos;
    if (auto ret = GetDebtInfo(faultNodeId, debtInfos); ret != UBSE_OK) {
        UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "GetDebtInfo failed";
        return ret;
    }

    if (debtInfos.empty()) {
        UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "No debt info, nothing to migrate";
        return UBSE_OK;
    }

    for (const auto& info : debtInfos) {
        UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
            << "Processing debt, name=" << info.name << ", borrowNode=" << info.borrowNodeId
            << ", lentNode=" << info.lentNodeId << ", size=" << info.size;

        if (info.lentNodeId == faultNodeId) {
            if (auto ret = BorrowMem(faultNodeId, info); ret != UBSE_OK) {
                UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "BorrowMem failed";
                return ret;
            }
        }

        if (info.borrowNodeId == faultNodeId) {
            if (auto ret = DeleteMem(faultNodeId, info); ret != UBSE_OK) {
                UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "DeleteMem failed";
                return ret;
            }
        }
    }

    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "MockPluginFaultHandle completed";
    return UBSE_OK;
}

uint32_t MockPluginOomHandle(ALARM_FAULT_TYPE alarmFaultEvent, std::string faultInfo)
{
    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
        << "MockPluginOomHandle, event=" << alarmFaultEvent << ", faultInfo=" << faultInfo;

    if (alarmFaultEvent != ALARM_OOM_EVENT) {
        UBSE_LOGGER_WARN(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
            << "Unexpected alarm event type=" << alarmFaultEvent;
        return UBSE_ERROR_INVAL;
    }

    std::vector<uint16_t> numaIds;
    uint16_t reason = 0;
    auto ret = ParseOomFaultInfo(faultInfo, numaIds, reason);
    if (ret != UBSE_OK) {
        UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "ParseOomFaultInfo failed";
        return ret;
    }

    std::string numaIdStr;
    for (size_t i = 0; i < numaIds.size(); ++i) {
        if (i > 0)
            numaIdStr += ",";
        numaIdStr += std::to_string(numaIds[i]);
    }

    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
        << "OOM received: numaIds=[" << numaIdStr << "], reason=" << reason
        << (reason == HUGEPAGE_OOM ? "(hugepage)" : "(smallpage)");

    if (reason != HUGEPAGE_OOM) {
        UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "Not hugepage OOM, return 1";
        return 1;
    }

    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "MockPluginOomHandle completed";
    return UBSE_OK;
}

// ==================== ADDR 命令通道 (模拟插件侧 addr 借用接口) ====================

namespace {

constexpr char ADDR_CMD_PREFIX[] = "addr_cmd";
constexpr size_t ADDR_CMD_FIELD_COUNT = 12;
constexpr char ADDR_CMD_RESULT_PREFIX[] = "./it_addr_cmd_result_";

std::vector<std::string> SplitBy(const std::string& input, char delim)
{
    std::vector<std::string> parts;
    std::stringstream ss(input);
    std::string token;
    while (std::getline(ss, token, delim)) {
        parts.push_back(token);
    }
    // 末尾空字段会被 getline 丢弃，补齐以便按固定下标取值
    if (!input.empty() && input.back() == delim) {
        parts.emplace_back("");
    }
    return parts;
}

bool ParseUint64Field(const std::string& text, uint64_t& value)
{
    if (text.empty()) {
        value = 0;
        return true;
    }
    try {
        size_t pos = 0;
        value = std::stoull(text, &pos, 0);
        return pos == text.size();
    } catch (const std::exception&) {
        return false;
    }
}

bool ParseIntField(const std::string& text, int& value)
{
    if (text.empty()) {
        value = -1;
        return true;
    }
    try {
        size_t pos = 0;
        value = std::stoi(text, &pos, 0);
        return pos == text.size();
    } catch (const std::exception&) {
        return false;
    }
}

bool ParseVaListField(const std::string& text, std::vector<UbseMemAddrBorrowLocAndSizeByPid>& vaLists)
{
    if (text.empty()) {
        return true;
    }
    for (const auto& item : SplitBy(text, '-')) {
        auto pos = item.find(':');
        if (pos == std::string::npos) {
            return false;
        }
        UbseMemAddrBorrowLocAndSizeByPid va{};
        if (!ParseUint64Field(item.substr(0, pos), va.addr) || !ParseUint64Field(item.substr(pos + 1), va.size)) {
            return false;
        }
        vaLists.push_back(va);
    }
    return true;
}

void WriteAddrCmdResult(const std::string& seq, const std::string& content)
{
    const std::string resultPath = std::string(ADDR_CMD_RESULT_PREFIX) + seq;
    const std::string tmpPath = resultPath + ".tmp";
    {
        std::ofstream ofs(tmpPath, std::ios::out | std::ios::trunc);
        if (!ofs.is_open()) {
            UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
                << "Open addr cmd result tmp file failed: " << tmpPath;
            return;
        }
        ofs << content;
    }
    // 先写临时文件再 rename，避免 IT 侧轮询读到半截内容
    if (std::rename(tmpPath.c_str(), resultPath.c_str()) != 0) {
        UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
            << "Rename addr cmd result failed: " << tmpPath << " -> " << resultPath;
    }
}

void AppendAddrDesc(std::ostringstream& oss, size_t index, const UbseMemAddrDesc& desc)
{
    oss << "item" << index << ".name=" << desc.name << "\n";
    oss << "item" << index << ".size=" << desc.size << "\n";
    oss << "item" << index << ".numaId=" << desc.numaId << "\n";
    oss << "item" << index << ".lenderSlotId=" << desc.lender.slotId << "\n";
    oss << "item" << index << ".lenderPid=" << desc.lender.pid << "\n";
    oss << "item" << index << ".importSlotId=" << desc.importNode.slotId << "\n";
}

// 清空节点 obmm stub 残留记录：记录是 stub 内 static，插件无法直接访问，
// 通过服务端已加载的 libobmm.so.1（同一 soname 命中已加载对象）导出入口完成
UbseResult ResetObmmStubRecords()
{
    void* handle = dlopen("libobmm.so.1", RTLD_LAZY);
    if (handle == nullptr) {
        UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "dlopen obmm stub failed: " << dlerror();
        return UBSE_ERROR_INVAL;
    }
    auto resetRecords = reinterpret_cast<void (*)()>(dlsym(handle, "obmm_stub_reset_records"));
    if (resetRecords == nullptr) {
        UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
            << "dlsym obmm_stub_reset_records failed: " << dlerror();
        return UBSE_ERROR_INVAL;
    }
    resetRecords();
    return UBSE_OK;
}

} // namespace

uint32_t MockPluginAddrCmdHandle(ALARM_FAULT_TYPE alarmFaultEvent, std::string faultInfo)
{
    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
        << "MockPluginAddrCmdHandle, event=" << alarmFaultEvent << ", faultInfo=" << faultInfo;

    // 字段分隔符只能用 sentry 白名单字符（_ {} ' " : [] , 空格 -），';' 与 '|' 会被 hasInvalidChars 拒绝
    auto fields = SplitBy(faultInfo, ',');
    if (fields.empty() || fields[0] != ADDR_CMD_PREFIX) {
        UBSE_LOGGER_WARN(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "Not an addr cmd, ignore: " << faultInfo;
        return UBSE_OK;
    }
    if (fields.size() < 2 || fields[1].empty()) {
        UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "Addr cmd seq missing: " << faultInfo;
        return UBSE_OK;
    }

    const std::string seq = fields[1];
    fields.resize(ADDR_CMD_FIELD_COUNT); // 不足补空，便于按固定下标取值

    const std::string& op = fields[2];
    const std::string& name = fields[3];
    const std::string& borrowNodeId = fields[4];
    const std::string& queryNodeId = fields[11];

    uint64_t lenderSlotId = 0;
    int lenderSocketId = -1;
    uint64_t pid = 0;
    uint64_t flag = 0;
    uint64_t exportAccessMode = 0;
    std::vector<UbseMemAddrBorrowLocAndSizeByPid> vaLists;

    std::ostringstream oss;
    oss << "op=" << op << "\n";

    if (!ParseUint64Field(fields[5], lenderSlotId) || !ParseIntField(fields[6], lenderSocketId) ||
        !ParseUint64Field(fields[7], pid) || !ParseUint64Field(fields[8], flag) ||
        !ParseUint64Field(fields[9], exportAccessMode) || !ParseVaListField(fields[10], vaLists)) {
        UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
            << "Addr cmd field parse failed: " << faultInfo;
        oss << "ret=" << UBSE_ERROR_INVAL << "\ncount=0\n";
        WriteAddrCmdResult(seq, oss.str());
        return UBSE_OK;
    }

    UbseMemBorrower borrower;
    borrower.nodeId = borrowNodeId;

    UbseResult ret = UBSE_ERROR_INVAL;
    if (op == "create") {
        UbseMemProcessLender lender{};
        lender.slotId = static_cast<uint32_t>(lenderSlotId);
        lender.socketId = lenderSocketId;
        lender.pid = pid;
        lender.vaLists = vaLists;

        UbseMemAddrDesc desc;
        ret = UbseMemAddrCreate(name, borrower, lender, static_cast<uint32_t>(flag),
                                static_cast<uint8_t>(exportAccessMode), desc);
        oss << "ret=" << ret << "\n";
        if (ret == UBSE_OK) {
            oss << "count=1\n";
            AppendAddrDesc(oss, 0, desc);
        } else {
            oss << "count=0\n";
        }
    } else if (op == "delete") {
        ret = UbseMemAddrDelete(name, borrower);
        oss << "ret=" << ret << "\ncount=0\n";
    } else if (op == "query") {
        std::vector<UbseMemAddrDesc> debtInfos;
        ret = UbseGetAddrMemDebtInfoWithNode(queryNodeId, debtInfos);
        oss << "ret=" << ret << "\n";
        oss << "count=" << debtInfos.size() << "\n";
        for (size_t i = 0; i < debtInfos.size(); ++i) {
            AppendAddrDesc(oss, i, debtInfos[i]);
        }
    } else if (op == "reset_obmm") {
        ret = ResetObmmStubRecords();
        oss << "ret=" << ret << "\ncount=0\n";
    } else {
        UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "Unknown addr cmd op: " << op;
        oss << "ret=" << UBSE_ERROR_INVAL << "\ncount=0\n";
    }

    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
        << "Addr cmd done, seq=" << seq << ", op=" << op << ", ret=" << ret;
    WriteAddrCmdResult(seq, oss.str());
    return UBSE_OK;
}

// ==================== 插件生命周期 ====================

uint32_t UbsePluginInit(uint16_t modCode)
{
    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "Plugin init, modCode=" << modCode;

    // 注册故障回调：REBOOT / PANIC / KERNEL_REBOOT (模拟 mempooling/RMRS)
    auto ret = RegisterAlarmFaultHandler(ALARM_REBOOT_EVENT, MOCK_PLUGIN_MODULE_NAME, MockPluginFaultHandle,
                                         AlarmHandlerPriority::HIGH);
    ret |= RegisterAlarmFaultHandler(ALARM_PANIC_EVENT, MOCK_PLUGIN_MODULE_NAME, MockPluginFaultHandle,
                                     AlarmHandlerPriority::HIGH);
    ret |= RegisterAlarmFaultHandler(ALARM_KERNEL_REBOOT_EVENT, MOCK_PLUGIN_MODULE_NAME, MockPluginFaultHandle,
                                     AlarmHandlerPriority::HIGH);

    // 注册 OOM 回调 (模拟 virt_agent 逃逸借用)
    ret |= RegisterAlarmFaultHandler(ALARM_OOM_EVENT, MOCK_PLUGIN_MODULE_NAME, MockPluginOomHandle,
                                     AlarmHandlerPriority::HIGH);

    // 注册内存故障回调 (测试命令入口，驱动 addr 借用插件面接口)
    ret |= RegisterAlarmFaultHandler(ALARM_MEM_FAULT, MOCK_PLUGIN_MODULE_NAME, MockPluginAddrHandle,
                                     AlarmHandlerPriority::HIGH);

    // 注册 ADDR 命令通道回调：复用 1013 内存故障事件承载命令
    ret |= RegisterAlarmFaultHandler(ALARM_MEM_FAULT, MOCK_PLUGIN_MODULE_NAME, MockPluginAddrCmdHandle,
                                     AlarmHandlerPriority::HIGH);
    if (ret != UBSE_OK) {
        UBSE_LOGGER_ERROR(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE)
            << "RegisterAlarmFaultHandler failed, ret=" << ret;
        return ret;
    }

    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "Plugin init success";
    return UBSE_OK;
}

void UbsePluginDeInit()
{
    UBSE_LOGGER_INFO(MOCK_PLUGIN_MODULE_NAME, MOCK_PLUGIN_MODULE_CODE) << "Plugin deinit";
}
