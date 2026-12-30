/* SPDX-License-Identifier: GPL-2.0 */
#ifndef FIRE_M19A_BACKLIGHT_H
#define FIRE_M19A_BACKLIGHT_H

/* The bootloader programs the fitted chip. Preserve its settings over blanking. */
#define KTD_REG_MODE		0x02
#define KTD_REG_LSB		0x04
#define KTD_REG_MSB		0x05
#define LM3697_CTRL_ENABLE	0x24
#define LM3697_CTRL_B_BRT_LSB	0x22
#define LM3697_CTRL_B_BRT_MSB	0x23

/* All chip access is serialized by bl_lock in sleepable context. */
static int fire_bl_transfer(struct lcm *ctx, u8 reg, int value)
{
	int ret, attempt;

	for (attempt = 0; attempt < 3; attempt++) {
		if (attempt)
			usleep_range(2000, 2500);
		if (value < 0)
			ret = i2c_smbus_read_byte_data(ctx->ktd, reg);
		else
			ret = i2c_smbus_write_byte_data(ctx->ktd, reg, value);
		if (ret >= 0)
			return ret;
	}
	dev_err_ratelimited(ctx->dev, "fire-panel: %s %s reg %#x failed: %d\n",
			    ctx->bl_is_lm3697 ? "LM3697" : "KTD",
			    value < 0 ? "read" : "write", reg, ret);
	return ret;
}

static int fire_bl_brightness(struct lcm *ctx, u8 lsb, u8 msb)
{
	int ret;

	ret = fire_bl_transfer(ctx, ctx->bl_is_lm3697 ?
			       LM3697_CTRL_B_BRT_LSB : KTD_REG_LSB, lsb);
	if (ret < 0)
		return ret;

	return fire_bl_transfer(ctx, ctx->bl_is_lm3697 ?
				LM3697_CTRL_B_BRT_MSB : KTD_REG_MSB, msb);
}

static void fire_ktd_off(struct lcm *ctx)
{
	u8 mode_reg;
	int mode, lsb = 0, msb = 0;

	ctx->bl_suspended = true;
	if (!ctx->ktd)
		fire_bl_find(ctx);
	if (!ctx->ktd)
		return;

	mode_reg = ctx->bl_is_lm3697 ? LM3697_CTRL_ENABLE : KTD_REG_MODE;
	/* Never replace a pending snapshot with a partially restored state. */
	if (!ctx->bl_restore_pending) {
		mode = fire_bl_transfer(ctx, mode_reg, -1);
		if (mode < 0)
			return;
		if (!ctx->bl_is_lm3697) {
			lsb = fire_bl_transfer(ctx, KTD_REG_LSB, -1);
			msb = fire_bl_transfer(ctx, KTD_REG_MSB, -1);
			if (lsb < 0 || msb < 0)
				return;
		}
		ctx->ktd_mode = mode;
		ctx->ktd_lsb = lsb;
		ctx->ktd_msb = msb;
		ctx->bl_restore_pending = true;
	}

	/* Try disabling the bank even if zeroing the KTD ratio failed. */
	if (!ctx->bl_is_lm3697)
		fire_bl_brightness(ctx, 0, 0);
	if (fire_bl_transfer(ctx, mode_reg, 0) < 0)
		return;
	dev_info(ctx->dev, "fire-panel: backlight off\n");
}

static int fire_ktd_on(struct lcm *ctx)
{
	int ret;

	if (!ctx->bl_restore_pending)
		return 0;

	ret = fire_bl_transfer(ctx, ctx->bl_is_lm3697 ?
			       LM3697_CTRL_ENABLE : KTD_REG_MODE, ctx->ktd_mode);
	if (ret < 0)
		return ret;
	if (!ctx->bl_is_lm3697) {
		ret = fire_bl_brightness(ctx, ctx->ktd_lsb, ctx->ktd_msb);
		if (ret < 0)
			return ret;
	}
	ctx->bl_restore_pending = false;
	dev_info(ctx->dev, "fire-panel: backlight restored\n");
	return 0;
}

static void fire_bl_work(struct work_struct *work)
{
	struct lcm *ctx = container_of(work, struct lcm, bl_work);
	unsigned int level;

	mutex_lock(&ctx->bl_lock);
	if (ctx->bl_suspended)
		goto out;
	if (!ctx->ktd && !ctx->bl_probed) {
		ctx->bl_probed = true;
		fire_bl_find(ctx);
	}
	if (!ctx->ktd || fire_ktd_on(ctx) < 0)
		goto out;

	level = min(READ_ONCE(ctx->bl_level), 2047U);
	if (level)
		fire_bl_brightness(ctx, level & 7, level >> 3);
out:
	mutex_unlock(&ctx->bl_lock);
}

#endif
