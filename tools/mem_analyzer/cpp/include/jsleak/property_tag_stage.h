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
#pragma once
#include "jsleak/snapshot_analyzer.h"
#include <functional>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>

namespace mem_analyzer {

/**
 * 一个目标组件基类的配置：name 为技术名（用于继承链包含匹配，也是 concernType 的值），
 * display_type 为展示类型（可空，空时回退为 name）。
 */
struct BaseClassInfo {
    std::string name;
    std::string displayType;
};

/**
 * 属性边函数名匹配：用于 NAPI 裸对象（如 JsWindow，napi_create_object 创建、无类名可循）的回退分类。
 * 两种命中方式（先 prefix 后 propNames，任一命中即归类）：
 * - prefix：属性边目标函数名（含 "name" 属性边下探）以 prefix 开头，适用于直导 .heapsnapshot；
 * - propNames：对象自身属性边名集合全命中，适用于 rawheap 转换快照（其字符串表只含
 *   内部化字符串，NAPI 函数名字符串不内部化、不出现在转换产物中，只能靠属性键名识别）。
 */
struct FuncPropMatch {
    std::string prefix;
    std::string displayType;
    std::vector<std::string> propNames;
};

/**
 * 属性标签泄漏分析阶段：沿节点出边查找 isDeleting_ / _isDisposed / isDestroyed
 * 等「已销毁」标签，命中后沿继承链确定关注类型（concernType），聚合为可疑对象列表。
 * 与引用链阶段互不相干，独立持有自己的状态与配置。
 */
class PropertyTagStage : public JsleakStage {
public:
    explicit PropertyTagStage(const std::string& jsleakListFile);

    const std::string& Mode() const override;   // "property-tag"
    const char* PreviewId() const override;    // nullptr（不受预览开关管控）
    const char* JsonKey() const override;      // "propertyTagObjects"
    void Run(const HeapSnapshot& heap) override;
    json ToJson() const override;

    /**
     * Run the property/hash leak rules for a caller-defined subset of nodes.
     */
    json Analyze(const HeapSnapshot& heap, const std::function<bool(uint32_t)>& includeNode = {});

private:
    std::string CheckDestoryedTag(uint32_t uNi, const HeapSnapshot& heap);
    BaseClassInfo FindConcernType(uint32_t uNi, const std::vector<BaseClassInfo>& baseClasses,
        const HeapSnapshot& heap);
    BaseClassInfo ResolveTagBaseClass(uint32_t uNi, const std::string& propertyName,
        const HeapSnapshot& heap);
    void AssemblePropertyTagObj(uint32_t uNi, const HeapSnapshot& heap,
        const std::string& propertyName, const BaseClassInfo& baseClass,
        uint32_t hashValue);
    void GeneratePropertyTagObjs(const HeapSnapshot& heap, const std::function<bool(uint32_t)>& includeNode = {});

    void LoadJsleakListFile(const std::string& filePath);
    void LoadPropertyTagConfig();

    std::unordered_map<std::string, PropertyTagObjInfo> propertyTagObjs;
    std::unordered_map<std::string, std::vector<BaseClassInfo>> propertyTagBaseClasses;  // 属性标签 → 目标组件基类（包含匹配）
    std::unordered_map<std::string, std::string> propertyTagDefaultDisplay;  // 属性标签 → 默认展示类型（未命中基类时用）
    std::unordered_map<std::string, std::string> propertyTagDisplayProperty; // 属性标签 → 展示属性名（属性名称列）
    std::unordered_map<std::string, std::vector<FuncPropMatch>> propertyTagFuncMatches; // 属性标签 → 属性边函数名前缀匹配
    std::string defaultDisplayType;       // 未命中任何基类时的展示类型（默认「其他」）
    std::unordered_set<uint32_t> jsleakHashSet;
};

} // namespace mem_analyzer
