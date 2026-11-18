/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2021. All rights reserved.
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

#include "plugin_service.h"

#include <cinttypes>
#include <fcntl.h>
#include <memory>
#include <sys/wait.h>
#include <unistd.h>
#include "common.h"
#include "plugin_command_builder.h"
#include "plugin_service_impl.h"
#include "plugin_session_manager.h"
#include "profiler_capability_manager.h"
#include "profiler_data_repeater.h"
#include "securec.h"
#include "share_memory_allocator.h"
#include "socket_context.h"

namespace {
const int PAGE_BYTES = 4096;
const int DEFAULT_EVENT_POLLING_INTERVAL = 5000;
constexpr uint32_t FLUSH_BASELINE = (1U << 21); // need to flush data size with offline mode
constexpr uint32_t STOP_BASELINE = (1U << 22); // need to stop take data size with offline mode
constexpr int SEM_WAIT_TIME = 30; // default wait on semaphore at most 30 seconds.
constexpr int NATIVEHOOK_SEM_WAIT_TIME = 3605; // wait more time for nativehook file cache mode.
const std::string HIPROFILER_PLUGINS_NAME("hiprofiler_plugins");
} // namespace

PluginService::PluginService()
{
    pluginIdCounter_ = 0;
    StartService(DEFAULT_UNIX_SOCKET_PATH);

    pluginCommandBuilder_ = std::make_shared<PluginCommandBuilder>();

    eventPoller_ = std::make_unique<EpollEventPoller>(DEFAULT_EVENT_POLLING_INTERVAL);
    CHECK_NOTNULL(eventPoller_, NO_RETVAL, "create event poller FAILED!");

    eventPoller_->Init();
}

PluginService::~PluginService()
{
    std::lock_guard<std::mutex> lock(pollerMutex_);
    activeSessionCount_ = 0;
    
    if (eventPoller_) {
        eventPoller_->Stop();
        eventPoller_->Finalize();
    }
}

bool PluginService::StartEpollThread()
{
    std::lock_guard<std::mutex> lock(pollerMutex_);
    activeSessionCount_++;
    PROFILER_LOG_INFO(LOG_CORE, "StartEpollThread: activeSessionCount=%u (increased)", activeSessionCount_);
    if (!isPollerStarted_) {
        if (!eventPoller_) {
            PROFILER_LOG_ERROR(LOG_CORE, "StartEpollThread: eventPoller is null!");
            return false;
        }
        PROFILER_LOG_INFO(LOG_CORE, "StartEpollThread: starting eventPoller");
        bool ret = eventPoller_->Start();
        if (!ret) {
            PROFILER_LOG_ERROR(LOG_CORE, "StartEpollThread: starting eventPoller failed!");
            return false;
        }
        isPollerStarted_ = true;
        return true;
    }
    PROFILER_LOG_INFO(LOG_CORE, "StartEpollThread: eventPoller already running, %u active sessions",
        activeSessionCount_);
    return true;
}

bool PluginService::StopEpollThread()
{
    std::lock_guard<std::mutex> lock(pollerMutex_);
    if (activeSessionCount_ == 0) {
        PROFILER_LOG_WARN(LOG_CORE, "StopEpollThread: count already zero");
        return true;
    }
    activeSessionCount_--;
    PROFILER_LOG_INFO(LOG_CORE, "StopEpollThread: activeSessionCount=%u (decreased)", activeSessionCount_);

    if (!isPollerStarted_) {
        PROFILER_LOG_WARN(LOG_CORE, "StopEpollThread: eventPoller is not started");
        return true;
    }
    if (activeSessionCount_ == 0) {
        if (eventPoller_) {
            PROFILER_LOG_INFO(LOG_CORE, "StopEpollThread: all sessions stopped, stopping eventPoller");
            bool ret = eventPoller_->Stop();
            if (ret) {
                isPollerStarted_ = false;
            }
            return ret;
        } else {
            PROFILER_LOG_ERROR(LOG_CORE, "StopEpollThread: eventPoller is null!");
            return false;
        }
    }
    PROFILER_LOG_INFO(LOG_CORE, "StopEpollThread: %u sessions still active, keep eventPoller running",
        activeSessionCount_);
    return true;
}

void PluginService::SetPluginSessionManager(const PluginSessionManagerPtr& pluginSessionManager)
{
    pluginSessionManager_ = pluginSessionManager;
}

void PluginService::SetProfilerSessionConfig(const std::shared_ptr<ProfilerSessionConfig> profilerSessionConfig,
                                             const std::vector<std::string>& pluginNames)
{
    for (const std::string& name : pluginNames) {
        profilerSessionConfigs_[name] = profilerSessionConfig;
    }
}

SemaphorePtr PluginService::GetSemaphore(uint32_t id) const
{
    std::unique_lock<std::mutex> lock(mutex_);
    auto it = waitSemphores_.find(id);
    if (it != waitSemphores_.end()) {
        return it->second;
    }
    return nullptr;
}

bool PluginService::StartService(const std::string& unixSocketName)
{
    pluginServiceImpl_ = std::make_shared<PluginServiceImpl>(*this);
    serviceEntry_ = std::make_shared<ServiceEntry>();
    if (!serviceEntry_->StartServer(unixSocketName)) {
        pluginServiceImpl_ = nullptr;
        serviceEntry_ = nullptr;
        PROFILER_LOG_DEBUG(LOG_CORE, "Start IPC Service FAIL");
        return false;
    }
    serviceEntry_->RegisterService(*pluginServiceImpl_.get());
    return true;
}

static ShareMemoryBlock::ReusePolicy GetReusePolicy(const ProfilerSessionConfig::BufferConfig& bufferConfig)
{
    if (bufferConfig.policy() == ProfilerSessionConfig::BufferConfig::RECYCLE) {
        return ShareMemoryBlock::DROP_OLD;
    }
    return ShareMemoryBlock::DROP_NONE;
}

// create plugin session with buffer config
bool PluginService::CreatePluginSession(const ProfilerPluginConfig& pluginConfig,
                                        const ProfilerSessionConfig::BufferConfig& bufferConfig,
                                        const ProfilerDataRepeaterPtr& dataRepeater,
                                        const ProfilerStateRepeaterPtr& stateRepeater)
{
    uint32_t pluginId = 0;
    PluginContextPtr pluginCtx = nullptr;
    std::string pluginName = pluginConfig.name();
    isProtobufSerialize_ = pluginConfig.is_protobuf_serialize();
    std::tie(pluginId, pluginCtx) = GetPluginContext(pluginName);
    CHECK_NOTNULL(pluginCtx, false, "get PluginContext failed!");

    pluginCtx->profilerDataRepeater = dataRepeater;
    pluginCtx->profilerStateRepeater = stateRepeater;
    uint32_t bufferSize = bufferConfig.pages() * PAGE_BYTES;
    auto cmd = pluginCommandBuilder_->BuildCreateSessionCmd(pluginConfig, bufferSize);
    CHECK_TRUE(cmd != nullptr, false, "CreatePluginSession BuildCreateSessionCmd FAIL %s", pluginName.c_str());

    auto smb = ShareMemoryAllocator::GetInstance().CreateMemoryBlockLocal(pluginName, bufferSize);
    CHECK_TRUE(smb != nullptr, false, "CreateMemoryBlockLocal FAIL %s", pluginName.c_str());

    auto policy = GetReusePolicy(bufferConfig);
    PROFILER_LOG_DEBUG(LOG_CORE, "CreatePluginSession policy = %d", (int)policy);
    smb->SetReusePolicy(policy);

    auto notifier = EventNotifier::Create(0, EventNotifier::NONBLOCK);
    CHECK_NOTNULL(notifier, false, "create EventNotifier for %s failed!", pluginName.c_str());
    if (!pluginServiceImpl_->SendHeartBeat(*pluginCtx->context)) {
        SendErrorMsg(pluginCtx->profilerStateRepeater);
        PROFILER_LOG_ERROR(LOG_CORE, "%s hiprofiler_plugin process is off line!", __func__);
        return false;
    }
    std::atomic_store(&pluginCtx->shareMemoryBlock, smb);
    std::atomic_store(&pluginCtx->eventNotifier, notifier);
    pluginCtx->profilerPluginState.set_state(ProfilerPluginState::LOADED);
    pluginServiceImpl_->PushCommand(*pluginCtx->context, cmd);
    pluginCtx->context->SendFileDescriptor(smb->GetfileDescriptor());
    pluginCtx->context->SendFileDescriptor(notifier->GetFd());

    auto configIter = profilerSessionConfigs_.find(pluginName);
    if (configIter == profilerSessionConfigs_.end()) {
        PROFILER_LOG_ERROR(LOG_CORE, "profiler session config not set fot plugin name: %s", pluginName.c_str());
        return false;
    }
    if (configIter->second->session_mode() == ProfilerSessionConfig::OFFLINE) {
        eventPoller_->AddFileDescriptor(notifier->GetFd(),
                                        [this, pluginCtx] { this->ReadShareMemoryOffline(*pluginCtx); });
    } else if (configIter->second->session_mode() == ProfilerSessionConfig::ONLINE) {
        eventPoller_->AddFileDescriptor(notifier->GetFd(),
                                        [this, pluginCtx] { this->ReadShareMemoryOnline(*pluginCtx); });
    }
    PROFILER_LOG_DEBUG(LOG_CORE, "CreatePluginSession %s done, shmem fd = %d",
                       pluginName.c_str(), smb->GetfileDescriptor());
    return true;
}

// create plugin session without buffer config
bool PluginService::CreatePluginSession(const ProfilerPluginConfig& pluginConfig,
                                        const ProfilerDataRepeaterPtr& dataRepeater,
                                        const ProfilerStateRepeaterPtr& stateRepeater)
{
    uint32_t pluginId = 0;
    PluginContextPtr pluginCtx = nullptr;
    std::string pluginName = pluginConfig.name();
    std::tie(pluginId, pluginCtx) = GetPluginContext(pluginName);
    CHECK_NOTNULL(pluginCtx, false, "get PluginContext failed!");

    pluginCtx->profilerDataRepeater = dataRepeater;
    pluginCtx->profilerStateRepeater = stateRepeater;
    std::atomic_store(&pluginCtx->shareMemoryBlock, std::shared_ptr<ShareMemoryBlock>());

    auto cmd = pluginCommandBuilder_->BuildCreateSessionCmd(pluginConfig, 0);
    CHECK_TRUE(cmd != nullptr, false, "CreatePluginSession BuildCreateSessionCmd FAIL %s", pluginName.c_str());
    if (!pluginServiceImpl_->SendHeartBeat(*pluginCtx->context)) {
        SendErrorMsg(pluginCtx->profilerStateRepeater);
        PROFILER_LOG_ERROR(LOG_CORE, "%s hiprofiler_plugin process is off line!", __func__);
        return false;
    }
    pluginCtx->profilerPluginState.set_state(ProfilerPluginState::LOADED);
    pluginServiceImpl_->PushCommand(*pluginCtx->context, cmd);
    PROFILER_LOG_DEBUG(LOG_CORE, "CreatePluginSession %s done!", pluginName.c_str());
    return true;
}

bool PluginService::StartPluginSession(const ProfilerPluginConfig& config)
{
    uint32_t pluginId = 0;
    PluginContextPtr pluginCtx = nullptr;
    std::string pluginName = config.name();
    std::tie(pluginId, pluginCtx) = GetPluginContext(pluginName);
    CHECK_NOTNULL(pluginCtx, false, "get PluginContext failed!");
    auto cmd = pluginCommandBuilder_->BuildStartSessionCmd(config, pluginId);
    CHECK_TRUE(cmd != nullptr, false, "StartPluginSession BuildStartSessionCmd FAIL %s", pluginName.c_str());
    if (!pluginServiceImpl_->SendHeartBeat(*pluginCtx->context)) {
        SendErrorMsg(pluginCtx->profilerStateRepeater);
        PROFILER_LOG_ERROR(LOG_CORE, "%s hiprofiler_plugin process is off line!", __func__);
        return false;
    }
    pluginCtx->profilerPluginState.set_state(ProfilerPluginState::IN_SESSION);
    pluginServiceImpl_->PushCommand(*pluginCtx->context, cmd);
    auto sem = GetSemaphoreFactory().Create(0);
    CHECK_NOTNULL(sem, false, "create Semaphore for start plugin session %s FAILED!", pluginName.c_str());
    waitSemphores_[cmd->command_id()] = sem;
    if (!sem->TimedWait(10)) { // 10: wait on semaphore at most 10 seconds.
        // semaphore timeout
        PROFILER_LOG_DEBUG(LOG_CORE, "=== StartPluginSession Waiting FAIL ===");
        return false;
    }
    PROFILER_LOG_INFO(LOG_CORE, "StartPluginSession %s done!", pluginName.c_str());
    return true;
}

bool PluginService::StopPluginSession(const std::string& pluginName)
{
    uint32_t pluginId = 0;
    PluginContextPtr pluginCtx = nullptr;
    std::tie(pluginId, pluginCtx) = GetPluginContext(pluginName);
    CHECK_NOTNULL(pluginCtx, false, "get PluginContext failed!");

    auto cmd = pluginCommandBuilder_->BuildStopSessionCmd(pluginId);
    CHECK_TRUE(cmd != nullptr, false, "StopPluginSession BuildStopSessionCmd FAIL %s", pluginName.c_str());
    if (!pluginServiceImpl_->SendHeartBeat(*pluginCtx->context)) {
        SendErrorMsg(pluginCtx->profilerStateRepeater);
        PROFILER_LOG_ERROR(LOG_CORE, "%s hiprofiler_plugin process is off line!", __func__);
        return false;
    }
    pluginCtx->profilerPluginState.set_state(ProfilerPluginState::LOADED);
    pluginServiceImpl_->PushCommand(*pluginCtx->context, cmd);
    auto sem = GetSemaphoreFactory().Create(0);
    CHECK_NOTNULL(sem, false, "create Semaphore for stop %s FAILED!", pluginName.c_str());

    waitSemphores_[cmd->command_id()] = sem;
    PROFILER_LOG_DEBUG(LOG_CORE, "=== StopPluginSession %s Waiting ... ===", pluginName.c_str());
    int semWaitTime = SEM_WAIT_TIME;
    if (pluginName == "nativehook") {
        semWaitTime = NATIVEHOOK_SEM_WAIT_TIME;
    }
    if (!sem->TimedWait(semWaitTime)) {
        // semaphore timeout
        PROFILER_LOG_DEBUG(LOG_CORE, "=== StopPluginSession Waiting FAIL ===");
        return false;
    }
    PROFILER_LOG_DEBUG(LOG_CORE, "StopPluginSession %s done!", pluginName.c_str());
    return true;
}

bool PluginService::DestroyPluginSession(const std::string& pluginName)
{
    uint32_t pluginId = 0;
    PluginContextPtr pluginCtx = nullptr;
    std::tie(pluginId, pluginCtx) = GetPluginContext(pluginName);
    CHECK_NOTNULL(pluginCtx, false, "get PluginContext failed!");

    auto cmd = pluginCommandBuilder_->BuildDestroySessionCmd(pluginId);
    CHECK_TRUE(cmd != nullptr, false, "DestroyPluginSession BuildDestroySessionCmd FAIL %s", pluginName.c_str());

    if (profilerSessionConfigs_.find(pluginName) != profilerSessionConfigs_.end()) {
        profilerSessionConfigs_.erase(profilerSessionConfigs_.find(pluginName));
    }
    if (std::atomic_load(&pluginCtx->shareMemoryBlock)) {
        ShareMemoryAllocator::GetInstance().ReleaseMemoryBlockLocal(pluginName);
    }

    auto notifier = std::atomic_load(&pluginCtx->eventNotifier);
    if (notifier) {
        eventPoller_->RemoveFileDescriptor(notifier->GetFd());
        std::atomic_store(&pluginCtx->eventNotifier, std::shared_ptr<EventNotifier>());
    }
    CHECK_TRUE(pluginServiceImpl_->SendHeartBeat(*pluginCtx->context), false,
               "%s hiprofiler_plugin process is off line!", __func__);
    pluginCtx->profilerPluginState.set_state(ProfilerPluginState::REGISTERED);
    pluginServiceImpl_->PushCommand(*pluginCtx->context, cmd);
    PROFILER_LOG_INFO(LOG_CORE, "DestroyPluginSession %s done!", pluginName.c_str());
    return true;
}

bool PluginService::RefreshPluginSession(const std::string& pluginName)
{
    uint32_t pluginId = 0;
    PluginContextPtr pluginCtx = nullptr;
    std::tie(pluginId, pluginCtx) = GetPluginContext(pluginName);
    CHECK_NOTNULL(pluginCtx, false, "get PluginContext failed!");

    auto cmd = pluginCommandBuilder_->BuildRefreshSessionCmd(pluginId);
    CHECK_TRUE(cmd != nullptr, false, "RefreshPluginSession BuildRefreshSessionCmd FAIL %s", pluginName.c_str());
    if (!pluginServiceImpl_->SendHeartBeat(*pluginCtx->context)) {
        SendErrorMsg(pluginCtx->profilerStateRepeater);
        PROFILER_LOG_ERROR(LOG_CORE, "%s hiprofiler_plugin process is off line!", __func__);
        return false;
    }
    pluginServiceImpl_->PushCommand(*pluginCtx->context, cmd);
    PROFILER_LOG_INFO(LOG_CORE, "RefreshPluginSession %s done!", pluginName.c_str());
    return true;
}

bool PluginService::RemovePluginSessionCtx(const std::string& pluginName)
{
    PluginContextPtr pluginCtx = GetPluginContext(pluginName).second;
    CHECK_NOTNULL(pluginCtx, false, "get PluginContext failed!");

    if (std::atomic_load(&pluginCtx->shareMemoryBlock)) {
        ShareMemoryAllocator::GetInstance().ReleaseMemoryBlockLocal(pluginName);
        std::atomic_store(&pluginCtx->shareMemoryBlock, std::shared_ptr<ShareMemoryBlock>());
    }

    auto notifier = std::atomic_load(&pluginCtx->eventNotifier);
    if (notifier) {
        eventPoller_->RemoveFileDescriptor(notifier->GetFd());
        std::atomic_store(&pluginCtx->eventNotifier, std::shared_ptr<EventNotifier>());
    }

    pluginCtx->profilerPluginState.set_state(ProfilerPluginState::INITED);
    PROFILER_LOG_INFO(LOG_CORE, "RemovePluginSessionCtx %s done!", pluginName.c_str());
    return true;
}

std::pair<uint32_t, PluginContextPtr> PluginService::GetPluginContext(const std::string& pluginName)
{
    std::unique_lock<std::mutex> lock(mutex_);
    CHECK_TRUE(nameIndex_.count(pluginName) > 0, std::make_pair(0, nullptr),
               "GetPluginContext failed, plugin name `%s` not found!", pluginName.c_str());
    uint32_t id = nameIndex_[pluginName];

    CHECK_TRUE(pluginContext_.count(id) > 0, std::make_pair(id, nullptr), "plugin id %u not found!", id);
    return std::make_pair(id, pluginContext_[id]);
}

PluginContextPtr PluginService::GetPluginContextById(uint32_t id)
{
    std::unique_lock<std::mutex> lock(mutex_);
    CHECK_TRUE(pluginContext_.count(id) > 0, nullptr, "plugin id %u not found!", id);
    return pluginContext_[id];
}

bool PluginService::AddPluginInfo(const PluginInfo& pluginInfo)
{
    std::unique_lock<std::mutex> lock(mutex_);
    if (nameIndex_.find(pluginInfo.name) == nameIndex_.end()) { // add new plugin
        auto pluginCtx = std::make_shared<PluginContext>();
        CHECK_NOTNULL(pluginCtx, false, "create PluginContext failed!");

        ProfilerPluginCapability capability;
        capability.set_path(pluginInfo.path);
        capability.set_name(pluginInfo.name);
        CHECK_TRUE(ProfilerCapabilityManager::GetInstance().AddCapability(capability), false,
                   "AddPluginInfo AddCapability FAIL");

        pluginCtx->name = pluginInfo.name;
        pluginCtx->path = pluginInfo.path;
        pluginCtx->context = pluginInfo.context;
        pluginCtx->config.set_name(pluginInfo.name);
        pluginCtx->config.set_plugin_sha256(pluginInfo.sha256);
        pluginCtx->profilerPluginState.set_name(pluginInfo.name);
        pluginCtx->profilerPluginState.set_state(ProfilerPluginState::REGISTERED);
        pluginCtx->sha256 = pluginInfo.sha256;
        pluginCtx->bufferSizeHint = pluginInfo.bufferSizeHint;
        pluginCtx->isStandaloneFileData = pluginInfo.isStandaloneFileData;
        pluginCtx->outFileName = pluginInfo.outFileName;
        pluginCtx->pluginVersion = pluginInfo.pluginVersion;

        uint32_t pluginId = ++pluginIdCounter_;
        pluginContext_[pluginId] = pluginCtx;
        nameIndex_[pluginInfo.name] = pluginId;
    } else { // update sha256 or bufferSizeHint
        CHECK_TRUE(nameIndex_.count(pluginInfo.name) > 0, false, "plugin name %s not found!", pluginInfo.name.c_str());

        uint32_t pluginId = nameIndex_[pluginInfo.name];
        CHECK_TRUE(pluginContext_.count(pluginId) > 0, false, "plugin id %u not found!", pluginId);
        auto pluginCtx = pluginContext_[pluginId];

        if (pluginInfo.sha256 != "") {
            pluginCtx->sha256 = pluginInfo.sha256;
        }
        if (pluginInfo.bufferSizeHint != 0) {
            pluginCtx->bufferSizeHint = pluginInfo.bufferSizeHint;
        }
        if (pluginInfo.isStandaloneFileData != false) {
            pluginCtx->isStandaloneFileData = pluginInfo.isStandaloneFileData;
        }
        if (pluginInfo.outFileName != "") {
            pluginCtx->outFileName = pluginInfo.outFileName;
        }
        if (pluginInfo.pluginVersion != "") {
            pluginCtx->pluginVersion = pluginInfo.pluginVersion;
        }
    }
    PROFILER_LOG_DEBUG(LOG_CORE, "AddPluginInfo for %s done!", pluginInfo.name.c_str());

    return true;
}

bool PluginService::GetPluginInfo(const std::string& pluginName, PluginInfo& pluginInfo)
{
    uint32_t pluginId = 0;
    PluginContextPtr pluginCtx = nullptr;
    std::tie(pluginId, pluginCtx) = GetPluginContext(pluginName);
    CHECK_TRUE(pluginId, false, "plugin name %s not found!", pluginName.c_str());
    CHECK_TRUE(pluginCtx, false, "plugin id %u not found!", pluginId);

    pluginInfo.id = pluginId;
    pluginInfo.name = pluginCtx->name;
    pluginInfo.path = pluginCtx->path;
    pluginInfo.sha256 = pluginCtx->sha256;
    pluginInfo.bufferSizeHint = pluginCtx->bufferSizeHint;
    return true;
}

bool PluginService::RemovePluginInfo(const PluginInfo& pluginInfo)
{
    uint32_t pluginId = pluginInfo.id;
    PluginContextPtr pluginCtx = GetPluginContextById(pluginId);
    CHECK_NOTNULL(pluginCtx, false, "RemovePluginInfo failed, id %d not found!", pluginId);

    std::string pluginName = pluginCtx->config.name();
    CHECK_TRUE(ProfilerCapabilityManager::GetInstance().RemoveCapability(pluginName), false,
               "RemovePluginInfo RemoveCapability FAIL %d", pluginId);

    auto pluginState = pluginCtx->profilerPluginState.state();
    if (pluginState == ProfilerPluginState::LOADED || pluginState == ProfilerPluginState::IN_SESSION) {
        std::vector<std::string> pluginNames = {pluginName};
        pluginSessionManager_->InvalidatePluginSessions(pluginNames);
        pluginSessionManager_->RemovePluginSessions(pluginNames);
        this->RemovePluginSessionCtx(pluginName);
    }

    std::unique_lock<std::mutex> lock(mutex_);
    nameIndex_.erase(pluginName);
    pluginContext_.erase(pluginId);
    PROFILER_LOG_DEBUG(LOG_CORE, "RemovePluginInfo for %s done!", pluginName.c_str());
    return true;
}

void PluginService::ReadShareMemoryOffline(PluginContext& context)
{
    auto smb = std::atomic_load(&context.shareMemoryBlock);
    auto notifier = std::atomic_load(&context.eventNotifier);
    auto traceWriter = std::atomic_load(&traceWriter_);
    CHECK_NOTNULL(smb, NO_RETVAL, "smb of %s is null!", context.path.c_str());
    CHECK_NOTNULL(traceWriter, NO_RETVAL, "traceWriter_ is null!");
    if (notifier) {
        notifier->Take();
    }

    uint32_t stopTakeDataSize = 0;
    while (true) {
        int retval = 0;
        bool ret = smb->TakeData([&](const int8_t data[], uint32_t size) -> bool {
            CHECK_NOTNULL(data, false, "memory block data is null!");
            retval = traceWriter->Write(data, size);
            CHECK_TRUE(retval != -1, false, "need to splite file");
            CHECK_TRUE(retval > 0, false, "write %d bytes failed!", size);
            return true;
        }, isProtobufSerialize_);

        if (retval == -1) {
            PROFILER_LOG_DEBUG(LOG_CORE, "need to clear share memory block and report the basic data");
            pluginSessionManager_->RefreshPluginSession();
            break;
        }

        dataFlushSize_.fetch_add(static_cast<uint32_t>(retval), std::memory_order_relaxed);
        stopTakeDataSize += static_cast<uint32_t>(retval);
        if (stopTakeDataSize > STOP_BASELINE) {
            break;
        } else if (dataFlushSize_.load(std::memory_order_relaxed) > FLUSH_BASELINE) {
            traceWriter->Flush();
            traceWriter->Finish();
            dataFlushSize_.store(0, std::memory_order_relaxed);
        }

        if (!ret) { // no data to read
            break;
        }
    }
    traceWriter->Flush();
    traceWriter->Finish();
}

void PluginService::ReadShareMemoryOnline(PluginContext& context)
{
    auto smb = std::atomic_load(&context.shareMemoryBlock);
    auto notifier = std::atomic_load(&context.eventNotifier);
    CHECK_NOTNULL(smb, NO_RETVAL, "smb of %s is null!", context.path.c_str());
    if (notifier) {
        notifier->Take();
    }

    while (true) {
        auto pluginData = std::make_shared<ProfilerPluginData>();
        bool ret = smb->TakeData([&](const int8_t data[], uint32_t size) -> bool {
            int retval = pluginData->ParseFromArray(reinterpret_cast<const char*>(data), size);
            CHECK_TRUE(retval, false, "parse %d bytes failed!", size);
            return true;
        }, isProtobufSerialize_);
        if (!ret) {
            break;
        }
        if (!context.profilerDataRepeater->PutPluginData(pluginData)) {
            break;
        }
    }
}

void PluginService::FlushShareMemory(PluginContext& context)
{
    auto smb = std::atomic_load(&context.shareMemoryBlock);
    auto traceWriter = std::atomic_load(&traceWriter_);
    CHECK_NOTNULL(smb, NO_RETVAL, "smb of %s is null!", context.path.c_str());
    CHECK_NOTNULL(traceWriter, NO_RETVAL, "traceWriter_ is null!");

    while (true) {
        bool ret = smb->TakeData([&](const int8_t data[], uint32_t size) -> bool {
            int retval = traceWriter->Write(data, size);
            CHECK_TRUE(retval > 0, false, "write %d bytes failed!", size);
            return true;
        }, isProtobufSerialize_);
        if (!ret) { // no data to read
            break;
        }
    }
    traceWriter->Finish();
}

void PluginService::FlushAllData(const std::string& pluginName)
{
    PROFILER_LOG_INFO(LOG_CORE, "FlushAllData for %s start!", pluginName.c_str());
    auto configIter = profilerSessionConfigs_.find(pluginName);
    if (configIter == profilerSessionConfigs_.end()) {
        PROFILER_LOG_ERROR(LOG_CORE, "profiler session config not set fot plugin name: %s", pluginName.c_str());
        return;
    }
    if (!configIter->second->discard_cache_data()) {
        uint32_t pluginId = 0;
        PluginContextPtr pluginCtx = nullptr;
        std::tie(pluginId, pluginCtx) = GetPluginContext(pluginName);
        CHECK_NOTNULL(pluginCtx, NO_RETVAL, "%s: get PluginContext(%s) failed!", __func__, pluginName.c_str());
        if (configIter->second->session_mode() == ProfilerSessionConfig::OFFLINE) {
            FlushShareMemory(*pluginCtx);
        } else if (configIter->second->session_mode() == ProfilerSessionConfig::ONLINE) {
            ReadShareMemoryOnline(*pluginCtx);
        }
    }
    PROFILER_LOG_INFO(LOG_CORE, "FlushAllData for %s done!", pluginName.c_str());
}

bool PluginService::AppendResult(NotifyResultRequest& request)
{
    pluginCommandBuilder_->GetedCommandResponse(request.command_id());
    auto sem = GetSemaphore(request.command_id());
    if (sem) {
        sem->Post();
    }

    int size = request.result_size();
    PROFILER_LOG_DEBUG(LOG_CORE, "AppendResult size:%d, cmd id:%d", size, request.command_id());
    for (int i = 0; i < size; i++) {
        PluginResult pr = request.result(i);
        ProfilerPluginState status = pr.status();
        uint32_t pluginId = pr.plugin_id();
        if (COMMON::CheckSubscribeVersion(status.version())) {
            PluginContextPtr pluginCtx = GetPluginContextById(pluginId);
            CHECK_NOTNULL(pluginCtx, false, "plugin id %u not found!", pluginId);
            if (pluginCtx->profilerStateRepeater == nullptr) {
                PROFILER_LOG_ERROR(LOG_CORE, "AppendResult profilerStateRepeater==nullptr %s %d",
                                   pr.status().name().c_str(), pluginId);
                return false;
            }
            if (!pluginCtx->profilerStateRepeater->PutPluginData(std::make_shared<ProfilerPluginState>(status))) {
                return false;
            }
        }
        if (pr.data().size() > 0) {
            PROFILER_LOG_DEBUG(LOG_CORE, "AppendResult Size : %zu", pr.data().size());
            PluginContextPtr pluginCtx = GetPluginContextById(pluginId);
            CHECK_NOTNULL(pluginCtx, false, "plugin id %u not found!", pluginId);
            if (pluginCtx->profilerDataRepeater == nullptr) {
                PROFILER_LOG_DEBUG(LOG_CORE, "AppendResult profilerDataRepeater==nullptr %s %d",
                                   pr.status().name().c_str(), pluginId);
                return false;
            }
            auto pluginData = std::make_shared<ProfilerPluginData>();
            pluginData->set_name(pr.status().name());
            pluginData->set_status(0);
            pluginData->set_data(pr.data());
            if (!pluginCtx->profilerDataRepeater->PutPluginData(pluginData)) {
                return false;
            }
        } else if (pr.out_file_name() != "") { // updata plugin outFileName
            std::unique_lock<std::mutex> lock(mutex_);
            CHECK_TRUE(pluginContext_.count(pluginId) > 0, false, "plugin id %u not found!", pluginId);
            pluginContext_[pluginId]->outFileName = pr.out_file_name();
        } else {
            PROFILER_LOG_DEBUG(LOG_CORE, "Flush?Data From ShareMemory?");
        }
    }
    return true;
}

std::vector<ProfilerPluginState> PluginService::GetPluginStatus()
{
    std::vector<ProfilerPluginState> status;
    std::unique_lock<std::mutex> lock(mutex_);
    for (auto& entry : pluginContext_) {
        status.push_back(entry.second->profilerPluginState);
    }
    return status;
}

uint32_t PluginService::GetPluginIdByName(std::string name)
{
    std::unique_lock<std::mutex> lock(mutex_);
    if (nameIndex_.find(name) == nameIndex_.end()) {
        return 0;
    }
    return nameIndex_[name];
}

void PluginService::SendErrorMsg(std::shared_ptr<ProfilerDataRepeater<ProfilerPluginState>> stateRepeater)
{
    if (stateRepeater == nullptr) {
        return;
    }
    ProfilerPluginState pluginState;
    pluginState.set_version(COMMON::STATE_VERSION);
    pluginState.set_event_detail("send heartbeat failed, cannot connect to hiprofiler_plugins process");
    pluginState.set_event(ProfilerPluginState::RUNNING_ERR);
    CHECK_NOTNULL(stateRepeater, NO_RETVAL, "stateRepeater is null, cannot push event");
    stateRepeater->PutPluginData(std::make_shared<ProfilerPluginState>(pluginState));
}

void PluginService::SetTraceWriter(const TraceFileWriterPtr& traceWriter)
{
    std::atomic_store(&traceWriter_, traceWriter);
}