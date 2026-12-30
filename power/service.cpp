/*
 * Copyright (C) 2022 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "vendor.mediatek.hardware.mtkpower@1.2-service.fire"

#include <android-base/logging.h>
#include <hidl/HidlTransportSupport.h>

#include "FirePower.h"
#include "MtkPerf.h"
#include "MtkPower.h"

using android::OK;
using android::sp;
using android::status_t;
using android::hardware::configureRpcThreadpool;
using android::hardware::joinRpcThreadpool;

using vendor::mediatek::hardware::mtkpower::V1_2::IMtkPerf;
using vendor::mediatek::hardware::mtkpower::V1_2::IMtkPower;

using vendor::mediatek::hardware::mtkpower::implementation::MtkPerf;
using vendor::mediatek::hardware::mtkpower::implementation::MtkPower;

int main() {
    configureRpcThreadpool(1, true /*callerWillJoin*/);
    const int result = libpowerhal_Init(1);
    LOG(INFO) << "Fire MTKPower backend init=" << result;
    if (result < 0) return 1;

    sp<IMtkPower> mtkPower = new MtkPower();
    sp<IMtkPerf> mtkPerf = new MtkPerf();

    if (mtkPower->registerAsService() != android::OK) {
        LOG(ERROR) << "Can't register MtkPower HAL service";
        return 1;
    }

    if (mtkPerf->registerAsService() != android::OK) {
        LOG(ERROR) << "Can't register MtkPerf HAL service";
        return 1;
    }

    joinRpcThreadpool();

    return 0;  // should never get here
}
