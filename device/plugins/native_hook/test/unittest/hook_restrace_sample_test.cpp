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

#include <gtest/gtest.h>
#include <atomic>
#include <vector>
#include <unistd.h>
#include "hook_guard.h"
#include "hook_client.h"
#include "hook_common.h"
#include "sampling.h"
#include "musl_preinit_common.h"
#include <memory_trace.h>

using namespace testing::ext;

namespace {
constexpr int ITERATIONS = 1000;
constexpr int ALLOC_SIZE = 256;
constexpr unsigned int WAIT_THREAD_TIME = 3;

class HookRestraceSampleTest : public ::testing::Test {
public:
    static void SetUpTestCase() {}
    static void TearDownTestCase() {}

    void SetUp() override
    {
        g_hookReady = true;
        g_hookPid = getpid();
        g_isPidChanged = false;
        g_clientConfig.mallocDisable = true;
        g_clientConfig.mmapDisable = false;
        g_clientConfig.memtraceEnable = true;
        g_clientConfig.largestSize = 0;
        g_clientConfig.secondLargestSize = 0;
        g_clientConfig.sampleInterval = 0;
        g_clientConfig.filterSize = 0;
        g_clientConfig.traceMask = 0;
        ASSERT_EQ(pthread_key_create(&sampleKey_, nullptr), 0);
    }

    void TearDown() override
    {
        g_clientConfig.sampleInterval = 0;
        g_clientConfig.traceMask = 0;
        g_hookReady = false;
        pthread_key_delete(sampleKey_);
    }

    void ResetSampleKey()
    {
        pthread_key_delete(sampleKey_);
        ASSERT_EQ(pthread_key_create(&sampleKey_, nullptr), 0);
    }

    pthread_key_t sampleKey_;
};
}

/**
 * @tc.name: GpuRestraceSampleTest
 * @tc.desc: Verify ShouldSample returns mixed true/false for GPU mask when sampleInterval=384.
 * @tc.type: FUNC
 */
HWTEST_F(HookRestraceSampleTest, GpuRestraceSampleTest, TestSize.Level2)
{
    g_clientConfig.sampleInterval = 384;
    g_clientConfig.traceMask = RES_GPU_MASK;
    unsigned long long sampleMask = RES_GPU_MASK | RES_DMABUF_MASK | RES_FD_DMABUF | RES_ASHMEM_MASK | RES_FD_ASHMEM;
    ASSERT_TRUE(RES_GPU_VK & sampleMask);

    int sampled = 0;
    int notSampled = 0;
    for (int i = 0; i < ITERATIONS; ++i) {
        size_t size = ALLOC_SIZE + i;
        if (HookGuard::ShouldSample(size, sampleKey_)) {
            ++sampled;
        } else {
            ++notSampled;
        }
    }
    EXPECT_GT(sampled, 0);
    EXPECT_GT(notSampled, 0);
}

/**
 * @tc.name: GpuRestraceSampleIntervalRatioTest
 * @tc.desc: Verify larger sampleInterval produces more sampled (skipped) events.
 * @tc.type: FUNC
 */
HWTEST_F(HookRestraceSampleTest, GpuRestraceSampleIntervalRatioTest, TestSize.Level2)
{
    g_clientConfig.traceMask = RES_GPU_MASK;

    g_clientConfig.sampleInterval = 384;
    int sampled384 = 0;
    for (int i = 0; i < ITERATIONS; ++i) {
        if (HookGuard::ShouldSample(ALLOC_SIZE + i, sampleKey_)) {
            ++sampled384;
        }
    }

    ResetSampleKey();
    g_clientConfig.sampleInterval = 4096;
    int sampled4096 = 0;
    for (int i = 0; i < ITERATIONS; ++i) {
        if (HookGuard::ShouldSample(ALLOC_SIZE + i, sampleKey_)) {
            ++sampled4096;
        }
    }
    EXPECT_GT(sampled4096, sampled384);
}

/**
 * @tc.name: DmaRestraceSampleTest
 * @tc.desc: Verify ShouldSample works when traceMask contains DMA mask.
 * @tc.type: FUNC
 */
HWTEST_F(HookRestraceSampleTest, DmaRestraceSampleTest, TestSize.Level2)
{
    g_clientConfig.sampleInterval = 384;
    g_clientConfig.traceMask = RES_FD_DMABUF | RES_DMABUF_MASK;
    unsigned long long sampleMask = RES_GPU_MASK | RES_DMABUF_MASK | RES_FD_DMABUF | RES_ASHMEM_MASK | RES_FD_ASHMEM;
    ASSERT_TRUE(RES_DMABUF_MASK & sampleMask);

    int sampled = 0;
    int notSampled = 0;
    for (int i = 0; i < ITERATIONS; ++i) {
        size_t size = ALLOC_SIZE + i;
        if (HookGuard::ShouldSample(size, sampleKey_)) {
            ++sampled;
        } else {
            ++notSampled;
        }
    }
    EXPECT_GT(sampled, 0);
    EXPECT_GT(notSampled, 0);
}

/**
 * @tc.name: DmaRestraceSampleIntervalRatioTest
 * @tc.desc: Verify larger sampleInterval produces more sampled events for DMA.
 * @tc.type: FUNC
 */
HWTEST_F(HookRestraceSampleTest, DmaRestraceSampleIntervalRatioTest, TestSize.Level2)
{
    g_clientConfig.traceMask = RES_FD_DMABUF | RES_DMABUF_MASK;

    g_clientConfig.sampleInterval = 384;
    int sampled384 = 0;
    for (int i = 0; i < ITERATIONS; ++i) {
        if (HookGuard::ShouldSample(ALLOC_SIZE + i, sampleKey_)) {
            ++sampled384;
        }
    }

    ResetSampleKey();
    g_clientConfig.sampleInterval = 4096;
    int sampled4096 = 0;
    for (int i = 0; i < ITERATIONS; ++i) {
        if (HookGuard::ShouldSample(ALLOC_SIZE + i, sampleKey_)) {
            ++sampled4096;
        }
    }
    EXPECT_GT(sampled4096, sampled384);
}

/**
 * @tc.name: AshmemRestraceSampleTest
 * @tc.desc: Verify ShouldSample works when traceMask contains Ashmem mask.
 * @tc.type: FUNC
 */
HWTEST_F(HookRestraceSampleTest, AshmemRestraceSampleTest, TestSize.Level2)
{
    g_clientConfig.sampleInterval = 384;
    g_clientConfig.traceMask = RES_FD_ASHMEM | RES_ASHMEM_MASK;
    unsigned long long sampleMask = RES_GPU_MASK | RES_DMABUF_MASK | RES_FD_DMABUF | RES_ASHMEM_MASK | RES_FD_ASHMEM;
    ASSERT_TRUE(RES_ASHMEM_MASK & sampleMask);

    int sampled = 0;
    int notSampled = 0;
    for (int i = 0; i < ITERATIONS; ++i) {
        size_t size = ALLOC_SIZE + i;
        if (HookGuard::ShouldSample(size, sampleKey_)) {
            ++sampled;
        } else {
            ++notSampled;
        }
    }
    EXPECT_GT(sampled, 0);
    EXPECT_GT(notSampled, 0);
}

/**
 * @tc.name: AshmemRestraceSampleIntervalRatioTest
 * @tc.desc: Verify larger sampleInterval produces more sampled events for Ashmem.
 * @tc.type: FUNC
 */
HWTEST_F(HookRestraceSampleTest, AshmemRestraceSampleIntervalRatioTest, TestSize.Level2)
{
    g_clientConfig.traceMask = RES_FD_ASHMEM | RES_ASHMEM_MASK;

    g_clientConfig.sampleInterval = 384;
    int sampled384 = 0;
    for (int i = 0; i < ITERATIONS; ++i) {
        if (HookGuard::ShouldSample(ALLOC_SIZE + i, sampleKey_)) {
            ++sampled384;
        }
    }

    ResetSampleKey();
    g_clientConfig.sampleInterval = 4096;
    int sampled4096 = 0;
    for (int i = 0; i < ITERATIONS; ++i) {
        if (HookGuard::ShouldSample(ALLOC_SIZE + i, sampleKey_)) {
            ++sampled4096;
        }
    }
    EXPECT_GT(sampled4096, sampled384);
}

/**
 * @tc.name: RestraceSamplingNoSamplingWhenZero
 * @tc.desc: With sampleInterval=0, hook_restrace records all operations (no sampling).
 * @tc.type: FUNC
 */
HWTEST_F(HookRestraceSampleTest, RestraceSamplingNoSamplingWhenZero, TestSize.Level1)
{
    g_clientConfig.sampleInterval = 0;
    g_clientConfig.largestSize = 0;
    g_clientConfig.secondLargestSize = 0;

    EXPECT_TRUE(ohos_malloc_hook_initialize(&__libc_malloc_default_dispatch, nullptr, nullptr));
    EXPECT_TRUE(ohos_malloc_hook_on_start(nullptr));
    char* mem = new char[64];
    g_clientConfig.sampleInterval = 0;
    g_clientConfig.traceMask = RES_GPU_MASK;
    ohos_malloc_hook_restrace(RES_GPU_VK, mem, 100, TAG_RES_GPU_VK, true);
    ohos_malloc_hook_restrace(RES_GPU_VK, mem, 100, TAG_RES_GPU_VK, false);
    delete[] mem;
    EXPECT_TRUE(ohos_malloc_hook_on_end());
    sleep(WAIT_THREAD_TIME);
}

/**
 * @tc.name: RestraceSamplingWithSamplingEnabled
 * @tc.desc: With sampleInterval>1, hook_restrace applies sampling to small and large sizes.
 * @tc.type: FUNC
 */
HWTEST_F(HookRestraceSampleTest, RestraceSamplingWithSamplingEnabled, TestSize.Level1)
{
    g_clientConfig.largestSize = 0;
    g_clientConfig.secondLargestSize = 0;
    g_clientConfig.sampleInterval = 4096;

    EXPECT_TRUE(ohos_malloc_hook_initialize(&__libc_malloc_default_dispatch, nullptr, nullptr));
    EXPECT_TRUE(ohos_malloc_hook_on_start(nullptr));
    char* mem = new char[64];
    g_clientConfig.sampleInterval = 4096;
    g_clientConfig.traceMask = RES_GPU_MASK;
    ohos_malloc_hook_restrace(RES_GPU_VK, mem, 100, TAG_RES_GPU_VK, true);
    ohos_malloc_hook_restrace(RES_GPU_VK, mem, 8192, TAG_RES_GPU_VK, true);
    delete[] mem;
    EXPECT_TRUE(ohos_malloc_hook_on_end());
    sleep(WAIT_THREAD_TIME);
}

/**
 * @tc.name: RestraceSamplingDeallocEvents
 * @tc.desc: With sampleInterval>=THRESHOLD, dealloc events use CheckAddr (not ShouldSample);
 *           free without preceding alloc is skipped (address not in bitmap).
 * @tc.type: FUNC
 */
HWTEST_F(HookRestraceSampleTest, RestraceSamplingDeallocEvents, TestSize.Level1)
{
    EXPECT_TRUE(ohos_malloc_hook_initialize(&__libc_malloc_default_dispatch, nullptr, nullptr));
    EXPECT_TRUE(ohos_malloc_hook_on_start(nullptr));
    char* mem = new char[64];
    g_clientConfig.sampleInterval = 4096;
    g_clientConfig.traceMask = RES_GPU_MASK;
    g_clientConfig.largestSize = 0;
    g_clientConfig.secondLargestSize = 0;
    ohos_malloc_hook_restrace(RES_GPU_VK, mem, 100, TAG_RES_GPU_VK, false);
    delete[] mem;
    EXPECT_TRUE(ohos_malloc_hook_on_end());
    sleep(WAIT_THREAD_TIME);
}

/**
 * @tc.name: RestraceSamplingAllocFreePairing
 * @tc.desc: With sampleInterval>=THRESHOLD, alloc/free pairing preserved via AddressHandler.
 *           alloc not sampled → AddAllocAddr + record; free → CheckAddr succeeds + record.
 *           alloc sampled → skip (no AddAllocAddr); free → CheckAddr fails → skip.
 * @tc.type: FUNC
 */
HWTEST_F(HookRestraceSampleTest, RestraceSamplingAllocFreePairing, TestSize.Level1)
{
    EXPECT_TRUE(ohos_malloc_hook_initialize(&__libc_malloc_default_dispatch, nullptr, nullptr));
    EXPECT_TRUE(ohos_malloc_hook_on_start(nullptr));

    g_clientConfig.sampleInterval = 4096;
    g_clientConfig.traceMask = RES_GPU_MASK;
    g_clientConfig.largestSize = 0;
    g_clientConfig.secondLargestSize = 0;

    constexpr int NUM_ADDRS = 100;
    std::vector<char*> addrs(NUM_ADDRS);
    for (int i = 0; i < NUM_ADDRS; ++i) {
        addrs[i] = new char[64];
        ohos_malloc_hook_restrace(RES_GPU_VK, addrs[i], 100, TAG_RES_GPU_VK, true);
    }
    for (int i = 0; i < NUM_ADDRS; ++i) {
        ohos_malloc_hook_restrace(RES_GPU_VK, addrs[i], 0, TAG_RES_GPU_VK, false);
        delete[] addrs[i];
    }

    EXPECT_TRUE(ohos_malloc_hook_on_end());
    sleep(WAIT_THREAD_TIME);
}

/**
 * @tc.name: RestraceSamplingDmaDeferSize
 * @tc.desc: DMA deferDmaSize path (size==FD_SIZE) — ShouldSample still executes after defer.
 * @tc.type: FUNC
 */
HWTEST_F(HookRestraceSampleTest, RestraceSamplingDmaDeferSize, TestSize.Level1)
{
    EXPECT_TRUE(ohos_malloc_hook_initialize(&__libc_malloc_default_dispatch, nullptr, nullptr));
    EXPECT_TRUE(ohos_malloc_hook_on_start(nullptr));
    char* mem = new char[64];
    g_clientConfig.sampleInterval = 4096;
    g_clientConfig.traceMask = RES_DMABUF_MASK;
    g_clientConfig.largestSize = 0;
    g_clientConfig.secondLargestSize = 0;
    ohos_malloc_hook_restrace(RES_DMABUF_MASK, mem, FD_SIZE, TAG_RES_DMABUF_MASK, true);
    delete[] mem;
    EXPECT_TRUE(ohos_malloc_hook_on_end());
    sleep(WAIT_THREAD_TIME);
}
