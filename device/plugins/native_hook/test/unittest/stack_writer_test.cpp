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

#include <dlfcn.h>
#include <gtest/gtest.h>
#include <sys/mman.h>
#include <sys/syscall.h>

#include "async_stack.h"
#include "stack_writer.h"
#include "logging.h"

using namespace testing::ext;

namespace {
constexpr uint32_t BUFFER_SIZE = 1024;
constexpr uint32_t SMB_SIZE = 10 * 4096;
const std::string SMB_NAME = "stackwritertest";
const std::string PLUGIN_NAME = "stackwriter";
const std::string PLUGIN_NAME_SECOND = "stackwriter_second";
const std::string PLUGIN_NAME_THIRD = "stackwriter_third";
void* g_smbAddr = nullptr;
int g_smbFd = 0;

int InitShareMemory()
{
    int fd = syscall(SYS_memfd_create, SMB_NAME.c_str(), 0);
    CHECK_TRUE(fd >= 0, -1, "CreateBlock FAIL SYS_memfd_create");

    int check = ftruncate(fd, SMB_SIZE);
    if (check < 0) {
        close(fd);
        const int bufSize = 256;
        char buf[bufSize] = { 0 };
        strerror_r(errno, buf, bufSize);
        PROFILER_LOG_ERROR(LOG_CORE, "CreateBlock ftruncate ERR : %s", buf);
        return -1;
    }

    g_smbAddr = mmap(nullptr, SMB_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (g_smbAddr == (reinterpret_cast<void *>(-1))) {
        close(fd);
        const int bufSize = 256;
        char buf[bufSize] = { 0 };
        strerror_r(errno, buf, bufSize);
        PROFILER_LOG_ERROR(LOG_CORE, "CreateBlock g_smbAddr mmap ERR : %s", buf);
        return -1;
    }

    ShareMemoryBlock::BlockHeader* header_ = reinterpret_cast<ShareMemoryBlock::BlockHeader*>(g_smbAddr);

    // initialize header infos
    header_->info.readOffset_ = 0;
    header_->info.writeOffset_ = 0;
    header_->info.memorySize_ = SMB_SIZE - sizeof(ShareMemoryBlock::BlockHeader);
    header_->info.bytesCount_ = 0;
    header_->info.chunkCount_ = 0;

    return fd;
}

class StackWriterTest : public ::testing::Test {
public:
    static void SetUpTestCase() {}
    static void TearDownTestCase() {}

    void SetUp()
    {
        g_smbFd = InitShareMemory();
    }
    void TearDown()
    {
        g_smbFd = 0;
    }
};

bool CheckBuffer(uint8_t* buffer, size_t size)
{
    ShareMemoryBlock::BlockHeader* header_ = reinterpret_cast<ShareMemoryBlock::BlockHeader*>(g_smbAddr);
    uint8_t* cmpaddr = (uint8_t*)g_smbAddr + sizeof(ShareMemoryBlock::BlockHeader) + header_->info.readOffset_;
    cmpaddr = cmpaddr + sizeof(uint32_t);

    header_->info.readOffset_ = header_->info.writeOffset_.load();
    if (memcmp(buffer, cmpaddr, size) == 0) {
        return true;
    }
    return false;
}

void RandData(uint8_t* data, int size)
{
    time_t tv = time(nullptr);
    if (tv == -1) {
        tv = 1;
    }
    unsigned int seed = (unsigned int)tv;
    while (--size) {
        data[size] = rand_r(&seed) / (uint8_t)(-1);
    }
}

/**
 * @tc.name: StackWriter
 * @tc.desc: Write data to shared memory through writer.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteaNormalTest, TestSize.Level0)
{
    auto write = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1);
    EXPECT_NE(write->shareMemoryBlock_, nullptr);
    uint8_t buffer1[] = {0x55, 0xAA, 0x55, 0xAA};
    uint8_t buffer2[] = {0x11, 0x22, 0x33, 0x44};
    uint8_t buffer3[] = {0xAA, 0xBB, 0xCC, 0xDD};

    EXPECT_TRUE(write->Write((const void*)buffer1, sizeof(buffer1)));
    EXPECT_TRUE(CheckBuffer(buffer1, sizeof(buffer1)));
    EXPECT_TRUE(write->Write((const void*)buffer2, sizeof(buffer2)));
    EXPECT_TRUE(CheckBuffer(buffer2, sizeof(buffer2)));
    EXPECT_TRUE(write->Write((const void*)buffer3, sizeof(buffer3)));
    EXPECT_TRUE(CheckBuffer(buffer3, sizeof(buffer3)));

    EXPECT_FALSE(write->Write((const void*)buffer3, 0));
    EXPECT_FALSE(write->Write(nullptr, 0));
}

/**
 * @tc.name: StackWriter
 * @tc.desc: Write failure process.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteaFalseTest, TestSize.Level0)
{
    auto write = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, 0, -1);
    EXPECT_EQ(write->shareMemoryBlock_, nullptr);
    uint8_t buffer1[] = {0x55, 0xAA, 0x55, 0xAA};
    uint8_t buffer2[] = {0x11, 0x22, 0x33, 0x44};
    uint8_t buffer3[] = {0xAA, 0xBB, 0xCC, 0xDD};

    EXPECT_FALSE(write->Write((const void*)buffer1, sizeof(buffer1)));
    EXPECT_FALSE(CheckBuffer(buffer1, sizeof(buffer1)));
    EXPECT_FALSE(write->Write((const void*)buffer2, sizeof(buffer2)));
    EXPECT_FALSE(CheckBuffer(buffer2, sizeof(buffer2)));
    EXPECT_FALSE(write->Write((const void*)buffer3, sizeof(buffer3)));
    EXPECT_FALSE(CheckBuffer(buffer3, sizeof(buffer3)));

    EXPECT_FALSE(write->Write((const void*)buffer3, 0));
    EXPECT_FALSE(write->Write(nullptr, 0));
}

/**
 * @tc.name: StackWriter
 * @tc.desc: Write data to shared memory through writer.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteProcessTest, TestSize.Level0)
{
    uint8_t data[BUFFER_SIZE];
    RandData(data, BUFFER_SIZE);
    auto write = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1);
    EXPECT_NE(write->shareMemoryBlock_, nullptr);
    long bytes = BUFFER_SIZE;

    EXPECT_GT(write->Write((const void*)data, sizeof(data)), 0);
    EXPECT_TRUE(CheckBuffer(data, BUFFER_SIZE));
    EXPECT_TRUE(write->Flush());
    write->DoStats(bytes);
    write->Report();

    EXPECT_EQ((int)write->bytesCount_, bytes);
    EXPECT_EQ((int)write->bytesPending_, bytes);
    EXPECT_EQ((int)write->writeCount_, 1);
    EXPECT_EQ((int)write->flushCount_, 1);

    EXPECT_TRUE(write->Flush());
    write->DoStats(bytes);
    write->Report();

    EXPECT_EQ((int)write->bytesCount_, bytes + bytes);
    EXPECT_EQ((int)write->bytesPending_, bytes);
    EXPECT_EQ((int)write->writeCount_, 2);
    EXPECT_EQ((int)write->flushCount_, 2);
}

/**
 * @tc.name: StackWriter
 * @tc.desc: Write data to shared memory with blocked mode.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriterSyncTest, TestSize.Level0)
{
    auto write = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, true);
    EXPECT_NE(write->shareMemoryBlock_, nullptr);
    uint8_t buffer1[] = {0x55, 0xAA, 0x55, 0xAA};
    uint8_t buffer2[] = {0x11, 0x22, 0x33, 0x44};
    uint8_t buffer3[] = {0xAA, 0xBB, 0xCC, 0xDD};
    uint8_t buffer4[] = {0xCC, 0xDD, 0xBB, 0xEE};

    EXPECT_FALSE(write->WriteWithPayloadTimeout(nullptr, 0, nullptr, 0, nullptr));
    EXPECT_TRUE(write->WriteWithPayloadTimeout((const void*)buffer1, sizeof(buffer1),
        (const void*)buffer2, sizeof(buffer2), nullptr));
    EXPECT_TRUE(CheckBuffer(buffer1, sizeof(buffer1)));
    write->blocked_ = false;
    EXPECT_TRUE(write->WriteWithPayloadTimeout((const void*)buffer3, sizeof(buffer3),
        (const void*)buffer4, sizeof(buffer4), nullptr));
    EXPECT_TRUE(CheckBuffer(buffer3, sizeof(buffer3)));
    EXPECT_FALSE(write->Write(nullptr, 0));
    EXPECT_FALSE(write->WriteWithPayloadTimeout((const void*)buffer3, 0, nullptr, 0, nullptr));
    EXPECT_FALSE(write->WriteWithPayloadTimeout(nullptr, 0, nullptr, 0, nullptr));
}

/**
 * @tc.name: WriteWithPayloadTimeout
 * @tc.desc: test WriteWithPayloadTimeout with normal case.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteWithPayloadTimeoutNormalTest, TestSize.Level0)
{
    auto write = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, false);
    EXPECT_NE(write->shareMemoryBlock_, nullptr);

    uint8_t buffer[] = {0xCC, 0xDD, 0xBB, 0xEE};
    EXPECT_TRUE(write->WriteWithPayloadTimeout((const void*)buffer, sizeof(buffer),
        (const void*)buffer, sizeof(buffer), nullptr));
    EXPECT_TRUE(CheckBuffer(buffer, sizeof(buffer)));
}

/**
 * @tc.name: WriteWithPayloadTimeout
 * @tc.desc: test WriteWithPayloadTimeout with false case.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteWithPayloadTimeoutFalseTest, TestSize.Level0)
{
    auto write = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, 0, -1, true);
    EXPECT_EQ(write->shareMemoryBlock_, nullptr);

    uint8_t buffer[] = {0xAA, 0xBB, 0xCC, 0xDD};
    EXPECT_FALSE(write->WriteWithPayloadTimeout((const void*)buffer, sizeof(buffer),
        (const void*)buffer, sizeof(buffer), nullptr));
    EXPECT_FALSE(CheckBuffer(buffer, sizeof(buffer)));
    EXPECT_FALSE(write->WriteWithPayloadTimeout((const void*)buffer, 0, nullptr, 0, nullptr));
    EXPECT_FALSE(write->WriteWithPayloadTimeout(nullptr, 0, nullptr, 0, nullptr));
}

/**
 * @tc.name: WriteWithPayloadTimeoutTwoSmbTest
 * @tc.desc: test WriteWithPayloadTimeout with two shared memory block.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteWithPayloadTimeoutTwoSmbTest, TestSize.Level0)
{
    uint8_t buffer1[] = {0x55, 0xAA, 0x55, 0xAA};
    uint8_t buffer2[] = {0x11, 0x22, 0x33, 0x44};
    auto writer1 = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, true);
    auto writer2 = std::make_shared<StackWriter>(PLUGIN_NAME_SECOND, SMB_SIZE, InitShareMemory(), -1, true);
    EXPECT_NE(writer1->shareMemoryBlock_, nullptr);
    EXPECT_NE(writer2->shareMemoryBlock_, nullptr);
    EXPECT_TRUE(writer1->WriteWithPayloadTimeout(reinterpret_cast<void*>(buffer1), sizeof(buffer1),
        reinterpret_cast<void*>(buffer1), sizeof(buffer1), nullptr));
    EXPECT_TRUE(writer2->WriteWithPayloadTimeout(reinterpret_cast<void*>(buffer2), sizeof(buffer2),
        reinterpret_cast<void*>(buffer2), sizeof(buffer2), nullptr));
    EXPECT_TRUE(CheckBuffer(buffer2, sizeof(buffer2)));
}

/**
 * @tc.name: WriteWithPayloadTimeoutMultiSmbTest
 * @tc.desc: test WriteWithPayloadTimeout with three shared memory block.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteWithPayloadTimeoutMultiSmbTest, TestSize.Level0)
{
    uint8_t buffer1[] = {0x55, 0xAA, 0x55, 0xAA};
    uint8_t buffer2[] = {0x11, 0x22, 0x33, 0x44};
    uint8_t buffer3[] = {0xAA, 0xBB, 0xCC, 0xDD};
    auto writer1 = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, true);
    auto writer2 = std::make_shared<StackWriter>(PLUGIN_NAME_SECOND, SMB_SIZE, InitShareMemory(), -1, true);
    auto writer3 = std::make_shared<StackWriter>(PLUGIN_NAME_THIRD, SMB_SIZE, InitShareMemory(), -1, true);
    EXPECT_NE(writer1->shareMemoryBlock_, nullptr);
    EXPECT_NE(writer2->shareMemoryBlock_, nullptr);
    EXPECT_NE(writer3->shareMemoryBlock_, nullptr);
    EXPECT_TRUE(writer1->WriteWithPayloadTimeout(reinterpret_cast<void*>(buffer1), sizeof(buffer1),
        reinterpret_cast<void*>(buffer1), sizeof(buffer1), nullptr));
    EXPECT_TRUE(writer2->WriteWithPayloadTimeout(reinterpret_cast<void*>(buffer2), sizeof(buffer2),
        reinterpret_cast<void*>(buffer2), sizeof(buffer2), nullptr));
    EXPECT_TRUE(writer3->WriteWithPayloadTimeout(reinterpret_cast<void*>(buffer3), sizeof(buffer3),
        reinterpret_cast<void*>(buffer3), sizeof(buffer3), nullptr));
    EXPECT_TRUE(CheckBuffer(buffer3, sizeof(buffer3)));
}

/**
 * @tc.name: WriteWithPayloadTimeoutMultiSmbFalseTest
 * @tc.desc: test WriteWithPayloadTimeout with three shared memory block false case.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteWithPayloadTimeoutMultiSmbFalseTest, TestSize.Level0)
{
    uint8_t buffer1[] = {0x55, 0xAA, 0x55, 0xAA};
    uint8_t buffer2[] = {0x11, 0x22, 0x33, 0x44};
    uint8_t buffer3[] = {0xAA, 0xBB, 0xCC, 0xDD};
    auto writer1 = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, true);
    auto writer2 = std::make_shared<StackWriter>(PLUGIN_NAME_SECOND, SMB_SIZE, InitShareMemory(), -1, true);
    auto writer3 = std::make_shared<StackWriter>(PLUGIN_NAME_THIRD, SMB_SIZE, InitShareMemory(), -1, true);
    EXPECT_FALSE(writer1->WriteWithPayloadTimeout(reinterpret_cast<void*>(buffer1), 0, nullptr, 0, nullptr));
    EXPECT_FALSE(writer1->WriteWithPayloadTimeout(nullptr, 0, nullptr, 0, nullptr));
    EXPECT_FALSE(writer2->WriteWithPayloadTimeout(reinterpret_cast<void*>(buffer2), 0, nullptr, 0, nullptr));
    EXPECT_FALSE(writer2->WriteWithPayloadTimeout(nullptr, 0, nullptr, 0, nullptr));
    EXPECT_FALSE(writer3->WriteWithPayloadTimeout(reinterpret_cast<void*>(buffer3), 0, nullptr, 0, nullptr));
    EXPECT_FALSE(writer3->WriteWithPayloadTimeout(nullptr, 0, nullptr, 0, nullptr));
    EXPECT_FALSE(CheckBuffer(buffer1, sizeof(buffer1)));
    EXPECT_FALSE(CheckBuffer(buffer2, sizeof(buffer2)));
    EXPECT_FALSE(CheckBuffer(buffer3, sizeof(buffer3)));
}

/**
 * @tc.name: WriteTimeoutTwoSmbTest
 * @tc.desc: test WriteTimeout with two shared memory block.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteTimeoutTwoSmbTest, TestSize.Level0)
{
    uint8_t buffer1[] = {0x55, 0xAA, 0x55, 0xAA};
    uint8_t buffer2[] = {0x11, 0x22, 0x33, 0x44};
    auto writer1 = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, true);
    auto writer2 = std::make_shared<StackWriter>(PLUGIN_NAME_SECOND, SMB_SIZE, InitShareMemory(), -1, true);
    EXPECT_NE(writer1->shareMemoryBlock_, nullptr);
    EXPECT_NE(writer2->shareMemoryBlock_, nullptr);
    EXPECT_TRUE(writer1->WriteTimeout(reinterpret_cast<void*>(buffer1), sizeof(buffer1)));
    EXPECT_TRUE(writer2->WriteTimeout(reinterpret_cast<void*>(buffer2), sizeof(buffer2)));
    EXPECT_TRUE(CheckBuffer(buffer2, sizeof(buffer2)));
}

/**
 * @tc.name: WriteTimeoutMultiSmbTest
 * @tc.desc: test WriteTimeout with three shared memory block.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteTimeoutMultiSmbTest, TestSize.Level0)
{
    uint8_t buffer1[] = {0x55, 0xAA, 0x55, 0xAA};
    uint8_t buffer2[] = {0x11, 0x22, 0x33, 0x44};
    uint8_t buffer3[] = {0xAA, 0xBB, 0xCC, 0xDD};
    auto writer1 = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, true);
    auto writer2 = std::make_shared<StackWriter>(PLUGIN_NAME_SECOND, SMB_SIZE, InitShareMemory(), -1, true);
    auto writer3 = std::make_shared<StackWriter>(PLUGIN_NAME_THIRD, SMB_SIZE, InitShareMemory(), -1, true);
    EXPECT_NE(writer1->shareMemoryBlock_, nullptr);
    EXPECT_NE(writer2->shareMemoryBlock_, nullptr);
    EXPECT_NE(writer3->shareMemoryBlock_, nullptr);
    EXPECT_TRUE(writer1->WriteTimeout(reinterpret_cast<void*>(buffer1), sizeof(buffer1)));
    EXPECT_TRUE(writer2->WriteTimeout(reinterpret_cast<void*>(buffer2), sizeof(buffer2)));
    EXPECT_TRUE(writer3->WriteTimeout(reinterpret_cast<void*>(buffer3), sizeof(buffer3)));
    EXPECT_TRUE(CheckBuffer(buffer3, sizeof(buffer3)));
}

/**
 * @tc.name: WriteTimeoutMultiSmbFalseTest
 * @tc.desc: test WriteTimeout with three shared memory block false case.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteTimeoutMultiSmbFalseTest, TestSize.Level0)
{
    uint8_t buffer1[] = {0x55, 0xAA, 0x55, 0xAA};
    uint8_t buffer2[] = {0x11, 0x22, 0x33, 0x44};
    uint8_t buffer3[] = {0xAA, 0xBB, 0xCC, 0xDD};
    auto writer1 = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, true);
    auto writer2 = std::make_shared<StackWriter>(PLUGIN_NAME_SECOND, SMB_SIZE, InitShareMemory(), -1, true);
    auto writer3 = std::make_shared<StackWriter>(PLUGIN_NAME_THIRD, SMB_SIZE, InitShareMemory(), -1, true);
    EXPECT_FALSE(writer1->WriteTimeout(reinterpret_cast<void*>(buffer1), 0));
    EXPECT_FALSE(writer1->WriteTimeout(nullptr, 0));
    EXPECT_FALSE(writer2->WriteTimeout(reinterpret_cast<void*>(buffer2), 0));
    EXPECT_FALSE(writer2->WriteTimeout(nullptr, 0));
    EXPECT_FALSE(writer3->WriteTimeout(reinterpret_cast<void*>(buffer3), 0));
    EXPECT_FALSE(writer3->WriteTimeout(nullptr, 0));
    EXPECT_FALSE(CheckBuffer(buffer1, sizeof(buffer1)));
    EXPECT_FALSE(CheckBuffer(buffer2, sizeof(buffer2)));
    EXPECT_FALSE(CheckBuffer(buffer3, sizeof(buffer3)));
}

/**
 * @tc.name: WriteTimeout
 * @tc.desc: Write data to shared memory through writer.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteTimeoutNormalTest, TestSize.Level0)
{
    auto write = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1);
    EXPECT_NE(write->shareMemoryBlock_, nullptr);

    uint8_t buffer[] = {0x55, 0xAA, 0x55, 0xAA};
    EXPECT_TRUE(write->WriteTimeout((const void*)buffer, sizeof(buffer)));
    EXPECT_TRUE(CheckBuffer(buffer, sizeof(buffer)));
    EXPECT_FALSE(write->WriteTimeout((const void*)buffer, 0));
    EXPECT_FALSE(write->WriteTimeout(nullptr, 0));
}

/**
 * @tc.name: WriteTimeout
 * @tc.desc: WriteTimeout failure test.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteTimeoutFalseTest, TestSize.Level0)
{
    auto write = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, 0, -1);
    EXPECT_EQ(write->shareMemoryBlock_, nullptr);

    uint8_t buffer[] = {0xAA, 0xBB, 0xCC, 0xDD};
    EXPECT_FALSE(write->WriteTimeout((const void*)buffer, sizeof(buffer)));
    EXPECT_FALSE(CheckBuffer(buffer, sizeof(buffer)));
    EXPECT_FALSE(write->WriteTimeout((const void*)buffer, 0));
    EXPECT_FALSE(write->WriteTimeout(nullptr, 0));
}

/**
 * @tc.name: StackWriter
 * @tc.desc: StackWriter failure test.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, StackWriterFalseTest, TestSize.Level0)
{
    auto write = std::make_shared<StackWriter>("", SMB_SIZE, 0, -1);
    EXPECT_EQ(write->shareMemoryBlock_, nullptr);

    write = std::make_shared<StackWriter>(PLUGIN_NAME, 0, 0, -1);
    EXPECT_EQ(write->shareMemoryBlock_, nullptr);

    write = std::make_shared<StackWriter>("", 0, 0, -1);
    EXPECT_EQ(write->shareMemoryBlock_, nullptr);

    write = std::make_shared<StackWriter>("", SMB_SIZE, 0, -1, true);
    EXPECT_EQ(write->shareMemoryBlock_, nullptr);

    write = std::make_shared<StackWriter>(PLUGIN_NAME, 0, 0, -1, true);
    EXPECT_EQ(write->shareMemoryBlock_, nullptr);

    write = std::make_shared<StackWriter>("", 0, 0, -1, true);
    EXPECT_EQ(write->shareMemoryBlock_, nullptr);
}

/**
 * @tc.name: WriteWithExtraDataTimeoutAllParts
 * @tc.desc: test WriteWithExtraDataTimeout with all extra data parts.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteWithExtraDataTimeoutAllParts, TestSize.Level0)
{
    auto write = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, false);
    EXPECT_NE(write->shareMemoryBlock_, nullptr);

    uint8_t buffer1[] = {0x55, 0xAA, 0x55, 0xAA};
    uint8_t buffer2[] = {0x11, 0x22, 0x33, 0x44};
    uint8_t buffer3[] = {0xAA, 0xBB, 0xCC, 0xDD};
    uint8_t buffer4[] = {0xCC, 0xDD, 0xBB, 0xEE};

    EXPECT_TRUE(write->WriteWithExtraDataTimeout(reinterpret_cast<const void*>(buffer1), sizeof(buffer1),
        reinterpret_cast<const void*>(buffer2), sizeof(buffer2),
        reinterpret_cast<const void*>(buffer3), sizeof(buffer3),
        reinterpret_cast<const void*>(buffer4), sizeof(buffer4), nullptr));
    EXPECT_TRUE(CheckBuffer(buffer1, sizeof(buffer1)));
}

/**
 * @tc.name: WriteWithExtraDataTimeoutNoPayload
 * @tc.desc: test WriteWithExtraDataTimeout without payload.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteWithExtraDataTimeoutNoPayload, TestSize.Level0)
{
    auto write = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, false);
    EXPECT_NE(write->shareMemoryBlock_, nullptr);

    uint8_t buffer1[] = {0x55, 0xAA, 0x55, 0xAA};
    uint8_t buffer2[] = {0x11, 0x22, 0x33, 0x44};
    uint8_t buffer3[] = {0xAA, 0xBB, 0xCC, 0xDD};

    EXPECT_TRUE(write->WriteWithExtraDataTimeout(reinterpret_cast<const void*>(buffer1), sizeof(buffer1),
        nullptr, 0,
        reinterpret_cast<const void*>(buffer2), sizeof(buffer2),
        reinterpret_cast<const void*>(buffer3), sizeof(buffer3), nullptr));
    EXPECT_TRUE(CheckBuffer(buffer1, sizeof(buffer1)));
}

/**
 * @tc.name: WriteWithExtraDataTimeoutNoFirstExtra
 * @tc.desc: test WriteWithExtraDataTimeout without first extra.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteWithExtraDataTimeoutNoFirstExtra, TestSize.Level0)
{
    auto write = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, false);
    EXPECT_NE(write->shareMemoryBlock_, nullptr);

    uint8_t buffer1[] = {0x55, 0xAA, 0x55, 0xAA};
    uint8_t buffer2[] = {0x11, 0x22, 0x33, 0x44};
    uint8_t buffer3[] = {0xAA, 0xBB, 0xCC, 0xDD};

    EXPECT_TRUE(write->WriteWithExtraDataTimeout(reinterpret_cast<const void*>(buffer1), sizeof(buffer1),
        reinterpret_cast<const void*>(buffer2), sizeof(buffer2),
        nullptr, 0,
        reinterpret_cast<const void*>(buffer3), sizeof(buffer3), nullptr));
    EXPECT_TRUE(CheckBuffer(buffer1, sizeof(buffer1)));
}

/**
 * @tc.name: WriteWithExtraDataTimeoutNoSecondExtra
 * @tc.desc: test WriteWithExtraDataTimeout without second extra.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteWithExtraDataTimeoutNoSecondExtra, TestSize.Level0)
{
    auto write = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, false);
    EXPECT_NE(write->shareMemoryBlock_, nullptr);

    uint8_t buffer1[] = {0x55, 0xAA, 0x55, 0xAA};
    uint8_t buffer2[] = {0x11, 0x22, 0x33, 0x44};
    uint8_t buffer3[] = {0xAA, 0xBB, 0xCC, 0xDD};

    EXPECT_TRUE(write->WriteWithExtraDataTimeout(reinterpret_cast<const void*>(buffer1), sizeof(buffer1),
        reinterpret_cast<const void*>(buffer2), sizeof(buffer2),
        reinterpret_cast<const void*>(buffer3), sizeof(buffer3),
        nullptr, 0, nullptr));
    EXPECT_TRUE(CheckBuffer(buffer1, sizeof(buffer1)));
}

/**
 * @tc.name: WriteWithExtraDataTimeoutOnlyHeader
 * @tc.desc: test WriteWithExtraDataTimeout with only header.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteWithExtraDataTimeoutOnlyHeader, TestSize.Level0)
{
    auto write = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, false);
    EXPECT_NE(write->shareMemoryBlock_, nullptr);

    uint8_t buffer[] = {0x55, 0xAA, 0x55, 0xAA};

    EXPECT_TRUE(write->WriteWithExtraDataTimeout(reinterpret_cast<const void*>(buffer), sizeof(buffer),
        nullptr, 0, nullptr, 0, nullptr, 0, nullptr));
    EXPECT_TRUE(CheckBuffer(buffer, sizeof(buffer)));
}

/**
 * @tc.name: WriteWithExtraDataTimeoutNullHeader
 * @tc.desc: test WriteWithExtraDataTimeout with null header.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteWithExtraDataTimeoutNullHeader, TestSize.Level0)
{
    auto write = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, false);
    EXPECT_NE(write->shareMemoryBlock_, nullptr);

    EXPECT_FALSE(write->WriteWithExtraDataTimeout(nullptr, 0, nullptr, 0, nullptr, 0, nullptr, 0, nullptr));
}

/**
 * @tc.name: WriteWithExtraDataTimeoutZeroSize
 * @tc.desc: test WriteWithExtraDataTimeout with zero size.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteWithExtraDataTimeoutZeroSize, TestSize.Level0)
{
    auto write = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, false);
    EXPECT_NE(write->shareMemoryBlock_, nullptr);

    uint8_t buffer[] = {0x55, 0xAA, 0x55, 0xAA};

    EXPECT_FALSE(write->WriteWithExtraDataTimeout(reinterpret_cast<const void*>(buffer), 0,
        nullptr, 0, nullptr, 0, nullptr, 0, nullptr));
}

/**
 * @tc.name: WriteWithExtraDataTimeoutNoShareMemory
 * @tc.desc: test WriteWithExtraDataTimeout without share memory.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteWithExtraDataTimeoutNoShareMemory, TestSize.Level0)
{
    auto write = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, 0, -1, false);
    EXPECT_EQ(write->shareMemoryBlock_, nullptr);

    uint8_t buffer[] = {0x55, 0xAA, 0x55, 0xAA};

    EXPECT_FALSE(write->WriteWithExtraDataTimeout(reinterpret_cast<const void*>(buffer), sizeof(buffer),
        nullptr, 0, nullptr, 0, nullptr, 0, nullptr));
}

/**
 * @tc.name: WriteWithExtraDataTimeoutBlockedMode
 * @tc.desc: test WriteWithExtraDataTimeout with blocked mode.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteWithExtraDataTimeoutBlockedMode, TestSize.Level0)
{
    auto write = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, true);
    EXPECT_NE(write->shareMemoryBlock_, nullptr);

    uint8_t buffer1[] = {0x55, 0xAA, 0x55, 0xAA};
    uint8_t buffer2[] = {0x11, 0x22, 0x33, 0x44};
    uint8_t buffer3[] = {0xAA, 0xBB, 0xCC, 0xDD};
    uint8_t buffer4[] = {0xCC, 0xDD, 0xBB, 0xEE};

    EXPECT_FALSE(write->WriteWithExtraDataTimeout(nullptr, 0, nullptr, 0, nullptr, 0, nullptr, 0, nullptr));
    EXPECT_TRUE(write->WriteWithExtraDataTimeout(reinterpret_cast<const void*>(buffer1), sizeof(buffer1),
        reinterpret_cast<const void*>(buffer2), sizeof(buffer2),
        reinterpret_cast<const void*>(buffer3), sizeof(buffer3),
        reinterpret_cast<const void*>(buffer4), sizeof(buffer4), nullptr));
    EXPECT_TRUE(CheckBuffer(buffer1, sizeof(buffer1)));
    write->blocked_ = false;
    EXPECT_FALSE(write->WriteWithExtraDataTimeout(reinterpret_cast<const void*>(buffer1), 0,
        nullptr, 0, nullptr, 0, nullptr, 0, nullptr));
    EXPECT_FALSE(write->WriteWithExtraDataTimeout(nullptr, 0, nullptr, 0, nullptr, 0, nullptr, 0, nullptr));
}

/**
 * @tc.name: WriteWithExtraDataTimeoutTwoSmbTest
 * @tc.desc: test WriteWithExtraDataTimeout with two shared memory block.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteWithExtraDataTimeoutTwoSmbTest, TestSize.Level0)
{
    uint8_t buffer1[] = {0x55, 0xAA, 0x55, 0xAA};
    uint8_t buffer2[] = {0x11, 0x22, 0x33, 0x44};
    uint8_t buffer3[] = {0xAA, 0xBB, 0xCC, 0xDD};
    auto writer1 = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, true);
    auto writer2 = std::make_shared<StackWriter>(PLUGIN_NAME_SECOND, SMB_SIZE, InitShareMemory(), -1, true);
    EXPECT_NE(writer1->shareMemoryBlock_, nullptr);
    EXPECT_NE(writer2->shareMemoryBlock_, nullptr);
    EXPECT_TRUE(writer1->WriteWithExtraDataTimeout(reinterpret_cast<const void*>(buffer1), sizeof(buffer1),
        nullptr, 0, reinterpret_cast<const void*>(buffer2), sizeof(buffer2), nullptr, 0, nullptr));
    EXPECT_TRUE(writer2->WriteWithExtraDataTimeout(reinterpret_cast<const void*>(buffer2), sizeof(buffer2),
        nullptr, 0, reinterpret_cast<const void*>(buffer3), sizeof(buffer3), nullptr, 0, nullptr));
    EXPECT_TRUE(CheckBuffer(buffer2, sizeof(buffer2)));
}

/**
 * @tc.name: WriteWithExtraDataTimeoutMultiSmbTest
 * @tc.desc: test WriteWithExtraDataTimeout with three shared memory block.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteWithExtraDataTimeoutMultiSmbTest, TestSize.Level0)
{
    uint8_t buffer1[] = {0x55, 0xAA, 0x55, 0xAA};
    uint8_t buffer2[] = {0x11, 0x22, 0x33, 0x44};
    uint8_t buffer3[] = {0xAA, 0xBB, 0xCC, 0xDD};
    auto writer1 = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, true);
    auto writer2 = std::make_shared<StackWriter>(PLUGIN_NAME_SECOND, SMB_SIZE, InitShareMemory(), -1, true);
    auto writer3 = std::make_shared<StackWriter>(PLUGIN_NAME_THIRD, SMB_SIZE, InitShareMemory(), -1, true);
    EXPECT_NE(writer1->shareMemoryBlock_, nullptr);
    EXPECT_NE(writer2->shareMemoryBlock_, nullptr);
    EXPECT_NE(writer3->shareMemoryBlock_, nullptr);
    EXPECT_TRUE(writer1->WriteWithExtraDataTimeout(reinterpret_cast<const void*>(buffer1), sizeof(buffer1),
        nullptr, 0, nullptr, 0, nullptr, 0, nullptr));
    EXPECT_TRUE(writer2->WriteWithExtraDataTimeout(reinterpret_cast<const void*>(buffer2), sizeof(buffer2),
        nullptr, 0, nullptr, 0, nullptr, 0, nullptr));
    EXPECT_TRUE(writer3->WriteWithExtraDataTimeout(reinterpret_cast<const void*>(buffer3), sizeof(buffer3),
        nullptr, 0, nullptr, 0, nullptr, 0, nullptr));
    EXPECT_TRUE(CheckBuffer(buffer3, sizeof(buffer3)));
}

/**
 * @tc.name: WriteWithExtraDataTimeoutMultiSmbFalseTest
 * @tc.desc: test WriteWithExtraDataTimeout with three shared memory block false case.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, WriteWithExtraDataTimeoutMultiSmbFalseTest, TestSize.Level0)
{
    uint8_t buffer1[] = {0x55, 0xAA, 0x55, 0xAA};
    uint8_t buffer2[] = {0x11, 0x22, 0x33, 0x44};
    uint8_t buffer3[] = {0xAA, 0xBB, 0xCC, 0xDD};
    auto writer1 = std::make_shared<StackWriter>(PLUGIN_NAME, SMB_SIZE, g_smbFd, -1, true);
    auto writer2 = std::make_shared<StackWriter>(PLUGIN_NAME_SECOND, SMB_SIZE, InitShareMemory(), -1, true);
    auto writer3 = std::make_shared<StackWriter>(PLUGIN_NAME_THIRD, SMB_SIZE, InitShareMemory(), -1, true);
    EXPECT_FALSE(writer1->WriteWithExtraDataTimeout(reinterpret_cast<const void*>(buffer1), 0,
        nullptr, 0, nullptr, 0, nullptr, 0, nullptr));
    EXPECT_FALSE(writer1->WriteWithExtraDataTimeout(nullptr, 0, nullptr, 0, nullptr, 0, nullptr, 0, nullptr));
    EXPECT_FALSE(writer2->WriteWithExtraDataTimeout(reinterpret_cast<const void*>(buffer2), 0,
        nullptr, 0, nullptr, 0, nullptr, 0, nullptr));
    EXPECT_FALSE(writer2->WriteWithExtraDataTimeout(nullptr, 0, nullptr, 0, nullptr, 0, nullptr, 0, nullptr));
    EXPECT_FALSE(writer3->WriteWithExtraDataTimeout(reinterpret_cast<const void*>(buffer3), 0,
        nullptr, 0, nullptr, 0, nullptr, 0, nullptr));
    EXPECT_FALSE(writer3->WriteWithExtraDataTimeout(nullptr, 0, nullptr, 0, nullptr, 0, nullptr, 0, nullptr));
    EXPECT_FALSE(CheckBuffer(buffer1, sizeof(buffer1)));
    EXPECT_FALSE(CheckBuffer(buffer2, sizeof(buffer2)));
    EXPECT_FALSE(CheckBuffer(buffer3, sizeof(buffer3)));
}

/**
 * @tc.name: SampleModeExchangeTest
 * @tc.desc: test sample mode is set to FULL on construct and restored on destruct.
 * @tc.type: FUNC
 */
HWTEST_F(StackWriterTest, SampleModeExchangeTest, TestSize.Level0)
{
    const std::string uniqueStackTableName = "unique_stack_table";
    SampleMode before = DfxExchangeSampleMode(SAMPLE_MODE_NONE);
    DfxExchangeSampleMode(before);
    {
        auto writer = std::make_shared<StackWriter>(uniqueStackTableName, SMB_SIZE, g_smbFd, -1);
        SampleMode during = DfxExchangeSampleMode(SAMPLE_MODE_NONE);
        DfxExchangeSampleMode(during);
#if defined(__aarch64__)
        EXPECT_EQ(during, SAMPLE_MODE_FULL);
#endif
    }
    SampleMode after = DfxExchangeSampleMode(SAMPLE_MODE_NONE);
    DfxExchangeSampleMode(after);
#if defined(__aarch64__)
    EXPECT_EQ(after, before);
#endif
}
} // namespace