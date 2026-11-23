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
#ifndef RAM_H
#define RAM_H
#include "sp_profiler.h"
#include <future>
#include <string>
#include <sstream>

enum {
    RAM_ONE = 1,
    RAM_SECOND,
    RAM_THIRD,
    RAM_FOURTH,
    RAM_FIFTH,
    RAM_SIXTH,
    RAM_SEVENTH,
    RAM_EIGHTH,
    RAM_NINTH,
    RAM_TENTH,
};

const size_t MAX_COLLECT_PROC_NUM = 5;
struct PssValues {
    std::string gpuPssValue = "NA";
    std::string graphicPssValue = "NA";
    std::string arktsHeapPssValue = "NA";
    std::string nativeHeapPssValue = "NA";
    std::string stackPssValue = "NA";
    std::string anonPagePssValue = "NA";
    std::string filePagePssValue = "NA";
    std::string ashmemPssValue = "NA";
    std::string guardPssValue = "NA";
    std::string hapPssValue = "NA";
    std::string dbPssValue = "NA";
    std::string soPssValue = "NA";
    std::string devPssValue = "NA";
    std::string ttfPssValue = "NA";
    std::string arktsHeapMainThreadPssValue = "NA";
};
namespace OHOS {
namespace SmartPerf {
class RAM : public SpProfiler {
public:
    std::map<std::string, std::string> GetSysRamInfo() const;
    std::map<std::string, std::string> GetRamInfo();
    std::map<std::string, std::string> GetPssRamInfo(std::istringstream &iss, const std::string& pid, size_t index);
    std::map<std::string, std::string> ParsePssValues(std::istringstream &iss, std::vector<std::string> &paramsInfo,
        const std::string pid, size_t index);
    void GetPssAboutPid(struct PssValues &pss, std::vector<std::string> &params);
    void GetDevecoPssAboutPid(struct PssValues &pss, std::vector<std::string> &params);
    bool ParseAshmenValue(struct PssValues &pss, const std::vector<std::string> &params);
    void ParseArktsHeapMainThreadValue(struct PssValues &pss, std::istringstream &iss, const std::string &pid);
    void FillPssRamInfo(size_t index, std::string pid, const PssValues &pssValues,
        std::map<std::string, std::string> &pssRamInfo) const;
    std::map<std::string, std::string> SaveSumRamInfo(std::vector<std::string>& paramsInfo,
        const std::string& pid, size_t index) const;
    std::map<std::string, std::string> ProcMemNaInfo() const;
    std::map<std::string, std::string> ChildProcMemNaInfo() const;
    void SetRamValue(std::promise<std::map<std::string, std::string>> p, std::string ramPid, size_t index);
    std::map<std::string, std::string> CollectRam(const std::string& ramPid, size_t index);
    std::future<std::map<std::string, std::string>> AsyncCollectRam(const std::string& ramPid, size_t index);
    void CheckFutureRam(std::future<std::map<std::string, std::string>> &fdsResult,
        std::map<std::string, std::string> &dataMap, const std::string& pid, size_t index) const;
    static RAM &GetInstance()
    {
        static RAM instance;
        return instance;
    }
    std::map<std::string, std::string> ItemData() override;
    void SetPackageName(const std::string &pName);
    void ThreadGetPss();
    void TriggerGetPss();
    void SetFirstFlag();
    void SetHapFirstFlag();
    void SetProcessId(const std::string &pid);
    void DetermineDeviceVersion();
private:
    RAM() {};
    RAM(const RAM &);
    RAM &operator = (const RAM &);
    std::string packageName = "";
    bool arktsMainFlag_ = true;
    std::vector<std::string> processId;
    std::map<std::string, std::string> result = {};
};
}
}
#endif
