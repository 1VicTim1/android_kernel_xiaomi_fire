// SPDX-License-Identifier: GPL-2.0
#include <linux/cpufreq.h>
#include <linux/cpu_cooling.h>
#include <linux/iio/consumer.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/thermal.h>

#define FIRE_NTC_PULL_UP_MV	1800

struct fire_ntc_point {
	int temp;
	int ohm;
};

static const struct fire_ntc_point fire_ntc_table[] = {
	{ -40, 4397119 }, { -35, 3088599 }, { -30, 2197225 }, { -25, 1581881 },
	{ -20, 1151037 }, { -15, 846579 }, { -10, 628988 }, { -5, 471632 },
	{ 0, 357012 }, { 5, 272500 }, { 10, 209710 }, { 15, 162651 },
	{ 20, 127080 }, { 25, 100000 }, { 30, 79222 }, { 35, 63167 },
	{ 40, 50677 }, { 45, 40904 }, { 50, 33195 }, { 55, 27091 },
	{ 60, 22224 }, { 65, 18323 }, { 70, 15184 }, { 75, 12635 },
	{ 80, 10566 }, { 85, 8873 }, { 90, 7481 }, { 95, 6337 },
	{ 100, 5384 }, { 105, 4594 }, { 110, 3934 }, { 115, 3380 },
	{ 120, 2916 }, { 125, 2522 },
};

struct fire_ntc_desc {
	const char *channel;
	const char *zone;
	int pull_up_ohm;
};

struct fire_ntc {
	struct iio_channel *chan;
	const struct fire_ntc_desc *desc;
};

static int fire_ntc_ohm_to_mdeg(long long ohm)
{
	const struct fire_ntc_point *lo, *hi;
	unsigned int i;

	if (ohm >= fire_ntc_table[0].ohm)
		return fire_ntc_table[0].temp * 1000;

	for (i = 1; i < ARRAY_SIZE(fire_ntc_table); i++) {
		hi = &fire_ntc_table[i];
		if (ohm < hi->ohm)
			continue;
		lo = &fire_ntc_table[i - 1];
		return lo->temp * 1000 +
		       (int)div64_s64((lo->ohm - ohm) * (hi->temp - lo->temp) * 1000,
				      lo->ohm - hi->ohm);
	}
	return fire_ntc_table[ARRAY_SIZE(fire_ntc_table) - 1].temp * 1000;
}

static int fire_ntc_get_temp(struct thermal_zone_device *tz, int *temp)
{
	struct fire_ntc *ntc = thermal_zone_device_priv(tz);
	int mv, ret;

	ret = iio_read_channel_processed(ntc->chan, &mv);
	if (ret < 0)
		return ret;
	if (mv <= 0 || mv >= FIRE_NTC_PULL_UP_MV)
		return -ENODATA;

	*temp = fire_ntc_ohm_to_mdeg((long long)ntc->desc->pull_up_ohm * mv /
				     (FIRE_NTC_PULL_UP_MV - mv));
	return 0;
}

static const struct thermal_zone_device_ops fire_ntc_ops = {
	.get_temp = fire_ntc_get_temp,
};

static struct iio_channel *fire_ch1;
static struct iio_channel *fire_ch2;
static struct iio_channel *fire_ch3;
static bool fire_aliases_registered;

static int fire_alias_get_temp(struct thermal_zone_device *tz, int *temp)
{
	struct iio_channel *ch = thermal_zone_device_priv(tz);
	int mv, ret;

	if (!ch || IS_ERR(ch)) {
		*temp = 36000;
		return 0;
	}
	ret = iio_read_channel_processed(ch, &mv);
	if (ret < 0 || mv <= 0 || mv >= FIRE_NTC_PULL_UP_MV) {
		*temp = 36000;
		return 0;
	}
	*temp = fire_ntc_ohm_to_mdeg(100000LL * mv / (FIRE_NTC_PULL_UP_MV - mv));
	return 0;
}

static int fire_disabled_get_temp(struct thermal_zone_device *tz, int *temp)
{
	*temp = -127000;
	return 0;
}

static int fire_zero_get_temp(struct thermal_zone_device *tz, int *temp)
{
	*temp = 0;
	return 0;
}

static const struct thermal_trip fire_cpu_trips[] = {
	{ .temperature = 68000, .hysteresis = 3000, .type = THERMAL_TRIP_PASSIVE },
	{ .temperature = 85000, .hysteresis = 5000, .type = THERMAL_TRIP_CRITICAL },
};

static bool fire_cpu_should_bind(struct thermal_zone_device *tz,
				 const struct thermal_trip *trip,
				 struct thermal_cooling_device *cdev,
				 struct cooling_spec *spec)
{
	if (trip->type == THERMAL_TRIP_PASSIVE &&
	    strstr(cdev->type, "cpufreq")) {
		spec->upper = THERMAL_NO_LIMIT;
		spec->lower = THERMAL_NO_LIMIT;
		spec->weight = THERMAL_WEIGHT_DEFAULT;
		return true;
	}
	return false;
}

static const struct thermal_zone_device_ops fire_alias_ops = {
	.get_temp = fire_alias_get_temp,
};

static const struct thermal_zone_device_ops fire_cpu_ops = {
	.should_bind = fire_cpu_should_bind,
	.get_temp = fire_alias_get_temp,
};

static const struct thermal_zone_device_ops fire_disabled_ops = {
	.get_temp = fire_disabled_get_temp,
};

static const struct thermal_zone_device_ops fire_zero_ops = {
	.get_temp = fire_zero_get_temp,
};

static struct thermal_zone_params fire_cpu_tzp = {
	.governor_name = "step_wise",
};

static void fire_try_register_aliases(void)
{
	static const struct {
		const char *name;
		int ch_idx;
	} zones[] = {
		{ "mtktsCPU", 1 }, { "mtktsAP", 1 },
		{ "mtktspa", 1 }, { "mtktspmic", 2 }, { "mt6358tsbuck1", 2 },
		{ "mt6358tsbuck2", 2 }, { "mt6358tsbuck3", 2 },
		{ "mtktsbattery", 3 }, { "mtk-gauge", 3 },
		{ "mtktscharger", 2 }, { "mtktswmt", 3 }, { "mtktsdctm", 3 },
	};
	static const char * const chg_zones[] = {
		"mtk-master-charger", "mtk-slave-charger",
		"mtk-mst-div-chg", "mtk-slv-div-chg",
		"mtk-mst-hvdiv-chg", "mtk-slv-hvdiv-chg",
	};
	static const char * const isp_zones[] = {
		"tzimgs0", "tzimgs1", "tzimgs2", "tzimgs3", "tzimgs4",
		"tzimgs5", "tzimgs6", "tzimgs7", "tzimgs8", "tzimgs9",
		"tzimgs10", "tzimgs11", "tzimgs12",
	};
	struct thermal_zone_device *cpu_tz;
	unsigned int i;

	if (fire_aliases_registered || !fire_ch1 || !fire_ch2 || !fire_ch3)
		return;
	fire_aliases_registered = true;

	cpu_tz = thermal_zone_device_register_with_trips(
		"mtktscpu", fire_cpu_trips, ARRAY_SIZE(fire_cpu_trips),
		fire_ch1, &fire_cpu_ops, &fire_cpu_tzp, 1000, 2000);
	if (!IS_ERR(cpu_tz))
		thermal_zone_device_enable(cpu_tz);

	for (i = 0; i < ARRAY_SIZE(zones); i++) {
		struct iio_channel *ch = zones[i].ch_idx == 1 ? fire_ch1 :
					 (zones[i].ch_idx == 2 ? fire_ch2 : fire_ch3);
		struct thermal_zone_device *atz = thermal_tripless_zone_device_register(
			zones[i].name, ch, &fire_alias_ops, NULL);
		if (!IS_ERR(atz))
			thermal_zone_device_enable(atz);
	}

	for (i = 0; i < ARRAY_SIZE(chg_zones); i++) {
		struct thermal_zone_device *ctz = thermal_tripless_zone_device_register(
			chg_zones[i], NULL, &fire_zero_ops, NULL);
		if (!IS_ERR(ctz))
			thermal_zone_device_enable(ctz);
	}

	for (i = 0; i < ARRAY_SIZE(isp_zones); i++) {
		struct thermal_zone_device *itz = thermal_tripless_zone_device_register(
			isp_zones[i], NULL, &fire_disabled_ops, NULL);
		if (!IS_ERR(itz))
			thermal_zone_device_enable(itz);
	}
}


static int __init fire_thermal_cooling_init(void)
{
	struct cpufreq_policy *pol;
	int cpu;

	for_each_possible_cpu(cpu) {
		pol = cpufreq_cpu_get(cpu);
		if (!pol)
			continue;
		if (pol->cpu == cpu)
			cpufreq_cooling_register(pol);
		cpufreq_cpu_put(pol);
	}
	return 0;
}
late_initcall(fire_thermal_cooling_init);

static int fire_ntc_probe(struct platform_device *pdev)
{
	const struct fire_ntc_desc *desc = of_device_get_match_data(&pdev->dev);
	struct thermal_zone_device *tz;
	struct fire_ntc *ntc;

	if (!desc->zone)
		return 0;

	ntc = devm_kzalloc(&pdev->dev, sizeof(*ntc), GFP_KERNEL);
	if (!ntc)
		return -ENOMEM;

	ntc->chan = devm_iio_channel_get(&pdev->dev, desc->channel);
	if (IS_ERR(ntc->chan))
		return dev_err_probe(&pdev->dev, PTR_ERR(ntc->chan),
				     "no %s\n", desc->channel);

	ntc->desc = desc;
	if (!strcmp(desc->channel, "thermistor-ch1"))
		fire_ch1 = ntc->chan;
	else if (!strcmp(desc->channel, "thermistor-ch2"))
		fire_ch2 = ntc->chan;
	else if (!strcmp(desc->channel, "thermistor-ch3"))
		fire_ch3 = ntc->chan;

	tz = thermal_tripless_zone_device_register(desc->zone, ntc,
						   &fire_ntc_ops, NULL);
	if (IS_ERR(tz))
		return PTR_ERR(tz);
	platform_set_drvdata(pdev, tz);
	thermal_zone_device_enable(tz);
	fire_try_register_aliases();
	return 0;
}

static void fire_ntc_remove(struct platform_device *pdev)
{
	struct thermal_zone_device *tz = platform_get_drvdata(pdev);
	if (tz)
		thermal_zone_device_unregister(tz);
}

static const struct fire_ntc_desc fire_ntc_ch0 = {
	.channel = "thermistor-ch0", .zone = NULL, .pull_up_ohm = 100000,
};
static const struct fire_ntc_desc fire_ntc_mdpa = {
	.channel = "thermistor-ch1", .zone = "mtktsbtsmdpa", .pull_up_ohm = 100000,
};
static const struct fire_ntc_desc fire_ntc_ch2 = {
	.channel = "thermistor-ch2", .zone = "fire_ntc2", .pull_up_ohm = 100000,
};
static const struct fire_ntc_desc fire_ntc_ch3 = {
	.channel = "thermistor-ch3", .zone = "fire_ntc3", .pull_up_ohm = 100000,
};

static const struct of_device_id fire_ntc_match[] = {
	{ .compatible = "mediatek,mtboard-thermistor4", .data = &fire_ntc_ch0 },
	{ .compatible = "mediatek,mtboard-thermistor5", .data = &fire_ntc_mdpa },
	{ .compatible = "mediatek,mtboard-thermistor7", .data = &fire_ntc_ch2 },
	{ .compatible = "mediatek,mtboard-thermistor6", .data = &fire_ntc_ch3 },
	{ }
};

static struct platform_driver fire_ntc_driver = {
	.probe = fire_ntc_probe,
	.remove = fire_ntc_remove,
	.driver = {
		.name = "fire-board-thermal",
		.of_match_table = fire_ntc_match,
	},
};
module_platform_driver(fire_ntc_driver);
MODULE_LICENSE("GPL");
