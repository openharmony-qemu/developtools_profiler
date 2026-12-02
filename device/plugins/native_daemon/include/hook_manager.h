/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2021. All rights reserved.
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

#ifndef HOOK_MANAGER_H
#define HOOK_MANAGER_H

#include <atomic>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include "hook_record_factory.h"
#include "hook_record.h"
#include "buffer_writer.h"
#include "manager_interface.h"
#include "epoll_event_poller.h"
#include "share_memory_allocator.h"
#include "event_notifier.h"
#include "i_semaphore.h"
#include "mem_config.h"
#include "native_hook_config.pb.h"
#include "native_hook_result.pb.h"
#include "virtual_runtime.h"
#include "stack_data_repeater.h"
#include "stack_preprocess.h"
#include "native_memory_profiler_sa_config.h"
#include "writer_adapter.h"
#include "hook_container_protocol.h"
#include "app_mgr_interface.h"
#include "app_mgr_proxy.h"
#include "iservice_registry.h"
#include "system_ability_definition.h"

#define EXPORT_API __attribute__((visibility("default")))
using BatchNativeHookDataPtr = STD_PTR(shared, BatchNativeHookData);
class ProfilerPluginConfig;
class PluginResult;
class CommandPoller;

struct HookContext {
    int type;
    pid_t pid;
    pid_t tid;
    void* addr;
    uint32_t mallocSize;
};

struct NmdParam {
    uint32_t fd = 0;
    uint32_t type = -1;
};

struct GwpHeader {
    size_t max_slots;
    size_t sampled_rate;
};

struct GwpAllocationData {
    uintptr_t addr;
    size_t size;
    uint64_t alive_time;
    uintptr_t stack[1];
};

namespace OHOS::Developtools::NativeDaemon {
class HookService;
class EXPORT_API HookManager : public ManagerInterface, public std::enable_shared_from_this<HookManager> {
public:
    struct HookManagerCtx {
        HookManagerCtx(int32_t pid) : pid(pid) {}
        HookManagerCtx(const std::string& name) : processName(name) {}
        ~HookManagerCtx() {}
        int32_t pid = -1;
        std::string processName;
        std::vector<std::shared_ptr<ShareMemoryBlock>> shareMemoryBlockList;
        std::shared_ptr<ShareMemoryBlock> uniqueTableBlock;
        std::vector<std::shared_ptr<EventNotifier>> eventNotifierList;
        std::vector<std::shared_ptr<EpollEventPoller>> eventPollerList;
        std::vector<std::string> smbNames;
        std::shared_ptr<StackDataRepeater> stackData = nullptr;
        std::shared_ptr<StackPreprocess> stackPreprocess = nullptr;
        bool isRecordAccurately = false;
        bool isContainer = false;
        std::mutex fdQueueMtx;
        std::deque<int> cachedFileFdQueue;
        std::shared_ptr<EventNotifier> readyFileNotifier;
        std::shared_ptr<EpollEventPoller> readyFilePoller;
        std::atomic_bool cacheFileParsing = false;
        std::atomic_bool cacheFileStopReceived = false;
        std::atomic_bool cacheFileStopRequested = false;
        std::atomic_bool cacheFileClientDisconnected = false;
        std::mutex activeCacheFdMtx;
        int currentActiveCacheFd = -1;
        uint16_t currentActiveFileIndex = 0;
        std::map<uint16_t, int> pendingCacheFds;
        void FlushStackArray();
        int GetFdQueueFront();
        size_t GetFdQueueSize();
        void PushBackFdQueue(int fd);
        void PopFrontFdQueue();
        void PopBackFdQueue();
        void SetCurrentActiveCacheFd(uint16_t fileIndex, int fd);
        void AddPendingCacheFd(uint16_t fileIndex, int fd);
        void RotateActiveCacheFd(uint16_t returnedFileIndex, int newFd);
        void CloseAllCacheFds();
        void ProcessPendingCacheFdOnDisconnect();

        std::atomic<uint32_t> queueDepth_{0};
        std::atomic<uint32_t> recommendedDelayNs_{0};
        std::atomic<uint64_t> lastStateBroadcastTime_{0};
        BackpressureStateMsg CalculateBackpressureState();

        bool shouldSkipGlobalFreed_ = false;
        std::unordered_map<void*, struct timespec> validLiveData_;
        std::unordered_map<void*, struct timespec> orphanFreeWhitelist_;
        size_t totalRecord_{0};
        size_t skipRecord_{0};
    };
    EXPORT_API HookManager();
    ~HookManager();
    EXPORT_API bool RegisterAgentPlugin(const std::string& pluginPath);
    bool UnregisterAgentPlugin(const std::string& pluginPath);

    bool LoadPlugin(const std::string& pluginPath) override;
    bool UnloadPlugin(const std::string& pluginPath) override;
    bool UnloadPlugin(const uint32_t pluginId) override;

    // CommandPoller will call the following four interfaces after receiving the command
    bool CreatePluginSession(const std::vector<ProfilerPluginConfig>& config) override;
    bool DestroyPluginSession(const std::vector<uint32_t>& pluginIds) override;
    void WriteFileEndMarker();
    void CloseResource();
    bool StartPluginSession(const std::vector<uint32_t>& pluginIds,
                            const std::vector<ProfilerPluginConfig>& config, PluginResult& result) override;
    bool StopPluginSession(const std::vector<uint32_t>& pluginIds) override;
    bool ReportPluginBasicData(const std::vector<uint32_t>& pluginIds) override;

    bool CreateWriter(std::string pluginName, uint32_t bufferSize, int smbFd, int eventFd,
                        bool isProtobufSerialize = true) override;
    bool ResetWriter(uint32_t pluginId) override;
    void SetCommandPoller(const std::shared_ptr<CommandPoller>& p) override;
    void ResetStartupParam(pid_t pid = -1);
    void SethookStandalone(bool);
    bool SetLocalHandle(const char *value);
    std::string GetArktsDiagPath(const int8_t *buf, const uint32_t size);
    bool HandleHookContext(const std::shared_ptr<HookManagerCtx>& ctx);
    void StartPluginSession(std::unordered_map<pid_t, std::pair<uid_t, gid_t>>* pidInfo = nullptr);
    void ReadShareMemory(const std::shared_ptr<HookManagerCtx>& hookCtx, int sharedMemoryIndex);
    void RefreshValidLiveDataFromFile(const std::shared_ptr<HookManagerCtx>& hookCtx, int fd);
    void ScanFileForLiveData(const std::shared_ptr<HookManagerCtx>& hookCtx, CacheFileReadContext& ctx);
    bool ProcessFileChunk(const std::shared_ptr<HookManagerCtx>& hookCtx, CacheFileReadContext& ctx);
    uint32_t HandleRemainData(uint8_t* buffer, uint32_t totalAvail, uint32_t offset,
                              int fd, uint64_t& readfileSize);
    bool RefreshValidLiveDataFromBuffer(const std::shared_ptr<HookManagerCtx>& hookCtx, uint8_t* buffer,
                                        uint32_t totalAvail, uint32_t& offset, uint64_t& fileSize, bool isCrashFile);
    void ReadFromCacheFile(const std::shared_ptr<HookManagerCtx>& hookCtx, int fd);
    bool ParseCacheFileLoop(const std::shared_ptr<HookManagerCtx>& hookCtx, CacheFileReadContext& ctx);
    bool HandleParsedRemainder(CacheFileReadContext& ctx, uint32_t totalAvail, uint32_t offset);
    bool HandleCachedFileFdByPid(pid_t pid, int fd, uint32_t fileIndex);
    bool HandleCacheFileStopByPid(pid_t pid);
    bool HandleClientDisconnectedByPid(pid_t pid);
    void RequestCacheFileStop(pid_t pid);
    bool IsCacheFileStopRequested(pid_t pid);
    bool PrepareFileCacheContext(int32_t pid, const std::string& name);
    int CreateFileCacheFd();
    void SaveInitialCacheFds(pid_t pid, uint16_t fileIndex, int fd);
    void RotateCacheFdOnReturn(pid_t pid, uint16_t returnedFileIndex, int fd);
    bool CheckHookPid(int32_t pid);
    bool CheckHookProcName(const std::string& procName);
    void SetHookConfig(const NativeHookConfig& hookConfig);
    void SetHookConfig(const std::shared_ptr<NativeMemoryProfilerSaConfig>& config);
    void SetHookConfigExt(const std::shared_ptr<NativeMemoryProfilerSaConfig>& config);
    void SetSimplifiedMemConfig(const std::shared_ptr<SimplifiedMemConfig>& config);
    void GetSimplifiedMemConfig(std::shared_ptr<SimplifiedMemConfig>& config);
    int32_t CreatePluginSession();
    void RegisterWriter(const std::shared_ptr<Writer> writer);
    void RegisterFdForSa(uint32_t saFd);
    void WriteHookConfig();
    void DumpNmdInfo(const char* nmdResult);
    void DumpGwpAsanInfo(uint8_t* data, size_t dataLen);
    void SetHookpidAndNSpid(int32_t pid);
    int32_t GetHookpidByNSpid(int32_t nspid);
    std::string GetCmdArgs(const NativeHookConfig& traceConfig);
    std::vector<int> GetFds(int32_t pid, const std::string& name, int sharedMemCount);
    // Returns a borrowed FD, or -1 if no matching async stack context exists.
    int GetAsyncStackFd(int32_t pid, const std::string& name) const;
    inline void SetSaServiceConfig(bool saFlag, bool isProtobufSerialize)
    {
        isSaService_ = saFlag;
        isProtobufSerialize_ = isProtobufSerialize;
    }
    void GetClientConfig(ClientConfig& clientConfig);
    void GetClientConfigExt(ClientConfig& clientConfig);
    void GetContainerClientConfig(Container::ClientConfig& containerClientConfig);
    bool GetNoDataQueueFlag()
    {
        return noDataQueue_;
    }
    void SetPid(int pid)
    {
        pid_ = pid;
    }
    int GetPid()
    {
        return pid_;
    }

    NativeHookConfig GetHookConfig()
    {
        return hookConfig_;
    }

    void SetMemLeakFormat(uint32_t memLeakFormat)
    {
        memLeakFormat_ = static_cast<MemLeakFormat>(memLeakFormat);
    }

    void SetSaMode(bool saMode)
    {
        saMode_ = saMode;
    }
    void SetNmdInfo(std::pair<uint32_t, uint32_t>);
    std::string GetSimplifiedNmdResult(uint32_t waitMs);
    void SetGwpFd(uint32_t fd);
    void SetMemLeakFd(int fd);
    int CreateMemLeakFile();
    bool HandleMemLeakDone();
    void CleanOldSnapshotFiles();
    void WaitMemLeakDoneIfNeeded();
    void FlushRawStackArray(const std::shared_ptr<HookManagerCtx>& hookCtx,
                            std::shared_ptr<HookRecord>& hookRecord);
    bool StartInHookSimpNmdDump(std::function<bool(int)> postProcessor);
    std::string GetInHookSimpNmdResult(uint32_t waitMs);
    bool HandleInHookSimpNmdDone();

private:
    int pid_ = -1; // for SA mode
    bool printMallocNmd_ = false;
    unsigned long long traceMask_ = 0;
    bool saMode_ = false;
    void DumpMemLeakInfo();
    bool CheckProcess();
    unsigned long long ConvertTagToMask() const;
    int SetStartupParam();
    bool CheckProcessName();
    void CheckHapEncryped();
    void UpdateAsyncFlagConfig();
    uint64_t MergeAsyncFlagMaskFromEnum(uint64_t baseMask);
    void SetHookData(HookContext& hookContext, struct timespec ts,
        std::vector<OHOS::Developtools::NativeDaemon::CallFrame>& callFrames,
        BatchNativeHookDataPtr& batchNativeHookData);
    void CreateWriter();
    void CollectGwpAsanFrames(std::unordered_map<uintptr_t, DfxFrame>& frameMap, uint8_t* allocDataPtr,
                              size_t size, size_t allocDataSize);
    void FormatGwpAsanOutput(std::stringstream& ss, const struct GwpHeader* header, uint8_t* allocDataPtr,
                             size_t size, size_t allocDataSize,
                             const std::unordered_map<uintptr_t, DfxFrame>& frameMap);
    void FormatGwpAsanCallstack(std::stringstream& ss, const struct GwpAllocationData* allocData,
                                const std::unordered_map<uintptr_t, DfxFrame>& frameMap);
    void UpdateFileCacheModeConfig();
    bool HandleFileCacheHookContext(const std::shared_ptr<HookManagerCtx>& ctx);
    bool HandleSharedMemoryHookContext(const std::shared_ptr<HookManagerCtx>& ctx, int sharedMemCount);
    std::shared_ptr<HookManagerCtx> FindHookContext(int32_t pid, const std::string& name);
    void HandleReadyCacheFile(const std::shared_ptr<HookManagerCtx>& ctx);
    void WaitFinalSnapshotIfNeeded(const std::shared_ptr<HookManagerCtx>& item);
    void StopSignalProcess(pid_t pid);
    bool SendStopCommandIfConnected(pid_t pid);
    void PrepareImmediateStop(const std::shared_ptr<HookManagerCtx>& item);
    void FinalizeSharedMemoryTermination(const std::shared_ptr<HookManagerCtx>& item);
    bool DrainPendingSharedMemory(const std::shared_ptr<HookManagerCtx>& item);
    void StopSharedMemoryPollers(const std::shared_ptr<HookManagerCtx>& item);
    void StopFileCacheProcess(const std::shared_ptr<HookManagerCtx>& item);
    void StopTargetProcess(const std::shared_ptr<HookManagerCtx>& item);
    bool FinalizeCacheFileStop(const std::shared_ptr<HookManagerCtx>& item);
    void FinishFileCacheStopIfDrained(const std::shared_ptr<HookManagerCtx>& item);
    void HandleInvalidPidStop(const std::shared_ptr<HookManagerCtx>& item);
    bool FinalizeStoppedContext(const std::shared_ptr<HookManagerCtx>& item);
    void CleanupHookServiceContext(pid_t pid);
    void CreateNoQueueDataHandler(const std::shared_ptr<HookManagerCtx>& ctx, int sharedMemCount);
    bool CreateQueueDataHandler(const std::shared_ptr<HookManagerCtx>& ctx, int sharedMemCount);
    bool TakeDataHandler(const std::shared_ptr<HookManagerCtx>& hookCtx, std::shared_ptr<HookRecord>& hookRecord,
        std::shared_ptr<RawStack>& rawStack, const int8_t *data, uint32_t size);
    bool ProcessRawStackByType(const std::shared_ptr<HookManagerCtx>& hookCtx, std::shared_ptr<HookRecord>& hookRecord,
        std::shared_ptr<RawStack>& rawStack);
    bool DrainSharedMemoryBlock(const std::shared_ptr<HookManagerCtx>& hookCtx, int sharedMemoryIndex,
        bool takeNotifier);
    void FlushPendingRawStackArray(const std::shared_ptr<HookManagerCtx>& hookCtx);
    bool ParseRecordsFromBuffer(const std::shared_ptr<HookManagerCtx>& hookCtx, uint8_t* buffer,
        uint32_t totalAvail, uint32_t& offset, uint64_t& readfileSize, bool isCrashFile);
    bool ShouldSkipGlobalFreedRecord(const std::shared_ptr<HookManagerCtx>& ctx,
                                     const int8_t* data, uint32_t size) const;
    std::string GetMemLeakFileName(MemLeakFormat format);
    void UpdateFreezeExcludedPid(bool isAdd, int32_t targetPid, int32_t profilerPid);
    bool CloseMemLeakTempFile();
    void SendStartHookSignal(const std::shared_ptr<HookManagerCtx>& item);
    void SetContainerSceneFlag();
    void SendBackpressureState(pid_t pid, const BackpressureStateMsg& state);
    void HandleBackpressure(const std::shared_ptr<HookManagerCtx>& ctx);
    uint32_t CalculateRecommendedDelay(uint32_t queueDepth);
    int CreateInHookSimpNmdFd();

    const BackpressureConfig bpConfig_ = BackpressureConfig();
    std::shared_ptr<HookService> hookService_;
    std::shared_ptr<HookService> containerHookService_ {nullptr};
    std::shared_ptr<CommandPoller> commandPoller_;
    int agentIndex_ = -1;
    std::string agentPluginName_;
    NativeHookConfig hookConfig_;
    std::unique_ptr<uint8_t[]> buffer_;
    bool isHookStandalone_ {false};
    FILE* fpHookData_ {nullptr};
    std::vector<std::shared_ptr<HookManagerCtx>> hookCtx_;
    bool isSaService_{false};
    bool noDataQueue_{false};
    std::shared_ptr<WriterAdapter> writerAdapter_{nullptr};
    bool isProtobufSerialize_{true};
    bool isContainerScene_{false};
    std::shared_ptr<Writer> writer_{nullptr};
    constexpr static uint32_t MAX_BUFFER_SIZE = 100 * 1024 * 1024;
    uint64_t shareMemorySize_{MAX_BUFFER_SIZE};
    uint64_t asyncFlagMask_{0};
    NmdParam nmdParamInfo_;
    uint32_t largestSize_ = 0;
    uint32_t secondLargestSize_ = 0;
    uint32_t maxGrowthSize_ = 0;
    int32_t maxProcessCount_ = 10000;
    uint32_t saFd_ = 0;
    std::shared_ptr<HookRecordFactory> factory_{nullptr};
    std::shared_ptr<HookRecordFactory> containerFactory_{nullptr};
    std::map<int32_t, int32_t> nspidMap_;
    std::mutex nspidMapMtx_;
    void SetHookInfo(int32_t pid, uid_t uid, gid_t gid);
    uint32_t gwpAsanHoldTime_ = 0;
    uint32_t gwpAsanMaxEntries_ = 0;
    uint32_t gwpAsanMaxStackDepth_ = 0;
    bool anonMmapOnly_ = false;
    uint32_t gwpFd_ = 0;
    MemLeakFormat memLeakFormat_ = MemLeakFormat::TYPE_DISABLE;
    int memLeakFd_ = -1;
    int tempMemLeakFd_ = -1;
    uint32_t memLeakLimit_ = 0;
    std::string memLeakFileName_;
    std::string fileCacheDir_ = "/data/log/hiprofiler/";
    std::atomic_bool memLeakDumpDone_ {true};
    std::string simplifiedNmd_;
    SemaphorePtr nmdSemaphore_{nullptr};
    std::atomic_bool inHookSimpNmdStarted_{false};
    int inHookSimpNmdFd_{-1};
    SemaphorePtr inHookSimpNmdSem_{nullptr};
};
}
#endif // AGENT_MANAGER_H
