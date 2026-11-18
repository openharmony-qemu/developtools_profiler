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

#include <csignal>
#include <atomic>
#include <cerrno>
#include <pthread.h>
#include <semaphore.h>
#include "profiler_command_executor.h"
#include "profiler_session_manager.h"
#include "common.h"

namespace {
sem_t g_exitSem;
pthread_t g_watcherThread;
std::atomic<bool> g_watcherRunning{false};

void SignalHandler(int signal)
{
    if (signal == SIGINT) {
        sem_post(&g_exitSem);
    }
}

void* ExitWatcher(void*)
{
    while (g_watcherRunning.load(std::memory_order_acquire)) {
        if (sem_wait(&g_exitSem) != 0) {
            continue; // EINTR 重试
        }
        if (g_watcherRunning.load(std::memory_order_acquire)) {
            ProfilerSessionManager::GetInstance().RequestExit();
        }
    }
    return nullptr;
}

void StartExitWatcher()
{
    if (sem_init(&g_exitSem, 0, 0) != 0) {
        return;
    }
    g_watcherRunning = true;
    if (pthread_create(&g_watcherThread, nullptr, ExitWatcher, nullptr) != 0) {
        g_watcherRunning = false;
        sem_destroy(&g_exitSem);
        return;
    }
    if (signal(SIGINT, SignalHandler) == SIG_ERR) {
        printf("install SIGINT handler failed, errno=%d\n", errno);
    }
}

void StopExitWatcher()
{
    if (!g_watcherRunning.exchange(false)) {
        return;
    }
    if (signal(SIGINT, SIG_DFL) == SIG_ERR) {
        printf("reset SIGINT handler failed, errno=%d\n", errno);
    }
    sem_post(&g_exitSem); // 唤醒阻塞中的 sem_wait
    pthread_join(g_watcherThread, nullptr);
    sem_destroy(&g_exitSem);
}
} // namespace

int main(int argc, char* argv[])
{
    StartExitWatcher();

    ProfilerCommandExecutor executor;
    int ret = executor.Run(argc, argv);

    StopExitWatcher(); // 在静态析构前收线,避免触碰已析构的单例资源
    return ret;
}
