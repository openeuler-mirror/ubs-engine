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

#include "ubse_com_cert_peer_identity.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <unordered_map>
#include <utility>

#include "ubse_conf.h"
#include "ubse_error.h"
#include "ubse_logger.h"
#include "ubse_net_util.h"

namespace ubse::com::cert {
using namespace ubse::log;
using namespace ubse::utils;
using namespace ubse::config;

UBSE_DEFINE_THIS_MODULE("ubse");

namespace {
const std::string CERT_SECTION = "ubse.rpc";
const std::string CERT_USE_KEY = "cert.use";
constexpr size_t MAX_ENTRIES = 4096;
constexpr size_t RECENT_LOG_MAX = 5;
constexpr int TLS_UNRESOLVED = -1;
const auto RECORD_TTL = std::chrono::seconds(30);

struct PeerCertRecord {
    std::string certNodeId;
    std::chrono::steady_clock::time_point time;
    uint64_t seq;
};

std::mutex g_mutex;
std::unordered_map<std::string, PeerCertRecord> g_peerCerts;
std::atomic<int> g_tlsEnabled{TLS_UNRESOLVED};
uint64_t g_seq = 0;
thread_local std::string g_handshakePeer;

std::string ToLower(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

std::string StripBracket(std::string ip)
{
    if (!ip.empty() && ip.front() == '[') {
        ip.erase(ip.begin());
    }
    if (!ip.empty() && ip.back() == ']') {
        ip.pop_back();
    }
    return ip;
}

bool IsDigits(const std::string& value)
{
    return !value.empty() && value.find_first_not_of("0123456789") == std::string::npos;
}

std::string MaskAddress(const std::string& address)
{
    auto pos = address.rfind(':');
    if (pos == std::string::npos) {
        return UbseNetUtil::MaskIp(address);
    }
    return UbseNetUtil::MaskIp(address.substr(0, pos)) + address.substr(pos);
}

// 开启 TLS 时，对端证书 otherName 必须等于它自报的 nodeId；关闭 TLS 时不介入。
bool IsTlsEnabled()
{
    int cached = g_tlsEnabled.load(std::memory_order_acquire);
    if (cached != TLS_UNRESOLVED) {
        return cached == 1;
    }
    bool useTls = true;
    if (UbseGetBool(CERT_SECTION, CERT_USE_KEY, useTls) != UBSE_OK) {
        useTls = true; // 配置缺失时与 GetEnableTlsValue 保持一致：默认开启
    }
    g_tlsEnabled.store(useTls ? 1 : 0, std::memory_order_release);
    return useTls;
}

std::string JoinRecentAddresses()
{
    std::string joined;
    for (const auto& address : RecentPeerAddresses(RECENT_LOG_MAX)) {
        joined += MaskAddress(address) + ",";
    }
    return joined;
}
} // namespace

void Reset()
{
    g_tlsEnabled.store(TLS_UNRESOLVED, std::memory_order_release);
    std::lock_guard<std::mutex> lock(g_mutex);
    g_peerCerts.clear();
    g_seq = 0;
}

std::string BuildPeerAddress(const std::string& ip, uint16_t port)
{
    return ToLower(StripBracket(ip)) + ":" + std::to_string(port);
}

std::string NormalizePeerAddress(const std::string& ipPort)
{
    auto pos = ipPort.rfind(':');
    if (pos == std::string::npos) {
        return ToLower(StripBracket(ipPort)); // 没有端口，整串当 ip
    }
    auto port = ipPort.substr(pos + 1);
    auto address = ipPort.substr(0, pos);
    if (!IsDigits(port) || address.empty()) {
        return ToLower(StripBracket(ipPort)); // 不像 ip:port（如裸 IPv6/EID），整串当 ip
    }
    auto portValue = std::strtoul(port.c_str(), nullptr, 10);
    if (portValue > UINT16_MAX) {
        return ToLower(StripBracket(ipPort));
    }
    return BuildPeerAddress(address, static_cast<uint16_t>(portValue));
}

void SetHandshakePeer(const std::string& ipPort)
{
    g_handshakePeer = NormalizePeerAddress(ipPort);
}

std::string GetHandshakePeer()
{
    return g_handshakePeer;
}

std::string TakeHandshakePeer()
{
    std::string peer = std::move(g_handshakePeer);
    g_handshakePeer.clear();
    return peer;
}

HandshakePeerScope::HandshakePeerScope(const std::string& ipPort)
{
    SetHandshakePeer(ipPort);
}

HandshakePeerScope::~HandshakePeerScope()
{
    (void)TakeHandshakePeer();
}

void RecordPeerCertNodeId(const std::string& peerAddress, const std::string& certNodeId)
{
    if (peerAddress.empty()) {
        return;
    }
    const std::string normalizedAddress = NormalizePeerAddress(peerAddress);
    auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(g_mutex);
    // TTL 只用于清理残留记录，正确性不依赖它
    for (auto it = g_peerCerts.begin(); it != g_peerCerts.end();) {
        if (now - it->second.time > RECORD_TTL) {
            it = g_peerCerts.erase(it);
        } else {
            ++it;
        }
    }
    while (g_peerCerts.size() >= MAX_ENTRIES) {
        auto oldest = g_peerCerts.begin();
        for (auto it = g_peerCerts.begin(); it != g_peerCerts.end(); ++it) {
            if (it->second.seq < oldest->second.seq) {
                oldest = it;
            }
        }
        g_peerCerts.erase(oldest);
    }
    g_peerCerts[normalizedAddress] = PeerCertRecord{certNodeId, now, ++g_seq};
}

bool IsPeerNodeIdMatchCert(const char* phase, const std::string& peerAddress, const std::string& claimedNodeId)
{
    if (!IsTlsEnabled()) {
        return true;
    }
    const std::string normalizedAddress = NormalizePeerAddress(peerAddress);
    std::string certNodeId;
    bool found = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        auto it = g_peerCerts.find(normalizedAddress);
        // 记录由本次握手刚写入，查表不按 TTL 过滤；TTL 只用于写入时清理残留
        if (it != g_peerCerts.end()) {
            found = true;
            certNodeId = it->second.certNodeId;
        }
    }
    if (found && !certNodeId.empty() && certNodeId == claimedNodeId) {
        UBSE_LOG_DEBUG << "PEER_CERT_OK phase=" << phase << " peer=" << MaskAddress(peerAddress)
                       << " node=" << certNodeId;
        return true;
    }
    if (!found) {
        UBSE_LOG_ERROR << "PEER_CERT_NO_RECORD phase=" << phase << " peer=" << MaskAddress(peerAddress)
                       << " claimed=" << claimedNodeId << " action=reject recent=" << JoinRecentAddresses();
    } else if (certNodeId.empty()) {
        UBSE_LOG_ERROR << "PEER_CERT_NO_OTHERNAME phase=" << phase << " peer=" << MaskAddress(peerAddress)
                       << " claimed=" << claimedNodeId << " action=reject";
    } else {
        UBSE_LOG_ERROR << "PEER_CERT_MISMATCH phase=" << phase << " peer=" << MaskAddress(peerAddress)
                       << " claimed=" << claimedNodeId << " cert=" << certNodeId << " action=reject";
    }
    return false;
}

std::vector<std::string> RecentPeerAddresses(size_t max)
{
    std::vector<std::pair<uint64_t, std::string>> items;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        items.reserve(g_peerCerts.size());
        for (const auto& item : g_peerCerts) {
            items.emplace_back(item.second.seq, item.first);
        }
    }
    std::sort(items.begin(), items.end(), [](const auto& left, const auto& right) { return left.first > right.first; });
    std::vector<std::string> addresses;
    for (size_t i = 0; i < items.size() && i < max; ++i) {
        addresses.push_back(items[i].second);
    }
    return addresses;
}

} // namespace ubse::com::cert
