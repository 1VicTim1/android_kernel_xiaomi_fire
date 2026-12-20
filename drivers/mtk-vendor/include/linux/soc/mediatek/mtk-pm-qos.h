#ifndef _MTK_PM_QOS_H
#define _MTK_PM_QOS_H
#include <linux/pm_qos.h>
#define mtk_pm_qos_request pm_qos_request
#define MTK_PM_QOS_MEMORY_BANDWIDTH 0
#define MTK_PM_QOS_DEFAULT_VALUE PM_QOS_DEFAULT_VALUE
static inline void mtk_pm_qos_add_request(struct pm_qos_request *req, int cls, s32 val) { }
static inline void mtk_pm_qos_update_request(struct pm_qos_request *req, s32 val) { }
static inline void mtk_pm_qos_remove_request(struct pm_qos_request *req) { }
#endif
