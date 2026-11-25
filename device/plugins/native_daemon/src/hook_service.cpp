/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2021-2023. All rights reserved.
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

#include "hook_service.h"

#include "hook_manager.h"
#include <cinttypes>
#include <sys/socket.h>
#include <unistd.h>
#include "common.h"
#include "logging.h"
#include "parameter.h"
#include "socket_context.h"

namespace OHOS::Developtools::NativeDaemon {
const int VEC_SHIFT = 2;
HookService* g_hookServiceInstance = nullptr;

void HookServiceDisconnectCallback(int socketFd)
{
    if (g_hookServiceInstance != nullptr) {
        g_hookServiceInstance->ClientDisconnectCallback(socketFd);
    }
}

bool HookService::SendFileCacheFd(SocketContext &context, int32_t pid, uint16_t fileIndex)
{
    if (hookMgr_ == nullptr) {
        return false;
    }
    int cacheFd = hookMgr_->CreateFileCacheFd();
    if (cacheFd < 0) {
        return false;
    }
    bool ret = false;
    {
        HookCacheFileMsg cacheFileMsg(pid, fileIndex, CACHE_FILE_CREATED);
        std::lock_guard<std::mutex> lock(socketSendMtx_);
        ret = context.SendHookConfig(reinterpret_cast<uint8_t*>(&cacheFileMsg), sizeof(cacheFileMsg)) &&
            context.SendFileDescriptor(cacheFd);
    }
    if (!ret) {
        PROFILER_LOG_ERROR(LOG_CORE, "SendFileCacheFd failed to deliver data fd %d, pid:%d index:%u",
            cacheFd, pid, fileIndex);
        close(cacheFd);
        shutdown(context.GetSocketHandle(), SHUT_RDWR);
        return false;
    }
    hookMgr_->RotateCacheFdOnReturn(pid, fileIndex, cacheFd);
    close(cacheFd);
    return true;
}

bool HookService::SendInitialFileCacheFds(SocketContext &context, int32_t pid, const std::string& name)
{
    if (hookMgr_ == nullptr || !hookMgr_->PrepareFileCacheContext(pid, name)) {
        return false;
    }
    for (uint16_t fileIndex = 0; fileIndex < FILE_CACHE_FD_COUNT; ++fileIndex) {
        int cacheFd = hookMgr_->CreateFileCacheFd();
        if (cacheFd < 0) {
            return false;
        }
        bool ret = context.SendFileDescriptor(cacheFd);
        if (!ret) {
            PROFILER_LOG_ERROR(LOG_CORE, "SendInitialFileCacheFds lost data fd %d, pid:%d index:%u",
                cacheFd, pid, fileIndex);
            close(cacheFd);
            shutdown(context.GetSocketHandle(), SHUT_RDWR);
            return false;
        }
        hookMgr_->SaveInitialCacheFds(pid, fileIndex, cacheFd);
        close(cacheFd);
    }
    return true;
}

HookService::HookService(const ClientConfig& clientConfig, std::shared_ptr<HookManager> hook, bool multipleProcesses)
    : clientConfig_(clientConfig), hookMgr_(hook), multipleProcesses_(multipleProcesses)
{
    serviceName_ = "HookService";
    StartService(DEFAULT_UNIX_SOCKET_HOOK_PATH);
}

HookService::HookService(const Container::ClientConfig& clientConfig, std::shared_ptr<HookManager> hook,
    bool multipleProcesses, bool isContainerScene)
    : containerClientConfig_(clientConfig), hookMgr_(hook), multipleProcesses_(multipleProcesses),
      isContainerScene_(isContainerScene)
{
    serviceName_ = "HookService";
    isContainerScene_ = true;
    StartService("/data/virt_service/virt_comm/rgm_hmos/uds/hiprofiler/hook_unix_socket", true);
}

HookService::~HookService()
{
    if (g_hookServiceInstance == this) {
        g_hookServiceInstance = nullptr;
    }
    serviceEntry_ = nullptr;
}

bool HookService::StartService(const std::string& unixSocketName, bool isCustomized)
{
    serviceEntry_ = std::make_shared<ServiceEntry>();
    g_hookServiceInstance = this;
    if (!serviceEntry_->StartServer(unixSocketName, HookServiceDisconnectCallback, isCustomized)) {
        g_hookServiceInstance = nullptr;
        serviceEntry_ = nullptr;
        PROFILER_LOG_DEBUG(LOG_CORE, "Start IPC Service FAIL");
        return false;
    }
    serviceEntry_->RegisterService(*this);
    PROFILER_LOG_INFO(LOG_CORE, "StartService[%d] finsh", isContainerScene_);
    return true;
}

bool HookService::HandlePeerMessage(SocketContext &context, const int8_t *buf, uint32_t size)
{
    bool isEnableFileCacheMode = isContainerScene_ ? containerClientConfig_.enableFileCacheMode :
        clientConfig_.enableFileCacheMode;
    if (isEnableFileCacheMode && size == sizeof(HookCacheFileMsg)) {
        ReceiveCacheFileMsg(context, buf);
        return true;
    }
    std::string path = hookMgr_->GetArktsDiagPath(buf, size);
    if (path.empty()) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(socketSendMtx_);
        context.SendHookConfig(reinterpret_cast<const uint8_t *>(path.c_str()), path.size());
    }
    PROFILER_LOG_INFO(LOG_CORE, "ProtocolProc, receive message does not from hook client, just return");
    return false;
}

bool HookService::HandleControlCommand(SocketContext &context, uint32_t cmd)
{
    if (cmd != MEM_LEAK_DONE_CMD) {
        return false;
    }

    if (hookMgr_ == nullptr) {
        PROFILER_LOG_ERROR(LOG_CORE, "HandleControlCommand invalid hookMgr_");
        return true;
    }
    struct ucred cred;
    GetPeerUcred(context, cred);
    if (!hookMgr_->CheckHookPid(static_cast<int32_t>(cred.pid))) {
        PROFILER_LOG_ERROR(LOG_CORE, "HandleControlCommand check client pid failed");
        return true;
    }
    if (!hookMgr_->HandleMemLeakDone()) {
        PROFILER_LOG_ERROR(LOG_CORE, "HandleControlCommand mem leak done failed");
    }
    return true;
}

bool HookService::ResolveProcessName(int32_t peerConfig, std::string& procName)
{
    hookMgr_->SetPid(peerConfig);
    std::string filePath = "/proc/" + std::to_string(peerConfig) + "/cmdline";
    std::string bundleName;
    if (!LoadStringFromFile(filePath, bundleName)) {
        PROFILER_LOG_ERROR(LOG_CORE, "Get process name by pid failed!, pid: %d", peerConfig);
        return false;
    }
    bundleName.resize(strlen(bundleName.c_str()));
    if (bundleName.size() >= 2 && bundleName.substr(0, 2) == "./") {
        bundleName = bundleName.substr(2);
    }
    size_t found = bundleName.rfind("/");
    procName = (found != std::string::npos) ? bundleName.substr(found + 1) : bundleName;
    return true;
}

void HookService::ConvertPeerPidToHookpid(int32_t &peerPid)
{
    if (!isContainerScene_) {
        return;
    }
    int hookPid = hookMgr_->GetHookpidByNSpid(peerPid);
    if (hookPid != -1) {
        PROFILER_LOG_INFO(LOG_CORE, "ProtocolProc convert NSpid[%d] -> pid[%d]", peerPid, hookPid);
        peerPid = hookPid;
    }
}

void HookService::ConvertPeerPidToHookpid(SocketContext &context, int32_t &peerPid)
{
    if (!isContainerScene_) {
        return;
    }
    if (hookMgr_->GetHookConfig().startup_mode()) {
        struct ucred cred;
        (void)memset_s(&cred, sizeof(cred), 0, sizeof(cred));
        GetPeerUcred(context, cred);
        peerPid = cred.pid;
        return;
    }
    ConvertPeerPidToHookpid(peerPid);
}

bool HookService::CheckContainerClientOnStartupMode(int32_t peerPid, const std::string& procName)
{
    if (!isContainerScene_ || !hookMgr_->GetHookConfig().startup_mode()) {
        return false;
    }
    if (!hookMgr_->CheckHookProcName(procName)) {
        PROFILER_LOG_ERROR(LOG_CORE, "Check container client procName failed on startup mode");
        return false;
    }
    hookMgr_->SetHookpidAndNSpid(peerPid);
    return true;
}

void HookService::GetPeerUcred(SocketContext &context, struct ucred &cred)
{
    int socketHandle = context.GetSocketHandle();
    socklen_t len = sizeof(struct ucred);
    if (getsockopt(socketHandle, SOL_SOCKET, SO_PEERCRED, &cred, &len) == -1) {
        PROFILER_LOG_ERROR(LOG_CORE, "HookService ProtocolProc getsockopt failed");
        return;
    }
}

bool HookService::CheckConnectionPermission(SocketContext &context, pid_t pid, const std::string& procName)
{
    if ((!firstProcess_) && (!multipleProcesses_)) {
        return false;
    }
    firstProcess_ = false;

    struct ucred cred;
    GetPeerUcred(context, cred);
    if (pid != cred.pid) {
        PROFILER_LOG_ERROR(LOG_CORE, "HookService ProtocolProc process check cred failed");
        return false;
    }

    if (hookMgr_->GetHookConfig().startup_mode()) {
        if (isContainerScene_) {
            return CheckContainerClientOnStartupMode(pid, procName);
        }
        return true;
    }

    auto it = pidInfo_.find(cred.pid);
    if (it == pidInfo_.end() || it->second.first != cred.uid || it->second.second != cred.gid) {
        PROFILER_LOG_ERROR(LOG_CORE, "HookService ProtocolProc process uid gid check failed");
        return false;
    }
    return true;
}

bool HookService::SendSharedMemoryFds(SocketContext &context, int32_t peerConfig, const std::string& procName)
{
    int sharedMemCount = clientConfig_.offlineSymbolization ? SHARED_MEMORY_NUM : 1;
    std::vector<int> fdVec = hookMgr_->GetFds(peerConfig, procName, sharedMemCount);
    for (int i = 0; i < sharedMemCount; ++i) {
        int eventFd = fdVec[i * VEC_SHIFT];
        int smbFd = fdVec[i * VEC_SHIFT + 1];
        if (eventFd == smbFd) {
            PROFILER_LOG_ERROR(LOG_CORE, "Get fd failed!, name: %s, pid: %d", procName.c_str(), peerConfig);
            return false;
        }
        context.SendFileDescriptor(smbFd);
        context.SendFileDescriptor(eventFd);
    }
    return true;
}

bool HookService::SendPeerFds(SocketContext &context, int32_t peerConfig, const std::string& procName)
{
    bool isEnableFileCacheMode = isContainerScene_ ? containerClientConfig_.enableFileCacheMode :
        clientConfig_.enableFileCacheMode;
    if (isEnableFileCacheMode) {
        if (!SendInitialFileCacheFds(context, peerConfig, procName)) {
            PROFILER_LOG_ERROR(LOG_CORE, "ProtocolProc send initial file cache fds failed");
            return false;
        }
        return true;
    }
    return SendSharedMemoryFds(context, peerConfig, procName);
}

bool HookService::SendAsyncStackFd(SocketContext &context, int32_t pid, const std::string& name)
{
    if (!clientConfig_.asyncStackEnable) {
        return true;
    }
    int fd = hookMgr_->GetAsyncStackFd(pid, name);
    if (fd < 0) {
        PROFILER_LOG_ERROR(LOG_CORE, "ProtocolProc async stack fd unavailable for pid=%d", pid);
        return false;
    }
    context.SendFileDescriptor(fd);
    return true;
}

bool HookService::SendMemLeakFd(SocketContext &context)
{
    if (clientConfig_.memLeakFormat == MemLeakFormat::TYPE_DISABLE) {
        return true;
    }
    int fd = hookMgr_->CreateMemLeakFile();
    if (fd < 0) {
        PROFILER_LOG_ERROR(LOG_CORE, "SendMemLeakFd invalid fd");
        return false;
    }
    if (!context.SendFileDescriptor(fd)) {
        PROFILER_LOG_ERROR(LOG_CORE, "SendMemLeakFd send fd failed");
        return false;
    }
    PROFILER_LOG_INFO(LOG_CORE, "SendMemLeakFd sent fd %d", fd);
    return true;
}

void HookService::SaveSocketFd(SocketContext &context, pid_t pid)
{
    int socketFd = context.GetSocketHandle();
    if (socketFd <= 0) {
        PROFILER_LOG_ERROR(LOG_CORE, "SaveSocketFd invalid socket fd, pid: %d", pid);
        return;
    }
    std::unique_lock<std::mutex> socketLock(pidFdMtx_);
    pidFds_[pid] = socketFd;
}

void HookService::AddPidInfo(pid_t pid, uid_t uid, gid_t gid)
{
    std::unique_lock<std::mutex> lock(pidInfoMtx_);
    pidInfo_[pid] = std::make_pair(uid, gid);
}

void HookService::RemovePidInfo(pid_t pid)
{
    std::unique_lock<std::mutex> lock(pidInfoMtx_);
    pidInfo_.erase(pid);
}

void HookService::CloseSocketFd(pid_t pid)
{
    std::unique_lock<std::mutex> lock(pidFdMtx_);
    auto it = pidFds_.find(pid);
    if (it == pidFds_.end()) {
        PROFILER_LOG_ERROR(LOG_CORE, "NativeMemoryProfilerSaService::CloseSocketFd pid invalid");
        return;
    }
    int socketFd = it->second;
    pidFds_.erase(it);
    if (socketFd <= 0 || serviceEntry_ == nullptr) {
        PROFILER_LOG_ERROR(LOG_CORE, "CloseSocketFd invalid socket fd, pid: %d", pid);
        return;
    }
    lock.unlock();
    serviceEntry_->RemoveContext(socketFd);
}

bool HookService::HasSocketFd(pid_t pid)
{
    std::lock_guard<std::mutex> lock(pidFdMtx_);
    auto it = pidFds_.find(pid);
    return it != pidFds_.end() && it->second > 0;
}

void HookService::ClientDisconnectCallback(int socketFd)
{
    pid_t pid = 0;
    {
        std::lock_guard<std::mutex> lock(pidFdMtx_);
        for (const auto& [key, value] : pidFds_) {
            if (value == socketFd) {
                pid = key;
                break;
            }
        }
    }
    PROFILER_LOG_INFO(LOG_CORE, "ClientDisconnectCallback: socket %d disconnected, pid %d", socketFd, pid);
    if (pid > 0 && hookMgr_ != nullptr) {
        (void)hookMgr_->HandleClientDisconnectedByPid(pid);
    }
}

bool HookService::ProtocolProc(SocketContext &context, uint32_t pnum, const int8_t *buf, const uint32_t size)
{
    if (hookMgr_ == nullptr) {
        return false;
    }
    PROFILER_LOG_INFO(LOG_CORE, "ProtocolProc[%d] recv size[%u]", isContainerScene_, size);
    if (isContainerScene_) {
        return HandleContainerClientMsg(context, pnum, buf, size);
    }
    return HandleClientMsg(context, pnum, buf, size);
}

bool HookService::HandleClientMsg(SocketContext &context, uint32_t pnum, const int8_t *buf, const uint32_t size)
{
    if (size != sizeof(int)) {
        return HandlePeerMessage(context, buf, size);
    }
    int peerConfig = *const_cast<int *>(reinterpret_cast<const int *>(buf));
    if (HandleControlCommand(context, static_cast<uint32_t>(peerConfig))) {
        return true;
    }
    if (peerConfig == -1) {
        return false;
    }
    std::string procName;
    if (!ResolveProcessName(peerConfig, procName)) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mtx_);
    if (!CheckConnectionPermission(context, static_cast<pid_t>(peerConfig))) {
        return false;
    }
    SaveSocketFd(context, static_cast<pid_t>(peerConfig));
    ClientConfigIpc clientConfigIpc;
    PROFILER_LOG_DEBUG(LOG_CORE, "ProtocolProc, receive client message, and send hook config[%zu] to process %d",
        sizeof(clientConfigIpc), peerConfig);
    {
        std::unique_lock<std::mutex> sendLock(socketSendMtx_);
        if (!ConvertClientConfigToIpc(clientConfig_, clientConfigIpc) ||
            !context.SendHookConfig(reinterpret_cast<const uint8_t *>(&clientConfigIpc), sizeof(clientConfigIpc))) {
            sendLock.unlock();
            PROFILER_LOG_ERROR(LOG_CORE, "ProtocolProc send client config failed");
            CloseSocketFd(static_cast<pid_t>(peerConfig));
            return false;
        }
        if (!SendPeerFds(context, peerConfig, procName) ||
            !SendAsyncStackFd(context, peerConfig, procName) || !SendMemLeakFd(context)) {
            sendLock.unlock();
            CloseSocketFd(static_cast<pid_t>(peerConfig));
            return false;
        }
    }
    hookMgr_->ResetStartupParam(static_cast<pid_t>(peerConfig));
    return true;
}

bool HookService::HandleContainerClientMsg(SocketContext &context, uint32_t pnum, const int8_t *buf,
    const uint32_t size)
{
    if (size != sizeof(int)) {
        return HandlePeerMessage(context, buf, size);
    }
    int peerConfig = *const_cast<int *>(reinterpret_cast<const int *>(buf));
    if (peerConfig == -1) {
        return false;
    }
    ConvertPeerPidToHookpid(context, peerConfig);
    std::string procName;
    if (!ResolveProcessName(peerConfig, procName)) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mtx_);
    if (!CheckConnectionPermission(context, static_cast<pid_t>(peerConfig), procName)) {
        return false;
    }
    SaveSocketFd(context, static_cast<pid_t>(peerConfig));
    Container::ClientConfigIpc containerClientConfigIpc;
    PROFILER_LOG_DEBUG(LOG_CORE, "ProtocolProc, receive client message, and send hook config[%zu] to process %d",
        sizeof(containerClientConfigIpc), peerConfig);
    {
        std::unique_lock<std::mutex> sendLock(socketSendMtx_);
        if (!Container::ConvertClientConfigToIpc(containerClientConfig_, containerClientConfigIpc) ||
            !context.SendHookConfig(reinterpret_cast<const uint8_t *>(&containerClientConfigIpc),
            sizeof(containerClientConfigIpc))) {
            sendLock.unlock();
            PROFILER_LOG_ERROR(LOG_CORE, "ProtocolProc send client config failed");
            CloseSocketFd(static_cast<pid_t>(peerConfig));
            return false;
        }
        if (!SendPeerFds(context, peerConfig, procName)) {
            sendLock.unlock();
            PROFILER_LOG_ERROR(LOG_CORE, "ProtocolProc send client fds failed");
            CloseSocketFd(static_cast<pid_t>(peerConfig));
            return false;
        }
    }
    hookMgr_->ResetStartupParam(static_cast<pid_t>(peerConfig));
    return true;
}

void HookService::ReceiveCacheFileMsg(SocketContext &context, const int8_t *buf)
{
    if (buf == nullptr) {
        return;
    }

    HookCacheFileMsg cacheFileMsg = *reinterpret_cast<HookCacheFileMsg *>(const_cast<int8_t*>(buf));
    ConvertPeerPidToHookpid(cacheFileMsg.hookPid);
    struct ucred cred;
    GetPeerUcred(context, cred);
    if (cacheFileMsg.hookPid != cred.pid) {
        PROFILER_LOG_ERROR(LOG_CORE, "ReceiveCacheFileMsg check client pid %d %d failed",
            cacheFileMsg.hookPid, cred.pid);
        return;
    }

    std::lock_guard<std::mutex> lock(mtx_);
    if (cacheFileMsg.msgType == CACHE_FILE_READY) {
        int cacheFd = context.ReceiveFileDiscriptor();
        if (cacheFd < 0) {
            PROFILER_LOG_ERROR(LOG_CORE, "ReceiveCacheFileMsg lost data fd, pid:%d index:%u",
                cacheFileMsg.hookPid, cacheFileMsg.fileIndex);
            shutdown(context.GetSocketHandle(), SHUT_RDWR);
            return;
        }
        if (!hookMgr_->HandleCachedFileFdByPid(cacheFileMsg.hookPid, cacheFd, cacheFileMsg.fileIndex)) {
            PROFILER_LOG_ERROR(LOG_CORE, "ReceiveCacheFileMsg failed to queue data fd %d, pid:%d index:%u",
                cacheFd, cacheFileMsg.hookPid, cacheFileMsg.fileIndex);
            close(cacheFd);
            shutdown(context.GetSocketHandle(), SHUT_RDWR);
            return;
        }
        PROFILER_LOG_INFO(LOG_CORE, "ReceiveCacheFileMsg pid:%d ready index %u",
            cacheFileMsg.hookPid, cacheFileMsg.fileIndex);
        if (!hookMgr_->IsCacheFileStopRequested(cacheFileMsg.hookPid)) {
            if (!SendFileCacheFd(context, cacheFileMsg.hookPid, cacheFileMsg.fileIndex)) {
                PROFILER_LOG_ERROR(LOG_CORE, "ReceiveCacheFileMsg replenish fd failed, pid:%d index:%u",
                    cacheFileMsg.hookPid, cacheFileMsg.fileIndex);
            }
        } else {
            hookMgr_->RotateCacheFdOnReturn(cacheFileMsg.hookPid, cacheFileMsg.fileIndex, -1);
        }
        return;
    }
    if (cacheFileMsg.msgType == CACHE_FILE_STOP) {
        if (!hookMgr_->HandleCacheFileStopByPid(cacheFileMsg.hookPid)) {
            PROFILER_LOG_ERROR(LOG_CORE, "ReceiveCacheFileMsg stop failed, pid:%d", cacheFileMsg.hookPid);
        }
    }
}

void HookService::SendCommand(pid_t pid, uint32_t cmd)
{
    std::unique_lock<std::mutex> lock(pidFdMtx_);
    auto it = pidFds_.find(pid);
    if (it == pidFds_.end() || it->second <= 0) {
        PROFILER_LOG_WARN(LOG_CORE, "SendCommand: control socket unavailable, pid %d cmd %u", pid, cmd);
        return;
    }
    int sockFd = it->second;
    lock.unlock();
    PROFILER_LOG_INFO(LOG_CORE, "SendCommand: send cmd %u to pid %d via socket %d", cmd, pid, sockFd);

    struct ProtocolHead phead;
    phead.protoType = PROTOCOL_TYPE_PROTOBUF;
    phead.protoSize = sizeof(cmd) + sizeof(struct ProtocolHead);
    std::lock_guard<std::mutex> sendLock(socketSendMtx_);
    if (send(sockFd, reinterpret_cast<int8_t*>(&phead),
             sizeof(phead), 0) == -1) {
        PROFILER_LOG_ERROR(LOG_CORE, "SendCommand send head failed, cmd: %u", cmd);
        return;
    }
    if (send(sockFd, reinterpret_cast<int8_t*>(&cmd),
             sizeof(cmd), 0) == -1) {
        PROFILER_LOG_ERROR(LOG_CORE, "SendCommand send cmd failed, cmd: %u", cmd);
    }
}

void HookService::SendBackpressureState(pid_t pid, const BackpressureStateMsg& state)
{
    if (isContainerScene_) {
        return;
    }
    std::unique_lock<std::mutex> lock(pidFdMtx_);
    auto it = pidFds_.find(pid);
    if (it == pidFds_.end() || it->second <= 0) {
        return;
    }
    int sockFd = it->second;
    lock.unlock();

    PROFILER_LOG_INFO(LOG_CORE, "SendBackpressureState: pid=%d queueDepth=%u, delay=%uns",
        pid, state.queueDepth, state.recommendedDelayNs);

    struct ProtocolHead phead;
    phead.protoType = PROTOCOL_TYPE_PROTOBUF;
    phead.protoSize = sizeof(state) + sizeof(struct ProtocolHead);
    std::lock_guard<std::mutex> sendLock(socketSendMtx_);
    if (send(sockFd, reinterpret_cast<int8_t*>(&phead), sizeof(phead), 0) == -1) {
        PROFILER_LOG_WARN(LOG_CORE, "SendBackpressureState send head failed, pid %d", pid);
        return;
    }
    if (send(sockFd, reinterpret_cast<const int8_t*>(&state), sizeof(state), 0) == -1) {
        PROFILER_LOG_WARN(LOG_CORE, "SendBackpressureState send state failed, pid %d", pid);
    }
}
}
