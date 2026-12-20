/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (c) 2019 MediaTek Inc.
 */

#define PFX "CAM_CAL"
#define pr_fmt(fmt) PFX "[%s] " fmt, __func__

#include "eeprom_utils.h"
#include <linux/ktime.h>

#define EEPROM_PROF 1

#if EEPROM_PROF
void EEPROM_PROFILE_INIT(struct timespec64 *ptv)
{
	ktime_get_real_ts64(ptv);
}

void EEPROM_PROFILE(struct timespec64 *ptv, char *tag)
{
	struct timespec64 tv;
	unsigned long  time_interval;

	ktime_get_real_ts64(&tv);
	time_interval =
	    (tv.tv_sec - ptv->tv_sec) * 1000000 + (tv.tv_nsec / 1000 - ptv->tv_nsec / 1000);

	pr_info("[%s]Profile = %lu us\n", tag, time_interval);
}

#else
void EEPROM_PROFILE_INIT(struct timespec64 *ptv) {}
void EEPROM_PROFILE(struct timespec64 *ptv, char *tag) {}
#endif

