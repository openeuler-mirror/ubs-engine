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

#include "test_ubse_com_cert_peer_identity.h"

#include "ubse_com_cert_verify.h"

namespace ubse::ut::com {
using namespace ubse::com;

void TestUbseComCertPeerIdentity::SetUp()
{
    Test::SetUp();
    cert::Reset();
}

void TestUbseComCertPeerIdentity::TearDown()
{
    cert::Reset();
    Test::TearDown();
    GlobalMockObject::verify();
}

TEST_F(TestUbseComCertPeerIdentity, NormalizePeerAddress_IpV4)
{
    EXPECT_EQ("10.0.0.1:8000", cert::BuildPeerAddress("10.0.0.1", 8000));
    EXPECT_EQ("10.0.0.1:8000", cert::NormalizePeerAddress("10.0.0.1:8000"));
    EXPECT_EQ("10.0.0.1:80", cert::NormalizePeerAddress("10.0.0.1:080"));
}

TEST_F(TestUbseComCertPeerIdentity, NormalizePeerAddress_Ipv6AndBrackets)
{
    EXPECT_EQ("fe80::1:80", cert::NormalizePeerAddress("[FE80::1]:80"));
    EXPECT_EQ("fe80::1:80", cert::BuildPeerAddress("fe80::1", 80));
    EXPECT_EQ("abc", cert::NormalizePeerAddress("ABC"));
}

TEST_F(TestUbseComCertPeerIdentity, HandshakePeerScope_SetsAndClears)
{
    EXPECT_EQ("", cert::GetHandshakePeer());
    {
        cert::HandshakePeerScope scope("10.0.0.1:80");
        EXPECT_EQ("10.0.0.1:80", cert::GetHandshakePeer());
    }
    EXPECT_EQ("", cert::GetHandshakePeer());
}

TEST_F(TestUbseComCertPeerIdentity, IsPeerNodeIdMatchCert_Match)
{
    cert::RecordPeerCertNodeId("10.0.0.1:80", "2");
    EXPECT_TRUE(cert::IsPeerNodeIdMatchCert("new", "10.0.0.1:80", "2"));
}

TEST_F(TestUbseComCertPeerIdentity, IsPeerNodeIdMatchCert_Mismatch)
{
    cert::RecordPeerCertNodeId("10.0.0.1:80", "2");
    EXPECT_FALSE(cert::IsPeerNodeIdMatchCert("new", "10.0.0.1:80", "3"));
}

TEST_F(TestUbseComCertPeerIdentity, IsPeerNodeIdMatchCert_NoRecord)
{
    EXPECT_FALSE(cert::IsPeerNodeIdMatchCert("new", "10.0.0.1:80", "3"));
}

TEST_F(TestUbseComCertPeerIdentity, IsPeerNodeIdMatchCert_NoOtherName)
{
    cert::RecordPeerCertNodeId("10.0.0.1:80", "");
    EXPECT_FALSE(cert::IsPeerNodeIdMatchCert("new", "10.0.0.1:80", "3"));
}

TEST_F(TestUbseComCertPeerIdentity, CertVerifyCallback_TakesHandshakePeer)
{
    cert::SetHandshakePeer("10.0.0.1:80");
    // UT 环境没有本端证书，握手必然失败；核心断言是对端地址无论成败都被取走，不会残留到下一次握手
    EXPECT_EQ(-1, CertVerifyCallback(nullptr, nullptr));
    EXPECT_EQ("", cert::GetHandshakePeer());
}

TEST_F(TestUbseComCertPeerIdentity, Capacity_KeepsNewest)
{
    for (int i = 0; i <= 5000; ++i) {
        cert::RecordPeerCertNodeId("k" + std::to_string(i), "2");
    }
    EXPECT_EQ(static_cast<size_t>(4096), cert::RecentPeerAddresses(5000).size());
    auto newest = cert::RecentPeerAddresses(1);
    ASSERT_EQ(static_cast<size_t>(1), newest.size());
    EXPECT_EQ("k5000", newest[0]);
}
} // namespace ubse::ut::com
