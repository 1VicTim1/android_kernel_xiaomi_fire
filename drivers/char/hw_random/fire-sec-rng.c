// SPDX-License-Identifier: GPL-2.0
/*
 * MT6768 firmware RNG. Protocol from MediaTek sec-rng.c
 * Copyright (C) 2022 MediaTek Inc.
 */
#include <linux/arm-smccc.h>
#include <linux/hw_random.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>

#define FIRE_RNG_FID	0x26a
#define FIRE_RNG_SMC	ARM_SMCCC_CALL_VAL(ARM_SMCCC_FAST_CALL, ARM_SMCCC_SMC_32, \
					   ARM_SMCCC_OWNER_SIP, FIRE_RNG_FID)
#define FIRE_RNG_MAGIC	0x74726e67

struct fire_rng {
	struct hwrng rng;
	u32 previous[4];
};

/* The hwrng core serializes reads. Discard the first two blocks at probe. */
static int fire_rng_read(struct hwrng *rng, void *buf, size_t max, bool wait)
{
	struct fire_rng *priv = container_of(rng, struct fire_rng, rng);
	struct arm_smccc_res res;
	u32 data[4];
	int done = 0;

	while (max >= sizeof(data)) {
		arm_smccc_smc(FIRE_RNG_SMC, FIRE_RNG_MAGIC, 0, 0, 0, 0, 0, 0, &res);
		data[0] = res.a0;
		data[1] = res.a1;
		data[2] = res.a2;
		data[3] = res.a3;

		/* Reject unsupported calls, empty replies and stuck output. */
		if (data[0] >= (u32)-4 || !(data[0] | data[1] | data[2] | data[3]) ||
		    !memcmp(data, priv->previous, sizeof(data))) {
			memzero_explicit(data, sizeof(data));
			return done ? done : -EIO;
		}
		memcpy(priv->previous, data, sizeof(data));
		memcpy(buf + done, data, sizeof(data));
		done += sizeof(data);
		max -= sizeof(data);
	}
	memzero_explicit(data, sizeof(data));
	return done;
}

static int fire_rng_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct fire_rng *priv;
	u32 sample[8];
	const char *method;
	u16 fid, quality;
	int ret;

	if (!of_machine_is_compatible("mediatek,MT6768") ||
	    of_property_read_string(np, "methods", &method) || strcmp(method, "smc") ||
	    of_property_read_u16(np, "method-fid", &fid) || fid != FIRE_RNG_FID ||
	    of_property_read_u16(np, "quality", &quality) || !quality || quality > 1024)
		return -ENODEV;

	priv = devm_kzalloc(dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;
	priv->rng.name = "fire-sec-rng";
	priv->rng.read = fire_rng_read;
	priv->rng.quality = quality;

	ret = fire_rng_read(&priv->rng, sample, sizeof(sample), true);
	memzero_explicit(sample, sizeof(sample));
	if (ret != sizeof(sample))
		return dev_err_probe(dev, -EIO, "invalid firmware RNG response\n");

	ret = devm_hwrng_register(dev, &priv->rng);
	if (ret)
		return dev_err_probe(dev, ret, "cannot register firmware RNG\n");
	dev_info(dev, "MT6768 firmware RNG ready\n");
	return 0;
}

static const struct of_device_id fire_rng_match[] = {
	{ .compatible = "arm,sec-rng" },
	{}
};
MODULE_DEVICE_TABLE(of, fire_rng_match);

static struct platform_driver fire_rng_driver = {
	.probe = fire_rng_probe,
	.driver = {
		.name = "fire-sec-rng",
		.of_match_table = fire_rng_match,
	},
};
builtin_platform_driver(fire_rng_driver);
MODULE_LICENSE("GPL");
