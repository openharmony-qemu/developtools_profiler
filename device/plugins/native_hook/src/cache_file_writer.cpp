/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2026. All rights reserved.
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

#include "cache_file_writer.h"

#include <chrono>
#include <fcntl.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include "securec.h"
#include "logging.h"

namespace {
constexpr auto WAIT_NEXT_CACHE_FILE_INTERVAL = std::chrono::milliseconds(5);
constexpr auto WAIT_NEXT_CACHE_FILE_TIMEOUT = std::chrono::seconds(3);
constexpr int MAX_ROTATION_ATTEMPTS = 2;
// Bound the drain wait to avoid a stuck flush.
constexpr auto WAIT_WRITERS_IDLE_TIMEOUT = std::chrono::seconds(3);
constexpr auto WAIT_ROTATION_TIMEOUT = WAIT_WRITERS_IDLE_TIMEOUT + WAIT_NEXT_CACHE_FILE_TIMEOUT;
constexpr uint64_t RECORD_DROP_LOG_INTERVAL = 100;
// Uses the cached tid to identify flush-thread re-entry without allocating TLS memory.
std::atomic<pid_t> g_flushRotateTid{0};
}

using namespace OHOS::Developtools::NativeDaemon;

// aligns with daemon GetRecordHead limit, a record larger than this is rejected by daemon parsing
constexpr uint64_t MAX_SINGLE_RECORD_SIZE = DEFAULT_FILE_CACHE_MEMORY_SIZE * MB_TO_BYTES;

CacheFileWriter::CacheFileWriter(uint32_t cacheMemorySize)
{
    (void)cacheMemorySize;
}

CacheFileWriter::~CacheFileWriter()
{
    StopFlushThread();
    if (!isCacheFileEnded_ && reserved_.load(std::memory_order_acquire) > DATA_SIZE_HEADER_LEN) {
        SetCacheFileWriterEnd();
    } else {
        Flush();
    }
    CloseCacheFile(currentFileFd_);
    for (auto& fd : pendingFileFds_) {
        CloseCacheFile(fd);
    }
    UnmapMemory();
}

void CacheFileWriter::Prepare(FileEventCallback callback)
{
    {
        std::lock_guard<std::mutex> lock(fileMutex_);
        fileEventCallback_ = std::move(callback);
        initialized_ = true;
    }
    if (!flushThread_.joinable()) {
        flushThread_ = std::thread(&CacheFileWriter::FlushThreadLoop, this);
    }
}

void CacheFileWriter::EnterStopMode()
{
    {
        std::lock_guard<std::mutex> cvlk(cvMutex_);
        stopModeEnabled_.store(true, std::memory_order_release);
        bufferReadyCv_.notify_all();
    }
    {
        std::lock_guard<std::mutex> cvlk(cvMutex_);
        flushCv_.notify_one();
    }
}

void CacheFileWriter::StopFlushThread()
{
    if (!flushThread_.joinable()) {
        return;
    }
    stopModeEnabled_.store(true, std::memory_order_release);
    flushExitRequested_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> cvlk(cvMutex_);
        bufferFull_.store(false, std::memory_order_release);
        flushCv_.notify_one();
    }
    bufferReadyCv_.notify_all();
    flushThread_.join();
}

bool CacheFileWriter::AddCacheFile(uint16_t fileIndex, int fd)
{
    if (fd < 0 || fileIndex >= FILE_CACHE_FD_COUNT) {
        return false;
    }
    std::lock_guard<std::mutex> lock(fileMutex_);
    if (pendingFileFds_[fileIndex] >= 0 || currentFileIndex_ == fileIndex) {
        return false;
    }
    pendingFileFds_[fileIndex] = fd;
    return true;
}

// Request file rotation and wait without holding fileMutex_.
bool CacheFileWriter::RequestRotation()
{
    bufferFull_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> cvlk(cvMutex_);
        flushCv_.notify_one();
    }
    std::unique_lock<std::mutex> lk(cvMutex_);
    return bufferReadyCv_.wait_for(lk, WAIT_ROTATION_TIMEOUT, [this] {
        return !bufferFull_.load(std::memory_order_acquire) ||
               isCacheFileEnded_.load(std::memory_order_acquire);
    });
}

// Wait for an in-progress rotation without blocking indefinitely.
bool CacheFileWriter::WaitForDrain()
{
    std::unique_lock<std::mutex> lk(cvMutex_);
    return bufferReadyCv_.wait_for(lk, WAIT_ROTATION_TIMEOUT, [this] {
        return !draining_.load(std::memory_order_acquire) ||
               isCacheFileEnded_.load(std::memory_order_acquire);
    });
}

// Wait without spinning until active writers finish copying.
bool CacheFileWriter::WaitForWritersIdle()
{
    std::unique_lock<std::mutex> lk(cvMutex_);
    bool idle = writersIdleCv_.wait_for(lk, WAIT_WRITERS_IDLE_TIMEOUT, [this] {
        return activeWriters_.load(std::memory_order_acquire) == 0;
    });
    return idle && activeWriters_.load(std::memory_order_acquire) == 0;
}

// Wake all waiters when the last writer finishes.
void CacheFileWriter::ReleaseActiveWriter()
{
    if (activeWriters_.fetch_sub(1, std::memory_order_release) == 1) {
        // Rotation and session-end paths may both be waiting.
        writersIdleCv_.notify_all();
    }
}

void CacheFileWriter::LogRecordDrop()
{
    uint64_t dropped = droppedRecordCount_.fetch_add(1, std::memory_order_relaxed) + 1;
    if (dropped == 1 || dropped % RECORD_DROP_LOG_INTERVAL == 0) {
        HILOG_BASE_WARN(LOG_CORE, "Cache file rotation failed, dropped records: %{public}llu",
            static_cast<unsigned long long>(dropped));
    }
}

bool CacheFileWriter::IsRecordWriteStopped() const
{
    return isCacheFileEnded_.load(std::memory_order_acquire);
}

bool CacheFileWriter::WaitIfDraining()
{
    if (!draining_.load(std::memory_order_acquire)) {
        return true;
    }
    if (g_flushRotateTid.load(std::memory_order_acquire) == gettid()) {
        return false;
    }
    return WaitForDrain();
}

bool CacheFileWriter::EnsureRecordFileMapped()
{
    if (mmapAddr_ != nullptr) {
        return true;
    }
    std::lock_guard<std::mutex> lock(fileMutex_);
    // A mapped file or a pending fd handoff must be completed by the rotation path first.
    if (mmapAddr_ != nullptr || currentFileFd_ >= 0) {
        return true;
    }
    return SwitchToNextCacheFile();
}

bool CacheFileWriter::TryReserveRecord(uint32_t cur, size_t incomingSize, uint32_t& outOff)
{
    std::lock_guard<std::mutex> stateLock(cvMutex_);
    if (IsRecordWriteStopped() || draining_.load(std::memory_order_acquire) || mmapAddr_ == nullptr) {
        return false;
    }
    activeWriters_.fetch_add(1, std::memory_order_acq_rel);
    if (reserved_.compare_exchange_strong(cur, cur + incomingSize,
        std::memory_order_acq_rel, std::memory_order_acquire)) {
        outOff = cur;
        return true;
    }
    ReleaseActiveWriter();
    return false;
}

// Reserve a contiguous slot; the caller releases the active writer after copying.
bool CacheFileWriter::PrepareRecordWrite(uint32_t totalSize, size_t incomingSize, uint32_t& outOff)
{
    if (!stopModeEnabled_.load(std::memory_order_acquire) && ShouldApplyBackpressure()) {
        ApplyBackpressureDelay();
    }
    if (totalSize == 0) {
        return false;
    }
    int rotations = 0;
    while (rotations <= MAX_ROTATION_ATTEMPTS) {
        if (IsRecordWriteStopped()) {
            return false;
        }
        if (!WaitIfDraining() || !EnsureRecordFileMapped()) {
            LogRecordDrop();
            return false;
        }
        uint32_t cur = reserved_.load(std::memory_order_acquire);
        if (cur + incomingSize > mmapSize_) {
            if (rotations == MAX_ROTATION_ATTEMPTS || !RequestRotation()) {
                LogRecordDrop();
                return false;
            }
            ++rotations;
            continue;
        }
        if (TryReserveRecord(cur, incomingSize, outOff)) {
            return true;
        }
    }
    return false;
}

bool CacheFileWriter::Write(const void* data, size_t size)
{
    if (data == nullptr || size == 0 || size > MAX_SINGLE_RECORD_SIZE || !initialized_ ||
        isCacheFileEnded_) {
        return false;
    }
    uint32_t totalSize = size;
    size_t incomingSize = sizeof(totalSize) + size;
    uint32_t myOff = 0;
    if (!PrepareRecordWrite(totalSize, incomingSize, myOff)) {
        return false;
    }
    uint8_t* base = mmapAddr_;
    bool ok = (memcpy_s(base + myOff, mmapSize_ - myOff, &totalSize, sizeof(totalSize)) == EOK);
    ok = ok && (memcpy_s(base + myOff + sizeof(totalSize), mmapSize_ - myOff - sizeof(totalSize),
                         data, size) == EOK);
    if (!ok) {
        uint32_t zero = 0;
        (void)memcpy_s(base + myOff, sizeof(zero), &zero, sizeof(zero));
    }
    ReleaseActiveWriter();
    if (ok) {
        fileRecordCount_.fetch_add(1, std::memory_order_relaxed);
    }
    return ok;
}

bool CacheFileWriter::WriteWithPayload(const void* data, size_t size, const void* payload,
                                       size_t payloadSize)
{
    if (data == nullptr || size == 0 || size + payloadSize > MAX_SINGLE_RECORD_SIZE ||
        !initialized_ || isCacheFileEnded_) {
        return false;
    }
    uint32_t totalSize = size + payloadSize;
    size_t incomingSize = sizeof(totalSize) + size + payloadSize;
    uint32_t myOff = 0;
    if (!PrepareRecordWrite(totalSize, incomingSize, myOff)) {
        return false;
    }
    uint8_t* base = mmapAddr_;
    bool ok = (memcpy_s(base + myOff, mmapSize_ - myOff, &totalSize, sizeof(totalSize)) == EOK);
    ok = ok && (memcpy_s(base + myOff + sizeof(totalSize), mmapSize_ - myOff - sizeof(totalSize),
                         data, size) == EOK);
    if (payload != nullptr && payloadSize > 0) {
        ok = ok && (memcpy_s(base + myOff + sizeof(totalSize) + size,
                             mmapSize_ - myOff - sizeof(totalSize) - size,
                             payload, payloadSize) == EOK);
    }
    if (!ok) {
        uint32_t zero = 0;
        (void)memcpy_s(base + myOff, sizeof(zero), &zero, sizeof(zero));
    }
    ReleaseActiveWriter();
    if (ok) {
        fileRecordCount_.fetch_add(1, std::memory_order_relaxed);
    }
    return ok;
}

bool CacheFileWriter::WriteWithExtraData(const void* data, size_t size, const void* payload,
    size_t payloadSize, const void* firstExtra, size_t firstExtraSize,
    const void* secondExtra, size_t secondExtraSize)
{
    if (payload == nullptr) {
        payloadSize = 0;
    }
    if (firstExtra == nullptr) {
        firstExtraSize = 0;
    }
    if (secondExtra == nullptr) {
        secondExtraSize = 0;
    }
    uint32_t totalSize = size + payloadSize + firstExtraSize + secondExtraSize;
    if (data == nullptr || size == 0 || totalSize > MAX_SINGLE_RECORD_SIZE || !initialized_ ||
        isCacheFileEnded_) {
        return false;
    }
    size_t incomingSize = sizeof(totalSize) + totalSize;
    uint32_t myOff = 0;
    if (!PrepareRecordWrite(totalSize, incomingSize, myOff)) {
        return false;
    }
    uint8_t* base = mmapAddr_;
    size_t pos = myOff;
    bool ok = (memcpy_s(base + pos, mmapSize_ - pos, &totalSize, sizeof(totalSize)) == EOK);
    pos += sizeof(totalSize);
    ok = ok && (memcpy_s(base + pos, mmapSize_ - pos, data, size) == EOK);
    pos += size;
    if (payloadSize > 0) {
        ok = ok && (memcpy_s(base + pos, mmapSize_ - pos, payload, payloadSize) == EOK);
        pos += payloadSize;
    }
    if (firstExtraSize > 0) {
        ok = ok && (memcpy_s(base + pos, mmapSize_ - pos, firstExtra, firstExtraSize) == EOK);
        pos += firstExtraSize;
    }
    if (secondExtraSize > 0) {
        ok = ok && (memcpy_s(base + pos, mmapSize_ - pos, secondExtra, secondExtraSize) == EOK);
        pos += secondExtraSize;
    }
    if (!ok) {
        uint32_t zero = 0;
        (void)memcpy_s(base + myOff, sizeof(zero), &zero, sizeof(zero));
    }
    ReleaseActiveWriter();
    if (ok) {
        fileRecordCount_.fetch_add(1, std::memory_order_relaxed);
    }
    return ok;
}

void CacheFileWriter::SetCacheFileWriterEnd()
{
    std::lock_guard<std::mutex> rotationLock(rotationMutex_);
    if (isCacheFileEnded_.exchange(true)) {
        return;
    }
    // Never unmap while a writer still owns a record slot.
    if (!WaitForWritersIdle()) {
        isCacheFileEnded_.store(false, std::memory_order_release);
        bufferReadyCv_.notify_all();
        return;
    }
    {
        std::lock_guard<std::mutex> flk(fileMutex_);
        if (reserved_.load(std::memory_order_acquire) > DATA_SIZE_HEADER_LEN && mmapAddr_ != nullptr) {
            UpdateDataSizeHeader();
        }
        UnmapMemory();
        if (currentFileFd_ >= 0 && !ReturnCurrentCacheFile()) {
            isCacheFileEnded_.store(false, std::memory_order_release);
            bufferReadyCv_.notify_all();
            return;
        }
    }
    if (!NotifyStopEvent()) {
        isCacheFileEnded_.store(false, std::memory_order_release);
        bufferReadyCv_.notify_all();
        return;
    }
    stopModeEnabled_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> cvlk(cvMutex_);
        bufferFull_.store(false, std::memory_order_release);
    }
    flushCv_.notify_one();
    bufferReadyCv_.notify_all();
}

bool CacheFileWriter::MapFileToMemory(int fd)
{
    if (fd < 0) {
        return false;
    }
    int fdFlags = fcntl(fd, F_GETFL);
    if (fdFlags < 0 || (static_cast<unsigned int>(fdFlags) & O_ACCMODE) != O_RDWR) {
        return false;
    }
    // bypass libc mmap via syscall: plain mmap goes through musl malloc dispatch and gets
    // captured by hook_mmap as a spurious 64MB MMAP_MSG polluting application memory statistics
#if defined(__NR_mmap)
    void* addr = reinterpret_cast<void*>(syscall(__NR_mmap, nullptr, MMAP_FILE_SIZE,
        PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
#else
    // arm32 musl only defines __NR_mmap2 whose offset is in page units (0 here)
    void* addr = reinterpret_cast<void*>(syscall(__NR_mmap2, nullptr, MMAP_FILE_SIZE,
        PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
#endif
    if (addr == reinterpret_cast<void*>(-1)) {  // syscall returns -1 on error, same as MAP_FAILED
        return false;
    }
    mmapAddr_ = static_cast<uint8_t*>(addr);
    mmapSize_ = MMAP_FILE_SIZE;
    reserved_.store(DATA_SIZE_HEADER_LEN, std::memory_order_release);
    fileRecordCount_.store(0, std::memory_order_release);
    uint32_t dataSize = 0;
    if (memcpy_s(mmapAddr_, mmapSize_, &dataSize, DATA_SIZE_HEADER_LEN) != EOK) {
        UnmapMemory();
        return false;
    }
    return true;
}

void CacheFileWriter::UnmapMemory()
{
    if (mmapAddr_ != nullptr && mmapSize_ > 0) {
        // bypass libc munmap via syscall to avoid hook_munmap capture, same as mmap above
        syscall(SYS_munmap, mmapAddr_, mmapSize_);
    }
    mmapAddr_ = nullptr;
    mmapSize_ = 0;
}

void CacheFileWriter::UpdateDataSizeHeader()
{
    if (mmapAddr_ == nullptr || mmapSize_ < DATA_SIZE_HEADER_LEN ||
        reserved_.load(std::memory_order_acquire) < DATA_SIZE_HEADER_LEN) {
        return;
    }
    uint32_t dataSize = reserved_.load(std::memory_order_acquire) - DATA_SIZE_HEADER_LEN;
    (void)memcpy_s(mmapAddr_, DATA_SIZE_HEADER_LEN, &dataSize, DATA_SIZE_HEADER_LEN);
}

// Test-only append helper; production writes use TryReserveRecord.
bool CacheFileWriter::WriteToMemoryCache(const void* data, size_t size)
{
    if (size == 0) {
        return true;
    }
    if (mmapAddr_ == nullptr || data == nullptr) {
        return false;
    }
    uint32_t off = reserved_.load(std::memory_order_acquire);
    if (off + size > mmapSize_) {
        return false;
    }
    if (memcpy_s(mmapAddr_ + off, mmapSize_ - off, data, size) != EOK) {
        return false;
    }
    reserved_.store(off + static_cast<uint32_t>(size), std::memory_order_release);
    return true;
}

bool CacheFileWriter::EnsureWritableCacheFile()
{
    return (currentFileFd_ >= 0 && mmapAddr_ != nullptr) || SwitchToNextCacheFile();
}

bool CacheFileWriter::FlushEndedCacheFile()
{
    if (mmapAddr_ == nullptr) {
        {
            std::lock_guard<std::mutex> flk(fileMutex_);
            if (currentFileFd_ >= 0 && !ReturnCurrentCacheFile()) {
                return false;
            }
        }
        return NotifyStopEvent();
    }
    UpdateDataSizeHeader();
    if (!g_fullRecord && msync(mmapAddr_, mmapSize_, MS_SYNC) != 0) {
        HILOG_BASE_WARN(LOG_CORE, "Cache file msync failed, errno=%d", errno);
        return false;
    }
    UnmapMemory();
    reserved_.store(DATA_SIZE_HEADER_LEN, std::memory_order_release);
    {
        std::lock_guard<std::mutex> flk(fileMutex_);
        if (currentFileFd_ >= 0 && !ReturnCurrentCacheFile()) {
            HILOG_BASE_WARN(LOG_CORE, "READY handoff failed, index=%u fd=%d",
                currentFileIndex_, currentFileFd_);
            return false;
        }
    }
    return NotifyStopEvent();
}

bool CacheFileWriter::NotifyStopEvent()
{
    std::lock_guard<std::mutex> lock(stopEventMutex_);
    if (stopEventSent_.load(std::memory_order_acquire)) {
        return true;
    }
    if (!NotifyFileEvent(INVALID_CACHE_FILE_INDEX, CACHE_FILE_STOP, -1)) {
        return false;
    }
    stopEventSent_.store(true, std::memory_order_release);
    return true;
}

bool CacheFileWriter::ReturnCurrentCacheFile()
{
    if (currentFileFd_ < 0) {
        return false;
    }
    if (!NotifyFileEvent(currentFileIndex_, CACHE_FILE_READY, currentFileFd_)) {
        return false;
    }
    CloseCacheFile(currentFileFd_);
    currentFileIndex_ = INVALID_CACHE_FILE_INDEX;
    return true;
}

bool CacheFileWriter::SwitchToNextCacheFile()
{
    for (uint16_t count = 0; count < FILE_CACHE_FD_COUNT; ++count) {
        uint16_t fileIndex = (nextFileIndex_ + count) % FILE_CACHE_FD_COUNT;
        if (pendingFileFds_[fileIndex] < 0) {
            continue;
        }
        currentFileFd_ = pendingFileFds_[fileIndex];
        pendingFileFds_[fileIndex] = -1;
        currentFileIndex_ = fileIndex;
        nextFileIndex_ = (fileIndex + 1) % FILE_CACHE_FD_COUNT;
        if (!MapFileToMemory(currentFileFd_)) {
            CloseCacheFile(currentFileFd_);
            currentFileIndex_ = INVALID_CACHE_FILE_INDEX;
            continue;
        }
        return true;
    }
    return false;
}

bool CacheFileWriter::WaitForNextCacheFile()
{
    // Release fileMutex_ while sleeping so AddCacheFile can replenish fds.
    auto start = std::chrono::steady_clock::now();
    while (!stopModeEnabled_ &&
        std::chrono::steady_clock::now() - start < WAIT_NEXT_CACHE_FILE_TIMEOUT) {
        {
            std::lock_guard<std::mutex> flk(fileMutex_);
            if (SwitchToNextCacheFile()) {
                return true;
            }
        }
        std::this_thread::sleep_for(WAIT_NEXT_CACHE_FILE_INTERVAL);
    }
    std::lock_guard<std::mutex> flk(fileMutex_);
    return SwitchToNextCacheFile();
}

// Flush and rotate after all active writers have drained.
bool CacheFileWriter::FlushMemoryCacheToFile()
{
    if (mmapAddr_ == nullptr) {
        {
            std::lock_guard<std::mutex> flk(fileMutex_);
            if (currentFileFd_ >= 0 && !ReturnCurrentCacheFile()) {
                return false;
            }
        }
        return WaitForNextCacheFile();
    }
    uint32_t committed = reserved_.load(std::memory_order_acquire);
    if (committed <= DATA_SIZE_HEADER_LEN) {
        return true;
    }
    if (isCacheFileEnded_.load(std::memory_order_acquire)) {
        return FlushEndedCacheFile();
    }
    UpdateDataSizeHeader();
    if (!g_fullRecord && msync(mmapAddr_, mmapSize_, MS_SYNC) != 0) {
        HILOG_BASE_WARN(LOG_CORE, "Cache file msync failed, errno=%d", errno);
        return false;
    }
    UnmapMemory();
    // The old mapping is closed; its fd can be handed off again if the callback fails.
    reserved_.store(DATA_SIZE_HEADER_LEN, std::memory_order_release);
    {
        std::lock_guard<std::mutex> flk(fileMutex_);
        if (!ReturnCurrentCacheFile()) {
            return false;
        }
    }
    return WaitForNextCacheFile();
}

void CacheFileWriter::FlushThreadLoop()
{
    (void)pthread_setname_np(pthread_self(), "CacheFileFlush");
    while (!flushExitRequested_.load(std::memory_order_acquire)) {
        {
            std::unique_lock<std::mutex> cvlk(cvMutex_);
            flushCv_.wait(cvlk, [this] {
                return bufferFull_.load(std::memory_order_acquire) ||
                       flushExitRequested_.load(std::memory_order_acquire);
            });
            if (!bufferFull_.load(std::memory_order_acquire)) {
                continue;
            }
        }
        DoFlushAndRotate();
        if (flushExitRequested_.load(std::memory_order_acquire)) {
            break;
        }
    }
}

void CacheFileWriter::DoFlushAndRotate()
{
    std::lock_guard<std::mutex> rotationLock(rotationMutex_);
    {
        std::lock_guard<std::mutex> stateLock(cvMutex_);
        draining_.store(true, std::memory_order_release);
    }
    // Prevent any flush-thread logging or IPC re-entry from waiting on its own drain.
    g_flushRotateTid.store(gettid(), std::memory_order_release);
    if (WaitForWritersIdle()) {
        (void)FlushMemoryCacheToFile();
    }
    // A failed rotation remains retryable; never discard state or stop later writes.
    {
        std::lock_guard<std::mutex> stateLock(cvMutex_);
        draining_.store(false, std::memory_order_release);
        bufferFull_.store(false, std::memory_order_release);
    }
    g_flushRotateTid.store(0, std::memory_order_release);
    bufferReadyCv_.notify_all();
}

// fullRecord mode skips msync; data is flushed to the file by munmap at rotation / end.
bool CacheFileWriter::Flush()
{
    return true;
}

bool CacheFileWriter::NotifyFileEvent(uint16_t fileIndex, uint16_t eventType, int fd)
{
    if (fileEventCallback_ == nullptr) {
        return true;
    }
    return fileEventCallback_(fileIndex, eventType, fd);
}

void CacheFileWriter::CloseCacheFile(int& fd)
{
    if (fd >= 0) {
        syscall(SYS_close, fd);
        fd = -1;
    }
}

void CacheFileWriter::UpdateBackpressureState(const BackpressureStateMsg& state)
{
    currentBackpressureDelay_ = state.recommendedDelayNs;
}

bool CacheFileWriter::ShouldApplyBackpressure()
{
    if (stopModeEnabled_ || isCacheFileEnded_) {
        return false;
    }
    if (currentBackpressureDelay_.load() == 0) {
        return false;
    }

    delayCount_++;
    if (delayCount_ == UINT64_MAX) {
        delayCount_ = 0;
    }
    if (delayCount_ % BACKPRESSURE_SAMPLE_SIZE != 0) {
        return false;
    }
    return true;
}

void CacheFileWriter::ApplyBackpressureDelay()
{
    uint32_t delayNs = currentBackpressureDelay_.load();
    if (delayNs == 0) {
        return;
    }
    AdaptiveWait(delayNs);
}

void CacheFileWriter::AdaptiveWait(uint32_t delayNs)
{
    if (delayNs == 0) {
        return;
    }

    if (delayNs <= BACKPRESSURE_HIGH_DELAY_NS) {
        auto start = std::chrono::steady_clock::now();
        auto target = start + std::chrono::nanoseconds(delayNs);
        // ns/us级别延时需要忙等待
        while (std::chrono::steady_clock::now() < target) {
            if (currentBackpressureDelay_.load() == 0 || stopModeEnabled_ || isCacheFileEnded_) {
                break;
            }
            // volatile屏障避免编译优化
            for (volatile uint32_t i = 0; i < BACKPRESSURE_VOLATILE_SIZE; ++i) {}
        }
    }
}
