// SPDX-License-Identifier: GPL-2.0-only
/*
 * MediaTek MT6768 DVFSRC firmware startup
 *
 * The vendor device tree points the MSDC hosts at the DVFSRC vcore
 * regulator via "dvfsrc-vcore-supply". mtk-sd never requests that
 * supply, but fw_devlink still treats the DVFSRC node as a mandatory
 * supplier, so without a bound driver both MMC hosts defer forever and
 * first stage init cannot find its partitions.
 *
 * Bind to the DVFSRC node so its consumers can probe, and start the
 * DVFSRC the way the stock dvfsrc-opp-mt6768, mtk-dvfsrc and
 * mtk-dvfsrc-start modules do: ATF loads the SPM firmware for the DRAM
 * type, then initialises and starts the DVFSRC. The modem votes for
 * vcore/DRAM levels through it and waits for the acks while booting.
 */

#include <linux/soc/mediatek/fire-dram.h>
#include <linux/arm-smccc.h>
#include <linux/io.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/iopoll.h>
#include <linux/regulator/consumer.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/machine.h>

#define MTK_SIP_SPM_DVFSRC_INIT		0xc200022a
#define MTK_SIP_VCOREFS_CONTROL		0xc2000506
#define  VCOREFS_SMC_CMD_INIT		0
#define  VCOREFS_SMC_CMD_START		1
#define  VCOREFS_SMC_CMD_DRAM_FREQ	0x10

/* DVFSRC_SW_REQ (stock mt6768_regs): DRAM level 1:0, vcore level 3:2 */
#define DVFSRC_SW_REQ			0x4
#define  DVFSRC_SW_REQ_MAX		0xe

#define MT6768_DFS_STEPS	3
#define MT6768_SPM_AUTO		(-1)

static int spmfw_idx = MT6768_SPM_AUTO;
module_param(spmfw_idx, int, 0444);
MODULE_PARM_DESC(spmfw_idx, "MT6768 SPM firmware index (-1: auto, 0..3: override)");

/* Xiaomi 6.6 dvfsrc-opp-mt6768 and MTK_INTERNAL_SPM use the same
 * firmware IDs. At 3200 MT/s the type is essential to distinguish them.
 */
static int mt6768_spm_profile(u32 type, u32 rate)
{
	if (type == 5 && rate == 3200)
		return 0;
	if (type == 6 && rate == 3600)
		return 1;
	if (type == 6 && rate == 3200)
		return 2;
	if (type == 3 && rate == 1866)
		return 3;
	return -EINVAL;
}

static bool start = true;
module_param(start, bool, 0444);

static void mtk_dvfsrc_stub_dump(struct device *dev, void __iomem *base,
				 const char *when)
{
	if (base)
		dev_info(dev, "%s: %*ph\n", when, 0x40, base);
}

/* Nominal firmware gears, not a direct PMIC voltage measurement. */
#define DVFSRC_LEVEL		0xdc
#define MT6768_VCORE_REQ	GENMASK(3, 2)
#define MT6768_VCORE_MAX_UV	800000
#define MT6768_VCORE_IDLE_UV	700000

/* VCORE and DRAM share the AP software request register. */
static DEFINE_MUTEX(fire_req_lock);

struct mt6768_vcore {
	void __iomem *base;
	bool allow_idle;
};

static const unsigned int fire_voltages[] = {
	MT6768_VCORE_IDLE_UV, MT6768_VCORE_MAX_UV,
};

static int mt6768_vcore_get_sel(struct regulator_dev *rdev)
{
	struct mt6768_vcore *vcore = rdev_get_drvdata(rdev);
	u32 req = readl(vcore->base + DVFSRC_SW_REQ) & MT6768_VCORE_REQ;

	if (req == MT6768_VCORE_REQ)
		return 1;
	if (req == BIT(3))
		return 0;
	return -EIO;
}

static bool fire_vcore_ready(u32 level, unsigned int sel)
{
	u32 active = level >> 16;

	/* LP4X combined OPPs 0..7 use VCORE0, 8..12 use VCORE1. */
	return !(level & 0xffff) && is_power_of_2(active) &&
	       (active & (sel ? 0xff00 : 0xfff8));
}

static int mt6768_vcore_set_sel(struct regulator_dev *rdev, unsigned int sel)
{
	struct mt6768_vcore *vcore = rdev_get_drvdata(rdev);
	void __iomem *base = vcore->base;
	u32 req, level;
	int ret;

	if (sel > 1)
		return -EINVAL;

	mutex_lock(&fire_req_lock);
	req = readl(base + DVFSRC_SW_REQ);
	if (!sel && (!READ_ONCE(vcore->allow_idle) || (req & GENMASK(1, 0)))) {
		mutex_unlock(&fire_req_lock);
		return -EBUSY;
	}
	req &= ~MT6768_VCORE_REQ;
	writel(req | (sel ? MT6768_VCORE_REQ : BIT(3)), base + DVFSRC_SW_REQ);
	udelay(1);
	ret = readl_poll_timeout(base + DVFSRC_LEVEL, level,
				 fire_vcore_ready(level, sel), 5, 2000);
	if (ret) {
		writel(req | MT6768_VCORE_REQ, base + DVFSRC_SW_REQ);
		readl(base + DVFSRC_SW_REQ);
		pr_warn_ratelimited("fire-dvfs: VCORE timeout, level=%#x\n", level);
	}
	mutex_unlock(&fire_req_lock);
	return ret;
}

static const struct regulator_ops mt6768_vcore_ops = {
	.get_voltage_sel = mt6768_vcore_get_sel,
	.set_voltage_sel = mt6768_vcore_set_sel,
	.list_voltage = regulator_list_voltage_table,
};

static const struct regulator_desc mt6768_vcore_desc = {
	.name = "dvfsrc-vcore",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &mt6768_vcore_ops,
	.n_voltages = ARRAY_SIZE(fire_voltages),
	.volt_table = fire_voltages,
};

/* MT6768 gives SCP a separate vote in VCORE_REQUEST[31:30].
 * Hardware selectors 0, 2 and 3 correspond to the three DT voltages.
 */
#define FIRE_VSCP_REQ 0x48
static const unsigned int fire_vscp_uv[] = { 650000, 700000, 800000 };

static int fire_vscp_get(struct regulator_dev *rdev)
{
	void __iomem *base = rdev_get_drvdata(rdev);
	u32 level = readl(base + FIRE_VSCP_REQ) >> 30;

	return level == 1 ? -EIO : (int)(level ? level - 1 : 0);
}

static int fire_vscp_set(struct regulator_dev *rdev, unsigned int sel)
{
	void __iomem *base = rdev_get_drvdata(rdev);
	u32 old, level;
	int ret;

	if (sel >= ARRAY_SIZE(fire_vscp_uv))
		return -EINVAL;

	mutex_lock(&fire_req_lock);
	old = readl(base + FIRE_VSCP_REQ);
	writel((old & GENMASK(29, 0)) | ((sel ? sel + 1 : 0) << 30),
	       base + FIRE_VSCP_REQ);
	ret = readl_poll_timeout(base + DVFSRC_LEVEL, level,
				 sel ? fire_vcore_ready(level, sel == 2) :
				 !(level & 0xffff), 5, 2000);
	if (ret)
		writel(old, base + FIRE_VSCP_REQ);
	mutex_unlock(&fire_req_lock);
	return ret;
}

static const struct regulator_ops fire_vscp_ops = {
	.get_voltage_sel = fire_vscp_get,
	.set_voltage_sel = fire_vscp_set,
	.list_voltage = regulator_list_voltage_table,
};

static const struct regulator_desc fire_vscp_desc = {
	.name = "dvfsrc-vscp",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &fire_vscp_ops,
	.n_voltages = ARRAY_SIZE(fire_vscp_uv),
	.volt_table = fire_vscp_uv,
};

static void fire_register_vscp(struct device *dev, void __iomem *base)
{
	struct regulator_init_data init = {
		.constraints = {
			.min_uV = 650000, .max_uV = 800000, .always_on = true,
			.valid_ops_mask = REGULATOR_CHANGE_VOLTAGE,
		},
	};
	struct regulator_config cfg = {
		.dev = dev, .init_data = &init, .driver_data = base,
	};
	struct regulator_dev *rdev;

	cfg.of_node = of_get_child_by_name(dev->of_node, "dvfsrc-vscp");
	if (!cfg.of_node)
		return;
	rdev = devm_regulator_register(dev, &fire_vscp_desc, &cfg);
	of_node_put(cfg.of_node);
	if (IS_ERR(rdev))
		dev_err(dev, "VSCP registration failed: %pe\n", rdev);
}

static void mt6768_register_vcore(struct device *dev, void __iomem *base)
{
	struct regulator_init_data init = {
		.constraints = {
			.min_uV = MT6768_VCORE_IDLE_UV,
			.valid_ops_mask = REGULATOR_CHANGE_VOLTAGE,
			.max_uV = MT6768_VCORE_MAX_UV,
			.always_on = true,
		},
	};
	struct regulator_config cfg = { .dev = dev, .init_data = &init };
	struct regulator_dev *rdev;
	struct mt6768_vcore *vcore;
	struct device_node *np;
	u32 max_uv, min_uv;

	if (!IS_REACHABLE(CONFIG_REGULATOR) ||
	    (readl(base + DVFSRC_SW_REQ) & MT6768_VCORE_REQ) != MT6768_VCORE_REQ)
		return;

	np = of_get_child_by_name(dev->of_node, "dvfsrc-vcore");
	if (!np)
		return;
	if (!of_device_is_available(np) ||
	    of_property_read_u32(np, "regulator-max-microvolt", &max_uv) ||
	    of_property_read_u32(np, "regulator-min-microvolt", &min_uv) ||
	    min_uv > MT6768_VCORE_IDLE_UV || max_uv != MT6768_VCORE_MAX_UV)
		goto put_node;

	vcore = devm_kzalloc(dev, sizeof(*vcore), GFP_KERNEL);
	if (!vcore)
		goto put_node;
	vcore->base = base;
	cfg.driver_data = vcore;
	cfg.of_node = np;
	rdev = devm_regulator_register(dev, &mt6768_vcore_desc, &cfg);
	if (IS_ERR(rdev))
		dev_warn(dev, "VCORE registration failed: %pe\n", rdev);
	else {
		dev_set_drvdata(dev, vcore);
		dev_info(dev, "dvfsrc-vcore: initial AP request %d uV\n",
			 MT6768_VCORE_MAX_UV);
	}
put_node:
	of_node_put(np);
}

#if IS_BUILTIN(CONFIG_FIRE_MTK_VENDOR_DRM) && IS_BUILTIN(CONFIG_DEVFREQ_GOV_POWERSAVE) && \
	defined(CONFIG_ARM64)
#include <linux/devfreq.h>
#include <linux/pm_opp.h>
#include "../../mtk-vendor/drivers/gpu/drm/mediatek/mediatek_v2/mtk_disp_notify.h"

#define FIRE_DRAM_MASK		GENMASK(1, 0)
#define FIRE_DRAM_HIGH		3600000000UL
#define FIRE_DRAM_IDLE		2400000000UL
#define FIRE_DRAM_LOW		1534000000UL

struct fire_dram {
	struct platform_device *child;
	struct devfreq_dev_profile profile;
	struct devfreq *df;
	struct regulator *floor;
	struct mt6768_vcore *vcore;
	bool low_vote;
	struct notifier_block display;
	void __iomem *base;
	bool off;
	bool enabled;
	bool deep_idle;
#ifdef CONFIG_FIRE_ADAPTIVE_DRAM
	bool adaptive, quiet, panel_idle;
	unsigned long deadline;
	struct delayed_work settle;
#endif
};

/* MT6768 LP4X: one-hot level bits 15,14,13,11,9 select DDR OPP0. */
static bool fire_dram_high(u32 level)
{
	u32 active = level >> 16;

	return !(level & 0xffff) && is_power_of_2(active) && (active & 0xea00);
}

/* Other masters may keep DRAM higher than the AP minimum request. */
static bool fire_dram_ready(u32 level, u32 gear)
{
	u32 active = level >> 16;

	if ((level & 0xffff) || !is_power_of_2(active))
		return false;
	if (gear == 2)
		return fire_dram_high(level);
	if (gear == 1)
		return active & 0xffd0;
	return true;
}

#ifdef CONFIG_FIRE_ADAPTIVE_DRAM
/* One MT6768 DVFSRC. Lock order: owner, devfreq, shared request register.
 * A late IRQ never retains a pointer to a removable platform device.
 */
static DEFINE_MUTEX(fire_owner_lock);
static struct fire_dram *fire_owner;
static bool fire_boost;
static bool fire_underflow;

static void fire_dram_reconsider(struct fire_dram *d)
{
	lockdep_assert_held(&d->df->lock);
	d->quiet = false;
	cancel_delayed_work(&d->settle);
	if (d->adaptive && d->panel_idle && !d->off && !fire_boost &&
	    !READ_ONCE(fire_underflow)) {
		d->deadline = jiffies + msecs_to_jiffies(500);
		mod_delayed_work(system_wq, &d->settle, msecs_to_jiffies(500));
	}
	if (!d->off && update_devfreq(d->df))
		dev_warn_ratelimited(&d->child->dev, "DRAM restore failed\n");
}

static void fire_dram_settle(struct work_struct *work)
{
	struct fire_dram *d = container_of(to_delayed_work(work), struct fire_dram, settle);

	mutex_lock(&d->df->lock);
	if (d->adaptive && d->panel_idle && !d->off && !READ_ONCE(fire_boost) &&
	    !READ_ONCE(fire_underflow) && time_after_eq(jiffies, d->deadline)) {
		d->quiet = true;
		if (update_devfreq(d->df)) {
			d->quiet = false;
			d->adaptive = false;
			update_devfreq(d->df);
		}
	}
	mutex_unlock(&d->df->lock);
}

void fire_dram_panel_idle(bool idle)
{
	struct fire_dram *d;

	mutex_lock(&fire_owner_lock);
	d = fire_owner;
	if (d) {
		mutex_lock(&d->df->lock);
		if (d->adaptive && !d->off) {
			d->panel_idle = idle;
			fire_dram_reconsider(d);
		}
		mutex_unlock(&d->df->lock);
	}
	mutex_unlock(&fire_owner_lock);
}

void fire_dram_fpsgo(bool boost)
{
	struct fire_dram *d;

	mutex_lock(&fire_owner_lock);
	WRITE_ONCE(fire_boost, boost);
	d = fire_owner;
	if (d) {
		mutex_lock(&d->df->lock);
		if (d->adaptive && d->panel_idle)
			fire_dram_reconsider(d);
		mutex_unlock(&d->df->lock);
	}
	mutex_unlock(&fire_owner_lock);
}

static void fire_dram_recover(struct work_struct *work)
{
	fire_dram_panel_idle(false);
}
static DECLARE_WORK(fire_recover, fire_dram_recover);

void fire_dram_underflow(void)
{
	WRITE_ONCE(fire_underflow, true);
	schedule_work(&fire_recover);
}

static ssize_t adaptive_dram_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct fire_dram *d = dev_get_drvdata(dev);
	ssize_t ret;

	mutex_lock(&d->df->lock);
	ret = sysfs_emit(buf, "enabled=%d idle=%d quiet=%d boost=%d underflow=%d off=%d\n",
			 d->adaptive && !READ_ONCE(fire_underflow), d->panel_idle,
			 d->quiet, READ_ONCE(fire_boost), READ_ONCE(fire_underflow), d->off);
	mutex_unlock(&d->df->lock);
	return ret;
}

static ssize_t adaptive_dram_store(struct device *dev, struct device_attribute *attr,
				   const char *buf, size_t count)
{
	struct fire_dram *d = dev_get_drvdata(dev);
	bool enable;
	int ret = kstrtobool(buf, &enable);

	if (ret)
		return ret;
	mutex_lock(&d->df->lock);
	if (enable && (READ_ONCE(fire_underflow) || !d->enabled))
		ret = -EIO;
	else if (enable && (d->off || !fire_dram_high(readl(d->base + DVFSRC_LEVEL))))
		ret = -EAGAIN;
	else {
		d->adaptive = enable;
		d->panel_idle = false;
		fire_dram_reconsider(d);
	}
	mutex_unlock(&d->df->lock);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(adaptive_dram);
#endif

static int fire_set_dram(struct device *dev, unsigned long *freq)
{
	struct fire_dram *d = dev_get_drvdata(dev);
	u32 req = readl(d->base + DVFSRC_SW_REQ);
	u32 next, level, gear = 2;

	if (d->off && d->enabled && *freq <= FIRE_DRAM_IDLE) {
		gear = 1;
		if (d->deep_idle && *freq <= FIRE_DRAM_LOW)
			gear = 0;
	}

#ifdef CONFIG_FIRE_ADAPTIVE_DRAM
	if (!d->off && d->enabled && d->adaptive && d->quiet &&
	    !READ_ONCE(fire_boost) && !READ_ONCE(fire_underflow) &&
	    *freq <= FIRE_DRAM_IDLE)
		gear = 1;
#endif
	*freq = gear == 2 ? FIRE_DRAM_HIGH : gear ? FIRE_DRAM_IDLE : FIRE_DRAM_LOW;
	next = (req & ~FIRE_DRAM_MASK) | gear;
	if (next == req)
		return 0;
	writel(next, d->base + DVFSRC_SW_REQ);
	if (readl_poll_timeout(d->base + DVFSRC_LEVEL, level,
			       fire_dram_ready(level, gear), 5, 2000)) {
		writel((req & ~FIRE_DRAM_MASK) | 2, d->base + DVFSRC_SW_REQ);
		d->enabled = false;
#ifdef CONFIG_FIRE_ADAPTIVE_DRAM
		d->adaptive = false;
		d->quiet = false;
#endif
		d->deep_idle = false;
		*freq = FIRE_DRAM_HIGH;
		dev_warn(dev, "DRAM transition timeout, disabling idle mode (level=%#x)\n",
			 level);
		if (readl_poll_timeout(d->base + DVFSRC_LEVEL, level,
				       fire_dram_high(level), 5, 2000))
			return -ETIMEDOUT;
		return 0;
	}
	dev_info_ratelimited(dev, "DRAM request %lu, level=%#x\n", *freq, level);
	return 0;
}

static int fire_dram_target(struct device *dev, unsigned long *freq, u32 flags)
{
	struct fire_dram *d = dev_get_drvdata(dev);
	bool low = d->off && d->enabled && d->deep_idle &&
		   *freq <= FIRE_DRAM_LOW;
	int ret;

	/* Raise the regulator floor before requesting faster memory. */
	if (!low && d->low_vote) {
		WRITE_ONCE(d->vcore->allow_idle, false);
		ret = regulator_set_voltage(d->floor, MT6768_VCORE_MAX_UV, INT_MAX);
		if (ret) {
			dev_warn(dev, "VCORE restore failed: %d\n", ret);
			d->enabled = false;
			d->deep_idle = false;
		} else {
			d->low_vote = false;
		}
	}

	mutex_lock(&fire_req_lock);
	ret = fire_set_dram(dev, freq);
	mutex_unlock(&fire_req_lock);

	/* Drop only our vote. Other consumers can retain their 800 mV requests. */
	if (!ret && low && *freq == FIRE_DRAM_LOW && d->floor && !d->low_vote) {
		WRITE_ONCE(d->vcore->allow_idle, true);
		ret = regulator_set_voltage(d->floor, MT6768_VCORE_IDLE_UV, INT_MAX);
		if (ret) {
			WRITE_ONCE(d->vcore->allow_idle, false);
			dev_warn(dev, "VCORE idle failed: %d\n", ret);
			d->deep_idle = false;
			mutex_lock(&fire_req_lock);
			ret = fire_set_dram(dev, freq);
			mutex_unlock(&fire_req_lock);
		} else {
			d->low_vote = true;
		}
	}
	return ret;
}

static int fire_dram_blank(struct notifier_block *nb, unsigned long event, void *data)
{
	struct fire_dram *d = container_of(nb, struct fire_dram, display);
	int state;

	if (!data)
		return NOTIFY_DONE;
	state = *(int *)data;
	if (!((event == MTK_DISP_EVENT_BLANK && state == MTK_DISP_BLANK_POWERDOWN) ||
	      (event == MTK_DISP_EARLY_EVENT_BLANK && state == MTK_DISP_BLANK_UNBLANK)))
		return NOTIFY_DONE;

	mutex_lock(&d->df->lock);
#ifdef CONFIG_FIRE_ADAPTIVE_DRAM
	d->panel_idle = false;
	d->quiet = false;
	cancel_delayed_work(&d->settle);
#endif
	d->off = state == MTK_DISP_BLANK_POWERDOWN;
	update_devfreq(d->df);
	mutex_unlock(&d->df->lock);
	return NOTIFY_OK;
}

static ssize_t screen_idle_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct fire_dram *d = dev_get_drvdata(dev);
	unsigned int enabled;

	mutex_lock(&d->df->lock);
	enabled = d->deep_idle ? 2 : d->enabled;
	mutex_unlock(&d->df->lock);
	return sysfs_emit(buf, "%u\n", enabled);
}

static ssize_t screen_idle_store(struct device *dev, struct device_attribute *attr,
				 const char *buf, size_t count)
{
	struct fire_dram *d = dev_get_drvdata(dev);
	bool deep_idle = sysfs_streq(buf, "2");
	bool enable = true;
	int ret = deep_idle ? 0 : kstrtobool(buf, &enable);

	if (ret)
		return ret;
	mutex_lock(&d->df->lock);
	if (deep_idle && !d->floor) {
		ret = -ENODEV;
	} else if (enable && (d->off || !fire_dram_high(readl(d->base + DVFSRC_LEVEL)))) {
		ret = -EAGAIN;
	} else {
		d->enabled = enable;
		d->deep_idle = deep_idle;
		ret = update_devfreq(d->df);
	}
	mutex_unlock(&d->df->lock);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(screen_idle);

static ssize_t dram_level_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct fire_dram *d = dev_get_drvdata(dev);

	return sysfs_emit(buf, "request=%#x level=%#x\n",
			  readl(d->base + DVFSRC_SW_REQ), readl(d->base + DVFSRC_LEVEL));
}
static DEVICE_ATTR_RO(dram_level);

static void fire_dram_remove(void *arg)
{
	struct fire_dram *d = arg;
	struct device *dev = &d->child->dev;

#ifdef CONFIG_FIRE_ADAPTIVE_DRAM
	device_remove_file(dev, &dev_attr_adaptive_dram);
	mutex_lock(&fire_owner_lock);
	fire_owner = NULL;
	mutex_unlock(&fire_owner_lock);
	cancel_delayed_work_sync(&d->settle);
#endif
	device_remove_file(dev, &dev_attr_screen_idle);
	device_remove_file(dev, &dev_attr_dram_level);
	mtk_disp_notifier_unregister(&d->display);
	mutex_lock(&d->df->lock);
	d->enabled = false;
	update_devfreq(d->df);
	mutex_unlock(&d->df->lock);
	devfreq_remove_device(d->df);
	if (d->floor)
		regulator_put(d->floor);
	dev_pm_opp_remove_all_dynamic(dev);
	platform_device_unregister(d->child);
}

static int fire_dram_init(struct device *parent, void __iomem *base)
{
	struct fire_dram *d;
	struct mt6768_vcore *vcore = dev_get_drvdata(parent);
	struct device *dev;
	int ret;

	d = devm_kzalloc(parent, sizeof(*d), GFP_KERNEL);
	if (!d)
		return -ENOMEM;
	d->base = base;
	d->enabled = true;
	d->child = platform_device_register_data(parent, "mtk-dvfsrc-devfreq",
						 PLATFORM_DEVID_NONE, NULL, 0);
	if (IS_ERR(d->child))
		return PTR_ERR(d->child);
	dev = &d->child->dev;
	dev_set_drvdata(dev, d);
	ret = dev_pm_opp_add(dev, FIRE_DRAM_LOW, 0);
	if (ret)
		goto unregister;
	ret = dev_pm_opp_add(dev, FIRE_DRAM_IDLE, 0);
	if (ret)
		goto remove_opps;
	ret = dev_pm_opp_add(dev, FIRE_DRAM_HIGH, 0);
	if (ret)
		goto remove_opps;
	d->profile.initial_freq = FIRE_DRAM_HIGH;
	d->profile.target = fire_dram_target;
	d->df = devfreq_add_device(dev, &d->profile, DEVFREQ_GOV_POWERSAVE, NULL);
	if (IS_ERR(d->df)) {
		ret = PTR_ERR(d->df);
		goto remove_opps;
	}
	if (vcore) {
		d->floor = regulator_get_optional(dev, "dvfsrc-vcore");
		if (IS_ERR(d->floor)) {
			d->floor = NULL;
		} else if (regulator_set_voltage(d->floor, MT6768_VCORE_MAX_UV, INT_MAX)) {
			regulator_put(d->floor);
			d->floor = NULL;
		} else {
			d->vcore = vcore;
			d->deep_idle = true;
			dev_info(dev, "VCORE floor vote ready\n");
		}
	}
#ifdef CONFIG_FIRE_ADAPTIVE_DRAM
	INIT_DELAYED_WORK(&d->settle, fire_dram_settle);
#endif
	d->display.notifier_call = fire_dram_blank;
	d->display.priority = 100;
	ret = mtk_disp_notifier_register("fire-dram", &d->display);
	if (ret)
		goto remove_df;
	ret = device_create_file(dev, &dev_attr_dram_level);
	if (!ret)
		ret = device_create_file(dev, &dev_attr_screen_idle);
	if (ret) {
		fire_dram_remove(d);
		return ret;
	}
#ifdef CONFIG_FIRE_ADAPTIVE_DRAM
	mutex_lock(&fire_owner_lock);
	fire_owner = d;
	mutex_unlock(&fire_owner_lock);
	ret = device_create_file(dev, &dev_attr_adaptive_dram);
	if (ret)
		dev_warn(dev, "adaptive DRAM control unavailable: %d\n", ret);
#endif
	return devm_add_action_or_reset(parent, fire_dram_remove, d);

remove_df:
	devfreq_remove_device(d->df);
	if (d->floor)
		regulator_put(d->floor);
remove_opps:
	dev_pm_opp_remove_all_dynamic(dev);
unregister:
	platform_device_unregister(d->child);
	return ret;
}
#else
static int fire_dram_init(struct device *parent, void __iomem *base)
{
	return 0;
}
#endif

/* One MT6768 DVFSRC. Publish the initial decision even after log rollover. */
static char fire_spm_status[256];

static ssize_t spm_boot_show(struct device *dev, struct device_attribute *attr,
			     char *buf)
{
	return sysfs_emit(buf, "%s\n", fire_spm_status);
}
static DEVICE_ATTR_RO(spm_boot);

static struct attribute *fire_spm_attrs[] = {
	&dev_attr_spm_boot.attr,
	NULL,
};
ATTRIBUTE_GROUPS(fire_spm);

static int mtk_dvfsrc_stub_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct arm_smccc_res res;
	struct device_node *np;
	void __iomem *base;
	unsigned long step_rc[MT6768_DFS_STEPS] = {};
	unsigned long spm_rc, init_rc;
	int idx = spmfw_idx;
	u32 type = 0, steps[MT6768_DFS_STEPS] = {};
	unsigned int i;
	bool lp4x, have_steps, fw_ok = true;

	base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(base))
		base = NULL;
	mtk_dvfsrc_stub_dump(dev, base, "before");
	if (!start) {
		scnprintf(fire_spm_status, sizeof(fire_spm_status), "disabled");
		dev_info(dev, "using bootloader DVFSRC configuration\n");
		return 0;
	}

	/*
	 * As dvfsrc-opp-mt6768: give ATF the DRAM rate of each DFS step
	 * (freq_step, filled into the dramc node by LK) before the SPM
	 * firmware init. The modem's DSP votes for these levels.
	 */
	np = of_find_compatible_node(NULL, NULL, "mediatek,common-dramc");
	if (np)
		of_property_read_u32(np, "dram_type", &type);
	have_steps = np && !of_property_read_u32_array(np, "freq_step", steps,
						     ARRAY_SIZE(steps));
	of_node_put(np);
	have_steps = have_steps && steps[0] <= INT_MAX && steps[0] >= steps[1] &&
		     steps[1] >= steps[2] && steps[2] > 0;
	lp4x = have_steps && steps[0] == 3600 && steps[1] == 2400 && steps[2] == 1534;
	if (idx == MT6768_SPM_AUTO) {
		idx = mt6768_spm_profile(type, steps[0]);
		/* Older Fire bootloaders may only publish the known 3600 table. */
		if (!type && lp4x)
			idx = 1;
	}
	dev_info(dev, "DRAM type=%u steps=%u/%u/%u SPM=%d (%s)\n",
		 type, steps[0], steps[1], steps[2], idx,
		 spmfw_idx == MT6768_SPM_AUTO ? "auto" : "override");
	if (idx < 0 || idx > 3 || (!have_steps && spmfw_idx == MT6768_SPM_AUTO)) {
		scnprintf(fire_spm_status, sizeof(fire_spm_status),
			  "skipped type=%u steps=%u/%u/%u idx=%d",
			  type, steps[0], steps[1], steps[2], idx);
		dev_warn(dev, "unrecognized DRAM configuration, retaining bootloader settings\n");
		return 0;
	}

	/* Never submit a partial table or extra LK entries to the firmware. */
	if (have_steps) {
		for (i = 0; i < ARRAY_SIZE(steps); i++) {
			arm_smccc_smc(MTK_SIP_VCOREFS_CONTROL, VCOREFS_SMC_CMD_DRAM_FREQ,
				      i, steps[i], 0, 0, 0, 0, &res);
			step_rc[i] = res.a0;
			dev_info(dev, "dram step %u: %u (%lx)\n", i, steps[i], res.a0);
			if (res.a0)
				fw_ok = false;
		}
	}

	arm_smccc_smc(MTK_SIP_SPM_DVFSRC_INIT, 0, idx, 0, 0, 0, 0, 0, &res);
	spm_rc = res.a0;
	dev_info(dev, "spmfw init %d: %lx\n", idx, res.a0);
	if (res.a0)
		fw_ok = false;
	arm_smccc_smc(MTK_SIP_VCOREFS_CONTROL, VCOREFS_SMC_CMD_INIT, 0, 0,
		      0, 0, 0, 0, &res);
	if (res.a0)
		fw_ok = false;
	init_rc = res.a0;
	dev_info(dev, "init: %lx\n", res.a0);
	arm_smccc_smc(MTK_SIP_VCOREFS_CONTROL, VCOREFS_SMC_CMD_START, 0, 0,
		      0, 0, 0, 0, &res);
	dev_info(dev, "start: %lx\n", res.a0);
	scnprintf(fire_spm_status, sizeof(fire_spm_status),
		  "type=%u steps=%u/%u/%u idx=%d auto=%d sent=%d step_rc=%lx/%lx/%lx spm=%lx init=%lx start=%lx",
		  type, steps[0], steps[1], steps[2], idx, spmfw_idx == MT6768_SPM_AUTO,
		  have_steps, step_rc[0], step_rc[1], step_rc[2], spm_rc, init_rc, res.a0);

	/*
	 * Nothing votes for DRAM bandwidth here (the stock display and
	 * mmqos drivers do), so once the DVFSRC runs it drops DRAM and
	 * vcore when idle and the display underruns to black. Hold the top
	 * level, which is what the bootloader left running.
	 */
	if (base)
		writel(readl(base + DVFSRC_SW_REQ) | DVFSRC_SW_REQ_MAX,
		       base + DVFSRC_SW_REQ);
	mtk_dvfsrc_stub_dump(dev, base, "after");
	if (base)
		mt6768_register_vcore(dev, base);
	if (IS_ENABLED(CONFIG_FIRE_SCP_CM4) && base && fw_ok && !res.a0)
		fire_register_vscp(dev, base);
	if (base && lp4x && idx == 1 && fw_ok && !res.a0) {
		int ret = fire_dram_init(dev, base);

		if (ret)
			dev_warn(dev, "optional DRAM devfreq unavailable: %d\n", ret);
	}
	return 0;
}

static const struct of_device_id mtk_dvfsrc_stub_of_match[] = {
	{ .compatible = "mediatek,mt6768-dvfsrc" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, mtk_dvfsrc_stub_of_match);

static struct platform_driver mtk_dvfsrc_stub_driver = {
	.probe = mtk_dvfsrc_stub_probe,
	.driver = {
		.name = "mtk-dvfsrc-stub",
		.dev_groups = fire_spm_groups,
		.of_match_table = mtk_dvfsrc_stub_of_match,
		.suppress_bind_attrs = true,
	},
};
module_platform_driver(mtk_dvfsrc_stub_driver);

MODULE_DESCRIPTION("MediaTek MT6768 DVFSRC firmware startup");
MODULE_LICENSE("GPL");
