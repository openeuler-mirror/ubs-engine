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

#ifndef UBSE_LCNE_FE_EID_H
#define UBSE_LCNE_FE_EID_H

#include <regex>              // for std::regex
#include "ubse_common_def.h"  // for UbseResult
#include "ubse_http_common.h" // for UbseHttpMethod, UbseHttpResponse (ptr o...
#include "ubse_lcne_def.h"    // for LcneServer
#include "ubse_xml.h"
#include "adapter_plugins/mti/ubse_mti_def.h"

namespace ubse::lcne {
using namespace common::def;
using namespace ubse::http;
using namespace ubse::adapter_plugins::mti;
using namespace ubse::utils;

class UbseLcneFeEid {
public:
    static UbseLcneFeEid& GetInstance()
    {
        static UbseLcneFeEid instance("127.0.0.1", LcneServer::realPort); // 默认服务在本地 127.0.0.1 默认端口 8799;
        return instance;
    }
    // 发送请求
    UbseResult GetFeEid(UbseMtiIouInfo& iouInfo, std::vector<UbseMtiFeInfo>& allFeInfos);
    // 执行一次 urma_admin show -a，解析本板所有 iou 的框内通信 EID（GetComUrmaEidClos 的替代路径，用于 ssu 场景）
    UbseResult GetAllComUrmaEidByUrmaAdmin(std::map<UbseMtiIouInfo, UbseMtiEidGroup>& comEidMap);
    UbseResult GetComUrmaEidClos(UbseMtiIouInfo& iouInfo, UbseMtiEidGroup& feInfo);

private:
    UbseLcneFeEid(std::string host, int port) : host(std::move(host)), port(port) {}
    UbseResult UpdateFeType(UbseMtiIouInfo& iouInfo, std::vector<UbseMtiFeInfo>& allFeInfos);
    UbseResult ParseFeTypeListResponse(const std::string& responseStr, std::vector<UbseMtiFeInfo>& allFeInfos);
    UbseResult ParseGetFeEidResponse(const std::string& responseStr, std::vector<UbseMtiFeInfo>& allFeInfos);
    UbseResult ParseUrmaAdminFeEidResponse(const std::string& responseStr,
                                           std::map<UbseMtiIouInfo, std::vector<UbseMtiFeInfo>>& iouFeInfos);
    // urma_admin show -a 单行解析结果
    struct UrmaAdminLineInfo {
        UbseMtiIouInfo iou; // slotId 留空，由 CheckFeEid 通过 smbios 转换填充
        std::string entityId;
        std::string primaryEid;
        uint32_t devUbpu = 0; // 设备名编码中的 0 基 ubpu 序号
    };
    // 解析 urma_admin show -a 单行；返回 false 表示跳过该行（表头/bonding/端口 eid/非法 eid）
    bool ParseUrmaAdminLine(const std::string& line, const std::regex& devNameRegex, UrmaAdminLineInfo& info);
    // 执行 urma_admin show -a 并按 iou 分组解析所有 udma 设备的 fe eid
    UbseResult GetAllFeEidByUrmaAdmin(std::map<UbseMtiIouInfo, std::vector<UbseMtiFeInfo>>& iouFeInfos);
    UbseResult ParseFeEidXml(std::shared_ptr<UbseXml> ubseEidXml, UbseMtiFeInfo& feInfo);
    std::vector<std::string> ueIdlistSplit(const std::string& str, const std::string& delimiter);
    UbseResult ExtractBasicInfoFromXml(const std::shared_ptr<UbseXml>& ubseXml, UbseMtiIouInfo& iouInfo);
    UbseMtiFeInfo* FindVfeInVector(UbseMtiIouInfo& iouInfo, std::string entityId,
                                   std::vector<UbseMtiFeInfo>& allFeInfos);
    UbseResult GetPortIdFromInterfaceName(std::string intfaceName, uint32_t& portId);
    UbseResult GetComEidInfo(std::vector<UbseMtiFeInfo>& allFeInfos, UbseMtiEidGroup& feInfo);
    std::string GetEidGroupId(std::string eid);

    std::string host;
    int port;
    const std::string GET_FE_LIST_URI = "/restconf/data/huawei-vbussw-service:vbussw-service/mue-ue-binding-infos";
    const std::string GET_FE_EID_URI =
        "/restconf/data/huawei-vbussw-service:vbussw-service/entity-urma-communication-infos";
};
} // namespace ubse::lcne
#endif // UBSE_LCNE_FE_EID_H