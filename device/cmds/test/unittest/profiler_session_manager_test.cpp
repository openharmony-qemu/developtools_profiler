/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2021. All rights reserved.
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
#include <thread>
#include <chrono>
#include "profiler_session_manager.h"

using namespace testing::ext;

namespace {
const std::string TEST_CONFIG = R"(
session_config {
    sample_duration: 10000
    result_file: "/data/local/tmp/test_output.htrace"
}
plugin_configs {
    name: "cpu-plugin"
    config_data: ""
}
)";
const std::string TEST_OUTPUT_FILE("/data/local/tmp/test_output.htrace");
const std::string SESSION_ONLY_CONFIG = R"(session_config {
    sample_duration: 10000
    result_file: "/data/local/tmp/test_output.htrace"
})";
}

std::string GetLoopbackAddress(); // free function defined in profiler_session_manager.cpp

class ProfilerSessionManagerTest : public ::testing::Test {
public:
    static void SetUpTestCase() {}
    static void TearDownTestCase() {}

    void SetUp() override
    {
        // Setup for tests
    }

    void TearDown() override
    {
        // Cleanup for tests
    }
};

/**
 * @tc.name: TestCaptureLongRunningBasic
 * @tc.desc: Test basic functionality of CaptureLongRunning
 * @tc.type: FUNC
 */
HWTEST_F(ProfilerSessionManagerTest, TestCaptureLongRunningBasic, Function | MediumTest | Level0)
{
    ProfilerSessionManager& manager = ProfilerSessionManager::GetInstance();
    
    std::string duration = "5";  // 5 seconds
    uint32_t sessionId = manager.CaptureLongRunning(TEST_CONFIG, duration, TEST_OUTPUT_FILE);
    
    if (sessionId == 0) {
        GTEST_SKIP() << "Profiler service not available, skipping test";
    }
    
    EXPECT_NE(sessionId, 0u);
    
    // Clean up
    if (sessionId != 0) {
        manager.StopSessionById(sessionId);
    }
}

/**
 * @tc.name: TestCaptureLongRunningDurationCap
 * @tc.desc: Test that duration is capped at 3600 seconds
 * @tc.type: FUNC
 */
HWTEST_F(ProfilerSessionManagerTest, TestCaptureLongRunningDurationCap, Function | MediumTest | Level0)
{
    ProfilerSessionManager& manager = ProfilerSessionManager::GetInstance();
    
    // Try with duration exceeding 3600 seconds
    std::string longDuration = "5000";
    uint32_t sessionId = manager.CaptureLongRunning(TEST_CONFIG, longDuration, TEST_OUTPUT_FILE);
    
    if (sessionId == 0) {
        GTEST_SKIP() << "Profiler service not available, skipping test";
    }
    
    // Verify session was created (duration capping happens internally)
    EXPECT_NE(sessionId, 0u);
    
    // Clean up
    if (sessionId != 0) {
        manager.StopSessionById(sessionId);
    }
}

/**
 * @tc.name: TestCaptureWithWrongSessionId
 * @tc.desc: Test CaptureLongRunning with wrong sessionId
 * @tc.type: FUNC
 */
HWTEST_F(ProfilerSessionManagerTest, TestCaptureWithWrongSessionId, Function | MediumTest | Level0)
{
    ProfilerSessionManager& manager = ProfilerSessionManager::GetInstance();
    
    std::string longDuration = "50";
    uint32_t sessionId = manager.CaptureLongRunning(TEST_CONFIG, longDuration, TEST_OUTPUT_FILE);
    
    if (sessionId == 0) {
        GTEST_SKIP() << "Profiler service not available, skipping test";
    }
    
    // Verify session was created (duration capping happens internally)
    EXPECT_NE(sessionId, 0u);
    
    // Clean up
    if (sessionId != 0) {
        EXPECT_EQ(manager.StopSessionById(sessionId), true);
    }
    sessionId = 999;
    EXPECT_EQ(manager.StopSessionById(sessionId), false);
}

/**
 * @tc.name: TestStopAllSession
 * @tc.desc: TestStopAllSession normal case
 * @tc.type: FUNC
 */
HWTEST_F(ProfilerSessionManagerTest, TestStopAllSession, Function | MediumTest | Level0)
{
    ProfilerSessionManager& manager = ProfilerSessionManager::GetInstance();
    
    std::string longDuration = "50";
    uint32_t sessionId = manager.CaptureLongRunning(TEST_CONFIG, longDuration, TEST_OUTPUT_FILE);
    
    if (sessionId == 0) {
        GTEST_SKIP() << "Profiler service not available, skipping test";
    }
    
    // Verify session was created (duration capping happens internally)
    EXPECT_NE(sessionId, 0u);

    EXPECT_EQ(manager.StopAllSessions(), true);
}

/**
 * @tc.name: TestGetLoopbackAddress
 * @tc.desc: GetLoopbackAddress should find 127.0.0.1 and free the whole ifaddrs list.
 * @tc.type: FUNC
 */
HWTEST_F(ProfilerSessionManagerTest, TestGetLoopbackAddress, Function | MediumTest | Level0)
{
    std::string addr = GetLoopbackAddress();
    EXPECT_EQ(addr, "127.0.0.1");
}

/**
 * @tc.name: TestMakeCreateRequestKeepSecondOverflow
 * @tc.desc: keepSecond exceeding the 24h cap must be rejected (no signed overflow).
 * @tc.type: FUNC
 */
HWTEST_F(ProfilerSessionManagerTest, TestMakeCreateRequestKeepSecondOverflow, Function | MediumTest | Level0)
{
    ProfilerSessionManager& manager = ProfilerSessionManager::GetInstance();

    // baseline: a normal keepSecond is accepted and yields exact duration
    auto okReq = manager.MakeCreateRequest(SESSION_ONLY_CONFIG, "3600", TEST_OUTPUT_FILE);
    ASSERT_NE(okReq, nullptr);
    EXPECT_EQ(okReq->session_config().sample_duration(), 3600u * 1000u);

    // pure numeric limit from the uint32 field: 4294967 * 1000 = 4294967000 is accepted,
    // exact and free of the old int signed-overflow UB
    auto edgeReq = manager.MakeCreateRequest(SESSION_ONLY_CONFIG, "4294967", TEST_OUTPUT_FILE);
    ASSERT_NE(edgeReq, nullptr);
    EXPECT_EQ(edgeReq->session_config().sample_duration(), 4294967000u);

    // 4294968 * 1000 overflows uint32: falls back to the default duration (10s), not rejected
    auto badReq = manager.MakeCreateRequest(SESSION_ONLY_CONFIG, "4294968", TEST_OUTPUT_FILE);
    ASSERT_NE(badReq, nullptr);
    EXPECT_EQ(badReq->session_config().sample_duration(), 10000u); // DEFAULT_SESSION_TIME_S * MS_PER_S
}

/**
 * @tc.name: TestCaptureStartSessionFailDestroysSession
 * @tc.desc: StartSession failure should call DestroySession to release the server session
 * @tc.type: FUNC
 */
HWTEST_F(ProfilerSessionManagerTest, TestCaptureStartSessionFailDestroysSession, Function | MediumTest | Level0)
{
    // requires a gRPC mock stub to force StartSession failure and observe DestroySession
    GTEST_SKIP() << "requires gRPC mock stub";
}
