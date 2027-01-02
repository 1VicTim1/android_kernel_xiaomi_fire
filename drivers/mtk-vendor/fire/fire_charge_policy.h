/* SPDX-License-Identifier: GPL-2.0 */
#ifndef FIRE_CHARGE_POLICY_H
#define FIRE_CHARGE_POLICY_H

/* Fire NTC readings in tenths of a degree. High power only in the
 * normal band. Stop earlier than the vendor emergency T5 threshold.
 */
enum fire_zone { FIRE_NO_TEMP, FIRE_COLD, FIRE_COOL, FIRE_NORMAL, FIRE_WARM, FIRE_HOT };

static enum fire_zone fire_zone_next(enum fire_zone old, int dc, bool valid)
{
	if (!valid)
		return FIRE_NO_TEMP;
	if (dc <= 0 || (old == FIRE_COLD && dc < 60))
		return FIRE_COLD;
	if (dc >= 450 || (old == FIRE_HOT && dc > 430))
		return FIRE_HOT;
	if (dc >= 420 || ((old == FIRE_WARM || old == FIRE_HOT) && dc > 400))
		return FIRE_WARM;
	if (dc < 150)
		return FIRE_COOL;
	return FIRE_NORMAL;
}

#define FIRE_FAST_STOP_MV	4400
#define FIRE_FAST_RESUME_MV	4300

/* Restrict immediately, relax slowly. Never filter the safety checks. */
static int fire_taper_ma(int mv, int start_mv, int ceiling)
{
	int span = FIRE_FAST_STOP_MV - start_mv;

	return 500 + (ceiling - 500) * clamp(FIRE_FAST_STOP_MV - mv, 0, span) / span;
}

static bool fire_fast_ok(const struct fire_charger_state *st, enum fire_zone zone,
			 bool pg)
{
	return zone == FIRE_NORMAL && pg && st->online && !st->faults &&
	       st->vbat_mv >= 3200 && st->vbat_mv < FIRE_FAST_STOP_MV &&
	       !st->near_full && st->chrg_stat != 3;
}

static bool fire_hv_candidate(const struct fire_charger_state *st)
{
	return !st->pd && !st->typec_rp && st->vbus_mv >= 4600 &&
	       st->vbus_mv <= 5500 && (st->vbus_type == 3 || st->vbus_type == 4);
}

static bool fire_9v(const struct fire_charger_state *st)
{
	return st->vbus_mv >= 8000 && st->vbus_mv <= 9900;
}

/* Return the budget in mA, independent of the battery-side current. */
static int fire_input_ma(const struct fire_charger_state *st, bool pg, bool fast,
			 bool negotiating, int usb_ma, int ac_ma)
{
	bool low = st->vbus_mv >= 4500 && st->vbus_mv <= 5500;
	int ma = 500;

	if (pg && st->online && !st->faults && !negotiating) {
		if (st->pd) {
			if ((low && st->contract_mv == 5000) ||
			    (fire_9v(st) && st->contract_mv == 9000))
				ma = fast ? ac_ma : 500;
		} else if (fast && st->hvdcp && fire_9v(st)) {
			ma = ac_ma;
		} else if (low && fast) {
			if (st->typec_rp && st->contract_ma >= 3000)
				ma = ac_ma;
			else if (st->typec_rp || (st->vbus_type >= 2 && st->vbus_type <= 4))
				ma = usb_ma;
		}
	}
	if (st->pd)
		ma = min(ma, st->contract_ma);
	return ma;
}

/* Only back off on input voltage regulation (REG13.VDPM_STAT).
 * Current regulation at the requested limit is normal.
 */
static int fire_ramp_ma(int budget, int previous, int dpm, bool step)
{
	if (budget <= 500)
		return budget;
	if (dpm < 0)
		return 500;
	if (previous < 500)
		previous = 500;
	if (step && (dpm & BIT(7)))
		previous = max(500, previous - 200);
	else if (step)
		previous += 250;
	return min(previous, budget);
}
#endif
