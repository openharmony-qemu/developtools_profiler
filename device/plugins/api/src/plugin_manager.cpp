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

#include "plugin_manager.h"

#include <cstdio>
#include <functional>
#include <iomanip>

#include "common.h"
#include "command_poller.h"
#include "common_types.pbencoder.h"
#include "crypt_algid.h"
#include "crypt_eal_md.h"
#include "crypt_errno.h"
#include "logging.h"
#include "plugin_service_types.pb.h"

namespace {
using namespace OHOS::Developtools::Profiler;
constexpr int FILE_READ_CHUNK_SIZE = 4096;
constexpr uint32_t SHA256_DIGEST_LEN = 32;
constexpr char HEX_CHARS[] = "0123456789abcdef";
#define HHB(v) (((v) & 0xF0) >> 4)
#define LHB(v)  ((v) & 0x0F)

class PluginModuleGuard {
public:
    explicit PluginModuleGuard(const PluginModulePtr& plugin) : plugin_(plugin)
    {
        acquired_ = (plugin_ != nullptr) && plugin_->TryAcquire();
    }
    ~PluginModuleGuard()
    {
        if (acquired_) {
            plugin_->Release();
        }
    }
    PluginModuleGuard(const PluginModuleGuard&) = delete;
    PluginModuleGuard& operator=(const PluginModuleGuard&) = delete;
    bool IsValid() const
    {
        return acquired_;
    }
private:
    PluginModulePtr plugin_;
    bool acquired_ = false;
};

std::string ComputeFileSha256(const std::string& path)
{
    uint8_t out[SHA256_DIGEST_LEN];
    uint8_t buffer[FILE_READ_CHUNK_SIZE];
    char realPath[PATH_MAX + 1] = {0};

    // OpenHiTLS EAL allocates the digest context: pair every NewCtx with FreeCtx via RAII
    std::unique_ptr<CRYPT_EAL_MdCtx, decltype(&CRYPT_EAL_MdFreeCtx)> sha(
        CRYPT_EAL_MdNewCtx(CRYPT_MD_SHA256), CRYPT_EAL_MdFreeCtx);
    if (sha == nullptr) {
        PROFILER_LOG_ERROR(LOG_CORE, "%s:MdNewCtx failed", __func__);
        return "";
    }
    if (CRYPT_EAL_MdInit(sha.get()) != CRYPT_SUCCESS) {
        PROFILER_LOG_ERROR(LOG_CORE, "%s:MdInit failed", __func__);
        return "";
    }

    size_t nbytes = 0;
    if ((path.length() >= PATH_MAX) || (realpath(path.c_str(), realPath) == nullptr)) {
        PROFILER_LOG_ERROR(LOG_CORE, "%s:path is invalid: %s, errno=%d", __func__, path.c_str(), errno);
        return "";
    }
    std::unique_ptr<FILE, decltype(fclose)*> fptr(fopen(realPath, "rb"), fclose);
    if (fptr == nullptr) {
        PROFILER_LOG_ERROR(LOG_CORE, "fopen path: %s failed, errno = %d", realPath, errno);
        return "";
    }
    while ((nbytes = fread(buffer, 1, sizeof(buffer), fptr.get())) > 0) {
        if (CRYPT_EAL_MdUpdate(sha.get(), buffer, static_cast<uint32_t>(nbytes)) != CRYPT_SUCCESS) {
            PROFILER_LOG_ERROR(LOG_CORE, "%s:MdUpdate failed", __func__);
            return "";
        }
    }
    // in/out len: capacity must be declared on entry (see EAL FinalParamIsValid)
    uint32_t outLen = SHA256_DIGEST_LEN;
    int retval = CRYPT_EAL_MdFinal(sha.get(), out, &outLen);
    if (retval != CRYPT_SUCCESS || outLen != SHA256_DIGEST_LEN) {
        PROFILER_LOG_ERROR(LOG_CORE, "%s:MdFinal failed, ret=%d outLen=%u", __func__, retval, outLen);
        return "";
    }

    std::string result;
    result.reserve(SHA256_DIGEST_LEN + SHA256_DIGEST_LEN);
    for (uint32_t i = 0; i < SHA256_DIGEST_LEN; i++) {
        result.push_back(HEX_CHARS[HHB(out[i])]);
        result.push_back(HEX_CHARS[LHB(out[i])]);
    }

    PROFILER_LOG_DEBUG(LOG_CORE, "%s:%s-(%s)", __func__, path.c_str(), result.c_str());
    return result;
}
}  // namespace

PluginManager::~PluginManager() {}

void PluginManager::SetCommandPoller(const CommandPollerPtr& p)
{
    this->commandPoller_ = p;
}

bool PluginManager::AddPlugin(const std::string& pluginPath)
{
    PluginModuleInfo info = {"", 0};
    auto plugin = std::make_shared<PluginModule>(pluginPath);
    CHECK_TRUE(plugin->Load(), false, "%s:load failed!", __func__);

    if (!plugin->BindFunctions()) {
        PROFILER_LOG_DEBUG(LOG_CORE, "%s:bindFunctions failed %s", __func__, pluginPath.c_str());
        plugin->Unload();
        return false;
    }

    if (!plugin->GetInfo(info)) {
        PROFILER_LOG_DEBUG(LOG_CORE, "%s:getinfo failed!", __func__);
        plugin->Unload();
        return false;
    }

    std::string pluginName = info.name;
    if (pluginIds_.find(pluginName) != pluginIds_.end()) {
        PROFILER_LOG_DEBUG(LOG_CORE, "%s:already add", __func__);
        plugin->Unload();
        return false;
    }
    PROFILER_LOG_DEBUG(LOG_CORE, "%s:add plugin name = %s", __func__, pluginName.c_str());

    if (!plugin->Unload()) {
        PROFILER_LOG_DEBUG(LOG_CORE, "%s:unload failed!", __func__);
        return false;
    }

    return RegisterPlugin(plugin, pluginPath, info);
}

bool PluginManager::RegisterPlugin(const PluginModulePtr& plugin, const std::string& pluginPath,
                                   const PluginModuleInfo& pluginInfo)
{
    RegisterPluginRequest request;
    request.set_request_id(commandPoller_->GetRequestId());
    request.set_path(pluginPath);
    request.set_sha256(ComputeFileSha256(pluginPath));
    RegisterPluginResponse response;
    request.set_name(pluginInfo.name);
    request.set_buffer_size_hint(pluginInfo.bufferSizeHint);
    request.set_is_standalone_data(pluginInfo.isStandaloneFileData);
    request.set_out_file_name(pluginInfo.outFileName);
    request.set_plugin_version(pluginInfo.pluginVersion);
    if (commandPoller_->RegisterPlugin(request, response)) {
        if (response.status() == ResponseStatus::OK) {
            PROFILER_LOG_DEBUG(LOG_CORE, "%s:response.plugin_id() = %d", __func__, response.plugin_id());
            pluginIds_[pluginInfo.name] = response.plugin_id();
            {
                std::lock_guard<std::mutex> lock(modulesMutex_);
                pluginModules_.insert(
                    std::pair<uint32_t, std::shared_ptr<PluginModule>>(response.plugin_id(), plugin));
            }
            pluginPathAndNameMap_.insert(
                {pluginPath, pluginInfo.name}
            );
            PROFILER_LOG_DEBUG(LOG_CORE, "%s:registerPlugin ok", __func__);
        } else {
            PROFILER_LOG_DEBUG(LOG_CORE, "%s:registerPlugin fail 1", __func__);
            return false;
        }
    } else {
        PROFILER_LOG_DEBUG(LOG_CORE, "%s:registerPlugin fail 2", __func__);
        return false;
    }

    return true;
}

bool PluginManager::StopAndUnloadPlugin(const PluginModulePtr& plugin, const std::string& pluginName)
{
    // stop plugin if plugin running
    if (plugin->IsRunning()) {
        PROFILER_LOG_WARN(LOG_CORE, "%s:plugin delete while using, stop plugin", __func__);

        // delete schedule task if POLLING mode
        if (plugin->GetSampleMode() == PluginModule::SampleMode::POLLING ||
            plugin->GetSampleMode() == PluginModule::SampleMode::STREAMING) {
            PROFILER_LOG_WARN(LOG_CORE, "%s:delete schedule task plugin name = %s", __func__, pluginName.c_str());
            if (!scheduleTaskManager_.UnscheduleTask(scheduleTask_[pluginName])) {
                PROFILER_LOG_WARN(LOG_CORE, "%s:delete schedule task plugin name = %s failed!",
                                  __func__, pluginName.c_str());
            }
        }

        if (!plugin->StopSession()) {
            PROFILER_LOG_WARN(LOG_CORE, "%s:plugin stop failed!", __func__);
        }
    }

    // Unload plugin if plugin loaded
    if (plugin->IsLoaded()) {
        PROFILER_LOG_WARN(LOG_CORE, "%s:plugin delete while using, unload plugin", __func__);
        if (!plugin->Unload()) {
            PROFILER_LOG_WARN(LOG_CORE, "%s:unload plugin failed!", __func__);
        }
    }
    return true;
}

bool PluginManager::RemovePlugin(const std::string& pluginPath)
{
    CHECK_TRUE(pluginPathAndNameMap_.count(pluginPath) != 0, false,
               "%s:not find plugin: %s", __func__, pluginPath.c_str());

    std::string pluginName = pluginPathAndNameMap_[pluginPath];
    auto it = pluginIds_.find(pluginName);
    if (it == pluginIds_.end()) {
        PROFILER_LOG_DEBUG(LOG_CORE, "%s:plugin not exist", __func__);
        return false;
    }
    uint32_t index = it->second;

    PluginModulePtr plugin;
    {
        std::lock_guard<std::mutex> lock(modulesMutex_);
        auto moduleIter = pluginModules_.find(index);
        if (moduleIter == pluginModules_.end()) {
            PROFILER_LOG_DEBUG(LOG_CORE, "%s:plugin not exist", __func__);
            return false;
        }
        plugin = moduleIter->second;
    }
    StopAndUnloadPlugin(plugin, pluginName);

    UnregisterPluginRequest request;
    request.set_request_id(commandPoller_->GetRequestId());
    request.set_plugin_id(index);
    UnregisterPluginResponse response;
    if (commandPoller_->UnregisterPlugin(request, response)) {
        if (response.status() != ResponseStatus::OK) {
            PROFILER_LOG_DEBUG(LOG_CORE, "%s:registerPlugin fail 1", __func__);
            return false;
        }
    } else {
        PROFILER_LOG_DEBUG(LOG_CORE, "%s:registerPlugin fail 2", __func__);
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(modulesMutex_);
        auto itPluginModules = pluginModules_.find(index);
        if (itPluginModules == pluginModules_.end()) {
            PROFILER_LOG_DEBUG(LOG_CORE, "%s:plugin not exist", __func__);
            return false;
        }
        pluginModules_.erase(itPluginModules);
    }
    pluginIds_.erase(it);
    pluginPathAndNameMap_.erase(pluginPath);
    scheduleTask_.erase(pluginName);
    return true;
}

bool PluginManager::LoadPlugin(const std::string& pluginName)
{
    PROFILER_LOG_DEBUG(LOG_CORE, "%s:size = %zu", __func__, pluginIds_.size());
    auto it = pluginIds_.find(pluginName);
    CHECK_TRUE(it != pluginIds_.end(), false, "%s:plugin not exist", __func__);
    uint32_t index = it->second;

    PluginModulePtr plugin;
    {
        std::lock_guard<std::mutex> lock(modulesMutex_);
        auto moduleIter = pluginModules_.find(index);
        CHECK_TRUE(moduleIter != pluginModules_.end(), false, "%s:plugin not exist", __func__);
        plugin = moduleIter->second;
    }
    if (!plugin->Load()) {
        return false;
    }
    if (!plugin->BindFunctions()) {
        return false;
    }
    return true;
}

bool PluginManager::UnloadPlugin(const std::string& pluginName)
{
    auto it = pluginIds_.find(pluginName);
    if (it == pluginIds_.end()) {
        PROFILER_LOG_DEBUG(LOG_CORE, "%s:plugin not exist", __func__);
        return false;
    }

    return UnloadPlugin(it->second);
}

bool PluginManager::UnloadPlugin(const uint32_t pluginId)
{
    PROFILER_LOG_INFO(LOG_CORE, "%s:ready!", __func__);
    PluginModulePtr plugin;
    {
        std::lock_guard<std::mutex> lock(modulesMutex_);
        auto it = pluginModules_.find(pluginId);
        if (it == pluginModules_.end()) {
            PROFILER_LOG_DEBUG(LOG_CORE, "%s:plugin not exist", __func__);
            return false;
        }
        plugin = it->second;
    }
    if (!plugin->Unload()) {
        return false;
    }
    return true;
}

bool PluginManager::CreatePluginSession(const std::vector<ProfilerPluginConfig>& config)
{
    PROFILER_LOG_DEBUG(LOG_CORE, "%s:ready", __func__);
    for (size_t idx = 0; idx < config.size(); ++idx) {
        PROFILER_LOG_DEBUG(LOG_CORE, "%s:config->name() = %s", __func__, config[idx].name().c_str());
        auto it = pluginIds_.find(config[idx].name());
        if (it == pluginIds_.end()) {
            PROFILER_LOG_DEBUG(LOG_CORE, "%s:plugin not find", __func__);
            return false;
        }

        PROFILER_LOG_INFO(LOG_CORE, "%s:index = %d, clock = %s", __func__, it->second, config[idx].clock().c_str());
        PluginModulePtr plugin;
        {
            std::lock_guard<std::mutex> lock(modulesMutex_);
            auto moduleIter = pluginModules_.find(it->second);
            if (moduleIter == pluginModules_.end()) {
                PROFILER_LOG_DEBUG(LOG_CORE, "%s:plugin not find", __func__);
                return false;
            }
            plugin = moduleIter->second;
        }
        plugin->SetConfigData(config[idx].config_data());
        plugin->SetClockId(COMMON::GetClockId(config[idx].clock()));
    }
    return true;
}

bool PluginManager::DestroyPluginSession(const std::vector<uint32_t>& pluginIds)
{
    for (uint32_t id : pluginIds) {
        std::lock_guard<std::mutex> lock(modulesMutex_);
        auto it = pluginModules_.find(id);
        if (it == pluginModules_.end()) {
            PROFILER_LOG_DEBUG(LOG_CORE, "%s:plugin not find", __func__);
            return false;
        }
    }
    return true;
}

bool PluginManager::StartPluginSession(const std::vector<uint32_t>& pluginIds,
                                       const std::vector<ProfilerPluginConfig>& config, PluginResult& result)
{
    PROFILER_LOG_INFO(LOG_CORE, "%s:ready!", __func__);
    size_t idx = 0;
    ProfilerPluginState* status = result.mutable_status();
    for (uint32_t id : pluginIds) {
        PluginModulePtr plugin;
        {
            std::lock_guard<std::mutex> lock(modulesMutex_);
            auto it = pluginModules_.find(id);
            if (it == pluginModules_.end()) {
                PROFILER_LOG_DEBUG(LOG_CORE, "%s:plugin not find", __func__);
                return false;
            }
            plugin = it->second;
        }
        auto cfgData = plugin->GetConfigData();
        std::string pluginName = "";
        result.set_plugin_id(id);
        plugin->GetPluginName(pluginName);
        status->set_version(COMMON::STATE_VERSION);
        status->set_name(pluginName);
        if (!plugin->StartSession(reinterpret_cast<const uint8_t*>(cfgData.c_str()), cfgData.size())) {
            status->set_event_detail("Plugin started failed! plugin: " + pluginName);
            status->set_event(ProfilerPluginState::PLUGIN_ERR);
            return false;
        } else {
            status->set_event_detail("Plugin loaded success! plugin: " + pluginName);
            status->set_event(ProfilerPluginState::PLUGIN_LOAD_SUCC);
        }

        if (plugin->GetSampleMode() == PluginModule::SampleMode::POLLING) {
            if (idx >= config.size()) {
                PROFILER_LOG_WARN(LOG_CORE, "%s:idx %zu out of size %zu", __func__, idx, config.size());
                return false;
            }
            if (config[idx].sample_interval() == 0) {
                PROFILER_LOG_DEBUG(LOG_CORE, "%s:scheduleTask interval == 0 error!", __func__);
                return false;
            }
            auto callback = [this, id, config, idx] { this->PullResult(id, config[idx].is_protobuf_serialize()); };
            int32_t timerFd = scheduleTaskManager_.ScheduleTask(callback, config[idx].sample_interval());
            if (timerFd == -1) {
                PROFILER_LOG_DEBUG(LOG_CORE, "%s:scheduleTask failed!", __func__);
                return false;
            }
            scheduleTask_[config[idx].name()] = timerFd;
        } else if (plugin->GetSampleMode() == PluginModule::SampleMode::STREAMING) {
            if (idx >= config.size()) {
                PROFILER_LOG_WARN(LOG_CORE, "%s:idx %zu out of size %zu", __func__, idx, config.size());
                return false;
            }
            if (config[idx].sample_interval() == 0) {
                PROFILER_LOG_DEBUG(LOG_CORE, "%s:scheduleTask interval == 0 error!", __func__);
                return false;
            }
            auto callback = [this, id] { this->PullState(id); };
            int32_t timerFd = scheduleTaskManager_.ScheduleTask(callback, config[idx].sample_interval());
            if (timerFd == -1) {
                PROFILER_LOG_DEBUG(LOG_CORE, "%s:scheduleTask failed!", __func__);
                return false;
            }
            scheduleTask_[config[idx].name()] = timerFd;
        }

        // need update standalone plugin output file name
        if (plugin->GetStandaloneFileData()) {
            std::string pluginOutFileName = "";
            plugin->GetOutFileName(pluginOutFileName);
            result.set_plugin_id(id);
            result.set_out_file_name(pluginOutFileName);
        }

        idx++;
    }

    return true;
}

bool PluginManager::StopPluginSession(const std::vector<uint32_t>& pluginIds)
{
    PROFILER_LOG_INFO(LOG_CORE, "%s:ready!", __func__);
    for (uint32_t id : pluginIds) {
        PluginModulePtr plugin;
        {
            std::lock_guard<std::mutex> lock(modulesMutex_);
            auto it = pluginModules_.find(id);
            if (it == pluginModules_.end()) {
                PROFILER_LOG_DEBUG(LOG_CORE, "%s:plugin not find", __func__);
                return false;
            }
            plugin = it->second;
        }
        if (plugin->GetSampleMode() == PluginModule::SampleMode::POLLING ||
            plugin->GetSampleMode() == PluginModule::SampleMode::STREAMING) {
            for (const auto& it : pluginIds_) {
                if (it.second == id) {
                    PROFILER_LOG_DEBUG(LOG_CORE, "%s:find plugin name = %s", __func__, it.first.c_str());
                    scheduleTaskManager_.UnscheduleTask(scheduleTask_[it.first]);
                }
            }
        }
        if (!plugin->StopSession()) {
            return false;
        }
    }
    if (networkProfilerStopCallback_) {
        networkProfilerStopCallback_();
    }
    return true;
}

void PluginManager::SetNetworkProfilerStopCallback(std::function<void()> callback)
{
    networkProfilerStopCallback_ = std::move(callback);
}

bool PluginManager::StopAllPluginSession()
{
    std::vector<uint32_t> vecPluginIds;
    {
        std::lock_guard<std::mutex> lock(modulesMutex_);
        for (std::map<uint32_t, std::shared_ptr<PluginModule>>::iterator it = pluginModules_.begin();
             it != pluginModules_.end(); ++it) {
            vecPluginIds.push_back(it->first);
        }
    }
    return StopPluginSession(vecPluginIds);
}

bool PluginManager::ReportPluginBasicData(const std::vector<uint32_t>& pluginIds)
{
    PROFILER_LOG_INFO(LOG_CORE, "%s:ready!", __func__);
    for (uint32_t id : pluginIds) {
        PluginModulePtr plugin;
        {
            std::lock_guard<std::mutex> lock(modulesMutex_);
            auto it = pluginModules_.find(id);
            CHECK_TRUE(it != pluginModules_.end(), false, "%s:plugin not find", __func__);
            plugin = it->second;
        }
        // notify plugin to report basic data
        CHECK_TRUE(plugin->ReportBasicData(), false, "%s:report basic data failed", __func__);
    }
    return true;
}

bool PluginManager::SubmitResult(const PluginResult& pluginResult)
{
    PROFILER_LOG_INFO(LOG_CORE, "%s:ready!", __func__);
    NotifyResultRequest request;
    CHECK_NOTNULL(commandPoller_, false, "%s:commandPoller_ is null", __func__);
    request.set_request_id(commandPoller_->GetRequestId());
    request.set_command_id(0);
    PluginResult* p = request.add_result();
    *p = pluginResult;
    NotifyResultResponse response;
    if (!commandPoller_->NotifyResult(request, response)) {
        PROFILER_LOG_DEBUG(LOG_CORE, "%s:fail 1", __func__);
        return false;
    }
    if (response.status() != ResponseStatus::OK) {
        PROFILER_LOG_DEBUG(LOG_CORE, "%s:fail 2", __func__);
        return false;
    }
    PROFILER_LOG_DEBUG(LOG_CORE, "%s:ok", __func__);
    return true;
}

bool PluginManager::PullResult(uint32_t pluginId, bool isProtobufSerialize)
{
    uint32_t size = 0;
    std::string name = "";
    std::string version = "";
    PluginModulePtr plugin;
    {
        std::lock_guard<std::mutex> lock(modulesMutex_);
        auto it = pluginModules_.find(pluginId);
        if (it == pluginModules_.end()) {
            PROFILER_LOG_DEBUG(LOG_CORE, "%s:plugin not find", __func__);
            return false;
        }
        plugin = it->second;
    }
    PluginModuleGuard guard(plugin);
    CHECK_TRUE(guard.IsValid(), false, "%s:plugin %u is unloading", __func__, pluginId);

    plugin->GetBufferSizeHint(size);
    plugin->GetPluginName(name);
    plugin->GetPluginVersion(version);
    std::string pluginName = name;
    CHECK_TRUE(size > 0, false, "PullResult failed! size is 0");
    int32_t length = 0;
    if (isProtobufSerialize) {
        std::unique_ptr<uint8_t[]> buffer = std::make_unique<uint8_t[]>(size);
        CHECK_NOTNULL(buffer, false, "%s:buffer new failed!", __func__);

        length = plugin->ReportResult(buffer.get(), size);
        if (length > 0) {
            ProfilerPluginData pluginData;
            pluginData.set_name(name);
            pluginData.set_version(version);
            pluginData.set_status(0);
            pluginData.set_data(buffer.get(), length);

            struct timespec ts;
            clockid_t clockId = plugin->GetClockId();
            clock_gettime(clockId, &ts);

            pluginData.set_clock_id(static_cast<ProfilerPluginData_ClockId>(clockId));
            pluginData.set_tv_sec(ts.tv_sec);
            pluginData.set_tv_nsec(ts.tv_nsec);

            auto writer = std::static_pointer_cast<BufferWriter>(plugin->GetWriter());
            CHECK_NOTNULL(writer, false, "PullResult GetWriter nullptr");

            writer->WriteMessage(pluginData, name);
            writer->Flush();
        }
    } else {
        auto writer = std::static_pointer_cast<BufferWriter>(plugin->GetWriter());
        CHECK_NOTNULL(writer, false, "PullResult GetWriter nullptr");
        auto writeCtx = writer->GetCtx();
        CHECK_NOTNULL(writeCtx, false, "PullResult GetCtx nullptr");
        writer->ResetPos();
        ProtoEncoder::ProfilerPluginData pluginData(writeCtx);
        pluginData.set_name(name);
        pluginData.set_version(version);
        pluginData.set_status(0);

        auto callbackFunc = plugin->ReportResultOptimize();
        if (callbackFunc != nullptr) {
            pluginData.set_data(callbackFunc);
        }

        struct timespec ts;
        clockid_t clockId = plugin->GetClockId();
        clock_gettime(clockId, &ts);

        pluginData.set_clock_id(static_cast<ProfilerPluginData_ClockId>(clockId));
        pluginData.set_tv_sec(ts.tv_sec);
        pluginData.set_tv_nsec(ts.tv_nsec);

        length = pluginData.Finish();
        writer->UseMemory(length);
        writer->Flush();
    }

    if (loadedPlugins_.find(pluginName) == loadedPlugins_.end() && length > 0) {
        ProfilerPluginState pluginState;
        pluginState.set_version(COMMON::STATE_VERSION);
        pluginState.set_name(pluginName);
        pluginState.set_event_detail("Report data success: " + pluginName);
        pluginState.set_event(ProfilerPluginState::DATA_READY);
        if (commandPoller_ != nullptr) {
            commandPoller_->PushResult(pluginState, pluginId);
        }
        loadedPlugins_.insert(pluginName);
    }
    return true;
}

bool PluginManager::CreateWriter(std::string pluginName, uint32_t bufferSize, int smbFd, int eventFd,
                                 bool isProtobufSerialize)
{
    auto it = pluginIds_.find(pluginName);
    if (it == pluginIds_.end()) {
        PROFILER_LOG_DEBUG(LOG_CORE, "%s:plugin not exist", __func__);
        return false;
    }
    uint32_t index = it->second;

    if (bufferSize > 0) {
        PROFILER_LOG_DEBUG(LOG_CORE, "%s:%s Use ShareMemory %d", __func__, pluginName.c_str(), bufferSize);
        PluginModulePtr plugin;
        {
            std::lock_guard<std::mutex> lock(modulesMutex_);
            auto moduleIter = pluginModules_.find(index);
            if (moduleIter == pluginModules_.end()) {
                PROFILER_LOG_DEBUG(LOG_CORE, "%s:plugin not exist", __func__);
                return false;
            }
            plugin = moduleIter->second;
        }
        std::string pluginVersion = "";
        plugin->GetPluginVersion(pluginVersion);
        plugin->RegisterWriter(std::make_shared<BufferWriter>
            (pluginName, pluginVersion, bufferSize, smbFd, eventFd, index), isProtobufSerialize);
    } else {
        PROFILER_LOG_ERROR(LOG_CORE, "%s:no shared memory buffer allocated!", __func__);
        return false;
    }
    return true;
}

bool PluginManager::PullState(uint32_t pluginId)
{
    uint32_t size = 0;
    std::string name = "";
    PluginModulePtr plugin;
    {
        std::lock_guard<std::mutex> lock(modulesMutex_);
        auto it = pluginModules_.find(pluginId);
        if (it == pluginModules_.end()) {
            PROFILER_LOG_DEBUG(LOG_CORE, "%s:plugin not find", __func__);
            return false;
        }
        plugin = it->second;
    }
    PluginModuleGuard guard(plugin);
    CHECK_TRUE(guard.IsValid(), false, "%s:plugin %u is unloading", __func__, pluginId);

    plugin->GetBufferSizeHint(size);
    plugin->GetPluginName(name);
    std::string pluginName = name;
    CHECK_TRUE(size > 0, false, "PullState failed! size is 0");
    std::unique_ptr<uint8_t[]> buffer = std::make_unique<uint8_t[]>(size);
    CHECK_NOTNULL(buffer, false, "%s:buffer new failed!", __func__);
    if ((loadedPlugins_.find(pluginName) == loadedPlugins_.end()) && plugin->CheckDataReady()) {
        ProfilerPluginState pluginState;
        pluginState.set_version(COMMON::STATE_VERSION);
        pluginState.set_event_detail("Report data success: " + pluginName);
        pluginState.set_event(ProfilerPluginState::DATA_READY);
        pluginState.set_name(pluginName);
        if (commandPoller_ != nullptr) {
            commandPoller_->PushResult(pluginState, pluginId);
        }
        loadedPlugins_.insert(pluginName);
    }
    return true;
}

bool PluginManager::ResetWriter(uint32_t pluginId)
{
    PluginModulePtr plugin;
    {
        std::lock_guard<std::mutex> lock(modulesMutex_);
        auto it = pluginModules_.find(pluginId);
        if (it == pluginModules_.end()) {
            PROFILER_LOG_DEBUG(LOG_CORE, "%s:plugin not exist", __func__);
            return false;
        }
        plugin = it->second;
    }
    PROFILER_LOG_DEBUG(LOG_CORE, "%s:resetWriter %u", __func__, pluginId);
    plugin->RegisterWriter(nullptr);
    return true;
}
