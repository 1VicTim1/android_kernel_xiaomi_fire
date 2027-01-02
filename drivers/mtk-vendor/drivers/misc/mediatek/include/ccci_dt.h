/* SPDX-License-Identifier: GPL-2.0 */
#ifndef __MTK_CCCI_DT_H
#define __MTK_CCCI_DT_H

#include <linux/of.h>

/* Fire 6.6 uses hyphens, 4.19 uses underscores. Never override an
 * explicit property, including one that failed validation.
 */
static inline int ccci_dt_u32(const struct device_node *np, const char *name,
			      const char *legacy, u32 *value)
{
	if (!np)
		return -ENODEV;
	return of_property_read_u32(np, of_property_present(np, name) ? name : legacy,
				    value);
}

static inline int ccci_dt_generation(const struct device_node *np, u32 *value)
{
	return ccci_dt_u32(np, "mediatek,md-generation", "mediatek,md_generation", value);
}

static inline int ccci_dt_platform(const struct device_node *np, u32 *value)
{
	return ccci_dt_u32(np, "mediatek,ap-plat-info", "mediatek,ap_plat_info", value);
}

static inline int ccci_dt_hif(const struct device_node *np, u32 *value)
{
	return ccci_dt_u32(np, "mediatek,mdhif-type", "mediatek,mdhif_type", value);
}
#endif
