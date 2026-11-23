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
 * See the License for the specific language and permissions under the
 * License for the specific language governing permissions and limitations
 * under the License.
 */

#include <gtest/gtest.h>
#include <atomic>
#include <unistd.h>
#include <sys/mman.h>
#include "hook_guard.h"
#include "hook_client.h"
#include "hook_common.h"
#include "sampling.h"

using namespace testing::ext;

namespace {
constexpr int ITERATIONS = 1000;
constexpr int ALLOC_SIZE = 256;

class HookRestraceSampleTest : public ::testing::Test {
public:
    static void SetUpTestCase() {}
    static void TearDownTestCase() {}

    void SetUp() override
    {
        g_clientConfig.sampleInterval = 0;
        ASSERT_EQ(pthread_key_create(&sampleKey_, nullptr), 0);
    }

    void TearDown() override
    {
        FreeTlsSampling();
        g_clientConfig.sampleInterval = 0;
        pthread_key_delete(sampleKey_);
    }

    void ResetSampleKey()
    {
        FreeTlsSampling();
        pthread_key_delete(sampleKey_);
        ASSERT_EQ(pthread_key_create(&sampleKey_, nullptr), 0);
    }

    void FreeTlsSampling()
    {
        auto* tlsSample = static_cast<Sampling*>(pthread_getspecific(sampleKey_));
        if (tlsSample != nullptr) {
            tlsSample->Reset();
            munmap(tlsSample, sizeof(Sampling));
            pthread_setspecific(sampleKey_, nullptr);
        }
    }

    pthread_key_t sampleKey_;
};
}

/**
 * @tc.name: ShouldSampleGpuMixedResult
 * @tc.desc: Verify ShouldSample returns mixed true/false when sampleInterval=384.
 *           ShouldSample is resource-type-agnostic; AC-2.1 maps to hook_restrace GPU
 *           path which calls this function for alloc events.
 * @tc.type: FUNC
 */
HWTEST_F(HookRestraceSampleTest, ShouldSampleGpuMixedResult, TestSize.Level2)
{
    g_clientConfig.sampleInterval = 384;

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
 * @tc.name: ShouldSampleGpuIntervalRatio
 * @tc.desc: Verify larger sampleInterval produces more sampled (skipped) events.
 *           AC-2.2 maps to hook_restrace GPU path.
 * @tc.type: FUNC
 */
HWTEST_F(HookRestraceSampleTest, ShouldSampleGpuIntervalRatio, TestSize.Level2)
{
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
 * @tc.name: ShouldSampleDmaMixedResult
 * @tc.desc: Verify ShouldSample returns mixed true/false when sampleInterval=384.
 *           ShouldSample is resource-type-agnostic; AC-3.1 maps to hook_restrace DMA
 *           path which calls this function for alloc events.
 * @tc.type: FUNC
 */
HWTEST_F(HookRestraceSampleTest, ShouldSampleDmaMixedResult, TestSize.Level2)
{
    g_clientConfig.sampleInterval = 384;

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
 * @tc.name: ShouldSampleDmaIntervalRatio
 * @tc.desc: Verify larger sampleInterval produces more sampled events.
 *           AC-3.2 maps to hook_restrace DMA path.
 * @tc.type: FUNC
 */
HWTEST_F(HookRestraceSampleTest, ShouldSampleDmaIntervalRatio, TestSize.Level2)
{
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
 * @tc.name: ShouldSampleAshmemMixedResult
 * @tc.desc: Verify ShouldSample returns mixed true/false when sampleInterval=384.
 *           ShouldSample is resource-type-agnostic; AC-4.1 maps to two paths:
 *           hook_restrace (RES_ASHMEM_MASK, reserved capability) and
 *           RefreshMmapRawData (mmap /dev/ashmem, production path, BR-8).
 * @tc.type: FUNC
 */
HWTEST_F(HookRestraceSampleTest, ShouldSampleAshmemMixedResult, TestSize.Level2)
{
    g_clientConfig.sampleInterval = 384;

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
 * @tc.name: ShouldSampleAshmemIntervalRatio
 * @tc.desc: Verify larger sampleInterval produces more sampled events.
 *           AC-4.2 maps to two paths: hook_restrace (RES_ASHMEM_MASK) and
 *           RefreshMmapRawData (mmap /dev/ashmem, BR-8).
 * @tc.type: FUNC
 */
HWTEST_F(HookRestraceSampleTest, ShouldSampleAshmemIntervalRatio, TestSize.Level2)
{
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
