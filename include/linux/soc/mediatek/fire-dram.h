/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _SOC_MEDIATEK_FIRE_DRAM_H
#define _SOC_MEDIATEK_FIRE_DRAM_H

#include <linux/types.h>

#ifdef CONFIG_FIRE_ADAPTIVE_DRAM
void fire_dram_panel_idle(bool idle);
void fire_dram_fpsgo(bool boost);
void fire_dram_underflow(void);
#endif
#endif
