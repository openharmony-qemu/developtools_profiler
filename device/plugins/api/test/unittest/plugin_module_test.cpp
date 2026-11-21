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

#include <cstring>
#include <gtest/gtest.h>
#include <securec.h>
#include <thread>

#include "common.h"
#include "plugin_module.h"
#include "common_types.pb.h"

using namespace testing::ext;

namespace {
const std::string SUCCESS_PLUGIN_NAME = "libmemdataplugin.z.so";
constexpr size_t READ_BUFFER_SIZE = 4 * 1024 * 1024;
#if defined(__LP64__)
std::string g_testPluginDir("/system/lib64/");
#else
std::string g_testPluginDir("/system/lib/");
#endif

class PluginModuleTest : public ::testing::Test {
protected:
    static constexpr auto TEMP_DELAY = std::chrono::milliseconds(20);
    static void SetUpTestCase()
    {
#if defined(__i386__) || defined(__x86_64__)
        char pluginDir[PATH_MAX + 1] = {0};
        if (readlink("/proc/self/exe", pluginDir, PATH_MAX) > 0) {
            char* pos = strrchr(pluginDir, '/');
            if (pos != nullptr) {
                *(pos++) = '\0';
                g_testPluginDir = pluginDir;
            }
        }
#endif

        std::this_thread::sleep_for(TEMP_DELAY);
    }

    static void TearDownTestCase() {}
};

/**
 * @tc.name: plugin
 * @tc.desc: pluginmodule normal test.
 * @tc.type: FUNC
 */
HWTEST_F(PluginModuleTest, PluginModuleNormal, TestSize.Level1)
{
    std::string pluginPath = g_testPluginDir + "/" + SUCCESS_PLUGIN_NAME;
    PluginModuleInfo info;
    auto plugin = std::make_shared<PluginModule>(pluginPath);
    EXPECT_TRUE(plugin->Load());
    EXPECT_TRUE(plugin->BindFunctions());
    EXPECT_TRUE(plugin->GetInfo(info));
    EXPECT_TRUE(plugin->IsLoaded());
    uint32_t size = 0;
    plugin->GetBufferSizeHint(size);
    EXPECT_EQ(size, READ_BUFFER_SIZE);
    std::string name;
    EXPECT_TRUE(plugin->GetPluginName(name));
    EXPECT_STREQ(name.c_str(), "memory-plugin");
    const uint8_t configData[] = {74, 1, 10};
    ProfilerPluginConfig config;
    config.set_name(g_testPluginDir + "/" + SUCCESS_PLUGIN_NAME);
    config.set_config_data((const void*)configData, 3);
    config.set_sample_interval(1000);
    plugin->SetConfigData(config.config_data());
    std::string cfgData = plugin->GetConfigData();
    std::unique_ptr<uint8_t[]> buffer = std::make_unique<uint8_t[]>(size);
    EXPECT_NE(buffer, nullptr);
    plugin->SetClockId(COMMON::GetClockId("realtime"));
    (void)plugin->GetClockId();
    EXPECT_FALSE(plugin->GetPath().empty());
    EXPECT_TRUE(plugin->StartSession(reinterpret_cast<const uint8_t*>(cfgData.c_str()), cfgData.size()));
    EXPECT_FALSE(plugin->GetStandaloneFileData());
    EXPECT_TRUE(plugin->IsRunning());
    EXPECT_NE(plugin->ReportResult(buffer.get(), size), 0);
    EXPECT_TRUE(plugin->StopSession());
    EXPECT_TRUE(plugin->StartSession(nullptr, 0));
    EXPECT_EQ(plugin->ReportResult(buffer.get(), size), 0);
    EXPECT_TRUE(plugin->StopSession());
    EXPECT_TRUE(plugin->StartSession(reinterpret_cast<const uint8_t*>(cfgData.c_str()), cfgData.size()));
    EXPECT_NE(plugin->ReportResult(nullptr, 0), 0);
    EXPECT_NE(plugin->ReportResult(nullptr, 0), -1);
    EXPECT_TRUE(plugin->StopSession());
    EXPECT_TRUE(plugin->StartSession(nullptr, 0));
    EXPECT_EQ(plugin->ReportResult(nullptr, 0), 0);
    EXPECT_TRUE(plugin->StopSession());
    plugin->structPtr_ = nullptr;
    EXPECT_FALSE(plugin->StartSession(reinterpret_cast<const uint8_t*>(cfgData.c_str()), cfgData.size()));
    EXPECT_EQ(plugin->ReportResult(buffer.get(), size), -1);
    EXPECT_FALSE(plugin->StopSession());
    EXPECT_TRUE(plugin->Unload());
    EXPECT_FALSE(plugin->IsLoaded());
}

/**
 * @tc.name: plugin
 * @tc.desc: pluginmodule abnormal test.
 * @tc.type: FUNC
 */
HWTEST_F(PluginModuleTest, PluginModuleAbnormal, TestSize.Level1)
{
    std::string pluginPath = "invalid.z.so";
    PluginModuleInfo info;
    auto plugin = std::make_shared<PluginModule>(pluginPath);
    EXPECT_FALSE(plugin->Load());
    EXPECT_FALSE(plugin->BindFunctions());
    EXPECT_FALSE(plugin->GetInfo(info));
    EXPECT_FALSE(plugin->IsLoaded());

    uint32_t size = 0;
    plugin->GetBufferSizeHint(size);
    EXPECT_EQ(size, 0);

    std::string name;
    EXPECT_FALSE(plugin->GetPluginName(name));
    EXPECT_STREQ(name.c_str(), "");

    std::unique_ptr<uint8_t[]> buffer = std::make_unique<uint8_t[]>(size);
    EXPECT_FALSE(plugin->StartSession(nullptr, 0));
    EXPECT_FALSE(plugin->GetStandaloneFileData());
    EXPECT_FALSE(plugin->IsRunning());
    EXPECT_EQ(plugin->ReportResult(buffer.get(), size), -1);
    EXPECT_FALSE(plugin->StopSession());
    EXPECT_FALSE(plugin->Unload());
}

/**
 * @tc.name: plugin
 * @tc.desc: pluginmodule  test.
 * @tc.type: FUNC
 */
HWTEST_F(PluginModuleTest, PluginModuleTest, TestSize.Level1)
{
    std::string pluginPath = g_testPluginDir + "/" + SUCCESS_PLUGIN_NAME;
    PluginModuleInfo info;
    auto plugin = std::make_shared<PluginModule>(pluginPath);

    std::string outFileName;
    EXPECT_FALSE(plugin->GetOutFileName(outFileName));
    std::string pluginVersion;
    EXPECT_FALSE(plugin->GetPluginVersion(pluginVersion));
    EXPECT_EQ(plugin->GetWriter(), nullptr);

    EXPECT_TRUE(plugin->Load());
    EXPECT_TRUE(plugin->BindFunctions());
    EXPECT_TRUE(plugin->GetInfo(info));
    EXPECT_TRUE(plugin->IsLoaded());
    EXPECT_TRUE(plugin->GetOutFileName(outFileName));
    EXPECT_EQ(outFileName, "");
    EXPECT_TRUE(plugin->GetPluginVersion(pluginVersion));
    EXPECT_EQ(pluginVersion, "1.02");
    BufferWriterPtr writer;
    EXPECT_TRUE(plugin->RegisterWriter(writer));
    plugin->structPtr_ = nullptr;
    EXPECT_TRUE(plugin->RegisterWriter(writer));
    EXPECT_FALSE(plugin->GetInfo(info));
    EXPECT_FALSE(plugin->GetPluginVersion(pluginVersion));
}

/**
 * @tc.name: plugin
 * @tc.desc: ReportResultOptimize  test.
 * @tc.type: FUNC
 */

HWTEST_F(PluginModuleTest, ReportResultOptimize, TestSize.Level1)
{
    std::string pluginPath = g_testPluginDir + "/" + SUCCESS_PLUGIN_NAME;
    auto plugin = std::make_shared<PluginModule>(pluginPath);
    EXPECT_TRUE(plugin->Load());
    EXPECT_TRUE(plugin->BindFunctions());
    EXPECT_TRUE(plugin->IsLoaded());
    plugin->first_ = true;
    EXPECT_NE(plugin->ReportResultOptimize(), nullptr);
    plugin->first_ = false;
    EXPECT_NE(plugin->ReportResultOptimize(), nullptr);
    PluginModuleStruct* structPtr = plugin->structPtr_.load();
    // save the .so's process-wide global state so it can be restored before teardown
    // (the .so is loaded via dlopen; g_pluginModule is shared across all test cases)
    PluginModuleCallbacks* savedCallbacks = structPtr->callbacks;
    auto savedSessionStart = structPtr->callbacks->onPluginSessionStart;
    auto savedSessionStop = structPtr->callbacks->onPluginSessionStop;
    structPtr->callbacks->onPluginSessionStart = nullptr;
    EXPECT_FALSE(plugin->BindFunctions());
    structPtr->callbacks->onPluginSessionStop  = nullptr;
    EXPECT_FALSE(plugin->BindFunctions());
    structPtr->callbacks = nullptr;
    EXPECT_FALSE(plugin->BindFunctions());
    plugin->structPtr_.store(nullptr);
    EXPECT_EQ(plugin->ReportResultOptimize(), nullptr);
    // restore the shared so's global state to avoid polluting subsequent test cases
    structPtr->callbacks = savedCallbacks;
    structPtr->callbacks->onPluginSessionStart = savedSessionStart;
    structPtr->callbacks->onPluginSessionStop = savedSessionStop;
    plugin->structPtr_.store(structPtr);
}

/**
 * @tc.name: GetPluginNameWithoutNullTerminator
 * @tc.desc: a plugin filling its 128-byte name without a NUL terminator must not
 *           cause an over-read (strnlen-bounded assign).
 * @tc.type: FUNC
 */
HWTEST_F(PluginModuleTest, GetPluginNameWithoutNullTerminator, TestSize.Level1)
{
    auto plugin = std::make_shared<PluginModule>(g_testPluginDir + "/" + SUCCESS_PLUGIN_NAME);
    ASSERT_TRUE(plugin->Load());
    ASSERT_TRUE(plugin->BindFunctions());
    PluginModuleStruct* structPtr = plugin->structPtr_.load();
    ASSERT_NE(structPtr, nullptr);
    // simulate a non-compliant plugin: fill the whole name array with no NUL
    ASSERT_EQ(memset_s(structPtr->name, sizeof(structPtr->name), 'A', sizeof(structPtr->name)), 0);
    std::string name = plugin->GetPluginName();
    EXPECT_EQ(name.length(), static_cast<size_t>(PLUGIN_MODULE_NAME_MAX)); // bounded, no over-read
    EXPECT_EQ(name, std::string(PLUGIN_MODULE_NAME_MAX, 'A'));

    // same pattern for version (8-byte field, no NUL)
    ASSERT_EQ(memset_s(structPtr->version, sizeof(structPtr->version), 'V', sizeof(structPtr->version)), 0);
    std::string version;
    ASSERT_TRUE(plugin->GetPluginVersion(version));
    EXPECT_EQ(version.length(), static_cast<size_t>(PLUGIN_MODULE_VERSION_MAX));

    ASSERT_TRUE(plugin->Unload());
}

/**
 * @tc.name: StartSessionFailKeepsNotRunning
 * @tc.desc: a failing onPluginSessionStart callback must leave running_ unset,
 *           so IsRunning() never misreports a session that never started.
 * @tc.type: FUNC
 */
HWTEST_F(PluginModuleTest, StartSessionFailKeepsNotRunning, TestSize.Level1)
{
    auto plugin = std::make_shared<PluginModule>(g_testPluginDir + "/" + SUCCESS_PLUGIN_NAME);
    ASSERT_TRUE(plugin->Load());
    ASSERT_TRUE(plugin->BindFunctions());
    PluginModuleStruct* structPtr = plugin->structPtr_.load();
    ASSERT_NE(structPtr, nullptr);
    ASSERT_NE(structPtr->callbacks, nullptr);
    // replace the start callback with a failing stub (save the original for restore)
    auto origStart = structPtr->callbacks->onPluginSessionStart;
    ASSERT_NE(origStart, nullptr);
    structPtr->callbacks->onPluginSessionStart = [](const uint8_t*, uint32_t) { return -1; };
    EXPECT_FALSE(plugin->StartSession(nullptr, 0));
    EXPECT_FALSE(plugin->IsRunning()); // misreported true before the fix
    structPtr->callbacks->onPluginSessionStart = origStart;
    ASSERT_TRUE(plugin->Unload());
}

} // namespace
