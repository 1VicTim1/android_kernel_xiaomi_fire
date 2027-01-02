// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2019 MediaTek Inc.
 */

/* fire: built in next to ccci_core, which owns ccci_debug_enable */
#define ccci_debug_enable ccci_debug_enable_auxadc
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/iio/consumer.h>
#include <linux/iio/iio.h>

#include "ccci_auxadc.h"
#include "ccci_config.h"
#include "ccci_common_config.h"
#include "ccci_core.h"
#include "ccci_debug.h"

#define TAG "ccci_adc"

static DEFINE_MUTEX(md_adc_lock);
static int adc_num;
static int adc_val = -1;
static int adc_mV = -1;

#ifdef CCCI_KMODULE_ENABLE
/*
 * for debug log:
 * 0 to disable; 1 for print to ram; 2 for print to uart
 * other value to desiable all log
 */
#ifndef CCCI_LOG_LEVEL /* for platform override */
#define CCCI_LOG_LEVEL CCCI_LOG_CRITICAL_UART
#endif
unsigned int ccci_debug_enable = CCCI_LOG_LEVEL;
#endif

static int ccci_get_adc_info(struct device *dev)
{
	struct iio_channel *md_channel;
	int ret, val, num, attempt;

	md_channel = iio_channel_get(dev, "md-channel");
	if (IS_ERR(md_channel))
		return dev_err_probe(dev, PTR_ERR(md_channel), "no MD ADC channel\n");

	/*
	 * RPC needs the calibrated 12-bit code. Derive BOOT_INFO millivolts
	 * from the same sample instead of reconstructing a code from mV.
	 */
	num = md_channel->channel->channel;
	/* A single cold-start timeout otherwise leaves BOOT_INFO and RF
	 * RPCs using the invalid sample for the lifetime of the kernel.
	 */
	for (attempt = 0; attempt < 3; attempt++) {
		if (attempt)
			msleep(20);
		ret = iio_read_channel_raw(md_channel, &val);
		if (ret != -ETIMEDOUT && ret != -EAGAIN)
			break;
	}
	iio_channel_release(md_channel);
	if (ret < 0)
		return dev_err_probe(dev, ret, "MD ADC sample failed\n");
	WRITE_ONCE(adc_num, num);
	WRITE_ONCE(adc_val, val);
	smp_store_release(&adc_mV, val * 1500 / 4096);

	pr_info("fire-auxadc: md_ch = %d, raw_val = %d[%dmV]\n",
		adc_num, adc_val, adc_mV);
	return 0;
}

int ccci_get_adc_num(void)
{
	return READ_ONCE(adc_num);
}
EXPORT_SYMBOL(ccci_get_adc_num);

int ccci_get_adc_val(void)
{
	return READ_ONCE(adc_val);
}
EXPORT_SYMBOL(ccci_get_adc_val);

int ccci_get_adc_mV(void)
{
	return smp_load_acquire(&adc_mV);
}
EXPORT_SYMBOL(ccci_get_adc_mV);

/* The built-in MD can start after a failed or deferred ADC probe.
 * Publish one sample for both BOOT_INFO and subsequent RF requests.
 */
static int ccci_ensure_adc(struct device *dev)
{
	guard(mutex)(&md_adc_lock);
	if (adc_val >= 0)
		return 0;
	return ccci_get_adc_info(dev);
}

int ccci_prepare_md_adc(void)
{
	struct device_node *node;
	struct platform_device *pdev;
	int ret;

	if (smp_load_acquire(&adc_mV) >= 0)
		return 0;
	node = of_find_compatible_node(NULL, NULL, "mediatek,md_auxadc");
	if (!node)
		return -ENODEV;
	pdev = of_find_device_by_node(node);
	of_node_put(node);
	if (!pdev)
		return -ENODEV;
	ret = ccci_ensure_adc(&pdev->dev);
	put_device(&pdev->dev);
	return ret;
}
EXPORT_SYMBOL_GPL(ccci_prepare_md_adc);

int get_auxadc_probe(struct platform_device *pdev)
{
	int ret;

	ret = ccci_ensure_adc(&pdev->dev);
	if (ret < 0) {
		CCCI_ERROR_LOG(-1, TAG, "ccci get adc info fail");
		return ret;
	}
	return 0;
}


static const struct of_device_id ccci_auxadc_of_ids[] = {
	{.compatible = "mediatek,md_auxadc"},
	{}
};


static struct platform_driver ccci_auxadc_driver = {

	.driver = {
			.name = "ccci_auxadc",
			.of_match_table = ccci_auxadc_of_ids,
	},

	.probe = get_auxadc_probe,
};

static int __init ccci_auxadc_init(void)
{
	int ret;

	ret = platform_driver_register(&ccci_auxadc_driver);
	if (ret) {
		CCCI_ERROR_LOG(-1, TAG, "ccci auxadc driver init fail %d", ret);
		return ret;
	}
	return 0;
}

static void __exit ccci_auxadc_exit(void)
{
}


module_init(ccci_auxadc_init);
module_exit(ccci_auxadc_exit);

MODULE_AUTHOR("ccci");
MODULE_DESCRIPTION("ccci auxadc driver");
MODULE_LICENSE("GPL");
