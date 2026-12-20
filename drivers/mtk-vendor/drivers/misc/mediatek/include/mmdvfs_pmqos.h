#ifndef _MMDVFS_PMQOS_H
#define _MMDVFS_PMQOS_H
#include <linux/pm_qos.h>
#define mmdvfs_pm_qos_request pm_qos_request
#define MMDVFS_PM_QOS_SUB_SYS_CAMERA 0
static inline void mmdvfs_pm_qos_add_request(struct pm_qos_request *req, int cls, s32 val) { }
static inline void mmdvfs_pm_qos_update_request(struct pm_qos_request *req, s32 val) { }
static inline void mmdvfs_pm_qos_remove_request(struct pm_qos_request *req) { }
static inline int mmdvfs_qos_get_freq_steps(u32 pm_qos_class, u64 *freq_steps, u32 *step_size) { if (step_size) *step_size = 0; return 0; }
static inline int mmdvfs_qos_force_step(int step) { return 0; }
#endif
#define PM_QOS_CAM_FREQ 0
static inline u64 mmdvfs_qos_get_freq(u32 pm_qos_class) { return 0; }
#define PM_QOS_MM_MEMORY_BANDWIDTH 0
