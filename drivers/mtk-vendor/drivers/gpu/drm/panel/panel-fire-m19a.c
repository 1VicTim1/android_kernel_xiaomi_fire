// SPDX-License-Identifier: GPL-2.0
/*
 * Xiaomi Redmi 12 (fire) 1080x2460 DSC panels through the MT6382 bridge.
 * Tianma NT36672C (0a) and CSOT FT8720 (0b) / FT8725 (0c and 0d).
 *
 * Timings, DSC and mtk_panel_params values match the stock 6.6 vendor
 * module; the command sequences match it and the 4.19 LCM driver.
 */

#include <linux/backlight.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/leds.h>
#include <linux/of_platform.h>
#include <linux/workqueue.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_graph.h>

#include <drm/drm_connector.h>
#include <drm/drm_device.h>
#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>

#include "../mediatek/mediatek_v2/mtk_panel_ext.h"
#include "fire-ktd3136.h"

#define FRAME_WIDTH		1080
#define FRAME_HEIGHT		2460
#define PHYSICAL_WIDTH		69336
#define PHYSICAL_HEIGHT		157932

#define HSA			16
#define VSA			10

#define DATA_RATE		770

/* IDs returned by the stock MTK_GET_LCM_INDEX ioctl. */
enum fire_panel_id {
	FIRE_TM_0A = 1,
	FIRE_CSOT_0B = 2,
	FIRE_CSOT_0C = 3,
	FIRE_CSOT_0D = 4,
};

struct fire_panel_desc {
	enum fire_panel_id id;
	const struct drm_display_mode *modes;
	struct mtk_panel_params *params;
};

struct lcm {
	const struct fire_panel_desc *desc;
	struct device *dev;
	struct drm_panel panel;
	struct backlight_device *backlight;
	struct gpio_desc *reset_gpio;
	struct gpio_desc *biasp_gpio, *biasn_gpio;
	/* backlight driver (KTD3136/LM3697), set up by LK; no kernel driver */
	struct i2c_client *ktd;
	u8 ktd_mode, ktd_lsb, ktd_msb;
	bool ktd_off, bl_is_lm3697, led_registered;
	/* brightness from mediatek_v2 (11 bit), applied over I2C */
	struct work_struct bl_work;
	struct mutex bl_lock;
	unsigned int bl_level;
	struct led_classdev bl_led;

	bool prepared;
	bool enabled;

	int error;
};

#define lcm_dcs_write_seq_static(ctx, seq...) \
({\
	static const u8 d[] = { seq };\
	lcm_dcs_write(ctx, d, ARRAY_SIZE(d));\
})

static inline struct lcm *panel_to_lcm(struct drm_panel *panel)
{
	return container_of(panel, struct lcm, panel);
}

static void lcm_dcs_write(struct lcm *ctx, const void *data, size_t len)
{
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);
	const u8 *cmd = data;
	ssize_t ret;

	if (ctx->error < 0)
		return;

	if (*cmd < 0xB0)
		ret = mipi_dsi_dcs_write_buffer(dsi, data, len);
	else
		ret = mipi_dsi_generic_write(dsi, data, len);
	/* Stock LCM push_table waits after multi-parameter writes. */
	if (ret >= 0 && len > 2 && ctx->desc->id != FIRE_CSOT_0D)
		usleep_range(1000, 1100);
	if (ret < 0) {
		dev_err(ctx->dev, "error %zd writing seq: %*ph\n",
			ret, (int)len, data);
		ctx->error = ret;
	}
}

/* Enable the FocalTech command 2 page. */
static void lcm_cmd2_enable(struct lcm *ctx)
{
	lcm_dcs_write_seq_static(ctx, 0x00, 0x00);
	if (ctx->desc->id == FIRE_CSOT_0B) {
		lcm_dcs_write_seq_static(ctx, 0xFF, 0x87, 0x20, 0x01);
		lcm_dcs_write_seq_static(ctx, 0x00, 0x80);
		lcm_dcs_write_seq_static(ctx, 0xFF, 0x87, 0x20);
	} else {
		lcm_dcs_write_seq_static(ctx, 0xFF, 0x87, 0x25, 0x01);
		lcm_dcs_write_seq_static(ctx, 0x00, 0x80);
		lcm_dcs_write_seq_static(ctx, 0xFF, 0x87, 0x25);
	}
}

static void lcm_cmd2_disable(struct lcm *ctx)
{
	lcm_dcs_write_seq_static(ctx, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0xFF, 0xFF, 0xFF, 0xFF);
}

static void ft8720_timing(struct lcm *ctx)
{
	lcm_dcs_write_seq_static(ctx, 0x00, 0x81);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x56);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x91);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x56);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x61);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x9C);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xA4);
	lcm_dcs_write_seq_static(ctx, 0xC1, 0x70);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x85);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0xD8);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x9A);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0x0E, 0x10, 0x03, 0x0D);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xE1);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0x0A);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB2);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0xB8, 0xBC);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB7);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0x28, 0x2C);
}

static void ft8725_timing(struct lcm *ctx)
{
	lcm_dcs_write_seq_static(ctx, 0x00, 0x83);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x18, 0x00, 0x10);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x93);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x18, 0x00, 0x10);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xA3);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x18, 0x00, 0x10);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x73);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x18, 0x00, 0x10);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xA4);
	lcm_dcs_write_seq_static(ctx, 0xC1, 0x6C);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x85);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0xE0);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x9A);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0x0C, 0x1C, 0x03);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB2);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0xD9, 0xDD);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB7);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0x4D, 0x51);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xE4);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0x0A, 0x18, 0x0A, 0x17, 0x0A, 0x17,
				 0x0A, 0x17, 0x0A, 0x17, 0x0A, 0x17);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x0E);
	lcm_dcs_write_seq_static(ctx, 0xF3, 0x80, 0xFF);
}

static void csot_panel_init(struct lcm *ctx)
{
	gpiod_set_value(ctx->reset_gpio, 1);
	usleep_range(3000, 3100);
	gpiod_set_value(ctx->reset_gpio, 0);
	usleep_range(1000, 1100);
	gpiod_set_value(ctx->reset_gpio, 1);
	usleep_range(12000, 12100);

	lcm_cmd2_enable(ctx);

	lcm_dcs_write_seq_static(ctx, 0x00, 0xB0);
	lcm_dcs_write_seq_static(ctx, 0xB4, 0x00, 0x14, 0x02, 0x00, 0x01, 0xE8,
				 0x00, 0x07, 0x05, 0x0E, 0x05, 0x16, 0x10, 0xF0);
	/* 0x51 bit depth and PWM frequency */
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB0);
	lcm_dcs_write_seq_static(ctx, 0xCA, 0x03, 0x03, 0x0B, 0x0F, 0xFF, 0x08);
	/* CABC: UI 90%, still 70%, moving 40% */
	lcm_dcs_write_seq_static(ctx, 0x00, 0x80);
	lcm_dcs_write_seq_static(ctx, 0xCA, 0xE6, 0xD1, 0xC0, 0xB4, 0xAA, 0xA1,
				 0x9A, 0x94, 0x8F, 0x8A, 0x86, 0x82);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x90);
	lcm_dcs_write_seq_static(ctx, 0xCA, 0xFE, 0xFF, 0x66, 0xF5, 0xFF, 0xAD,
				 0xFA, 0xFF, 0xD6);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xA0);
	lcm_dcs_write_seq_static(ctx, 0xCA, 0x06, 0x06, 0x07);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x82);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0x27, 0x27);
	if (ctx->desc->id == FIRE_CSOT_0B)
		ft8720_timing(ctx);
	else
		ft8725_timing(ctx);

	lcm_cmd2_disable(ctx);

	if (ctx->desc->id == FIRE_CSOT_0B)
		lcm_dcs_write_seq_static(ctx, 0x51, 0xFF, 0x0E);
	else
		lcm_dcs_write_seq_static(ctx, 0x51, 0xFF, 0x07);
	lcm_dcs_write_seq_static(ctx, 0x53, 0x2C);
	lcm_dcs_write_seq_static(ctx, 0x55, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x35, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x11, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x11, 0x00);
	/* MoonL1ght fire issue 2: LK's FT8725 wake sequence for 0c. */
	msleep(ctx->desc->id == FIRE_CSOT_0C ? 100 : 95);
	lcm_dcs_write_seq_static(ctx, 0x29, 0x00);
	if (ctx->desc->id == FIRE_CSOT_0C)
		msleep(20);
}

/*
 * Tianma NT36672C, MediaTek 4.19 LCM dsi_panel_m19a_36_02_0a_dsc_vdo.
 * Copyright (C) 2015 MediaTek Inc. Keep page selects and repeated writes.
 */
static void tm_panel_init(struct lcm *ctx)
{
	gpiod_set_value(ctx->reset_gpio, 0);
	usleep_range(5000, 5100);
	gpiod_set_value(ctx->reset_gpio, 1);
	usleep_range(5000, 5100);
	gpiod_set_value(ctx->reset_gpio, 0);
	usleep_range(5000, 5100);
	gpiod_set_value(ctx->reset_gpio, 1);
	usleep_range(10000, 10100);

	lcm_dcs_write_seq_static(ctx, 0xFF, 0x20);
	lcm_dcs_write_seq_static(ctx, 0xFB, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x69, 0x90);

	lcm_dcs_write_seq_static(ctx, 0xFF, 0x23);
	lcm_dcs_write_seq_static(ctx, 0xFB, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x60);
	lcm_dcs_write_seq_static(ctx, 0x01, 0x84);
	lcm_dcs_write_seq_static(ctx, 0x05, 0x2D);
	lcm_dcs_write_seq_static(ctx, 0x06, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x07, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x08, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x09, 0xF8);
	lcm_dcs_write_seq_static(ctx, 0x11, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x12, 0x9F);
	lcm_dcs_write_seq_static(ctx, 0x15, 0x65);
	lcm_dcs_write_seq_static(ctx, 0x16, 0x0B);
	lcm_dcs_write_seq_static(ctx, 0x0A, 0xFF);
	lcm_dcs_write_seq_static(ctx, 0x0B, 0xFF);
	lcm_dcs_write_seq_static(ctx, 0x0C, 0xFF);
	lcm_dcs_write_seq_static(ctx, 0x0D, 0x3F);
	lcm_dcs_write_seq_static(ctx, 0x19, 0x13);
	lcm_dcs_write_seq_static(ctx, 0x1A, 0x13);
	lcm_dcs_write_seq_static(ctx, 0x1B, 0x13);
	lcm_dcs_write_seq_static(ctx, 0x1C, 0x13);
	lcm_dcs_write_seq_static(ctx, 0x1D, 0x13);
	lcm_dcs_write_seq_static(ctx, 0x1E, 0x15);
	lcm_dcs_write_seq_static(ctx, 0x1F, 0x15);
	lcm_dcs_write_seq_static(ctx, 0x20, 0x2A);
	lcm_dcs_write_seq_static(ctx, 0x21, 0x2A);
	lcm_dcs_write_seq_static(ctx, 0x22, 0x2A);
	lcm_dcs_write_seq_static(ctx, 0x23, 0x2A);
	lcm_dcs_write_seq_static(ctx, 0x24, 0x3F);
	lcm_dcs_write_seq_static(ctx, 0x25, 0x3F);
	lcm_dcs_write_seq_static(ctx, 0x26, 0x3F);
	lcm_dcs_write_seq_static(ctx, 0x27, 0x3F);
	lcm_dcs_write_seq_static(ctx, 0x28, 0x3F);
	lcm_dcs_write_seq_static(ctx, 0x29, 0x04);
	lcm_dcs_write_seq_static(ctx, 0x2A, 0x0F);
	lcm_dcs_write_seq_static(ctx, 0x2B, 0x0D);
	lcm_dcs_write_seq_static(ctx, 0x30, 0xFF);
	lcm_dcs_write_seq_static(ctx, 0x31, 0xFF);
	lcm_dcs_write_seq_static(ctx, 0x32, 0xFD);
	lcm_dcs_write_seq_static(ctx, 0x33, 0xFB);
	lcm_dcs_write_seq_static(ctx, 0x34, 0xF8);
	lcm_dcs_write_seq_static(ctx, 0x35, 0xF5);
	lcm_dcs_write_seq_static(ctx, 0x36, 0xF4);
	lcm_dcs_write_seq_static(ctx, 0x36, 0xF4);
	lcm_dcs_write_seq_static(ctx, 0x37, 0xF3);
	lcm_dcs_write_seq_static(ctx, 0x38, 0xF2);
	lcm_dcs_write_seq_static(ctx, 0x39, 0xF1);
	lcm_dcs_write_seq_static(ctx, 0x3A, 0xEF);
	lcm_dcs_write_seq_static(ctx, 0x3B, 0xEC);
	lcm_dcs_write_seq_static(ctx, 0x3D, 0xE9);
	lcm_dcs_write_seq_static(ctx, 0x3F, 0xE5);
	lcm_dcs_write_seq_static(ctx, 0x40, 0xE5);
	lcm_dcs_write_seq_static(ctx, 0x41, 0xE5);
	lcm_dcs_write_seq_static(ctx, 0x45, 0xFF);
	lcm_dcs_write_seq_static(ctx, 0x46, 0xFE);
	lcm_dcs_write_seq_static(ctx, 0x47, 0xE6);
	lcm_dcs_write_seq_static(ctx, 0x48, 0xCE);
	lcm_dcs_write_seq_static(ctx, 0x49, 0xB6);
	lcm_dcs_write_seq_static(ctx, 0x4A, 0xB2);
	lcm_dcs_write_seq_static(ctx, 0x4B, 0xA7);
	lcm_dcs_write_seq_static(ctx, 0x4C, 0x9D);
	lcm_dcs_write_seq_static(ctx, 0x4D, 0x92);
	lcm_dcs_write_seq_static(ctx, 0x4E, 0x88);
	lcm_dcs_write_seq_static(ctx, 0x4F, 0x7D);
	lcm_dcs_write_seq_static(ctx, 0x50, 0x73);
	lcm_dcs_write_seq_static(ctx, 0x51, 0x68);
	lcm_dcs_write_seq_static(ctx, 0x52, 0x66);
	lcm_dcs_write_seq_static(ctx, 0x53, 0x66);
	lcm_dcs_write_seq_static(ctx, 0x54, 0x66);
	lcm_dcs_write_seq_static(ctx, 0x58, 0xFF);
	lcm_dcs_write_seq_static(ctx, 0x59, 0xFE);
	lcm_dcs_write_seq_static(ctx, 0x5A, 0xF3);
	lcm_dcs_write_seq_static(ctx, 0x5B, 0xE7);
	lcm_dcs_write_seq_static(ctx, 0x5C, 0xDC);
	lcm_dcs_write_seq_static(ctx, 0x5D, 0xD8);
	lcm_dcs_write_seq_static(ctx, 0x5E, 0xD3);
	lcm_dcs_write_seq_static(ctx, 0x5F, 0xCD);
	lcm_dcs_write_seq_static(ctx, 0x60, 0xC8);
	lcm_dcs_write_seq_static(ctx, 0x61, 0xC3);
	lcm_dcs_write_seq_static(ctx, 0x62, 0xBE);
	lcm_dcs_write_seq_static(ctx, 0x63, 0xB8);
	lcm_dcs_write_seq_static(ctx, 0x64, 0xB3);
	lcm_dcs_write_seq_static(ctx, 0x65, 0xB2);
	lcm_dcs_write_seq_static(ctx, 0x66, 0xB2);
	lcm_dcs_write_seq_static(ctx, 0x67, 0xB2);

	lcm_dcs_write_seq_static(ctx, 0xFF, 0x24);
	lcm_dcs_write_seq_static(ctx, 0xFB, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x4D, 0x03);
	lcm_dcs_write_seq_static(ctx, 0x4E, 0x39);
	lcm_dcs_write_seq_static(ctx, 0x4F, 0x3C);
	lcm_dcs_write_seq_static(ctx, 0x53, 0x39);
	lcm_dcs_write_seq_static(ctx, 0x7B, 0x8F);
	lcm_dcs_write_seq_static(ctx, 0x7D, 0x04);
	lcm_dcs_write_seq_static(ctx, 0x80, 0x04);
	lcm_dcs_write_seq_static(ctx, 0x81, 0x04);
	lcm_dcs_write_seq_static(ctx, 0xA0, 0x0F);
	lcm_dcs_write_seq_static(ctx, 0xA2, 0x10);
	lcm_dcs_write_seq_static(ctx, 0xA4, 0x04);
	lcm_dcs_write_seq_static(ctx, 0xA5, 0x04);
	lcm_dcs_write_seq_static(ctx, 0xC6, 0xC0);

	lcm_dcs_write_seq_static(ctx, 0xFF, 0x25);
	lcm_dcs_write_seq_static(ctx, 0xFB, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x18, 0x20);
	lcm_dcs_write_seq_static(ctx, 0xD7, 0x82);
	lcm_dcs_write_seq_static(ctx, 0xDA, 0x02);
	lcm_dcs_write_seq_static(ctx, 0xDD, 0x02);
	lcm_dcs_write_seq_static(ctx, 0xE0, 0x02);

	lcm_dcs_write_seq_static(ctx, 0xFF, 0x26);
	lcm_dcs_write_seq_static(ctx, 0xFB, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x80, 0x09);

	lcm_dcs_write_seq_static(ctx, 0xFF, 0x2A);
	lcm_dcs_write_seq_static(ctx, 0xFB, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x20, 0x49);
	lcm_dcs_write_seq_static(ctx, 0x28, 0xAE);
	lcm_dcs_write_seq_static(ctx, 0x29, 0x1A);
	lcm_dcs_write_seq_static(ctx, 0x2A, 0x6D);
	lcm_dcs_write_seq_static(ctx, 0x2F, 0x06);
	lcm_dcs_write_seq_static(ctx, 0x30, 0x1C);
	lcm_dcs_write_seq_static(ctx, 0x31, 0x60);
	lcm_dcs_write_seq_static(ctx, 0x33, 0x88);
	lcm_dcs_write_seq_static(ctx, 0x34, 0xB0);
	lcm_dcs_write_seq_static(ctx, 0x36, 0xBC);
	lcm_dcs_write_seq_static(ctx, 0x37, 0xAB);
	lcm_dcs_write_seq_static(ctx, 0x39, 0xB8);
	lcm_dcs_write_seq_static(ctx, 0x3A, 0x1C);

	lcm_dcs_write_seq_static(ctx, 0xFF, 0x2B);
	lcm_dcs_write_seq_static(ctx, 0xFB, 0x01);
	lcm_dcs_write_seq_static(ctx, 0xB7, 0x33);
	lcm_dcs_write_seq_static(ctx, 0xB8, 0x0E);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x02);

	lcm_dcs_write_seq_static(ctx, 0xFF, 0xC0);
	lcm_dcs_write_seq_static(ctx, 0xFB, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x9C, 0x11);
	lcm_dcs_write_seq_static(ctx, 0x9D, 0x11);

	lcm_dcs_write_seq_static(ctx, 0xFF, 0xE0);
	lcm_dcs_write_seq_static(ctx, 0xFB, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x35, 0x82);

	lcm_dcs_write_seq_static(ctx, 0xFF, 0xF0);

	lcm_dcs_write_seq_static(ctx, 0xFF, 0xF0);
	lcm_dcs_write_seq_static(ctx, 0xFB, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x1C, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x33, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x5A, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x9C, 0x17);

	lcm_dcs_write_seq_static(ctx, 0xFF, 0x27);
	lcm_dcs_write_seq_static(ctx, 0xFB, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x44, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x40, 0x20);
	lcm_dcs_write_seq_static(ctx, 0x40, 0x20);
	lcm_dcs_write_seq_static(ctx, 0x41, 0x30);

	lcm_dcs_write_seq_static(ctx, 0xFF, 0x10);
	lcm_dcs_write_seq_static(ctx, 0xFB, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x3B, 0x03, 0x14, 0x36, 0x04, 0x04);
	lcm_dcs_write_seq_static(ctx, 0x36, 0x00);
	lcm_dcs_write_seq_static(ctx, 0xB0, 0x00);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x03);
	lcm_dcs_write_seq_static(ctx, 0xC1, 0x89, 0x28, 0x00, 0x14, 0x00, 0xAA, 0x02, 0x0E, 0x00,
				 0x71, 0x00, 0x07, 0x05, 0x0E, 0x05, 0x16);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x1B, 0xA0);
	lcm_dcs_write_seq_static(ctx, 0x51, 0x07, 0xFF);
	lcm_dcs_write_seq_static(ctx, 0x53, 0x2C);
	lcm_dcs_write_seq_static(ctx, 0x55, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x11, 0x00);
	msleep(100);
	lcm_dcs_write_seq_static(ctx, 0x29, 0x00);
	msleep(20);
}

static int lcm_disable(struct drm_panel *panel)
{
	struct lcm *ctx = panel_to_lcm(panel);

	if (!ctx->enabled)
		return 0;

	if (ctx->backlight) {
		ctx->backlight->props.power = BACKLIGHT_POWER_OFF;
		backlight_update_status(ctx->backlight);
	}

	ctx->enabled = false;
	return 0;
}

/*
 * The backlight driver (KTD3136 or LM3697, LK sets up whichever is
 * fitted) keeps its LEDs lit over the powered down panel. Switch it off
 * over I2C and put LK's values back on power up; the chip stays
 * powered, so the rest of its setup is kept.
 *  - KTD3136: what the stock ktd3136_bl does for brightness 0
 *    (ratio LSB/MSB 0, MODE 0x00);
 *  - LM3697: clear the bank enables (CTRL_ENABLE 0x24).
 */
#define KTD_REG_MODE		0x02
#define KTD_REG_LSB		0x04
#define KTD_REG_MSB		0x05
#define LM3697_CTRL_ENABLE	0x24

static void fire_bl_find(struct lcm *ctx)
{
	static const char *const compats[] = {
		"mediatek,ktd,ktd3136", "mediatek,ti,lm3697",
	};
	unsigned int i;
	int v;

	for (i = 0; i < ARRAY_SIZE(compats); i++) {
		struct device_node *np = of_find_compatible_node(NULL, NULL,
								 compats[i]);
		struct i2c_client *c = np ? of_find_i2c_device_by_node(np) : NULL;

		of_node_put(np);
		if (!c) {
			dev_dbg(ctx->dev, "%s: no i2c client\n", compats[i]);
			continue;
		}
		v = i2c_smbus_read_byte_data(c, 0);
		dev_dbg(ctx->dev, "%s at %d-%04x: reg0 %d\n", compats[i],
		       c->adapter->nr, c->addr, v);
		if (v >= 0) {
			ctx->ktd = c;
			ctx->bl_is_lm3697 = i == 1;
			return;
		}
		put_device(&c->dev);
	}
}

static void fire_ktd_off(struct lcm *ctx)
{
	int mode;

	if (!ctx->ktd)
		fire_bl_find(ctx);
	if (!ctx->ktd || ctx->ktd_off)
		return;

	/* Never restore an I2C error truncated to an 8-bit mode/current. */
	mode = i2c_smbus_read_byte_data(ctx->ktd, ctx->bl_is_lm3697 ?
				       LM3697_CTRL_ENABLE : KTD_REG_MODE);
	if (mode < 0)
		return;
	ctx->ktd_mode = mode;
	if (ctx->bl_is_lm3697) {
		if (i2c_smbus_write_byte_data(ctx->ktd, LM3697_CTRL_ENABLE, 0) < 0)
			return;
	} else {
		int lsb = i2c_smbus_read_byte_data(ctx->ktd, KTD_REG_LSB);
		int msb = i2c_smbus_read_byte_data(ctx->ktd, KTD_REG_MSB);

		if (lsb < 0 || msb < 0)
			return;
		ctx->ktd_lsb = lsb;
		ctx->ktd_msb = msb;
		if (i2c_smbus_write_byte_data(ctx->ktd, KTD_REG_MODE, 0) < 0)
			return;
		i2c_smbus_write_byte_data(ctx->ktd, KTD_REG_LSB, lsb & ~7);
		i2c_smbus_write_byte_data(ctx->ktd, KTD_REG_MSB, 0);
	}
	ctx->ktd_off = true;
}

static int fire_ktd_on(struct lcm *ctx)
{
	int ret;

	if (!ctx->ktd || !ctx->ktd_off)
		return 0;
	if (!ctx->bl_is_lm3697) {
		ret = i2c_smbus_write_byte_data(ctx->ktd, KTD_REG_LSB, ctx->ktd_lsb);
		if (ret < 0)
			return ret;
		ret = i2c_smbus_write_byte_data(ctx->ktd, KTD_REG_MSB, ctx->ktd_msb);
		if (ret < 0)
			return ret;
	}
	ret = i2c_smbus_write_byte_data(ctx->ktd, ctx->bl_is_lm3697 ?
					LM3697_CTRL_ENABLE : KTD_REG_MODE, ctx->ktd_mode);
	if (ret < 0)
		return ret;
	ctx->ktd_off = false;
	return 0;
}

/*
 * On the LM3697 boards the LEDs follow the chip's own brightness
 * registers, not the 0x51 DCS value: write it there too (11 bit, bank B
 * LSB bits 2:0 + MSB), as the stock mtk_leds lm3697 backend does.
 */
/* LK puts both LED strings on bank B (OUTPUT_CONFIG 0x03) */
#define LM3697_CTRL_B_BRT_LSB	0x22
#define LM3697_CTRL_B_BRT_MSB	0x23

static struct lcm __rcu *fire_lcm;

static void fire_bl_work(struct work_struct *work)
{
	struct lcm *ctx = container_of(work, struct lcm, bl_work);
	unsigned int level;

	mutex_lock(&ctx->bl_lock);
	if (!ctx->ktd)
		fire_bl_find(ctx);
	level = min(READ_ONCE(ctx->bl_level), 2047U);
	if (!ctx->ktd || ctx->ktd_off)
		goto out;

	if (ctx->bl_is_lm3697) {
		if (i2c_smbus_write_byte_data(ctx->ktd, LM3697_CTRL_B_BRT_LSB,
					      level & 7) < 0 ||
		    i2c_smbus_write_byte_data(ctx->ktd, LM3697_CTRL_B_BRT_MSB,
					      level >> 3) < 0)
			dev_warn_ratelimited(ctx->dev, "LM3697 brightness update failed\n");
	} else {
		int lsb = i2c_smbus_read_byte_data(ctx->ktd, KTD_REG_LSB);
		u16 ratio = ktd_ratio[level];

		if (ctx->desc->id == FIRE_TM_0A && level < ARRAY_SIZE(ktd_tm_low))
			ratio = ktd_tm_low[level];
		if (lsb < 0 ||
		    i2c_smbus_write_byte_data(ctx->ktd, KTD_REG_LSB,
					      (lsb & ~7) | (ratio & 7)) < 0 ||
		    i2c_smbus_write_byte_data(ctx->ktd, KTD_REG_MSB, ratio >> 3) < 0)
			dev_warn_ratelimited(ctx->dev, "KTD3136 brightness update failed\n");
	}
out:
	mutex_unlock(&ctx->bl_lock);
}

/*
 * Android (Lineage lights HAL) sets the brightness through
 * /sys/class/backlight/panel0-backlight; there was none, so nothing
 * reached the LEDs. 11 bit, like the DCS value and the LM3697.
 */
static int fire_bl_update_status(struct backlight_device *bl)
{
	struct lcm *ctx = bl_get_data(bl);

	pr_debug("fire-panel: panel0-backlight %d\n", backlight_get_brightness(bl));
	WRITE_ONCE(ctx->bl_level, backlight_get_brightness(bl));
	schedule_work(&ctx->bl_work);
	return 0;
}

static const struct backlight_ops fire_bl_ops = {
	.options = BL_CORE_SUSPENDRESUME,
	.update_status = fire_bl_update_status,
};

/*
 * Android writes the brightness to the lcd-backlight LED of the DT
 * node /soc/mtk_leds (0-255): only that sysfs path has the sysfs_leds
 * label the lights HAL may write. Scale it to the 11-bit LM3697 level.
 */
static int fire_bl_led_set(struct led_classdev *cdev,
			   enum led_brightness value)
{
	struct lcm *ctx = container_of(cdev, struct lcm, bl_led);

	pr_debug("fire-panel: lcd-backlight %d\n", value);
	WRITE_ONCE(ctx->bl_level, value * 2047 / 255);
	schedule_work(&ctx->bl_work);
	return 0;
}

static void fire_bl_led_register(struct lcm *ctx)
{
	struct device_node *np = of_find_node_by_path("/soc/mtk_leds");
	struct platform_device *pdev = np ? of_find_device_by_node(np) : NULL;
	int ret;

	of_node_put(np);
	if (!pdev) {
		dev_warn(ctx->dev, "fire-panel: no /soc/mtk_leds device\n");
		return;
	}
	ctx->bl_led.name = "lcd-backlight";
	ctx->bl_led.max_brightness = 255;
	ctx->bl_led.brightness = 255;
	ctx->bl_led.brightness_set_blocking = fire_bl_led_set;
	ret = led_classdev_register(&pdev->dev, &ctx->bl_led);
	ctx->led_registered = !ret;
	if (ret)
		dev_warn(ctx->dev, "fire-panel: lcd-backlight: %d\n", ret);
	put_device(&pdev->dev);
}

static void fire_bl_release(void *data)
{
	struct lcm *ctx = data;

	if (ctx->led_registered)
		led_classdev_unregister(&ctx->bl_led);
	cancel_work_sync(&ctx->bl_work);
	if (ctx->ktd)
		put_device(&ctx->ktd->dev);
}

/* exported by the FT8720/FT8725 touch driver; weak when it is not built */
extern bool fts_4n_proximity_status __weak;
extern bool fts_4n_gesture_status __weak;

static bool fire_fts_flag(bool *flag)
{
	return flag && READ_ONCE(*flag);
}

static int lcm_unprepare(struct drm_panel *panel)
{
	struct lcm *ctx = panel_to_lcm(panel);
	bool prox, gest;

	pr_err("fire-panel unprepare (prepared=%d)\n", ctx->prepared);

	if (!ctx->prepared)
		return 0;

	/*
	 * As the stock module: the FT8725 touch keeps working while the
	 * screen is off for its proximity sensor (leave the panel up) and
	 * for gestures (deep standby, but keep the bias rails up). Taking
	 * the rails away under it leaves the chip refusing its firmware
	 * download on the next power up, with a black screen.
	 */
	prox = ctx->desc->id != FIRE_TM_0A && fire_fts_flag(&fts_4n_proximity_status);
	gest = ctx->desc->id != FIRE_TM_0A && fire_fts_flag(&fts_4n_gesture_status);
	pr_err("fire-panel: proximity %d gesture %d\n", prox, gest);

	if (ctx->desc->id == FIRE_TM_0A) {
		lcm_dcs_write_seq_static(ctx, 0x28);
		msleep(20);
		lcm_dcs_write_seq_static(ctx, 0x10);
		msleep(120);
	} else if (!prox) {
		lcm_cmd2_enable(ctx);
		lcm_dcs_write_seq_static(ctx, 0x28);
		msleep(35);
		lcm_dcs_write_seq_static(ctx, 0x10);
		msleep(150);
		/* deep standby */
		lcm_dcs_write_seq_static(ctx, 0x00, 0x00);
		lcm_dcs_write_seq_static(ctx, 0xF7, 0x5A, 0xA5, 0x95, 0x27);
		lcm_cmd2_disable(ctx);
		msleep(10);
	}

	mutex_lock(&ctx->bl_lock);
	fire_ktd_off(ctx);
	mutex_unlock(&ctx->bl_lock);
	if (!prox && !gest) {
		gpiod_set_value(ctx->biasn_gpio, 0);
		if (ctx->desc->id == FIRE_TM_0A)
			usleep_range(1000, 1100);
		gpiod_set_value(ctx->biasp_gpio, 0);
		usleep_range(5000, 5100);
	}

	ctx->error = 0;
	ctx->prepared = false;
	return 0;
}

static int lcm_prepare(struct drm_panel *panel)
{
	struct lcm *ctx = panel_to_lcm(panel);
	int ret;

	pr_err("fire-panel prepare (prepared=%d)\n", ctx->prepared);
	if (ctx->prepared)
		return 0;

	if (ctx->desc->id == FIRE_TM_0A) {
		gpiod_set_value(ctx->biasp_gpio, 1);
		usleep_range(1000, 1100);
		gpiod_set_value(ctx->biasn_gpio, 1);
		usleep_range(10000, 10100);
		tm_panel_init(ctx);
	} else {
		gpiod_set_value(ctx->reset_gpio, 0);
		usleep_range(3000, 3100);
		gpiod_set_value(ctx->biasp_gpio, 1);
		usleep_range(2000, 2100);
		gpiod_set_value(ctx->biasn_gpio, 1);
		usleep_range(2000, 2100);
		csot_panel_init(ctx);
	}

	ret = ctx->error;
	if (ret < 0) {
		/* Do not light a panel that failed to leave sleep mode. */
		ctx->prepared = true;
		lcm_unprepare(panel);
		return ret;
	}
	mutex_lock(&ctx->bl_lock);
	ret = fire_ktd_on(ctx);
	mutex_unlock(&ctx->bl_lock);
	if (ret < 0) {
		ctx->prepared = true;
		lcm_unprepare(panel);
		return ret;
	}
	if (READ_ONCE(ctx->bl_level))
		schedule_work(&ctx->bl_work);

	ctx->prepared = true;
	mtk_panel_tch_rst(panel);

	return ret;
}

static int lcm_enable(struct drm_panel *panel)
{
	struct lcm *ctx = panel_to_lcm(panel);

	if (ctx->enabled)
		return 0;

	if (ctx->backlight) {
		ctx->backlight->props.power = BACKLIGHT_POWER_ON;
		backlight_update_status(ctx->backlight);
	}

	ctx->enabled = true;
	return 0;
}

#define LCM_MODE(_clock, _vfp, _hfp, _hbp, _vbp) {				\
	.clock = _clock,					\
	.hdisplay = FRAME_WIDTH,				\
	.hsync_start = FRAME_WIDTH + (_hfp),			\
	.hsync_end = FRAME_WIDTH + (_hfp) + HSA,			\
	.htotal = FRAME_WIDTH + (_hfp) + HSA + (_hbp),		\
	.vdisplay = FRAME_HEIGHT,				\
	.vsync_start = FRAME_HEIGHT + (_vfp),			\
	.vsync_end = FRAME_HEIGHT + (_vfp) + VSA,		\
	.vtotal = FRAME_HEIGHT + (_vfp) + VSA + (_vbp),		\
}

/* 60 Hz is the default; the order matches the stock module. */
static const struct drm_display_mode lcm_modes[] = {
	LCM_MODE(289321, 1248, 172, 22, 20),		/* 60 Hz */
	LCM_MODE(291178, 18, 172, 22, 20),		/* 90 Hz */
	LCM_MODE(290404, 2200, 172, 22, 20),		/* 48 Hz */
	LCM_MODE(289785, 3750, 172, 22, 20),		/* 36 Hz */
};

static const struct drm_display_mode ft8720_modes[] = {
	LCM_MODE(289321, 1248, 172, 22, 20),		/* 60 Hz */
	LCM_MODE(290250, 10, 172, 22, 20),		/* 90 Hz */
	LCM_MODE(290404, 2200, 172, 22, 20),		/* 48 Hz */
	LCM_MODE(289785, 3750, 172, 22, 20),		/* 36 Hz */
};

static_assert(ARRAY_SIZE(ft8720_modes) == ARRAY_SIZE(lcm_modes));

static const struct drm_display_mode tm_modes[] = {
	LCM_MODE(289988, 1290, 170, 16, 10),	/* 60 Hz */
	LCM_MODE(292372, 54, 170, 16, 10),	/* 90 Hz */
	LCM_MODE(291680, 2260, 170, 16, 10),	/* 48 Hz */
	LCM_MODE(291219, 3830, 170, 16, 10),	/* 36 Hz */
};

#define LCM_EXT_PARAMS(_id, _vfp_low_power) {			\
	.vfp_low_power = _vfp_low_power,			\
	.cust_esd_check = 1,					\
	.esd_check_enable = 1,					\
	.lcm_esd_check_table[0] = {				\
		.cmd = 0x0a,					\
		.count = 1,					\
		.para_list[0] = 0x9c,				\
	},							\
	.physical_width_um = PHYSICAL_WIDTH,			\
	.physical_height_um = PHYSICAL_HEIGHT,			\
	.dsc_params = {						\
		.bdg_dsc_enable = 1,				\
		.ver = 17,					\
		.slice_mode = 1,				\
		.rgb_swap = 0,					\
		.dsc_cfg = 34,					\
		.rct_on = 1,					\
		.bit_per_channel = 8,				\
		.dsc_line_buf_depth = 9,			\
		.bp_enable = 1,					\
		.bit_per_pixel = 128,				\
		.pic_height = FRAME_HEIGHT,			\
		.pic_width = FRAME_WIDTH,			\
		.slice_height = 20,				\
		.slice_width = 540,				\
		.chunk_size = 540,				\
		.xmit_delay = (_id) == FIRE_TM_0A ? 170 : 512,				\
		.dec_delay = 526,				\
		.scale_value = 32,				\
		.increment_interval = (_id) == FIRE_TM_0A ? 113 : 488,			\
		.decrement_interval = 7,			\
		.line_bpg_offset = 12,				\
		.nfl_bpg_offset = 1294,				\
		.slice_bpg_offset = 1302,			\
		.initial_offset = 6144,				\
		.final_offset = (_id) == FIRE_TM_0A ? 7072 : 4336,				\
		.flatness_minqp = 3,				\
		.flatness_maxqp = 12,				\
		.rc_model_size = 8192,				\
		.rc_edge_factor = 6,				\
		.rc_quant_incr_limit0 = 11,			\
		.rc_quant_incr_limit1 = 11,			\
		.rc_tgt_offset_hi = 3,				\
		.rc_tgt_offset_lo = 3,				\
	},							\
	.data_rate = DATA_RATE,					\
	.dyn_fps = {						\
		.switch_en = 1,					\
		.vact_timing_fps = 90,				\
	},							\
	.dyn = {						\
		.data_rate = 750,				\
		.hbp = 14,					\
		.vfp_lp_dyn = 2526,				\
	},							\
	.lcm_index = (_id),						\
}

static_assert(ARRAY_SIZE(tm_modes) == ARRAY_SIZE(lcm_modes));

static struct mtk_panel_params tm_0a_params[] = {
	LCM_EXT_PARAMS(FIRE_TM_0A, 2260),
	LCM_EXT_PARAMS(FIRE_TM_0A, 2260),
	LCM_EXT_PARAMS(FIRE_TM_0A, 0),
	LCM_EXT_PARAMS(FIRE_TM_0A, 0),
};
static_assert(ARRAY_SIZE(tm_0a_params) == ARRAY_SIZE(lcm_modes));

static const struct fire_panel_desc tm_0a = {
	.id = FIRE_TM_0A,
	.modes = tm_modes,
	.params = tm_0a_params,
};

static struct mtk_panel_params csot_0b_params[] = {
	LCM_EXT_PARAMS(FIRE_CSOT_0B, 2200),
	LCM_EXT_PARAMS(FIRE_CSOT_0B, 2200),
	LCM_EXT_PARAMS(FIRE_CSOT_0B, 0),
	LCM_EXT_PARAMS(FIRE_CSOT_0B, 0),
};
static_assert(ARRAY_SIZE(csot_0b_params) == ARRAY_SIZE(lcm_modes));

static const struct fire_panel_desc csot_0b = {
	.id = FIRE_CSOT_0B,
	.modes = ft8720_modes,
	.params = csot_0b_params,
};

static struct mtk_panel_params csot_0c_params[] = {
	LCM_EXT_PARAMS(FIRE_CSOT_0C, 2200),
	LCM_EXT_PARAMS(FIRE_CSOT_0C, 2200),
	LCM_EXT_PARAMS(FIRE_CSOT_0C, 0),
	LCM_EXT_PARAMS(FIRE_CSOT_0C, 0),
};
static_assert(ARRAY_SIZE(csot_0c_params) == ARRAY_SIZE(lcm_modes));

static const struct fire_panel_desc csot_0c = {
	.id = FIRE_CSOT_0C,
	.modes = lcm_modes,
	.params = csot_0c_params,
};

static struct mtk_panel_params csot_0d_params[] = {
	LCM_EXT_PARAMS(FIRE_CSOT_0D, 2200),
	LCM_EXT_PARAMS(FIRE_CSOT_0D, 2200),
	LCM_EXT_PARAMS(FIRE_CSOT_0D, 0),
	LCM_EXT_PARAMS(FIRE_CSOT_0D, 0),
};
static_assert(ARRAY_SIZE(csot_0d_params) == ARRAY_SIZE(lcm_modes));

static const struct fire_panel_desc csot_0d = {
	.id = FIRE_CSOT_0D,
	.modes = lcm_modes,
	.params = csot_0d_params,
};

static int lcm_setbacklight_cmdq(void *dsi, dcs_write_gce cb,
				 void *handle, unsigned int level)
{
	struct lcm *ctx;
	char bl_tb[3] = { 0x51 };

	if (!cb)
		return -EINVAL;

	rcu_read_lock();
	ctx = rcu_dereference(fire_lcm);
	if (!ctx) {
		rcu_read_unlock();
		return -ENODEV;
	}

	level = min(level, 2047U);
	if (ctx->desc->id == FIRE_TM_0A) {
		bl_tb[1] = level >> 8;
		bl_tb[2] = level & 0xff;
	} else {
		bl_tb[1] = level >> 3;
		bl_tb[2] = level & 7;
	}
	/* DRM sends a transient zero during recovery. Keep the saved level. */
	if (level) {
		WRITE_ONCE(ctx->bl_level, level);
		schedule_work(&ctx->bl_work);
	}
	rcu_read_unlock();
	cb(dsi, handle, bl_tb, ARRAY_SIZE(bl_tb));
	return 0;
}

static int mtk_panel_ext_param_set(struct drm_panel *panel,
				   struct drm_connector *connector,
				   unsigned int mode)
{
	const struct fire_panel_desc *desc = panel_to_lcm(panel)->desc;
	struct mtk_panel_ext *ext = find_panel_ext(panel);
	struct drm_display_mode *m;
	unsigned int i = 0;
	int vrefresh;

	list_for_each_entry(m, &connector->modes, head)
		if (i++ == mode)
			break;
	if (list_entry_is_head(m, &connector->modes, head))
		return -EINVAL;

	vrefresh = drm_mode_vrefresh(m);
	for (i = 0; i < ARRAY_SIZE(lcm_modes); i++) {
		if (drm_mode_vrefresh(&desc->modes[i]) == vrefresh) {
			ext->params = &desc->params[i];
			return 0;
		}
	}
	return 1;
}

static int panel_ext_reset(struct drm_panel *panel, int on)
{
	struct lcm *ctx = panel_to_lcm(panel);

	gpiod_set_value(ctx->reset_gpio, on);
	return 0;
}

static int panel_ata_check(struct drm_panel *panel)
{
	return 1;
}

static struct mtk_panel_funcs ext_funcs = {
	.reset = panel_ext_reset,
	.set_backlight_cmdq = lcm_setbacklight_cmdq,
	.ata_check = panel_ata_check,
	.ext_param_set = mtk_panel_ext_param_set,
};

static int lcm_get_modes(struct drm_panel *panel,
			 struct drm_connector *connector)
{
	struct drm_display_mode *mode;
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(lcm_modes); i++) {
		mode = drm_mode_duplicate(connector->dev, &panel_to_lcm(panel)->desc->modes[i]);
		if (!mode)
			return -ENOMEM;
		drm_mode_set_name(mode);
		mode->type = DRM_MODE_TYPE_DRIVER;
		if (!i)
			mode->type |= DRM_MODE_TYPE_PREFERRED;
		drm_mode_probed_add(connector, mode);
	}

	connector->display_info.width_mm = PHYSICAL_WIDTH / 1000;
	connector->display_info.height_mm = PHYSICAL_HEIGHT / 1000;

	return i;
}

static const struct drm_panel_funcs lcm_drm_funcs = {
	.disable = lcm_disable,
	.unprepare = lcm_unprepare,
	.prepare = lcm_prepare,
	.enable = lcm_enable,
	.get_modes = lcm_get_modes,
};

/*
 * The DT lists every panel fire ships with; LK points the DSI endpoint
 * at the one it detected.
 */
static bool lcm_is_connected(struct device *dev)
{
	struct device_node *dsi_node, *endpoint, *remote = NULL;

	dsi_node = of_get_parent(dev->of_node);
	if (!dsi_node)
		return false;
	endpoint = of_graph_get_next_endpoint(dsi_node, NULL);
	if (endpoint) {
		remote = of_graph_get_remote_port_parent(endpoint);
		of_node_put(endpoint);
	}
	of_node_put(dsi_node);
	of_node_put(remote);

	return remote == dev->of_node;
}

static int lcm_probe(struct mipi_dsi_device *dsi)
{
	struct device *dev = &dsi->dev;
	struct lcm *ctx;
	int ret;

	if (!lcm_is_connected(dev))
		return -ENODEV;

	ctx = devm_kzalloc(dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;
	ctx->desc = device_get_match_data(dev);
	if (!ctx->desc)
		return -ENODEV;
	mutex_init(&ctx->bl_lock);
	INIT_WORK(&ctx->bl_work, fire_bl_work);

	mipi_dsi_set_drvdata(dsi, ctx);
	ctx->dev = dev;
	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_SYNC_PULSE;

	ctx->backlight = devm_of_find_backlight(dev);
	if (IS_ERR(ctx->backlight))
		return PTR_ERR(ctx->backlight);

	ret = devm_add_action_or_reset(dev, fire_bl_release, ctx);
	if (ret)
		return ret;

	/* LK leaves the panel running: keep the lines high. */
	ctx->reset_gpio = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->reset_gpio),
				     "cannot get reset gpio\n");
	ctx->biasp_gpio = devm_gpiod_get(dev, "biasp", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->biasp_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->biasp_gpio),
				     "cannot get biasp gpio\n");
	ctx->biasn_gpio = devm_gpiod_get(dev, "biasn", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->biasn_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->biasn_gpio),
				     "cannot get biasn gpio\n");

	/* LK left the panel running; mediatek_v2 skips the first prepare. */
	ctx->prepared = true;
	ctx->enabled = true;

	drm_panel_init(&ctx->panel, dev, &lcm_drm_funcs, DRM_MODE_CONNECTOR_DSI);
	drm_panel_add(&ctx->panel);

	ret = mipi_dsi_attach(dsi);
	if (ret < 0) {
		drm_panel_remove(&ctx->panel);
		return ret;
	}

	ret = mtk_panel_ext_create(dev, &ctx->desc->params[0], &ext_funcs, &ctx->panel);
	if (ret < 0) {
		mipi_dsi_detach(dsi);
		drm_panel_remove(&ctx->panel);
		return ret;
	}

	mtk_panel_tch_handle_reg(&ctx->panel);
	rcu_assign_pointer(fire_lcm, ctx);
	fire_bl_led_register(ctx);
	{
		struct backlight_properties props = {
			.type = BACKLIGHT_RAW,
			.max_brightness = 2047,
			.brightness = 1024,
		};
		struct backlight_device *bl;

		bl = devm_backlight_device_register(dev, "panel0-backlight",
						    dev, ctx, &fire_bl_ops,
						    &props);
		if (IS_ERR(bl))
			dev_warn(dev, "no panel0-backlight: %ld\n", PTR_ERR(bl));
	}
	dev_info(dev, "M19A panel index %u probed\n", ctx->desc->id);
	return 0;
}

static void lcm_remove(struct mipi_dsi_device *dsi)
{
	struct lcm *ctx = mipi_dsi_get_drvdata(dsi);
	struct mtk_panel_ctx *ext_ctx = find_panel_ctx(&ctx->panel);

	RCU_INIT_POINTER(fire_lcm, NULL);
	synchronize_rcu();
	mipi_dsi_detach(dsi);
	drm_panel_remove(&ctx->panel);
	mtk_panel_detach(ext_ctx);
	mtk_panel_remove(ext_ctx);
}

static const struct of_device_id lcm_of_match[] = {
	{ .compatible = "tm,dsi_panel_m19a_36_02_0a_dsc_vdo", .data = &tm_0a },
	{ .compatible = "csot,dsi_panel_m19a_42_03_0b_dsc_vdo", .data = &csot_0b },
	{ .compatible = "csot,dsi_panel_m19a_42_03_0c_dsc_vdo", .data = &csot_0c },
	{ .compatible = "csot,dsi_panel_m19a_42_03_0d_dsc_vdo", .data = &csot_0d },
	{ }
};
MODULE_DEVICE_TABLE(of, lcm_of_match);

static struct mipi_dsi_driver lcm_driver = {
	.probe = lcm_probe,
	.remove = lcm_remove,
	.driver = {
		.name = "dsi_panel_m19a_42_03_0d_dsc_vdo",
		.of_match_table = lcm_of_match,
	},
};
module_mipi_dsi_driver(lcm_driver);

MODULE_SOFTDEP("pre: fts_8720");
MODULE_DESCRIPTION("Xiaomi fire M19A Tianma 0a and CSOT 0b/0c/0d DSC panels");
MODULE_LICENSE("GPL");
