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

#include "napi_hidebug_profiler.h"

#include <memory>
#include <string>

#include "error_code.h"
#include "hiappevent_util.h"
#include "hidebug_native_interface.h"
#include "hilog/log.h"
#include "napi/native_node_api.h"
#include "napi_util.h"

namespace OHOS {
namespace HiviewDFX {
namespace {
#undef LOG_DOMAIN
#define LOG_DOMAIN 0xD002D0A
#undef LOG_TAG
#define LOG_TAG "HiDebug_Profiler_NAPI"

constexpr int32_t MIN_PROFILER_ARGS = 2;
constexpr int32_t MAX_PROFILER_ARGS = 3;
constexpr int32_t FIRST_PARAM = 0;
constexpr int32_t SECOND_PARAM = 1;
constexpr int32_t THIRD_PARAM = 2;

constexpr std::pair<HiDebug_ErrorCode, const char*> PROFILER_ERR_MSG_MAP[] = {
    {HIDEBUG_RES_PROF_INVALID_RESOURCE_TYPE, "Invalid resource type."},
    {HIDEBUG_RES_PROF_INVALID_MAX_DURATION, "Invalid maximum duration."},
    {HIDEBUG_RES_PROF_INVALID_FILTER_SIZE, "Invalid filter size."},
    {HIDEBUG_RES_PROF_INVALID_MAX_STACK_DEPTH, "Invalid stack depth."},
    {HIDEBUG_RES_PROF_INVALID_STATISTICS_INTERVAL, "Invalid statistics interval."},
    {HIDEBUG_RES_PROF_INVALID_SAMPLE_INTERVAL, "Invalid sample interval bytes."},
    {HIDEBUG_RES_PROF_ALREADY_STARTED, "Resource profiler already started."},
    {HIDEBUG_RES_PROF_NOT_STARTED, "Failed to stop resource profiling because it is not started."},
    {HIDEBUG_RES_PROF_PROCESS_OVERLIMIT, "The number of resource profiling processes exceeds."},
    {HIDEBUG_RES_PROF_CONFLICT,
        "Resource profiling conflicts with CLI tools or system profiling tasks."},
    {HIDEBUG_RES_PROF_DAILY_QUOTA_EXCEEDED, "The daily quota for resource collection has been exhausted."},
    {HIDEBUG_RES_PROF_CPU_OVERLOADED, "The system CPU is overloaded."},
    {HIDEBUG_RES_PROF_MEM_PRESSURE_CRITICAL, "The available memory space is insufficient."},
    {HIDEBUG_RES_PROF_STORAGE_PRESSURE_CRITICAL, "The available storage space is insufficient."},
    {HIDEBUG_RES_PROF_FAILURE, "Other profiling errors."},
    {HIDEBUG_RES_PROF_INVALID_MAX_ASYNC_NESTING_DEPTH, "Invalid nesting depth."},
    {HIDEBUG_RES_PROF_INVALID_MAX_ASYNC_TASK_STACK_DEPTH, "Invalid async-stack depth."},
};

const char* GetProfilerErrorMessage(HiDebug_ErrorCode code)
{
    for (const auto& [errCode, msg] : PROFILER_ERR_MSG_MAP) {
        if (errCode == code) {
            return msg;
        }
    }
    return "Unknown profiler error.";
}

struct ProfilerEventData {
    int32_t type;
    std::string filePath;
};

// Holds the threadsafe function; release happens only here so the TSFN refcount
// stays consistent no matter which path drops the callback (slot cleared,
// overwritten by a new session, or start failure).
struct TsfnGuard {
    napi_threadsafe_function tsfn = nullptr;
    ~TsfnGuard()
    {
        if (tsfn != nullptr) {
            napi_release_threadsafe_function(tsfn, napi_tsfn_release);
        }
    }
};

napi_value CreateProfilerResult(napi_env env, int32_t type, const std::string& filePath)
{
    napi_value result = nullptr;
    napi_create_object(env, &result);
    napi_value jsType = nullptr;
    napi_create_int32(env, type, &jsType);
    napi_set_named_property(env, result, "type", jsType);
    napi_value jsFilePath = nullptr;
    napi_create_string_utf8(env, filePath.c_str(), filePath.size(), &jsFilePath);
    napi_set_named_property(env, result, "filePath", jsFilePath);
    return result;
}

void ClearPendingException(napi_env env)
{
    bool pending = false;
    if (napi_is_exception_pending(env, &pending) == napi_ok && pending) {
        napi_value exception = nullptr;
        napi_get_and_clear_last_exception(env, &exception);
        HILOG_ERROR(LOG_CORE, "JS profiler callback threw an exception");
    }
}

// Runs on the JS thread with a valid env; the JS callback reference is managed
// by the TSFN itself and released on finalize.
void CallJsCallback(napi_env env, napi_value jsCallback, void* /*context*/, void* data)
{
    auto* eventData = static_cast<ProfilerEventData*>(data);
    if (eventData == nullptr) {
        return;
    }
    napi_value jsResult = CreateProfilerResult(env, eventData->type, eventData->filePath);
    delete eventData;
    if (jsResult == nullptr) {
        HILOG_ERROR(LOG_CORE, "CallJsCallback: create ProfilerResult failed");
        ClearPendingException(env);
        return;
    }
    napi_value undefined = nullptr;
    napi_get_undefined(env, &undefined);
    if (napi_call_function(env, undefined, jsCallback, 1, &jsResult, nullptr) != napi_ok) {
        HILOG_ERROR(LOG_CORE, "CallJsCallback: call js function failed");
    }
    ClearPendingException(env);
}

// TSFN finalize. Deliberately does NOT touch the native session slot: finalize
// carries no session identity, and clearing the slot here could wipe a NEWER
// session's callback (stale finalize racing a fresh start). A session left over
// by a destroyed env is recoverable via stopProfiler (stop failure path clears
// the slot), which is safer than dropping an in-flight collection result.
void ThreadFinalize(napi_env /*env*/, void* /*data*/, void* /*hint*/)
{
    HILOG_INFO(LOG_CORE, "ThreadFinalize: profiler TSFN finalized");
}

bool CreateProfilerTsfn(napi_env env, napi_value jsCallback, napi_threadsafe_function& tsfn)
{
    napi_value resourceName = nullptr;
    napi_create_string_utf8(env, "HiDebugProfiler", NAPI_AUTO_LENGTH, &resourceName);
    napi_status status = napi_create_threadsafe_function(env, jsCallback, nullptr, resourceName,
        0, 1, nullptr, ThreadFinalize, nullptr, CallJsCallback, &tsfn);
    if (status == napi_ok && tsfn != nullptr) {
        napi_unref_threadsafe_function(env, tsfn);
        return true;
    }
    return false;
}

struct ProfilerFieldSpec {
    const char* name;
    uint32_t ProfilerConfig::*field;
    uint32_t min;
    uint32_t max;
    HiDebug_ErrorCode rangeErrCode;
};

constexpr ProfilerFieldSpec PROFILER_FIELD_SPECS[] = {
    {"maxDurationSec", &ProfilerConfig::maxDurationSec, 1, 3600,
        HIDEBUG_RES_PROF_INVALID_MAX_DURATION},
    {"filterSize", &ProfilerConfig::filterSize, 1, 4294967295U,
        HIDEBUG_RES_PROF_INVALID_FILTER_SIZE},
    {"maxStackDepth", &ProfilerConfig::maxStackDepth, 1, 30,
        HIDEBUG_RES_PROF_INVALID_MAX_STACK_DEPTH},
    {"statisticsIntervalSec", &ProfilerConfig::statisticsIntervalSec, 1, 3600,
        HIDEBUG_RES_PROF_INVALID_STATISTICS_INTERVAL},
    {"sampleIntervalBytes", &ProfilerConfig::sampleIntervalBytes, 384, 4294967295U,
        HIDEBUG_RES_PROF_INVALID_SAMPLE_INTERVAL},
    {"maxAsyncNestingDepth", &ProfilerConfig::maxAsyncNestingDepth, 0, 16,
        HIDEBUG_RES_PROF_INVALID_MAX_ASYNC_NESTING_DEPTH},
    {"maxAsyncTaskStackDepth", &ProfilerConfig::maxAsyncTaskStackDepth, 1, 256,
        HIDEBUG_RES_PROF_INVALID_MAX_ASYNC_TASK_STACK_DEPTH},
};

bool ParseProfilerUint32Fields(napi_env env, napi_value config, ProfilerConfig& profConfig,
    int32_t& errCode, std::string& errMsg)
{
    for (const auto& spec : PROFILER_FIELD_SPECS) {
        napi_value value = nullptr;
        if (!GetNapiObjectProperty(env, config, spec.name, value)) {
            continue; // optional field: keep default value
        }
        uint32_t num = profConfig.*spec.field;
        if (!GetNapiUint32Value(env, value, num)) {
            errCode = ErrorCode::PARAMETER_ERROR;
            errMsg = BuildPropertyTypeMismatchError(THIRD_PARAM, spec.name, "number", env, value);
            return false;
        }
        if (num < spec.min || num > spec.max) {
            errCode = static_cast<int32_t>(spec.rangeErrCode);
            errMsg = GetProfilerErrorMessage(spec.rangeErrCode);
            return false;
        }
        profConfig.*spec.field = num;
    }
    return true;
}

bool ParseProfilerConfig(napi_env env, napi_value config, ProfilerConfig& profConfig,
    int32_t& errCode, std::string& errMsg)
{
    if (!ParseProfilerUint32Fields(env, config, profConfig, errCode, errMsg)) {
        return false;
    }
    napi_value discardValue = nullptr;
    if (GetNapiObjectProperty(env, config, "discardDestroyed", discardValue) &&
        !GetNapiBoolValue(env, discardValue, profConfig.discardDestroyed)) {
        errCode = ErrorCode::PARAMETER_ERROR;
        errMsg = BuildPropertyTypeMismatchError(THIRD_PARAM, "discardDestroyed", "boolean", env, discardValue);
        return false;
    }
    return true;
}

struct StartProfilerParams {
    int32_t type = 0;
    napi_value jsCallback = nullptr;
    ProfilerConfig config;
    std::string errMsg;
    int32_t errCode = 0;
};

bool ParseStartProfilerParams(napi_env env, napi_callback_info info, StartProfilerParams& params)
{
    size_t argc = MAX_PROFILER_ARGS;
    napi_value argv[MAX_PROFILER_ARGS] = {nullptr};
    if (napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr) != napi_ok) {
        params.errMsg = "Parameter error. Failed to get the callback info.";
        params.errCode = ErrorCode::PARAMETER_ERROR;
        return false;
    }
    int32_t typeValue = 0;
    if (argc < MIN_PROFILER_ARGS) {
        params.errMsg = BuildParamCountError(MIN_PROFILER_ARGS, argc);
        params.errCode = ErrorCode::PARAMETER_ERROR;
        return false;
    }
    if (!GetNapiInt32Value(env, argv[FIRST_PARAM], typeValue)) {
        params.errMsg = BuildParamTypeMismatchError(FIRST_PARAM, "ProfilerResourceType", env, argv[FIRST_PARAM]);
        params.errCode = ErrorCode::PARAMETER_ERROR;
        return false;
    }
    if (!MatchValueType(env, argv[SECOND_PARAM], napi_function)) {
        params.errMsg = BuildParamTypeMismatchError(SECOND_PARAM, "function", env, argv[SECOND_PARAM]);
        params.errCode = ErrorCode::PARAMETER_ERROR;
        return false;
    }
    params.type = typeValue;
    params.jsCallback = argv[SECOND_PARAM];
    if (argc >= MAX_PROFILER_ARGS) {
        if (!MatchValueType(env, argv[THIRD_PARAM], napi_object)) {
            params.errMsg = BuildParamTypeMismatchError(THIRD_PARAM, "ProfilerConfig", env, argv[THIRD_PARAM]);
            params.errCode = ErrorCode::PARAMETER_ERROR;
            return false;
        }
        if (!ParseProfilerConfig(env, argv[THIRD_PARAM], params.config,
            params.errCode, params.errMsg)) {
            return false;
        }
    }
    return true;
}

} // namespace

class StartProfilerAsyncTask : public AsyncTask {
public:
    StartProfilerAsyncTask() : AsyncTask("startProfilerAsync"),
        apiInvokeRecorder_("startProfiler") {}

protected:
    napi_value InitAsyncTask(napi_env env, napi_callback_info info) override
    {
        StartProfilerParams params;
        if (!ParseStartProfilerParams(env, info, params)) {
            apiInvokeRecorder_.SetErrorCode(params.errCode);
            if (params.errCode == ErrorCode::PARAMETER_ERROR) {
                return CreateErrorMessage(env, std::to_string(params.errCode), params.errMsg);
            }
            return CreateErrorMessage(env, params.errCode, params.errMsg);
        }
        napi_threadsafe_function tsfn = nullptr;
        if (!CreateProfilerTsfn(env, params.jsCallback, tsfn)) {
            apiInvokeRecorder_.SetErrorCode(ErrorCode::SYSTEM_STATUS_ABNORMAL);
            return CreateErrorMessage(env, ErrorCode::SYSTEM_STATUS_ABNORMAL,
                "Failed to create threadsafe function.");
        }
        guard_ = std::make_shared<TsfnGuard>();
        guard_->tsfn = tsfn;
        type_ = params.type;
        config_ = params.config;
        return nullptr;
    }

    void Work(napi_env env) override
    {
        HILOG_INFO(LOG_CORE, "StartProfiler work begin, type: %{public}d.", type_);
        auto guard = guard_; // local copy for lambda capture (C++17 no implicit this)
        auto nativeCallback = [guard](int32_t type, const std::string& filePath) {
            auto* data = new (std::nothrow) ProfilerEventData{type, filePath};
            if (data == nullptr) {
                return;
            }
            if (napi_call_threadsafe_function(guard->tsfn, data, napi_tsfn_blocking) != napi_ok) {
                delete data; // env destroyed or queue error: drop this delivery
                HILOG_ERROR(LOG_CORE, "Profiler callback deliver failed, env closed or queue error.");
            }
        };
        ret_ = HidebugNativeInterface::GetInstance().StartProfiler(type_, config_, nativeCallback);
        HILOG_INFO(LOG_CORE, "StartProfiler work end, ret: %{public}d.", static_cast<int32_t>(ret_));
    }

    bool Done(napi_env env, napi_status status, napi_value& ret) override
    {
        guard_.reset(); // success: slot-held closure owns the guard; failure: releases TSFN
        if (ret_ == HIDEBUG_RES_PROF_SUCCESS) {
            HILOG_INFO(LOG_CORE, "StartProfiler done, promise resolved.");
            ret = CreateUndefined(env);
            return true;
        }
        if (ret_ == HIDEBUG_RES_PROF_INVALID_ARG) {
            HILOG_ERROR(LOG_CORE, "StartProfiler done, reject with 401, SA ret: %{public}d.",
                static_cast<int32_t>(ret_));
            apiInvokeRecorder_.SetErrorCode(ErrorCode::PARAMETER_ERROR);
            ret = CreateErrorMessage(env, std::to_string(ErrorCode::PARAMETER_ERROR),
                "Parameter error. The value of Param[0] or Param[2] is invalid.");
            return false;
        }
        HILOG_ERROR(LOG_CORE, "StartProfiler done, reject with errCode: %{public}d.",
            static_cast<int32_t>(ret_));
        apiInvokeRecorder_.SetErrorCode(static_cast<int32_t>(ret_));
        ret = CreateErrorMessage(env, static_cast<int32_t>(ret_), GetProfilerErrorMessage(ret_));
        return false;
    }

private:
    ApiInvokeRecorder apiInvokeRecorder_;
    std::shared_ptr<TsfnGuard> guard_;
    int32_t type_ = 0;
    ProfilerConfig config_;
    HiDebug_ErrorCode ret_ = HIDEBUG_RES_PROF_SUCCESS;
};

class StopProfilerAsyncTask : public AsyncTask {
public:
    StopProfilerAsyncTask() : AsyncTask("stopProfilerAsync"),
        apiInvokeRecorder_("stopProfiler") {}

protected:
    void Work(napi_env env) override
    {
        HILOG_INFO(LOG_CORE, "StopProfiler work begin.");
        ret_ = HidebugNativeInterface::GetInstance().StopProfiler();
        HILOG_INFO(LOG_CORE, "StopProfiler work end, ret: %{public}d.", static_cast<int32_t>(ret_));
    }

    bool Done(napi_env env, napi_status status, napi_value& ret) override
    {
        if (ret_ == HIDEBUG_RES_PROF_SUCCESS) {
            HILOG_INFO(LOG_CORE, "StopProfiler done, promise resolved.");
            ret = CreateUndefined(env);
            return true;
        }
        HILOG_ERROR(LOG_CORE, "StopProfiler done, reject with errCode: %{public}d.",
            static_cast<int32_t>(ret_));
        apiInvokeRecorder_.SetErrorCode(static_cast<int32_t>(ret_));
        ret = CreateErrorMessage(env, static_cast<int32_t>(ret_), GetProfilerErrorMessage(ret_));
        return false;
    }

private:
    ApiInvokeRecorder apiInvokeRecorder_;
    HiDebug_ErrorCode ret_ = HIDEBUG_RES_PROF_SUCCESS;
};

napi_value StartProfiler(napi_env env, napi_callback_info info)
{
    return AsyncTask::GetPromise<StartProfilerAsyncTask>(env, info);
}

napi_value StopProfiler(napi_env env, napi_callback_info info)
{
    return AsyncTask::GetPromise<StopProfilerAsyncTask>(env, info);
}
} // namespace HiviewDFX
} // namespace OHOS
