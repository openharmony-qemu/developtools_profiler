/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2026. All rights reserved.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#include "jsleak/property_tag_stage.h"
#include "utils/file_utils.h"
#include "utils/platform.h"
#include "utils/logger.h"
#include "utils/terminal_style.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <unordered_set>

namespace mem_analyzer {

namespace {
constexpr int VISITED_SET_INITIAL_CAPACITY = 16;

void ParseLeakObjList(const json& j, std::unordered_set<uint32_t>& hashSet)
{
    if (!j.contains("leakObjList") || !j["leakObjList"].is_array()) {
        return;
    }
    for (const auto& obj : j["leakObjList"]) {
        if (obj.contains("hash")) {
            hashSet.insert(obj["hash"].get<uint32_t>());
        }
    }
}

void TryAdvanceByEdge(
    const HeapSnapshot::EdgeInfo& edge,
    const HeapSnapshot& heap,
    uint32_t& cur,
    bool& advanced,
    bool& lookingForHclass)
{
    if (advanced) {
        return;
    }
    if (edge.nameOrIndex >= static_cast<uint32_t>(heap.strings.size())) {
        return;
    }
    const std::string& edgeName = heap.strings[edge.nameOrIndex];
    if (lookingForHclass) {
        if (edgeName == "hclass") {
            cur = edge.toNode;
            advanced = true;
            lookingForHclass = false;
        }
    } else {
        if (edgeName == "Proto" || edgeName == "__proto__") {
            cur = edge.toNode;
            advanced = true;
            lookingForHclass = true;
        }
    }
}

// markLifecycleEnded 写入的固定标签名（js_leak_watcher.ts LEAK_MARKER_PROPERTY）：
// 该标签的值是 marker 对象 { isReleased: true }，其余标签的值均为布尔
constexpr const char* LEAK_MARKER_TAG = "__ohosDfxJsLeakMarker";

// markLifecycleEnded 写入的 marker 对象（{ isReleased: true }）：
// 标签值为该对象时，视为已置位。
bool IsMarkerReleased(const HeapSnapshot& heap, uint32_t markerIndex)
{
    bool released = false;
    heap.ForEachEdge(markerIndex, [&heap, &released](const HeapSnapshot::EdgeInfo& edge, size_t) {
        if (edge.nameOrIndex >= static_cast<uint32_t>(heap.strings.size())) {
            return;
        }
        if (heap.strings[edge.nameOrIndex] != "isReleased") {
            return;
        }
        const std::string valueName = heap.GetNodeName(edge.toNode);
        if (valueName.find("true") != std::string::npos) {
            released = true;
        }
    });
    return released;
}

// 属性边名提取：element 边的 nameOrIndex 是数字索引而非字符串下标，须排除
static bool TryGetPropertyName(const HeapSnapshot& heap, const HeapSnapshot::EdgeInfo& edge, std::string& name)
{
    if (edge.nameOrIndex >= static_cast<uint32_t>(heap.strings.size())) {
        return false;
    }
    if (heap.edgeElementType >= 0 && edge.type == static_cast<uint32_t>(heap.edgeElementType)) {
        return false;
    }
    name = heap.strings[edge.nameOrIndex];
    return true;
}

// 取属性边目标的函数名：直导 .heapsnapshot 里函数节点名即 "JsWindow.xxx"；
// rawheap 转换快照里函数节点统一按类型命名为 "JSFunction"（转换器无按名重命名），
// 若其 "name" 属性边存在则下探读取（部分转换器版本会保留）。
static std::string ResolveFuncPropTargetName(const HeapSnapshot& heap, uint32_t target)
{
    const std::string nodeName = heap.GetNodeName(target);
    if (nodeName != "JSFunction") {
        return nodeName;
    }
    std::string resolved;
    heap.ForEachEdge(target, [&resolved, &heap](const HeapSnapshot::EdgeInfo& edge, size_t) {
        if (!resolved.empty()) {
            return;
        }
        std::string edgeName;
        if (!TryGetPropertyName(heap, edge, edgeName) || edgeName != "name") {
            return;
        }
        const std::string& nameValue = heap.GetNodeName(edge.toNode);
        if (!nameValue.empty() && nameValue != "JSFunction") {
            resolved = nameValue;
        }
    });
    return resolved.empty() ? nodeName : resolved;
}

// 按命中条目填充归类结果：name 取去掉尾部 '.' 的前缀，displayType 缺省回退 name
static void FillFuncPropResult(BaseClassInfo& result, const FuncPropMatch& m)
{
    result.name = m.prefix;
    if (result.name.back() == '.') {
        result.name.pop_back();  // 去掉前缀尾部的 '.'
    }
    result.displayType = m.displayType.empty() ? result.name : m.displayType;
}

// propNames 策略：对象自身属性边名集合全命中某条目时归类（rawheap 转换快照路径）
static void MatchByPropNames(const std::unordered_set<std::string>& edgeNames,
    const std::vector<FuncPropMatch>& matches, BaseClassInfo& result)
{
    for (const auto& m : matches) {
        if (m.propNames.empty()) {
            continue;
        }
        bool allPresent = true;
        for (const auto& propName : m.propNames) {
            if (edgeNames.find(propName) == edgeNames.end()) {
                allPresent = false;
                break;
            }
        }
        if (allPresent) {
            FillFuncPropResult(result, m);
            break;
        }
    }
}

// NAPI 裸对象（如 JsWindow）无类名可循：按属性边归类。
// 第一步 prefix：边目标函数名（含 name 边下探）前缀匹配，直导 .heapsnapshot 命中于此；
// 第二步 propNames：对象自身属性边名集合全命中，rawheap 转换快照命中于此
// （其函数名前缀与 name 边均不存在，属性键名是仅存的稳定信号）。
static BaseClassInfo MatchByFuncProp(const HeapSnapshot& heap, uint32_t uNi,
    const std::vector<FuncPropMatch>& matches)
{
    BaseClassInfo result;
    bool needEdgeNames = false;
    for (const auto& m : matches) {
        if (!m.propNames.empty()) {
            needEdgeNames = true;
            break;
        }
    }
    std::unordered_set<std::string> edgeNames;
    heap.ForEachEdge(uNi, [&result, &heap, &matches, needEdgeNames, &edgeNames](
        const HeapSnapshot::EdgeInfo& edge, size_t) {
        if (!result.name.empty()) {
            return;
        }
        const std::string targetName = ResolveFuncPropTargetName(heap, edge.toNode);
        for (const auto& m : matches) {
            if (m.prefix.empty() || targetName.compare(0, m.prefix.size(), m.prefix) != 0) {
                continue;
            }
            FillFuncPropResult(result, m);
            break;
        }
        if (needEdgeNames && result.name.empty()) {
            std::string edgeName;
            if (TryGetPropertyName(heap, edge, edgeName)) {
                edgeNames.insert(edgeName);
            }
        }
    });
    if (result.name.empty() && needEdgeNames) {
        MatchByPropNames(edgeNames, matches, result);
    }
    return result;
}
} // namespace

PropertyTagStage::PropertyTagStage(const std::string& jsleakListFile)
{
    LoadPropertyTagConfig();
    if (!jsleakListFile.empty()) {
        LoadJsleakListFile(jsleakListFile);
    }
}

const std::string& PropertyTagStage::Mode() const
{
    static const std::string MODE = "property-tag";
    return MODE;
}

const char* PropertyTagStage::PreviewId() const
{
    return nullptr;
}

const char* PropertyTagStage::JsonKey() const
{
    return "propertyTagObjects";
}

void PropertyTagStage::Run(const HeapSnapshot& heap)
{
    GeneratePropertyTagObjs(heap);
    log::Logok("  Analysis completed. Found ", propertyTagObjs.size(),
        " suspicious object types.");
}

json PropertyTagStage::Analyze(const HeapSnapshot& heap, const std::function<bool(uint32_t)>& includeNode)
        {
    propertyTagObjs.clear();
    GeneratePropertyTagObjs(heap, includeNode);
    return ToJson();
}

json PropertyTagStage::ToJson() const
{
    nlohmann::ordered_json output = nlohmann::ordered_json::object();

    for (const auto& [name, objInfo] : propertyTagObjs) {
        nlohmann::ordered_json objJson;
        objJson["totalRetainedSize"] = objInfo.totalRetainedSize;
        objJson["totalNodeCount"] = objInfo.totalNodeCount;
        // 为空时也始终输出，保持输出结构稳定
        objJson["propertyName"] = objInfo.propertyName;
        objJson["displayType"] = objInfo.concernDisplayType.empty() ?
                                      defaultDisplayType :
                                      objInfo.concernDisplayType;
        objJson["hashValues"] = objInfo.hashValues;

        objJson["referenceChains"] = RefChainsToJson(objInfo.referenceChains);
        output[name] = std::move(objJson);
    }

    return output;
}

std::string PropertyTagStage::CheckDestoryedTag(uint32_t uNi, const HeapSnapshot& heap)
{
    std::string foundEdgeName;

    heap.ForEachEdge(uNi, [this, &foundEdgeName, &heap](const HeapSnapshot::EdgeInfo& edge, size_t) {
        std::string edgeName;
        if (edge.nameOrIndex < static_cast<uint32_t>(heap.strings.size())) {
            edgeName = heap.strings[edge.nameOrIndex];
        }
        if (propertyTagBaseClasses.find(edgeName) != propertyTagBaseClasses.end()) {
            std::string targetName = heap.GetNodeName(edge.toNode);
            // marker 形状判定只对 markLifecycleEnded 的固定标签生效，其余标签按布尔语义
            bool markerReleased = edgeName == LEAK_MARKER_TAG && IsMarkerReleased(heap, edge.toNode);
            if (targetName.find("true") != std::string::npos || markerReleased) {
                foundEdgeName = edgeName;
            }
        }
    });

    return foundEdgeName;
}

BaseClassInfo PropertyTagStage::FindConcernType(uint32_t uNi,
    const std::vector<BaseClassInfo>& baseClasses, const HeapSnapshot& heap)
{
    if (baseClasses.empty()) {
        return {};
    }

    std::unordered_set<uint32_t> visited;
    visited.reserve(VISITED_SET_INITIAL_CAPACITY);
    uint32_t cur = uNi;
    bool lookingForHclass = true;

    while (cur < static_cast<uint32_t>(heap.nodeCount) && visited.insert(cur).second) {
        // 当前节点名做包含匹配，命中即返回（沿继承链从近到远，首个命中优先）
        std::string name = heap.GetNodeName(cur);
        for (const auto& base : baseClasses) {
            if (!base.name.empty() && name.find(base.name) != std::string::npos) {
                return base;
            }
        }

        // 沿原型链推进：node → hclass → Proto/__proto__ → 父原型 → hclass → ...
        bool advanced = false;
        heap.ForEachEdge(cur, [&advanced, &cur, &heap, &lookingForHclass](const HeapSnapshot::EdgeInfo& edge, size_t) {
            TryAdvanceByEdge(edge, heap, cur, advanced, lookingForHclass);
        });
        if (!advanced) {
            break;
        }
    }
    return {};
}

BaseClassInfo PropertyTagStage::ResolveTagBaseClass(uint32_t uNi, const std::string& propertyName,
    const HeapSnapshot& heap)
{
    if (propertyName.empty()) {
        return {};
    }
    BaseClassInfo baseClass;
    auto it = propertyTagBaseClasses.find(propertyName);
    if (it != propertyTagBaseClasses.end() && !it->second.empty()) {
        baseClass = FindConcernType(uNi, it->second, heap);
    }
    // 继承链未命中：按属性边函数名前缀回退归类（NAPI 裸对象，如 JsWindow）
    if (baseClass.name.empty()) {
        auto fm = propertyTagFuncMatches.find(propertyName);
        if (fm != propertyTagFuncMatches.end() && !fm->second.empty()) {
            baseClass = MatchByFuncProp(heap, uNi, fm->second);
        }
    }
    return baseClass;
}

void PropertyTagStage::AssemblePropertyTagObj(uint32_t uNi, const HeapSnapshot& heap,
    const std::string& propertyName, const BaseClassInfo& baseClass, uint32_t hashValue)
{
    std::string refChain = heap.FormatRefChain(uNi);
    uint64_t retainedSize = static_cast<uint64_t>(heap.GetRetainedSize(uNi));

    // 桶名：匿名裸对象（无 ctor 的 JSObject 通用名，如 NAPI JsWindow、markLifecycleEnded
    // 标记的匿名对象）有归类信号时改用归类名，避免通用桶且让同类对象正确聚合。
    // 无基类命中的标签级归类用 JSObject(<类型>) 形态，与类型列区分
    std::string bucketKey = heap.GetExtendedNodeName(uNi);
    constexpr const char* ANON_JS_OBJECT_PREFIX = "JSObject(len=";
    if (bucketKey.rfind(ANON_JS_OBJECT_PREFIX, 0) == 0) {
        if (!baseClass.name.empty()) {
            bucketKey = baseClass.name;
        } else {
            auto it = propertyTagDefaultDisplay.find(propertyName);
            if (it != propertyTagDefaultDisplay.end()) {
                bucketKey = std::string("JSObject(") + it->second + ")";
            }
        }
    }
    auto& objInfo = propertyTagObjs[bucketKey];
    objInfo.totalRetainedSize += retainedSize;
    objInfo.totalNodeCount++;
    if (!propertyName.empty() && objInfo.propertyName.empty()) {
        // 展示属性名优先（如 __ohosDfxJsLeakMarker → isReleased）；查找类逻辑仍用入参标签名
        auto it = propertyTagDisplayProperty.find(propertyName);
        objInfo.propertyName = (it != propertyTagDisplayProperty.end()) ? it->second : propertyName;
    }
    // concern_type 记录技术名；display_type 记录展示类型（未配置则回退 name；未命中基类则用 default_display_type_）
    if (!baseClass.name.empty() && objInfo.concernType.empty()) {
        objInfo.concernType = baseClass.name;
        objInfo.concernDisplayType = baseClass.displayType.empty() ? baseClass.name : baseClass.displayType;
    } else if (objInfo.concernDisplayType.empty()) {
        // 未命中基类：优先用该标签配置的默认展示类型（如 __ohosDfxJsLeakMarker → jsleakwatcher）
        auto it = propertyTagDefaultDisplay.find(propertyName);
        objInfo.concernDisplayType = (it != propertyTagDefaultDisplay.end()) ? it->second : defaultDisplayType;
    }
    if (hashValue != 0) {
        objInfo.hashValues.push_back(hashValue);
    }
    auto& rc = objInfo.referenceChains[refChain];
    if (rc.frames.empty()) {
        rc.frames = heap.FormatRefChainFrames(uNi);
    }
    rc.nodeIds.push_back(heap.GetNodeId(uNi));
    rc.totalRetainedSize += retainedSize;
}

void PropertyTagStage::GeneratePropertyTagObjs(
    const HeapSnapshot& heap,
    const std::function<bool(uint32_t)>& includeNode)
        {
    for (int ni = 0; ni < heap.nodeCount; ni++) {
        uint32_t uNi = static_cast<uint32_t>(ni);
        if (includeNode && !includeNode(uNi)) {
            continue;
        }

        // 1) 先过滤属性名：命中配置的属性标签才继续（避免对每个节点都查继承链）
        std::string propertyName = CheckDestoryedTag(uNi, heap);

        // 2) 命中属性标签后，确定关注类型基类（继承链优先，函数名前缀回退）
        BaseClassInfo baseClass = ResolveTagBaseClass(uNi, propertyName, heap);

        // 3) Check if hash value matches.
        uint32_t hashValue = 0;
        if (!jsleakHashSet.empty()) {
            hashValue = heap.GetNodeInternalHash(uNi);
            if (hashValue != 0 && jsleakHashSet.find(hashValue) == jsleakHashSet.end()) {
                hashValue = 0;
            }
        }

        if (propertyName.empty() && hashValue == 0) {
            continue;
        }

        AssemblePropertyTagObj(uNi, heap, propertyName, baseClass, hashValue);
    }
}

void PropertyTagStage::LoadJsleakListFile(const std::string& filePath)
{
    // open_ifstream 打不开时会抛 std::system_error，不会返回未打开的流。
    // 必须在这里捕获：-l 是可选参数，路径不可读不应终止整轮分析
    // （此前 Windows 上该异常会一路逃到 JsleakModule::Run，直接丢整份报告）。
    std::ifstream file;
    try {
        file = OpenIfstream(filePath);
    } catch (const std::exception&) {
        log::Logw("Warning: Cannot open jsleaklist file: ", filePath);
        return;
    }
    if (!file.is_open()) {
        log::Logw("Warning: Cannot open jsleaklist file: ", filePath);
        return;
    }
    try {
        json j = json::parse(file);
        ParseLeakObjList(j, jsleakHashSet);
    } catch (const std::exception& e) {
        log::Logw("Warning: Failed to parse jsleaklist file: ", e.what());
    }
}

/**
 * Parse base class info from a JSON item (string or object form).
 */
static std::vector<BaseClassInfo> ParseBaseClassList(const json& item)
{
    std::vector<BaseClassInfo> bases;
    if (!item.contains("baseClasses") || !item["baseClasses"].is_array()) {
        return bases;
    }
    for (const auto& b : item["baseClasses"]) {
        BaseClassInfo info;
        if (b.is_string()) {
            info.name = b.get<std::string>();
        } else if (b.is_object() && b.contains("name") && b["name"].is_string()) {
            info.name = b["name"].get<std::string>();
            if (b.contains("displayType") && b["displayType"].is_string()) {
                info.displayType = b["displayType"].get<std::string>();
            }
        }
        if (!info.name.empty()) {
            bases.push_back(std::move(info));
        }
    }
    return bases;
}

/**
 * 解析 funcPropMatches 条目的 propNames 数组（可缺省）：收集非空字符串属性名，
 * 供 rawheap 转换快照路径的属性边名全命中匹配使用。
 */
static void ParsePropNames(const json& m, std::vector<std::string>& propNames)
{
    if (!m.contains("propNames") || !m["propNames"].is_array()) {
        return;
    }
    for (const auto& propName : m["propNames"]) {
        if (!propName.is_string()) {
            continue;
        }
        std::string name = propName.get<std::string>();
        if (!name.empty()) {
            propNames.push_back(std::move(name));
        }
    }
}

/**
 * 解析单个标签的 funcPropMatches 数组（可缺省）：属性边函数名/属性名回退分类。
 * prefix 为空或非字符串的条目跳过（propNames 命中后桶名也取自 prefix，故必填）；
 * propNames 可缺省：属性边名集合，rawheap 转换快照路径使用。
 */
static std::vector<FuncPropMatch> ParseFuncPropMatches(const json& item)
{
    std::vector<FuncPropMatch> matches;
    if (!item.contains("funcPropMatches") || !item["funcPropMatches"].is_array()) {
        return matches;
    }
    for (const auto& m : item["funcPropMatches"]) {
        if (!m.is_object() || !m.contains("prefix") || !m["prefix"].is_string()) {
            continue;
        }
        FuncPropMatch match;
        match.prefix = m["prefix"].get<std::string>();
        if (match.prefix.empty()) {
            continue;
        }
        if (m.contains("displayType") && m["displayType"].is_string()) {
            match.displayType = m["displayType"].get<std::string>();
        }
        ParsePropNames(m, match.propNames);
        matches.push_back(std::move(match));
    }
    return matches;
}

/**
 * Parse the tags array from a propertyTag JSON root.
 */
static std::unordered_map<std::string, std::vector<BaseClassInfo>> ParsePropertyTagEntries(
    const json& root, std::unordered_map<std::string, std::string>& tagDefaultDisplay,
    std::unordered_map<std::string, std::string>& tagDisplayProperty,
    std::unordered_map<std::string, std::vector<FuncPropMatch>>& tagFuncMatches)
{
    std::unordered_map<std::string, std::vector<BaseClassInfo>> parsed;
    for (const auto& item : root["tags"]) {
        if (!item.is_object()) {
            continue;
        }
        if (!item.contains("propertyName") || !item["propertyName"].is_string()) {
            continue;
        }
        const std::string tag = item["propertyName"].get<std::string>();
        if (tag.empty()) {
            continue;
        }
        parsed[tag] = ParseBaseClassList(item);
        // 标签级默认展示类型：未命中任何基类时使用（可缺省）
        if (item.contains("defaultDisplayType") && item["defaultDisplayType"].is_string()) {
            const std::string display = item["defaultDisplayType"].get<std::string>();
            if (!display.empty()) {
                tagDefaultDisplay[tag] = display;
            }
        }
        // 展示属性名：输出报告属性名称列使用（可缺省，缺省时展示 propertyName 本身）
        if (item.contains("displayPropertyName") && item["displayPropertyName"].is_string()) {
            const std::string display = item["displayPropertyName"].get<std::string>();
            if (!display.empty()) {
                tagDisplayProperty[tag] = display;
            }
        }
        // 属性边函数名前缀匹配：继承链未命中时的回退分类（可缺省）
        std::vector<FuncPropMatch> funcMatches = ParseFuncPropMatches(item);
        if (!funcMatches.empty()) {
            tagFuncMatches[tag] = std::move(funcMatches);
        }
    }
    return parsed;
}

// 内置默认：配置文件缺失/解析失败/tags 全无效时的兜底，与随包 jsleak_config.json 对应；
// 配置解析成功后整体替换，内置条目不叠加
static void ApplyBuiltInDefaults(std::unordered_map<std::string, std::vector<BaseClassInfo>>& tagBases,
    std::unordered_map<std::string, std::string>& tagDefaults,
    std::unordered_map<std::string, std::string>& tagDisplayProperty,
    std::unordered_map<std::string, std::vector<FuncPropMatch>>& tagFuncMatches,
    std::string& defaultDisplayType)
{
    static const std::unordered_map<std::string, std::vector<BaseClassInfo>> DEFAULTS = {
        {"isDeleting_", {{"ViewBuildNodeBase", "Component"}}},
        {"_isDisposed", {{"BuilderNode", "BuilderNode"}, {"RenderNode", "RenderNode"}, {"FrameNode", "FrameNode"}}},
        {"isDestroyed", {{"Ability", "Ability"}}},
        // markLifecycleEnded 标记的自定义对象：类名任意，无基类可配
        {LEAK_MARKER_TAG, {}},
    };
    static const std::unordered_map<std::string, std::string> TAG_DEFAULTS = {
        {LEAK_MARKER_TAG, "jsleakwatcher"},
    };
    static const std::unordered_map<std::string, std::string> TAG_DISPLAY_PROP = {
        {LEAK_MARKER_TAG, "isReleased"},
    };
    static const std::unordered_map<std::string, std::vector<FuncPropMatch>> TAG_FUNC_MATCHES = {
        // JsWindow 是 napi_create_object 裸对象：无类名可循。
        // prefix 命中直导快照（函数节点名带 JsWindow. 前缀）；propNames 命中 rawheap
        // 转换快照（函数名不内部化、不在转换产物中，靠属性键名识别）。
        // propNames 为全命中语义，四个键均自 API12+ 起无条件绑定于每个 JsWindow
        {"isDestroyed", {{"JsWindow.", "Window", {"destroyWindow", "showWindow",
            "setFollowParentWindowLayoutEnabled", "setImmersiveModeEnabledState"}}}},
    };
    constexpr const char* DEFAULT_DISPLAY_TYPE = "Others";

    tagBases = DEFAULTS;
    tagDefaults = TAG_DEFAULTS;
    tagDisplayProperty = TAG_DISPLAY_PROP;
    tagFuncMatches = TAG_FUNC_MATCHES;
    defaultDisplayType = DEFAULT_DISPLAY_TYPE;
}

// 配置文件路径：可执行文件同级 config/jsleak/jsleak_config.json（固定目录）
static std::string ResolveConfigPath(const std::string& rel)
{
    std::string configPath;
    const std::string exeDir = platform::GetExecutableDir();
    if (!exeDir.empty()) {
        configPath = platform::JoinPath(exeDir, rel);
    }
    return configPath;
}

void PropertyTagStage::LoadPropertyTagConfig()
{
    ApplyBuiltInDefaults(propertyTagBaseClasses, propertyTagDefaultDisplay,
        propertyTagDisplayProperty, propertyTagFuncMatches, defaultDisplayType);

    const std::string configPath = ResolveConfigPath("config/jsleak/jsleak_config.json");
    if (!platform::FileExists(configPath)) {
        return;
    }

    try {
        json j;
        {
            auto ifs = OpenIfstream(configPath);
            ifs >> j;
        }

        // 外层域 propertyTag：表明以下均为属性标签阶段参数
        const json* root = nullptr;
        if (j.contains("propertyTag") && j["propertyTag"].is_object()) {
            root = &j["propertyTag"];
        }

        if (root && root->contains("tags") && (*root)["tags"].is_array()) {
            // 解析进临时表，成功后整体替换：配置可删除/覆盖任意内置条目（config-wins），
            // 内置默认仅在配置缺失、解析失败或 tags 全无效时兜底
            std::unordered_map<std::string, std::string> tagDefaultDisplay;
            std::unordered_map<std::string, std::string> tagDisplayProperty;
            std::unordered_map<std::string, std::vector<FuncPropMatch>> tagFuncMatches;
            auto parsed = ParsePropertyTagEntries(*root, tagDefaultDisplay, tagDisplayProperty, tagFuncMatches);
            if (parsed.empty()) {
                ApplyBuiltInDefaults(propertyTagBaseClasses, propertyTagDefaultDisplay,
                    propertyTagDisplayProperty, propertyTagFuncMatches, defaultDisplayType);
            } else {
                propertyTagBaseClasses = std::move(parsed);
                propertyTagDefaultDisplay = std::move(tagDefaultDisplay);
                propertyTagDisplayProperty = std::move(tagDisplayProperty);
                propertyTagFuncMatches = std::move(tagFuncMatches);
            }
        }

        // 默认展示类型（可缺省）
        if (root && root->contains("defaultDisplayType") && (*root)["defaultDisplayType"].is_string()) {
            defaultDisplayType = (*root)["defaultDisplayType"].get<std::string>();
        }
    } catch (const std::exception& e) {
        log::Logw("Warning: Failed to parse property tag config: ", e.what());
        ApplyBuiltInDefaults(propertyTagBaseClasses, propertyTagDefaultDisplay,
            propertyTagDisplayProperty, propertyTagFuncMatches, defaultDisplayType);
    }
}

} // namespace mem_analyzer
