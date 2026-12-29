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

#ifndef IT_ADDR_CMD_HELPER_H
#define IT_ADDR_CMD_HELPER_H

#include <cstdint>
#include <string>
#include <vector>

#include "ubse_common_def.h"
#include "ubse_error.h"

namespace ubse::it::infra {

class ItCluster;

using ubse::common::def::UbseResult;

/** @brief 借出进程的一段虚拟地址 */
struct AddrVaSegment {
    uint64_t addr{0};
    uint64_t size{0};
};

/** @brief addr 借用/账本条目 */
struct AddrCmdItem {
    std::string name;
    uint64_t size{0};
    int64_t numaId{0};
    uint32_t lenderSlotId{0};
    uint64_t lenderPid{0};
    uint32_t importSlotId{0};
};

/** @brief mock_plugin ADDR 命令请求 */
struct AddrCmdRequest {
    std::string op; // create / delete / query
    std::string name;
    std::string borrowNodeId;
    uint32_t lenderSlotId{0};
    int lenderSocketId{-1};
    uint64_t pid{0};
    uint32_t flag{0};
    uint32_t exportAccessMode{0};
    std::vector<AddrVaSegment> vaList;
    std::string queryNodeId;
};

/** @brief 未取得命令结果时的 ret 哨兵值（非 OK），避免通道失败被用例误判为成功 */
constexpr uint32_t ADDR_CMD_RET_NO_RESULT = UBSE_ERROR_DEF(1);

/** @brief mock_plugin ADDR 命令结果 */
struct AddrCmdResult {
    std::string op;
    uint32_t ret{ADDR_CMD_RET_NO_RESULT};
    std::vector<AddrCmdItem> items;
};

/**
 * @brief mock_plugin ADDR 命令通道封装
 *
 * ADDR 借用只对插件开放，无 SDK/CLI 入口，因此 IT 通过 1013 内存故障事件向目标节点的
 * mock_plugin 下发命令，并轮询节点 workDir 下的 it_addr_cmd_result_<seq> 获取结果。
 */
class ItAddrCmdHelper {
public:
    /** @brief 构造命令串，字段以 ';' 分隔，与 mock_plugin 侧契约一致 */
    static std::string BuildCommand(uint64_t seq, const AddrCmdRequest& req);

    /** @brief 结果文件路径 */
    static std::string ResultPath(const std::string& workDir, uint64_t seq);

    /**
     * @brief 下发命令并等待结果
     * @param cluster   集群
     * @param nodeId    接收命令的节点（ADDR 借用必须下发到借出/导出节点）
     * @param req       命令内容
     * @param timeoutMs 结果等待超时
     * @param result    解析后的结果
     * @return UBSE_OK 成功拿到结果；其他为注入失败或等待超时
     */
    static UbseResult Send(ItCluster& cluster, const std::string& nodeId, const AddrCmdRequest& req, uint32_t timeoutMs,
                           AddrCmdResult& result);
};

} // namespace ubse::it::infra

#endif // IT_ADDR_CMD_HELPER_H
