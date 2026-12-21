// SPDX-License-Identifier: GPL-2.0
#include <linux/device.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/of.h>
#include <linux/clk.h>
#include <dt-bindings/clock/mediatek,mt6768-clk.h>
#include "ccci_config.h"
#include "ccci_common_config.h"
#include "ccci_core.h"
#include "ccci_debug.h"

#define TAG "ccci_md_clk"

static int __init md_clk_init(void)
{
	struct device_node *np;
	struct of_phandle_args clkspec;
	struct clk *clk_aes, *clk_mdtemp;
	int ret;

	np = of_find_compatible_node(NULL, NULL, "mediatek,mt6768-infracfg_ao");
	if (!np)
		np = of_find_compatible_node(NULL, NULL, "mediatek,infracfg_ao");
	if (!np) {
		CCCI_ERROR_LOG(-1, TAG, "mt6768-infracfg node not found\n");
		return -ENODEV;
	}

	clkspec.np = np;
	clkspec.args_count = 1;

	clkspec.args[0] = CLK_INFRA_AES_TOP0_BCLK;
	clk_aes = of_clk_get_from_provider(&clkspec);
	if (!IS_ERR(clk_aes)) {
		ret = clk_prepare_enable(clk_aes);
		CCCI_NORMAL_LOG(-1, TAG, "en ifr_aes (CLK_INFRA_AES_TOP0_BCLK) ret=%d\n", ret);
	} else {
		CCCI_ERROR_LOG(-1, TAG, "get ifr_aes err=%ld\n", PTR_ERR(clk_aes));
	}

	clkspec.args[0] = CLK_INFRA_MODEM_TEMP_SHARE;
	clk_mdtemp = of_clk_get_from_provider(&clkspec);
	if (!IS_ERR(clk_mdtemp)) {
		ret = clk_prepare_enable(clk_mdtemp);
		CCCI_NORMAL_LOG(-1, TAG, "en ifr_mdtemp (CLK_INFRA_MODEM_TEMP_SHARE) ret=%d\n", ret);
	} else {
		CCCI_ERROR_LOG(-1, TAG, "get ifr_mdtemp err=%ld\n", PTR_ERR(clk_mdtemp));
	}

	of_node_put(np);
	return 0;
}
late_initcall(md_clk_init);
