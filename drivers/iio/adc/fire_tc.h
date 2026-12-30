// SPDX-License-Identifier: GPL-2.0
/* Built into mt6577_auxadc.c for the MT6768 thermal controller. */
#include <linux/mfd/syscon.h>
#include <linux/nvmem-consumer.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/regmap.h>
#include <linux/unaligned.h>
#include <linux/thermal.h>
#include <linux/ktime.h>
#include "fire_tc_cal.h"

struct fire_tc_run {
	struct platform_device *pdev;
	void __iomem *tc;
	struct clk *clk;
	struct fire_tc_cal cal;
	int cached;
	s64 sampled;
};

#define FIRE_BUFFER GENMASK(29, 28)
#define FIRE_MUX GENMASK(2, 0)
#define FIRE_TS_CON0 0x600
#define FIRE_TS_CON1 0x604

static int fire_tc_peak(const struct fire_tc_cal *cal, const int *raw, int *out)
{
	int i, temp, peak = -40000;

	if (cal->corrected)
		return -EINVAL;
	for (i = 0; i < 8; i++) {
		if (raw[i] >= 4095 || fire_tc_temp(cal, i, raw[i], &temp) ||
		    temp < -40000 || temp > 150000)
			return -ERANGE;
		peak = max(peak, temp);
	}
	*out = peak;
	return 0;
}

/* Caller holds the ADC device lock and has checked the supplier driver. */
static int fire_tc_scan(struct device *dev, struct iio_dev *indio,
			int *samples)
{
	struct mt6577_auxadc_device *adc = iio_priv(indio);
	struct regmap *map;
	unsigned int buf, mux, check;
	int ret, r1, r2, i, raw;

	map = syscon_regmap_lookup_by_compatible("mediatek,apmixed");
	if (IS_ERR(map))
		return PTR_ERR(map);
	mutex_lock(&adc->lock);
	if ((readl(adc->reg_base + MT6577_AUXADC_CON0) |
	     readl(adc->reg_base + MT6577_AUXADC_CON1)) & BIT(11)) {
		ret = -EBUSY;
		goto unlock;
	}
	ret = regmap_read(map, FIRE_TS_CON0, &buf);
	if (ret)
		goto unlock;
	ret = regmap_read(map, FIRE_TS_CON1, &mux);
	if (ret)
		goto unlock;
	ret = regmap_update_bits(map, FIRE_TS_CON0, FIRE_BUFFER, 0);
	if (ret)
		goto restore;
	usleep_range(200, 300);
	ret = regmap_read(map, FIRE_TS_CON0, &check);
	if (ret || (check & FIRE_BUFFER)) {
		ret = ret ?: -EIO;
		goto restore;
	}
	for (i = 0; i < 8; i++) {
		ret = regmap_update_bits(map, FIRE_TS_CON1, FIRE_MUX, i);
		if (ret)
			break;
		usleep_range(200, 300);
		ret = regmap_read(map, FIRE_TS_CON1, &check);
		if (ret || (check & FIRE_MUX) != i) {
			ret = ret ?: -EIO;
			break;
		}
		raw = mt6577_auxadc_read_locked(indio, &mt6577_auxadc_iio_channels[11]);
		mt6577_auxadc_mod_reg(adc->reg_base + MT6577_AUXADC_CON1, 0, BIT(11));
		samples[i] = raw;
		if (raw < 0) {
			ret = raw;
			break;
		}
	}
restore:
	r1 = regmap_update_bits(map, FIRE_TS_CON1, FIRE_MUX, mux);
	r2 = regmap_update_bits(map, FIRE_TS_CON0, FIRE_BUFFER, buf);
	if (r1 || r2)
		dev_err_ratelimited(dev, "fire-tc restore error %d %d\n", r1, r2);
	ret = ret ?: r1 ?: r2;
unlock:
	mutex_unlock(&adc->lock);
	return ret;
}

static int fire_tc_measure(struct fire_tc_run *run, int *temp)
{
	struct platform_device *pdev = run->pdev;
	struct fire_tc_cal *cal = &run->cal;
	struct device *dev = &pdev->dev;
	struct device_node *np;
	struct platform_device *supplier;
	void __iomem *tc, *bank;
	struct clk *clk;
	int ret, i, j, samples[8] = {};
	u32 active[3], irq[3];

	tc = run->tc;
	clk = run->clk;
	np = of_find_compatible_node(NULL, NULL, "mediatek,mt6765-auxadc");
	supplier = of_find_device_by_node(np);
	of_node_put(np);
	if (!supplier)
		return -EPROBE_DEFER;
	if (!device_trylock(&supplier->dev)) {
		put_device(&supplier->dev);
		return -EAGAIN;
	}
	ret = -EPROBE_DEFER;
	if (supplier->dev.driver != &mt6577_auxadc_driver.driver ||
	    !platform_get_drvdata(supplier))
		goto out;
	ret = clk_prepare_enable(clk);
	if (ret)
		goto out;
	for (i = 0; i < 3; i++) {
		bank = tc + i * 0x100;
		active[i] = readl(bank);
		irq[i] = readl(bank + 0x0c);

	}
	if (active[0] | active[1] | active[2] | irq[0] | irq[1] | irq[2]) {
		for (i = 0; i < 3; i++) {
			bank = tc + i * 0x100;
			for (j = 0; j < (i == 2 ? 2 : 3); j++) {
				if (!(active[i] & BIT(j)) ||
				    readl(bank + 0x48 + 4 * j) != i * 3 + j)
					continue;
				samples[i * 3 + j] = readl(bank + 0x90 + 4 * j) & 0xfff;
			}
		}
	} else {
		ret = fire_tc_scan(dev, platform_get_drvdata(supplier), samples);
	}
	if (!ret)
		ret = fire_tc_peak(cal, samples, temp);
	clk_disable_unprepare(clk);
out:
	device_unlock(&supplier->dev);
	put_device(&supplier->dev);
	return ret;
}

/* Thermal core serializes get_temp and suspends the polling timer. */
static int fire_tc_get_temp(struct thermal_zone_device *tz, int *temp)
{
	struct fire_tc_run *run = thermal_zone_device_priv(tz);
	s64 now = ktime_get_boottime_ns();
	int ret;

	if (run->sampled && now - run->sampled < 250 * NSEC_PER_MSEC) {
		*temp = run->cached;
		return 0;
	}
	ret = fire_tc_measure(run, temp);
	if (ret) {
		dev_warn_ratelimited(&run->pdev->dev, "fire-tc: scan failed %d\n", ret);
		return -EAGAIN;
	}
	run->cached = *temp;
	run->sampled = now;
	return 0;
}

static bool fire_tc_bind(struct thermal_zone_device *tz, const struct thermal_trip *trip,
			 struct thermal_cooling_device *cdev, struct cooling_spec *spec)
{
	return trip->type == THERMAL_TRIP_PASSIVE &&
	       (!strcmp(cdev->type, "cpufreq-cpu0") || !strcmp(cdev->type, "cpufreq-cpu6"));
}

static const struct thermal_trip fire_die_trip = {
	.type = THERMAL_TRIP_PASSIVE, .temperature = 68000, .hysteresis = 3000,
};
static const struct thermal_zone_device_ops fire_die_ops = {
	.get_temp = fire_tc_get_temp, .should_bind = fire_tc_bind,
};
static struct thermal_zone_params fire_die_params = { .governor_name = "step_wise" };

static void fire_tc_unregister(void *data)
{
	thermal_zone_device_unregister(data);
}

/* MT6768 boot tag: LE word count followed by the devinfo array. */
static int fire_tc_tag(const u8 *tag, int len, u32 *words)
{
	u32 count;

	if (!tag || len < 4)
		return -ENOENT;
	count = get_unaligned_le32(tag);
	if (count < 115 || count > 400 || count > (len - 4) / 4)
		return -EINVAL;
	tag += 4;
	words[0] = get_unaligned_le32(tag + 100 * 4);
	words[1] = get_unaligned_le32(tag + 101 * 4);
	words[2] = get_unaligned_le32(tag + 102 * 4);
	words[3] = get_unaligned_le32(tag + 114 * 4);
	return 0;
}

static int fire_tc_boot_cal(u32 *words)
{
	const char *paths[] = { "/chosen", "/chosen@0" };
	int i, ret = -ENOENT;

	for (i = 0; i < ARRAY_SIZE(paths); i++) {
		struct device_node *np = of_find_node_by_path(paths[i]);
		const u8 *tag;
		int len = 0;

		if (!np)
			continue;
		tag = of_get_property(np, "atag,devinfo", &len);
		ret = fire_tc_tag(tag, len, words);
		of_node_put(np);
		if (ret != -ENOENT)
			break;
	}
	return ret;
}

static int fire_tc_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct thermal_zone_device *tz;
	struct resource *res;
	struct fire_tc_run *run;
	u32 w[4];
	int ret, first;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res || res->start != 0x1100b000 || resource_size(res) < 0x300)
		return -ENODEV;
	ret = fire_tc_boot_cal(w);
	if (ret)
		return dev_err_probe(dev, ret, "fire-tc: missing devinfo\n");
	run = devm_kzalloc(dev, sizeof(*run), GFP_KERNEL);
	if (!run)
		return -ENOMEM;
	ret = fire_tc_decode(&run->cal, w[0], w[1], w[2], w[3]);
	if (ret || run->cal.corrected)
		return dev_err_probe(dev, -EINVAL, "fire-tc: factory calibration required\n");
	run->pdev = pdev;
	run->tc = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(run->tc))
		return PTR_ERR(run->tc);
	run->clk = devm_clk_get(dev, "therm-main");
	if (IS_ERR(run->clk))
		return PTR_ERR(run->clk);
	ret = fire_tc_measure(run, &first);
	if (ret)
		return dev_err_probe(dev, ret == -EAGAIN ? -EPROBE_DEFER : ret,
				     "fire-tc: initial scan\n");
	tz = thermal_zone_device_register_with_trips("mtktscpu", &fire_die_trip, 1,
						    run, &fire_die_ops, &fire_die_params, 1000, 2000);
	if (IS_ERR(tz))
		return dev_err_probe(dev, PTR_ERR(tz), "fire-tc: zone registration\n");
	ret = devm_add_action_or_reset(dev, fire_tc_unregister, tz);
	if (ret)
		return ret;
	ret = thermal_zone_device_enable(tz);
	if (ret)
		return ret;
	return 0;
}

static const struct of_device_id fire_tc_ids[] = {
	{ .compatible = "mediatek,therm_ctrl" }, {}
};
static struct platform_driver fire_tc_driver = {
	.probe = fire_tc_probe,
	.driver = { .name = "fire-tc", .of_match_table = fire_tc_ids },
};
static int __init fire_tc_init(void)
{
	return platform_driver_register(&fire_tc_driver);
}
late_initcall(fire_tc_init);
