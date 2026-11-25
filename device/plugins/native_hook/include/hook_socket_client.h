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

#ifndef HOOK_SOCKET_CLIENT
#define HOOK_SOCKET_CLIENT

#include "hook_common.h"
#include "service_base.h"
#include "stack_writer.h"

#include <atomic>
#include <mutex>
#include <utility>
#include <vector>

class UnixSocketClient;
class Sampling;

extern std::atomic<bool> g_disableHook;

class HookSocketClient : public ServiceBase {
public:
    HookSocketClient(int pid, ClientConfig* config,
                    std::vector<std::pair<uint64_t, uint64_t>>* targetLibRange = nullptr,
                    std::atomic<int>* memCount = nullptr, void (*disableHookCallback)() = nullptr);
    ~HookSocketClient();
    bool Connect(const std::string addrname);
    bool ProtocolProc(SocketContext &context, uint32_t pnum, const int8_t *buf, const uint32_t size) override;
    std::vector<int> GetSmbFds()
    {
        return smbFds_;
    }
    std::vector<int>  GetEventFds()
    {
        return eventFds_;
    }
    void Flush();
    bool SendStack(const void* data, size_t size);
    virtual bool SendStackWithPayload(const void* data, size_t size, const void* payload,
            size_t payloadSize, int smbIndex = 0);
    bool SendStackWithExtraData(const void* data, size_t size, const void* payload, size_t payloadSize,
        ExtraDataInfo& extraDataInfo, int smbIndex = 0);
    bool SendRawData(const void* data, size_t size, int smbIndex = 0);
    void DisableHook();
    bool PeerIsConnected();
    bool SendNmdInfo();
    bool SendSimplifiedNmdInfo();
#if defined(target_cpu_arm64)
    bool SendGwpAsanInfo();
#endif
    bool SendEndMsg();
    bool GetConnectState();
    int GetNmdType()
    {
        return nmdType_;
    }

private:
    void HandleFileCacheMode(SocketContext &context);
    bool SendCacheFileEvent(uint16_t fileIndex, uint16_t eventType, int fd);
    bool HandleFileCacheMsg(SocketContext &context, const HookCacheFileMsg& cacheFileMsg);
    bool HandleBackpressureState(SocketContext &context, const int8_t *buf, uint32_t size);
    bool HandleSimplifiedMemConfigChanged(SocketContext &context, const int8_t *buf, uint32_t size);
    bool HandleSimplifiedNmdDumpRequest(SocketContext &context);
    bool HandleControlCommand(uint32_t cmd);
    bool ApplyClientConfig(SocketContext &context, const ClientConfig& clientConfig);
    void HandleSharedMemoryMode(SocketContext &context);
    void LogReceivedConfig();
    void PrepareWriters(SocketContext &context);
    void ReceiveMemLeakFd(SocketContext &context);
    void HandleCommonConfig();
    void SendOptionalReports();
    bool ParseTargetMapsIfNeeded();
    bool GetAndSendMemLeakInfo();
    bool WriteMemLeakInfo(const std::string& data);
    bool SendMemLeakDone();
    void SetAsyncStack();
    bool WriteDataToFd(int fd, const uint8_t *data, size_t size, bool needFlush = true);

private:
    std::shared_ptr<UnixSocketClient> unixSocketClient_;
    std::vector<int> smbFds_;
    std::vector<int> eventFds_;
    int memLeakRecvFd_ = -1;
    int pid_;
    int nmdType_ = -1;
    ClientConfig *config_ = nullptr;
    Sampling *sampler_ = nullptr;
    std::vector<std::pair<uint64_t, uint64_t>>* targetLibRange_ = nullptr;
    std::atomic<int>* sharedMemCount_ = nullptr;
    std::vector<std::shared_ptr<StackWriter>> stackWriterList_;
    void (*disableHookCallback_)(){nullptr};
    uint32_t largestSize_ = 0;
    uint32_t secondLargestSize_ = 0;
    uint32_t maxGrowthSize_ = 0;
    uint32_t sampleInterval_ = 0;
    std::atomic<bool> connectState_ = false;
    std::atomic<bool> stopRequested_ = false;
    std::mutex sendMutex_;
    uint16_t readyHeaderFileIndex_ = INVALID_CACHE_FILE_INDEX;
    uint64_t asyncFlagBackup_ = 0;
    bool asyncFlagConfigured_ = false;

    void RestoreAsyncStackType();
};

#endif // HOOK_SOCKET_CLIENT
