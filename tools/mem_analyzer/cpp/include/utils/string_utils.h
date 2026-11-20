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
#include <cctype>
#include <cstdint>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>

namespace mem_analyzer {

/// 十六进制基元常量（地址热路径的格式化/解析共用）。
constexpr int HEX_RADIX_SHIFT = 4;       ///< 每 nibble 的二进制位移
constexpr int HEX_NIBBLE_MASK = 0xF;    ///< 单个 nibble 掩码
constexpr int HEX_TEXT_DIGITS = 16;     ///< uint64 十六进制最大位数
constexpr int HEX_ALPHA_OFFSET = 10;   ///< 字母 'a'/'A' 相对数字 0 的数值偏移
constexpr size_t HEX_PREFIX_LEN = 2;    ///< "0x" 前缀字符数

/**
 * uint64 → 小写十六进制串（无前导零），输出与 ostream std::hex 逐字符一致。
 * do-while 保证 0 输出 "0"；逐 nibble 手写，替代热路径上的流对象构造。
 */
inline std::string ToHexLower(uint64_t v)
{
    constexpr char HEX_DIGITS[] = "0123456789abcdef";
    char buf[HEX_TEXT_DIGITS];
    int pos = HEX_TEXT_DIGITS;
    do {
        buf[--pos] = HEX_DIGITS[v & HEX_NIBBLE_MASK];
        v >>= HEX_RADIX_SHIFT;
    } while (v != 0);
    return std::string(buf + pos, static_cast<size_t>(HEX_TEXT_DIGITS - pos));
}

/**
 * 将 64 位整数格式化为 "0x1a2b" 形式的十六进制地址字符串（小写、无前导零），
 * 输出与原 "0x%llx" 格式化写法一致。使用流对象实现，不使用非安全函数。
 */
inline std::string FormatHexAddr(uint64_t v)
{
    std::ostringstream oss;
    oss << "0x" << std::hex << v;
    return oss.str();
}

/**
 * 单个十六进制字符 → 数值（0-15）；非法字符返回 -1。
 */
inline int HexDigitValue(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + HEX_ALPHA_OFFSET;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + HEX_ALPHA_OFFSET;
    }
    return -1;
}

/**
 * 十六进制串 → uint64；非法字符或超出 64 位范围返回 false（替代 stoull 抛异常路径）。
 */
inline bool ParseHexU64(std::string_view s, uint64_t& out)
{
    out = 0;
    const uint64_t overflowGuard = std::numeric_limits<uint64_t>::max() >> HEX_RADIX_SHIFT;
    for (char c : s) {
        const int nibble = HexDigitValue(c);
        if (nibble < 0 || out > overflowGuard) {
            return false;
        }
        out = (out << HEX_RADIX_SHIFT) | static_cast<uint64_t>(nibble);
    }
    return true;
}

/**
 * 去 "0x"/"0X" 前缀（不匹配则原样返回）。
 */
inline std::string_view StripHexPrefix(std::string_view s)
{
    if (s.size() >= HEX_PREFIX_LEN && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s.remove_prefix(HEX_PREFIX_LEN);
    }
    return s;
}

/**
 * 地址归一化：trim 空白 → 去 0x/0X 前缀 → 十六进制校验 → 小写无前导零 key。
 * 非法字符或超 64 位值返回空串。收敛自 map_parser / arkts_analyzer 的
 * 两份同义实现（stoull 溢出抛异常 → catch 返回空串 改为显式判定，等价）。
 */
inline std::string NormalizeAddr(const std::string& raw)
{
    const char* whitespaceChars = " \t\r\n";
    const size_t beg = raw.find_first_not_of(whitespaceChars);
    const size_t end = raw.find_last_not_of(whitespaceChars);
    if (end == std::string::npos) {
        return "";
    }
    const auto trimmed = std::string_view(raw).substr(beg, end - beg + 1);
    const std::string_view body = StripHexPrefix(trimmed);
    uint64_t value = 0;
    return body.empty() || !ParseHexU64(body, value) ? "" : ToHexLower(value);
}

/**
 * 判断字符串是否全为数字（非空且每个字符都是 0-9）。
 */
inline bool AllDigits(const std::string& s)
{
    if (s.empty()) {
        return false;
    }
    for (char c : s) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            return false;
        }
    }
    return true;
}

/**
 * 判断源码路径是否与 nameCache 顶层 key（原始文件路径）匹配：
 * nameCache 顶层 key 无模块前缀（如 "src/main/ets/web/a.ets"），而还原后的
 * 源码路径常带 "module/" 前缀（如 "entry/src/main/ets/web/a.ets"），按路径后缀匹配。
 */
inline bool SourcePathMatches(const std::string& src, const std::string& filePath)
{
    if (src == filePath) {
        return true;
    }
    if (src.size() <= filePath.size()) {
        return false;
    }
    const size_t sepPos = src.size() - filePath.size() - 1;
    return src[sepPos] == '/' && src.compare(sepPos + 1, filePath.size(), filePath) == 0;
}

} // namespace mem_analyzer
