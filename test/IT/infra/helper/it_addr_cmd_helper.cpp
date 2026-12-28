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

#include "it_addr_cmd_helper.h"

#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <exception>
#include <fstream>
#include <map>
#include <sstream>
#include <thread>

#include "it_cluster.h"
#include "it_console_log.h"

namespace ubse::it::infra {

namespace {

constexpr unsigned short kAddrCmdAlarmId = 1013;
constexpr char kCmdPrefix[] = "addr_cmd";
constexpr char kResultFilePrefix[] = "it_addr_cmd_result_";

uint64_t NextSeq()
{
    static std::atomic<uint64_t> counter{0};
    // 进程内唯一，避免与历史结果文件冲突
    return (static_cast<uint64_t>(getpid()) << 20) | counter.fetch_add(1);
}

std::string GetField(const std::map<std::string, std::string>& kv, const std::string& key)
{
    auto it = kv.find(key);
    return it == kv.end() ? std::string() : it->second;
}

bool ParseResultFile(const std::string& path, AddrCmdResult& result)
{
    std::ifstream ifs(path);
    if (!ifs.is_open()) {
        return false;
    }

    std::map<std::string, std::string> kv;
    std::string line;
    while (std::getline(ifs, line)) {
        auto pos = line.find('=');
        if (pos == std::string::npos) {
            continue;
        }
        kv[line.substr(0, pos)] = line.substr(pos + 1);
    }
    if (kv.find("ret") == kv.end()) {
        return false;
    }

    try {
        result.op = GetField(kv, "op");
        result.ret = static_cast<uint32_t>(std::stoul(GetField(kv, "ret")));
        result.items.clear();
        const uint64_t count = std::stoull(GetField(kv, "count"));
        for (uint64_t i = 0; i < count; ++i) {
            const std::string prefix = "item" + std::to_string(i) + ".";
            AddrCmdItem item;
            item.name = GetField(kv, prefix + "name");
            item.size = std::stoull(GetField(kv, prefix + "size"));
            item.numaId = std::stoll(GetField(kv, prefix + "numaId"));
            item.lenderSlotId = static_cast<uint32_t>(std::stoul(GetField(kv, prefix + "lenderSlotId")));
            item.lenderPid = std::stoull(GetField(kv, prefix + "lenderPid"));
            item.importSlotId = static_cast<uint32_t>(std::stoul(GetField(kv, prefix + "importSlotId")));
            result.items.push_back(item);
        }
    } catch (const std::exception& e) {
        IT_LOG_ERROR << "Parse addr cmd result failed, path=" << path << ", err=" << e.what();
        return false;
    }
    return true;
}

} // namespace

std::string ItAddrCmdHelper::BuildCommand(uint64_t seq, const AddrCmdRequest& req)
{
    // 分隔符只能用 sentry 白名单字符（_ {} ' " : [] , 空格 -），';' 与 '|' 会被 hasInvalidChars 拒绝
    std::ostringstream oss;
    oss << kCmdPrefix << ',' << seq << ',' << req.op << ',' << req.name << ',' << req.borrowNodeId << ','
        << req.lenderSlotId << ',';
    if (req.lenderSocketId >= 0) {
        oss << req.lenderSocketId;
    }
    oss << ',' << req.pid << ',' << req.flag << ',' << req.exportAccessMode << ',';
    for (size_t i = 0; i < req.vaList.size(); ++i) {
        if (i > 0) {
            oss << '-';
        }
        oss << req.vaList[i].addr << ':' << req.vaList[i].size;
    }
    oss << ',' << req.queryNodeId;
    return oss.str();
}

std::string ItAddrCmdHelper::ResultPath(const std::string& workDir, uint64_t seq)
{
    return workDir + "/" + kResultFilePrefix + std::to_string(seq);
}

UbseResult ItAddrCmdHelper::Send(ItCluster& cluster, const std::string& nodeId, const AddrCmdRequest& req,
                                 uint32_t timeoutMs, AddrCmdResult& result)
{
    const uint64_t seq = NextSeq();
    const std::string workDir = cluster.GetNode(nodeId).GetSpec().workDir;
    const std::string resultPath = ResultPath(workDir, seq);
    std::remove(resultPath.c_str());

    const std::string cmd = BuildCommand(seq, req);
    auto ret = cluster.InjectAlarmEvent(nodeId, kAddrCmdAlarmId, cmd);
    if (ret != UBSE_OK) {
        IT_LOG_ERROR << "Inject addr cmd failed, node=" << nodeId << ", cmd=" << cmd << ", ret=" << ret;
        return ret;
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (ParseResultFile(resultPath, result)) {
            IT_LOG_INFO << "Addr cmd result, node=" << nodeId << ", seq=" << seq << ", op=" << result.op
                        << ", ret=" << result.ret << ", count=" << result.items.size();
            return UBSE_OK;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }

    IT_LOG_ERROR << "Wait addr cmd result timeout, node=" << nodeId << ", path=" << resultPath;
    return UBSE_ERROR_DEF(1);
}

} // namespace ubse::it::infra
