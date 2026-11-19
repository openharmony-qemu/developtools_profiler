/*
 * Copyright (C) 2025 Huawei Device Co., Ltd.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <string>
#include <vector>
#include "include/common.h"
#include "include/sp_utils.h"
#include "include/sp_log.h"
#include "include/collector_capability.h"
#include "display_manager.h"
#include "wm_common.h"

namespace OHOS::SmartPerf {
namespace {
bool IsFileExict(const std::string &path)
{
    return accessI(path.c_str(), F_OK) == 0;
}

bool IsNodeReadable(const std::string &path)
{
    std::string content;
    return SPUtils::LoadFile(path, content) && !content.empty();
}

bool IsCmdAvailable(const std::string &cmd, const std::string &keyword = "")
{
    std::string result;
    if (!SPUtils::LoadCmd(cmd, result) || result.empty()) {
        return false;
    }
    if (!keyword.empty() && result.find(keyword) == std::string::npos) {
        return false;
    }
    return true;
}

bool IsNodeInDirReadable(const std::string &dirPath, const std::string &subStr,
    const std::string &node)
{
    DIR *dp = opendir(dirPath.c_str());
    if (dp == nullptr) {
        return false;
    }
    struct dirent *dirp = nullptr;
    bool found = false;
    while ((dirp = readdir(dp)) != nullptr) {
        std::string name = dirp->d_name;
        if (name == "." || name == ".." || name.find(subStr) == std::string::npos) {
            continue;
        }
        if (IsNodeReadable(dirPath + "/" + name + "/" + node)) {
            found = true;
            break;
        }
    }
    closedir(dp);
    return found;
}

bool ProbeCPU()
{
    return IsNodeReadable("/proc/stat");
}

bool ProbeCPUInfo()
{
    return IsCmdAvailable("hiperf list", SPUtils::GetProductName() + "-cpu-cycles");
}

bool ProbeGpu()
{
    return IsNodeInDirReadable("/sys/class/devfreq", "gpu", "cur_freq") ||
        IsNodeInDirReadable("/sys/class/devfreq", "gpu", "load");
}

bool ProbeGpuCounter()
{
    return IsFileExict("/system/lib64/libgameservice_gpucounter_plugin.z.so");
}

bool ProbeGameEvent()
{
    return IsFileExict("/system/lib64/libgameservice_gpucounter_plugin.z.so");
}

bool ProbeVisualEffectDisPatch()
{
    return IsFileExict("/system/lib64/libGameDftPlugin.so");
}

bool ProbeFPS()
{
    return IsCmdAvailable(HIDUMPER_CMD_MAP.at(HidumperCmd::DUMPER_SCREEN)) ||
        IsNodeReadable("/sys/class/graphics/fb0/lcd_fps_scence");
}

bool ProbeJitters()
{
    return IsCmdAvailable("hidumper -s 10 -a \"fps  composer\"");
}

bool ProbeDDR()
{
    return IsNodeReadable("/sys/class/devfreq/ddrfreq/cur_freq") ||
        IsNodeReadable("/sys/class/devfreq/fde60000.gpu/available_frequencies");
}

bool ProbeRAM()
{
    return IsCmdAvailable("hidumper --mem" + std::to_string(getpid()));
}

bool ProbePower()
{
    return IsNodeReadable("/sys/class/power_supply/Battery/current_now");
}

bool ProbeTemperature()
{
    return IsNodeInDirReadable("/sys/class/thermal", "thermal_zone", "temp");
}

bool ProbeNetwork()
{
    std::string content;
    if (!SPUtils::LoadFile("/proc/net/dev", content)) {
        return false;
    }
    return content.find("rmnet0") != std::string::npos ||
        content.find("eth0") != std::string::npos ||
        content.find("wlan0") != std::string::npos;
}

bool ProbeDubai()
{
    return IsFileExict("/data/service/el2/100/xpower/dubai.db");
}

bool ProbeCature()
{
    return Rosen::DisplayManager::GetInstance().GetDefaultDisplayId() != Rosen::DISPLAY_ID_INVALID;
}

bool ProbeByTrace()
{
    return IsFileExict("/data/log/hiview/unifed_collection/trace");
}

bool ProbeShader()
{
    const std::string basePath = "/data/app/el1";
    DIR *dp = opendir(basePath.c_str());
    if (dp == nullptr) {
        return false;
    }
    struct dirent *dirp = nullptr;
    bool found = false;
    while ((dirp = readdir(dp)) != nullptr) {
        std::string name = dirp->d_name;
        if (name == "." || name == "..") {
            continue;
        }
        if (IsFileExict(basePath + "/" + name + "/system_optimize")) {
            found = true;
            break;
        }
    }
    closedir(dp);
    return found;
}

struct CollectorProbe {
    const char *name;
    bool (*probe)();
};

const std::vector<CollectorProbe> &ProbeTable()
{
    static const std::vector<CollectorProbe> table = {
        { "CPU",                              ProbeCPU },
        { "CPUInfo",                          ProbeCPUInfo },
        { "GPU",                              ProbeGpu },
        { "GpuCounter",                       ProbeGpuCounter },
        { "GameEvent",                        ProbeGameEvent },
        { "VisualEffectDisPatch",             ProbeVisualEffectDisPatch },
        { "FPS",                              ProbeFPS },
        { "jitters",                          ProbeJitters },
        { "DDR",                              ProbeDDR },
        { "RAM",                              ProbeRAM },
        { "Power",                            ProbePower },
        { "Temperature",                      ProbeTemperature },
        { "Network",                          ProbeNetwork },
        { "Dubai",                            ProbeDubai },
        { "Capture",                          ProbeCature },
        { "ByTrace",                          ProbeByTrace },
        { "shader",                           ProbeShader },
    };
    return table;
}

bool CollectorCapability::IsCollectorSupported(const std::string &name)
{
    for (const auto &item : ProbeTable()) {
        if (name == item.name) {
            return item.probe();
        }
    }
    return false;
}

std::string CollectorCapability::GetSupportedCollectors()
{
    std::string collectResult = "";
    for (const auto &item : ProbeTable()) {
        if (!item.probe()) {
            continue;
        }
        if (!collectResult.empty()) {
            collectResult += " ";
        }
        collectResult += item.name;
    }
    return collectResult;
}
}
}