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
#include "core/run_context.h"
#include "formatter/json/json_writer.h"
#include <string>

namespace mem_analyzer {

/**
 * 快照对比报告的 HTML 输出（自包含交互式报告：泄漏对象 / 最短引用链两个 Tab）。
 * 入参为对比报告 json；writer 只做纯重组，不改分析层。
 * 返回完整 HTML 文档内容。
 */
std::string JsleakRenderCompareHtml(const json& report);

/**
 * 写出对比报告 HTML（out_dir/snapshot-compare.html），返回文件路径；失败返回空串。
 */
std::string JsleakWriteCompareHtml(const json& report, const std::string& outDir);

/**
 * 写出对比报告 JSON（<baseline stem>-vs-<target stem>.json）：顶层 { meta, content }，
 * content 仅保留结构化对比结论，报告头与 HTML 渲染字段在 writer 内剥离。
 * 返回文件路径；失败返回空串。
 */
std::string JsleakWriteCompareJson(const json& report, const RunContext& ctx, const std::string& outDir);

} // namespace mem_analyzer
