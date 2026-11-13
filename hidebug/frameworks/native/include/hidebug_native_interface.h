/*
 * Copyright (c) 2024 Huawei Device Co., Ltd.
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

#ifndef HIVIEWDFX_HIDEBUG_NATIVE_INTERFACE_H
#define HIVIEWDFX_HIDEBUG_NATIVE_INTERFACE_H

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include "hidebug_native_type.h"
#include "hidebug/hidebug_type.h"

namespace OHOS {
namespace HiviewDFX {

class HidebugNativeInterface {
public:
    static HidebugNativeInterface& GetInstance();
    virtual ~HidebugNativeInterface() = default;

    /**
     * GetSystemCpuUsage
     *
     * @return the cpu usage of the system
     */
    virtual std::optional<double> GetSystemCpuUsage() = 0;

    virtual double GetCpuUsage() = 0;
    virtual bool ParseProcStat(uint64_t& utime, uint64_t& stime) = 0;
    virtual std::vector<ThreadCpuUsageInfo> GetAppThreadCpuUsage() = 0;
    virtual const char* GetAppRunningUniqueId() = 0;
    virtual TraceErrorCode StartAppTraceCapture(uint64_t tags, uint32_t flag,
        uint32_t limitsize, std::string &file) = 0;
    virtual TraceErrorCode StopAppTraceCapture() = 0;
    virtual TraceErrorCode RequestTrace(const std::string& identifier, uint32_t bufferSize, uint32_t duration,
        std::function<void(TraceErrorCode, const std::string&)> task) = 0;
    virtual void SetTraceErrorCode(uint32_t code) = 0;
    virtual int GetMemoryLeakResource(const std::string& type, int32_t value, bool enabledDebugLog) = 0;
    virtual std::optional<MemoryLimitInfo> GetAppMemoryLimit() = 0;
    virtual std::optional<NativeMemInfo> GetAppNativeMemInfo(bool withCache = false) = 0;
    virtual std::optional<uint64_t> GetVss() = 0;
    virtual std::optional<SystemMemoryInfo> GetSystemMemInfo() = 0;
    virtual bool IsDebuggerConnected() = 0;
    virtual std::optional<int32_t> GetGraphicsMemory() = 0;
    virtual std::optional<GraphicsMemorySummary> GetGraphicsMemorySummary(uint32_t interval) = 0;
    virtual std::optional<RssInfo> GetRssInfo() = 0;
    virtual HiDebug_ErrorCode StartProfiler(int32_t type, const ProfilerConfig& config,
        std::function<void(int32_t, const std::string&)> callback) = 0;
    virtual HiDebug_ErrorCode StopProfiler() = 0;
};
}
}

#endif  // HIVIEWDFX_HIDEBUG_NATIVE_INTERFACE_H
