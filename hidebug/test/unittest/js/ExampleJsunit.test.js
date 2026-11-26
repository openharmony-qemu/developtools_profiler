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
import hidebug from '@ohos.hidebug'
import deviceInfo from '@ohos.deviceInfo'
import fs from '@ohos.file.fs'
import process from '@ohos.process'
import featureAbility from '@ohos.ability.featureAbility'

import {describe, beforeAll, beforeEach, afterEach, afterAll, it, expect} from 'deccjsunit/index'

describe("HidebugJsTest", function () {
    beforeAll(function() {
        /*
         * @tc.setup: setup invoked before all testcases
         */
         console.info('HidebugJsTest beforeAll called')
    })

    afterAll(function() {
        /*
         * @tc.teardown: teardown invoked after all testcases
         */
         console.info('HidebugJsTest afterAll called')
    })

    beforeEach(function() {
        /*
         * @tc.setup: setup invoked before each testcases
         */
         console.info('HidebugJsTest beforeEach called')
    })

    afterEach(function() {
        /*
         * @tc.teardown: teardown invoked after each testcases
         */
         console.info('HidebugJsTest afterEach called')
    })

    async function msleep(time) {
        let promise = new Promise((resolve, reject) => {
            setTimeout(() => resolve("done!"), time)
        });
        let result = await promise;
    }

    function isEmulator() {
        return deviceInfo.productModel === "emulator";
    }

    /**
     * test
     *
     * @tc.name: HidebugJsTest_001
     * @tc.desc: 检测cpuProfiler采集的cpuprofiler数据是否含有js napi callframe信息
     * @tc.type: FUNC
     * @tc.require: issueI5NXHX
     */
    it('HidebugJsTest_001', 0, function () {
        console.info("---------------------------HidebugJsTest_001----------------------------------");
        try {
            let timestamp = Date.now();
            let filename = "cpuprofiler_" + timestamp.toString();
            hidebug.startProfiling(filename);
            for (let i = 0; i < 3; i++) {
                hidebug.getSharedDirty();
            }
            hidebug.stopProfiling();
            let path = "/proc/self/root/data/storage/el2/base/files/" + filename + ".json";
            let data = fs.readTextSync(path);
            if (data.includes("napi")) {
                expect(true).assertTrue();
            } else {
                expect(false).assertTrue();
            }
        } catch (err) {
            console.error('HidebugJsTest_001 has failed for ' + err);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_002
     * @tc.desc: startJsCpuProfiling/stopJsCpuProfiling的正常测试, startProfiling/stopProfiling的更新版本
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
     it('HidebugJsTest_002', 0, function () {
        console.info("---------------------------HidebugJsTest_002----------------------------------");
        try {
            let timestamp = Date.now();
            let filename = "cpuprofiler_" + timestamp.toString();
            hidebug.startJsCpuProfiling(filename);
            for (let i = 0; i < 3; i++) {
                hidebug.getSharedDirty();
            }
            hidebug.stopJsCpuProfiling();
            let path = "/proc/self/root/data/storage/el2/base/files/" + filename + ".json";
            let data = fs.readTextSync(path);
            if (data.includes("napi")) {
                expect(true).assertTrue();
            } else {
                expect(false).assertTrue();
            }
        } catch (err) {
            console.error('HidebugJsTest_002 has failed for ' + err);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_003
     * @tc.desc: startJsCpuProfiling/stopJsCpuProfiling的异常测试, startProfiling/stopProfiling的更新版本
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
     it('HidebugJsTest_003', 0, function () {
        console.info("---------------------------HidebugJsTest_003----------------------------------");
        try {
            hidebug.startJsCpuProfiling();
            for (let i = 0; i < 3; i++) {
                hidebug.getSharedDirty();
            }
            hidebug.stopJsCpuProfiling();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(error.code === "401").assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_004
     * @tc.desc: dumpJsHeapData的正常测试, dumpHeapData的更新版本
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
     it('HidebugJsTest_004', 0, function () {
        console.info("---------------------------HidebugJsTest_004----------------------------------");
        try {
            hidebug.dumpJsHeapData("heapData");
            expect(true).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
        }
    })

    /**
     * @tc.name: HidebugJsTest_005
     * @tc.desc: dumpJsHeapData的异常测试, dumpHeapData的更新版本
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
     it('HidebugJsTest_005', 0, function () {
        console.info("---------------------------HidebugJsTest_005----------------------------------");
        try {
            hidebug.dumpJsHeapData();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(error.code === "401").assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_006
     * @tc.desc: getServiceDump的正常测试
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
     it('HidebugJsTest_006', 0, function () {
        console.info("---------------------------HidebugJsTest_006----------------------------------");
        let context = featureAbility.getContext();
        context.getFilesDir().then((data) => {
            const path = data + "/serviceInfo1.txt";
            console.info("output path: " + path);
            let file = fs.openSync(path, fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE);
            const serviceId = 10;
            const args = new Array("allInfo");
            try {
              hidebug.getServiceDump(serviceId, file.fd, args);
              expect(true).assertTrue();
            } catch (error) {
              console.info(error.code);
              console.info(error.message);
            }
            fs.closeSync(file);
        })
    })

    /**
     * @tc.name: HidebugJsTest_007
     * @tc.desc: getServiceDump的异常测试，参数错误
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
     it('HidebugJsTest_007', 0, function () {
        console.info("---------------------------HidebugJsTest_007----------------------------------");
        let context = featureAbility.getContext();
        context.getFilesDir().then((data) => {
            const path = data + "/serviceInfo2.txt";
            console.info("output path: " + path);
            let file = fs.openSync(path, fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE);
            const serviceId = 10;
            const args = new Array("allInfo");
            try {
                hidebug.getServiceDump(serviceId);
            } catch (error) {
              console.info(error.code);
              console.info(error.message);
              expect(error.code === "401").assertTrue();
            }
            fs.closeSync(file);
        })
    })

    /**
     * @tc.name: HidebugJsTest_008
     * @tc.desc: getServiceDump的异常测试，查询system ability失败
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
     it('HidebugJsTest_008', 0, function () {
        console.info("---------------------------HidebugJsTest_008----------------------------------");
        let context = featureAbility.getContext();
        context.getFilesDir().then((data) => {
            const path = data + "/serviceInfo3.txt";
            console.info("output path: " + path);
            let file = fs.openSync(path, fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE);
            const serviceId = -10;
            const args = new Array("allInfo");
            try {
                hidebug.getServiceDump(serviceId, file.fd, args);
            } catch (error) {
              console.info(error.code);
              console.info(error.message);
              expect(error.code === "11400101").assertTrue();
            }
            fs.closeSync(file);
        })
    })

    /**
     * @tc.name: HidebugJsTest_009
     * @tc.desc: getAppNativeMemInfo的正常测试, getVss()/getPss()/getSharedDirty()/getPrivateDirty()的更新版本
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
        it('HidebugJsTest_009', 0, function () {
            console.info("---------------------------HidebugJsTest_009----------------------------------");
            try {
                let nativeMemInfo = hidebug.getAppNativeMemInfo();
                expect(nativeMemInfo.pss >= 0).assertTrue();
                expect(nativeMemInfo.vss >= 0).assertTrue();
                expect(nativeMemInfo.rss >= 0).assertTrue();
                expect(nativeMemInfo.sharedDirty >= 0).assertTrue();
                expect(nativeMemInfo.privateDirty >= 0).assertTrue();
                expect(nativeMemInfo.sharedClean >= 0).assertTrue();
                expect(nativeMemInfo.privateClean >= 0).assertTrue();
            } catch (error) {
                console.info(error.code);
                console.info(error.message);
                expect(false).assertTrue();
            }
        })

        /**
         * @tc.name:
         * @tc.desc: getAppNativeMemInfoAsync的正常测试, getVss()/getPss()/getSharedDirty()/getPrivateDirty()的更新版本
         * @tc.type: FUNC
         * @tc.require: issueI5VY8L
         */
        it('HidebugJsTest_getAppNativeMemInfoAsync', 0, async function () {
            console.info("---------------------------HidebugJsTest_getAppNativeMemInfoAsync----------------------------------");
            try {
                let nativeMemInfo = await hidebug.getAppNativeMemInfoAsync();
                expect(nativeMemInfo.pss >= 0).assertTrue();
                expect(nativeMemInfo.vss >= 0).assertTrue();
                expect(nativeMemInfo.rss >= 0).assertTrue();
                expect(nativeMemInfo.sharedDirty >= 0).assertTrue();
                expect(nativeMemInfo.privateDirty >= 0).assertTrue();
                expect(nativeMemInfo.sharedClean >= 0).assertTrue();
                expect(nativeMemInfo.privateClean >= 0).assertTrue();
            } catch (error) {
                console.info(error.code);
                console.info(error.message);
                expect(false).assertTrue();
            }
        })

        /**
         * @tc.name:
         * @tc.desc: getAppNativeMemInfoWithCache的异常参数测试, getVss()/getPss()/getSharedDirty()/getPrivateDirty()的更新版本
         * @tc.type: FUNC
         * @tc.require: issueI5VY8L
         */
        it('HidebugJsTest_getAppNativeMemInfoWithCache1', 0, async function () {
            console.info("---------------------------HidebugJsTest_getAppNativeMemInfoWithCache1----------------------------------");
            try {
                hidebug.getAppNativeMemInfoWithCache("TEST");
            } catch (error) {
                console.info(error.code);
                console.info(error.message);
                expect(error.code === "401").assertTrue();
            }
        })

        /**
         * @tc.name:
         * @tc.desc: getAppNativeMemInfoWithCache的异常参数测试, getVss()/getPss()/getSharedDirty()/getPrivateDirty()的更新版本
         * @tc.type: FUNC
         * @tc.require: issueI5VY8L
         */
        it('HidebugJsTest_getAppNativeMemInfoWithCache2', 0, async function () {
            console.info("---------------------------HidebugJsTest_getAppNativeMemInfoWithCache2----------------------------------");
            try {
                hidebug.getAppNativeMemInfoWithCache("", "");
            } catch (error) {
                console.info(error.code);
                console.info(error.message);
                expect(error.code === "401").assertTrue();
            }
        })

        function assertNativeMemInfoEqual(nativeMemInfoA, nativeMemInfoB) {
            expect(nativeMemInfoA.pss === nativeMemInfoB.pss).assertTrue();
            expect(nativeMemInfoA.vss === nativeMemInfoB.vss).assertTrue();
            expect(nativeMemInfoA.rss === nativeMemInfoB.rss).assertTrue();
            expect(nativeMemInfoA.sharedDirty === nativeMemInfoB.sharedDirty).assertTrue();
            expect(nativeMemInfoA.privateDirty === nativeMemInfoB.privateDirty).assertTrue();
            expect(nativeMemInfoA.sharedClean === nativeMemInfoB.sharedClean).assertTrue();
            expect(nativeMemInfoA.privateClean === nativeMemInfoB.privateClean).assertTrue();
        }

        /**
         * @tc.name:
         * @tc.desc: getAppNativeMemInfoWithCache的正常测试, getVss()/getPss()/getSharedDirty()/getPrivateDirty()的更新版本
         * @tc.type: FUNC
         * @tc.require: issueI5VY8L
         */
        it('HidebugJsTest_getAppNativeMemInfoWithCache3', 0, async function () {
            console.info("---------------------------HidebugJsTest_getAppNativeMemInfoWithCache3----------------------------------");
            try {
                let nativeMemInfo1 = hidebug.getAppNativeMemInfoWithCache(true);
                let nativeMemInfo2 = hidebug.getAppNativeMemInfoWithCache(false);
                let nativeMemInfo3 = hidebug.getAppNativeMemInfoWithCache();
                assertNativeMemInfoEqual(nativeMemInfo1, nativeMemInfo2);
                assertNativeMemInfoEqual(nativeMemInfo1, nativeMemInfo3);
            } catch (error) {
                console.info(error.code);
                console.info(error.message);
                expect(false).assertTrue();
            }
        })

        /**
         * @tc.name: HidebugJsTest_010
         * @tc.desc: getSystemMemInfo()的正常测试
         * @tc.type: FUNC
         * @tc.require: issueI5VY8L
         */
        it('HidebugJsTest_010', 0, function () {
            console.info("---------------------------HidebugJsTest_010----------------------------------");
            try {
                let systemMemInfo = hidebug.getSystemMemInfo();
                expect(systemMemInfo.totalMem >= 0).assertTrue();
                expect(systemMemInfo.freeMem >= 0).assertTrue();
                expect(systemMemInfo.availableMem >= 0).assertTrue();
            } catch (error) {
                console.info(error.code);
                console.info(error.message);
                expect(false).assertTrue();
            }
        })

    /**
     * @tc.name: HidebugJsTest_011
     * @tc.desc: getSystemCpuUsage的正常测试，查询system cpu usage
     * @tc.type: FUNC
     * @tc.require: issueI90Z36
     */
    it('HidebugJsTest_011', 0, function () {
        console.info("---------------------------HidebugJsTest_011----------------------------------");
        try {
            let sysCpuUsage = hidebug.getSystemCpuUsage();
            expect(sysCpuUsage >= 0 && sysCpuUsage <= 1).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_012
     * @tc.desc: getAppMemoryLimit正常测试
     * @tc.type: FUNC
     * @tc.require: issueI8ZX7S
     */
    it('HidebugJsTest_012', 0, function () {
        console.info("---------------------------HidebugJsTest_012----------------------------------");
        try {
            let temp = hidebug.getAppMemoryLimit();
            expect(temp.rssLimit >= BigInt(0)).assertTrue();
            expect(temp.vssLimit >= BigInt(0)).assertTrue();
            expect(temp.vmHeapLimit >= BigInt(0)).assertTrue();
            expect(temp.vmTotalHeapSize >= BigInt(0)).assertTrue();
        } catch (error) {
            expect().assertFail();
        }
    })

    /**
     * @tc.name: HidebugJsTest_013
     * @tc.desc: getAppVMMemoryInfo正常测试
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
    it('HidebugJsTest_013', 0, function () {
        console.info("---------------------------HidebugJsTest_013----------------------------------");
        try {
            let result = hidebug.getAppVMMemoryInfo();
            expect(result.allArraySize >= 0 && result.totalHeap >= 0 && result.heapUsed >= 0).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_014
     * @tc.desc: getAppThreadCpuUsage正常测试
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
    it('HidebugJsTest_014', 0, function () {
        console.info("---------------------------HidebugJsTest_014----------------------------------");
        try {
            let appThreadCpuUsage = hidebug.getAppThreadCpuUsage();
            expect(appThreadCpuUsage.length >= 0).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_015
     * @tc.desc: StartAppTraceCapture正常测试
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
    it('HidebugJsTest_015', 0, function () {
        console.info("---------------------------HidebugJsTest_015----------------------------------");
        try {
            let tags = [hidebug.tags.ABILITY_MANAGER];
            let flag = hidebug.TraceFlag.MAIN_THREAD;
            let limitSize = 1024 * 1024;
            let fileName = hidebug.startAppTraceCapture(tags, flag, limitSize);
            for (let i = 0; i < 3; i++) {
                hidebug.getSharedDirty();
            }
            hidebug.stopAppTraceCapture();
            expect(fileName.length > 0).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_016
     * @tc.desc: getVMRuntimeStats测试
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
    it('HidebugJsTest_016', 0, function () {
        console.info("---------------------------HidebugJsTest_016----------------------------------");
        try {
            let runtimeStats = hidebug.getVMRuntimeStats();
            expect(runtimeStats["ark.gc.gc-count"] >= 0).assertTrue();
            expect(runtimeStats["ark.gc.gc-time"] >= 0).assertTrue();
            expect(runtimeStats["ark.gc.gc-bytes-allocated"] >= 0).assertTrue();
            expect(runtimeStats["ark.gc.gc-bytes-freed"] >= 0).assertTrue();
            expect(runtimeStats["ark.gc.fullgc-longtime-count"] >= 0).assertTrue();
            expect(runtimeStats["others"] === undefined).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_017
     * @tc.desc: getVMRuntimeStat正常测试
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
    it('HidebugJsTest_017', 0, function () {
        console.info("---------------------------HidebugJsTest_017----------------------------------");
        try {
            let gcCount = hidebug.getVMRuntimeStat("ark.gc.gc-count");
            let gcTime = hidebug.getVMRuntimeStat("ark.gc.gc-time");
            let gcBytesAllocated = hidebug.getVMRuntimeStat("ark.gc.gc-bytes-allocated");
            let gcBytesFreed = hidebug.getVMRuntimeStat("ark.gc.gc-bytes-freed");
            let fullGcLongTimeCount = hidebug.getVMRuntimeStat("ark.gc.fullgc-longtime-count");
            expect(gcCount >= 0).assertTrue();
            expect(gcTime >= 0).assertTrue();
            expect(gcBytesAllocated >= 0).assertTrue();
            expect(gcBytesFreed >= 0).assertTrue();
            expect(fullGcLongTimeCount >= 0).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_018
     * @tc.desc: getVMRuntimeStat参数异常测试
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
    it('HidebugJsTest_018', 0, function () {
        console.info("---------------------------HidebugJsTest_018----------------------------------");
        try {
            hidebug.getVMRuntimeStat("others");
            expect(false).assertTrue();
        } catch (error) {
            expect(error.code === "401").assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_019
     * @tc.desc: setAppResourceLimit正常测试
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
    it('HidebugJsTest_019', 0, function () {
        console.info("---------------------------HidebugJsTest_019----------------------------------");
        try {
            let type = "js_heap";
            let value = 85;
            let enabledDebugLog = false;
            hidebug.setAppResourceLimit(type, value, enabledDebugLog);
            if (isEmulator()) {
                expect(false).assertTrue();
            }
        } catch (error) {
            console.info(error.code);
            if (isEmulator()) {
                expect(error.code === "804").assertTrue();
                expect(error.message === "The capability is not supported on the emulator at this time.").assertTrue();
            } else {
                expect(error.code === "401").assertTrue();
            }
        }
    })

    /**
     * @tc.name: HidebugJsTest_020
     * @tc.desc: StartAppTraceCapture错误传参测试
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
    it('HidebugJsTest_020', 0, function () {
        console.info("---------------------------HidebugJsTest_020----------------------------------");
        try {
            let tags = [hidebug.tags.ABILITY_MANAGER];
            let flag = 123;
            let limitSize = 1024 * 1024;
            let fileName = hidebug.startAppTraceCapture(tags, flag, limitSize);
            for (let i = 0; i < 3; i++) {
                hidebug.getSharedDirty();
            }
            hidebug.stopAppTraceCapture();
            expect().assertFail();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(error.code === "401").assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_021
     * @tc.desc: StartAppTraceCapture重复启动测试
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
    it('HidebugJsTest_021', 0, function () {
        console.info("---------------------------HidebugJsTest_021----------------------------------");
        let fileName = "";
        try {
            let tags = [hidebug.tags.ABILITY_MANAGER];
            let flag = hidebug.TraceFlag.MAIN_THREAD;
            let limitSize = 1024 * 1024;
            fileName = hidebug.startAppTraceCapture(tags, flag, limitSize);
            for (let i = 0; i < 3; i++) {
                hidebug.getSharedDirty();
            }
            fileName = hidebug.startAppTraceCapture(tags, flag, limitSize);
            hidebug.stopAppTraceCapture();
            expect().assertFail();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            if (fileName.length > 0) {
                hidebug.stopAppTraceCapture();
            }
            expect(error.code === "11400102").assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_022
     * @tc.desc: StartAppTraceCapture未启动直接关闭测试
     * @tc.type: FUNC
     * @tc.require: issueI5VY8L
     */
    it('HidebugJsTest_022', 0, function () {
        console.info("---------------------------HidebugJsTest_022----------------------------------");
        try {
            hidebug.stopAppTraceCapture();
            expect().assertFail();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(error.code === "11400105").assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_023
     * @tc.desc: getSharedDirty测试
     * @tc.type: FUNC
     */
    it('HidebugJsTest_023', 0, function () {
        console.info("---------------------------HidebugJsTest_023----------------------------------");
        try {
            let sharedDirty = hidebug.getSharedDirty();
            expect(sharedDirty >= 0).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_024
     * @tc.desc: getPrivateDirty测试
     * @tc.type: FUNC
     */
    it('HidebugJsTest_024', 0, function () {
        console.info("---------------------------HidebugJsTest_024----------------------------------");
        try {
            let privateDirty = hidebug.getPrivateDirty();
            expect(privateDirty >= 0).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_025
     * @tc.desc: getPss测试
     * @tc.type: FUNC
     */
    it('HidebugJsTest_025', 0, function () {
        console.info("---------------------------HidebugJsTest_025----------------------------------");
        try {
            let pss = hidebug.getPss();
            expect(pss >= 0).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_026
     * @tc.desc: getVss测试
     * @tc.type: FUNC
     */
    it('HidebugJsTest_026', 0, function () {
        console.info("---------------------------HidebugJsTest_026----------------------------------");
        try {
            let vss = hidebug.getVss();
            expect(vss >= 0).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_027
     * @tc.desc: getCpuUsage测试
     * @tc.type: FUNC
     */
    it('HidebugJsTest_027', 0, function () {
        console.info("---------------------------HidebugJsTest_027----------------------------------");
        try {
            let cpuUsage = hidebug.getCpuUsage();
            expect(cpuUsage >= 0).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_028
     * @tc.desc: getNativeHeapSize测试
     * @tc.type: FUNC
     */
    it('HidebugJsTest_028', 0, function () {
        console.info("---------------------------HidebugJsTest_028----------------------------------");
        try {
            let nativeHeapSize = hidebug.getNativeHeapSize();
            expect(nativeHeapSize >= 0).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_029
     * @tc.desc: getNativeHeapAllocatedSize测试
     * @tc.type: FUNC
     */
    it('HidebugJsTest_029', 0, function () {
        console.info("---------------------------HidebugJsTest_029----------------------------------");
        try {
            let nativeHeapAllocatedSize = hidebug.getNativeHeapAllocatedSize();
            expect(nativeHeapAllocatedSize >= 0).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_030
     * @tc.desc: getNativeHeapFreeSize测试
     * @tc.type: FUNC
     */
    it('HidebugJsTest_030', 0, function () {
        console.info("---------------------------HidebugJsTest_030----------------------------------");
        try {
            let nativeHeapFreeSize = hidebug.getNativeHeapFreeSize();
            expect(nativeHeapFreeSize >= 0).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_031
     * @tc.desc: startProfiling启动两次
     * @tc.type: FUNC
     */
    it('HidebugJsTest_031', 0, async function () {
        console.info("---------------------------HidebugJsTest_031----------------------------------");
        try {
            let timestamp1 = Date.now();
            let filename1 = "cpuprofiler_" + timestamp1.toString();
            hidebug.startProfiling(filename1);
            await msleep(1000);
            hidebug.stopProfiling();
            let path1 = "/proc/self/root/data/storage/el2/base/files/" + filename1 + ".json";
            expect(fs.accessSync(path1)).assertTrue();

            let timestamp2 = Date.now();
            let filename2 = "cpuprofiler_" + timestamp2.toString();
            hidebug.startProfiling(filename2);
            await msleep(1000);
            hidebug.stopProfiling();
            let path2 = "/proc/self/root/data/storage/el2/base/files/" + filename2 + ".json";
            expect(fs.accessSync(path2)).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_032
     * @tc.desc: startJsCpuProfiling启动两次
     * @tc.type: FUNC
     */
    it('HidebugJsTest_032', 0, async function () {
        console.info("---------------------------HidebugJsTest_032----------------------------------");
        try {
            let timestamp1 = Date.now();
            let filename1 = "cpuprofiler_" + timestamp1.toString();
            hidebug.startJsCpuProfiling(filename1);
            await msleep(1000);
            hidebug.stopJsCpuProfiling();
            let path1 = "/proc/self/root/data/storage/el2/base/files/" + filename1 + ".json";
            expect(fs.accessSync(path1)).assertTrue();

            let timestamp2 = Date.now();
            let filename2 = "cpuprofiler_" + timestamp2.toString();
            hidebug.startJsCpuProfiling(filename2);
            await msleep(1000);
            hidebug.stopJsCpuProfiling();
            let path2 = "/proc/self/root/data/storage/el2/base/files/" + filename2 + ".json";
            expect(fs.accessSync(path2)).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_033
     * @tc.desc: isDebugState,未连接调试状态下
     * @tc.type: FUNC
     * @tc.require: issueIAC8K0
     */
    it('HidebugJsTest_033', 0, function () {
        console.info("---------------------------HidebugJsTest_033----------------------------------");
        try {
            let result = hidebug.isDebugState();
            expect(result).assertFalse();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
        }
    })

    /**
     * @tc.name: HidebugJsTest_034
     * @tc.desc: getGraphicsMemory
     * @tc.type: FUNC
     */
    it('HidebugJsTest_034', 0, async function () {
        console.info("---------------------------HidebugJsTest_034----------------------------------");
        try {
            let graphicMemory = await hidebug.getGraphicsMemory();
            expect(graphicMemory >= 0).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_035
     * @tc.desc: getGraphicsMemorySync
     * @tc.type: FUNC
     */
    it('HidebugJsTest_035', 0, function () {
        console.info("---------------------------HidebugJsTest_035----------------------------------");
        try {
            let graphicMemory = hidebug.getGraphicsMemorySync();
            expect(graphicMemory >= 0).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_036
     * @tc.desc: testDumpJsRawHeapData1
     * @tc.type: FUNC
     */
    it('HidebugJsTest_036', 0, async function () {
        console.info("---------------------------HidebugJsTest_036----------------------------------");
        hidebug.dumpJsRawHeapData("TEST").then((path) => {
            expect(false).assertTrue();
        }).catch(error => {
            expect(error.code === "401").assertTrue();
        });
    })

    /**
     * @tc.name: HidebugJsTest_037
     * @tc.desc: setJsRawHeapTrimLevel
     * @tc.type: FUNC
     */
    it('HidebugJsTest_037', 0, function () {
        console.info("---------------------------HidebugJsTest_037----------------------------------");
        try {
            hidebug.setJsRawHeapTrimLevel(2);
            expect().assertFail();
        } catch (error) {
            console.info(error.code);
            expect(error.code === "401").assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_038
     * @tc.desc: setJsRawHeapTrimLevel
     * @tc.type: FUNC
     */
    it('HidebugJsTest_038', 0, function () {
        console.info("---------------------------HidebugJsTest_038----------------------------------");
        try {
            hidebug.setJsRawHeapTrimLevel("abc");
            expect().assertFail();
        } catch (error) {
            console.info(error.code);
            expect(error.code === "401").assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_039
     * @tc.desc: setJsRawHeapTrimLevel
     * @tc.type: FUNC
     */
    it('HidebugJsTest_039', 0, function () {
        console.info("---------------------------HidebugJsTest_039----------------------------------");
        try {
            hidebug.setJsRawHeapTrimLevel(1);
            expect(true).assertTrue();
        } catch (error) {
            console.info(error.code);
            expect(error.code === "401").assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_040
     * @tc.desc: setJsRawHeapTrimLevel
     * @tc.type: FUNC
     */
    it('HidebugJsTest_040', 0, function () {
        console.info("---------------------------HidebugJsTest_040----------------------------------");
        try {
            hidebug.setJsRawHeapTrimLevel(1, 2);
            expect().assertFail();
        } catch (error) {
            console.info(error.code);
            expect(error.code === "401").assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_041
     * @tc.desc: setJsRawHeapTrimLevel
     * @tc.type: FUNC
     */
    it('HidebugJsTest_041', 0, function () {
        console.info("---------------------------HidebugJsTest_041----------------------------------");
        try {
            hidebug.setJsRawHeapTrimLevel(hidebug.JsRawHeapTrimLevel.TRIM_LEVEL_1);
            expect(true).assertTrue();
        } catch (error) {
            console.info(error.code);
            expect(false).toBe(true);
        }
    })

    /**
     * @tc.name: HidebugJsTest_042
     * @tc.desc: setJsRawHeapTrimLevel
     * @tc.type: FUNC
     */
    it('HidebugJsTest_042', 0, function () {
        console.info("---------------------------HidebugJsTest_042----------------------------------");
        try {
            hidebug.setJsRawHeapTrimLevel(hidebug.JsRawHeapTrimLevel.TRIM_LEVEL_2);
            expect(true).assertTrue();
        } catch (error) {
            console.info(error.code);
            expect(false).toBe(true);
        }
    })

    /**
     * @tc.name: HidebugJsTest_043
     * @tc.desc: getAppVMObjectUsedSize
     * @tc.type: FUNC
     */
    it('HidebugJsTest_043', 0, function () {
        console.info("---------------------------HidebugJsTest_043----------------------------------");
        try {
            let ret = hidebug.getAppVMObjectUsedSize();
            console.info(`HidebugJsTest_043 getAppVMObjectUsedSize ret：: ${ret}`);
            expect(ret > 0).assertTrue();
        } catch (error) {
            console.error(error.code);
            console.error(error.message);
            expect().assertFail();
        }
    })

    /**
     * @tc.name: HidebugJsTest_044
     * @tc.desc: getGraphicsMemorySummary
     * @tc.type: FUNC
     */
    it('HidebugJsTest_044', 0, async function () {
        console.info("---------------------------HidebugJsTest_044----------------------------------");
        try {
            let ret = await hidebug.getGraphicsMemorySummary();
            expect(ret.gl >= 0 && ret.graph >= 0).assertTrue();
        } catch (error) {
            console.error(error.code);
            console.error(error.message);
            expect().assertFail();
        }
    })

    /**
     * @tc.name: HidebugJsTest_045
     * @tc.desc: setProcDumpInSharedOOM
     * @tc.type: FUNC
     */
    it('HidebugJsTest_045', 0, async function () {
        console.info("---------------------------HidebugJsTest_045----------------------------------");
        try {
            hidebug.setProcDumpInSharedOOM(true);
            expect(true).assertTrue();
        } catch (error) {
            console.error(error.code);
            console.error(error.message);
            expect(false).toBe(true);
        }
    })

    /**
     * @tc.name: HidebugJsTest_046
     * @tc.desc: setProcDumpInSharedOOM
     * @tc.type: FUNC
     */
    it('HidebugJsTest_046', 0, async function () {
        console.info("---------------------------HidebugJsTest_046----------------------------------");
        try {
            hidebug.setProcDumpInSharedOOM(false);
            expect(true).assertTrue();
        } catch (error) {
            console.error(error.code);
            console.error(error.message);
            expect(false).toBe(true);
        }
    })

    /**
     * @tc.name: HidebugJsTest_047
     * @tc.desc: setProcDumpInSharedOOM
     * @tc.type: FUNC
     */
    it('HidebugJsTest_047', 0, async function () {
        console.info("---------------------------HidebugJsTest_047----------------------------------");
        try {
            hidebug.setProcDumpInSharedOOM();
            expect(true).assertFalse();
        } catch (error) {
            console.error(error.code);
            console.error(error.message);
            expect(true).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_048
     * @tc.desc: setProcDumpInSharedOOM
     * @tc.type: FUNC
     */
    it('HidebugJsTest_048', 0, async function () {
        console.info("---------------------------HidebugJsTest_048----------------------------------");
        try {
            hidebug.setProcDumpInSharedOOM(1);
            expect(true).assertFalse();
        } catch (error) {
            console.error(error.code);
            console.error(error.message);
            expect(true).assertTrue();
        }
    })
    /**
     * @tc.name: HidebugJsTest_049
     * @tc.desc: getRssInfo()的正常测试
     * @tc.type: FUNC
     */
    it('HidebugJsTest_049', 0, function () {
        console.info("---------------------------HidebugJsTest_049----------------------------------");
        try {
            let rssInfo = hidebug.getRssInfo();
            expect(rssInfo.rss >= 0).assertTrue();
            expect(rssInfo.swapRss >= 0).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_050
     * @tc.desc: test requestTrace invalid parameter
     * @tc.type: FUNC
     */
    it('HidebugJsTest_050', 0, async function () {
        console.info("---------------------------HidebugJsTest_050----------------------------------");
        try {
            hidebug.requestTrace({
                identifier: "trace_name",
            }).then((filePath) => {
                expect(filePath).assertEqual("");
            }).catch((err) => {
                expect(err.code).assertEqual("401");
            })

            hidebug.requestTrace({
                identifier: null,
                bufferSizeKb: 1024,
                durationMs: 2000,
                reserved: 0,
            }).then((filePath) => {
                expect(filePath).assertEqual("");
            }).catch((err) => {
                expect(err.code).assertEqual("401");
            })

            hidebug.requestTrace({
                identifier: undefined,
                bufferSizeKb: 1024,
                durationMs: 2000,
                reserved: 0,
            }).then((filePath) => {
                expect(filePath).assertEqual("");
            }).catch((err) => {
                expect(err.code).assertEqual("401");
            })
            await msleep(1000);
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(error.code).assertEqual("401");
        }
    })

    /**
     * @tc.name: HidebugJsTest_051
     * @tc.desc: test requestTrace
     * @tc.type: FUNC
     */
    it('HidebugJsTest_051', 0, async function () {
        console.info("---------------------------HidebugJsTest_051----------------------------------");
        try {
            hidebug.requestTrace({
                identifier: "trace1",
                bufferSizeKb: 1024,
                durationMs: 2000,
                reserved: 0,
            }).then((filePath) => {
                console.info("output path: " + filePath);
                expect(fs.accessSync(filePath)).assertTrue();
            }).catch((err) => {
                expect(err.code).assertEqual("11400104");
            })
            await msleep(5000);
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(error.code).assertEqual("401");
        }
    })

    /**
     * @tc.name: HidebugJsTest_052
     * @tc.desc: dumpJsRawHeapData normal test, test with 3 bool parameters
     * @tc.type: FUNC
     */
    it('HidebugJsTest_052', 0, async function () {
        console.info("---------------------------HidebugJsTest_052----------------------------------");
        try {
            await hidebug.dumpJsRawHeapData(true, true, true).then((filePath) => {
                console.info("dumpJsRawHeapData success, filePath: " + filePath);
                expect(filePath.length > 0).assertTrue();
            }).catch((err) => {
                const validErrorCodes = ["401", "11400106", "11400107", "11400108", "11400109",
                                         "11400110", "11400111", "11400112", "11400113"];
                console.info("dumpJsRawHeapData failed: " + err.code + ", " + err.message);
                expect(validErrorCodes.includes(err.code)).assertTrue("Unexpected error code: " + err.code);
            })
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_053
     * @tc.desc: getAppThreadCpuUsage 返回数组元素结构验证, 包含 threadName(string)/threadId(>0)/cpuUsage(>=0) 字段
     * @tc.type: FUNC
     */
    it('HidebugJsTest_053', 0, function () {
        console.info("---------------------------HidebugJsTest_053----------------------------------");
        try {
            let appThreadCpuUsage = hidebug.getAppThreadCpuUsage();
            expect(appThreadCpuUsage.length > 0).assertTrue();
            for (let i = 0; i < appThreadCpuUsage.length; i++) {
                let item = appThreadCpuUsage[i];
                expect(typeof item.threadName === 'string').assertTrue();
                expect(item.threadId > 0).assertTrue();
                expect(item.cpuUsage >= 0).assertTrue();
            }
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_054
     * @tc.desc: getAppThreadCpuUsage 返回数组中至少存在一个 threadName 为非空字符串的线程(主线程名)
     * @tc.type: FUNC
     */
    it('HidebugJsTest_054', 0, function () {
        console.info("---------------------------HidebugJsTest_054----------------------------------");
        try {
            let appThreadCpuUsage = hidebug.getAppThreadCpuUsage();
            expect(appThreadCpuUsage.length > 0).assertTrue();
            let hasNamedThread = false;
            for (let i = 0; i < appThreadCpuUsage.length; i++) {
                if (appThreadCpuUsage[i].threadName.length > 0) {
                    hasNamedThread = true;
                    break;
                }
            }
            expect(hasNamedThread).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_055
     * @tc.desc: getAppRunningUniqueId 同进程多次调用结果一致
     * @tc.type: FUNC
     */
    it('HidebugJsTest_055', 0, function () {
        console.info("---------------------------HidebugJsTest_055----------------------------------");
        try {
            let appRunningUniqueIdFirst = hidebug.getAppRunningUniqueId();
            let appRunningUniqueIdSecond = hidebug.getAppRunningUniqueId();
            console.info("first: " + appRunningUniqueIdFirst + ", second: " + appRunningUniqueIdSecond);
            expect(appRunningUniqueIdFirst === appRunningUniqueIdSecond).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_056
     * @tc.desc: getAppRunningUniqueId 返回非空字符串
     * @tc.type: FUNC
     */
    it('HidebugJsTest_056', 0, function () {
        console.info("---------------------------HidebugJsTest_056----------------------------------");
        try {
            let appRunningUniqueId = hidebug.getAppRunningUniqueId();
            console.info("getAppRunningUniqueId length: " + appRunningUniqueId.length);
            expect(appRunningUniqueId.length > 0).assertTrue();
        } catch (error) {
            console.info(error.code);
            console.info(error.message);
            expect(false).assertTrue();
        }
    })

    /**
     * @tc.name: HidebugJsTest_057
     * @tc.desc: getAppSharedHeapObjectUsedSize
     * @tc.type: FUNC
     */
    it('HidebugJsTest_057', 0, function () {
        console.info("---------------------------HidebugJsTest_057----------------------------------");
        try {
            let ret = hidebug.getAppSharedHeapObjectUsedSize();
            console.info(`HidebugJsTest_057 getAppSharedHeapObjectUsedSize ret：: ${ret}`);
            expect(ret >= 0).assertTrue();
        } catch (error) {
            console.error(error.code);
            console.error(error.message);
            expect().assertFail();
        }
    })
})

describe('HidebugProfilerJsTest', function () {
    const INVALID_PARAM = '401'
    const INVALID_MAX_DURATION = 11400411
    const INVALID_FILTER_SIZE = 11400412
    const INVALID_STACK_DEPTH = 11400413
    const INVALID_STATISTICS_INTERVAL = 11400414
    const INVALID_SAMPLE_INTERVAL = 11400415
    const INVALID_NESTING_DEPTH = 11400431
    const INVALID_ASYNC_STACK_DEPTH = 11400432
    const validCallback = () => {}

    async function expectRejectCode(fn, expectedCode) {
        try {
            await fn()
            expect(false).assertTrue()
        } catch (e) {
            expect(typeof e.code).assertEqual(typeof expectedCode)
            expect(e.code).assertEqual(expectedCode)
        }
    }

    beforeAll(function () {
        console.info('HidebugProfilerJsTest beforeAll called')
    })

    afterAll(async function () {
        console.info('HidebugProfilerJsTest afterAll called')
        // ensure no profiler session leaks across the suite
        try {
            await hidebug.stopProfiler()
        } catch (e) {
            console.info('afterAll stopProfiler: ' + e.code)
        }
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0100
     * @tc.name    StartProfilerWithNoArgs
     * @tc.desc    startProfiler with no arguments rejects 401.
     */
    it('StartProfilerWithNoArgs', 0, async function (done) {
        await expectRejectCode(() => hidebug.startProfiler(), INVALID_PARAM)
        done()
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0101
     * @tc.name    StartProfilerWithInvalidType
     * @tc.desc    startProfiler with non-number type rejects 401.
     */
    it('StartProfilerWithInvalidType', 0, async function (done) {
        await expectRejectCode(() => hidebug.startProfiler('native', validCallback), INVALID_PARAM)
        done()
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0102
     * @tc.name    StartProfilerWithInvalidCallback
     * @tc.desc    startProfiler with non-function callback rejects 401.
     */
    it('StartProfilerWithInvalidCallback', 0, async function (done) {
        await expectRejectCode(() => hidebug.startProfiler(hidebug.ProfilerResourceType.NATIVE,
            'callback'), INVALID_PARAM)
        done()
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0103
     * @tc.name    StartProfilerWithNonObjectConfig
     * @tc.desc    startProfiler with non-object third parameter rejects 401.
     */
    it('StartProfilerWithNonObjectConfig', 0, async function (done) {
        await expectRejectCode(() => hidebug.startProfiler(hidebug.ProfilerResourceType.NATIVE,
            validCallback, 123), INVALID_PARAM)
        done()
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0104
     * @tc.name    StartProfilerWithInvalidFieldType
     * @tc.desc    startProfiler with string-typed maxStackDepth rejects 401.
     */
    it('StartProfilerWithInvalidFieldType', 0, async function (done) {
        await expectRejectCode(() => hidebug.startProfiler(hidebug.ProfilerResourceType.NATIVE,
            validCallback, { maxStackDepth: '30' }), INVALID_PARAM)
        done()
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0105
     * @tc.name    StartProfilerWithInvalidDiscardType
     * @tc.desc    startProfiler with string-typed discardDestroyed rejects 401.
     */
    it('StartProfilerWithInvalidDiscardType', 0, async function (done) {
        await expectRejectCode(() => hidebug.startProfiler(hidebug.ProfilerResourceType.NATIVE,
            validCallback, { discardDestroyed: 'true' }), INVALID_PARAM)
        done()
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0110
     * @tc.name    StartProfilerWithZeroDuration
     * @tc.desc    maxDurationSec=0 rejects 11400411 (local range check).
     */
    it('StartProfilerWithZeroDuration', 0, async function (done) {
        await expectRejectCode(() => hidebug.startProfiler(hidebug.ProfilerResourceType.NATIVE,
            validCallback, { maxDurationSec: 0 }), INVALID_MAX_DURATION)
        done()
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0111
     * @tc.name    StartProfilerWithTooLargeDuration
     * @tc.desc    maxDurationSec=3601 rejects 11400411.
     */
    it('StartProfilerWithTooLargeDuration', 0, async function (done) {
        await expectRejectCode(() => hidebug.startProfiler(hidebug.ProfilerResourceType.NATIVE,
            validCallback, { maxDurationSec: 3601 }), INVALID_MAX_DURATION)
        done()
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0112
     * @tc.name    StartProfilerWithZeroFilterSize
     * @tc.desc    filterSize=0 rejects 11400412.
     */
    it('StartProfilerWithZeroFilterSize', 0, async function (done) {
        await expectRejectCode(() => hidebug.startProfiler(hidebug.ProfilerResourceType.NATIVE,
            validCallback, { filterSize: 0 }), INVALID_FILTER_SIZE)
        done()
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0113
     * @tc.name    StartProfilerWithZeroStackDepth
     * @tc.desc    maxStackDepth=0 rejects 11400413.
     */
    it('StartProfilerWithZeroStackDepth', 0, async function (done) {
        await expectRejectCode(() => hidebug.startProfiler(hidebug.ProfilerResourceType.NATIVE,
            validCallback, { maxStackDepth: 0 }), INVALID_STACK_DEPTH)
        done()
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0114
     * @tc.name    StartProfilerWithTooLargeStackDepth
     * @tc.desc    maxStackDepth=31 rejects 11400413.
     */
    it('StartProfilerWithTooLargeStackDepth', 0, async function (done) {
        await expectRejectCode(() => hidebug.startProfiler(hidebug.ProfilerResourceType.NATIVE,
            validCallback, { maxStackDepth: 31 }), INVALID_STACK_DEPTH)
        done()
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0115
     * @tc.name    StartProfilerWithZeroStatisticsInterval
     * @tc.desc    statisticsIntervalSec=0 rejects 11400414.
     */
    it('StartProfilerWithZeroStatisticsInterval', 0, async function (done) {
        await expectRejectCode(() => hidebug.startProfiler(hidebug.ProfilerResourceType.NATIVE,
            validCallback, { statisticsIntervalSec: 0 }), INVALID_STATISTICS_INTERVAL)
        done()
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0116
     * @tc.name    StartProfilerWithTooSmallSampleInterval
     * @tc.desc    sampleIntervalBytes=383 rejects 11400415.
     */
    it('StartProfilerWithTooSmallSampleInterval', 0, async function (done) {
        await expectRejectCode(() => hidebug.startProfiler(hidebug.ProfilerResourceType.NATIVE,
            validCallback, { sampleIntervalBytes: 383 }), INVALID_SAMPLE_INTERVAL)
        done()
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0117
     * @tc.name    StartProfilerWithTooLargeNestingDepth
     * @tc.desc    maxAsyncNestingDepth=17 rejects 11400431.
     */
    it('StartProfilerWithTooLargeNestingDepth', 0, async function (done) {
        await expectRejectCode(() => hidebug.startProfiler(hidebug.ProfilerResourceType.NATIVE,
            validCallback, { maxAsyncNestingDepth: 17 }), INVALID_NESTING_DEPTH)
        done()
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0118
     * @tc.name    StartProfilerWithTooLargeAsyncTaskStackDepth
     * @tc.desc    maxAsyncTaskStackDepth=257 rejects 11400432.
     */
    it('StartProfilerWithTooLargeAsyncTaskStackDepth', 0, async function (done) {
        await expectRejectCode(() => hidebug.startProfiler(hidebug.ProfilerResourceType.NATIVE,
            validCallback, { maxAsyncTaskStackDepth: 257 }), INVALID_ASYNC_STACK_DEPTH)
        done()
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0120
     * @tc.name    ProfilerResourceTypeEnumValues
     * @tc.desc    enum values match JS API definition (0-7).
     */
    it('ProfilerResourceTypeEnumValues', 0, function () {
        expect(hidebug.ProfilerResourceType.FD).assertEqual(0)
        expect(hidebug.ProfilerResourceType.THREAD).assertEqual(1)
        expect(hidebug.ProfilerResourceType.NATIVE).assertEqual(2)
        expect(hidebug.ProfilerResourceType.GPU).assertEqual(3)
        expect(hidebug.ProfilerResourceType.GLOBAL_HANDLE).assertEqual(4)
        expect(hidebug.ProfilerResourceType.DMA).assertEqual(5)
        expect(hidebug.ProfilerResourceType.ASHMEM).assertEqual(6)
        expect(hidebug.ProfilerResourceType.COMPOSITE_HEAP).assertEqual(7)
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0130
     * @tc.name    StopProfilerWithoutStart
     * @tc.desc    stopProfiler without a running session rejects 11400422 (device/SA dependent).
     */
    it('StopProfilerWithoutStart', 0, async function (done) {
        try {
            await hidebug.stopProfiler()
            expect(true).assertFalse()
        } catch (e) {
            console.info(`StopProfilerWithoutStart code: ${e.code}`)
            const accepted = [11400422, 11400430]
            expect(typeof e.code).assertEqual('number')
            expect(accepted.includes(e.code)).assertTrue()
        }
        done()
    })

    /**
     * @tc.number  SUB_HiDebug_Profiler_JS_0131
     * @tc.name    StartProfilerZeroNestingAccepted
     * @tc.desc    maxAsyncNestingDepth=0 passes local validation (device/SA dependent start result).
     */
    it('StartProfilerZeroNestingAccepted', 0, async function (done) {
        try {
            await hidebug.startProfiler(hidebug.ProfilerResourceType.NATIVE, validCallback,
                { maxAsyncNestingDepth: 0, maxDurationSec: 1 })
            await hidebug.stopProfiler()
        } catch (e) {
            // 401 or 11400431 here would mean local range check wrongly rejects 0
            expect(e.code === INVALID_PARAM || e.code === INVALID_NESTING_DEPTH).assertFalse()
        }
        done()
    })
})
