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

#include "test_ubse_mem_operation_resp_forward_simpo.h"

#include <cstdint>
#include <vector>

#include "ubse_error.h"
#include "ubse_serial_util.h"
#include "message/ubse_mem_controller_serial.h"

namespace ubse::mem::controller::message::ut {
using namespace ubse::adapter_plugins::mmi;
using namespace ubse::mem::serial;
using namespace ubse::serial;

namespace {
UbseMemOperationResp MakeOperationResp(std::vector<uint64_t> memIds)
{
    UbseMemOperationResp resp{};
    resp.name = "op-resp-forward";
    resp.requestNodeId = "node-1";
    resp.errorCode = 17U;
    resp.errMsg = "ok-msg";
    resp.realSize = "134217728";
    resp.memIdList = std::move(memIds);
    resp.remoteNumaId = 3;
    resp.requestId = 0x123456789ABCDEF0ULL;
    return resp;
}

void ExpectRespEq(const UbseMemOperationResp& expected, const UbseMemOperationResp& actual)
{
    EXPECT_EQ(expected.name, actual.name);
    EXPECT_EQ(expected.requestNodeId, actual.requestNodeId);
    EXPECT_EQ(expected.errorCode, actual.errorCode);
    EXPECT_EQ(expected.errMsg, actual.errMsg);
    EXPECT_EQ(expected.realSize, actual.realSize);
    EXPECT_EQ(expected.memIdList, actual.memIdList);
    EXPECT_EQ(expected.remoteNumaId, actual.remoteNumaId);
    EXPECT_EQ(expected.requestId, actual.requestId);
}
} // namespace

void TestUbseMemOperationRespForwardSimpo::SetUp()
{
    Test::SetUp();
    obj = new UbseMemOperationRespForwardSimpo();
}

void TestUbseMemOperationRespForwardSimpo::TearDown()
{
    Test::TearDown();
}

TEST_F(TestUbseMemOperationRespForwardSimpo, DefaultForwardOpCodeIsZero)
{
    UbseMemOperationRespForwardSimpo simpo;
    EXPECT_EQ(0U, simpo.GetForwardOpCode());
}

TEST_F(TestUbseMemOperationRespForwardSimpo, RoundTripPreservesAllFields)
{
    const auto expectedResp = MakeOperationResp({101ULL, 202ULL, 303ULL});
    obj->SetErrCode(42U);
    obj->SetForwardOpCode(0x1357U);
    obj->SetUbseMemOperationResp(expectedResp);
    ASSERT_EQ(UBSE_OK, obj->Serialize());

    UbseMemOperationRespForwardSimpo decoded(obj->SerializedData(), obj->SerializedDataSize());
    ASSERT_EQ(UBSE_OK, decoded.Deserialize());
    EXPECT_EQ(42U, decoded.GetErrCode());
    EXPECT_EQ(0x1357U, decoded.GetForwardOpCode());
    ExpectRespEq(expectedResp, decoded.GetUbseMemOperationResp());
}

TEST_F(TestUbseMemOperationRespForwardSimpo, WireOrderMatchesErrCodeForwardOpCodeResp)
{
    const auto expectedResp = MakeOperationResp({11ULL, 22ULL});
    const uint32_t expectedErrCode = 99U;
    const uint32_t expectedOpCode = 0x2468U;
    obj->SetErrCode(expectedErrCode);
    obj->SetForwardOpCode(expectedOpCode);
    obj->SetUbseMemOperationResp(expectedResp);
    ASSERT_EQ(UBSE_OK, obj->Serialize());

    UbseDeSerialization in(obj->SerializedData(), obj->SerializedDataSize());
    uint32_t wireErrCode = 0;
    uint32_t wireOpCode = 0;
    UbseMemOperationResp wireResp{};
    in >> wireErrCode;
    ASSERT_TRUE(in.Check());
    EXPECT_EQ(expectedErrCode, wireErrCode);
    in >> wireOpCode;
    ASSERT_TRUE(in.Check());
    EXPECT_EQ(expectedOpCode, wireOpCode);
    ASSERT_TRUE(UbseMemOperationRespDeserialize(in, wireResp));
    EXPECT_FALSE(in.HasRemaining());
    ExpectRespEq(expectedResp, wireResp);
}

TEST_F(TestUbseMemOperationRespForwardSimpo, DeserializeRejectsNullAndTruncatedPayloads)
{
    // Null input raw data.
    EXPECT_EQ(UBSE_ERROR, obj->Deserialize());

    // Truncated errCode.
    {
        uint8_t oneByte[1] = {0x01};
        UbseMemOperationRespForwardSimpo decoded;
        ASSERT_EQ(UBSE_OK, decoded.SetInputRawData(oneByte, sizeof(oneByte)));
        EXPECT_EQ(UBSE_ERROR, decoded.Deserialize());
    }

    // Truncated forwardOpCode (only errCode present).
    {
        UbseSerialization out;
        uint32_t errCode = 7U;
        out << errCode;
        ASSERT_TRUE(out.Check());

        UbseMemOperationRespForwardSimpo decoded;
        ASSERT_EQ(UBSE_OK, decoded.SetInputRawData(out.GetBuffer(false), static_cast<uint32_t>(out.GetLength())));
        EXPECT_EQ(UBSE_ERROR, decoded.Deserialize());
    }

    // Truncated UbseMemOperationResp body (errCode + forwardOpCode + partial body).
    {
        UbseSerialization out;
        uint32_t errCode = 7U;
        uint32_t opCode = 8U;
        std::string name = "truncated";
        out << errCode << opCode << name;
        ASSERT_TRUE(out.Check());

        UbseMemOperationRespForwardSimpo decoded;
        ASSERT_EQ(UBSE_OK, decoded.SetInputRawData(out.GetBuffer(false), static_cast<uint32_t>(out.GetLength())));
        EXPECT_EQ(UBSE_ERROR, decoded.Deserialize());
    }
}

TEST_F(TestUbseMemOperationRespForwardSimpo, ReuseClearsStaleMemIdList)
{
    UbseMemOperationRespForwardSimpo reused;
    const std::vector<std::vector<uint64_t>> sequences = {
        {101ULL, 102ULL},
        {203ULL},
        {},
    };
    for (const auto& expectedMemIds : sequences) {
        UbseMemOperationRespForwardSimpo writer;
        writer.SetErrCode(1U);
        writer.SetForwardOpCode(2U);
        writer.SetUbseMemOperationResp(MakeOperationResp(expectedMemIds));
        ASSERT_EQ(UBSE_OK, writer.Serialize());

        ASSERT_EQ(UBSE_OK, reused.SetInputRawData(writer.SerializedData(), writer.SerializedDataSize()));
        ASSERT_EQ(UBSE_OK, reused.Deserialize());
        EXPECT_EQ(expectedMemIds, reused.GetUbseMemOperationResp().memIdList);
    }
}

TEST_F(TestUbseMemOperationRespForwardSimpo, RejectsOversizedMemIdListLength)
{
    UbseSerialization out;
    uint32_t errCode = 0U;
    uint32_t opCode = 0x10U;
    UbseMemOperationResp resp = MakeOperationResp({});
    constexpr size_t oversizedLen = 1025U;
    out << errCode << opCode << resp.name << resp.requestNodeId << resp.errorCode << resp.errMsg << resp.realSize
        << ubse::serial::array_len_insert(oversizedLen);
    ASSERT_TRUE(out.Check());

    UbseMemOperationRespForwardSimpo decoded;
    ASSERT_EQ(UBSE_OK, decoded.SetInputRawData(out.GetBuffer(false), static_cast<uint32_t>(out.GetLength())));
    EXPECT_EQ(UBSE_ERROR, decoded.Deserialize());
}
} // namespace ubse::mem::controller::message::ut
