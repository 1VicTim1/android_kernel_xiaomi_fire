// SPDX-License-Identifier: GPL-2.0
/* Fire MT6768 power budget. Units are mV, mA and mW. */
#include <linux/cpufreq.h>
#include <linux/of.h>
#include <linux/pm_qos.h>
#include <linux/workqueue.h>
#include "../drivers/gpu/mediatek/gpufreq/v2_legacy/include/gpufreq_v2_legacy.h"
#include "../drivers/misc/mediatek/mdpm_v1/inc/mtk_mdpm_platform_common.h"
#include "fire_pbm.h"

struct fire_cluster {
	struct cpufreq_policy *policy;
	struct freq_qos_request ceiling;
	u32 coeff;
	unsigned int power;
};

static struct fire_cluster clusters[2];
static bool md_on;
static int budget_mw, modem_mw, cpu_mw, gpu_mw;
static unsigned long expires;
static u32 resistance;
static void pbm_update(struct work_struct *work);
static DECLARE_DELAYED_WORK(pbm_work, pbm_update);

void kicker_pbm_by_md(enum pbm_kicker kicker, bool status)
{
	if (kicker != KR_MD1)
		return;
	WRITE_ONCE(md_on, status);
	if (!status)
		fire_mdpm_reset();
	mod_delayed_work(system_freezable_wq, &pbm_work, 0);
}

/* DLPT discharge equation with the MT6358 battery gauge's signed current.
 * Positive gauge current means charging. Never throttle on a stale sample.
 */
void fire_pbm_sample(int soc, int mv, int ma)
{
	int limit = 0;
	u32 r = READ_ONCE(resistance);

	if (r && soc >= 0 && soc <= 15 && mv >= 2500 && mv <= 4600 &&
	    ma >= -10000 && ma <= 0) {
		int imax = (mv - 3100) * 1000 / (int)r - ma;

		limit = clamp(imax, 1, 5500) * mv / 1000;
	}
	WRITE_ONCE(expires, jiffies + 25 * HZ);
	WRITE_ONCE(budget_mw, limit);
	mod_delayed_work(system_freezable_wq, &pbm_work, 0);
}

static bool cluster_init(struct fire_cluster *c, int cpu)
{
	struct cpufreq_policy *p;
	struct device_node *np;
	int ret;

	if (c->policy)
		return true;
	p = cpufreq_cpu_get(cpu);
	if (!p)
		return false;
	np = of_get_cpu_node(cpu, NULL);
	ret = of_property_read_u32(np, "dynamic-power-coefficient", &c->coeff);
	of_node_put(np);
	if (ret || !c->coeff || !p->freq_table ||
	    freq_qos_add_request(&p->constraints, &c->ceiling,
				 FREQ_QOS_MAX, FREQ_QOS_MAX_DEFAULT_VALUE) < 0) {
		cpufreq_cpu_put(p);
		return false;
	}
	/* Built-in Fire CPUFreq owns both policies for the system lifetime. */
	c->policy = p;
	return true;
}

static unsigned int cluster_mw(struct fire_cluster *c, unsigned int khz)
{
	return fire_cpu_mw(c->policy->cpu, khz, c->coeff) *
		cpumask_weight(c->policy->cpus);
}

static void cluster_limit(struct fire_cluster *c, unsigned int mw)
{
	struct cpufreq_frequency_table *entry;
	unsigned int khz = c->policy->cpuinfo.min_freq;

	cpufreq_for_each_valid_entry(entry, c->policy->freq_table)
		if (cluster_mw(c, entry->frequency) <= mw)
			khz = max(khz, entry->frequency);
	freq_qos_update_request(&c->ceiling, khz);
}

static void pbm_update(struct work_struct *work)
{
	int available = READ_ONCE(budget_mw);
	unsigned int cpu = 0, gpu = 0, left, to_cpu, to_gpu;
	int i;

	modem_mw = READ_ONCE(md_on) ? get_md1_power(MAX_POWER, true) : 0;
	if (!available || time_after(jiffies, READ_ONCE(expires)))
		goto release;

	cpus_read_lock();
	if (!cluster_init(&clusters[0], 0) || !cluster_init(&clusters[1], 6)) {
		cpus_read_unlock();
		goto release;
	}
	for (i = 0; i < ARRAY_SIZE(clusters); i++) {
		struct fire_cluster *c = &clusters[i];

		c->power = cluster_mw(c, READ_ONCE(c->policy->cur));
		cpu += c->power;
	}
	cpus_read_unlock();
	if (gpufreq_get_power_state() == GPU_PWR_ON)
		gpu = gpufreq_get_cur_power(TARGET_DEFAULT);
	left = max(available - modem_mw, 0);
	to_cpu = max(600U, mult_frac(left, cpu, max(cpu + gpu, 1U)));
	to_gpu = gpu ? max_t(int, 1, (int)left - (int)to_cpu) : 0;
	if (cpu) {
		for (i = 0; i < ARRAY_SIZE(clusters); i++)
			cluster_limit(&clusters[i], mult_frac(to_cpu, clusters[i].power, cpu));
	}
	gpufreq_set_limit(TARGET_DEFAULT, LIMIT_PBM, to_gpu, GPUPPM_KEEP_IDX);
	cpu_mw = to_cpu;
	gpu_mw = to_gpu;
	queue_delayed_work(system_freezable_wq, &pbm_work, msecs_to_jiffies(200));
	return;
release:
	for (i = 0; i < ARRAY_SIZE(clusters); i++)
		if (clusters[i].policy)
			freq_qos_update_request(&clusters[i].ceiling, FREQ_QOS_MAX_DEFAULT_VALUE);
	if (gpu_mw)
		gpufreq_set_limit(TARGET_DEFAULT, LIMIT_PBM, 0, GPUPPM_KEEP_IDX);
	cpu_mw = gpu_mw = 0;
}

static ssize_t budget_show(struct kobject *kobj, struct kobj_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "imix_mohm=%u battery_mw=%d md_on=%d md_mw=%d cpu_mw=%d gpu_mw=%d\n",
			  resistance, READ_ONCE(budget_mw), READ_ONCE(md_on),
			  READ_ONCE(modem_mw), READ_ONCE(cpu_mw), READ_ONCE(gpu_mw));
}
static struct kobj_attribute budget_attr = __ATTR(fire_pbm, 0444, budget_show, NULL);

static int __init fire_pbm_init(void)
{
	struct device_node *adc, *node;
	u32 r;

	adc = of_find_compatible_node(NULL, NULL, "mediatek,mt6358-auxadc");
	node = of_get_child_by_name(adc, "imix_r");
	of_node_put(adc);
	if (node && !of_property_read_u32(node, "val", &r) && r && r <= 1000)
		WRITE_ONCE(resistance, r);
	of_node_put(node);
	return sysfs_create_file(kernel_kobj, &budget_attr.attr);
}
late_initcall(fire_pbm_init);
