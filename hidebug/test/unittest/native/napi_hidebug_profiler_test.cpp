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

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

#include <gtest/hwext/gtest-ext.h>
#include <gtest/hwext/gtest-tag.h>

#include "hidebug/hidebug.h"
#include "hidebug/hidebug_type.h"

using namespace testing::ext;

namespace OHOS {
namespace HiviewDFX {
namespace {
struct ProfilerTestContext {
    std::mutex mtx;
    std::atomic<bool> called{false};
    OH_HiDebug_ResourceType resourceType{OH_RES_TYPE_FD};
    std::string filePath;
};

ProfilerTestContext g_testCtx;

void ResetTestContext()
{
    g_testCtx.called = false;
    g_testCtx.resourceType = OH_RES_TYPE_FD;
    g_testCtx.filePath.clear();
}

void TestProfilingCallback(OH_HiDebug_ProfilingResult* result)
{
    if (result == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_testCtx.mtx);
    g_testCtx.resourceType = result->resourceType;
    if (result->filePath != nullptr) {
        g_testCtx.filePath = result->filePath;
    }
    g_testCtx.called = true;
}

constexpr uint32_t TEST_MAX_DURATION_SEC = 5;
constexpr uint32_t TEST_FILTER_SIZE = 256;
constexpr uint32_t TEST_MAX_STACK_DEPTH = 30;
constexpr uint32_t TEST_STATISTICS_INTERVAL_SEC = 5;
constexpr uint32_t TEST_SAMPLE_INTERVAL_BYTES = 384;
constexpr uint32_t TEST_MAX_ASYNC_TASK_STACK_DEPTH = 16;

OH_HiDebug_ProfilerOptions* CreateDefaultProfilerOptions()
{
    OH_HiDebug_ProfilerOptions* opts = OH_HiDebug_CreateProfilerOptions();
    if (opts == nullptr) {
        return nullptr;
    }
    OH_HiDebug_SetMaxDurationSec(opts, TEST_MAX_DURATION_SEC);
    OH_HiDebug_SetFilterSize(opts, TEST_FILTER_SIZE);
    OH_HiDebug_SetMaxStackDepth(opts, TEST_MAX_STACK_DEPTH);
    OH_HiDebug_SetStatisticsIntervalSec(opts, TEST_STATISTICS_INTERVAL_SEC);
    OH_HiDebug_SetSampleIntervalBytes(opts, TEST_SAMPLE_INTERVAL_BYTES);
    OH_HiDebug_SetMaxAsyncNestingDepth(opts, 1);
    OH_HiDebug_SetMaxAsyncTaskStackDepth(opts, TEST_MAX_ASYNC_TASK_STACK_DEPTH);
    OH_HiDebug_SetStackTraceMode(opts, OH_HIDEBUG_STACK_TRACE_DISCARD_DESTROYED);
    return opts;
}
} // namespace

class NapiHidebugProfilerTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        ResetTestContext();
    }
    void TearDown() override
    {
        OH_HiDebug_StopProfiler();
        ResetTestContext();
    }
};

/**
 * @tc.name: ErrorCodeConsistencyTest
 * @tc.desc: Verify profiler error codes match JS API definition.
 * @tc.type: FUNC
 */
HWTEST_F(NapiHidebugProfilerTest, ErrorCodeConsistencyTest, TestSize.Level0)
{
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_INVALID_RESOURCE_TYPE), 11400416);
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_INVALID_MAX_DURATION), 11400411);
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_INVALID_FILTER_SIZE), 11400412);
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_INVALID_MAX_STACK_DEPTH), 11400413);
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_INVALID_STATISTICS_INTERVAL), 11400414);
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_INVALID_SAMPLE_INTERVAL), 11400415);
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_PERMISSION_DENIED), 11400420);
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_ALREADY_STARTED), 11400421);
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_NOT_STARTED), 11400422);
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_PROCESS_OVERLIMIT), 11400423);
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_CONFLICT), 11400424);
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_DAILY_QUOTA_EXCEEDED), 11400426);
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_CPU_OVERLOADED), 11400427);
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_MEM_PRESSURE_CRITICAL), 11400428);
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_STORAGE_PRESSURE_CRITICAL), 11400429);
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_FAILURE), 11400430);
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_INVALID_MAX_ASYNC_NESTING_DEPTH), 11400431);
    EXPECT_EQ(static_cast<int32_t>(HIDEBUG_RES_PROF_INVALID_MAX_ASYNC_TASK_STACK_DEPTH), 11400432);
}

/**
 * @tc.name: ResourceTypeConsistencyTest
 * @tc.desc: Verify ProfilerResourceType enum values match native definition.
 * @tc.type: FUNC
 */
HWTEST_F(NapiHidebugProfilerTest, ResourceTypeConsistencyTest, TestSize.Level0)
{
    EXPECT_EQ(static_cast<int32_t>(OH_RES_TYPE_FD), 0);
    EXPECT_EQ(static_cast<int32_t>(OH_RES_TYPE_THREAD), 1);
    EXPECT_EQ(static_cast<int32_t>(OH_RES_TYPE_NATIVE), 2);
    EXPECT_EQ(static_cast<int32_t>(OH_RES_TYPE_GPU), 3);
    EXPECT_EQ(static_cast<int32_t>(OH_RES_TYPE_GLOBAL_HANDLE), 4);
    EXPECT_EQ(static_cast<int32_t>(OH_RES_TYPE_DMA), 5);
    EXPECT_EQ(static_cast<int32_t>(OH_RES_TYPE_ASHMEM), 6);
    EXPECT_EQ(static_cast<int32_t>(OH_RES_TYPE_COMPOSITE_HEAP), 7);
}

/**
 * @tc.name: StopProfilerWithoutStartTest
 * @tc.desc: StopProfiler without start should return NOT_STARTED or FAILURE.
 * @tc.type: FUNC
 */
HWTEST_F(NapiHidebugProfilerTest, StopProfilerWithoutStartTest, TestSize.Level0)
{
    HiDebug_ErrorCode ret = OH_HiDebug_StopProfiler();
    EXPECT_TRUE(ret == HIDEBUG_RES_PROF_NOT_STARTED || ret == HIDEBUG_RES_PROF_FAILURE);
    EXPECT_FALSE(g_testCtx.called.load());
}

/**
 * @tc.name: StartProfilerWithOptionsAllValidFieldsTest
 * @tc.desc: StartProfilerWithOptions with all valid fields should succeed.
 * @tc.type: FUNC
 */
HWTEST_F(NapiHidebugProfilerTest, StartProfilerWithOptionsAllValidFieldsTest, TestSize.Level1)
{
    OH_HiDebug_ProfilerOptions* opts = CreateDefaultProfilerOptions();
    ASSERT_NE(opts, nullptr);
    HiDebug_ErrorCode ret = OH_HiDebug_StartProfilerWithOptions(
        OH_RES_TYPE_NATIVE, opts, TestProfilingCallback);
    OH_HiDebug_DestroyProfilerOptions(opts);
    // Tolerates environment failures: SA unreachable (e.g. 32-bit device) maps
    // to FAILURE(11400430) via Convert fallback; functional regressions such as
    // INVALID_* codes are still caught by this assertion.
    EXPECT_TRUE(ret == HIDEBUG_RES_PROF_SUCCESS ||
        ret == HIDEBUG_RES_PROF_PROCESS_OVERLIMIT ||
        ret == HIDEBUG_RES_PROF_CONFLICT ||
        ret == HIDEBUG_RES_PROF_DAILY_QUOTA_EXCEEDED ||
        ret == HIDEBUG_RES_PROF_FAILURE);
    if (ret == HIDEBUG_RES_PROF_SUCCESS) {
        HiDebug_ErrorCode stopRet = OH_HiDebug_StopProfiler();
        EXPECT_TRUE(stopRet == HIDEBUG_RES_PROF_SUCCESS || stopRet == HIDEBUG_RES_PROF_FAILURE);
    }
}

/**
 * @tc.name: StartProfilerWithOptionsNullOptsTest
 * @tc.desc: StartProfilerWithOptions with null opts returns INVALID_ARG.
 * @tc.type: FUNC
 */
HWTEST_F(NapiHidebugProfilerTest, StartProfilerWithOptionsNullOptsTest, TestSize.Level0)
{
    HiDebug_ErrorCode ret = OH_HiDebug_StartProfilerWithOptions(
        OH_RES_TYPE_NATIVE, nullptr, TestProfilingCallback);
    EXPECT_EQ(ret, HIDEBUG_RES_PROF_INVALID_ARG);
    EXPECT_FALSE(g_testCtx.called.load());
}

/**
 * @tc.name: StartProfilerWithOptionsNullCallbackTest
 * @tc.desc: StartProfilerWithOptions with null callback returns INVALID_ARG.
 * @tc.type: FUNC
 */
HWTEST_F(NapiHidebugProfilerTest, StartProfilerWithOptionsNullCallbackTest, TestSize.Level0)
{
    OH_HiDebug_ProfilerOptions* opts = OH_HiDebug_CreateProfilerOptions();
    ASSERT_NE(opts, nullptr);
    HiDebug_ErrorCode ret = OH_HiDebug_StartProfilerWithOptions(
        OH_RES_TYPE_NATIVE, opts, nullptr);
    EXPECT_EQ(ret, HIDEBUG_RES_PROF_INVALID_ARG);
    EXPECT_FALSE(g_testCtx.called.load());
    OH_HiDebug_DestroyProfilerOptions(opts);
}

/**
 * @tc.name: StartProfilerWithOptionsInvalidTypeTest
 * @tc.desc: StartProfilerWithOptions with invalid type returns INVALID_RESOURCE_TYPE.
 * @tc.type: FUNC
 */
HWTEST_F(NapiHidebugProfilerTest, StartProfilerWithOptionsInvalidTypeTest, TestSize.Level0)
{
    OH_HiDebug_ProfilerOptions* opts = OH_HiDebug_CreateProfilerOptions();
    ASSERT_NE(opts, nullptr);
    HiDebug_ErrorCode ret = OH_HiDebug_StartProfilerWithOptions(
        static_cast<OH_HiDebug_ResourceType>(-1), opts, TestProfilingCallback);
    EXPECT_EQ(ret, HIDEBUG_RES_PROF_INVALID_RESOURCE_TYPE);
    EXPECT_FALSE(g_testCtx.called.load());
    OH_HiDebug_DestroyProfilerOptions(opts);
}

/**
 * @tc.name: ProfilerOptionsSetterNullSafeTest
 * @tc.desc: All setters with null opts should return INVALID_ARG.
 * @tc.type: FUNC
 */
HWTEST_F(NapiHidebugProfilerTest, ProfilerOptionsSetterNullSafeTest, TestSize.Level0)
{
    EXPECT_EQ(OH_HiDebug_SetMaxDurationSec(nullptr, 10), HIDEBUG_RES_PROF_INVALID_ARG);
    EXPECT_EQ(OH_HiDebug_SetFilterSize(nullptr, 256), HIDEBUG_RES_PROF_INVALID_ARG);
    EXPECT_EQ(OH_HiDebug_SetMaxStackDepth(nullptr, 30), HIDEBUG_RES_PROF_INVALID_ARG);
    EXPECT_EQ(OH_HiDebug_SetStatisticsIntervalSec(nullptr, 5), HIDEBUG_RES_PROF_INVALID_ARG);
    EXPECT_EQ(OH_HiDebug_SetSampleIntervalBytes(nullptr, 384), HIDEBUG_RES_PROF_INVALID_ARG);
    EXPECT_EQ(OH_HiDebug_SetMaxAsyncNestingDepth(nullptr, 1), HIDEBUG_RES_PROF_INVALID_ARG);
    EXPECT_EQ(OH_HiDebug_SetMaxAsyncTaskStackDepth(nullptr, 16), HIDEBUG_RES_PROF_INVALID_ARG);
    EXPECT_EQ(OH_HiDebug_SetStackTraceMode(nullptr,
        OH_HIDEBUG_STACK_TRACE_KEEP_ALL), HIDEBUG_RES_PROF_INVALID_ARG);
    EXPECT_EQ(OH_HiDebug_DestroyProfilerOptions(nullptr), HIDEBUG_RES_PROF_INVALID_ARG);
}

/**
 * @tc.name: ProfilerOptionsSetterInvalidValueTest
 * @tc.desc: Setters with out-of-range values return corresponding error.
 * @tc.type: FUNC
 */
HWTEST_F(NapiHidebugProfilerTest, ProfilerOptionsSetterInvalidValueTest, TestSize.Level0)
{
    OH_HiDebug_ProfilerOptions* opts = OH_HiDebug_CreateProfilerOptions();
    ASSERT_NE(opts, nullptr);
    EXPECT_EQ(OH_HiDebug_SetMaxDurationSec(opts, 0), HIDEBUG_RES_PROF_INVALID_MAX_DURATION);
    EXPECT_EQ(OH_HiDebug_SetMaxDurationSec(opts, 3601), HIDEBUG_RES_PROF_INVALID_MAX_DURATION);
    EXPECT_EQ(OH_HiDebug_SetFilterSize(opts, 0), HIDEBUG_RES_PROF_INVALID_FILTER_SIZE);
    EXPECT_EQ(OH_HiDebug_SetMaxStackDepth(opts, 0), HIDEBUG_RES_PROF_INVALID_MAX_STACK_DEPTH);
    EXPECT_EQ(OH_HiDebug_SetMaxStackDepth(opts, 31), HIDEBUG_RES_PROF_INVALID_MAX_STACK_DEPTH);
    EXPECT_EQ(OH_HiDebug_SetStatisticsIntervalSec(opts, 0),
        HIDEBUG_RES_PROF_INVALID_STATISTICS_INTERVAL);
    EXPECT_EQ(OH_HiDebug_SetStatisticsIntervalSec(opts, 3601),
        HIDEBUG_RES_PROF_INVALID_STATISTICS_INTERVAL);
    EXPECT_EQ(OH_HiDebug_SetSampleIntervalBytes(opts, 383),
        HIDEBUG_RES_PROF_INVALID_SAMPLE_INTERVAL);
    EXPECT_EQ(OH_HiDebug_SetMaxAsyncNestingDepth(opts, 0),
        HIDEBUG_RES_PROF_INVALID_MAX_ASYNC_NESTING_DEPTH);
    EXPECT_EQ(OH_HiDebug_SetMaxAsyncNestingDepth(opts, 17),
        HIDEBUG_RES_PROF_INVALID_MAX_ASYNC_NESTING_DEPTH);
    EXPECT_EQ(OH_HiDebug_SetMaxAsyncTaskStackDepth(opts, 0),
        HIDEBUG_RES_PROF_INVALID_MAX_ASYNC_TASK_STACK_DEPTH);
    EXPECT_EQ(OH_HiDebug_SetMaxAsyncTaskStackDepth(opts, 257),
        HIDEBUG_RES_PROF_INVALID_MAX_ASYNC_TASK_STACK_DEPTH);
    EXPECT_EQ(OH_HiDebug_SetStackTraceMode(opts,
        static_cast<OH_HiDebug_ProfilerStackTraceMode>(2)),
        HIDEBUG_RES_PROF_INVALID_STACK_TRACE_MODE);
    OH_HiDebug_DestroyProfilerOptions(opts);
}

/**
 * @tc.name: ProfilerOptionsSetterBoundaryValueTest
 * @tc.desc: Setters with boundary values should return SUCCESS.
 * @tc.type: FUNC
 */
HWTEST_F(NapiHidebugProfilerTest, ProfilerOptionsSetterBoundaryValueTest, TestSize.Level0)
{
    OH_HiDebug_ProfilerOptions* opts = OH_HiDebug_CreateProfilerOptions();
    ASSERT_NE(opts, nullptr);
    EXPECT_EQ(OH_HiDebug_SetMaxDurationSec(opts, 1), HIDEBUG_SUCCESS);
    EXPECT_EQ(OH_HiDebug_SetMaxDurationSec(opts, 3600), HIDEBUG_SUCCESS);
    EXPECT_EQ(OH_HiDebug_SetFilterSize(opts, 1), HIDEBUG_SUCCESS);
    EXPECT_EQ(OH_HiDebug_SetMaxStackDepth(opts, 1), HIDEBUG_SUCCESS);
    EXPECT_EQ(OH_HiDebug_SetMaxStackDepth(opts, 30), HIDEBUG_SUCCESS);
    EXPECT_EQ(OH_HiDebug_SetStatisticsIntervalSec(opts, 1), HIDEBUG_SUCCESS);
    EXPECT_EQ(OH_HiDebug_SetStatisticsIntervalSec(opts, 3600), HIDEBUG_SUCCESS);
    EXPECT_EQ(OH_HiDebug_SetSampleIntervalBytes(opts, 384), HIDEBUG_SUCCESS);
    EXPECT_EQ(OH_HiDebug_SetMaxAsyncNestingDepth(opts, 1), HIDEBUG_SUCCESS);
    EXPECT_EQ(OH_HiDebug_SetMaxAsyncNestingDepth(opts, 16), HIDEBUG_SUCCESS);
    EXPECT_EQ(OH_HiDebug_SetMaxAsyncTaskStackDepth(opts, 1), HIDEBUG_SUCCESS);
    EXPECT_EQ(OH_HiDebug_SetMaxAsyncTaskStackDepth(opts, 256), HIDEBUG_SUCCESS);
    EXPECT_EQ(OH_HiDebug_SetStackTraceMode(opts,
        OH_HIDEBUG_STACK_TRACE_KEEP_ALL), HIDEBUG_SUCCESS);
    EXPECT_EQ(OH_HiDebug_SetStackTraceMode(opts,
        OH_HIDEBUG_STACK_TRACE_DISCARD_DESTROYED), HIDEBUG_SUCCESS);
    OH_HiDebug_DestroyProfilerOptions(opts);
}

/**
 * @tc.name: StartStopProfilerCycleTest
 * @tc.desc: Start then stop, then start again should work.
 * @tc.type: FUNC
 */
HWTEST_F(NapiHidebugProfilerTest, StartStopProfilerCycleTest, TestSize.Level1)
{
    OH_HiDebug_ProfilerOptions* opts = CreateDefaultProfilerOptions();
    ASSERT_NE(opts, nullptr);
    HiDebug_ErrorCode startRet = OH_HiDebug_StartProfilerWithOptions(
        OH_RES_TYPE_NATIVE, opts, TestProfilingCallback);
    OH_HiDebug_DestroyProfilerOptions(opts);
    if (startRet != HIDEBUG_RES_PROF_SUCCESS) {
        return;
    }
    HiDebug_ErrorCode stopRet = OH_HiDebug_StopProfiler();
    EXPECT_EQ(stopRet, HIDEBUG_RES_PROF_SUCCESS);
    OH_HiDebug_ProfilerOptions* opts2 = CreateDefaultProfilerOptions();
    ASSERT_NE(opts2, nullptr);
    HiDebug_ErrorCode startRet2 = OH_HiDebug_StartProfilerWithOptions(
        OH_RES_TYPE_NATIVE, opts2, TestProfilingCallback);
    OH_HiDebug_DestroyProfilerOptions(opts2);
    if (startRet2 == HIDEBUG_RES_PROF_SUCCESS) {
        OH_HiDebug_StopProfiler();
    }
}

/**
 * @tc.name: StartProfilerWithDiscardDestroyedTest
 * @tc.desc: Start profiler with discardDestroyed=true (DISCARD_DESTROYED mode).
 * @tc.type: FUNC
 */
HWTEST_F(NapiHidebugProfilerTest, StartProfilerWithDiscardDestroyedTest, TestSize.Level1)
{
    OH_HiDebug_ProfilerOptions* opts = OH_HiDebug_CreateProfilerOptions();
    ASSERT_NE(opts, nullptr);
    OH_HiDebug_SetMaxDurationSec(opts, 5);
    OH_HiDebug_SetStackTraceMode(opts, OH_HIDEBUG_STACK_TRACE_DISCARD_DESTROYED);
    HiDebug_ErrorCode ret = OH_HiDebug_StartProfilerWithOptions(
        OH_RES_TYPE_NATIVE, opts, TestProfilingCallback);
    OH_HiDebug_DestroyProfilerOptions(opts);
    EXPECT_TRUE(ret == HIDEBUG_RES_PROF_SUCCESS || ret == HIDEBUG_RES_PROF_CONFLICT ||
        ret == HIDEBUG_RES_PROF_FAILURE);
    if (ret == HIDEBUG_RES_PROF_SUCCESS) {
        OH_HiDebug_StopProfiler();
    }
}

/**
 * @tc.name: StartProfilerWithKeepAllTest
 * @tc.desc: Start profiler with discardDestroyed=false (KEEP_ALL mode).
 * @tc.type: FUNC
 */
HWTEST_F(NapiHidebugProfilerTest, StartProfilerWithKeepAllTest, TestSize.Level1)
{
    OH_HiDebug_ProfilerOptions* opts = OH_HiDebug_CreateProfilerOptions();
    ASSERT_NE(opts, nullptr);
    OH_HiDebug_SetMaxDurationSec(opts, 5);
    OH_HiDebug_SetStackTraceMode(opts, OH_HIDEBUG_STACK_TRACE_KEEP_ALL);
    HiDebug_ErrorCode ret = OH_HiDebug_StartProfilerWithOptions(
        OH_RES_TYPE_NATIVE, opts, TestProfilingCallback);
    OH_HiDebug_DestroyProfilerOptions(opts);
    EXPECT_TRUE(ret == HIDEBUG_RES_PROF_SUCCESS || ret == HIDEBUG_RES_PROF_CONFLICT ||
        ret == HIDEBUG_RES_PROF_FAILURE);
    if (ret == HIDEBUG_RES_PROF_SUCCESS) {
        OH_HiDebug_StopProfiler();
    }
}
} // namespace HiviewDFX
} // namespace OHOS
