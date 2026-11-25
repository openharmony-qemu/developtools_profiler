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

#ifndef CACHE_FILE_WRITER_H
#define CACHE_FILE_WRITER_H

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include "hook_common.h"
#include "nocopyable.h"

// Callback type for file event in filecache mode
using FileEventCallback = std::function<bool(uint16_t fileIndex, uint16_t eventType, int fd)>;

class CacheFileWriter {
public:
    explicit CacheFileWriter(uint32_t cacheMemorySize);
    ~CacheFileWriter();

    void Prepare(FileEventCallback callback);
    bool AddCacheFile(uint16_t fileIndex, int fd);
    void EnterStopMode();
    bool Write(const void* data, size_t size);
    bool WriteWithPayload(const void* data, size_t size, const void* payload, size_t payloadSize);
    bool WriteWithExtraData(const void* data, size_t size, const void* payload, size_t payloadSize,
        const void* firstExtra, size_t firstExtraSize, const void* secondExtra, size_t secondExtraSize);
    bool Flush();
    void SetCacheFileWriterEnd();
    void UpdateBackpressureState(const BackpressureStateMsg& state);

private:
    bool EnsureWritableCacheFile();
    bool FlushEndedCacheFile();
    bool NotifyStopEvent();
    bool ReturnCurrentCacheFile();
    bool SwitchToNextCacheFile();
    bool WaitForNextCacheFile();
    bool MapFileToMemory(int fd);
    void UnmapMemory();
    void UpdateDataSizeHeader();
    bool WriteToMemoryCache(const void* data, size_t size);
    bool PrepareRecordWrite(uint32_t totalSize, size_t incomingSize, uint32_t& outOff);
    bool FlushMemoryCacheToFile();
    void FlushThreadLoop();
    void DoFlushAndRotate();
    void StopFlushThread();
    bool NotifyFileEvent(uint16_t fileIndex, uint16_t eventType, int fd);
    void CloseCacheFile(int& fd);
    void ApplyBackpressureDelay();
    void AdaptiveWait(uint32_t delayNs);
    bool ShouldApplyBackpressure();
    void LogRecordDrop();
    bool RequestRotation();
    bool WaitForDrain();
    bool WaitForWritersIdle();
    void ReleaseActiveWriter();
    bool IsRecordWriteStopped() const;
    bool WaitIfDraining();
    bool EnsureRecordFileMapped();
    bool TryReserveRecord(uint32_t cur, size_t incomingSize, uint32_t& outOff);

private:
    // Protects file descriptors and switching, not record writes or IPC callbacks.
    std::mutex fileMutex_;
    std::mutex rotationMutex_;
    std::mutex cvMutex_;
    std::condition_variable flushCv_;
    std::condition_variable bufferReadyCv_;
    std::condition_variable writersIdleCv_;
    std::thread flushThread_;
    FileEventCallback fileEventCallback_ = nullptr;
    uint8_t* mmapAddr_ = nullptr;
    uint32_t mmapSize_ = 0;
    // Writers reserve disjoint slots by advancing this cursor with CAS.
    std::atomic<uint32_t> reserved_{DATA_SIZE_HEADER_LEN};
    std::atomic<uint32_t> fileRecordCount_{0};
    // Flush waits for active writers to reach zero before unmapping.
    std::atomic<int> activeWriters_{0};
    // New writers wait while the flush thread drains and rotates.
    std::atomic<bool> draining_{false};
    std::array<int, FILE_CACHE_FD_COUNT> pendingFileFds_ {{-1, -1, -1}};
    int currentFileFd_ = -1;
    uint16_t currentFileIndex_ = INVALID_CACHE_FILE_INDEX;
    uint16_t nextFileIndex_ = 0;
    std::atomic<bool> initialized_ = false;
    std::atomic<bool> isCacheFileEnded_ = false;
    std::atomic<bool> stopModeEnabled_ = false;
    std::atomic<bool> flushExitRequested_ = false;
    std::atomic<bool> bufferFull_ = false;
    std::atomic<uint64_t> droppedRecordCount_{0};
    std::mutex stopEventMutex_;
    std::atomic<bool> stopEventSent_ = false; // Set only after STOP is sent successfully.

    std::atomic<uint64_t> delayCount_{0};
    std::atomic<uint32_t> currentBackpressureDelay_{0};

    DISALLOW_COPY_AND_MOVE(CacheFileWriter);
};

#endif // CACHE_FILE_WRITER_H
