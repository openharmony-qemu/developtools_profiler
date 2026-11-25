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

#include <gtest/gtest.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <fcntl.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <string>
#include <vector>
#define private public
#include "cache_file_writer.h"
#undef private

using namespace testing::ext;
using namespace OHOS::Developtools::NativeDaemon;

namespace {
constexpr size_t TEST_DATA_SIZE = 128;
// slack for record framing: length prefix + payload + two extra segments
constexpr size_t READ_ALL_SLACK_SIZE = 64;
const std::string TEST_CACHE_DIR = "/data/local/tmp/cache_file_writer_test/";

struct FileEventRecord {
    uint16_t fileIndex = INVALID_CACHE_FILE_INDEX;
    uint16_t eventType = CACHE_FILE_STOP;
    int dupFd = -1;
};

int CreateAnonCacheFd()
{
    std::string fileTemplate = TEST_CACHE_DIR + "cache_fd_XXXXXX";
    std::vector<char> filePath(fileTemplate.begin(), fileTemplate.end());
    filePath.push_back('\0');
    int fd = mkstemp(filePath.data());
    if (fd >= 0) {
        unlink(filePath.data());
        // the daemon pre-allocates cache files before fd handoff; mirror that here so the first
        // mapped write does not run past EOF (SIGBUS) now that MapFileToMemory no longer extends
        if (ftruncate(fd, static_cast<off_t>(MMAP_FILE_SIZE)) != 0) {
            close(fd);
            fd = -1;
        }
    }
    return fd;
}

std::string ReadAll(int fd)
{
    lseek(fd, 0, SEEK_SET);
    uint32_t dataSize = 0;
    if (read(fd, &dataSize, DATA_SIZE_HEADER_LEN) != static_cast<ssize_t>(DATA_SIZE_HEADER_LEN)) {
        return "";
    }
    if (dataSize == 0 || dataSize > TEST_DATA_SIZE + READ_ALL_SLACK_SIZE) {
        return "";
    }
    std::vector<char> buffer(dataSize, 0);
    ssize_t bytes = read(fd, buffer.data(), buffer.size());
    if (bytes <= 0) {
        return "";
    }
    return std::string(buffer.data(), static_cast<size_t>(bytes));
}

std::string FinalizeAndRead(CacheFileWriter& writer)
{
    if (writer.currentFileFd_ < 0) {
        return "";
    }
    int checkFd = dup(writer.currentFileFd_);
    writer.SetCacheFileWriterEnd();
    std::string content = ReadAll(checkFd);
    close(checkFd);
    return content;
}

class CacheFileWriterTest : public ::testing::Test {
public:
    static void SetUpTestCase()
    {
        mkdir(TEST_CACHE_DIR.c_str(), 0755);
    }

    static void TearDownTestCase()
    {
        rmdir(TEST_CACHE_DIR.c_str());
    }
};

HWTEST_F(CacheFileWriterTest, AddCacheFileAndWrite, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    int fd = CreateAnonCacheFd();
    ASSERT_GE(fd, 0);
    ASSERT_TRUE(writer.AddCacheFile(0, fd));
    uint8_t data[TEST_DATA_SIZE] = {0x5A};
    ASSERT_TRUE(writer.Write(data, sizeof(data)));
    ASSERT_TRUE(writer.Flush());
    EXPECT_GE(writer.currentFileFd_, 0);
    EXPECT_EQ(writer.fileRecordCount_.load(), 1u);
    EXPECT_FALSE(FinalizeAndRead(writer).empty());
}

HWTEST_F(CacheFileWriterTest, WriteFailsWithoutWritableFd, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    uint8_t data[TEST_DATA_SIZE] = {0};
    EXPECT_FALSE(writer.Write(data, sizeof(data)));
}

HWTEST_F(CacheFileWriterTest, RotateReturnsReadyFd, TestSize.Level0)
{
    std::vector<FileEventRecord> events;
    CacheFileWriter writer(1);
    writer.Prepare([&events](uint16_t fileIndex, uint16_t eventType, int fd) {
        FileEventRecord record = {fileIndex, eventType, -1};
        if (fd >= 0) {
            record.dupFd = dup(fd);
        }
        events.push_back(record);
        return true;
    });
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    ASSERT_TRUE(writer.AddCacheFile(1, CreateAnonCacheFd()));
    ASSERT_TRUE(writer.SwitchToNextCacheFile());
    ASSERT_TRUE(writer.mmapAddr_ != nullptr);
    uint8_t data[TEST_DATA_SIZE] = {0x33};
    ASSERT_TRUE(writer.WriteToMemoryCache(data, sizeof(data)));
    ASSERT_TRUE(writer.FlushMemoryCacheToFile());
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].eventType, CACHE_FILE_READY);
    EXPECT_EQ(events[0].fileIndex, 0);
    EXPECT_EQ(writer.currentFileIndex_, 1);
    EXPECT_FALSE(ReadAll(events[0].dupFd).empty());
    close(events[0].dupFd);
    writer.Prepare(nullptr);
}

HWTEST_F(CacheFileWriterTest, BufferFullRotatesViaFlushThread, TestSize.Level0)
{
    std::vector<FileEventRecord> events;
    CacheFileWriter writer(1);
    writer.Prepare([&events](uint16_t fileIndex, uint16_t eventType, int fd) {
        FileEventRecord record = {fileIndex, eventType, -1};
        if (fd >= 0) {
            record.dupFd = dup(fd);
        }
        events.push_back(record);
        return true;
    });
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    ASSERT_TRUE(writer.AddCacheFile(1, CreateAnonCacheFd()));
    uint8_t data[TEST_DATA_SIZE] = {0x5A};
    ASSERT_TRUE(writer.Write(data, sizeof(data)));
    {
        std::lock_guard<std::mutex> lock(writer.fileMutex_);
        writer.mmapSize_ = writer.reserved_.load() + sizeof(uint32_t) + TEST_DATA_SIZE / 2;
    }
    ASSERT_TRUE(writer.Write(data, sizeof(data)));
    EXPECT_EQ(writer.currentFileIndex_, 1);
    EXPECT_EQ(writer.reserved_.load(), DATA_SIZE_HEADER_LEN + sizeof(uint32_t) + TEST_DATA_SIZE);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].eventType, CACHE_FILE_READY);
    EXPECT_EQ(events[0].fileIndex, 0);
    std::string content = ReadAll(events[0].dupFd);
    EXPECT_EQ(content.size(), sizeof(uint32_t) + TEST_DATA_SIZE);
    EXPECT_EQ(content[sizeof(uint32_t)], static_cast<char>(0x5A));
    close(events[0].dupFd);
    writer.Prepare(nullptr);
}

HWTEST_F(CacheFileWriterTest, DelayedRotationPreservesCurrentRecord, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    uint8_t data[TEST_DATA_SIZE] = {0x5A};
    ASSERT_TRUE(writer.Write(data, sizeof(data)));
    {
        std::lock_guard<std::mutex> lock(writer.fileMutex_);
        writer.mmapSize_ = writer.reserved_.load() + sizeof(uint32_t) + TEST_DATA_SIZE / 2;
    }
    constexpr auto replenishDelay = std::chrono::milliseconds(1500);
    std::thread replenish([&writer, replenishDelay] {
        std::this_thread::sleep_for(replenishDelay);
        EXPECT_TRUE(writer.AddCacheFile(1, CreateAnonCacheFd()));
    });
    EXPECT_TRUE(writer.Write(data, sizeof(data)));
    replenish.join();
    EXPECT_EQ(writer.currentFileIndex_, 1);
    EXPECT_EQ(writer.droppedRecordCount_.load(), 0u);
    writer.Prepare(nullptr);
}

HWTEST_F(CacheFileWriterTest, StopModeFlushStillReturnsFile, TestSize.Level0)
{
    std::vector<FileEventRecord> events;
    CacheFileWriter writer(1);
    writer.Prepare([&events](uint16_t fileIndex, uint16_t eventType, int fd) {
        FileEventRecord record = {fileIndex, eventType, -1};
        if (fd >= 0) {
            record.dupFd = dup(fd);
        }
        events.push_back(record);
        return true;
    });
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    ASSERT_TRUE(writer.AddCacheFile(1, CreateAnonCacheFd()));
    ASSERT_TRUE(writer.SwitchToNextCacheFile());
    writer.EnterStopMode();
    uint8_t data[TEST_DATA_SIZE] = {0x66};
    ASSERT_TRUE(writer.WriteToMemoryCache(data, sizeof(data)));
    ASSERT_TRUE(writer.FlushMemoryCacheToFile());
    EXPECT_FALSE(events.empty());
    EXPECT_EQ(events[0].eventType, CACHE_FILE_READY);
    EXPECT_EQ(events[0].fileIndex, 0);
    EXPECT_FALSE(ReadAll(events[0].dupFd).empty());
    close(events[0].dupFd);
    writer.Prepare(nullptr);
}

HWTEST_F(CacheFileWriterTest, EnterStopModeAllowsFinalWrite, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    ASSERT_TRUE(writer.AddCacheFile(1, CreateAnonCacheFd()));
    uint8_t data[TEST_DATA_SIZE] = {0x5A};
    ASSERT_TRUE(writer.Write(data, sizeof(data)));
    {
        std::lock_guard<std::mutex> lock(writer.fileMutex_);
        writer.mmapSize_ = writer.reserved_.load() + sizeof(uint32_t) + TEST_DATA_SIZE / 2;
    }
    writer.EnterStopMode();
    EXPECT_TRUE(writer.Write(data, sizeof(data)));
    EXPECT_EQ(writer.currentFileIndex_, 1);
    writer.Prepare(nullptr);
}

HWTEST_F(CacheFileWriterTest, WaitForNextCacheFileTimeout, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    ASSERT_TRUE(writer.SwitchToNextCacheFile());
    uint8_t data[TEST_DATA_SIZE] = {0x77};
    ASSERT_TRUE(writer.WriteToMemoryCache(data, sizeof(data)));
    auto start = std::chrono::steady_clock::now();
    EXPECT_FALSE(writer.FlushMemoryCacheToFile());
    auto elapsed = std::chrono::steady_clock::now() - start;
    EXPECT_GE(elapsed, std::chrono::seconds(3));
}

HWTEST_F(CacheFileWriterTest, StopReturnsReadyThenStop, TestSize.Level0)
{
    std::vector<FileEventRecord> events;
    CacheFileWriter writer(1);
    writer.Prepare([&events](uint16_t fileIndex, uint16_t eventType, int fd) {
        FileEventRecord record = {fileIndex, eventType, -1};
        if (fd >= 0) {
            record.dupFd = dup(fd);
        }
        events.push_back(record);
        return true;
    });
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    uint8_t data[TEST_DATA_SIZE] = {0x22};
    ASSERT_TRUE(writer.Write(data, sizeof(data)));
    ASSERT_TRUE(writer.Flush());
    writer.SetCacheFileWriterEnd();
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ(events[0].eventType, CACHE_FILE_READY);
    EXPECT_EQ(events[0].fileIndex, 0);
    EXPECT_EQ(events[1].eventType, CACHE_FILE_STOP);
    EXPECT_EQ(events[1].fileIndex, INVALID_CACHE_FILE_INDEX);
    EXPECT_FALSE(ReadAll(events[0].dupFd).empty());
    close(events[0].dupFd);
    writer.Prepare(nullptr);
}

HWTEST_F(CacheFileWriterTest, AddDuplicateSlotFails, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    int dupFd = CreateAnonCacheFd();
    ASSERT_GE(dupFd, 0);
    EXPECT_FALSE(writer.AddCacheFile(0, dupFd));
}

HWTEST_F(CacheFileWriterTest, AddDuplicateSlotFailDoesNotCloseFd, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    int dupFd = CreateAnonCacheFd();
    ASSERT_GE(dupFd, 0);

    EXPECT_FALSE(writer.AddCacheFile(0, dupFd));
    EXPECT_EQ(fcntl(dupFd, F_GETFD), 0);
    close(dupFd);
}

HWTEST_F(CacheFileWriterTest, WriteWithPayloadStoresCombinedRecord, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    uint8_t header[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint8_t payload[4] = {9, 10, 11, 12};
    ASSERT_TRUE(writer.WriteWithPayload(header, sizeof(header), payload, sizeof(payload)));
    ASSERT_TRUE(writer.Flush());
    std::string content = FinalizeAndRead(writer);
    EXPECT_GT(content.size(), sizeof(uint32_t) + sizeof(header));
}

HWTEST_F(CacheFileWriterTest, WriteWithExtraDataAllParts, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    
    uint8_t header[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint8_t payload[4] = {9, 10, 11, 12};
    uint8_t firstExtra[6] = {13, 14, 15, 16, 17, 18};
    uint8_t secondExtra[4] = {19, 20, 21, 22};
    
    ASSERT_TRUE(writer.WriteWithExtraData(header, sizeof(header), payload, sizeof(payload),
        firstExtra, sizeof(firstExtra), secondExtra, sizeof(secondExtra)));
    ASSERT_TRUE(writer.Flush());
    
    std::string content = FinalizeAndRead(writer);
    uint32_t expectedTotalSize = sizeof(header) + sizeof(payload) + sizeof(firstExtra) + sizeof(secondExtra);
    EXPECT_GE(content.size(), sizeof(uint32_t) + expectedTotalSize);
}

HWTEST_F(CacheFileWriterTest, WriteWithExtraDataNoPayload, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    
    uint8_t header[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint8_t firstExtra[6] = {13, 14, 15, 16, 17, 18};
    uint8_t secondExtra[4] = {19, 20, 21, 22};
    
    ASSERT_TRUE(writer.WriteWithExtraData(header, sizeof(header), nullptr, 0,
        firstExtra, sizeof(firstExtra), secondExtra, sizeof(secondExtra)));
    ASSERT_TRUE(writer.Flush());
    
    std::string content = FinalizeAndRead(writer);
    EXPECT_GT(content.size(), sizeof(uint32_t));
}

HWTEST_F(CacheFileWriterTest, WriteWithExtraDataNoFirstExtra, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    
    uint8_t header[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint8_t payload[4] = {9, 10, 11, 12};
    uint8_t secondExtra[4] = {19, 20, 21, 22};
    
    ASSERT_TRUE(writer.WriteWithExtraData(header, sizeof(header), payload, sizeof(payload),
        nullptr, 0, secondExtra, sizeof(secondExtra)));
    ASSERT_TRUE(writer.Flush());
    
    std::string content = FinalizeAndRead(writer);
    EXPECT_GT(content.size(), sizeof(uint32_t));
}

HWTEST_F(CacheFileWriterTest, WriteWithExtraDataNoSecondExtra, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    
    uint8_t header[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint8_t payload[4] = {9, 10, 11, 12};
    uint8_t firstExtra[6] = {13, 14, 15, 16, 17, 18};
    
    ASSERT_TRUE(writer.WriteWithExtraData(header, sizeof(header), payload, sizeof(payload),
        firstExtra, sizeof(firstExtra), nullptr, 0));
    ASSERT_TRUE(writer.Flush());
    
    std::string content = FinalizeAndRead(writer);
    EXPECT_GT(content.size(), sizeof(uint32_t));
}

HWTEST_F(CacheFileWriterTest, WriteWithExtraDataOnlyHeader, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    
    uint8_t header[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    
    ASSERT_TRUE(writer.WriteWithExtraData(header, sizeof(header), nullptr, 0, nullptr, 0, nullptr, 0));
    ASSERT_TRUE(writer.Flush());
    
    std::string content = FinalizeAndRead(writer);
    EXPECT_GT(content.size(), sizeof(uint32_t));
}

HWTEST_F(CacheFileWriterTest, WriteWithExtraDataNullHeader, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    
    EXPECT_FALSE(writer.WriteWithExtraData(nullptr, 0, nullptr, 0, nullptr, 0, nullptr, 0));
}

HWTEST_F(CacheFileWriterTest, WriteWithExtraDataZeroSize, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    
    uint8_t header[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    
    EXPECT_FALSE(writer.WriteWithExtraData(header, 0, nullptr, 0, nullptr, 0, nullptr, 0));
}

HWTEST_F(CacheFileWriterTest, WriteWithExtraDataExceedsCacheSize, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    
    size_t hugeSize = MMAP_FILE_SIZE + 1;
    std::vector<uint8_t> hugeData(hugeSize, 0);
    
    EXPECT_FALSE(writer.WriteWithExtraData(hugeData.data(), hugeSize, nullptr, 0, nullptr, 0, nullptr, 0));
}

HWTEST_F(CacheFileWriterTest, WriteWithExtraDataBeforeInit, TestSize.Level0)
{
    CacheFileWriter writer(1);
    
    uint8_t header[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    
    EXPECT_FALSE(writer.WriteWithExtraData(header, sizeof(header), nullptr, 0, nullptr, 0, nullptr, 0));
}

HWTEST_F(CacheFileWriterTest, WriteWithExtraDataAfterEnd, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    
    uint8_t header[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    ASSERT_TRUE(writer.Write(header, sizeof(header)));
    
    writer.SetCacheFileWriterEnd();
    
    EXPECT_FALSE(writer.WriteWithExtraData(header, sizeof(header), nullptr, 0, nullptr, 0, nullptr, 0));
}

HWTEST_F(CacheFileWriterTest, WriteWithExtraDataMultipleWrites, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    
    uint8_t header1[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint8_t header2[8] = {11, 12, 13, 14, 15, 16, 17, 18};
    uint8_t firstExtra[4] = {19, 20, 21, 22};
    uint8_t secondExtra[4] = {23, 24, 25, 26};
    
    ASSERT_TRUE(writer.WriteWithExtraData(header1, sizeof(header1), nullptr, 0,
        firstExtra, sizeof(firstExtra), secondExtra, sizeof(secondExtra)));
    ASSERT_TRUE(writer.WriteWithExtraData(header2, sizeof(header2), nullptr, 0,
        firstExtra, sizeof(firstExtra), secondExtra, sizeof(secondExtra)));
    ASSERT_TRUE(writer.Flush());
    
    std::string content = FinalizeAndRead(writer);
    EXPECT_GT(content.size(), sizeof(uint32_t) * 2);
}

/*
 * @tc.name: UpdateBackpressureStateSetsDelay
 * @tc.desc: test UpdateBackpressureState sets currentBackpressureDelay_ correctly.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, UpdateBackpressureStateSetsDelay, TestSize.Level0)
{
    CacheFileWriter writer(1);
    
    BackpressureStateMsg state;
    state.recommendedDelayNs = 50000;
    
    writer.UpdateBackpressureState(state);
    
    EXPECT_EQ(writer.currentBackpressureDelay_.load(), 50000u);
}

/*
 * @tc.name: UpdateBackpressureStateOverwritesPrevious
 * @tc.desc: test UpdateBackpressureState overwrites previous delay value.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, UpdateBackpressureStateOverwritesPrevious, TestSize.Level0)
{
    CacheFileWriter writer(1);
    
    BackpressureStateMsg state1;
    state1.recommendedDelayNs = 20000;
    writer.UpdateBackpressureState(state1);
    EXPECT_EQ(writer.currentBackpressureDelay_.load(), 20000u);
    
    BackpressureStateMsg state2;
    state2.recommendedDelayNs = 80000;
    writer.UpdateBackpressureState(state2);
    EXPECT_EQ(writer.currentBackpressureDelay_.load(), 80000u);
}

/*
 * @tc.name: ShouldApplyBackpressureReturnsFalseWhenStopMode
 * @tc.desc: test ShouldApplyBackpressure returns false when stopModeEnabled_ is true.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, ShouldApplyBackpressureReturnsFalseWhenStopMode, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.stopModeEnabled_ = true;
    writer.currentBackpressureDelay_ = 50000;
    
    EXPECT_FALSE(writer.ShouldApplyBackpressure());
}

/*
 * @tc.name: ShouldApplyBackpressureReturnsFalseWhenEnded
 * @tc.desc: test ShouldApplyBackpressure returns false when isCacheFileEnded_ is true.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, ShouldApplyBackpressureReturnsFalseWhenEnded, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.isCacheFileEnded_ = true;
    writer.currentBackpressureDelay_ = 50000;
    
    EXPECT_FALSE(writer.ShouldApplyBackpressure());
}

/*
 * @tc.name: ShouldApplyBackpressureReturnsFalseWhenZeroDelay
 * @tc.desc: test ShouldApplyBackpressure returns false when currentBackpressureDelay_ is zero.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, ShouldApplyBackpressureReturnsFalseWhenZeroDelay, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.currentBackpressureDelay_ = 0;
    
    EXPECT_FALSE(writer.ShouldApplyBackpressure());
}

/*
 * @tc.name: ShouldApplyBackpressureSamplingRate
 * @tc.desc: test ShouldApplyBackpressure returns true only at sample rate intervals.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, ShouldApplyBackpressureSamplingRate, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.currentBackpressureDelay_ = 50000;
    writer.delayCount_ = 0;
    
    uint32_t trueCount = 0;
    uint32_t falseCount = 0;
    
    for (int i = 0; i < 100; ++i) {
        if (writer.ShouldApplyBackpressure()) {
            trueCount++;
        } else {
            falseCount++;
        }
    }
    
    EXPECT_EQ(trueCount, 100 / BACKPRESSURE_SAMPLE_SIZE);
    EXPECT_GT(falseCount, 0u);
}

/*
 * @tc.name: ShouldApplyBackpressureCounterOverflow
 * @tc.desc: test ShouldApplyBackpressure handles counter overflow correctly.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, ShouldApplyBackpressureCounterOverflow, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.currentBackpressureDelay_ = 50000;
    writer.delayCount_ = UINT64_MAX - 1;
    
    EXPECT_TRUE(writer.ShouldApplyBackpressure());
    EXPECT_EQ(writer.delayCount_.load(), 0);
}

/*
 * @tc.name: ShouldApplyBackpressureConsecutiveCalls
 * @tc.desc: test ShouldApplyBackpressure behavior across consecutive calls.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, ShouldApplyBackpressureConsecutiveCalls, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.currentBackpressureDelay_ = 50000;
    writer.delayCount_ = 0;
    
    EXPECT_FALSE(writer.ShouldApplyBackpressure());
    EXPECT_FALSE(writer.ShouldApplyBackpressure());
    EXPECT_FALSE(writer.ShouldApplyBackpressure());
    EXPECT_TRUE(writer.ShouldApplyBackpressure());
    EXPECT_FALSE(writer.ShouldApplyBackpressure());
}

/*
 * @tc.name: ApplyBackpressureDelayAppliesNonZeroDelay
 * @tc.desc: test ApplyBackpressureDelay applies delay when delay is non-zero and within limit.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, ApplyBackpressureDelayAppliesNonZeroDelay, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.currentBackpressureDelay_ = BACKPRESSURE_HIGH_DELAY_NS;
    writer.stopModeEnabled_ = false;
    writer.isCacheFileEnded_ = false;
    
    auto start = std::chrono::steady_clock::now();
    writer.ApplyBackpressureDelay();
    auto elapsed = std::chrono::steady_clock::now() - start;
    
    EXPECT_GE(elapsed, std::chrono::microseconds(50));
    EXPECT_LT(elapsed, std::chrono::milliseconds(10));
}

/*
 * @tc.name: ApplyBackpressureDelaySkipsDelayAboveLimit
 * @tc.desc: test ApplyBackpressureDelay skips delay when currentBackpressureDelay_ > BACKPRESSURE_HIGH_DELAY_NS.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, ApplyBackpressureDelaySkipsDelayAboveLimit, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.currentBackpressureDelay_ = BACKPRESSURE_HIGH_DELAY_NS + 1000;
    writer.stopModeEnabled_ = false;
    writer.isCacheFileEnded_ = false;
    
    auto start = std::chrono::steady_clock::now();
    writer.ApplyBackpressureDelay();
    auto elapsed = std::chrono::steady_clock::now() - start;
    
    EXPECT_LT(elapsed, std::chrono::milliseconds(10));
}

/*
 * @tc.name: ApplyBackpressureDelayStopModeFlagCheck
 * @tc.desc: test ApplyBackpressureDelay checks stopModeEnabled_ flag during wait loop.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, ApplyBackpressureDelayStopModeFlagCheck, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.currentBackpressureDelay_ = BACKPRESSURE_HIGH_DELAY_NS;
    writer.stopModeEnabled_ = true;
    writer.isCacheFileEnded_ = false;
    
    auto start = std::chrono::steady_clock::now();
    writer.ApplyBackpressureDelay();
    auto elapsed = std::chrono::steady_clock::now() - start;
    
    EXPECT_LT(elapsed, std::chrono::milliseconds(10));
}

/*
 * @tc.name: ApplyBackpressureDelayCacheEndedFlagCheck
 * @tc.desc: test ApplyBackpressureDelay checks isCacheFileEnded_ flag during wait loop.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, ApplyBackpressureDelayCacheEndedFlagCheck, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.currentBackpressureDelay_ = BACKPRESSURE_HIGH_DELAY_NS;
    writer.stopModeEnabled_ = false;
    writer.isCacheFileEnded_ = true;
    
    auto start = std::chrono::steady_clock::now();
    writer.ApplyBackpressureDelay();
    auto elapsed = std::chrono::steady_clock::now() - start;
    
    EXPECT_LT(elapsed, std::chrono::milliseconds(10));
}

/*
 * @tc.name: ApplyBackpressureDelayZeroDelayCheck
 * @tc.desc: test ApplyBackpressureDelay checks zero delay first.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, ApplyBackpressureDelayZeroDelayCheck, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.currentBackpressureDelay_ = 0;
    writer.stopModeEnabled_ = false;
    writer.isCacheFileEnded_ = false;
    
    auto start = std::chrono::steady_clock::now();
    writer.ApplyBackpressureDelay();
    auto elapsed = std::chrono::steady_clock::now() - start;
    
    EXPECT_LT(elapsed, std::chrono::milliseconds(10));
}

/*
 * @tc.name: BackpressureIntegrationTest
 * @tc.desc: test backpressure mechanism integrated with write operations.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, BackpressureIntegrationTest, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    
    BackpressureStateMsg state;
    state.recommendedDelayNs = 20000;
    writer.UpdateBackpressureState(state);
    
    EXPECT_EQ(writer.currentBackpressureDelay_.load(), 20000u);
    
    writer.delayCount_ = BACKPRESSURE_SAMPLE_SIZE - 1;
    EXPECT_TRUE(writer.ShouldApplyBackpressure());
    
    writer.currentBackpressureDelay_ = 0;
    EXPECT_FALSE(writer.ShouldApplyBackpressure());
}

HWTEST_F(CacheFileWriterTest, MapFileToMemoryCreatesFileMapping, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    int fd = CreateAnonCacheFd();
    ASSERT_GE(fd, 0);
    ASSERT_TRUE(writer.AddCacheFile(0, fd));
    ASSERT_TRUE(writer.SwitchToNextCacheFile());
    ASSERT_TRUE(writer.mmapAddr_ != nullptr);
    EXPECT_EQ(writer.mmapSize_, MMAP_FILE_SIZE);
    EXPECT_EQ(writer.reserved_.load(), DATA_SIZE_HEADER_LEN);
    struct stat st = {};
    EXPECT_EQ(fstat(writer.currentFileFd_, &st), 0);
    EXPECT_EQ(static_cast<uint64_t>(st.st_size), MMAP_FILE_SIZE);
    uint32_t dataSize = 1;
    EXPECT_EQ(pread(writer.currentFileFd_, &dataSize, DATA_SIZE_HEADER_LEN, 0),
        static_cast<ssize_t>(DATA_SIZE_HEADER_LEN));
    EXPECT_EQ(dataSize, 0u);
    writer.Prepare(nullptr);
}

HWTEST_F(CacheFileWriterTest, WriteWithExtraDataOverflowKeepsCursor, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    ASSERT_TRUE(writer.SwitchToNextCacheFile());
    writer.mmapSize_ = DATA_SIZE_HEADER_LEN + sizeof(uint32_t) + 8 + 2;
    uint8_t header[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint8_t payload[4] = {9, 10, 11, 12};
    EXPECT_FALSE(writer.WriteWithExtraData(header, sizeof(header), payload, sizeof(payload),
        nullptr, 0, nullptr, 0));
    EXPECT_EQ(writer.reserved_.load(), DATA_SIZE_HEADER_LEN);
}

/*
 * @tc.name: MapFileToMemoryRejectsInvalidFd
 * @tc.desc: test MapFileToMemory rejects negative fd.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, MapFileToMemoryRejectsInvalidFd, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    EXPECT_FALSE(writer.MapFileToMemory(-1));
}

/*
 * @tc.name: MapFileToMemoryRejectsReadOnlyFd
 * @tc.desc: test MapFileToMemory rejects fd opened without O_RDWR.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, MapFileToMemoryRejectsReadOnlyFd, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    std::string filePath = TEST_CACHE_DIR + "readonly_fd_test";
    constexpr int testFileMode = 0600;
    int fd = open(filePath.c_str(), O_RDONLY | O_CREAT, testFileMode);
    ASSERT_GE(fd, 0);
    EXPECT_FALSE(writer.MapFileToMemory(fd));
    close(fd);
    unlink(filePath.c_str());
}

/*
 * @tc.name: UpdateDataSizeHeaderGuard
 * @tc.desc: test UpdateDataSizeHeader does nothing when mapping is invalid or empty.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, UpdateDataSizeHeaderGuard, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    writer.UpdateDataSizeHeader();
    EXPECT_EQ(writer.reserved_.load(), DATA_SIZE_HEADER_LEN);

    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    ASSERT_TRUE(writer.SwitchToNextCacheFile());
    writer.UpdateDataSizeHeader();
    uint32_t dataSize = 1;
    EXPECT_EQ(pread(writer.currentFileFd_, &dataSize, DATA_SIZE_HEADER_LEN, 0),
        static_cast<ssize_t>(DATA_SIZE_HEADER_LEN));
    EXPECT_EQ(dataSize, 0u);
    writer.Prepare(nullptr);
}
/*
 * @tc.name: PrepareRecordWriteRejectsZeroTotalSize
 * @tc.desc: test PrepareRecordWrite rejects zero record size before writing.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, PrepareRecordWriteRejectsZeroTotalSize, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    ASSERT_TRUE(writer.SwitchToNextCacheFile());
    uint32_t outOff = 0;
    EXPECT_FALSE(writer.PrepareRecordWrite(0, sizeof(uint32_t), outOff));
    EXPECT_EQ(writer.reserved_.load(), DATA_SIZE_HEADER_LEN);
    writer.Prepare(nullptr);
}

/*
 * @tc.name: PrepareRecordWriteRejectsWithoutWritableFile
 * @tc.desc: test PrepareRecordWrite fails when no writable file is available.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, PrepareRecordWriteRejectsWithoutWritableFile, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    uint32_t outOff = 0;
    EXPECT_FALSE(writer.PrepareRecordWrite(TEST_DATA_SIZE, sizeof(uint32_t) + TEST_DATA_SIZE, outOff));
    EXPECT_EQ(writer.reserved_.load(), DATA_SIZE_HEADER_LEN);
    EXPECT_EQ(writer.droppedRecordCount_.load(), 1u);
}

static void WriteRecordsRepeatedly(CacheFileWriter& writer, int count, std::atomic<int>& okCount)
{
    uint8_t data[TEST_DATA_SIZE] = {0x5A};
    for (int i = 0; i < count; ++i) {
        if (writer.Write(data, sizeof(data))) {
            okCount.fetch_add(1, std::memory_order_relaxed);
        }
    }
}

/*
 * @tc.name: ConcurrentWritesDoNotInterleave
 * @tc.desc: multiple hook threads write contiguous records and advance the cursor correctly
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, ConcurrentWritesDoNotInterleave, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    constexpr int threadCount = 8;
    constexpr int perThread = 200;
    std::vector<std::thread> threads;
    std::atomic<int> okCount{0};
    for (int t = 0; t < threadCount; ++t) {
        threads.emplace_back(WriteRecordsRepeatedly, std::ref(writer), perThread, std::ref(okCount));
    }
    for (auto& th : threads) {
        th.join();
    }
    EXPECT_EQ(okCount.load(), threadCount * perThread);
    EXPECT_EQ(writer.fileRecordCount_.load(), static_cast<uint32_t>(threadCount * perThread));
    uint32_t expected = DATA_SIZE_HEADER_LEN +
        static_cast<uint32_t>(threadCount * perThread * (sizeof(uint32_t) + TEST_DATA_SIZE));
    EXPECT_EQ(writer.reserved_.load(), expected);
    writer.Prepare(nullptr);
}

/*
 * @tc.name: FlushCallbackMallocReentryNoDeadlock
 * @tc.desc: the file event callback mallocs (simulating IPC internals re-entering the hook);
 *           the flush thread must not deadlock against writers, and writes must still succeed.
 * @tc.type: FUNC
 */
HWTEST_F(CacheFileWriterTest, FlushCallbackMallocReentryNoDeadlock, TestSize.Level0)
{
    std::vector<FileEventRecord> events;
    CacheFileWriter writer(1);
    writer.Prepare([&events, &writer](uint16_t fileIndex, uint16_t eventType, int fd) {
        FileEventRecord record = {fileIndex, eventType, -1};
        if (fd >= 0) {
            record.dupFd = dup(fd);
        }
        events.push_back(record);
        void* p = malloc(64);
        if (p != nullptr) {
            free(p);
        }
        return true;
    });
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    ASSERT_TRUE(writer.AddCacheFile(1, CreateAnonCacheFd()));
    uint8_t data[TEST_DATA_SIZE] = {0x5A};
    ASSERT_TRUE(writer.Write(data, sizeof(data)));
    {
        std::lock_guard<std::mutex> lock(writer.fileMutex_);
        writer.mmapSize_ = DATA_SIZE_HEADER_LEN + sizeof(uint32_t) + TEST_DATA_SIZE + 8;
    }
    ASSERT_TRUE(writer.Write(data, sizeof(data)));
    EXPECT_FALSE(events.empty());
    for (auto& ev : events) {
        if (ev.dupFd >= 0) {
            close(ev.dupFd);
        }
    }
    writer.Prepare(nullptr);
}

HWTEST_F(CacheFileWriterTest, RotationDrainTimeoutKeepsMapping, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    ASSERT_TRUE(writer.SwitchToNextCacheFile());
    uint8_t data[TEST_DATA_SIZE] = {0x5A};
    ASSERT_TRUE(writer.Write(data, sizeof(data)));
    uint8_t* mappedAddr = writer.mmapAddr_;
    uint32_t oldReserved = writer.reserved_.load();
    writer.activeWriters_.store(1, std::memory_order_release);
    writer.DoFlushAndRotate();
    EXPECT_EQ(writer.mmapAddr_, mappedAddr);
    EXPECT_EQ(writer.reserved_.load(), oldReserved);
    EXPECT_FALSE(writer.draining_.load());
    EXPECT_FALSE(writer.stopModeEnabled_.load());
    writer.activeWriters_.store(0, std::memory_order_release);
}

HWTEST_F(CacheFileWriterTest, EndDrainTimeoutCanBeRetried, TestSize.Level0)
{
    CacheFileWriter writer(1);
    writer.Prepare(nullptr);
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    ASSERT_TRUE(writer.SwitchToNextCacheFile());
    uint8_t data[TEST_DATA_SIZE] = {0x5A};
    ASSERT_TRUE(writer.Write(data, sizeof(data)));
    uint8_t* mappedAddr = writer.mmapAddr_;
    writer.activeWriters_.store(1, std::memory_order_release);
    writer.stopModeEnabled_.store(true, std::memory_order_release);
    writer.SetCacheFileWriterEnd();
    EXPECT_EQ(writer.mmapAddr_, mappedAddr);
    EXPECT_FALSE(writer.isCacheFileEnded_.load());
    writer.activeWriters_.store(0, std::memory_order_release);
    writer.SetCacheFileWriterEnd();
    EXPECT_EQ(writer.mmapAddr_, nullptr);
    EXPECT_TRUE(writer.isCacheFileEnded_.load());
}

HWTEST_F(CacheFileWriterTest, RotationFailuresAllowLaterWrites, TestSize.Level0)
{
    std::atomic<int> readyCalls{0};
    CacheFileWriter writer(1);
    writer.Prepare([&readyCalls](uint16_t fileIndex, uint16_t eventType, int fd) {
        (void)fileIndex;
        (void)fd;
        return eventType != CACHE_FILE_READY || readyCalls.fetch_add(1) > 0;
    });
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    uint8_t data[TEST_DATA_SIZE] = {0x5A};
    ASSERT_TRUE(writer.Write(data, sizeof(data)));
    writer.DoFlushAndRotate();
    EXPECT_GE(writer.currentFileFd_, 0);
    EXPECT_EQ(writer.reserved_.load(), DATA_SIZE_HEADER_LEN);
    EXPECT_FALSE(writer.stopModeEnabled_.load());
    writer.DoFlushAndRotate();
    EXPECT_EQ(writer.currentFileFd_, -1);
    EXPECT_EQ(writer.mmapAddr_, nullptr);
    EXPECT_FALSE(writer.stopModeEnabled_.load());
    ASSERT_TRUE(writer.AddCacheFile(1, CreateAnonCacheFd()));
    EXPECT_TRUE(writer.Write(data, sizeof(data)));
    EXPECT_EQ(writer.currentFileIndex_, 1);
    EXPECT_FALSE(writer.stopModeEnabled_.load());
    writer.Prepare(nullptr);
}

HWTEST_F(CacheFileWriterTest, EndReadyFailureCanBeRetried, TestSize.Level0)
{
    std::vector<uint16_t> events;
    CacheFileWriter writer(1);
    writer.Prepare([&events](uint16_t fileIndex, uint16_t eventType, int fd) {
        (void)fileIndex;
        (void)fd;
        events.push_back(eventType);
        return eventType != CACHE_FILE_READY || events.size() > 1;
    });
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    uint8_t data[TEST_DATA_SIZE] = {0x5A};
    ASSERT_TRUE(writer.Write(data, sizeof(data)));
    writer.SetCacheFileWriterEnd();
    EXPECT_FALSE(writer.isCacheFileEnded_.load());
    EXPECT_FALSE(writer.stopEventSent_.load());
    EXPECT_GE(writer.currentFileFd_, 0);
    writer.SetCacheFileWriterEnd();
    EXPECT_TRUE(writer.isCacheFileEnded_.load());
    EXPECT_TRUE(writer.stopEventSent_.load());
    EXPECT_EQ(writer.currentFileFd_, -1);
    ASSERT_EQ(events.size(), 3u);
    EXPECT_EQ(events[0], CACHE_FILE_READY);
    EXPECT_EQ(events[1], CACHE_FILE_READY);
    EXPECT_EQ(events[2], CACHE_FILE_STOP);
    writer.Prepare(nullptr);
}

HWTEST_F(CacheFileWriterTest, EndStopFailureCanBeRetried, TestSize.Level0)
{
    int readyCalls = 0;
    int stopCalls = 0;
    CacheFileWriter writer(1);
    writer.Prepare([&readyCalls, &stopCalls](uint16_t fileIndex, uint16_t eventType, int fd) {
        (void)fileIndex;
        (void)fd;
        if (eventType == CACHE_FILE_READY) {
            ++readyCalls;
            return true;
        }
        ++stopCalls;
        return stopCalls > 1;
    });
    ASSERT_TRUE(writer.AddCacheFile(0, CreateAnonCacheFd()));
    uint8_t data[TEST_DATA_SIZE] = {0x5A};
    ASSERT_TRUE(writer.Write(data, sizeof(data)));
    writer.SetCacheFileWriterEnd();
    EXPECT_FALSE(writer.isCacheFileEnded_.load());
    EXPECT_FALSE(writer.stopEventSent_.load());
    writer.SetCacheFileWriterEnd();
    EXPECT_TRUE(writer.isCacheFileEnded_.load());
    EXPECT_TRUE(writer.stopEventSent_.load());
    EXPECT_EQ(readyCalls, 1);
    EXPECT_EQ(stopCalls, 2);
    writer.Prepare(nullptr);
}
} // namespace
