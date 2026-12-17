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

#ifndef UBSE_COM_CERT_PEER_IDENTITY_H
#define UBSE_COM_CERT_PEER_IDENTITY_H

#include <cstdint>
#include <string>
#include <vector>

// 对端证书身份登记与比对：
// TLS 握手时把对端证书 SAN otherName（即该节点合法的 nodeId）按对端地址登记下来，
// 建链阶段再用它比对对端自报的 nodeId，防止节点用自己的合法证书冒用他人身份。
namespace ubse::com::cert {

// 清空登记表，并让下次判断重新读取 [ubse.rpc] cert.use（UT 用）。
void Reset();

// 对端地址归一化：按最后一个 ':' 切分端口，去方括号、转小写、端口去前导 0。
std::string BuildPeerAddress(const std::string& ip, uint16_t port);

std::string NormalizePeerAddress(const std::string& ipPort);

// 握手期对端地址（thread_local，只在一次握手调用栈内有效）。
void SetHandshakePeer(const std::string& ipPort);

std::string GetHandshakePeer();

// 取出并清空，保证任何退出路径都不残留。
std::string TakeHandshakePeer();

// RAII：构造时登记握手期对端地址，析构时清空。
class HandshakePeerScope {
public:
    explicit HandshakePeerScope(const std::string& ipPort);

    ~HandshakePeerScope();

    HandshakePeerScope(const HandshakePeerScope&) = delete;

    HandshakePeerScope& operator=(const HandshakePeerScope&) = delete;
};

// 握手采集：certNodeId 为空表示对端证书没有 otherName。
void RecordPeerCertNodeId(const std::string& peerAddress, const std::string& certNodeId);

// 比对对端自报的 nodeId（payload / GET_REMOTE_NODE_ID 应答）与它证书里的 nodeId。
// TLS 关闭时直接放行；未采集到、证书无 otherName、两者不一致都返回 false。
bool IsPeerNodeIdMatchCert(const char* phase, const std::string& peerAddress, const std::string& claimedNodeId);

// 最近登记的地址（新→旧），用于失配日志排查地址格式差异。
std::vector<std::string> RecentPeerAddresses(size_t max);

} // namespace ubse::com::cert

#endif // UBSE_COM_CERT_PEER_IDENTITY_H
