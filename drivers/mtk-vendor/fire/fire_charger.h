/* SPDX-License-Identifier: GPL-2.0 */
#ifndef __FIRE_CHARGER_H
#define __FIRE_CHARGER_H

struct fire_charger_state {
	bool online;
	bool pd, hvdcp;
	int contract_mv, contract_ma;
	int charge_limit_ma;
	bool typec_rp; /* confirmed 1.5 A or 3 A advertisement */
	unsigned int vbus_type;	/* REG0B VBUS_STAT: 1 SDP, 2 CDP, 3 DCP, ... */
	unsigned int chrg_stat;	/* 0 none, 1 pre, 2 fast, 3 done */
	unsigned int faults;
	int input_limit_ma; /* REG00 readback, zero when unavailable */
	int vbat_mv, vbus_mv, ichg_ma;
	int taper_mv; /* filtered VBAT for current limits only */
	bool near_full;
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
void fire_charger_pd_changed(void);
void fire_charger_temp(int dc, bool valid);
#else
static inline void fire_charger_attached(void) { }
static inline void fire_charger_temp(int dc, bool valid) { }
static inline void fire_charger_typec_current(bool high) { }
#endif

struct fire_pd;
struct i2c_client;
#if IS_BUILTIN(CONFIG_TYPEC_TCPCI) && IS_BUILTIN(CONFIG_FIRE_CHARGER)
int fire_pd_start(struct i2c_client *client, struct fire_pd **result);
void fire_pd_stop(struct fire_pd *pd);
void fire_pd_read(struct fire_charger_state *st);
void fire_pd_check_unplug(void);
#else
static inline void fire_pd_check_unplug(void) { }
static inline void fire_pd_read(struct fire_charger_state *st) { }
#endif

/* fire_gauge.c: MT6358 coulomb counter */
int fire_gauge_read(int *ma, int *car_01mah);
int fire_gauge_soc_load(void);
int fire_gauge_soc_save(int soc);

#endif
