// SPDX-License-Identifier: GPL-2.0
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_device.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/mfd/mt6397/core.h>
#define MT6358_DCXO_CW00 0x788
#define MT6358_DCXO_CW11 0x79e
#include <linux/io.h>
#include <linux/mutex.h>

#define XO_NUMBER 7
enum xo_id { XO_SOC = 0, XO_WCN, XO_NFC, XO_CEL, XO_AUD, XO_PD, XO_EXT };
enum clk_buf_id { CLK_BUF_BB_MD = 0, CLK_BUF_CONN, CLK_BUF_NFC, CLK_BUF_RF, CLK_BUF_AUDIO, CLK_BUF_CHG, CLK_BUF_UFS };

static DEFINE_MUTEX(clk_buf_ctrl_lock);
static bool is_clkbuf_initiated;
static bool g_is_flightmode_on;
static struct regmap *clkbuf_regmap;
static void __iomem *pwrap_base;
static u32 clkbuf_cfg[XO_NUMBER] = {2, 1, 1, 2, 0, 0, 0};
static u32 clkbuf_drv[XO_NUMBER] = {1, 1, 1, 1, 1, 1, 1};
static int pmic_clk_buf_swctrl[XO_NUMBER] = {1, 0, 0, 1, 0, 0, 0};

#define DCXO_ENABLE      (pwrap_base + 0x190)

static void clkbuf_pmic_update(u32 reg, u32 mask, u32 shift, u32 val)
{
	if (!clkbuf_regmap)
		return;
	regmap_update_bits(clkbuf_regmap, reg, mask << shift, val << shift);
}

bool is_clk_buf_from_pmic(void)
{
	return true;
}
EXPORT_SYMBOL(is_clk_buf_from_pmic);

bool is_clk_buf_under_flightmode(void)
{
	return g_is_flightmode_on;
}
EXPORT_SYMBOL(is_clk_buf_under_flightmode);

void clk_buf_set_by_flightmode(bool is_flightmode_on)
{
	g_is_flightmode_on = is_flightmode_on;
	if (!clkbuf_regmap)
		return;
	if (is_flightmode_on) {
		clkbuf_pmic_update(MT6358_DCXO_CW00, 0x1, 0, 1);
	} else {
		clkbuf_pmic_update(MT6358_DCXO_CW00, 0x1, 0, 0);
		clkbuf_pmic_update(MT6358_DCXO_CW00, 0x3, 9, 0);
		clkbuf_pmic_update(MT6358_DCXO_CW00, 0x1, 11, 1);
		pmic_clk_buf_swctrl[XO_CEL] = 1;
	}
	pr_info("mtk_clkbuf: flightmode=%d DCXO_CW00 updated\n", is_flightmode_on);
}
EXPORT_SYMBOL(clk_buf_set_by_flightmode);

void clk_buf_get_swctrl_status(int *status)
{
	int i;

	if (!status)
		return;
	for (i = 0; i < 4; i++)
		status[i] = pmic_clk_buf_swctrl[i];
}
EXPORT_SYMBOL(clk_buf_get_swctrl_status);

void clk_buf_get_rf_drv_curr(void *rf_drv_curr)
{
	u32 *drv = rf_drv_curr;
	int i;

	if (!drv)
		return;
	for (i = 0; i < 4; i++)
		drv[i] = clkbuf_drv[i];
}
EXPORT_SYMBOL(clk_buf_get_rf_drv_curr);

void clk_buf_save_afc_val(unsigned int afcdac) {}
EXPORT_SYMBOL(clk_buf_save_afc_val);

void clk_buf_write_afcdac(void) {}
EXPORT_SYMBOL(clk_buf_write_afcdac);

bool clk_buf_ctrl(enum clk_buf_id id, bool onoff)
{
	mutex_lock(&clk_buf_ctrl_lock);
	if (id == CLK_BUF_CONN) {
		pmic_clk_buf_swctrl[XO_WCN] = onoff;
		if (pwrap_base) {
			u32 v = readl(DCXO_ENABLE);

			writel(onoff ? (v | 0x2) : (v & ~0x2), DCXO_ENABLE);
		}
	} else if (id == CLK_BUF_NFC) {
		pmic_clk_buf_swctrl[XO_NFC] = onoff;
	} else if (id == CLK_BUF_RF) {
		pmic_clk_buf_swctrl[XO_CEL] = onoff;
		clkbuf_pmic_update(MT6358_DCXO_CW00, 0x1, 11, onoff ? 1 : 0);
	}
	mutex_unlock(&clk_buf_ctrl_lock);
	return true;
}
EXPORT_SYMBOL(clk_buf_ctrl);

bool clk_buf_ctrl_combine(enum clk_buf_id id, bool onoff)
{
	return clk_buf_ctrl(id, onoff);
}
EXPORT_SYMBOL(clk_buf_ctrl_combine);

void clk_buf_disp_ctrl(bool onoff) {}
EXPORT_SYMBOL(clk_buf_disp_ctrl);

static int mtk_clkbuf_probe(struct platform_device *pdev)
{
	struct device_node *np = pdev->dev.of_node;
	struct device_node *pmic_np, *pwrap_np;
	struct platform_device *pmic_pdev;
	struct mt6397_chip *chip = NULL;
	u32 cw00 = 0, cw11 = 0;

	if (is_clkbuf_initiated)
		return 0;

	of_property_read_u32_array(np, "mediatek,clkbuf-config", clkbuf_cfg, XO_NUMBER);
	of_property_read_u32_array(np, "mediatek,clkbuf-driving-current", clkbuf_drv, XO_NUMBER);

	pmic_np = of_parse_phandle(np, "pmic", 0);
	if (pmic_np) {
		pmic_pdev = of_find_device_by_node(pmic_np);
		if (pmic_pdev)
			chip = dev_get_drvdata(&pmic_pdev->dev);
		of_node_put(pmic_np);
	}
	if (!chip && pdev->dev.parent)
		chip = dev_get_drvdata(pdev->dev.parent);
	if (chip)
		clkbuf_regmap = chip->regmap;

	pwrap_np = of_find_compatible_node(NULL, NULL, "mediatek,mt6768-pwrap");
	if (pwrap_np) {
		pwrap_base = of_iomap(pwrap_np, 0);
		of_node_put(pwrap_np);
	}

	if (clkbuf_regmap) {
		clkbuf_pmic_update(MT6358_DCXO_CW00, 0x3, 9, 0);
		clkbuf_pmic_update(MT6358_DCXO_CW00, 0x1, 11, 1);
		regmap_read(clkbuf_regmap, MT6358_DCXO_CW00, &cw00);
		regmap_read(clkbuf_regmap, MT6358_DCXO_CW11, &cw11);
	}

	is_clkbuf_initiated = true;
	pr_info("mtk_clkbuf: probed regmap=%p pwrap=%p cfg=[%u %u %u %u] cw00=0x%x cw11=0x%x\n",
		clkbuf_regmap, pwrap_base, clkbuf_cfg[0], clkbuf_cfg[1], clkbuf_cfg[2], clkbuf_cfg[3], cw00, cw11);
	return 0;
}

static const struct of_device_id mtk_clkbuf_of_match[] = {
	{ .compatible = "mediatek,mt6768-clkbuf" },
	{ .compatible = "mediatek,pmic_clock_buffer" },
	{}
};

static struct platform_driver mtk_clkbuf_driver = {
	.driver = {
		.name = "mtk_clkbuf_driver",
		.of_match_table = mtk_clkbuf_of_match,
	},
	.probe = mtk_clkbuf_probe,
};
builtin_platform_driver(mtk_clkbuf_driver);
