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

#include "it_cluster_builder.h"

#include <cstdlib>
#include <exception>
#include <string>
#include <utility>
#include <vector>

#include "it_console_log.h"

namespace ubse::it::infra {

namespace {
/**
 * @brief 解析并发场景的节点地址列表。
 *
 * UBSE_IT_NODE_IPS 由 run_all_it_tests.sh 从地址池逐个分配后以逗号拼接。
 * 地址全部落在 127.0.0.0/24，与 lo 的 127.0.0.1/8 同网段，非特权容器可直接 bind。
 * 未设置或数量与节点数不符时返回空列表，保持原有地址（串行模式）。
 */
std::vector<std::string> ReadNodeIps(size_t nodeCount)
{
    const char* env = std::getenv("UBSE_IT_NODE_IPS");
    if (env == nullptr || *env == '\0') {
        return {};
    }
    std::vector<std::string> ips;
    std::string current;
    for (const char* p = env;; ++p) {
        if (*p == ',' || *p == '\0') {
            if (!current.empty()) {
                ips.push_back(current);
                current.clear();
            }
            if (*p == '\0') {
                break;
            }
        } else {
            current += *p;
        }
    }
    if (ips.size() != nodeCount) {
        IT_LOG_WARN << "UBSE_IT_NODE_IPS has " << ips.size() << " entries, expected " << nodeCount << ", ignore";
        return {};
    }
    return ips;
}
} // namespace

ItClusterBuilder ItClusterBuilder::FromRuntimePaths(const std::filesystem::path& binaryPath,
                                                    const std::string& baseWorkDir,
                                                    const std::filesystem::path& stubLibDir)
{
    return ItClusterBuilder(binaryPath, baseWorkDir, stubLibDir);
}

ItClusterBuilder::ItClusterBuilder(std::filesystem::path binaryPath, std::string baseWorkDir,
                                   std::filesystem::path stubLibDir)
    : binaryPath_(std::move(binaryPath)),
      baseWorkDir_(std::move(baseWorkDir)),
      stubLibDir_(std::move(stubLibDir))
{
}

ItClusterBuilder& ItClusterBuilder::SingleNode()
{
    nodes_ = {NodeSpec{"1", "127.0.0.1", 8082, 1}};
    return *this;
}

ItClusterBuilder& ItClusterBuilder::TwoNode()
{
    nodes_ = {NodeSpec{"1", "127.0.0.2", 8082, 1}, NodeSpec{"2", "127.0.0.3", 8083, 2}};
    return *this;
}

ItClusterBuilder& ItClusterBuilder::FourNode()
{
    nodes_ = {NodeSpec{"1", "127.0.0.2", 8082, 1}, NodeSpec{"2", "127.0.0.3", 8083, 2},
              NodeSpec{"3", "127.0.0.4", 8084, 3}, NodeSpec{"4", "127.0.0.5", 8085, 4}};
    return *this;
}

ItClusterBuilder& ItClusterBuilder::Nodes(std::vector<NodeSpec> nodes)
{
    nodes_ = std::move(nodes);
    return *this;
}

ItClusterBuilder& ItClusterBuilder::Tongsuan()
{
    mockPluginEnabled_ = true;
    waitForElection_ = true;
    return *this;
}

ItClusterBuilder& ItClusterBuilder::Zhisuan()
{
    mockPluginEnabled_ = false;
    waitForElection_ = false;
    sceneType_ = "ai";
    return *this;
}

ItClusterBuilder& ItClusterBuilder::StartupTimeoutMs(uint32_t timeoutMs)
{
    startupTimeoutMs_ = timeoutMs;
    return *this;
}

ItClusterBuilder& ItClusterBuilder::ElectionTimeoutMs(uint32_t timeoutMs)
{
    electionTimeoutMs_ = timeoutMs;
    return *this;
}

ItClusterBuilder& ItClusterBuilder::SceneType(const std::string& sceneType)
{
    sceneType_ = sceneType;
    return *this;
}

ItClusterBuilder& ItClusterBuilder::MeshType(uint32_t meshType)
{
    meshType_ = meshType;
    return *this;
}

ItClusterBuilder& ItClusterBuilder::NoMockPlugin()
{
    mockPluginEnabled_ = false;
    return *this;
}

ItClusterBuilder& ItClusterBuilder::NoElection()
{
    waitForElection_ = false;
    return *this;
}

ItClusterBuilder& ItClusterBuilder::WithNodeConfig(const std::string& nodeId, const std::string& section,
                                                   const std::string& key, const std::string& value)
{
    nodeConfigOverrides_[nodeId][section][key] = value;
    return *this;
}

ItClusterBuilder& ItClusterBuilder::WithNodeHostname(const std::string& nodeId, const std::string& hostname)
{
    nodeHostnameOverrides_[nodeId] = hostname;
    return *this;
}

ItClusterBuilder& ItClusterBuilder::DeferNodes(std::vector<std::string> ids)
{
    deferredNodeIds_.insert(ids.begin(), ids.end());
    return *this;
}

UbseResult ItClusterBuilder::Start(std::unique_ptr<ItCluster>& cluster) const
{
    if (nodes_.empty()) {
        IT_LOG_ERROR << "IT cluster has no nodes. Call SingleNode(), TwoNode(), or Nodes() before Start().";
        return UBSE_ERROR_DEF(1);
    }

    auto spec = BuildSpec();
    cluster = std::make_unique<ItCluster>(std::move(spec));
    return cluster->StartCluster(waitForElection_, electionTimeoutMs_);
}

ClusterSpec ItClusterBuilder::BuildSpec() const
{
    auto spec = ClusterSpec::FromRuntimePaths(binaryPath_.string(), baseWorkDir_, nodes_, stubLibDir_.string());
    // 并发场景的节点地址按列表逐个替换；串行时列表为空，保持原有地址。
    const auto nodeIps = ReadNodeIps(spec.nodes.size());
    for (size_t i = 0; i < nodeIps.size(); ++i) {
        spec.nodes[i].ip = nodeIps[i];
    }
    spec.startupTimeoutMs = startupTimeoutMs_;
    spec.sceneType = sceneType_;
    spec.mockPluginEnabled = mockPluginEnabled_;
    spec.meshType = meshType_;
    spec.nodeConfigOverrides = nodeConfigOverrides_;
    spec.deferredNodeIds = deferredNodeIds_;
    // 应用每节点自定义主机名
    for (auto& node : spec.nodes) {
        auto it = nodeHostnameOverrides_.find(node.nodeId);
        if (it != nodeHostnameOverrides_.end()) {
            node.hostname = it->second;
        }
    }
    spec.Normalize();
    return spec;
}

} // namespace ubse::it::infra
