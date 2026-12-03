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

#include "ubse_lcne_fe_eid.h" // for Lcne_urma
#include <algorithm>
#include <cctype>
#include <iterator>
#include <regex>
#include <set>
#include <sstream>
#include "ubse_error.h"
#include "ubse_http_module.h"      // for UbseHttpModule
#include "ubse_logger.h"           // for FormatRetCode, UBSE_DEFINE_THIS_MO...
#include "ubse_mti_eid_internal.h" // for ParseBaseEid
#include "ubse_os_util.h"          // for UbseOsUtil
#include "ubse_pointer_process.h"  // for SafeDeleteArray
#include "ubse_smbios.h"
#include "ubse_str_util.h" // for ConvertStrToUint32
#include "ubse_xml.h"      // for UbseXml, UbseXmlError // for UbseByteBuffer
#include "adapter_plugins/mti/ubse_mti_def.h"

namespace ubse::lcne {
UBSE_DEFINE_THIS_MODULE("ubse");
using namespace common::def;
using namespace ubse::http;
using namespace ubse::adapter_plugins::mti;
using namespace ubse::adapter_plugins::smbios;
using namespace ubse::log;
using namespace ubse::utils;

UbseResult CheckFeEid(std::vector<UbseMtiFeInfo>& allFeInfos)
{
    for (auto& item : allFeInfos) {
        std::string nodeId;
        if (!GetCurNodeId(item.slotId, nodeId) || nodeId.empty()) {
            UBSE_LOG_ERROR << "[MTI] Failed to convert slotId to nodeId, slotId=" << item.slotId;
            return UBSE_ERROR;
        }
        item.slotId = nodeId;
        uint32_t entityId;
        if (ConvertStrToUint32(item.entityId, entityId) != UBSE_OK) {
            UBSE_LOG_ERROR << "[MTI] Failed to convert entityId to uint32_t. entityId=" << item.entityId;
            return UBSE_ERROR;
        }
        for (auto& eidGroup : item.eidGroups) {
            if (ConvertStrToUint32(eidGroup.entityId, entityId) != UBSE_OK) {
                UBSE_LOG_ERROR << "[MTI] Failed to convert entityId to uint32_t. entityId=" << eidGroup.entityId;
                return UBSE_ERROR;
            }
        }
    }
    return UBSE_OK;
}

UbseResult UbseLcneFeEid::UpdateFeType(UbseMtiIouInfo& iouInfo, std::vector<UbseMtiFeInfo>& allFeInfos)
{
    UbseHttpRequest req;
    UbseHttpResponse rsp;
    req.method = "GET";
    req.path = GET_FE_LIST_URI + "/mue-ue-binding-info=" + iouInfo.slotId + "," + iouInfo.ubpuId + "," + iouInfo.iouId;
    req.headers.emplace("Accept", "application/yang-data+xml");
    req.headers.emplace("Content-Type", "application/yang-data+xml");
    auto ret = UbseHttpModule::HttpSend(req, rsp);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "[MTI] UbseHttpModule::HttpSend failed. " << FormatRetCode(ret);
        return ret;
    }
    if (rsp.status != static_cast<int>(UbseHttpStatusCode::UBSE_HTTP_STATUS_CODE_OK)) {
        UBSE_LOG_ERROR << "[MTI] GetVfeEid List information interface is failed.The HTTP status code is " << rsp.status;
        return UBSE_ERROR;
    }
    if (rsp.body.empty()) {
        UBSE_LOG_ERROR << "[MTI] LCNE UrmaEid response is empty.";
        return UBSE_ERROR;
    }
    ret = ParseFeTypeListResponse(rsp.body, allFeInfos);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "[MTI] Failed to parse response body for fe list.";
        return ret;
    }
    return UBSE_OK;
}

UbseResult UbseLcneFeEid::GetComUrmaEidClos(UbseMtiIouInfo& iouInfo, UbseMtiEidGroup& feInfo)
{
    std::vector<UbseMtiFeInfo> allFeInfos;
    auto ret = GetFeEid(iouInfo, allFeInfos);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "[MTI] Failed to get fe eid.";
        return UBSE_ERROR;
    }

    ret = GetComEidInfo(allFeInfos, feInfo);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "[MTI] Failed to get com fe eid from all fes.";
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

UbseResult UbseLcneFeEid::GetAllComUrmaEidByUrmaAdmin(std::map<UbseMtiIouInfo, UbseMtiEidGroup>& comEidMap)
{
    // 失败时不残留上次部分成功的结果，Initialize 重试语义为全量重建
    comEidMap.clear();
    std::map<UbseMtiIouInfo, std::vector<UbseMtiFeInfo>> iouFeInfos;
    if (GetAllFeEidByUrmaAdmin(iouFeInfos) != UBSE_OK) {
        return UBSE_ERROR;
    }
    for (auto& [iou, feInfos] : iouFeInfos) {
        if (CheckFeEid(feInfos) != UBSE_OK) {
            UBSE_LOG_ERROR << "[MTI] Failed to check fe eid, ubpuId=" << iou.ubpuId << ", iouId=" << iou.iouId;
            return UBSE_ERROR;
        }
        UbseMtiEidGroup fe;
        if (GetComEidInfo(feInfos, fe) != UBSE_OK) {
            UBSE_LOG_ERROR << "[MTI] Failed to get com fe eid from all fes, ubpuId=" << iou.ubpuId
                           << ", iouId=" << iou.iouId;
            return UBSE_ERROR;
        }
        // key 的 slotId 与 feInfo 保持一致，使用 CheckFeEid 转换后的 nodeId
        comEidMap[UbseMtiIouInfo(feInfos.begin()->slotId, iou.ubpuId, iou.iouId)] = fe;
    }
    return UBSE_OK;
}

UbseResult UbseLcneFeEid::GetFeEid(UbseMtiIouInfo& iouInfo, std::vector<UbseMtiFeInfo>& allFeInfos)
{
    UbseHttpRequest req;
    UbseHttpResponse rsp;
    req.method = "GET";
    std::string slotId;
    req.path = GET_FE_EID_URI + "/entity-urma-communication-info=" + iouInfo.slotId + "," + iouInfo.ubpuId + "," +
               iouInfo.iouId;
    req.headers.emplace("Accept", "application/yang-data+xml");
    req.headers.emplace("Content-Type", "application/yang-data+xml");
    auto ret = UbseHttpModule::HttpSend(req, rsp);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "[MTI] UbseHttpModule::HttpSend failed. " << FormatRetCode(ret);
        return ret;
    }
    if (rsp.status != static_cast<int>(UbseHttpStatusCode::UBSE_HTTP_STATUS_CODE_OK)) {
        UBSE_LOG_ERROR << "[MTI] UpdateFeEid information is failed. The HTTP status code is " << rsp.status;
        return UBSE_ERROR;
    }
    if (rsp.body.empty()) {
        UBSE_LOG_ERROR << "[MTI] LCNE UrmaEid response is empty.";
        return UBSE_ERROR;
    }
    if (ParseGetFeEidResponse(rsp.body, allFeInfos) != UBSE_OK) {
        UBSE_LOG_ERROR << "[MTI] Failed to parse response body for get fe eid.";
        return UBSE_ERROR;
    }
    if (UpdateFeType(iouInfo, allFeInfos) != UBSE_OK) {
        UBSE_LOG_WARN << "[MTI] Failed to update fe type.";
    }
    if (CheckFeEid(allFeInfos) != UBSE_OK) {
        UBSE_LOG_ERROR << "[MTI] Failed to check fe eid.";
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

UbseResult UbseLcneFeEid::GetAllFeEidByUrmaAdmin(std::map<UbseMtiIouInfo, std::vector<UbseMtiFeInfo>>& iouFeInfos)
{
    std::string output;
    // urma_admin 操作 urma 设备，异常时可能挂起；初始化路径持锁调用，必须限制最长执行时间。
    // 30s 远大于正常执行耗时，失败后由上层 Initialize 循环 3s 重试兜底
    auto ret = UbseOsUtil::Exec("timeout -k 5 30 urma_admin show -a", output);
    if (ret != UBSE_OK) {
        UBSE_LOG_ERROR << "[MTI] Exec urma_admin show -a failed. " << FormatRetCode(ret);
        return ret;
    }
    if (output.empty()) {
        UBSE_LOG_ERROR << "[MTI] urma_admin show -a output is empty.";
        return UBSE_ERROR;
    }
    if (ParseUrmaAdminFeEidResponse(output, iouFeInfos) != UBSE_OK) {
        UBSE_LOG_ERROR << "[MTI] Failed to parse urma_admin show -a output.";
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

// 解析 urma_admin show -a 的单行；返回 false 表示跳过该行（表头/bonding/端口 eid/非法 eid）
bool UbseLcneFeEid::ParseUrmaAdminLine(const std::string& line, const std::regex& devNameRegex, UrmaAdminLineInfo& info)
{
    // 行分词：序号 设备名 类型 eid编号 eid值 [link状态]
    std::istringstream lineStream(line);
    std::vector<std::string> tokens{std::istream_iterator<std::string>(lineStream),
                                    std::istream_iterator<std::string>()};
    if (tokens.size() < NO_5) {
        return false;
    }
    std::smatch match;
    // 表头、分隔行、bonding_dev_x 等非 udma 设备均不匹配
    if (!std::regex_match(tokens[NO_1], match, devNameRegex)) {
        return false;
    }
    // eid 在第 5 列（tokens[NO_4]）；统一转小写后按 ":" 分段
    std::string eid = tokens[NO_4];
    std::transform(eid.begin(), eid.end(), eid.begin(), [](unsigned char c) { return std::tolower(c); });
    std::vector<std::string> segments = ueIdlistSplit(eid, ":");
    uint16_t portSegment;
    std::string bitStr;
    // eid 第 3 个 16 位段为 [port:xxx]，低 6 位为端口索引；除 8 段结构检查外还通过 ParseBaseEid
    // 做全量格式校验，避免非法 eid 以空 groupId 混入结果
    if (segments.size() != NO_8 || ConvertStrToUint16(segments[NO_2], portSegment, NO_16) != UBSE_OK ||
        ParseBaseEid(eid, bitStr) != UBSE_OK) {
        UBSE_LOG_WARN << "[MTI] Invalid eid " << eid << ", skip.";
        return false;
    }
    // 端口索引全 1(0x3f) 表示该 eid 为 port-group 的 primaryEid，端口 eid 场景不需要
    constexpr uint16_t EID_PORT_INDEX_MASK = 0x3f;
    if ((portSegment & EID_PORT_INDEX_MASK) != EID_PORT_INDEX_MASK) {
        return false;
    }
    // 按设备名分解 ubpu/iou（0 基），注意 UbseMtiIouInfo 需要 1 基 id
    uint32_t devUbpu;
    uint32_t devIou;
    if (ConvertStrToUint32(match[NO_1].str(), devUbpu) != UBSE_OK ||
        ConvertStrToUint32(match[NO_2].str(), devIou) != UBSE_OK) {
        return false;
    }
    info.iou = UbseMtiIouInfo("", std::to_string(devUbpu + 1), std::to_string(devIou + 1));
    info.entityId = match[NO_3].str();
    info.primaryEid = std::move(eid);
    info.devUbpu = devUbpu;
    return true;
}

UbseResult UbseLcneFeEid::ParseUrmaAdminFeEidResponse(const std::string& responseStr,
                                                      std::map<UbseMtiIouInfo, std::vector<UbseMtiFeInfo>>& iouFeInfos)
{
    // urma_admin show -a 数据行示例：
    // 1    udmac0d0e2          UB          eid1 0000:0000:003f:0200:0010:0000:1000:0a80    ACTIVE
    // 设备名编码：udmac{ubpuId-1}d{iouId-1}e{entityId}，每个 ubpu 含实体2~7等多个实体，每实体多组 primary eid；
    // bonding_dev_x 为本机聚合设备，需排除
    static const std::regex devNameRegex(R"(^udmac(\d+)d(\d+)e(\d+)$)");
    // 通信 eid 来源实体号：GetComEidInfo 取最小 entityId 的 fe，整机正常时最小实体为 entity2
    constexpr uint32_t COM_EID_ENTITY_ID = 2;
    // 单个 iou 的 fe eid 累积结构，feEidGroups 与 feInfos 下标一一对应，key 为 groupId
    struct FeEidAccum {
        std::vector<UbseMtiFeInfo> feInfos;
        std::vector<std::map<std::string, UbseMtiEidGroup>> feEidGroups;
        std::map<std::string, size_t> entityIndex; // entityId -> feInfos 下标
    };
    std::map<UbseMtiIouInfo, FeEidAccum> accums; // 按 iou 分组
    std::set<uint32_t> entityPrimaryUbpus;       // entity2 上存在 primary eid 的 ubpu（CPU）集合
    std::istringstream stream(responseStr);
    std::string line;
    while (std::getline(stream, line)) {
        UrmaAdminLineInfo info;
        if (!ParseUrmaAdminLine(line, devNameRegex, info)) {
            continue;
        }
        auto& accum = accums[info.iou];
        uint32_t devEntity;
        if (ConvertStrToUint32(info.entityId, devEntity) == UBSE_OK && devEntity == COM_EID_ENTITY_ID) {
            entityPrimaryUbpus.insert(info.devUbpu); // 记录 entity2 上有 primary eid 的 ubpu
        }
        if (accum.entityIndex.count(info.entityId) == 0) {
            accum.entityIndex[info.entityId] = accum.feInfos.size();
            // slotId 留空，由 CheckFeEid 通过 smbios 转换填充
            UbseMtiFeInfo feInfo{};
            feInfo.ubpuId = info.iou.ubpuId;
            feInfo.iouId = info.iou.iouId;
            feInfo.entityId = info.entityId;
            feInfo.fetype = UbseMtiFeType::PHYSICAL_TYPE;
            accum.feInfos.emplace_back(std::move(feInfo));
            accum.feEidGroups.emplace_back();
        }
        accum.feEidGroups[accum.entityIndex[info.entityId]][GetEidGroupId(info.primaryEid)].primaryEid =
            info.primaryEid;
    }
    // 退出条件：至少两个 CPU（ubpu）的 entity2 上各有1个 primary eid（整机正常时两个 ubpu 的
    // entity2 各有多个）；任一 CPU 的 udma 设备未就绪时不满足该条件，判定失败，交由上层等待重试
    if (entityPrimaryUbpus.size() < NO_2) {
        UBSE_LOG_ERROR << "[MTI] Expect entity2 has primary eid on both cpus in urma_admin output, but got "
                       << entityPrimaryUbpus.size() << " cpu";
        return UBSE_ERROR;
    }
    for (auto& [iou, accum] : accums) {
        for (size_t i = 0; i < accum.feInfos.size(); i++) {
            for (auto& group : accum.feEidGroups[i]) {
                group.second.entityId = accum.feInfos[i].entityId;
                accum.feInfos[i].eidGroups.push_back(group.second);
            }
        }
        iouFeInfos[iou] = std::move(accum.feInfos);
    }
    if (iouFeInfos.empty()) {
        UBSE_LOG_ERROR << "[MTI] No udma fe eid found in urma_admin output.";
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

UbseResult UbseLcneFeEid::ExtractBasicInfoFromXml(const std::shared_ptr<UbseXml>& ubseXml, UbseMtiIouInfo& iouInfo)
{
    iouInfo.slotId = ubseXml->Child("slot-id")->Text();
    if (iouInfo.slotId.empty()) {
        UBSE_LOG_ERROR << "[MTI] Xml parse slot-id failed.";
        return UBSE_ERROR;
    }
    iouInfo.ubpuId = ubseXml->Child("ubpu-id")->Text();
    if (iouInfo.ubpuId.empty()) {
        UBSE_LOG_ERROR << "[MTI] Xml parse ubpu-id failed.";
        return UBSE_ERROR;
    }
    iouInfo.iouId = ubseXml->Child("iou-id")->Text();
    if (iouInfo.iouId.empty()) {
        UBSE_LOG_ERROR << "[MTI] Xml parse iou-id failed.";
        return UBSE_ERROR;
    }
    return UBSE_OK;
}

UbseResult UbseLcneFeEid::ParseFeTypeListResponse(const std::string& responseStr,
                                                  std::vector<UbseMtiFeInfo>& allFeInfos)
{
    std::shared_ptr<UbseXml> ubseXml = UbseXml::Create(responseStr);
    if (ubseXml == nullptr) {
        return UBSE_ERROR_NOMEM;
    }
    const auto ret = ubseXml->Parse();
    if (ret != UbseXmlError::OK) {
        return UBSE_ERROR;
    }
    if (ubseXml->Next("mue-ue-binding-infos") == nullptr) {
        UBSE_LOG_ERROR << "[MTI] Xml parse mue-ue-binding-infos failed.";
        return UBSE_ERROR;
    }
    if (ubseXml->Next("mue-ue-binding-info") == nullptr) {
        UBSE_LOG_ERROR << "[MTI] Xml parse mue-ue-binding-infos failed.";
        return UBSE_ERROR;
    }
    UbseMtiIouInfo iouInfo{};
    if (ExtractBasicInfoFromXml(ubseXml, iouInfo) != UBSE_OK) {
        return UBSE_ERROR;
    }
    ubseXml = ubseXml->Next("mue-ue-bindings");
    if (ubseXml == nullptr) {
        UBSE_LOG_ERROR << "[MTI] Xml parse mue-ue-bindings failed.";
        return UBSE_ERROR;
    }
    uint32_t i = 0;
    while (ubseXml->Next("mue-ue-binding", i) != nullptr) {
        if (ubseXml->Next("mue-id") != nullptr) {
            std::string entityId = ubseXml->Text();
            UbseMtiFeInfo* ubseFeInfo = FindVfeInVector(iouInfo, entityId, allFeInfos);
            if (ubseFeInfo != nullptr) {
                ubseFeInfo->fetype = UbseMtiFeType::PHYSICAL_TYPE;
            }
            ubseXml->Previous();
        }
        if (ubseXml->Next("ue-id") != nullptr) {
            std::string ueIdlist = ubseXml->Text();
            std::vector<std::string> ueId = ueIdlistSplit(ueIdlist, " ");
            for (const auto& entityId : ueId) {
                UbseMtiFeInfo* ubseFeInfo = FindVfeInVector(iouInfo, entityId, allFeInfos);
                if (ubseFeInfo != nullptr) {
                    ubseFeInfo->fetype = UbseMtiFeType::VIRTUAL_TYPE;
                }
            }
            ubseXml->Previous();
        }
        ubseXml->Previous();
        i++;
    }
    return UBSE_OK;
}

UbseResult UbseLcneFeEid::ParseGetFeEidResponse(const std::string& responseStr, std::vector<UbseMtiFeInfo>& allFeInfos)
{
    std::shared_ptr<UbseXml> ubseXml = UbseXml::Create(responseStr);
    if (ubseXml == nullptr) {
        return UBSE_ERROR_NOMEM;
    }
    const auto ret = ubseXml->Parse();
    if (ret != UbseXmlError::OK) {
        return UBSE_ERROR;
    }
    if (ubseXml->Next("entity-urma-communication-infos") == nullptr) {
        UBSE_LOG_ERROR << "[MTI] Xml parse entity-urma-communication-infos failed.";
        return UBSE_ERROR;
    }
    if (ubseXml->Next("entity-urma-communication-info") == nullptr) {
        UBSE_LOG_ERROR << "[MTI] Xml parse entity-urma-communication-info failed.";
        return UBSE_ERROR;
    }
    UbseMtiIouInfo iouInfo{};
    if (ExtractBasicInfoFromXml(ubseXml, iouInfo) != UBSE_OK) {
        return UBSE_ERROR;
    }
    ubseXml = ubseXml->Next("urma-communication-entity-ids");
    if (ubseXml == nullptr) {
        return UBSE_ERROR;
    }
    uint32_t i = 0;
    while (ubseXml->Next("urma-communication-entity-id", i) != nullptr) {
        std::string entityId = ubseXml->Child("entity-id")->Text();
        UbseMtiFeInfo ubseFeInfo{iouInfo.slotId, iouInfo.ubpuId, iouInfo.iouId, entityId, UbseMtiFeType::PHYSICAL_TYPE};
        ubseXml = ubseXml->Next("urma-communication-infos");
        if (ParseFeEidXml(ubseXml, ubseFeInfo) != UBSE_OK) {
            return UBSE_ERROR;
        }
        allFeInfos.push_back(ubseFeInfo);
        i++;
        ubseXml->Previous();
        ubseXml->Previous();
    }
    return UBSE_OK;
}

UbseResult UbseLcneFeEid::ParseFeEidXml(std::shared_ptr<UbseXml> ubseEidXml, UbseMtiFeInfo& feInfo)
{
    uint32_t i = 0;
    std::map<std::string, UbseMtiEidGroup> eidGroups;
    while (ubseEidXml->Next("urma-communication-info", i) != nullptr) {
        if (ubseEidXml->Next("urma-eid") == nullptr) {
            i++;
            ubseEidXml->Previous();
            continue;
        }
        std::string eid = ubseEidXml->Text();
        std::transform(eid.begin(), eid.end(), eid.begin(), [](unsigned char c) { return std::tolower(c); });
        ubseEidXml->Previous();
        if (ubseEidXml->Next("port-group-id") != nullptr) {
            eidGroups[GetEidGroupId(eid)].primaryEid = eid;
            ubseEidXml->Previous();
        } else if (ubseEidXml->Next("interface-name") != nullptr) {
            std::string interfaceName = ubseEidXml->Text();
            uint32_t portId;
            if (GetPortIdFromInterfaceName(interfaceName, portId) != UBSE_OK) {
                UBSE_LOG_ERROR << "[MTI] get portId from interfaceName " << interfaceName << " failed";
                return UBSE_ERROR;
            }
            eidGroups[GetEidGroupId(eid)].portEids[std::to_string(portId)] = eid;
            ubseEidXml->Previous();
        } else {
            UBSE_LOG_ERROR << "[MTI] Xml parse urma-communication-info failed, which label is not supported";
            return UBSE_ERROR;
        }
        i++;
        ubseEidXml->Previous();
    }
    UBSE_LOG_DEBUG << "[MTI] ubpuId=" << feInfo.ubpuId << ", entityId=" << feInfo.entityId
                   << ", eidGroups.size=" << eidGroups.size();
    for (auto& group : eidGroups) {
        group.second.entityId = feInfo.entityId;
        feInfo.eidGroups.push_back(group.second);
    }
    return UBSE_OK;
}

UbseResult UbseLcneFeEid::GetComEidInfo(std::vector<UbseMtiFeInfo>& allFeInfos, UbseMtiEidGroup& feInfo)
{
    // 1. 筛选出fetype为PHYSICAL_TYPE的FeInfo，然后按照entityId转换为uint32_t后的值进行降序排序，取entityId最小的一组
    std::vector<UbseMtiFeInfo> phyFeInfos;
    for (const auto& feInfo : allFeInfos) {
        if (feInfo.fetype == UbseMtiFeType::PHYSICAL_TYPE) {
            phyFeInfos.push_back(feInfo);
        }
    }
    if (phyFeInfos.empty()) {
        UBSE_LOG_ERROR << "[MTI] No PHYSICAL_TYPE FeInfo found. allFeInfos size =" << allFeInfos.size();
        return UBSE_ERROR;
    }
    std::sort(phyFeInfos.begin(), phyFeInfos.end(), [](const UbseMtiFeInfo& a, const UbseMtiFeInfo& b) {
        uint32_t idA = static_cast<uint32_t>(std::stoul(a.entityId));
        uint32_t idB = static_cast<uint32_t>(std::stoul(b.entityId));
        return idA < idB;
    });

    // 2. 遍历排序后的 allFeInfos，找到 primaryEid 最小的一组 UbseMtiEidGroup
    UbseMtiEidGroup* selectedGroup = nullptr;
    std::string minPrimaryEid;

    for (auto& eidGroup : phyFeInfos[NO_0].eidGroups) {
        if (selectedGroup == nullptr || eidGroup.primaryEid < minPrimaryEid) {
            selectedGroup = &eidGroup;
            minPrimaryEid = eidGroup.primaryEid;
        }
    }

    if (selectedGroup != nullptr) {
        feInfo.entityId = selectedGroup->entityId;
        feInfo.primaryEid = selectedGroup->primaryEid;
        feInfo.portEids = selectedGroup->portEids;
        UBSE_LOG_DEBUG << "[MTI] selectedGroup entityId= " << feInfo.entityId << ", primaryEid=" << feInfo.primaryEid;
    } else {
        // 处理没有选中任何组的情况，返回错误码
        UBSE_LOG_ERROR << "[MTI] Failed to find the minimal EidInfo.";
        return UBSE_ERROR;
    }

    return UBSE_OK;
}

UbseMtiFeInfo* UbseLcneFeEid::FindVfeInVector(UbseMtiIouInfo& iouInfo, std::string entityId,
                                              std::vector<UbseMtiFeInfo>& allFeInfos)
{
    for (auto& fe : allFeInfos) {
        if ((fe.slotId == iouInfo.slotId) && (fe.ubpuId == iouInfo.ubpuId) && (fe.iouId == iouInfo.iouId) &&
            (fe.entityId == entityId)) {
            return &fe; // 返回指针
        }
    }
    return nullptr; // 明确表示未找到
}

std::vector<std::string> UbseLcneFeEid::ueIdlistSplit(const std::string& str, const std::string& delimiter)
{
    if (str.empty() || delimiter.empty()) {
        return {};
    }
    std::vector<std::string> tokens;
    size_t start = 0;
    size_t end = 0;
    while ((end = str.find(delimiter, start)) != std::string::npos) {
        tokens.push_back(str.substr(start, end - start));
        start = end + delimiter.length();
    }
    // 添加最后一个token
    tokens.push_back(str.substr(start));
    return tokens;
}

UbseResult UbseLcneFeEid::GetPortIdFromInterfaceName(std::string intfaceName, uint32_t& portId)
{
    // 接口名400GUB8/1/4， 返回最后一个/后的4-1=3
    size_t lastSlashPos = intfaceName.find_last_of('/'); // 查找最后一个'/'的位置
    if (lastSlashPos != std::string::npos) {
        // 提取'/'后面的部分
        std::string portStr = intfaceName.substr(lastSlashPos + 1);
        try {
            portId = std::stoul(portStr) - 1;
        } catch (const std::invalid_argument& e) {
            return UBSE_ERROR;
        } catch (const std::out_of_range& e) {
            return UBSE_ERROR;
        }
        return UBSE_OK;
    }
    return UBSE_ERROR;
}

std::string UbseLcneFeEid::GetEidGroupId(std::string eid)
{
    // EID 128位bit字符串，第121位到第125位为EID组ID
    std::string bitStr;
    if (ParseBaseEid(eid, bitStr) != UBSE_OK) {
        return "";
    }
    return bitStr.substr(NO_128 - NO_8, NO_5);
}
} // namespace ubse::lcne