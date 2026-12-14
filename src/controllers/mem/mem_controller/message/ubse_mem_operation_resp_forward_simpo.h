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

#ifndef UBSE_MANAGER_UBSE_MEM_OPERATION_RESP_FORWARD_SIMPO_H
#define UBSE_MANAGER_UBSE_MEM_OPERATION_RESP_FORWARD_SIMPO_H
#include "ubse_base_message.h"
#include "ubse_mmi_interface.h"
namespace ubse::mem::controller::message {
using ubse::adapter_plugins::mmi::UbseMemOperationResp;
using ubse::common::def::UbseResult;
using ubse::message::UbseBaseMessage;
using ubse::utils::Ref;
// Global master -> cascade master forward message for borrow/return result notifications;
// carries the final opcode and the original UbseMemOperationResp.
class UbseMemOperationRespForwardSimpo : public UbseBaseMessage {
public:
    UbseMemOperationRespForwardSimpo() = default;
    explicit UbseMemOperationRespForwardSimpo(uint8_t* data, uint32_t size)
    {
        SetInputRawData(data, size);
    }
    inline void SetForwardOpCode(uint32_t opCode)
    {
        forwardOpCode_ = opCode;
    }
    inline uint32_t GetForwardOpCode() const
    {
        return forwardOpCode_;
    }
    inline void SetUbseMemOperationResp(UbseMemOperationResp response)
    {
        memOperationResp_ = std::move(response);
    }
    inline const UbseMemOperationResp& GetUbseMemOperationResp() const
    {
        return memOperationResp_;
    }

    UbseResult Serialize() override;

    UbseResult Deserialize() override;

private:
    uint32_t forwardOpCode_ = 0;
    UbseMemOperationResp memOperationResp_{};
};
using UbseMemOperationRespForwardSimpoPtr = Ref<UbseMemOperationRespForwardSimpo>;
} // namespace ubse::mem::controller::message

#endif // UBSE_MANAGER_UBSE_MEM_OPERATION_RESP_FORWARD_SIMPO_H
