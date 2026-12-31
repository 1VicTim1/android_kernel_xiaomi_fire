/* SPDX-License-Identifier: GPL-2.0 */
#ifndef __FIRE_CHARGER_H
#define __FIRE_CHARGER_H

struct fire_charger_state {
	bool online;
	bool typec_rp; /* confirmed 1.5 A or 3 A advertisement */
	unsigned int vbus_type;	/* REG0B VBUS_STAT: 1 SDP, 2 CDP, 3 DCP, ... */
	unsigned int chrg_stat;	/* 0 none, 1 pre, 2 fast, 3 done */
	unsigned int faults;
	int input_limit_ma; /* REG00 readback, zero when unavailable */
	int vbat_mv, vbus_mv, ichg_ma;
};

#if IS_ENABLED(CONFIG_FIRE_CHARGER)
int fire_charger_get(struct fire_charger_state *st);
#else
static inline int fire_charger_get(struct fire_charger_state *st)
{
	return -ENODEV;
}
#endif

#if IS_BUILTIN(CONFIG_FIRE_CHARGER)
void fire_charger_typec_current(bool high);
void fire_charger_attached(void);
#else
static inline void fire_charger_attached(void) { }
static inline void fire_charger_typec_current(bool high) { }
#endif

/* fire_gauge.c: MT6358 coulomb counter */
int fire_gauge_read(int *ma, int *car_01mah);
int fire_gauge_soc_load(void);
int fire_gauge_soc_save(int soc);

#endif
