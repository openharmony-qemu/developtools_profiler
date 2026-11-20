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

#include <cinttypes>
#include <unistd.h>
#include "async_stack.h"
#include "logging.h"
#include "share_memory_allocator.h"
#include "stack_writer.h"
#include "unique_stack_table.h"
namespace {
    const int WAIT_TIMEOUT_SA = 3000000;
    const int FLUSH_FLAG = 20;
}
StackWriter::StackWriter(std::string name,
                         uint32_t size,
                         int smbFd,
                         int eventFd,
                         bool blocked,
                         bool isSaMode,
                         bool useFileCacheMode)
    : pluginName_(name), blocked_(blocked), useFileCache_(useFileCacheMode)
{
    if (name == "unique_stack_table") {
        shareMemoryBlock_ = ShareMemoryAllocator::GetInstance().CreateMemoryBlockRemote(name,
            size, smbFd);
        if (shareMemoryBlock_ == nullptr) {
            PROFILER_LOG_ERROR(LOG_CORE, "StackWriter CreateMemoryBlockRemote failed");
        } else {
            void* memoryPoint = shareMemoryBlock_->GetMMapBase();
            if (memoryPoint == nullptr) {
                PROFILER_LOG_ERROR(LOG_CORE, "StackWriter GetMMapBase failed");
            } else {
                DfxInitProfilerAsyncStack(memoryPoint, size);
                lastSampleMode_ = DfxExchangeSampleMode(SAMPLE_MODE_FULL);
            }
        }
        eventNotifier_ = nullptr;
    } else if (useFileCache_) {
        cacheFileWriter_ = std::make_shared<CacheFileWriter>(static_cast<uint32_t>(smbFd));
        eventNotifier_ = nullptr;
        shareMemoryBlock_ = nullptr;
    } else {
        shareMemoryBlock_ = ShareMemoryAllocator::GetInstance().CreateMemoryBlockRemote(name, size, smbFd);
        if (isSaMode && shareMemoryBlock_ != nullptr) {
            shareMemoryBlock_->SetWaitTime(WAIT_TIMEOUT_SA);
        }
        eventNotifier_ = EventNotifier::CreateWithFd(eventFd);
    }
    lastFlushTime_ = std::chrono::steady_clock::now();
}

StackWriter::~StackWriter()
{
    if (pluginName_ == "unique_stack_table") {
        ShareMemoryAllocator::GetInstance().ReleaseMemoryBlockRemote(pluginName_);
        auto table = OHOS::HiviewDFX::UniqueStackTable::Instance();
        table->SwitchExternalBuffer(nullptr, 0);
        DfxExchangeSampleMode(lastSampleMode_);
        shareMemoryBlock_ = nullptr;
    } else if (useFileCache_) {
        cacheFileWriter_ = nullptr;
    } else {
        eventNotifier_ = nullptr;
        ShareMemoryAllocator::GetInstance().ReleaseMemoryBlockRemote(pluginName_);
        shareMemoryBlock_ = nullptr;
    }
}

void StackWriter::Report() const
{
}

void StackWriter::DoStats(long bytes)
{
    ++writeCount_;
    bytesCount_ += bytes;
    bytesPending_ += bytes;
}

long StackWriter::Write(const void* data, size_t size)
{
    if (useFileCache_) {
        if (cacheFileWriter_ == nullptr) {
            return false;
        }
        return cacheFileWriter_->Write(data, size);
    }

    if (shareMemoryBlock_ == nullptr || data == nullptr || size == 0) {
        return false;
    }
    return shareMemoryBlock_->PutRaw(reinterpret_cast<const int8_t*>(data), size);
}

bool StackWriter::WriteTimeout(const void* data, size_t size)
{
    if (useFileCache_) {
        if (cacheFileWriter_ == nullptr) {
            return false;
        }
        return cacheFileWriter_->Write(data, size);
    }

    if (shareMemoryBlock_ == nullptr || data == nullptr || size == 0) {
        return false;
    }
    return shareMemoryBlock_->PutRawTimeout(reinterpret_cast<const int8_t*>(data), size);
}

bool StackWriter::WriteSync(const void* data, size_t size, const std::function<bool()>& callback)
{
    if (useFileCache_) {
        if (cacheFileWriter_ == nullptr || data == nullptr || size == 0) {
            return false;
        }
        return cacheFileWriter_->Write(data, size);
    }
    if (shareMemoryBlock_ == nullptr || data == nullptr || size == 0) {
        return false;
    }
    return shareMemoryBlock_->PutRawSync(reinterpret_cast<const int8_t*>(data), size, callback);
}

bool StackWriter::WriteWithPayloadTimeout(const void* data, size_t size, const void* payload, size_t payloadSize,
                                          const std::function<bool()>& callback)
{
    if (useFileCache_) {
        if (cacheFileWriter_ == nullptr) {
            return false;
        }
        return cacheFileWriter_->WriteWithPayload(data, size, payload, payloadSize);
    }

    if (shareMemoryBlock_ == nullptr || data == nullptr || size == 0) {
        return false;
    }
    if (blocked_) {
        return shareMemoryBlock_->PutWithPayloadSync(
            reinterpret_cast<const int8_t*>(data),
            size,
            reinterpret_cast<const int8_t*>(payload),
            payloadSize,
            callback);
    } else {
        return shareMemoryBlock_->PutWithPayloadTimeout(
            reinterpret_cast<const int8_t*>(data), size, reinterpret_cast<const int8_t*>(payload), payloadSize);
    }
}

bool StackWriter::WriteWithExtraDataTimeout(const void* data, size_t size, const void* payload, size_t payloadSize,
    const void* firstExtra, size_t firstExtraSize, const void* secondExtra, size_t secondExtraSize,
    const std::function<bool()>& callback)
{
    if (useFileCache_) {
        if (cacheFileWriter_ == nullptr) {
            return false;
        }
        return cacheFileWriter_->WriteWithExtraData(data, size, payload, payloadSize,
            firstExtra, firstExtraSize, secondExtra, secondExtraSize);
    }

    if (shareMemoryBlock_ == nullptr || data == nullptr || size == 0) {
        return false;
    }
    if (blocked_) {
        return shareMemoryBlock_->PutWithExtraDataSync(
            reinterpret_cast<const int8_t*>(data), size,
            reinterpret_cast<const int8_t*>(payload), payloadSize,
            reinterpret_cast<const int8_t*>(firstExtra), firstExtraSize,
            reinterpret_cast<const int8_t*>(secondExtra), secondExtraSize,
            callback);
    } else {
        return shareMemoryBlock_->PutWithExtraDataTimeout(
            reinterpret_cast<const int8_t*>(data), size,
            reinterpret_cast<const int8_t*>(payload), payloadSize,
            reinterpret_cast<const int8_t*>(firstExtra), firstExtraSize,
            reinterpret_cast<const int8_t*>(secondExtra), secondExtraSize);
    }
}

bool StackWriter::PrepareFlush()
{
    ++dataCount_;
    return (dataCount_ % FLUSH_FLAG == 0);
}

bool StackWriter::IsFileCacheMode()
{
    return useFileCache_;
}

void StackWriter::PrepareCacheFileWriter(FileEventCallback callback)
{
    if (!useFileCache_ || cacheFileWriter_ == nullptr) {
        return;
    }
    cacheFileWriter_->Prepare(callback);
}

bool StackWriter::AddFileCacheDescriptor(uint16_t fileIndex, int fd)
{
    if (!useFileCache_ || cacheFileWriter_ == nullptr) {
        return false;
    }
    return cacheFileWriter_->AddCacheFile(fileIndex, fd);
}

void StackWriter::EnterStopFileCacheMode()
{
    if (!useFileCache_ || cacheFileWriter_ == nullptr) {
        return;
    }
    cacheFileWriter_->EnterStopMode();
}

bool StackWriter::Flush()
{
    if (useFileCache_) {
        if (cacheFileWriter_ == nullptr) {
            return false;
        }
        return cacheFileWriter_->Flush();
    }

    if (eventNotifier_ == nullptr) {
        return false;
    }
    ++flushCount_;
    eventNotifier_->Post(flushCount_.load());
    lastFlushTime_ = std::chrono::steady_clock::now();
    bytesPending_ = 0;
    return true;
}

void StackWriter::StopFileCache()
{
    if (!useFileCache_ || cacheFileWriter_ == nullptr) {
        return;
    }
    cacheFileWriter_->SetCacheFileWriterEnd();
}

void StackWriter::UpdateBackpressureState(const BackpressureStateMsg& state)
{
    if (useFileCache_ && cacheFileWriter_ != nullptr) {
        cacheFileWriter_->UpdateBackpressureState(state);
    }
}
