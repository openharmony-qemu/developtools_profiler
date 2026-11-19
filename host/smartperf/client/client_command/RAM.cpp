/*
 * Copyright (C) 2021 Huawei Device Co., Ltd.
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
#include "include/RAM.h"
#include <sstream>
#include <climits>
#include <cstdio>
#include <algorithm>
#include <iostream>
#include <thread>
#include <string>
#include <mutex>
#include <regex>
#include "parameters.h"
#include "include/sp_utils.h"
#include "memory_collector.h"
#include "collect_result.h"
#include "include/startup_delay.h"
#include "include/sp_log.h"
#include "include/common.h"

using namespace OHOS::HiviewDFX;
using namespace OHOS::HiviewDFX::UCollectUtil;
using namespace OHOS::HiviewDFX::UCollect;

namespace OHOS {
namespace SmartPerf {
const int COLLECT_INTERVAL = 6;
std::mutex g_ramDataMtx;
bool g_flagFirst = false;
std::map<std::string, std::string> procRamInfoLast {
        {"pss", "NA"},
        {"gpuPss", "NA"},
        {"graphicPss", "NA"},
        {"arktsHeapPss", "NA"},
        {"nativeHeapPss", "NA"},
        {"stackPss", "NA"},
        {"sharedClean", "NA"},
        {"sharedDirty", "NA"},
        {"privateClean", "NA"},
        {"privateDirty", "NA"},
        {"swap", "NA"},
        {"swapPss", "NA"},
        {"heapSize", "NA"},
        {"heapAlloc", "NA"},
        {"heapFree", "NA"},
        {"anonPage", "NA"},
        {"filePage", "NA"},
        {"ashmem", "NA"},
        {"guard", "NA"},
        {"hap", "NA"},
        {"db", "NA"},
        {"so", "NA"},
        {"dev", "NA"},
        {"ttf", "NA"},
        {"arktsHeapMainThreadPss", "NA"},
        {"childArktsHeapPss", "NA"},
        {"childGpuPss", "NA"},
        {"childGraphicPss", "NA"},
        {"childHeapAlloc", "NA" },
        {"childHeapFree", "NA"},
        {"childHeapSize", "NA"},
        {"childNativeHeapPss", "NA"},
        {"childPrivateClean", "NA"},
        {"childPrivateDirty", "NA"},
        {"childPss", "NA"},
        {"childSharedClean", "NA"},
        {"childSharedDirty", "NA"},
        {"childStackPss", "NA"},
        {"childSwap", "NA"},
        {"childSwapPss", "NA"},
        {"childAnonPage", "NA"},
        {"childFilePage", "NA"},
        {"childAshmem", "NA"},
        {"childGuard", "NA"},
        {"childHap", "NA"},
        {"childDb", "NA"},
        {"childSo", "NA"},
        {"childDev", "NA"},
        {"childTtf", "NA"},
        {"childArktsHeapMainThreadPss", "NA"},
};
std::map<std::string, std::string> RAM::ItemData()
{
    static int collectCount = 0;
    if ((collectCount++ % COLLECT_INTERVAL) != 0) {
        return result;
    }
    result = RAM::GetSysRamInfo();
    if (!processId.empty()) {
        std::map<std::string, std::string> procRamInfomation;
        bool needSysCollect = false;
        {
            std::lock_guard<std::mutex> lock(g_ramDataMtx);
            if (g_flagFirst) {
                RAM::TriggerGetPss();
            } else {
                needSysCollect = true;
            }
        }
        if (needSysCollect) {
            auto newInfo = RAM::GetRamInfo();
            {
                std::lock_guard<std::mutex> lock(g_ramDataMtx);
                procRamInfoLast = std::move(newInfo);
                g_flagFirst = true;
            }
        }
        {
            std::lock_guard<std::mutex> lock(g_ramDataMtx);
            if (!procRamInfoLast.empty()) {
                procRamInfomation = procRamInfoLast;
            }
        }
        if (procRamInfomation.empty()) {
            procRamInfomation = ProcMemNaInfo();
            std::map<std::string, std::string> childNaInfo = ChildProcMemNaInfo();
            procRamInfomation.insert(childNaInfo.begin(), childNaInfo.end());
        }
        result.merge(procRamInfomation);
    } else if (!packageName.empty() && processId.empty()) {
        std::string processIds = "";
        std::string pid = "";
        OHOS::SmartPerf::StartUpDelay sp;
        pid = sp.GetPidByPkg(packageName, &processIds);
        SetProcessId(pid);
        result.merge(RAM::ProcMemNaInfo());
        std::map<std::string, std::string> childNaInfo = ChildProcMemNaInfo();
        result.merge(childNaInfo);
    }
    LOGI("RAM:ItemData map size(%u)", result.size());
    return result;
}

void RAM::ThreadGetPss()
{
    auto newInfo = RAM::GetRamInfo();
    std::lock_guard<std::mutex> lock(g_ramDataMtx);
    procRamInfoLast = std::move(newInfo);
}

void RAM::TriggerGetPss()
{
    std::thread([this]() {
        this->ThreadGetPss();
    }).detach();
}

void RAM::SetFirstFlag()
{
    std::lock_guard<std::mutex> lock(g_ramDataMtx);
    g_flagFirst = false;
}

void RAM::SetHapFirstFlag()
{
    std::lock_guard<std::mutex> lock(g_ramDataMtx);
    g_flagFirst = true;
}

std::map<std::string, std::string> RAM::ProcMemNaInfo() const
{
    std::map<std::string, std::string> procMemInfo;
    procMemInfo["arktsHeapPss"] = "NA";
    procMemInfo["gpuPss"] = "NA";
    procMemInfo["graphicPss"] = "NA";
    procMemInfo["heapAlloc"] = "NA";
    procMemInfo["heapFree"] = "NA";
    procMemInfo["heapSize"] = "NA";
    procMemInfo["nativeHeapPss"] = "NA";
    procMemInfo["privateClean"] = "NA";
    procMemInfo["privateDirty"] = "NA";
    procMemInfo["pss"] = "NA";
    procMemInfo["sharedClean"] = "NA";
    procMemInfo["sharedDirty"] = "NA";
    procMemInfo["stackPss"] = "NA";
    procMemInfo["swap"] = "NA";
    procMemInfo["swapPss"] = "NA";
    procMemInfo["anonPage"] = "NA";
    procMemInfo["filePage"] = "NA";
    procMemInfo["ashmem"] = "NA";
    procMemInfo["guard"] = "NA";
    procMemInfo["hap"] = "NA";
    procMemInfo["db"] = "NA";
    procMemInfo["so"] = "NA";
    procMemInfo["dev"] = "NA";
    procMemInfo["ttf"] = "NA";
    procMemInfo["arktsHeapMainThreadPss"] = "NA";
    return procMemInfo;
}

std::map<std::string, std::string> RAM::ChildProcMemNaInfo() const
{
    std::map<std::string, std::string> procMemInfo;
    procMemInfo["childArktsHeapPss"] = "NA";
    procMemInfo["childGpuPss"] = "NA";
    procMemInfo["childGraphicPss"] = "NA";
    procMemInfo["childHeapAlloc"] = "NA";
    procMemInfo["childHeapFree"] = "NA";
    procMemInfo["childHeapSize"] = "NA";
    procMemInfo["childNativeHeapPss"] = "NA";
    procMemInfo["childPrivateClean"] = "NA";
    procMemInfo["childPrivateDirty"] = "NA";
    procMemInfo["childPss"] = "NA";
    procMemInfo["childSharedClean"] = "NA";
    procMemInfo["childSharedDirty"] = "NA";
    procMemInfo["childStackPss"] = "NA";
    procMemInfo["childSwap"] = "NA";
    procMemInfo["childSwapPss"] = "NA";
    procMemInfo["childAnonPage"] = "NA";
    procMemInfo["childFilePage"] = "NA";
    procMemInfo["childAshmem"] = "NA";
    procMemInfo["childGuard"] = "NA";
    procMemInfo["childHap"] = "NA";
    procMemInfo["childDb"] = "NA";
    procMemInfo["childSo"] = "NA";
    procMemInfo["childDev"] = "NA";
    procMemInfo["childTtf"] = "NA";
    procMemInfo["childArktsHeapMainThreadPss"] = "NA";
    return procMemInfo;
}

std::map<std::string, std::string> RAM::GetSysRamInfo() const
{
    std::map<std::string, std::string> sysRamInfo;
    std::shared_ptr<MemoryCollector> collector = MemoryCollector::Create();
    if (collector == nullptr) {
        LOGE("RAM::GetSysRamInfo collector is nullptr!");
        return sysRamInfo;
    }
    CollectResult<SysMemory> result = collector->CollectSysMemory();
    sysRamInfo["memTotal"] = std::to_string(result.data.memTotal);
    sysRamInfo["memFree"] = std::to_string(result.data.memFree);
    sysRamInfo["memAvailable"] = std::to_string(result.data.memAvailable);
    //整机内存信息
    LOGD("sysRamInfo map size(%u)", sysRamInfo.size());
    return sysRamInfo;
}

void RAM::SetPackageName(const std::string &pName)
{
    packageName = pName;
}

void RAM::SetProcessId(const std::string &pid)
{
    processId.clear();
    SPUtils::StrSplit(pid, " ", processId);
    LOGD("RAM SetProcessId (%s)", pid.c_str());
}

std::map<std::string, std::string> RAM::CollectRam(const std::string& ramPid, size_t index)
{
    std::map<std::string, std::string> emptyprocRamInfo;

    if (!SPUtils::IsValidPid(ramPid)) {
        LOGE("RAM::CollectRam invalid ramPid");
        if (index == 0) {
            return ProcMemNaInfo();
        } else {
            return ChildProcMemNaInfo();
        }
    }
    std::string cmdResult;
    std::vector<std::string> cmd = {"hidumper", "--mem", ramPid};
    if (arktsMainFlag_) {
        cmd.push_back("--show-arktsheap");
    }
    if (!SPUtils::SafeLoadExec(cmd, cmdResult)) {
        LOGD("RAM::SafeLoadExec failed");
        emptyprocRamInfo = ProcMemNaInfo();
        for (auto& item : emptyprocRamInfo) {
            item.second = "0";
        }
        return emptyprocRamInfo;
    }

    std::istringstream iss(cmdResult);
    std::map<std::string, std::string> procRamInfo = GetPssRamInfo(iss, ramPid, index);
    if (procRamInfo.empty()) {
        return emptyprocRamInfo;
    }

    return procRamInfo;
}

void RAM::SetRamValue(std::promise<std::map<std::string, std::string>> p,
    std::string ramPid, size_t index)
{
    p.set_value(CollectRam(ramPid, index));
}

std::future<std::map<std::string, std::string>> RAM::AsyncCollectRam(const std::string& ramPid, size_t index)
{
    std::promise<std::map<std::string, std::string>> p;
    std::future<std::map<std::string, std::string>> futureResult = p.get_future();
    std::thread(&RAM::SetRamValue, this, std::move(p), ramPid, index).detach();
    return futureResult;
}

void RAM::CheckFutureRam(std::future<std::map<std::string, std::string>> &fdsResult,
                         std::map<std::string, std::string> &dataMap, const std::string& pid, size_t index) const
{
    if (fdsResult.valid()) {
        std::map<std::string, std::string> result = fdsResult.get();
        if (index == 0) {
            dataMap.insert(result.begin(), result.end());
        } else {
            for (auto &item : result) {
                dataMap[item.first].append(item.second);
            }
        }
    }
}

std::map<std::string, std::string> RAM::GetRamInfo()
{
    const size_t maxCollectProcNum = MAX_COLLECT_PROC_NUM;
    std::map<std::string, std::string> dataMap;
    std::vector<std::future<std::map<std::string, std::string>>>
        fdsResult;
    std::vector<std::string> processIds = processId;
    if (processIds.size() > maxCollectProcNum) {
        processIds.resize(maxCollectProcNum);
    }
    for (size_t i = 0; i < processIds.size(); i++) {
        fdsResult.emplace_back(AsyncCollectRam(processIds[i], i));
    }
    for (size_t i = 0; i < processIds.size(); i++) {
        CheckFutureRam(fdsResult[i], dataMap, processIds[i], i);
    }
    if (processIds.size() == 1) {
        std::map<std::string, std::string> procMemInfo = RAM::ChildProcMemNaInfo();
        for (const auto& item : procMemInfo) {
            dataMap.insert(item);
        }
    }
    return dataMap;
}

std::map<std::string, std::string> RAM::GetPssRamInfo(std::istringstream &iss, const std::string& pid,
    size_t index)
{
    std::vector<std::string> paramsInfo;
    std::map<std::string, std::string> pssRamInfo = ParsePssValues(iss, paramsInfo, pid, index);
    std::map<std::string, std::string> sumRamInfo = SaveSumRamInfo(paramsInfo, pid, index);
    pssRamInfo.insert(std::make_move_iterator(sumRamInfo.begin()), std::make_move_iterator(sumRamInfo.end()));
    if (paramsInfo.empty()) {
        for (auto &pss : pssRamInfo) {
            if (processId.size() > 1) {
                pss.second = pid + ":" + "0" + "|";
            } else {
                pss.second = "NA";
            }
        }
    }
    return pssRamInfo;
}

std::map<std::string, std::string> RAM::ParsePssValues(std::istringstream &iss, std::vector<std::string> &paramsInfo,
    std::string pid, size_t index)
{
    std::map<std::string, std::string> pssRamInfo;
    struct PssValues pss;
    std::string line;
    while (std::getline(iss, line)) {
        if (line.find("No such process") != std::string::npos) {
            processId.clear();
            break;
        }
        if (line[0] == '-') {
            continue;
        }
        std::vector<std::string> params;
        SPUtils::StrSplit(line, " ", params);
        GetPssAboutPid(pss, params);
        GetDevecoPssAboutPid(pss, params);
        if (ParseAshmenValue(pss, params)) {
            continue;
        }
        if (line.find("arkts heap:") != std::string::npos) {
            ParseArktsHeapMainThreadValue(pss, iss, pid);
            break;
        }
        if (!pss.gpuPssValue.empty() && params.size() > 0 && params[0].find("Total") != std::string::npos) {
            paramsInfo = params;
        }
    }

    FillPssRamInfo(index, pid, pss, pssRamInfo);
    // 应用程序的内存占用信息
    LOGD("pssRamInfo map size(%u)", pssRamInfo.size());
    return pssRamInfo;
}

bool RAM::ParseAshmenValue(struct PssValues &pss, const std::vector<std::string> &params)
{
    if (params.size() > RAM_SECOND && params[1].find("Ashmem") != std::string::npos) {
        std::string ashmemValue = params[1];
        size_t pos = ashmemValue.find(":");
        if (pos != std::string::npos) {
            std::string numberStr = ashmemValue.substr(pos + 1);
            pss.ashmemPssValue = numberStr;
        }
        return true;
    }
    return false;
}

void RAM::ParseArktsHeapMainThreadValue(struct PssValues &pss, std::istringstream &iss, const std::string &pid)
{
    std::string line = "";
    while (std::getline(iss, line)) {
        std::vector<std::string> arktsParams;
        SPUtils::StrSplit(line, " ", arktsParams);
        if (arktsParams.size() >= RAM_THIRD && arktsParams[0] == pid) {
            pss.arktsHeapMainThreadPssValue = arktsParams[RAM_SECOND];
        }
    }
}

void RAM::GetPssAboutPid(struct PssValues &pss, std::vector<std::string> &params)
{
    if (params.size() > RAM_EIGHTH && params[0].find("GL") != std::string::npos) {
        pss.gpuPssValue =
            std::to_string(SPUtilesTye::StringToSometype<int>(params[RAM_ONE]) +
            SPUtilesTye::StringToSometype<int>(params[RAM_SEVENTH]));
    }
    if (params.size() > RAM_EIGHTH && params[0].find("Graph") != std::string::npos) {
        pss.graphicPssValue =
            std::to_string(SPUtilesTye::StringToSometype<int>(params[RAM_ONE]) +
            SPUtilesTye::StringToSometype<int>(params[RAM_SEVENTH]));
    }
    if (params.size() > RAM_TENTH && params[0].find("ark") != std::string::npos &&
        params[1].find("ts") != std::string::npos) {
        pss.arktsHeapPssValue =
            std::to_string(SPUtilesTye::StringToSometype<int>(params[RAM_THIRD]) +
            SPUtilesTye::StringToSometype<int>(params[RAM_NINTH]));
    }
    if (params.size() > RAM_NINTH && params[0].find("native") != std::string::npos &&
        params[1].find("heap") != std::string::npos) {
        pss.nativeHeapPssValue =
            std::to_string(SPUtilesTye::StringToSometype<int>(params[RAM_SECOND]) +
            SPUtilesTye::StringToSometype<int>(params[RAM_EIGHTH]));
    }
    if (params.size() > RAM_EIGHTH && params[0].find("stack") != std::string::npos) {
        pss.stackPssValue =
            std::to_string(SPUtilesTye::StringToSometype<int>(params[RAM_ONE]) +
            SPUtilesTye::StringToSometype<int>(params[RAM_SEVENTH]));
    }
    if (params.size() > RAM_NINTH && params[0].find("AnonPage") != std::string::npos) {
        pss.anonPagePssValue =
            std::to_string(SPUtilesTye::StringToSometype<int>(params[RAM_SECOND]) +
            SPUtilesTye::StringToSometype<int>(params[RAM_EIGHTH]));
    }
    if (params.size() > RAM_NINTH && params[0].find("FilePage") != std::string::npos) {
        pss.filePagePssValue =
            std::to_string(SPUtilesTye::StringToSometype<int>(params[RAM_SECOND]) +
            SPUtilesTye::StringToSometype<int>(params[RAM_EIGHTH]));
    }
}

void RAM::GetDevecoPssAboutPid(struct PssValues &pss, std::vector<std::string> &params)
{
    if (params.size() > RAM_EIGHTH && params[0].find("guard") != std::string::npos) {
        pss.guardPssValue =
            std::to_string(SPUtilesTye::StringToSometype<int>(params[RAM_ONE]) +
            SPUtilesTye::StringToSometype<int>(params[RAM_SEVENTH]));
    }
    if (params.size() > RAM_EIGHTH && params[0].find(".hap") != std::string::npos) {
        pss.hapPssValue =
            std::to_string(SPUtilesTye::StringToSometype<int>(params[RAM_ONE]) +
            SPUtilesTye::StringToSometype<int>(params[RAM_SEVENTH]));
    }
    if (params.size() > RAM_EIGHTH && params[0].find(".db") != std::string::npos) {
        pss.dbPssValue =
            std::to_string(SPUtilesTye::StringToSometype<int>(params[RAM_ONE]) +
            SPUtilesTye::StringToSometype<int>(params[RAM_SEVENTH]));
    }
    if (params.size() > RAM_EIGHTH && params[0].find(".so") != std::string::npos) {
        pss.soPssValue =
            std::to_string(SPUtilesTye::StringToSometype<int>(params[RAM_ONE]) +
            SPUtilesTye::StringToSometype<int>(params[RAM_SEVENTH]));
    }
    if (params.size() > RAM_EIGHTH && params[0].find("dev") != std::string::npos) {
        pss.devPssValue =
            std::to_string(SPUtilesTye::StringToSometype<int>(params[RAM_ONE]) +
            SPUtilesTye::StringToSometype<int>(params[RAM_SEVENTH]));
    }
    if (params.size() > RAM_EIGHTH && params[0].find(".ttf") != std::string::npos) {
        pss.ttfPssValue =
            std::to_string(SPUtilesTye::StringToSometype<int>(params[RAM_ONE]) +
            SPUtilesTye::StringToSometype<int>(params[RAM_SEVENTH]));
    }
}

void RAM::FillPssRamInfo(size_t index, std::string pid,
    const PssValues &pss, std::map<std::string, std::string> &pssRamInfo) const
{
    if (index == 0) {
        pssRamInfo["gpuPss"] = pss.gpuPssValue;
        pssRamInfo["graphicPss"] = pss.graphicPssValue;
        pssRamInfo["arktsHeapPss"] = pss.arktsHeapPssValue;
        pssRamInfo["nativeHeapPss"] = pss.nativeHeapPssValue;
        pssRamInfo["stackPss"] = pss.stackPssValue;
        pssRamInfo["anonPage"] = pss.anonPagePssValue;
        pssRamInfo["filePage"] = pss.filePagePssValue;
        pssRamInfo["ashmem"] = pss.ashmemPssValue;
        pssRamInfo["guard"] = pss.guardPssValue;
        pssRamInfo["hap"] = pss.hapPssValue;
        pssRamInfo["db"] = pss.dbPssValue;
        pssRamInfo["so"] = pss.soPssValue;
        pssRamInfo["dev"] = pss.devPssValue;
        pssRamInfo["ttf"] = pss.ttfPssValue;
        pssRamInfo["arktsHeapMainThreadPss"] = pss.arktsHeapMainThreadPssValue;
    } else {
        pid.append(":");
        pssRamInfo["childGpuPss"].append(pid).append(pss.gpuPssValue).append("|");
        pssRamInfo["childGraphicPss"].append(pid).append(pss.graphicPssValue).append("|");
        pssRamInfo["childArktsHeapPss"].append(pid).append(pss.arktsHeapPssValue).append("|");
        pssRamInfo["childNativeHeapPss"].append(pid).append(pss.nativeHeapPssValue).append("|");
        pssRamInfo["childStackPss"].append(pid).append(pss.stackPssValue).append("|");
        pssRamInfo["childAnonPage"].append(pid).append(pss.anonPagePssValue).append("|");
        pssRamInfo["childFilePage"].append(pid).append(pss.filePagePssValue).append("|");
        pssRamInfo["childAshmem"].append(pid).append(pss.ashmemPssValue).append("|");
        pssRamInfo["childGuard"].append(pid).append(pss.guardPssValue).append("|");
        pssRamInfo["childHap"].append(pid).append(pss.hapPssValue).append("|");
        pssRamInfo["childDb"].append(pid).append(pss.dbPssValue).append("|");
        pssRamInfo["childSo"].append(pid).append(pss.soPssValue).append("|");
        pssRamInfo["childDev"].append(pid).append(pss.devPssValue).append("|");
        pssRamInfo["childTtf"].append(pid).append(pss.ttfPssValue).append("|");
        pssRamInfo["childTtf"].append(pid).append(pss.ttfPssValue).append("|");
        pssRamInfo["childArktsHeapMainThreadPss"].append(pid).append(pss.arktsHeapMainThreadPssValue).append("|");
    }
}

static void SafeEraseLastChar(std::string& s)
{
    if (!s.empty()) {
        s.erase(s.size() - 1);
    }
}

std::map<std::string, std::string> RAM::SaveSumRamInfo(std::vector<std::string>& paramsInfo,
    const std::string& pid, size_t index) const
{
    std::map<std::string, std::string> sumRamInfo;
    if (paramsInfo.empty()) {
        if (index == 0) {
            sumRamInfo = ProcMemNaInfo();
        } else {
            sumRamInfo = ChildProcMemNaInfo();
        }
        for (auto &sumRam : sumRamInfo) {
            sumRam.second = "0";
        }
        return sumRamInfo;
    }
    std::vector<std::string> sumRamKeys = {"pss", "sharedClean", "sharedDirty", "privateClean",
        "privateDirty", "swap", "swapPss", "heapSize", "heapAlloc", "heapFree"};
    std::vector<std::string> childSumRamKeys = {"childPss", "childSharedClean", "childSharedDirty", "childPrivateClean",
        "childPrivateDirty", "childSwap", "childSwapPss", "childHeapSize", "childHeapAlloc", "childHeapFree"};
    if (index == 0) {
        for (size_t i = 0; i < paramsInfo.size() - 1 && i < sumRamKeys.size(); i++) {
            if (i == RAM_NINTH) {
                SafeEraseLastChar(paramsInfo[RAM_TENTH]);
                sumRamInfo["heapFree"] = paramsInfo[RAM_TENTH];
                break;
            }
            sumRamInfo[sumRamKeys[i]] = paramsInfo[i + 1];
        }
    } else {
        for (size_t i = 0; i < paramsInfo.size() - 1 && i < childSumRamKeys.size(); i++) {
            if (i == RAM_NINTH) {
                SafeEraseLastChar(paramsInfo[RAM_TENTH]);
                sumRamInfo["childHeapFree"] = pid + ":" + paramsInfo[RAM_TENTH].append("|");
                break;
            }
            sumRamInfo[childSumRamKeys[i]] = pid + ":" + paramsInfo[i + 1].append("|");
        }
    }
   
    //应用程序的内存消耗信息
    LOGD("sumRamInfo map size(%u)", sumRamInfo.size());
    return sumRamInfo;
}

void RAM::DetermineDeviceVersion()
{
    std::vector<std::string> cmd = {"hidumper", "--mem", "99999", "--show-arktsheap"};
    std::string cmdResult = "";
    SPUtils::SafeLoadExec(cmd, cmdResult);
    if (cmdResult.find("option pid missed. showarktsheap") != std::string::npos) {
        arktsMainFlag_ = false;
    }
}
}
}
