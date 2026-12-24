/*
* Copyright (c) Huawei Technologies Co., Ltd. 2026-2026. All rights reserved.
 * UbseEngine is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#ifndef UBSE_NPU_CONTROLLER_MODULE_H
#define UBSE_NPU_CONTROLLER_MODULE_H
#include <string>
#include <vector>

#include "ubse_context.h"
#include "ubse_npu_source_def.h"

namespace ubse::npu::controller {
using namespace ubse::context;

class UbseNpuControllerModule : public UbseModule {
public:
    static constexpr const char* kModuleName = "UbseNpuControllerModule";
    std::string Name() const override
    {
        return kModuleName;
    }

    UbseResult Initialize() override;

    void UnInitialize() override;

    UbseResult Start() override;

    void Stop() override;
};
} // namespace ubse::npu::controller
#endif // UBSE_NPU_CONTROLLER_MODULE_H