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
#include <fcntl.h>
#include <gtest/gtest.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <unistd.h>
#include <algorithm>
#include "hook_client.h"
#include "hook_socket_client_mock.h"
#include "musl_preinit_common.h"
#include "init_param.h"
#include <memory_trace.h>

using namespace testing::ext;

void* hook_mmap(void*(*fn)(void*, size_t, int, int, int, off_t),
    void* addr, size_t length, int prot, int flags, int fd, off_t offset);

namespace {
constexpr uint32_t SIZE = 1024;
constexpr uint32_t RESIZE = 2048;
constexpr unsigned int WAIT_THREAD_TIME = 3;

void* FakeMmapFailed(void*, size_t, int, int, int, off_t)
{
    return MAP_FAILED;
}

void* FakeMmapFixed(void* addr, size_t, int, int, int, off_t)
{
    return addr;
}

void* FakeMmapDifferentRet(void*, size_t, int, int, int, off_t)
{
    return reinterpret_cast<void*>(0x5000);
}

struct SendInfoVec {
    std::vector<uint64_t>* addrVec = nullptr;
    std::vector<size_t>* sendSizeVec = nullptr;
    std::vector<size_t>* payloadSizeVec = nullptr;
};

class HookClientExternTest : public ::testing::Test {
public:
    static void SetUpTestCase()
    {
        ohos_malloc_hook_initialize(&__libc_malloc_default_dispatch, nullptr, nullptr);
        ohos_malloc_hook_on_start(nullptr, false);
    }
    static void TearDownTestCase()
    {
        ohos_malloc_hook_on_end();
        sleep(WAIT_THREAD_TIME);
    }
    void SetUp() {}
    void TearDown() {}

    void StartMock(std::vector<int> &typeVec, std::vector<int> &sizeVec)
    {
        SendInfoVec sendInfo;
        StartMockClient(typeVec, sizeVec, sendInfo);
    }

    void StartMock(std::vector<int> &typeVec, std::vector<int> &sizeVec, std::vector<uint64_t> &addrVec)
    {
        SendInfoVec sendInfo = {&addrVec, nullptr, nullptr};
        StartMockClient(typeVec, sizeVec, sendInfo);
    }

    void StartMock(std::vector<int> &typeVec, std::vector<int> &sizeVec, std::vector<uint64_t> &addrVec,
        std::vector<size_t> &sendSizeVec, std::vector<size_t> &payloadSizeVec)
    {
        SendInfoVec sendInfo = {&addrVec, &sendSizeVec, &payloadSizeVec};
        StartMockClient(typeVec, sizeVec, sendInfo);
    }

    void StartMockClient(std::vector<int> &typeVec, std::vector<int> &sizeVec, SendInfoVec sendInfo)
    {
        g_hookReady = true;
        g_hookPid.store(getpid());
        g_clientConfig.filterSize = 1;
        std::shared_ptr<MockHookSocketClient> mockClient = std::make_shared<MockHookSocketClient>();
        g_hookClient = mockClient; // 替换旧 mock 会触发其析构(~HookSocketClient 置 g_disableHook=true)
        g_disableHook = false;     // 因此在替换之后置 false,覆盖析构的置位

        EXPECT_CALL(*mockClient, SendStackWithPayload(::testing::_, ::testing::_, ::testing::_,
            ::testing::_, ::testing::_)).WillRepeatedly([&typeVec, &sizeVec, sendInfo]
            (const void* data, size_t size, const void* payload, size_t payloadSize, int smbIndex) {
            if (data) {
                const BaseStackRawData* data_ptr = static_cast<const BaseStackRawData*>(data);
                typeVec.push_back(data_ptr->type);
                sizeVec.push_back(data_ptr->mallocSize);
                if (sendInfo.addrVec != nullptr) {
                    sendInfo.addrVec->push_back(reinterpret_cast<uint64_t>(data_ptr->addr));
                }
                if (sendInfo.sendSizeVec != nullptr) {
                    sendInfo.sendSizeVec->push_back(size);
                }
                if (sendInfo.payloadSizeVec != nullptr) {
                    sendInfo.payloadSizeVec->push_back(payloadSize);
                }
            }
            return true;
        });
    }
};

/**
 * @tc.name: native hook
 * @tc.desc: Test hook malloc normal process.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookMallocTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);

    void* mallocBlack = ohos_malloc_hook_malloc(SIZE);
    EXPECT_NE(mallocBlack, nullptr);

    ohos_malloc_hook_free(mallocBlack);

    std::vector<int> expectedTypeVec = {THREAD_NAME_MSG, MALLOC_MSG, FREE_MSG};
    EXPECT_EQ(typeVec, expectedTypeVec);
    std::vector<int> expectedsizeVec = {0, SIZE, 0};
    EXPECT_EQ(sizeVec, expectedsizeVec);
}

/**
 * @tc.name: DropTargetSoUnmatchedMallocTest
 * @tc.desc: Test target so unmatched malloc event is not sent.
 * @tc.type: FUNC
 */
#ifdef __aarch64__
HWTEST_F(HookClientExternTest, DropTargetSoUnmatchedMallocTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);
    g_clientConfig.fpunwind = true;
    g_clientConfig.asyncStackEnable = false;
    g_clientConfig.responseLibraryMode = false;
    g_clientConfig.maxStackDepth = 30;
    g_clientConfig.targetSoName = "libmissing_target.so";
    g_targetLibRange.clear();

    void* mallocBlack = ohos_malloc_hook_malloc(SIZE);
    EXPECT_NE(mallocBlack, nullptr);
    EXPECT_EQ(std::count(typeVec.begin(), typeVec.end(), MALLOC_MSG), 0);

    g_clientConfig.targetSoName = "";
    ohos_malloc_hook_free(mallocBlack);
}
#endif

/**
 * @tc.name: native hook
 * @tc.desc: Test HookReallocTest process.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookReallocTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);

    void* mallocBlack = ohos_malloc_hook_malloc(SIZE);
    EXPECT_NE(mallocBlack, nullptr);

    void* reallocBlack = ohos_malloc_hook_realloc(mallocBlack, RESIZE);
    EXPECT_NE(reallocBlack, nullptr);

    ohos_malloc_hook_free(reallocBlack);

    std::vector<int> expectedTypeVec = {MALLOC_MSG, FREE_MSG, MALLOC_MSG, FREE_MSG};
    EXPECT_EQ(typeVec, expectedTypeVec);
    std::vector<int> expectedsizeVec = {SIZE, 0, RESIZE, 0};
    EXPECT_EQ(sizeVec, expectedsizeVec);
}

/**
 * @tc.name: native hook
 * @tc.desc: Test HookCallocTest process.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookCallocTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);

    void* callocBlack = ohos_malloc_hook_calloc(SIZE, RESIZE);
    EXPECT_NE(callocBlack, nullptr);

    ohos_malloc_hook_free(callocBlack);

    std::vector<int> expectedTypeVec = {MALLOC_MSG, FREE_MSG};
    EXPECT_EQ(typeVec, expectedTypeVec);
    std::vector<int> expectedsizeVec = {SIZE * RESIZE, 0};
    EXPECT_EQ(sizeVec, expectedsizeVec);
}

/**
 * @tc.name: native hook
 * @tc.desc: Test HookVallocTest process.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookVallocTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);

    void* vallocBlack = ohos_malloc_hook_valloc(SIZE);
    EXPECT_EQ(vallocBlack, nullptr);

    ohos_malloc_hook_free(vallocBlack);

    std::vector<int> expectedTypeVec = {FREE_MSG};
    EXPECT_EQ(typeVec, expectedTypeVec);
    std::vector<int> expectedsizeVec = {0};
    EXPECT_EQ(sizeVec, expectedsizeVec);
}

/**
 * @tc.name: native hook
 * @tc.desc: Test HookAliginedAllocTest process.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookAliginedAllocTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);

    void* alignedAllocBlack = ohos_malloc_hook_aligned_alloc(SIZE, RESIZE);
    EXPECT_NE(alignedAllocBlack, nullptr);

    ohos_malloc_hook_free(alignedAllocBlack);

    std::vector<int> expectedTypeVec = {MALLOC_MSG, FREE_MSG};
    EXPECT_EQ(typeVec, expectedTypeVec);
    std::vector<int> expectedsizeVec = {RESIZE, 0};
    EXPECT_EQ(sizeVec, expectedsizeVec);
}

/**
 * @tc.name: native hook
 * @tc.desc: Test HookMmapTest process.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookMmapTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);
    g_clientConfig.mmapDisable = false;
    size_t length = 100;

    // Create temporary file for mmap test
    char tempFile[] = "/data/local/tmp/hook_mmap_test_XXXXXX";
    int fd = mkstemp(tempFile);
    if (fd < 0) {
        // Fallback to anonymous mmap if mkstemp fails
        fd = -1;
    } else {
        char data[length];
        (void)memset_s(data, sizeof(data), 0, length);
        ASSERT_EQ(write(fd, data, length), static_cast<ssize_t>(length));
    }

    int prot = PROT_READ;
    int flags = MAP_PRIVATE;
    off_t offset = 0;
    void* mappedAddr = ohos_malloc_hook_mmap(nullptr, length, prot, flags, fd, offset);
    EXPECT_NE(mappedAddr, nullptr);
    EXPECT_NE(mappedAddr, MAP_FAILED);

    ASSERT_GE(typeVec.size(), 1);
    EXPECT_EQ(typeVec[0], MMAP_FILE_TYPE);
    
    ASSERT_GE(sizeVec.size(), 1);
    EXPECT_EQ(sizeVec[0], static_cast<int>(length));

    if (mappedAddr != nullptr && mappedAddr != MAP_FAILED) {
        munmap(mappedAddr, length);
    }
    if (fd >= 0) {
        close(fd);
        unlink(tempFile);
    }
}

/**
 * @tc.name: native hook
 * @tc.desc: Test HookMmapFailedTest process.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookMmapFailedTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);

    void* result = hook_mmap(FakeMmapFailed, nullptr, SIZE, 0, 0, 1, 0);
    EXPECT_EQ(result, MAP_FAILED);
    EXPECT_TRUE(typeVec.empty());
    EXPECT_TRUE(sizeVec.empty());
}

/**
 * @tc.name: native hook
 * @tc.desc: Test MAP_FIXED mmap sends release event before mmap event.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookMmapFixedReleaseTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    std::vector<uint64_t> addrVec;
    std::vector<size_t> sendSizeVec;
    std::vector<size_t> payloadSizeVec;
    StartMock(typeVec, sizeVec, addrVec, sendSizeVec, payloadSizeVec);
    g_clientConfig.mmapDisable = false;
    g_clientConfig.memtraceEnable = false;
    g_clientConfig.sampleInterval = 0;
    g_clientConfig.fpunwind = false;
    g_clientConfig.asyncStackEnable = false;

    void* fixedAddr = reinterpret_cast<void*>(0x1000);
    void* result = hook_mmap(FakeMmapFixed, fixedAddr, SIZE, PROT_READ, MAP_FIXED | MAP_PRIVATE, -1, 0);
    EXPECT_EQ(result, fixedAddr);

    std::vector<int> expectedTypeVec = {MUNMAP_MSG, MMAP_MSG};
    EXPECT_EQ(typeVec, expectedTypeVec);
    std::vector<int> expectedSizeVec = {SIZE, SIZE};
    EXPECT_EQ(sizeVec, expectedSizeVec);
    ASSERT_EQ(addrVec.size(), expectedTypeVec.size());
    EXPECT_EQ(addrVec[0], reinterpret_cast<uint64_t>(fixedAddr));
    EXPECT_EQ(addrVec[1], reinterpret_cast<uint64_t>(fixedAddr));
    ASSERT_EQ(sendSizeVec.size(), expectedTypeVec.size());
    EXPECT_EQ(sendSizeVec[0], sizeof(BaseStackRawData));
    ASSERT_EQ(payloadSizeVec.size(), expectedTypeVec.size());
    EXPECT_EQ(payloadSizeVec[0], 0);
}

/**
 * @tc.name: native hook
 * @tc.desc: Test HookMunmapTest process.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookMunmapTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);

    size_t length = 100;
    int ret = ohos_malloc_hook_munmap(reinterpret_cast<void*>(0x1000), length);
    EXPECT_NE(ret, -1);

    std::vector<int> expectedTypeVec = {MUNMAP_MSG};
    EXPECT_EQ(typeVec, expectedTypeVec);
    std::vector<int> expectedsizeVec = {length};
    EXPECT_EQ(sizeVec, expectedsizeVec);
}

/**
 * @tc.name: native hook
 * @tc.desc: Test HookMemtraceTest process.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookMemtraceTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);
    g_clientConfig.traceMask = 0;
    g_clientConfig.memtraceEnable = true;
    g_clientConfig.isSaMode = false;

    size_t size = 100;
    const char* tag = nullptr;
    bool isUsing = false;
    ohos_malloc_hook_memtrace(reinterpret_cast<void*>(0x1000), size, tag, isUsing);

    std::vector<int> expectedTypeVec = {MEMORY_UNUSING_MSG};
    EXPECT_EQ(typeVec, expectedTypeVec);
    std::vector<int> expectedsizeVec = {size};
    EXPECT_EQ(sizeVec, expectedsizeVec);
}

/**
 * @tc.name: native hook
 * @tc.desc: Test HookMemHookMemtraceTestSaModetraceTest process.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookMemtraceTestSaMode, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);
    g_clientConfig.traceMask = 0;
    g_clientConfig.memtraceEnable = true;
    g_clientConfig.isSaMode = true;

    size_t size = 100;
    const char* tag = "test";
    bool isUsing = true;
    ohos_malloc_hook_memtrace(reinterpret_cast<void*>(0x1000), size, tag, isUsing);

    std::vector<int> expectedTypeVec = {};
    EXPECT_EQ(typeVec, expectedTypeVec);
    std::vector<int> expectedsizeVec = {};
    EXPECT_EQ(sizeVec, expectedsizeVec);
}

/**
 * @tc.name: native hook
 * @tc.desc: Test HookMemtraceTest process.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookRestraceTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);
    size_t size = 100;
    const char* tag = "test";
    bool isUsing = false;

    g_clientConfig.memtraceEnable = true;
    g_clientConfig.traceMask = 1;
    unsigned long long mask = 0;
    ohos_malloc_hook_restrace(mask, reinterpret_cast<void*>(0x1000), size, tag, isUsing);
    mask = 1;
    ohos_malloc_hook_restrace(mask, reinterpret_cast<void*>(0x1000), size, tag, isUsing);

    std::vector<int> expectedTypeVec = {MEMORY_UNUSING_MSG};
    EXPECT_EQ(typeVec, expectedTypeVec);
    std::vector<int> expectedsizeVec = {size};
    EXPECT_EQ(sizeVec, expectedsizeVec);
}

/**
 * @tc.name: RestraceCloseEventNotSampledByDmaMask
 * @tc.desc: Verify close() events (mask=RES_FD_MASK) bypass sampling when DMA
 *           tracing enabled and sampleInterval set. F-4 guard: mask==RES_FD_MASK
 *           returns false in ShouldSkipRestraceSample, preventing close() events
 *           from being dropped by sampling.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, RestraceCloseEventNotSampledByDmaMask, TestSize.Level1)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);

    g_clientConfig.memtraceEnable = true;
    g_clientConfig.isSaMode = false;
    g_clientConfig.traceMask = RES_FD_DMABUF | RES_DMABUF_MASK;
    g_clientConfig.sampleInterval = 384;

    constexpr int iterations = 10;
    for (int i = 0; i < iterations; ++i) {
        ohos_malloc_hook_restrace(RES_FD_MASK, reinterpret_cast<void*>(0x2000 + i),
            FD_SIZE, TAG_RES_FD_ALL, false);
    }

    constexpr size_t expectedEvents = iterations * 2;
    EXPECT_EQ(typeVec.size(), expectedEvents);
    for (size_t i = 0; i < typeVec.size(); ++i) {
        EXPECT_EQ(typeVec[i], MEMORY_UNUSING_MSG);
    }

    g_clientConfig.sampleInterval = 0;
    g_clientConfig.traceMask = 0;
    g_clientConfig.memtraceEnable = false;
}

/**
 * @tc.name: RestraceFdDmaBufSampledWithInterval
 * @tc.desc: Verify RES_FD_DMABUF events enter sampling when sampleInterval set.
 *           F-4 fix: RES_FD_DMABUF added to sampleMask; events subject to
 *           ShouldSample, producing mixed sent/skipped results.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, RestraceFdDmaBufSampledWithInterval, TestSize.Level1)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);

    g_clientConfig.memtraceEnable = true;
    g_clientConfig.isSaMode = false;
    g_clientConfig.traceMask = RES_FD_DMABUF;
    g_clientConfig.sampleInterval = 384;

    constexpr int iterations = 1000;
    constexpr size_t allocBase = 256;
    for (int i = 0; i < iterations; ++i) {
        ohos_malloc_hook_restrace(RES_FD_DMABUF, reinterpret_cast<void*>(0x3000 + i),
            allocBase + i, TAG_RES_FD_DMABUF, true);
    }

    EXPECT_GT(typeVec.size(), 0u);
    EXPECT_LT(typeVec.size(), static_cast<size_t>(iterations));
    for (size_t i = 0; i < typeVec.size(); ++i) {
        EXPECT_EQ(typeVec[i], MEMORY_USING_MSG);
    }

    g_clientConfig.sampleInterval = 0;
    g_clientConfig.traceMask = 0;
    g_clientConfig.memtraceEnable = false;
}

/**
 * @tc.name: RestraceCloseEventNotSampledByAshmemMask
 * @tc.desc: Verify close() events (mask=RES_FD_MASK) bypass sampling when Ashmem
 *           tracing enabled and sampleInterval set. F-4 guard.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, RestraceCloseEventNotSampledByAshmemMask, TestSize.Level1)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);

    g_clientConfig.memtraceEnable = true;
    g_clientConfig.isSaMode = false;
    g_clientConfig.traceMask = RES_FD_ASHMEM | RES_ASHMEM_MASK;
    g_clientConfig.sampleInterval = 384;

    constexpr int iterations = 10;
    for (int i = 0; i < iterations; ++i) {
        ohos_malloc_hook_restrace(RES_FD_MASK, reinterpret_cast<void*>(0x4000 + i),
            FD_SIZE, TAG_RES_FD_ALL, false);
    }

    EXPECT_EQ(typeVec.size(), static_cast<size_t>(iterations));
    for (size_t i = 0; i < typeVec.size(); ++i) {
        EXPECT_EQ(typeVec[i], MEMORY_UNUSING_MSG);
    }

    g_clientConfig.sampleInterval = 0;
    g_clientConfig.traceMask = 0;
    g_clientConfig.memtraceEnable = false;
}

/**
 * @tc.name: RestraceFdAshmemSampledWithInterval
 * @tc.desc: Verify RES_FD_ASHMEM events enter sampling when sampleInterval set.
 *           F-4 fix: RES_FD_ASHMEM added to sampleMask; events subject to
 *           ShouldSample, producing mixed sent/skipped results.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, RestraceFdAshmemSampledWithInterval, TestSize.Level1)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);

    g_clientConfig.memtraceEnable = true;
    g_clientConfig.isSaMode = false;
    g_clientConfig.traceMask = RES_FD_ASHMEM;
    g_clientConfig.sampleInterval = 384;

    constexpr int iterations = 1000;
    constexpr size_t allocBase = 256;
    for (int i = 0; i < iterations; ++i) {
        ohos_malloc_hook_restrace(RES_FD_ASHMEM, reinterpret_cast<void*>(0x5000 + i),
            allocBase + i, TAG_RES_FD_ASHMEM, true);
    }

    EXPECT_GT(typeVec.size(), 0u);
    EXPECT_LT(typeVec.size(), static_cast<size_t>(iterations));
    for (size_t i = 0; i < typeVec.size(); ++i) {
        EXPECT_EQ(typeVec[i], MEMORY_USING_MSG);
    }

    g_clientConfig.sampleInterval = 0;
    g_clientConfig.traceMask = 0;
    g_clientConfig.memtraceEnable = false;
}

/**
 * @tc.name: RestraceDmaBufDupEventNotSampled
 * @tc.desc: Verify DMA-Buf fd dup events (mask=RES_DMABUF_MASK, size=FD_SIZE,
 *           isUsing=true) bypass sampling when deferDmaSize is true. size=FD_SIZE
 *           is a placeholder, not the real buffer size; sampling with size=1 is
 *           meaningless. Filter check already skips these events via !deferDmaSize;
 *           sampling check should be consistent.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, RestraceDmaBufDupEventNotSampled, TestSize.Level1)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);

    g_clientConfig.memtraceEnable = true;
    g_clientConfig.isSaMode = false;
    g_clientConfig.traceMask = RES_DMABUF_MASK;
    g_clientConfig.sampleInterval = 384;

    constexpr int iterations = 100;
    for (int i = 0; i < iterations; ++i) {
        ohos_malloc_hook_restrace(RES_DMABUF_MASK, reinterpret_cast<void*>(0x6000 + i),
            FD_SIZE, TAG_RES_DMABUF_MASK, true);
    }

    EXPECT_EQ(typeVec.size(), static_cast<size_t>(iterations));
    for (size_t i = 0; i < typeVec.size(); ++i) {
        EXPECT_EQ(typeVec[i], MEMORY_USING_MSG);
    }

    g_clientConfig.sampleInterval = 0;
    g_clientConfig.traceMask = 0;
    g_clientConfig.memtraceEnable = false;
}

/**
 * @tc.name: native hook
 * @tc.desc: Test HookResTraceMoveTest process.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookResTraceMoveTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);
    g_clientConfig.memtraceEnable = true;

    unsigned long long mask = 1;
    g_clientConfig.traceMask = 1;

    size_t size = 100;
    ohos_malloc_hook_resTraceMove(mask, reinterpret_cast<void*>(0x1000), reinterpret_cast<void*>(0x1000), size);

    std::vector<int> expectedTypeVec = {MALLOC_ARKTS};
    EXPECT_EQ(typeVec, expectedTypeVec);
    std::vector<int> expectedsizeVec = {size};
    EXPECT_EQ(sizeVec, expectedsizeVec);
}

/**
 * @tc.name: native hook
 * @tc.desc: Test HookResTraceMove skips send when trace mask mismatches.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookResTraceMoveMaskMismatchTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);
    g_clientConfig.memtraceEnable = true;
    g_clientConfig.traceMask = 0;

    size_t size = 100;
    ohos_malloc_hook_resTraceMove(1, reinterpret_cast<void*>(0x1000), reinterpret_cast<void*>(0x1000), size);

    EXPECT_TRUE(typeVec.empty());
    EXPECT_TRUE(sizeVec.empty());
}

/**
 * @tc.name: native hook
 * @tc.desc: Test HookResTraceFreeRegionTest process.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookResTraceFreeRegionTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);
    g_clientConfig.memtraceEnable = true;

    unsigned long long mask = 1;
    g_clientConfig.traceMask = 1;
    size_t size = 100;
    ohos_malloc_hook_resTraceFreeRegion(mask, reinterpret_cast<void*>(0x1000), size);

    std::vector<int> expectedTypeVec = {FREE_ARKTS};
    EXPECT_EQ(typeVec, expectedTypeVec);
    std::vector<int> expectedsizeVec = {size};
    EXPECT_EQ(sizeVec, expectedsizeVec);
}

/**
 * @tc.name: native hook
 * @tc.desc: Test HookResTraceFreeRegion skips send when trace mask mismatches.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookResTraceFreeRegionMaskMismatchTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);
    g_clientConfig.memtraceEnable = true;
    g_clientConfig.traceMask = 0;

    size_t size = 100;
    ohos_malloc_hook_resTraceFreeRegion(1, reinterpret_cast<void*>(0x1000), size);

    EXPECT_TRUE(typeVec.empty());
    EXPECT_TRUE(sizeVec.empty());
}

/**
 * @tc.name: native hook
 * @tc.desc: Test HookPrctlTest process.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookPrctlTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);
    g_clientConfig.mmapDisable = false;

    int option = PR_SET_VMA;
    unsigned long arg2 = PR_SET_VMA_ANON_NAME;
    size_t size = 100;
    const char* name = "test_name";
    unsigned long arg5 = reinterpret_cast<unsigned long>(const_cast<char*>(name));
    int ret = ohos_malloc_hook_prctl(option, arg2, 0x1000, size, arg5);
    EXPECT_EQ(ret, -1);

    std::vector<int> expectedTypeVec = {PR_SET_VMA_MSG};
    EXPECT_EQ(typeVec, expectedTypeVec);
    std::vector<int> expectedsizeVec = {size};
    EXPECT_EQ(sizeVec, expectedsizeVec);
}

/**
 * @tc.name: native hook
 * @tc.desc: Test HookSendHookMiscDataTest process.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookSendHookMiscDataTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);

    uint64_t id = 0;
    size_t stackSize = 0;
    uint32_t jsStackData = 1;
    bool ret = ohos_malloc_hook_send_hook_misc_data(id, nullptr, stackSize, jsStackData);
    EXPECT_EQ(ret, true);

    ret = ohos_malloc_hook_send_hook_misc_data(id, nullptr, stackSize, 0);
    EXPECT_EQ(ret, false);

    std::vector<int> expectedTypeVec = {JS_STACK_MSG};
    EXPECT_EQ(typeVec, expectedTypeVec);
    std::vector<int> expectedsizeVec = {0};
    EXPECT_EQ(sizeVec, expectedsizeVec);
}


/**
 * @tc.name: HookMmapSpecificAddrOnlyAddrNotNullTest
 * @tc.desc: Test hook_mmap with mmapSpecificAddrOnly=true and addr != nullptr collects event with addr (not ret).
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookMmapSpecificAddrOnlyAddrNotNullTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    std::vector<uint64_t> addrVec;
    StartMock(typeVec, sizeVec, addrVec);
    g_clientConfig.mmapDisable = false;
    g_clientConfig.memtraceEnable = false;
    g_clientConfig.sampleInterval = 0;
    g_clientConfig.fpunwind = false;
    g_clientConfig.asyncStackEnable = false;
    g_clientConfig.mmapSpecificAddrOnly = true;

    void* addr = reinterpret_cast<void*>(0x2000);
    void* result = hook_mmap(FakeMmapDifferentRet, addr, SIZE, PROT_READ, MAP_PRIVATE, -1, 0);
    EXPECT_EQ(result, reinterpret_cast<void*>(0x5000));

    ASSERT_GE(typeVec.size(), 1);
    auto mmapIt = std::find(typeVec.begin(), typeVec.end(), MMAP_MSG);
    ASSERT_NE(mmapIt, typeVec.end());
    size_t mmapIdx = std::distance(typeVec.begin(), mmapIt);
    EXPECT_EQ(addrVec[mmapIdx], reinterpret_cast<uint64_t>(addr));
    g_clientConfig.mmapSpecificAddrOnly = false;
}

/**
 * @tc.name: HookMmapSpecificAddrOnlyAddrNullTest
 * @tc.desc: Test hook_mmap with mmapSpecificAddrOnly=true and addr == nullptr skips collection.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookMmapSpecificAddrOnlyAddrNullTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);
    g_clientConfig.mmapDisable = false;
    g_clientConfig.memtraceEnable = false;
    g_clientConfig.sampleInterval = 0;
    g_clientConfig.fpunwind = false;
    g_clientConfig.asyncStackEnable = false;
    g_clientConfig.mmapSpecificAddrOnly = true;

    void* result = hook_mmap(FakeMmapFixed, nullptr, SIZE, PROT_READ, MAP_PRIVATE, -1, 0);
    EXPECT_NE(result, MAP_FAILED);
    EXPECT_TRUE(typeVec.empty());
    EXPECT_TRUE(sizeVec.empty());
    g_clientConfig.mmapSpecificAddrOnly = false;
}

/**
 * @tc.name: HookMunmapSpecificAddrOnlyTest
 * @tc.desc: Test hook_munmap with mmapSpecificAddrOnly=true skips collection.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookMunmapSpecificAddrOnlyTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);
    g_clientConfig.mmapSpecificAddrOnly = true;

    size_t length = 100;
    int ret = ohos_malloc_hook_munmap(reinterpret_cast<void*>(0x1000), length);
    EXPECT_NE(ret, -1);
    EXPECT_TRUE(typeVec.empty());
    EXPECT_TRUE(sizeVec.empty());
    g_clientConfig.mmapSpecificAddrOnly = false;
}

}

/**
 * @tc.name: HookMmapAnonOnlyAnonymousTest
 * @tc.desc: Test hook_mmap with anonMmapOnly=true and anonymous mmap (MAP_ANONYMOUS) collects MMAP_MSG.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookMmapAnonOnlyAnonymousTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    std::vector<uint64_t> addrVec;
    StartMock(typeVec, sizeVec, addrVec);
    g_clientConfig.mmapDisable = false;
    g_clientConfig.memtraceEnable = false;
    g_clientConfig.sampleInterval = 0;
    g_clientConfig.fpunwind = false;
    g_clientConfig.asyncStackEnable = false;
    g_clientConfig.anonMmapOnly = true;

    void* addr = reinterpret_cast<void*>(0x2000);
    void* result = hook_mmap(FakeMmapDifferentRet, addr, SIZE, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    EXPECT_EQ(result, reinterpret_cast<void*>(0x5000));

    auto mmapIt = std::find(typeVec.begin(), typeVec.end(), MMAP_MSG);
    ASSERT_NE(mmapIt, typeVec.end());
    g_clientConfig.anonMmapOnly = false;
}

/**
 * @tc.name: HookMmapAnonOnlyNonAnonymousTest
 * @tc.desc: Test hook_mmap with anonMmapOnly=true and non-anonymous mmap (no MAP_ANONYMOUS) skips MMAP_MSG.
 * @tc.type: FUNC
 */
HWTEST_F(HookClientExternTest, HookMmapAnonOnlyNonAnonymousTest, TestSize.Level0)
{
    std::vector<int> typeVec;
    std::vector<int> sizeVec;
    StartMock(typeVec, sizeVec);
    g_clientConfig.mmapDisable = false;
    g_clientConfig.memtraceEnable = false;
    g_clientConfig.sampleInterval = 0;
    g_clientConfig.fpunwind = false;
    g_clientConfig.asyncStackEnable = false;
    g_clientConfig.anonMmapOnly = true;

    void* result = hook_mmap(FakeMmapDifferentRet, reinterpret_cast<void*>(0x2000), SIZE,
                             PROT_READ, MAP_PRIVATE, -1, 0);
    EXPECT_EQ(result, reinterpret_cast<void*>(0x5000));
    // non-anonymous mmap (no MAP_ANONYMOUS, fd<0): main rawdata filtered, no MMAP_MSG
    auto mmapIt = std::find(typeVec.begin(), typeVec.end(), MMAP_MSG);
    EXPECT_EQ(mmapIt, typeVec.end());
    g_clientConfig.anonMmapOnly = false;
}
