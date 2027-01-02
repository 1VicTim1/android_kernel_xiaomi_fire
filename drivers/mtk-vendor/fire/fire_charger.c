// SPDX-License-Identifier: GPL-2.0
/*
 * Xiaomi fire: SYV690 charger (BQ25890 register compatible)
 *
 * Select a budget from USB BC1.2, Type-C, fixed PD or SYV690 HVDCP.
 * Monitor VBUS, battery temperature and DPM before raising current.
 */

#include <linux/bitfield.h>
#include <linux/delay.h>
#include <linux/gpio.h>
#include <linux/i2c.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/power_supply.h>
#include <linux/pm_wakeup.h>
#include <linux/suspend.h>
#include <linux/regmap.h>
#include <linux/usb/musb.h>
#include <linux/workqueue.h>

#include "fire_charger.h"
#include "fire_charge_policy.h"

#define REG00			0x00	/* EN_HIZ, EN_ILIM, IINLIM */
#define  REG00_IINLIM		GENMASK(5, 0)	/* 100 mA + 50 mA */
#define REG02			0x02
#define  REG02_CONV_START	BIT(7)
#define  REG02_CONV_RATE	BIT(6)	/* continuous ADC, 1 s */
#define  REG02_HVDCP_EN		BIT(3)
#define  REG02_MAXC_EN		BIT(2)
#define  REG02_FORCE_DPDM	BIT(1)
#define REG03			0x03
#define  REG03_CHG_CONFIG	BIT(4)
#define REG04			0x04
#define  REG04_ICHG		GENMASK(6, 0)	/* 64 mA */
#define REG06			0x06
#define  REG06_VREG		GENMASK(7, 2)	/* 3840 mV + 16 mV */
#define REG07			0x07
#define  REG07_WATCHDOG		GENMASK(5, 4)
#define REG0B			0x0b
#define  REG0B_VBUS_STAT	GENMASK(7, 5)
#define  REG0B_CHRG_STAT	GENMASK(4, 3)
#define  REG0B_PG_STAT		BIT(2)
#define REG0C			0x0c	/* faults */
#define REG0D			0x0d
#define REG0E			0x0e
#define  REG0E_BATV		GENMASK(6, 0)	/* 2304 mV + 20 mV */
#define REG11			0x11
#define  REG11_VBUS_GD		BIT(7)
#define  REG11_VBUSV		GENMASK(6, 0)	/* 2600 mV + 100 mV */
#define REG12			0x12
#define  REG12_ICHGR		GENMASK(6, 0)	/* 50 mA */
#define REG13			0x13	/* VDPM_STAT, IDPM_STAT, IDPM_LIM */
#define REG14			0x14
#define  REG14_PN		GENMASK(5, 3)

#define FIRE_CHG_POLL		(5 * HZ)

static const struct regmap_config fire_chg_regmap = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = REG14,
};

static DEFINE_MUTEX(fire_chg_lock);

static struct {
	struct regmap *map;
	int usb_ma, usb_ichg, ac_ma, ac_ichg;
	bool ac_valid, routed, hv_tried, hv_active, paused;
	unsigned long hv_after, hv_until, temp_until, ramp_after;
	unsigned long vbat_after;
	int taper_mv;
	unsigned int low_samples;
	bool near_full;
	enum fire_zone zone;
	int temp_dc;
	struct delayed_work work;
	struct fire_charger_state st;
	struct wakeup_source *ws;
	unsigned long next_dump;
	unsigned long unplug_after;
	bool unplug_pending;
	unsigned int retries;
	atomic_t irq_pending, new_attach;
	bool bc12_available;
	unsigned int bc12_left;
	int bc12_status;
	unsigned int cb1, cb2;
	unsigned long bc12_after;
	bool ready;
	bool high_rp;
	struct delayed_work rp_expiry;
	unsigned long rp_until;
} fire_chg;

int fire_charger_get(struct fire_charger_state *st)
{
	guard(mutex)(&fire_chg_lock);
	if (!fire_chg.ready)
		return -ENODEV;
	*st = fire_chg.st;
	return 0;
}

static void fire_chg_notify(const char *name)
{
	struct power_supply *psy = power_supply_get_by_name(name);

	if (psy) {
		power_supply_changed(psy);
		power_supply_put(psy);
	}
}

/* Drop the Type-C vote even if the controller stops reporting. */
static void fire_rp_expire(struct work_struct *work)
{
	unsigned long now;

	guard(mutex)(&fire_chg_lock);
	now = jiffies;
	if (!fire_chg.high_rp)
		return;
	if (time_before(now, fire_chg.rp_until)) {
		mod_delayed_work(system_wq, &fire_chg.rp_expiry,
				 fire_chg.rp_until - now);
		return;
	}
	fire_chg.high_rp = false;
	mod_delayed_work(system_wq, &fire_chg.work, 0);
}

#if IS_BUILTIN(CONFIG_FIRE_CHARGER)
void fire_charger_pd_changed(void)
{
	guard(mutex)(&fire_chg_lock);
	if (fire_chg.ready)
		mod_delayed_work(system_wq, &fire_chg.work, 0);
}

void fire_charger_temp(int dc, bool valid)
{
	guard(mutex)(&fire_chg_lock);
	fire_chg.temp_dc = valid ? dc : -1000;
	fire_chg.zone = fire_zone_next(fire_chg.zone, dc, valid);
	fire_chg.temp_until = jiffies + 20 * HZ;
	if (fire_chg.ready)
		mod_delayed_work(system_wq, &fire_chg.work, 0);
}

/* CC can see a cable change between two SYV690 VBUS samples. */
void fire_charger_attached(void)
{
	guard(mutex)(&fire_chg_lock);
	atomic_set(&fire_chg.new_attach, 1);
	if (fire_chg.ready)
		mod_delayed_work(system_wq, &fire_chg.work, 0);
}

void fire_charger_typec_current(bool high)
{
	guard(mutex)(&fire_chg_lock);
	fire_chg.rp_until = jiffies + msecs_to_jiffies(90);
	if (high == fire_chg.high_rp)
		return;
	fire_chg.high_rp = high;
	if (fire_chg.ready && high)
		mod_delayed_work(system_wq, &fire_chg.rp_expiry, msecs_to_jiffies(90));
	if (fire_chg.ready)
		mod_delayed_work(system_wq, &fire_chg.work, 0);
}
#endif

static int fire_set_input_limit(int ma, int *limit_ma)
{
	unsigned int reg, old, target;
	int ret;

	ret = regmap_read(fire_chg.map, REG00, &reg);
	if (ret)
		return ret;
	old = FIELD_GET(REG00_IINLIM, reg);
	target = (clamp(ma, 100, 2000) - 100) / 50;
	if (target != old) {
		ret = regmap_update_bits(fire_chg.map, REG00, REG00_IINLIM,
					 FIELD_PREP(REG00_IINLIM, target));
		if (ret)
			return ret;
		ret = regmap_read(fire_chg.map, REG00, &reg);
		if (ret)
			return ret;
		if (FIELD_GET(REG00_IINLIM, reg) > target)
			return -EIO;
	}
	if (limit_ma)
		*limit_ma = 100 + 50 * FIELD_GET(REG00_IINLIM, reg);
	return 0;
}

/* Only the PN 1 SYV690 sequence is supported. SC89890H needs other writes. */
static int fire_bc12_init(struct device *dev)
{
	int a = of_get_named_gpio(dev->of_node, "usb_switch_cb1_gpio", 0);
	int b = of_get_named_gpio(dev->of_node, "usb_switch_cb2_gpio", 0);
	int ret;

	if (a == -EPROBE_DEFER || b == -EPROBE_DEFER)
		return -EPROBE_DEFER;
	if (a < 0 || b < 0 || a == b)
		return -EINVAL;
	ret = devm_gpio_request_one(dev, a, GPIOF_OUT_INIT_LOW, "fire-cb1");
	if (ret)
		return ret;
	ret = devm_gpio_request_one(dev, b, GPIOF_OUT_INIT_LOW, "fire-cb2");
	if (ret)
		return ret;
	if (gpiod_cansleep(gpio_to_desc(a)) || gpiod_cansleep(gpio_to_desc(b)))
		return -EINVAL;
	fire_chg.cb1 = a;
	fire_chg.cb2 = b;
	fire_chg.bc12_available = true;
	return 0;
}

static bool fire_5v_input(const struct fire_charger_state *st)
{
	return st->online && !st->faults && st->vbus_mv >= 4500 && st->vbus_mv <= 5500;
}

static bool fire_bc12_candidate(const struct fire_charger_state *st)
{
	return fire_5v_input(st) && !st->pd && !st->typec_rp &&
	       (st->vbus_type == 0 || st->vbus_type == 5 || st->vbus_type == 6);
}

/* One bounded BC1.2 pass, always return both lines to the application processor. */
static int fire_bc12_detect(void)
{
	unsigned int reg;
	int ret;

	ret = mt6768_musb_route_bc12(fire_chg.cb1, fire_chg.cb2);
	if (ret)
		return ret;

	usleep_range(1000, 2000);
	ret = regmap_update_bits(fire_chg.map, REG02,
				 REG02_HVDCP_EN | REG02_MAXC_EN | REG02_FORCE_DPDM,
				 REG02_FORCE_DPDM);
	if (!ret) {
		usleep_range(10000, 12000);
		ret = regmap_read_poll_timeout(fire_chg.map, REG02, reg,
					       !(reg & REG02_FORCE_DPDM), 10000, 300000);
	}
	/* FORCE_DPDM clearing can precede VBUS_STAT. Keep the switch on
	 * the charger until classification settles, as on Fire 4.19.
	 */
	if (!ret) {
		ret = regmap_read_poll_timeout(fire_chg.map, REG0B, reg,
				!(reg & REG0B_PG_STAT) ||
				(FIELD_GET(REG0B_VBUS_STAT, reg) >= 1 &&
				 FIELD_GET(REG0B_VBUS_STAT, reg) <= 4),
				20000, 500000);
		if (!ret && !(reg & REG0B_PG_STAT))
			ret = -ENOLINK;
	}
	gpio_set_value(fire_chg.cb1, 0);
	gpio_set_value(fire_chg.cb2, 0);
	return ret;
}

/* Only the worker and the quiesced shutdown path own the USB switch. */
static int fire_hv_release(bool reset)
{
	unsigned int reg;
	int ret;

	if (!fire_chg.routed)
		return 0;
	ret = regmap_update_bits(fire_chg.map, REG02,
				 REG02_HVDCP_EN | REG02_MAXC_EN | REG02_FORCE_DPDM,
				 reset ? REG02_FORCE_DPDM : 0);
	if (!ret && reset)
		ret = regmap_read_poll_timeout(fire_chg.map, REG02, reg,
					       !(reg & REG02_FORCE_DPDM), 10000, 300000);
	gpio_set_value(fire_chg.cb1, 0);
	gpio_set_value(fire_chg.cb2, 0);
	fire_chg.routed = false;
	fire_chg.hv_active = false;
	pr_info("fire-charger: HVDCP release reset=%d ret=%d\n", reset, ret);
	return ret;
}

static int fire_hv_update(struct fire_charger_state *st, bool fast, bool attach)
{
	int ret;

	if (attach || !st->online) {
		fire_chg.hv_tried = false;
		fire_chg.hv_after = jiffies + 3 * HZ;
	}
	if (fire_chg.routed) {
		/* Do not pulse DPDM on a replacement cable or a PD contract. */
		if (attach || !st->online || st->pd || st->typec_rp ||
		    st->vbus_type == 1 || st->vbus_type == 2)
			return fire_hv_release(false);
		if (!fast || st->vbus_mv > 9900 || st->vbus_mv < 4400)
			return fire_hv_release(true);
		if (st->vbus_type == 4 && fire_9v(st)) {
			if (!fire_chg.hv_active)
				pr_info("fire-charger: HVDCP confirmed at %d mV\n", st->vbus_mv);
			fire_chg.hv_active = true;
			st->hvdcp = true;
			return 0;
		}
		if (fire_chg.hv_active || time_after_eq(jiffies, fire_chg.hv_until))
			return fire_hv_release(true);
		return 0;
	}
	if (!fire_chg.bc12_available || !fire_chg.ac_valid || !fast ||
	    fire_chg.hv_tried || !fire_hv_candidate(st) ||
	    time_before(jiffies, fire_chg.hv_after))
		return 0;

	ret = mt6768_musb_route_bc12(fire_chg.cb1, fire_chg.cb2);
	if (ret)
		return 0;
	fire_chg.routed = true;
	fire_chg.hv_tried = true;
	fire_chg.hv_until = jiffies + 5 * HZ;
	usleep_range(1000, 2000);
	ret = fire_set_input_limit(500, NULL);
	if (!ret)
		ret = regmap_update_bits(fire_chg.map, REG02,
					 REG02_HVDCP_EN | REG02_MAXC_EN | REG02_FORCE_DPDM,
					 REG02_HVDCP_EN | REG02_FORCE_DPDM);
	if (ret)
		fire_hv_release(false);
	pr_info("fire-charger: HVDCP start ret=%d\n", ret);
	return ret;
}

static int fire_apply_budget(struct fire_charger_state *st, bool pg,
			     enum fire_zone zone, bool attach, int dpm)
{
	bool fast = fire_fast_ok(st, zone, pg);
	bool blocked = zone == FIRE_NO_TEMP || zone == FIRE_COLD || zone == FIRE_HOT ||
		       (st->online && st->vbus_mv > 9900);
	bool elevated, waiting, step;
	unsigned int reg;
	int input, charge, ret;

	/* A confirmed adapter can be used again after cooling or taper. Never rearm
	 * a failed negotiation, a fault or a voltage collapse this way.
	 */
	if (!attach && fire_chg.hv_active && st->online && pg &&
	    !st->faults && !st->pd && !st->typec_rp && st->vbus_type == 4 &&
	    fire_9v(st) && (zone == FIRE_WARM || zone == FIRE_HOT || st->near_full)) {
		ret = fire_hv_release(true);
		if (ret)
			return ret;
		fire_chg.hv_tried = false;
		fire_chg.hv_after = jiffies + 3 * HZ;
	}
	ret = fire_hv_update(st, fast, attach);
	if (ret)
		return ret;
	waiting = fire_chg.routed && !fire_chg.hv_active;
	elevated = st->hvdcp || (st->pd && st->contract_mv == 9000 && fire_9v(st));
	input = fire_input_ma(st, pg, fast, waiting, fire_chg.usb_ma, fire_chg.ac_ma);
	input = min(input, fire_taper_ma(st->taper_mv, 4260, 2000));
	step = time_after_eq(jiffies, fire_chg.ramp_after) || attach;
	input = fire_ramp_ma(input, attach ? 500 : fire_chg.st.input_limit_ma, dpm, step);
	if (step)
		fire_chg.ramp_after = jiffies + HZ;
	if (input < 100)
		blocked = true;
	charge = fast && input >= 1500 ? fire_chg.ac_ichg : fire_chg.usb_ichg;
	charge = min(charge, fire_taper_ma(st->taper_mv, 4200, 2300));
	if (zone != FIRE_NORMAL || waiting || st->faults || st->near_full ||
	    st->vbat_mv >= FIRE_FAST_STOP_MV)
		charge = min(charge, 500);
	if (blocked) {
		ret = regmap_update_bits(fire_chg.map, REG03, REG03_CHG_CONFIG, 0);
		if (ret)
			return ret;
		fire_chg.paused = true;
		input = 100;
	}

	/* VINDPM, 2.6 V + 100 mV/step. Stock uses 0x34 at 9 V. */
	if (fire_chg.ac_valid) {
		ret = regmap_update_bits(fire_chg.map, REG0D, 0xff,
					 BIT(7) | (elevated ? 0x34 : 0x14));
		if (ret)
			return ret;
	}
	ret = fire_set_input_limit(input, &st->input_limit_ma);
	if (ret)
		return ret;
	ret = regmap_update_bits(fire_chg.map, REG04, REG04_ICHG,
				 FIELD_PREP(REG04_ICHG, charge / 64));
	if (ret)
		return ret;
	ret = regmap_read(fire_chg.map, REG04, &reg);
	if (ret)
		return ret;
	st->charge_limit_ma = 64 * FIELD_GET(REG04_ICHG, reg);
	if (st->charge_limit_ma > charge)
		return -EIO;
	if (blocked) {
		st->chrg_stat = 0;
	} else if (fire_chg.paused && !st->faults) {
		ret = regmap_update_bits(fire_chg.map, REG03, REG03_CHG_CONFIG,
					 REG03_CHG_CONFIG);
		if (ret)
			return ret;
		fire_chg.paused = false;
	}
	return 0;
}

static void fire_fallback(void)
{
	if (!regmap_update_bits(fire_chg.map, REG03, REG03_CHG_CONFIG, 0))
		fire_chg.paused = true;
	else
		pr_warn_ratelimited("fire-charger: cannot pause charging\n");
	fire_hv_release(false);
	if (fire_set_input_limit(100, NULL))
		pr_warn_ratelimited("fire-charger: cannot lower IINLIM\n");
	if (regmap_update_bits(fire_chg.map, REG04, REG04_ICHG, 500 / 64))
		pr_warn_ratelimited("fire-charger: input fallback failed\n");
}

/* Retain adapter samples across cable changes for a later ADB read. */
static struct fire_sample {
	u64 sec;
	int mv, ma, limit, ichg, vbat, temp, dpm;
	int pd_mv, pd_ma;
	u8 type, faults;
	bool hv, pd;
} history[40];
static unsigned int hist_head, hist_count;
static u64 hist_next;

static ssize_t charge_history_show(struct device *dev, struct device_attribute *attr,
				   char *buf)
{
	unsigned int i;
	int n;

	guard(mutex)(&fire_chg_lock);
	n = sysfs_emit(buf, "boot_s type pd_mv pd_ma hv vbus_mv iinlim_ma ichg_set_ma ichg_adc_ma vbat_mv temp_dc reg13 fault\n");
	for (i = 0; i < hist_count; i++) {
		const struct fire_sample *h = &history[(hist_head + ARRAY_SIZE(history) -
						       hist_count + i) % ARRAY_SIZE(history)];

		n += sysfs_emit_at(buf, n, "%llu %u %d %d %d %d %d %d %d %d %d %d %u\n",
				   h->sec, h->type, h->pd ? h->pd_mv : 0, h->pd ? h->pd_ma : 0,
				   h->hv, h->mv, h->limit, h->ichg, h->ma, h->vbat,
				   h->temp, h->dpm, h->faults);
	}
	return n;
}
static DEVICE_ATTR_RO(charge_history);

static void fire_record(const struct fire_charger_state *st, bool change,
			int temp, int dpm)
{
	u64 now = ktime_get_boottime_seconds();

	if (!change && (!st->online || now < hist_next))
		return;
	history[hist_head] = (struct fire_sample) {
		.sec = now, .type = st->vbus_type, .pd = st->pd, .hv = st->hvdcp,
		.pd_mv = st->contract_mv, .pd_ma = st->contract_ma,
		.mv = st->vbus_mv, .ma = st->ichg_ma, .limit = st->input_limit_ma,
		.ichg = st->charge_limit_ma, .vbat = st->vbat_mv,
		.temp = temp, .dpm = dpm, .faults = st->faults,
	};
	hist_head = (hist_head + 1) % ARRAY_SIZE(history);
	if (hist_count < ARRAY_SIZE(history))
		hist_count++;
	hist_next = now + 10;
}

/* REG0E converts once a second in 20 mV steps. IRQs and PD events can
 * repeat the same conversion. Count at most one recovery sample per
 * second and never clear a high reading on a contract change.
 */
static void fire_track_vbat(struct fire_charger_state *st, bool pg)
{
	int mv = st->vbat_mv;
	bool low = pg && !st->faults && st->chrg_stat != 3 &&
		   mv >= 3200 && mv <= FIRE_FAST_RESUME_MV;

	if (!st->online) {
		fire_chg.taper_mv = 0;
		fire_chg.low_samples = 0;
		fire_chg.near_full = false;
		return;
	}
	if (mv >= FIRE_FAST_STOP_MV)
		fire_chg.near_full = true;
	if (!low)
		fire_chg.low_samples = 0;
	if (mv > fire_chg.taper_mv || mv >= FIRE_FAST_STOP_MV) {
		fire_chg.taper_mv = min(mv, FIRE_FAST_STOP_MV);
		fire_chg.vbat_after = jiffies + HZ;
	} else if (time_after_eq(jiffies, fire_chg.vbat_after)) {
		fire_chg.vbat_after = jiffies + HZ;
		if (fire_chg.near_full && low) {
			fire_chg.low_samples++;
			if (fire_chg.low_samples >= 3)
				fire_chg.near_full = false;
		}
		if (!fire_chg.near_full)
			fire_chg.taper_mv = max(mv, fire_chg.taper_mv - 10);
	}
	st->near_full = fire_chg.near_full;
	st->taper_mv = fire_chg.taper_mv;
}

static void fire_chg_update(void)
{
	struct fire_charger_state st = {};
	unsigned int r0b, r0c, r0e, r11, r12, r13;
	int temp, dpm;
	bool cable, usb_changed, changed, power_good, attach;
	enum fire_zone zone;

	if (regmap_read(fire_chg.map, REG0B, &r0b) ||
	    regmap_read(fire_chg.map, REG11, &r11)) {
		fire_chg.unplug_pending = false;
		goto unreadable;
	}

	st.vbus_type = FIELD_GET(REG0B_VBUS_STAT, r0b);
	st.online = st.vbus_type != 7 &&
		    ((r0b & REG0B_PG_STAT) || (r11 & REG11_VBUS_GD));
	st.vbus_mv = st.online ? 2600 + 100 * FIELD_GET(REG11_VBUSV, r11) : 0;
	power_good = (r0b & REG0B_PG_STAT) && (r11 & REG11_VBUS_GD);
	if (st.online || st.vbus_type == 7) {
		fire_chg.unplug_pending = false;
	} else if (!fire_chg.unplug_pending) {
		fire_chg.unplug_pending = true;
		fire_chg.unplug_after = jiffies + HZ;
	} else if (time_after_eq(jiffies, fire_chg.unplug_after)) {
		mt6768_musb_check_unplug();
		fire_pd_check_unplug();
	}
	/* A failed ADC read must not hide a valid unplug or keep fire-usb
	 * awake. Publish an empty snapshot only with confirmed absent VBUS.
	 */
	if (regmap_read(fire_chg.map, REG0C, &r0c) ||
	    regmap_read(fire_chg.map, REG0E, &r0e) ||
	    regmap_read(fire_chg.map, REG12, &r12)) {
		if (st.online)
			goto unreadable;
		fire_track_vbat(&st, false);
		fire_fallback();
		dpm = -1;
		temp = -1000;
		zone = FIRE_NO_TEMP;
		cable = !fire_chg.ready || fire_chg.st.online;
		attach = cable;
		goto publish;
	}
	dpm = regmap_read(fire_chg.map, REG13, &r13) ? -1 : (int)r13;
	st.chrg_stat = FIELD_GET(REG0B_CHRG_STAT, r0b);
	st.faults = r0c;
	st.vbat_mv = 2304 + 20 * FIELD_GET(REG0E_BATV, r0e);
	st.ichg_ma = 50 * FIELD_GET(REG12_ICHGR, r12);
	fire_track_vbat(&st, power_good);

	mutex_lock(&fire_chg_lock);
	if (!st.online || time_after_eq(jiffies, fire_chg.rp_until))
		fire_chg.high_rp = false;
	st.typec_rp = fire_chg.high_rp;
	zone = time_before(jiffies, fire_chg.temp_until) ? fire_chg.zone : FIRE_NO_TEMP;
	temp = zone == FIRE_NO_TEMP ? -1000 : fire_chg.temp_dc;
	attach = atomic_xchg(&fire_chg.new_attach, 0);
	mutex_unlock(&fire_chg_lock);
	if (st.online)
		fire_pd_read(&st);

	/* Only the worker writes the snapshot. */
	cable = !fire_chg.ready || st.online != fire_chg.st.online;
	attach |= cable || (st.contract_mv && !fire_chg.st.contract_mv) ||
		  (!st.contract_mv && fire_chg.st.contract_mv);
	if (fire_apply_budget(&st, power_good, zone, attach, dpm)) {
		pr_warn_ratelimited("fire-charger: cannot verify limits, reverting\n");
		fire_fallback();
		st.input_limit_ma = 0;
		st.hvdcp = false;
	}
publish:
	usb_changed = cable || st.pd != fire_chg.st.pd ||
		      st.hvdcp != fire_chg.st.hvdcp ||
		      st.contract_mv != fire_chg.st.contract_mv ||
		      fire_9v(&st) != fire_9v(&fire_chg.st) ||
		      st.typec_rp != fire_chg.st.typec_rp ||
		      st.vbus_type != fire_chg.st.vbus_type ||
		      st.input_limit_ma != fire_chg.st.input_limit_ma;
	changed = usb_changed || st.charge_limit_ma != fire_chg.st.charge_limit_ma ||
		  st.chrg_stat != fire_chg.st.chrg_stat ||
		  st.faults != fire_chg.st.faults;
	if (changed || time_after(jiffies, fire_chg.next_dump)) {
		u8 regs[REG14 + 1];

		pr_info("fire-charger: online %d type %u stat %u vbus %d mV ichg %d mA iinlim %d mA fault %#x\n",
			st.online, st.vbus_type, st.chrg_stat, st.vbus_mv,
			st.ichg_ma, st.input_limit_ma, st.faults);
		pr_info("fire-charger: PD=%d contract=%dmV/%dmA HVDCP=%d zone=%d temp_dc=%d charge_limit=%dmA reg0b=%#x reg11=%#x dpm=%d\n",
			st.pd, st.contract_mv, st.contract_ma, st.hvdcp, zone,
			temp, st.charge_limit_ma, r0b, r11, dpm);
		if (!regmap_bulk_read(fire_chg.map, 0, regs, sizeof(regs)))
			pr_debug("fire-charger: regs %*ph\n", (int)sizeof(regs), regs);
		fire_chg.next_dump = jiffies + 60 * HZ;
	}
	mutex_lock(&fire_chg_lock);
	if (attach) {
		fire_chg.bc12_left = 2;
		fire_chg.bc12_status = 0;
		fire_chg.bc12_after = jiffies;
	}
	if (cable && st.online)
		__pm_stay_awake(fire_chg.ws);
	fire_record(&st, changed, temp, dpm);
	fire_chg.st = st;
	if (!fire_chg.ready && fire_chg.high_rp)
		mod_delayed_work(system_wq, &fire_chg.rp_expiry, msecs_to_jiffies(90));
	fire_chg.ready = true;
	mutex_unlock(&fire_chg_lock);

	/* VBUS can precede a valid charge state. Never poll fast indefinitely. */
	if (cable)
		fire_chg.retries = 4;
	if (!st.online || st.chrg_stat || st.faults)
		fire_chg.retries = 0;

	if (cable)
		pr_info("fire-pm: USB online=%d boottime_ms=%lld notify start\n",
			st.online, ktime_to_ms(ktime_get_boottime()));
	if (usb_changed)
		fire_chg_notify("usb");
	if (changed)
		fire_chg_notify("battery");
	if (cable)
		pr_info("fire-pm: USB online=%d notify complete\n", st.online);

	/*
	 * power_supply_changed() takes its own wake reference before
	 * queuing the uevent. Keep ours until both consumers have it.
	 */
	if (!st.online)
		__pm_relax(fire_chg.ws);

	/* Run at the first valid sample. A live gadget owns D+/D-.
	 * Missing PG or an unprobed MUSB does not consume an attempt.
	 */
	if (!fire_chg.routed && fire_chg.bc12_available && fire_chg.bc12_left && st.online) {
		int ret;

		if (st.pd || st.typec_rp || (st.vbus_type >= 1 && st.vbus_type <= 4)) {
			fire_chg.bc12_left = 0;
			return;
		}
		if (!power_good || !fire_bc12_candidate(&st)) {
			pr_debug("fire-charger: BC1.2 waiting REG0B=%#x REG11=%#x faults=%#x\n",
				 r0b, r11, r0c);
			return;
		}
		if (time_before(jiffies, fire_chg.bc12_after)) {
			fire_chg.retries = 1;
			return;
		}
		ret = fire_bc12_detect();
		if (ret == fire_chg.bc12_status &&
		    (ret == -EISCONN || ret == -EAGAIN || ret == -EBUSY))
			return;
		fire_chg.bc12_status = ret;
		if (ret != -EBUSY && ret != -EAGAIN && ret != -EISCONN) {
			fire_chg.bc12_left--;
			fire_chg.retries = 1;
		}
		fire_chg.bc12_after = jiffies + 2 * HZ;
		pr_info_ratelimited("fire-charger: BC1.2 type=%u ret=%d left=%u REG0B=%#x REG11=%#x\n",
				    st.vbus_type, ret, fire_chg.bc12_left, r0b, r11);
	}
	return;

unreadable:
	fire_chg.low_samples = 0;
	fire_fallback();
	mutex_lock(&fire_chg_lock);
	fire_chg.st.input_limit_ma = 0;
	fire_chg.st.hvdcp = false;
	fire_chg.st.chrg_stat = 0;
	mutex_unlock(&fire_chg_lock);
	fire_chg_notify("usb");
	fire_chg_notify("battery");
}

static void fire_chg_work(struct work_struct *work)
{
	unsigned long delay = FIRE_CHG_POLL;

	fire_chg_update();
	/* One more sample if the interrupt preceded VBUS_GOOD. */
	if (atomic_xchg(&fire_chg.irq_pending, 0) && !fire_chg.st.online)
		fire_chg.retries = 1;
	if (fire_chg.retries) {
		fire_chg.retries--;
		delay = msecs_to_jiffies(250);
	}
	if (fire_chg.routed && !fire_chg.hv_active)
		delay = msecs_to_jiffies(100);
	else if (fire_chg.st.online)
		delay = min(delay, HZ * 1UL);
	schedule_delayed_work(&fire_chg.work, delay);
}

static irqreturn_t fire_chg_irq(int irq, void *data)
{
	atomic_set(&fire_chg.irq_pending, 1);
	mod_delayed_work(system_wq, &fire_chg.work, 0);
	return IRQ_HANDLED;
}

/* The stock overlay has a GPIO specifier, not a Linux GPIO number. */
static int fire_chg_request_irq(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	int irq = client->irq;
	int gpio, ret;

	if (!irq) {
		gpio = of_get_named_gpio(dev->of_node, "syv690,intr_gpio", 0);
		if (gpio < 0)
			return gpio;
		ret = devm_gpio_request_one(dev, gpio, GPIOF_IN, "fire-charger");
		if (ret)
			return ret;
		irq = gpio_to_irq(gpio);
		if (irq < 0)
			return irq;
	}

	return devm_request_irq(dev, irq, fire_chg_irq, IRQF_TRIGGER_FALLING,
				"fire-charger", client);
}

/*
 * After any wakeup (a cable being plugged in wakes us through the PMIC)
 * look at the charger right away, and stay up long enough to do so.
 */
static int fire_chg_pm_notify(struct notifier_block *nb, unsigned long ev,
			      void *unused)
{
	if (ev == PM_SUSPEND_PREPARE)
		pr_info_ratelimited("fire-pm: suspend prepare boottime_ms=%lld\n",
				    ktime_to_ms(ktime_get_boottime()));
	if (ev == PM_POST_SUSPEND) {
		pr_info_ratelimited("fire-pm: post suspend boottime_ms=%lld wake_irq=%u\n",
				    ktime_to_ms(ktime_get_boottime()), pm_wakeup_irq());
		/* A timed wake must not expire the plugged-in wake hold. */
		mutex_lock(&fire_chg_lock);
		if (!fire_chg.st.online)
			__pm_wakeup_event(fire_chg.ws, 3000);
		mutex_unlock(&fire_chg_lock);
		mod_delayed_work(system_wq, &fire_chg.work, 0);
	}
	return NOTIFY_OK;
}

static struct notifier_block fire_chg_pm_nb = {
	.notifier_call = fire_chg_pm_notify,
};

static u32 fire_chg_u32(struct device *dev, const char *prop, u32 def)
{
	u32 v;

	return of_property_read_u32(dev->of_node, prop, &v) ? def : v;
}

static void fire_ac_limits(struct device *dev, u32 ilim, u32 ichg, u32 pn)
{
	struct device_node *np __free(device_node) =
		of_find_compatible_node(NULL, NULL, "mediatek,charger");
	u32 ac, input, max_uv;

	fire_chg.usb_ma = min(ilim, 1500U);
	fire_chg.usb_ichg = ichg;
	fire_chg.ac_ma = fire_chg.usb_ma;
	fire_chg.ac_ichg = ichg;
	if (pn != 1 || !np ||
	    of_property_read_u32(np, "ac_charger_current", &ac) ||
	    of_property_read_u32(np, "ac_charger_input_current", &input) ||
	    of_property_read_u32(np, "max_charger_voltage", &max_uv) ||
	    max_uv != 10000000 || input < 500000 || ac < 500000)
		return;
	fire_chg.ac_ma = min(input / 1000, 2000U);
	fire_chg.ac_ichg = min3(ac / 1000, 2300U,
		fire_chg_u32(dev, "silergy,syv690,safety-max-charge-current", ichg));
	fire_chg.ac_valid = true;
	dev_info(dev, "AC limits input=%dmA charge=%dmA\n",
		 fire_chg.ac_ma, fire_chg.ac_ichg);
}

static int fire_chg_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	unsigned int pn;
	u32 ilim, ichg, vreg;
	int ret;

	fire_chg.map = devm_regmap_init_i2c(client, &fire_chg_regmap);
	if (IS_ERR(fire_chg.map))
		return PTR_ERR(fire_chg.map);

	ret = regmap_read(fire_chg.map, REG14, &pn);
	if (ret)
		return dev_err_probe(dev, ret, "no reply\n");

	ilim = fire_chg_u32(dev, "silergy,syv690,usb-ilim", 500);
	ichg = fire_chg_u32(dev, "silergy,syv690,usb-ichg", 1000);
	vreg = fire_chg_u32(dev, "silergy,syv690,usb-vreg", 4400);
	ilim = clamp(ilim, 100U, 3250U);
	ichg = clamp(ichg, 0U, 3008U);
	vreg = clamp(vreg, 3840U, 4448U);

	if (FIELD_GET(REG14_PN, pn) == 1 && IS_BUILTIN(CONFIG_USB_MUSB_MEDIATEK)) {
		ret = fire_bc12_init(dev);
		if (ret == -EPROBE_DEFER)
			return ret;
		if (ret)
			dev_warn(dev, "BC1.2 switch unavailable (%d)\n", ret);
	}

	/* Restore the board settings before allowing a higher budget. */
	ret = regmap_update_bits(fire_chg.map, REG07, REG07_WATCHDOG, 0);
	fire_ac_limits(dev, ilim, ichg, FIELD_GET(REG14_PN, pn));
	ret = ret ?: fire_set_input_limit(500, NULL);
	if (fire_chg.ac_valid)
		ret = ret ?: regmap_update_bits(fire_chg.map, REG02,
						REG02_HVDCP_EN | REG02_MAXC_EN, 0);
	ret = ret ?: regmap_update_bits(fire_chg.map, REG04, REG04_ICHG,
					FIELD_PREP(REG04_ICHG, ichg / 64));
	ret = ret ?: regmap_update_bits(fire_chg.map, REG06, REG06_VREG,
					FIELD_PREP(REG06_VREG, (vreg - 3840) / 16));
	ret = ret ?: regmap_update_bits(fire_chg.map, REG03, REG03_CHG_CONFIG,
					REG03_CHG_CONFIG);
	ret = ret ?: regmap_update_bits(fire_chg.map, REG02,
					REG02_CONV_START | REG02_CONV_RATE,
					REG02_CONV_START | REG02_CONV_RATE);
	if (ret)
		return dev_err_probe(dev, ret, "setup failed\n");

	dev_info(dev, "fire-charger: PN %lu, ilim %u mA, ichg %u mA, vreg %u mV\n",
		 FIELD_GET(REG14_PN, pn), ilim, ichg, vreg);

	fire_chg.ws = wakeup_source_register(dev, "fire-usb");
	if (!fire_chg.ws)
		return -ENOMEM;
	INIT_DELAYED_WORK(&fire_chg.work, fire_chg_work);
	INIT_DELAYED_WORK(&fire_chg.rp_expiry, fire_rp_expire);
	ret = fire_chg_request_irq(client);
	if (ret)
		dev_warn(dev, "charger IRQ unavailable (%d), polling only\n", ret);
	/* Serialize the initial sample with IRQ and sensor updates. */
	schedule_delayed_work(&fire_chg.work, 0);
	register_pm_notifier(&fire_chg_pm_nb);
	if (device_create_file(dev, &dev_attr_charge_history))
		dev_warn(dev, "charge history unavailable\n");
	return 0;
}

static void fire_chg_shutdown(struct i2c_client *client)
{
	disable_delayed_work_sync(&fire_chg.work);
	disable_delayed_work_sync(&fire_chg.rp_expiry);
	fire_hv_release(true);
	fire_set_input_limit(500, NULL);
	regmap_update_bits(fire_chg.map, REG04, REG04_ICHG, 500 / 64);
	if (fire_chg.ac_valid)
		regmap_write(fire_chg.map, REG0D, BIT(7) | 0x14);
}

static const struct of_device_id fire_chg_of_match[] = {
	{ .compatible = "silergy,syv690" },
	{ }
};

static struct i2c_driver fire_chg_driver = {
	.probe = fire_chg_probe,
	.shutdown = fire_chg_shutdown,
	.driver = {
		.name = "fire-charger",
		.of_match_table = fire_chg_of_match,
		.suppress_bind_attrs = true,
	},
};
builtin_i2c_driver(fire_chg_driver);
