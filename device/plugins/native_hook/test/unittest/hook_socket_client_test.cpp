/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2021-2023. All rights reserved.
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
#include <cstring>
#include <cstdlib>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>

#include "hook_socket_client.h"
#include "hook_service.h"
#include "hook_common.h"
#include "service_entry.h"
#include "socket_context.h"
#include "unix_socket_client.h"
#include "logging.h"
#include "sampling.h"

using namespace testing::ext;

namespace {
static ClientConfig g_ClientConfigTest = {0};
constexpr unsigned int WAIT_THREAD_TIME = 5;

ClientConfigIpc MakeClientConfigIpc(const ClientConfig& config)
{
    ClientConfigIpc configIpc;
    EXPECT_TRUE(ConvertClientConfigToIpc(config, configIpc));
    return configIpc;
}
void ExpectReadyHeaderAndFd(int socketFd)
{
    ProtocolHead header = {};
    HookCacheFileMsg cacheMsg = {};
    EXPECT_EQ(read(socketFd, &header, sizeof(header)), static_cast<ssize_t>(sizeof(header)));
    EXPECT_EQ(read(socketFd, &cacheMsg, sizeof(cacheMsg)), static_cast<ssize_t>(sizeof(cacheMsg)));
    EXPECT_EQ(cacheMsg.msgType, CACHE_FILE_READY);
    char data = 0;
    struct iovec io = {};
    io.iov_base = &data;
    io.iov_len = 1;
    char control[CMSG_SPACE(sizeof(int))] = {0};
    struct msghdr message = {};
    message.msg_iov = &io;
    message.msg_iovlen = 1;
    message.msg_control = control;
    message.msg_controllen = sizeof(control);
    EXPECT_EQ(recvmsg(socketFd, &message, 0), 1);
    auto* cmsg = CMSG_FIRSTHDR(&message);
    ASSERT_NE(cmsg, nullptr);
    int receivedFd = -1;
    if (memcpy_s(&receivedFd, sizeof(receivedFd), CMSG_DATA(cmsg), sizeof(receivedFd)) != EOK) {
        FAIL() << "Failed to copy the received fd";
        return;
    }
    close(receivedFd);
}

class HookSocketClientTest : public ::testing::Test {
public:
    static void SetUpTestCase() {}
    static void TearDownTestCase() {}
    void SetUp() {}
    void TearDown() {}
};

/*
 * @tc.name: ProtocolProc
 * @tc.desc: test HookSocketClient::ProtocolProc with normal case.
 * @tc.type: FUNC
 */
HWTEST_F(HookSocketClientTest, ProtocolProc, TestSize.Level0)
{
    ClientConfig config;
    HookSocketClient hookClient(1, &g_ClientConfigTest, nullptr);
    SocketContext socketContext;
    auto ptr = reinterpret_cast<const int8_t*>(&config);
    auto size = sizeof(uint64_t);
    ASSERT_TRUE(hookClient.ProtocolProc(socketContext, 0, ptr, size));
    sleep(WAIT_THREAD_TIME);
}

/*
 * @tc.name: ProtocolProcWithNullBuffer
 * @tc.desc: test HookSocketClient::ProtocolProc returns false with null buffer.
 * @tc.type: FUNC
 */
HWTEST_F(HookSocketClientTest, ProtocolProcWithNullBuffer, TestSize.Level0)
{
    HookSocketClient hookClient(1, &g_ClientConfigTest, nullptr);
    SocketContext socketContext;
    ASSERT_FALSE(hookClient.ProtocolProc(socketContext, 0, nullptr, sizeof(ClientConfigIpc)));
}

/*
 * @tc.name: ClientConfigIpcRoundTrip
 * @tc.desc: test ClientConfigIpc keeps long target so name and filter libs.
 * @tc.type: FUNC
 */
HWTEST_F(HookSocketClientTest, ClientConfigIpcRoundTrip, TestSize.Level0)
{
    ClientConfig config;
    config.shareMemorySize = 4096;
    config.targetSoName = "lib" + std::string(64, 'a') + ".so, libtarget.so";
    config.filterLibList = {"libfilter_first.so", "lib" + std::string(64, 'b') + ".so"};
    ClientConfigIpc configIpc;
    ASSERT_TRUE(ConvertClientConfigToIpc(config, configIpc));
    ClientConfig output;
    ConvertClientConfigFromIpc(configIpc, output);
    EXPECT_EQ(output.shareMemorySize, config.shareMemorySize);
    EXPECT_EQ(output.targetSoName, config.targetSoName);
    EXPECT_EQ(output.filterLibList, config.filterLibList);
}

/*
 * @tc.name: ProtocolProcWithFullAnalysis
 * @tc.desc: test fullAnalysisEnable is applied to g_fullRecord.
 * @tc.type: FUNC
 */
HWTEST_F(HookSocketClientTest, ProtocolProcWithFullAnalysis, TestSize.Level0)
{
    ClientConfig config;
    config.fullAnalysisEnable = true;
    ClientConfigIpc configIpc = MakeClientConfigIpc(config);
    SocketContext socketContext;
    HookSocketClient hookClient(1, &g_ClientConfigTest, nullptr);
    auto ptr = reinterpret_cast<const int8_t*>(&configIpc);
    g_fullRecord = false;
    EXPECT_TRUE(hookClient.ProtocolProc(socketContext, 0, ptr, sizeof(configIpc)));
    EXPECT_TRUE(g_fullRecord);
    g_fullRecord = false;
}

/*
 * @tc.name: ProtocolProcWithTargetSoAndNullRange
 * @tc.desc: test HookSocketClient::ProtocolProc returns false when target range is null.
 * @tc.type: FUNC
 */
HWTEST_F(HookSocketClientTest, ProtocolProcWithTargetSoAndNullRange, TestSize.Level0)
{
    ClientConfig config;
    config.targetSoName = "lib" + std::string(64, 'a') + ".so";
    ClientConfigIpc configIpc = MakeClientConfigIpc(config);
    SocketContext socketContext;
    HookSocketClient hookClient(1, &g_ClientConfigTest, nullptr);
    auto ptr = reinterpret_cast<const int8_t*>(&configIpc);
    ASSERT_FALSE(hookClient.ProtocolProc(socketContext, 0, ptr, sizeof(configIpc)));
}
/*
 * @tc.name: SendStack
 * @tc.desc: test HookSocketClient::SendStack with normal case.
 * @tc.type: FUNC
 */
#ifdef __aarch64__
HWTEST_F(HookSocketClientTest, SendStack, TestSize.Level0)
{
    ClientConfig config;
    HookSocketClient hookClient(1, &g_ClientConfigTest, nullptr);
    SocketContext socketContext;
    ClientConfigIpc configIpc = MakeClientConfigIpc(config);
    auto ptr = reinterpret_cast<const int8_t*>(&configIpc);
    auto size = sizeof(configIpc);
    ASSERT_TRUE(hookClient.ProtocolProc(socketContext, 0, ptr, size));

    struct timespec ts = {};
    clock_gettime(CLOCK_REALTIME, &ts);
    size_t metaSize = sizeof(ts);
    std::unique_ptr<uint8_t[]> buffer = std::make_unique<uint8_t[]>(metaSize);
    if (memcpy_s(buffer.get(), metaSize, &ts, sizeof(ts)) != EOK) {
        PROFILER_LOG_ERROR(LOG_CORE, "memcpy_s ts failed");
    }
    metaSize = sizeof(ts);
    hookClient.unixSocketClient_ = nullptr;
    EXPECT_FALSE(hookClient.SendStack(buffer.get(), metaSize));
    EXPECT_FALSE(hookClient.SendStackWithPayload(buffer.get(), metaSize, buffer.get(), metaSize));
    hookClient.unixSocketClient_ = std::make_shared<UnixSocketClient>();
    EXPECT_FALSE(hookClient.SendStack(buffer.get(), metaSize));
    EXPECT_TRUE(hookClient.SendStackWithPayload(buffer.get(), metaSize, buffer.get(), metaSize));
    sleep(WAIT_THREAD_TIME);
}
#endif

/*
 * @tc.name: FdListSize
 * @tc.desc: test fd list size with normal case.
 * @tc.type: FUNC
 */
HWTEST_F(HookSocketClientTest, FdListSize, TestSize.Level0)
{
    ClientConfig clientConfig;
    SocketContext socketContext;
    ClientConfigIpc configIpc = MakeClientConfigIpc(clientConfig);
    auto ptr = reinterpret_cast<const int8_t*>(&configIpc);
    auto size = sizeof(configIpc);
    HookSocketClient hookClient(1, &g_ClientConfigTest, nullptr);
    ASSERT_TRUE(hookClient.ProtocolProc(socketContext, 0, ptr, size));
    ASSERT_EQ(hookClient.GetSmbFds().size(), 1);
    ASSERT_EQ(hookClient.GetEventFds().size(), 1);
    sleep(WAIT_THREAD_TIME);
}

/*
 * @tc.name: GetSmbFds
 * @tc.desc: test HookSocketClient::GetSmbFds with normal case.
 * @tc.type: FUNC
 */
HWTEST_F(HookSocketClientTest, GetSmbFds, TestSize.Level0)
{
    ClientConfig clientConfig;
    SocketContext socketContext;
    ClientConfigIpc configIpc = MakeClientConfigIpc(clientConfig);
    auto ptr = reinterpret_cast<const int8_t*>(&configIpc);
    auto size = sizeof(configIpc);
    HookSocketClient hookClient(1, &g_ClientConfigTest, nullptr);
    ASSERT_TRUE(hookClient.ProtocolProc(socketContext, 0, ptr, size));
    std::vector<int> smbFds = hookClient.GetSmbFds();
    for (size_t i = 0; i < smbFds.size(); ++i) {
        ASSERT_EQ(smbFds[i], -1);
    }
    sleep(WAIT_THREAD_TIME);
}

/*
 * @tc.name: GetEventFds
 * @tc.desc: test HookSocketClient::GetEventFds with normal case.
 * @tc.type: FUNC
 */
HWTEST_F(HookSocketClientTest, GetEventFds, TestSize.Level0)
{
    ClientConfig clientConfig;
    SocketContext socketContext;
    ClientConfigIpc configIpc = MakeClientConfigIpc(clientConfig);
    auto ptr = reinterpret_cast<const int8_t*>(&configIpc);
    auto size = sizeof(configIpc);
    HookSocketClient hookClient(1, &g_ClientConfigTest, nullptr);
    ASSERT_TRUE(hookClient.ProtocolProc(socketContext, 0, ptr, size));
    std::vector<int> eventFds = hookClient.GetEventFds();
    for (size_t i = 0; i < eventFds.size(); ++i) {
        ASSERT_EQ(eventFds[i], -1);
    }
    sleep(WAIT_THREAD_TIME);
}

/*
 * @tc.name: SendNmdInfo
 * @tc.desc: test HookSocketClient::SendNmdInfo with normal case.
 * @tc.type: FUNC
 */
#ifdef __aarch64__
HWTEST_F(HookSocketClientTest, SendNmdInfo, TestSize.Level0)
{
    ClientConfig config;
    HookSocketClient hookClient(1, &g_ClientConfigTest, nullptr);
    SocketContext socketContext;
    ClientConfigIpc configIpc = MakeClientConfigIpc(config);
    auto ptr = reinterpret_cast<const int8_t*>(&configIpc);
    auto size = sizeof(configIpc);
    ASSERT_TRUE(hookClient.ProtocolProc(socketContext, 0, ptr, size));

    struct timespec ts = {};
    clock_gettime(CLOCK_REALTIME, &ts);
    size_t metaSize = sizeof(ts);
    std::unique_ptr<uint8_t[]> buffer = std::make_unique<uint8_t[]>(metaSize);
    if (memcpy_s(buffer.get(), metaSize, &ts, sizeof(ts)) != EOK) {
        PROFILER_LOG_ERROR(LOG_CORE, "memcpy_s ts failed");
    }
    ASSERT_FALSE(hookClient.SendNmdInfo());
    sleep(WAIT_THREAD_TIME);
}

/*
 * @tc.name: SendSimplifiedNmdInfo
 * @tc.desc: test HookSocketClient::SendSimplifiedNmdInfo with normal case.
 * @tc.type: FUNC
 */
HWTEST_F(HookSocketClientTest, SendSimplifiedNmdInfo, TestSize.Level0)
{
    ClientConfig config;
    HookSocketClient hookClient(1, &g_ClientConfigTest, nullptr);
    SocketContext socketContext;
    ClientConfigIpc configIpc = MakeClientConfigIpc(config);
    auto ptr = reinterpret_cast<const int8_t*>(&configIpc);
    auto size = sizeof(configIpc);
    ASSERT_TRUE(hookClient.ProtocolProc(socketContext, 0, ptr, size));

    struct timespec ts = {};
    clock_gettime(CLOCK_REALTIME, &ts);
    size_t metaSize = sizeof(ts);
    std::unique_ptr<uint8_t[]> buffer = std::make_unique<uint8_t[]>(metaSize);
    if (memcpy_s(buffer.get(), metaSize, &ts, sizeof(ts)) != EOK) {
        PROFILER_LOG_ERROR(LOG_CORE, "memcpy_s ts failed");
    }
    ASSERT_FALSE(hookClient.SendSimplifiedNmdInfo());
    sleep(WAIT_THREAD_TIME);
}
#endif

/*
 * @tc.name: WriteDataToFdInvalidFd
 * @tc.desc: test WriteDataToFd returns false with invalid fd.
 * @tc.type: FUNC
 */
HWTEST_F(HookSocketClientTest, WriteDataToFdInvalidFd, TestSize.Level0)
{
    HookSocketClient hookClient(1, &g_ClientConfigTest, nullptr);
    uint8_t data[] = {1, 2, 3};
    EXPECT_FALSE(hookClient.WriteDataToFd(-1, data, sizeof(data)));
}

/*
 * @tc.name: WriteDataToFdSuccess
 * @tc.desc: test WriteDataToFd writes data to a regular file fd and verifies content.
 * @tc.type: FUNC
 */
HWTEST_F(HookSocketClientTest, WriteDataToFdSuccess, TestSize.Level0)
{
    HookSocketClient hookClient(1, &g_ClientConfigTest, nullptr);
    char path[] = "/data/local/tmp/write_data_fd_test_XXXXXX";
    int fd = mkstemp(path);
    ASSERT_GE(fd, 0);
    unlink(path);
    uint8_t data[] = {0xAB, 0xCD, 0xEF};
    EXPECT_TRUE(hookClient.WriteDataToFd(fd, data, sizeof(data)));
    EXPECT_EQ(lseek(fd, 0, SEEK_SET), 0);
    uint8_t buf[sizeof(data)] = {0};
    EXPECT_EQ(read(fd, buf, sizeof(buf)), static_cast<ssize_t>(sizeof(data)));
    EXPECT_EQ(memcmp(buf, data, sizeof(data)), 0);
    close(fd);
}

/*
 * @tc.name: WriteDataToFdEmptyData
 * @tc.desc: test WriteDataToFd with zero-length data succeeds on a valid fd.
 * @tc.type: FUNC
 */
HWTEST_F(HookSocketClientTest, WriteDataToFdEmptyData, TestSize.Level0)
{
    HookSocketClient hookClient(1, &g_ClientConfigTest, nullptr);
    char path[] = "/data/local/tmp/write_data_fd_empty_XXXXXX";
    int fd = mkstemp(path);
    ASSERT_GE(fd, 0);
    unlink(path);
    uint8_t data[] = {0};
    EXPECT_TRUE(hookClient.WriteDataToFd(fd, data, 0));
    close(fd);
}

/*
 * @tc.name: HandleSimplifiedMemConfigChangedNullBuf
 * @tc.desc: test HandleSimplifiedMemConfigChanged returns false with null buffer.
 * @tc.type: FUNC
 */
HWTEST_F(HookSocketClientTest, HandleSimplifiedMemConfigChangedNullBuf, TestSize.Level0)
{
    HookSocketClient hookClient(1, &g_ClientConfigTest, nullptr);
    SocketContext context;
    EXPECT_FALSE(hookClient.HandleSimplifiedMemConfigChanged(context, nullptr, sizeof(SimplifiedMemConfigMsg)));
}

/*
 * @tc.name: HandleSimplifiedMemConfigChangedWrongSize
 * @tc.desc: test HandleSimplifiedMemConfigChanged returns false when size mismatches.
 * @tc.type: FUNC
 */
HWTEST_F(HookSocketClientTest, HandleSimplifiedMemConfigChangedWrongSize, TestSize.Level0)
{
    HookSocketClient hookClient(1, &g_ClientConfigTest, nullptr);
    SocketContext context;
    uint8_t data[] = {1, 2, 3};
    EXPECT_FALSE(
        hookClient.HandleSimplifiedMemConfigChanged(context, reinterpret_cast<const int8_t*>(data), sizeof(data)));
}

/*
 * @tc.name: HandleSimplifiedMemConfigChangedSuccess
 * @tc.desc: test HandleSimplifiedMemConfigChanged updates maxGrowthSize from message.
 * @tc.type: FUNC
 */
HWTEST_F(HookSocketClientTest, HandleSimplifiedMemConfigChangedSuccess, TestSize.Level0)
{
    ClientConfig config;
    HookSocketClient hookClient(1, &config, nullptr);
    SocketContext context;
    SimplifiedMemConfigMsg msg;
    msg.maxGrowthSize = 4096;
    auto buf = reinterpret_cast<const int8_t*>(&msg);
    EXPECT_TRUE(hookClient.HandleSimplifiedMemConfigChanged(context, buf, sizeof(msg)));
    EXPECT_EQ(hookClient.maxGrowthSize_, 4096u);
    EXPECT_EQ(config.maxGrowthSize, 4096u);
}

/*
 * @tc.name: HandleSimplifiedNmdDumpRequestInvalidFd
 * @tc.desc: test HandleSimplifiedNmdDumpRequest returns false when fd receive fails.
 * @tc.type: FUNC
 */
HWTEST_F(HookSocketClientTest, HandleSimplifiedNmdDumpRequestInvalidFd, TestSize.Level0)
{
    HookSocketClient hookClient(1, &g_ClientConfigTest, nullptr);
    SocketContext context;
    EXPECT_FALSE(hookClient.HandleSimplifiedNmdDumpRequest(context));
}

/*
 * @tc.name: ReadyFdFailureRetriesOnlyFd
 * @tc.desc: a failed fd handoff retries only the fd without another READY header
 * @tc.type: FUNC
 */
HWTEST_F(HookSocketClientTest, ReadyFdFailureRetriesOnlyFd, TestSize.Level0)
{
    int sockets[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets), 0);
    ClientConfig config;
    HookSocketClient hookClient(1, &config, nullptr);
    hookClient.unixSocketClient_ = std::make_shared<UnixSocketClient>();
    hookClient.unixSocketClient_->socketHandle_ = sockets[0];
    EXPECT_FALSE(hookClient.SendCacheFileEvent(0, CACHE_FILE_READY, -1));
    EXPECT_EQ(hookClient.readyHeaderFileIndex_, 0);
    int sentFd = open("/dev/null", O_RDONLY);
    ASSERT_GE(sentFd, 0);
    EXPECT_TRUE(hookClient.SendCacheFileEvent(0, CACHE_FILE_READY, sentFd));
    EXPECT_EQ(hookClient.readyHeaderFileIndex_, INVALID_CACHE_FILE_INDEX);
    close(sentFd);
    ExpectReadyHeaderAndFd(sockets[1]);
    close(sockets[1]);
}
} // namespace
