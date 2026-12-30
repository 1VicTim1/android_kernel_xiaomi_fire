// SPDX-License-Identifier: Apache-2.0
#include "MtkPerf.h"
#include "FirePower.h"

#include <hwbinder/IPCThreadState.h>
#include <cerrno>
#include <climits>
#include <vector>

namespace vendor::mediatek::hardware::mtkpower::implementation {

Return<int32_t> MtkPerf::perfLockAcquire(int32_t handle, uint32_t duration,
                                        const hidl_vec<int32_t>& list, int32_t reserved) {
    // Match the OS2 service's limit of 300 resource/value pairs.
    if (!list.size() || list.size() > 600 || list.size() % 2 || duration > INT_MAX)
        return -EINVAL;
    // These controls belong to Lineage libperfmgr on Fire.
    for (size_t i = 0; i < list.size(); i += 2) {
        if (list[i] == 0x01408300 || list[i] == 0x01408100 || list[i] == 0x00c0c100)
            return -EOPNOTSUPP;
    }
    std::vector<int> args(list.begin(), list.end());
    return libpowerhal_LockAcq(args.data(), handle, args.size(),
                               ::android::hardware::IPCThreadState::self()->getCallingPid(),
                               reserved, duration);
}

Return<void> MtkPerf::perfLockRelease(int32_t handle, int32_t) {
    libpowerhal_LockRel(handle);
    return Void();
}

Return<int32_t> MtkPerf::perfLockReleaseSync(int32_t handle, int32_t) {
    return libpowerhal_LockRel(handle);
}

Return<int32_t> MtkPerf::perfCusLockHint(int32_t hint, uint32_t duration) {
    if (duration > INT_MAX) return -EINVAL;
    return libpowerhal_CusLockHint(hint, duration,
                                   ::android::hardware::IPCThreadState::self()->getCallingPid());
}

} // namespace vendor::mediatek::hardware::mtkpower::implementation
