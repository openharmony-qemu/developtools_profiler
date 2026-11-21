/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2021-2023. All rights reserved.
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

#include "plugin_module.h"

#include <chrono>
#include <cstring>
#include <dlfcn.h>
#include <iostream>
#include <thread>

#include "logging.h"
#include "plugin_module_api.h"

PluginModule::PluginModule(const std::string& path)
    : handle_(nullptr), running_(false), path_(path), structPtr_(nullptr) {}

PluginModule::~PluginModule() {}

std::string PluginModule::ComputeSha256()
{
    return "";
}

bool PluginModule::Load()
{
    if (handle_ != nullptr) {
        PROFILER_LOG_DEBUG(LOG_CORE, "%s:already open", __func__);
        return false;
    }

    handle_ = dlopen(path_.c_str(), RTLD_NODELETE);
    if (handle_ == nullptr) {
        PROFILER_LOG_DEBUG(LOG_CORE, "%s:dlopen err:%s.", __func__, dlerror());
        return false;
    }
    return true;
}

bool PluginModule::Unload()
{
    PROFILER_LOG_INFO(LOG_CORE, "%s:unload ready!", __func__);
    void* handle = handle_.load(std::memory_order_acquire);
    if (handle == nullptr) {
        return false;
    }
    structPtr_.store(nullptr, std::memory_order_release);
    handle_.store(nullptr, std::memory_order_release);
    const uint timeSleep = 10; // 10ms,与上游 !3648 的等待粒度保持一致
    while (callbackRef_.load(std::memory_order_acquire) > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(timeSleep));
    }
    int ret = dlclose(handle);
    PROFILER_LOG_INFO(LOG_CORE, "%s:unload plugin ret = %d", __func__, ret);
    return true;
}

bool PluginModule::TryAcquire()
{
    callbackRef_.fetch_add(1, std::memory_order_acquire);
    if (structPtr_.load(std::memory_order_relaxed) == nullptr) {
        callbackRef_.fetch_sub(1, std::memory_order_release);
        return false;
    }
    return true;
}

void PluginModule::Release()
{
    callbackRef_.fetch_sub(1, std::memory_order_release);
}

bool PluginModule::GetInfo(PluginModuleInfo& info)
{
    if (handle_ != nullptr) {
        PluginModuleStruct* structPtr = structPtr_.load();
        if (structPtr == nullptr) {
            return false;
        }
        info.bufferSizeHint = structPtr->resultBufferSizeHint;
        info.name.assign(structPtr->name, strnlen(structPtr->name, PLUGIN_MODULE_NAME_MAX));
        info.isStandaloneFileData = structPtr->isStandaloneFileData;
        info.outFileName.assign(structPtr->outFileName, strnlen(structPtr->outFileName, PATH_MAX));
        info.pluginVersion.assign(structPtr->version, strnlen(structPtr->version, PLUGIN_MODULE_VERSION_MAX));
        return true;
    }
    return false;
}

bool PluginModule::CheckDataReady()
{
    PluginModuleStruct* structPtr = structPtr_.load();
    if (structPtr != nullptr && structPtr->callbacks != nullptr) {
        if (structPtr->callbacks->onReportStateCallback != nullptr) {
            return structPtr->callbacks->onReportStateCallback();
        }
    }
    return false;
}

PluginModule::SampleMode PluginModule::GetSampleMode() const
{
    PluginModuleStruct* structPtr = structPtr_.load();
    if (structPtr && structPtr->callbacks) {
        if (structPtr->callbacks->onPluginReportResult != nullptr) {
            return SampleMode::POLLING;
        } else if (structPtr->callbacks->onRegisterWriterStruct != nullptr) {
            return SampleMode::STREAMING;
        }
    }
    return SampleMode::UNKNOWN;
}

void PluginModule::SetConfigData(const std::string& data)
{
    configData_ = data;
}

std::string PluginModule::GetConfigData() const
{
    return configData_;
}

void PluginModule::SetClockId(clockid_t clockId)
{
    clockId_ = clockId;
    PROFILER_LOG_INFO(LOG_CORE, "SetClockId: plugin=%s, clock=%d", GetPluginName().c_str(), clockId);
    if (writerAdapter_ != nullptr && writerAdapter_->GetWriter() != nullptr) {
        writerAdapter_->GetWriter()->SetClockId(clockId);
    }
}

clockid_t PluginModule::GetClockId() const
{
    return clockId_;
}

bool PluginModule::GetPluginName(std::string& pluginName)
{
    if (handle_ != nullptr) {
        PluginModuleStruct* structPtr = structPtr_.load();
        CHECK_NOTNULL(structPtr, false, "structPtr_ is nullptr");
        pluginName.assign(structPtr->name, strnlen(structPtr->name, PLUGIN_MODULE_NAME_MAX));
        return true;
    }
    return false;
}

bool PluginModule::GetBufferSizeHint(uint32_t& bufferSizeHint)
{
    if (handle_ != nullptr) {
        PluginModuleStruct* structPtr = structPtr_.load();
        CHECK_NOTNULL(structPtr, false, "structPtr_ is nullptr");
        bufferSizeHint = structPtr->resultBufferSizeHint;
        return true;
    }
    return false;
}

bool PluginModule::GetStandaloneFileData()
{
    if (handle_ != nullptr) {
        PluginModuleStruct* structPtr = structPtr_.load();
        CHECK_NOTNULL(structPtr, false, "structPtr_ is nullptr");
        return structPtr->isStandaloneFileData;
    }
    return false;
}

bool PluginModule::GetOutFileName(std::string& outFileName)
{
    if (handle_ != nullptr) {
        PluginModuleStruct* structPtr = structPtr_.load();
        CHECK_NOTNULL(structPtr, false, "structPtr_ is nullptr");
        outFileName.assign(structPtr->outFileName, strnlen(structPtr->outFileName, PATH_MAX));
        return true;
    }
    return false;
}

bool PluginModule::GetPluginVersion(std::string& pluginVersion)
{
    if (handle_ != nullptr) {
        PluginModuleStruct* structPtr = structPtr_.load();
        if (structPtr == nullptr) {
            return false;
        }
        pluginVersion.assign(structPtr->version, strnlen(structPtr->version, PLUGIN_MODULE_VERSION_MAX));
        return true;
    }
    return false;
}

std::string PluginModule::GetPath()
{
    return path_;
}

std::string PluginModule::GetPluginName()
{
    if (pluginName_ == "") {
        if (handle_ != nullptr) {
            PluginModuleStruct* structPtr = structPtr_.load();
            CHECK_NOTNULL(structPtr, "", "structPtr_ is nullptr");
            pluginName_.assign(structPtr->name, strnlen(structPtr->name, PLUGIN_MODULE_NAME_MAX));
        }
    }
    return pluginName_;
}

bool PluginModule::IsLoaded()
{
    return (handle_ != nullptr);
}

bool PluginModule::IsRunning()
{
    return running_;
}

bool PluginModule::BindFunctions()
{
    CHECK_NOTNULL(handle_, false, "%s:plugin not load", __func__);
    if (structPtr_ == nullptr) {
        structPtr_ = static_cast<PluginModuleStruct*>(dlsym(handle_, "g_pluginModule"));
        if (structPtr_ == nullptr) {
            PROFILER_LOG_DEBUG(LOG_CORE, "%s:structPtr_ == nullptr", __func__);
            return false;
        }
    }

    PluginModuleStruct* structPtr = structPtr_.load();
    if (structPtr->callbacks == nullptr) {
        PROFILER_LOG_DEBUG(LOG_CORE, "%s:structPtr_->callbacks == nullptr", __func__);
        return false;
    }

    if ((structPtr->callbacks->onPluginSessionStart == nullptr) ||
        (structPtr->callbacks->onPluginSessionStop == nullptr)) {
        PROFILER_LOG_DEBUG(LOG_CORE, "%s:onPluginSessionStart == nullptr", __func__);
        return false;
    }

    return true;
}

bool PluginModule::StartSession(const uint8_t* buffer, uint32_t size)
{
    PROFILER_LOG_DEBUG(LOG_CORE, "StartSession");
    CHECK_NOTNULL(handle_, false, "%s:plugin not load", __func__);
    PluginModuleStruct* structPtr = structPtr_.load();
    if (structPtr != nullptr && structPtr->callbacks != nullptr) {
        if (structPtr->callbacks->onPluginSessionStart) {
            if (structPtr->callbacks->onPluginSessionStart(buffer, size) == 0) {
                running_ = true;
                return true;
            }
            return false;
        }
    }
    return false;
}

bool PluginModule::StopSession()
{
    PROFILER_LOG_INFO(LOG_CORE, "%s:stop Session ready!", __func__);
    CHECK_NOTNULL(handle_, false, "%s:plugin not load", __func__);
    PluginModuleStruct* structPtr = structPtr_.load();
    if (structPtr != nullptr && structPtr->callbacks != nullptr) {
        if (structPtr->callbacks->onPluginSessionStop != nullptr) {
            running_ = false;
            return (structPtr->callbacks->onPluginSessionStop() == 0);
        }
    }
    return false;
}

bool PluginModule::ReportBasicData()
{
    PROFILER_LOG_INFO(LOG_CORE, "%s:report basic data ready!", __func__);
    CHECK_NOTNULL(handle_, false, "%s:plugin not load", __func__);
    PluginModuleStruct* structPtr = structPtr_.load();
    if (structPtr != nullptr && structPtr->callbacks != nullptr) {
        if (structPtr->callbacks->onReportBasicDataCallback != nullptr) {
            return (structPtr->callbacks->onReportBasicDataCallback() == 0);
        }
    }
    return false;
}

int32_t PluginModule::ReportResult(uint8_t* buffer, uint32_t size)
{
    CHECK_NOTNULL(handle_, -1, "%s:plugin not load", __func__);
    if (first_) {
        lastTime_ = std::chrono::steady_clock::now();
        first_ = false;
    } else {
        std::chrono::steady_clock::time_point t1 = std::chrono::steady_clock::now();
        lastTime_ = t1;
    }

    PluginModuleStruct* structPtr = structPtr_.load();
    if (structPtr != nullptr && structPtr->callbacks != nullptr) {
        if (structPtr->callbacks->onPluginReportResult != nullptr) {
            return structPtr->callbacks->onPluginReportResult(buffer, size);
        }
    }

    return -1;
}

PluginReportResultOptimizeCallback PluginModule::ReportResultOptimize()
{
    CHECK_NOTNULL(handle_, nullptr, "%s:plugin not open", __func__);
    if (first_) {
        lastTime_ = std::chrono::steady_clock::now();
        first_ = false;
    } else {
        std::chrono::steady_clock::time_point t1 = std::chrono::steady_clock::now();
        lastTime_ = t1;
    }

    PluginModuleStruct* structPtr = structPtr_.load();
    if (structPtr != nullptr && structPtr->callbacks != nullptr) {
        if (structPtr->callbacks->onPluginReportResultOptimize != nullptr) {
            return structPtr->callbacks->onPluginReportResultOptimize;
        }
    }

    return nullptr;
}

bool PluginModule::RegisterWriter(const BufferWriterPtr writer, bool isProtobufSerialize)
{
    isProtobufSerialize_ = isProtobufSerialize;
    writerAdapter_ = std::make_shared<WriterAdapter>(isProtobufSerialize);
    writerAdapter_->SetWriter(writer);
    CHECK_NOTNULL(writer, true, "%s:bufferWriter is null, update WriterAdapter only!", __func__);
    PluginModuleStruct* structPtr = structPtr_.load();
    if (structPtr != nullptr && structPtr->callbacks != nullptr) {
        if (structPtr->callbacks->onRegisterWriterStruct != nullptr) {
            return structPtr->callbacks->onRegisterWriterStruct(writerAdapter_->GetStruct());
        }
    }
    return true;
}

WriterPtr PluginModule::GetWriter()
{
    CHECK_NOTNULL(writerAdapter_, nullptr, "%s:pluginModule nullptr", __func__);
    return writerAdapter_->GetWriter();
}
