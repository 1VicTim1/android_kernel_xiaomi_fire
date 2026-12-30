// SPDX-License-Identifier: Apache-2.0
#include <vendor/mediatek/hardware/mtkpower/1.2/IMtkPerf.h>
#include <cerrno>

using vendor::mediatek::hardware::mtkpower::V1_2::IMtkPerf;

// The platform client must remain usable before the vendor service starts.
extern "C" int perf_lock_acq(int handle, int duration, int* resources, int count) {
    if (!resources || count <= 0 || count > 600 || count % 2 || duration < 0) return -EINVAL;
    auto perf = IMtkPerf::tryGetService();
    if (!perf) return -ENODEV;
    android::hardware::hidl_vec<int32_t> list;
    list.setToExternal(resources, count);
    return perf->perfLockAcquire(handle, duration, list, 0).withDefault(-EIO);
}

extern "C" int perf_lock_rel(int handle) {
    auto perf = IMtkPerf::tryGetService();
    if (!perf) return -ENODEV;
    return perf->perfLockReleaseSync(handle, 0).withDefault(-EIO);
}

extern "C" int perf_lock_rel_async(int handle) {
    auto perf = IMtkPerf::tryGetService();
    if (!perf) return -ENODEV;
    return perf->perfLockRelease(handle, 0).isOk() ? 0 : -EIO;
}

extern "C" int perf_cus_lock_hint(int hint, int duration) {
    if (duration < 0) return -EINVAL;
    auto perf = IMtkPerf::tryGetService();
    if (!perf) return -ENODEV;
    return perf->perfCusLockHint(hint, duration).withDefault(-EIO);
}
