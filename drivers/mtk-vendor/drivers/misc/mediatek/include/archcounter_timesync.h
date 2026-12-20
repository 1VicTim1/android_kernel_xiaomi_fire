#ifndef _ARCHCOUNTER_TIMESYNC_H
#define _ARCHCOUNTER_TIMESYNC_H
#include <linux/ktime.h>
static inline u64 archcounter_timesync_to_monotonic(u64 arch_cnt) { return ktime_get_ns(); }
#endif
static inline u64 archcounter_timesync_to_boot(u64 arch_cnt) { return ktime_get_boottime_ns(); }
