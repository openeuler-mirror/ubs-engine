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

#include <gtest/gtest.h>
#include <memory>
#include <mockcpp/mockcpp.hpp>
#include <string>
#include <vector>

#include "ubse_cli_mem_query.h"
#include "ubse_cli_reg.h"
#include "ubse_cli_res_builder.h"
#include "ubse_error.h"
#include "ubse_ipc_client.h"
#include "test_mock_invoke.h"

using ubse::cli::framework::UbseCliStringEcho;
using ubse::cli::framework::UbseCliVariableCellEcho;
using ubse::cli::framework::UbseCliVariableCellInfo;
using ubse::cli::framework::UbseCliVariableCellsEcho;
using ubse::cli::reg::UbseCliMemQuery;
using ubse::cli::reg::UbseCliRegModule;

// 覆盖CLI命令结果对象的成败语义与错误码透传: 审计记录依赖这两个接口判定result/errCode
TEST(TestUbseCliResAudit, StringEchoDefaultsToSuccessWithZeroErrCode)
{
    UbseCliStringEcho echo("ok");
    EXPECT_TRUE(echo.UbseCliIsSuccess());
    EXPECT_EQ(echo.UbseCliGetErrCode(), 0);
    EXPECT_EQ(echo.UbseCliGetResultStr(), "ok");
}

TEST(TestUbseCliResAudit, StringEchoCarriesFailureAndErrCode)
{
    constexpr int errCode = 1001;
    UbseCliStringEcho echo("ERROR: failed", false, errCode);
    EXPECT_FALSE(echo.UbseCliIsSuccess());
    EXPECT_EQ(echo.UbseCliGetErrCode(), errCode);
    EXPECT_EQ(echo.UbseCliGetResultStr(), "ERROR: failed");
}

TEST(TestUbseCliResAudit, ErrorPromptReplyMarksFailure)
{
    constexpr int errCode = 1002;
    auto echo = UbseCliRegModule::UbseCliErrorPromptReply("ERROR: denied", errCode);
    ASSERT_NE(echo, nullptr);
    EXPECT_FALSE(echo->UbseCliIsSuccess());
    EXPECT_EQ(echo->UbseCliGetErrCode(), errCode);
}

TEST(TestUbseCliResAudit, VariableCellEchoCarriesFailureAndErrCode)
{
    UbseCliVariableCellInfo info;
    info.rows = 1;
    info.cols = 1;
    info.cellDatas = {{"v"}};
    constexpr int errCode = 1003;
    UbseCliVariableCellEcho defaultEcho(info);
    EXPECT_TRUE(defaultEcho.UbseCliIsSuccess());
    EXPECT_EQ(defaultEcho.UbseCliGetErrCode(), 0);
    UbseCliVariableCellEcho failEcho(info, false, errCode);
    EXPECT_FALSE(failEcho.UbseCliIsSuccess());
    EXPECT_EQ(failEcho.UbseCliGetErrCode(), errCode);
}

TEST(TestUbseCliResAudit, VariableCellsEchoCarriesFailureAndErrCode)
{
    std::vector<UbseCliVariableCellInfo> infos;
    constexpr int errCode = 1004;
    UbseCliVariableCellsEcho defaultEcho(infos);
    EXPECT_TRUE(defaultEcho.UbseCliIsSuccess());
    EXPECT_EQ(defaultEcho.UbseCliGetErrCode(), 0);
    UbseCliVariableCellsEcho failEcho(infos, false, errCode);
    EXPECT_FALSE(failEcho.UbseCliIsSuccess());
    EXPECT_EQ(failEcho.UbseCliGetErrCode(), errCode);
}

// 命令层错误码透传: SDK调用失败时命令结果应为失败, 且错误码与SDK返回码一致
TEST(TestUbseCliResAudit, CommandResultPropagatesSdkErrCode)
{
    UbseCliMemQuery query;
    MOCKER(&ubse_invoke_call).stubs().will(invoke(mock_ubse_invoke_call_failed));
    auto result = query.UbseCliGetNumaMemByName("test", UbseCliMemQuery::WaitType::QUERY_ONLY);
    MOCKER(&ubse_invoke_call).reset();
    ASSERT_NE(result, nullptr);
    EXPECT_FALSE(result->UbseCliIsSuccess());
    EXPECT_EQ(result->UbseCliGetErrCode(), static_cast<int>(UBSE_ERROR));
}
