// SPDX-License-Identifier: GPL-2.0
/* MT6768 calibration layout and integer scaling from MediaTek mtk_tc.c */
#ifndef FIRE_TC_CAL_H
#define FIRE_TC_CAL_H
#include <linux/errno.h>

struct fire_tc_cal {
	unsigned int corrected; /* bits 0..7 TS, 8 GE, 9 OE, 10 base, 11 disabled */
	int gain, offset, base, divisor, room[8];
};

/* Inputs are host-endian words from thermal-calibration-data. */
static inline int fire_tc_decode(struct fire_tc_cal *out, unsigned int w0,
				unsigned int w4, unsigned int w8, unsigned int w38)
{
	struct fire_tc_cal c = { 0 };
	int ge = w4 >> 22, oe = (w4 >> 12) & 1023;
	int slope = (w4 & 512) ? (int)(w0 >> 26) : 0;
	unsigned int ts[] = { w0 >> 17, w0 >> 8, w4, w8 >> 23,
			      w8 >> 5, w38, w38 >> 9, w38 >> 18 };
	int i;

	c.base = ((w0 >> 1) & 63) * 5;
	if (!(w0 & 1)) {
		c.corrected = 0xfff;
		c.base = 200;
		slope = 0;
		ge = oe = 512;
	} else {
		if (!c.base) {
			c.corrected |= 1U << 10;
			c.base = 200;
		}
		if (ge < 265 || ge > 758) {
			c.corrected |= 1U << 8;
			ge = 512;
		}
		if (oe < 265 || oe > 758) {
			c.corrected |= 1U << 9;
			oe = 512;
		}
	}
	c.divisor = 1534 + ((w0 & 128) ? -10 : 10) * slope;
	c.gain = 10000 + (ge - 512) * 10000 / 4096;
	c.offset = oe - 512;
	for (i = 0; i < 8; i++) {
		int v = ts[i] & 511;

		if (!(w0 & 1) || v > 484) {
			c.corrected |= 1U << i;
			v = 260;
		}
		c.room[i] = (v + 3350 - c.offset) * 10000 / 4096 * 10000 / c.gain;
	}
	*out = c;
	return 0;
}

static inline int fire_tc_temp(const struct fire_tc_cal *c, unsigned int channel,
			       int raw, int *mc)
{
	int adc, delta;

	if (channel >= 8 || raw <= 0 || raw > 4095 || c->gain <= 0 || c->divisor <= 0)
		return -EINVAL;
	adc = ((raw - c->offset) * 10000 >> 12) * 10000 / c->gain;
	delta = (adc - c->room[channel]) * 15 / 18;
	*mc = (c->base - delta * 1000 / c->divisor) * 100;
	return 0;
}
#endif
