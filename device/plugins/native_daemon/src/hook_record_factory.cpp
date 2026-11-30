/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025. All rights reserved.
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

#include "hook_record_factory.h"
#include <memory>
#include <string>
#include "hook_common.h"
#include "logging.h"

namespace OHOS::Developtools::NativeDaemon {

HookRecordFactory::HookRecordFactory(NativeHookConfig hookConfig) : hookConfig_(hookConfig)
{
    const bool isNoDataQueueMode = (hookConfig_.statistics_interval() > 0 && hookConfig_.fp_unwind() &&
                                    hookConfig_.offline_symbolization());
    int sharedMemCount = hookConfig_.offline_symbolization() ? SHARED_MEMORY_NUM : 1;
    int rawDataCacheSize = isNoDataQueueMode ? sharedMemCount : RAW_DATA_CACHE_INIT_SIZE;
    int hookRecordCacheSize = isNoDataQueueMode ? sharedMemCount : HOOK_RECORD_CACHE_INIT_SIZE;

    for (int index = 0; index < rawDataCacheSize; ++index) {
        rawStackCache_.emplace_back(std::make_shared<RawStack>());
    }
    for (int index = 0; index < hookRecordCacheSize; ++index) {
        mallocRecordCache_.emplace_back(std::make_shared<MallocRecord>());
        mmapRecordCache_.emplace_back(std::make_shared<MmapRecord>());
        munmapRecordCache_.emplace_back(std::make_shared<MunmapRecord>());
        jsRecordCache_.emplace_back(std::make_shared<JsRecord>());
        arkTsMallocRecordCache_.emplace_back(std::make_shared<ArktsMallocRecord>());
        arkTsFreeRecordCache_.emplace_back(std::make_shared<ArktsFreeRecord>());
        memoryUnUsingMsgRecordCache_.emplace_back(std::make_shared<MemoryUnusingRecord>());
        memoryUsingMsgRecordCache_.emplace_back(std::make_shared<MemoryUsingRecord>());
        if (hookConfig_.statistics_interval() > 0) {
            freeRecordSimpCache_.emplace_back(std::make_shared<FreeRecordSimp>());
        } else {
            freeRecordCache_.emplace_back(std::make_shared<FreeRecord>());
        }
    }
}

HookRecordPtr CreateCacheItem(int16_t type)
{
    switch (type) {
        case MALLOC_MSG:
            return std::make_shared<MallocRecord>();
        case FREE_MSG:
            return std::make_shared<FreeRecord>();
        case FREE_MSG_SIMP:
            return std::make_shared<FreeRecordSimp>();
        case MMAP_MSG:
            return std::make_shared<MmapRecord>();
        case MUNMAP_MSG:
            return std::make_shared<MunmapRecord>();
        case JS_STACK_MSG:
            return std::make_shared<JsRecord>();
        case MALLOC_ARKTS:
            return std::make_shared<ArktsMallocRecord>();
        case FREE_ARKTS:
            return std::make_shared<ArktsFreeRecord>();
        case MEMORY_USING_MSG:
            return std::make_shared<MemoryUsingRecord>();
        case MEMORY_UNUSING_MSG:
            return std::make_shared<MemoryUnusingRecord>();
        default:
            PROFILER_LOG_ERROR(LOG_CORE, "CreateItem get unexpected type");
            return nullptr;
    }
}

template <typename T>
std::shared_ptr<T> HookRecordFactory::GetRecordFromCache(std::deque<std::shared_ptr<T>>& dataCache, int16_t type)
{
    std::unique_lock<std::mutex> lock(recordMutex_);
    if (!dataCache.empty()) {
        std::shared_ptr<T> cachedData = std::move(dataCache.back());
        dataCache.pop_back();
        return cachedData;
    }
    return CreateCacheItem(type);
}

std::shared_ptr<RawStack> HookRecordFactory::GetRawStackFromCache()
{
    std::unique_lock<std::mutex> lock(rawStackMutex_);
    if (!rawStackCache_.empty()) {
        std::shared_ptr<RawStack> cachedData = std::move(rawStackCache_.back());
        rawStackCache_.pop_back();
        return cachedData;
    }
    lock.unlock();
    return std::make_shared<RawStack>();
}

void HookRecordFactory::SaveRawStack(RawStackPtr rawStack)
{
    std::unique_lock<std::mutex> rawStackLock(rawStackMutex_);
    if (rawStack && (rawStackCache_.size() <= RAW_DATA_CACHE_MAX_SIZE)) {
        rawStackCache_.push_back(std::move(rawStack));
    }
}

void HookRecordFactory::SaveRecordToCache(uint16_t type, HookRecordPtr hookRecord)
{
    switch (type) {
        case FREE_MSG_SIMP:
            if (freeRecordSimpCache_.size() < HOOK_RECORD_CACHE_MAX_SIZE) {
                freeRecordSimpCache_.push_back(hookRecord);
            }
            break;
        case FREE_MSG:
            if (freeRecordCache_.size() < HOOK_RECORD_CACHE_MAX_SIZE) {
                freeRecordCache_.push_back(hookRecord);
            }
            break;
        case MALLOC_MSG:
            if (mallocRecordCache_.size() < HOOK_RECORD_CACHE_MAX_SIZE) {
                mallocRecordCache_.push_back(hookRecord);
            }
            break;
        case MMAP_MSG:
            if (mmapRecordCache_.size() < HOOK_RECORD_CACHE_MAX_SIZE) {
                mmapRecordCache_.push_back(hookRecord);
            }
            break;
        case MUNMAP_MSG:
            if (munmapRecordCache_.size() < HOOK_RECORD_CACHE_MAX_SIZE) {
                munmapRecordCache_.push_back(hookRecord);
            }
            break;
        case JS_STACK_MSG:
            if (jsRecordCache_.size() < HOOK_RECORD_CACHE_MAX_SIZE) {
                jsRecordCache_.push_back(hookRecord);
            }
            break;
        case MALLOC_ARKTS:
            if (arkTsMallocRecordCache_.size() < HOOK_RECORD_CACHE_MAX_SIZE) {
                arkTsMallocRecordCache_.push_back(hookRecord);
            }
            break;
        case FREE_ARKTS:
            if (arkTsFreeRecordCache_.size() < HOOK_RECORD_CACHE_MAX_SIZE) {
                arkTsFreeRecordCache_.push_back(hookRecord);
            }
            break;
        case MEMORY_UNUSING_MSG:
            if (memoryUnUsingMsgRecordCache_.size() < HOOK_RECORD_CACHE_MAX_SIZE) {
                memoryUnUsingMsgRecordCache_.push_back(hookRecord);
            }
            break;
        case MEMORY_USING_MSG:
            if (memoryUsingMsgRecordCache_.size() < HOOK_RECORD_CACHE_MAX_SIZE) {
                memoryUsingMsgRecordCache_.push_back(hookRecord);
            }
            break;
        default:
            break;
    }
}

void HookRecordFactory::SaveHookRecord(HookRecordPtr hookRecord)
{
    if (hookRecord == nullptr) {
        return;
    }
    auto rawStack = hookRecord->GetRawStack();
    uint16_t type = hookRecord->GetType();
    hookRecord->Reset();
    SaveRawStack(std::move(rawStack));
    std::unique_lock<std::mutex> lock(recordMutex_);
    SaveRecordToCache(type, std::move(hookRecord));
}

std::shared_ptr<HookRecord> HookRecordFactory::CreateStackRecord(uint16_t type, RawStackPtr rawStack)
{
    switch (type) {
        case MMAP_FILE_PAGE_MSG:
            return std::make_shared<MmapFilePageRecord>(rawStack);
        case MUNMAP_MSG: {
            auto munmapRecord = GetRecordFromCache(munmapRecordCache_, MUNMAP_MSG);
            munmapRecord->rawStack_ = rawStack;
            return munmapRecord;
        }
        case MEMORY_UNUSING_MSG: {
            auto memoryUnUsingMsgRecord = GetRecordFromCache(memoryUnUsingMsgRecordCache_, MEMORY_UNUSING_MSG);
            memoryUnUsingMsgRecord->rawStack_ = rawStack;
            return memoryUnUsingMsgRecord;
        }
        case MEMORY_USING_MSG: {
            auto memoryUsingMsgRecord = GetRecordFromCache(memoryUsingMsgRecordCache_, MEMORY_USING_MSG);
            memoryUsingMsgRecord->rawStack_ = rawStack;
            return memoryUsingMsgRecord;
        }
        case MMAP_FILE_TYPE:
            return std::make_shared<TagRecord>(rawStack);
        case MALLOC_MSG: {
            auto mallocRecord = GetRecordFromCache(mallocRecordCache_, MALLOC_MSG);
            mallocRecord->rawStack_ = rawStack;
            return mallocRecord;
        }
        case MMAP_MSG: {
            auto mmapRecord = GetRecordFromCache(mmapRecordCache_, MMAP_MSG);
            mmapRecord->rawStack_ = rawStack;
            return mmapRecord;
        }
        case FREE_MSG: {
            auto freeRecord = GetRecordFromCache(freeRecordCache_, FREE_MSG);
            freeRecord->rawStack_ = rawStack;
            return freeRecord;
        }
        default:
            PROFILER_LOG_ERROR(LOG_CORE, "GetHookRecord get unknown type");
            return nullptr;
    }
}

uint32_t HookRecordFactory::GetDynamicTagId(const std::string& tagName, bool& isNewTagId)
{
    std::lock_guard<std::mutex> guard(tagIdMutex_);
    auto it = tagNameToIdMap_.find(tagName);
    if (it != tagNameToIdMap_.end()) {
        isNewTagId = false;
        return it->second;
    }
    isNewTagId = true;
    uint32_t newTagId = nextTagId_;
    nextTagId_++;
    if (nextTagId_ >= TAG_ID_PENDING) {
        nextTagId_ = INITIAL_MEM_TAG_ID;
    }
    tagNameToIdMap_[tagName] = newTagId;
    return newTagId;
}
    
void HookRecordFactory::ProcessDynamicTagInfo(RawStackPtr rawStack, const int8_t sharedMemData[], uint32_t& size,
    const SaveMemTagCallBack& callback)
{
    BaseStackRawData* stackContext = reinterpret_cast<BaseStackRawData*>(const_cast<int8_t*>(sharedMemData));
    uint16_t type = stackContext->type;
    if (type != MMAP_FILE_PAGE_MSG && type != MEMORY_USING_MSG && type != MEMORY_UNUSING_MSG) {
        return;
    }
    // Only process dynamic tag (tagId == TAG_ID_PENDING)
    if (stackContext->tagId != TAG_ID_PENDING) {
        return;
    }
    
    // Dynamic tag format: [data][payload][tagName][originDataSize(at END)]
    // Key innovation: originDataSize at last 4 bytes (fixed position!)
    // Check minimum size
    if (size <= sizeof(ExtraDataInfo::secondExtraSize)) {
        return;  // No enough space
    }
    
    // Read originDataSize from LAST 4 bytes (fixed position, easy to locate!)
    const uint8_t* baseData = reinterpret_cast<const uint8_t*>(sharedMemData);
    const uint32_t* originSizePtr = reinterpret_cast<const uint32_t*>(baseData + size -
        sizeof(ExtraDataInfo::secondExtraSize));
    uint32_t originDataSize = *originSizePtr;
    // Validate originDataSize
    if (originDataSize < sizeof(BaseStackRawData) || originDataSize > size - sizeof(ExtraDataInfo::secondExtraSize)) {
        PROFILER_LOG_ERROR(LOG_CORE, "Invalid originDataSize: %u, size: %u", originDataSize, size);
        return;
    }
    
    uint32_t tagNameSize = size - originDataSize - sizeof(ExtraDataInfo::secondExtraSize);
    // Restore original size (remove tagName + originDataSize field)
    size = originDataSize;
    // Check tagNameInfo size
    if (tagNameSize <= 1) {
        return;  // No tagName data
    }
    // Locate tagName: after [data][payload] field
    const char* tagNamePtr = reinterpret_cast<const char*>(baseData + originDataSize);
    std::string tagName(tagNamePtr, tagNameSize - 1);  // Remove '\0'
    // Generate real tagId
    bool isNewTagId = true;
    uint32_t realTagId = GetDynamicTagId(tagName, isNewTagId);
    rawStack->stackContext->tagId = realTagId;
    if (callback && isNewTagId) {
        callback(realTagId, tagName);
    }
}

uint32_t HookRecordFactory::GetOriginStackDataSize(const int8_t sharedMemData[], uint32_t size)
{
    BaseStackRawData* stackContext = reinterpret_cast<BaseStackRawData*>(const_cast<int8_t*>(sharedMemData));
    uint16_t type = stackContext->type;
    if (type != MMAP_FILE_PAGE_MSG && type != MEMORY_USING_MSG && type != MEMORY_UNUSING_MSG) {
        return size;
    }
    // Only process dynamic tag (tagId == TAG_ID_PENDING)
    if (stackContext->tagId != TAG_ID_PENDING) {
        return size;
    }
    
    // Dynamic tag format: [data][payload][tagName][originDataSize(at END)]
    // Key innovation: originDataSize at last 4 bytes (fixed position!)
    // Check minimum size
    if (size <= sizeof(ExtraDataInfo::secondExtraSize)) {
        return size;
    }
    
    // Read originDataSize from LAST 4 bytes (fixed position, easy to locate!)
    const uint32_t* originSizePtr = reinterpret_cast<const uint32_t*>(sharedMemData + size -
        sizeof(ExtraDataInfo::secondExtraSize));
    uint32_t originDataSize = *originSizePtr;
    // Validate originDataSize
    if (originDataSize < sizeof(BaseStackRawData) || originDataSize > size - sizeof(ExtraDataInfo::secondExtraSize)) {
        return size;
    }
    return originDataSize;
}

bool HookRecordFactory::InitRawStack(RawStackPtr rawStack, const int8_t sharedMemData[], uint32_t& size,
    bool storeData, const SaveMemTagCallBack& callback)
{
    rawStack->originSize = size;
    if (storeData) {
        uint32_t originDataSize = GetOriginStackDataSize(sharedMemData, size);
        rawStack->baseStackData.resize(originDataSize);
        if (memcpy_s(rawStack->baseStackData.data(), originDataSize, sharedMemData, originDataSize) != EOK) {
            PROFILER_LOG_ERROR(LOG_CORE, "HookRecordFactory memcpy_s raw data failed!");
            return false;
        }
        rawStack->stackContext = reinterpret_cast<BaseStackRawData*>(rawStack->baseStackData.data());
        rawStack->data = rawStack->baseStackData.data() + sizeof(BaseStackRawData);
    } else {
        rawStack->stackContext = reinterpret_cast<BaseStackRawData*>(const_cast<int8_t*>(sharedMemData));
        rawStack->data = reinterpret_cast<uint8_t*>(const_cast<int8_t*>(sharedMemData)) + sizeof(BaseStackRawData);
    }
    ProcessDynamicTagInfo(rawStack, sharedMemData, size, callback);
    return true;
}

bool HookRecordFactory::CheckSizeByType(uint16_t type, uint32_t size)
{
    if (hookConfig_.fp_unwind() && hookConfig_.async_stack_enable()) {
        bool needAsyncStackData = (type == MALLOC_MSG || type == FREE_MSG || type == MMAP_MSG ||
                                    type == MMAP_FILE_PAGE_MSG || type == MEMORY_USING_MSG ||
                                    type == MEMORY_UNUSING_MSG);
        constexpr uint32_t minAsyncSize = AsyncStackData::MIN_SIZE;
        if (needAsyncStackData && size < minAsyncSize) {
            PROFILER_LOG_ERROR(LOG_CORE, "GetHookRecord type %u size %u is less than min async size %u",
                               type, size, minAsyncSize);
            return false;
        }
    }
    return true;
}

std::shared_ptr<HookRecord> HookRecordFactory::GetHookRecord(const int8_t sharedMemData[], uint32_t size,
    bool storeData, const SaveMemTagCallBack& callback)
{
    if (size == sizeof(void*)) {
        uint64_t freeAddr = 0;
        if (memcpy_s(&freeAddr, sizeof(freeAddr), sharedMemData, size) != EOK) {
            PROFILER_LOG_ERROR(LOG_CORE, "GetHookRecord memcpy failed");
            return nullptr;
        }
        auto freeRecord = GetRecordFromCache(freeRecordSimpCache_, FREE_MSG_SIMP);
        freeRecord->SetAddr(freeAddr);
        return freeRecord;
    }
    if (size < sizeof(BaseStackRawData)) {
        PROFILER_LOG_ERROR(LOG_CORE, "GetHookRecord size %u is less than BaseStackRawData size %zu", size,
                           sizeof(BaseStackRawData));
        return nullptr;
    }
    auto rawStack = GetRawStackFromCache();
    if (!InitRawStack(rawStack, sharedMemData, size, storeData, callback) || rawStack->stackContext == nullptr) {
        return nullptr;
    }
    uint16_t type = rawStack->stackContext->type;
    if (!CheckSizeByType(type, size)) {
        return nullptr;
    }
    switch (type) {
        case GWP_ASAN_MSG:
            return std::make_shared<GwpAsanRecord>(rawStack);
        case MEM_LEAK_MSG:
            return std::make_shared<MemLeakRecord>(rawStack);
        case NMD_MSG:
            return std::make_shared<NmdRecord>(rawStack);
        case MALLOC_ARKTS: {
            auto mallocRecord = GetRecordFromCache(arkTsMallocRecordCache_, MALLOC_ARKTS);
            mallocRecord->rawStack_ = rawStack;
            return mallocRecord;
        }
        case FREE_ARKTS: {
            auto freeRecord = GetRecordFromCache(arkTsFreeRecordCache_, FREE_ARKTS);
            freeRecord->rawStack_ = rawStack;
            return freeRecord;
        }
        case FREE_MSG_SIMP: {
            auto freeRecord = GetRecordFromCache(freeRecordSimpCache_, FREE_MSG_SIMP);
            freeRecord->rawStack_ = rawStack;
            freeRecord->SetAddr(reinterpret_cast<uint64_t>(rawStack->stackContext->addr));
            return freeRecord;
        }
        case END_MSG:
        case MEMORY_TAG:
        case THREAD_NAME_MSG:
            return std::make_shared<TagRecord>(rawStack);
        case PR_SET_VMA_MSG:
            return std::make_shared<PrSetVmaRecord>(rawStack);
        case JS_STACK_MSG: {
            auto jsRecord = GetRecordFromCache(jsRecordCache_, JS_STACK_MSG);
            jsRecord->rawStack_ = rawStack;
            return jsRecord;
        }
        default:
            break;
    }

    if (type == MUNMAP_MSG && size == sizeof(BaseStackRawData)) {
        rawStack->fpDepth = 0;
        rawStack->stackSize = 0;
        return CreateStackRecord(type, rawStack);
    }

    if (hookConfig_.fp_unwind()) {
        if (hookConfig_.async_stack_enable()) {
            rawStack->fpDepth = 0;
        } else {
            rawStack->fpDepth = (size - sizeof(BaseStackRawData)) / sizeof(uint64_t);
        }
    } else {
        size_t rawRealSize = sizeof(BaseStackRawData) + MAX_REG_SIZE * sizeof(char);
        if (size > rawRealSize) {
            rawStack->stackSize = size - rawRealSize;
        } else {
            PROFILER_LOG_DEBUG(LOG_CORE, "GetHookRecord dwarf record size %u is not larger than rawRealSize %zu",
                               size, rawRealSize);
            rawStack->stackSize = 0;
        }
        if (rawStack->stackSize > 0) {
            rawStack->stackData = rawStack->baseStackData.data() + rawRealSize;
        }
    }
    return CreateStackRecord(type, rawStack);
}

#ifdef NATIVE_DAEMON_UNITTEST
template std::shared_ptr<HookRecord> HookRecordFactory::GetRecordFromCache<HookRecord>(
    std::deque<std::shared_ptr<HookRecord>>& dataCache, int16_t type);
#endif
}
