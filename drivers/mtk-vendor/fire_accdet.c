// SPDX-License-Identifier: GPL-2.0
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/input.h>
#include <linux/ioctl.h>
#include <linux/mfd/mt6397/core.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/workqueue.h>

#define TOP_CKPDN_CON0		0x010C
#define AUD_TOP_CKPDN_CON0	0x220C
#define AUD_TOP_RST_CON0	0x2220
#define AUDENC_ANA_CON6		0x2394
#define AUDENC_ANA_CON10	0x239C
#define AUDENC_ANA_CON11	0x239E

#define ACCDET_CTRL		0x250A
#define ACCDET_STATE_SWCTRL	0x250C
#define ACCDET_PWM_WIDTH	0x250E
#define ACCDET_PWM_THRESH	0x2510
#define ACCDET_EN_DELAY_NUM	0x2512
#define ACCDET_DEBOUNCE0	0x2514
#define ACCDET_DEBOUNCE1	0x2516
#define ACCDET_DEBOUNCE2	0x2518
#define ACCDET_DEBOUNCE3	0x251A
#define ACCDET_DEBOUNCE4	0x251C
#define ACCDET_IRQ_STS		0x2520
#define ACCDET_STATE_RG		0x2524
#define ACCDET_EINT0_CTL	0x2526
#define ACCDET_EINT0_STATE	0x252C
#define ACCDET_HW_MODE_DFF	0x2538

#define ACCDET_IOC_MAGIC	'A'
#define ACCDET_INIT		_IO(ACCDET_IOC_MAGIC, 0)
#define SET_CALL_STATE		_IO(ACCDET_IOC_MAGIC, 1)
#define GET_BUTTON_STATUS	_IO(ACCDET_IOC_MAGIC, 2)

struct fire_accdet {
	struct device *dev;
	struct regmap *regmap;
	struct input_dev *input;
	struct class *switch_class;
	struct device *h2w_dev;
	struct delayed_work poll_work;
	int last_state;
	int pending_state;
	int stable_ticks;
	u32 eint_pol;
	u32 mic_vol;
	u32 mic_mode;
};

static ssize_t name_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "h2w\n");
}

static ssize_t h2w_state_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct fire_accdet *ad = dev_get_drvdata(dev);
	int state = READ_ONCE(ad->last_state);

	return sysfs_emit(buf, "%d\n", max(state, 0));
}

static DEVICE_ATTR_RO(name);
static DEVICE_ATTR(state, 0444, h2w_state_show, NULL);

/* The MediaTek audio HAL reads the driver's state when connecting a port.
 * Fire has one analog jack. Publish its debounced h2w value before EV_SW.
 */
static int fire_jack_state;

static ssize_t state_show(struct device_driver *drv, char *buf)
{
	return sysfs_emit(buf, "%d\n", READ_ONCE(fire_jack_state));
}
static DRIVER_ATTR_RO(state);

static struct attribute *fire_accdet_attrs[] = {
	&driver_attr_state.attr,
	NULL,
};
ATTRIBUTE_GROUPS(fire_accdet);

static struct attribute *h2w_attrs[] = {
	&dev_attr_name.attr,
	&dev_attr_state.attr,
	NULL,
};
ATTRIBUTE_GROUPS(h2w);

static long fire_accdet_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	switch (cmd) {
	case ACCDET_INIT:
	case SET_CALL_STATE:
	case GET_BUTTON_STATUS:
		return 0;
	default:
		return -ENOTTY;
	}
}

static const struct file_operations fire_accdet_fops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = fire_accdet_ioctl,
	.compat_ioctl = fire_accdet_ioctl,
};

static struct miscdevice fire_accdet_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "accdet",
	.fops = &fire_accdet_fops,
	.mode = 0666,
};

static u32 accdet_read(struct fire_accdet *ad, u32 reg)
{
	u32 val = 0;
	regmap_read(ad->regmap, reg, &val);
	return val;
}

static void accdet_write(struct fire_accdet *ad, u32 reg, u32 val)
{
	regmap_write(ad->regmap, reg, val);
}

static void fire_accdet_hw_init(struct fire_accdet *ad)
{
	u32 reg;

	regmap_update_bits(ad->regmap, TOP_CKPDN_CON0, BIT(15), 0);
	regmap_update_bits(ad->regmap, AUD_TOP_CKPDN_CON0, BIT(0), 0);

	regmap_update_bits(ad->regmap, AUD_TOP_RST_CON0, BIT(1), BIT(1));
	udelay(10);
	regmap_update_bits(ad->regmap, AUD_TOP_RST_CON0, BIT(1), 0);

	accdet_write(ad, ACCDET_PWM_WIDTH, 0x0500);
	accdet_write(ad, ACCDET_PWM_THRESH, 0x0500);
	accdet_write(ad, ACCDET_EN_DELAY_NUM, (0x01 << 15) | 0x01f4);
	accdet_write(ad, ACCDET_DEBOUNCE0, 0x0800);
	accdet_write(ad, ACCDET_DEBOUNCE1, 0x0800);
	accdet_write(ad, ACCDET_DEBOUNCE2, 0x0020);
	accdet_write(ad, ACCDET_DEBOUNCE3, 0x0020);
	accdet_write(ad, ACCDET_DEBOUNCE4, 0x0042);

	reg = accdet_read(ad, AUDENC_ANA_CON10);
	accdet_write(ad, AUDENC_ANA_CON10, reg | ((ad->mic_vol & 0x7) << 4) | BIT(2));

	reg = accdet_read(ad, AUDENC_ANA_CON11);
	accdet_write(ad, AUDENC_ANA_CON11, (reg & ~0x0887) | 0x0007);

	reg = accdet_read(ad, AUDENC_ANA_CON6);
	accdet_write(ad, AUDENC_ANA_CON6, reg | BIT(5) | BIT(6));

	reg = accdet_read(ad, ACCDET_EINT0_CTL);
	reg &= ~((0x07 << 8) | (0x03 << 12) | (0x0F << 3));
	reg |= (0x06 << 8) | (0x02 << 12) | (0x0C << 3);
	accdet_write(ad, ACCDET_EINT0_CTL, reg);

	reg = accdet_read(ad, ACCDET_STATE_SWCTRL);
	accdet_write(ad, ACCDET_STATE_SWCTRL, reg | BIT(3) | BIT(11) | 0x07 | (0x07 << 8));

	accdet_write(ad, ACCDET_HW_MODE_DFF, BIT(2) | BIT(3) | (0x03 << 14));
	accdet_write(ad, ACCDET_CTRL, BIT(0) | BIT(2));
}

static void fire_accdet_report_h2w(struct fire_accdet *ad, int state)
{
	char name_buf[] = "SWITCH_NAME=h2w";
	char state_buf[24];
	char *envp[3] = { name_buf, state_buf, NULL };

	/* Report one coherent jack state to Android InputReader as well as h2w. */
	input_report_switch(ad->input, SW_HEADPHONE_INSERT, state != 0);
	input_report_switch(ad->input, SW_MICROPHONE_INSERT, state == 1);
	input_sync(ad->input);

	if (ad->h2w_dev) {
		snprintf(state_buf, sizeof(state_buf), "SWITCH_STATE=%d", state);
		kobject_uevent_env(&ad->h2w_dev->kobj, KOBJ_CHANGE, envp);
	}
}

static void fire_accdet_poll(struct work_struct *work)
{
	struct fire_accdet *ad = container_of(work, struct fire_accdet, poll_work.work);
	u32 state_rg, irq_sts, cur_ab;
	int raw_state;

	if (regmap_read(ad->regmap, ACCDET_STATE_RG, &state_rg) ||
	    regmap_read(ad->regmap, ACCDET_IRQ_STS, &irq_sts))
		goto reschedule;
	cur_ab = (state_rg >> 6) & 0x03;

	if (irq_sts & 0x0D) {
		accdet_write(ad, ACCDET_IRQ_STS, irq_sts | (0x0D << 8));
		udelay(5);
		accdet_write(ad, ACCDET_IRQ_STS, irq_sts & ~(0x0D << 8));
	}

	if (cur_ab == 0x00)
		raw_state = 1;
	else if (cur_ab == 0x01)
		raw_state = 2;
	else
		raw_state = 0;

	if (raw_state == ad->pending_state) {
		if (ad->stable_ticks < 2)
			ad->stable_ticks++;
	} else {
		ad->pending_state = raw_state;
		ad->stable_ticks = 0;
	}

	if (ad->stable_ticks >= 2 && raw_state != ad->last_state) {
		WRITE_ONCE(fire_jack_state, raw_state);
		WRITE_ONCE(ad->last_state, raw_state);
		dev_info(ad->dev, "h2w state -> %d (state_rg=0x%x)\n", raw_state, state_rg);
		fire_accdet_report_h2w(ad, raw_state);
	}

reschedule:
	schedule_delayed_work(&ad->poll_work, msecs_to_jiffies(200));
}

static int fire_accdet_probe(struct platform_device *pdev)
{
	struct mt6397_chip *chip = dev_get_drvdata(pdev->dev.parent);
	struct fire_accdet *ad;
	int ret;

	ad = devm_kzalloc(&pdev->dev, sizeof(*ad), GFP_KERNEL);
	if (!ad)
		return -ENOMEM;

	ad->dev = &pdev->dev;
	ad->regmap = chip ? chip->regmap : NULL;
	if (!ad->regmap)
		return -ENODEV;

	ad->eint_pol = 8;
	ad->mic_vol = 7;
	ad->mic_mode = 1;
	of_property_read_u32(pdev->dev.of_node, "headset-eint-level-pol", &ad->eint_pol);
	of_property_read_u32(pdev->dev.of_node, "accdet-mic-vol", &ad->mic_vol);
	of_property_read_u32(pdev->dev.of_node, "accdet-mic-mode", &ad->mic_mode);

	ad->input = devm_input_allocate_device(&pdev->dev);
	if (!ad->input)
		return -ENOMEM;

	ad->input->name = "mtk-kpd";
	ad->input->id.bustype = BUS_HOST;
	input_set_capability(ad->input, EV_SW, SW_HEADPHONE_INSERT);
	input_set_capability(ad->input, EV_SW, SW_MICROPHONE_INSERT);
	input_set_capability(ad->input, EV_KEY, KEY_MEDIA);
	input_set_capability(ad->input, EV_KEY, KEY_VOLUMEUP);
	input_set_capability(ad->input, EV_KEY, KEY_VOLUMEDOWN);

	ret = input_register_device(ad->input);
	if (ret)
		return ret;

	ret = misc_register(&fire_accdet_misc);
	if (ret)
		return dev_err_probe(ad->dev, ret, "cannot register accdet\n");

	ad->switch_class = class_create("switch");
	if (!IS_ERR(ad->switch_class)) {
		ad->h2w_dev = device_create_with_groups(ad->switch_class, NULL,
							MKDEV(0, 0), ad,
							h2w_groups, "h2w");
		if (IS_ERR(ad->h2w_dev))
			ad->h2w_dev = NULL;
	}

	ad->last_state = -1;
	ad->pending_state = -1;
	platform_set_drvdata(pdev, ad);

	fire_accdet_hw_init(ad);
	INIT_DELAYED_WORK(&ad->poll_work, fire_accdet_poll);
	schedule_delayed_work(&ad->poll_work, msecs_to_jiffies(200));

	dev_info(&pdev->dev, "mt6358-accdet initialized\n");
	return 0;
}

static void fire_accdet_remove(struct platform_device *pdev)
{
	struct fire_accdet *ad = platform_get_drvdata(pdev);
	cancel_delayed_work_sync(&ad->poll_work);
	WRITE_ONCE(fire_jack_state, 0);
	if (ad->h2w_dev)
		device_unregister(ad->h2w_dev);
	if (!IS_ERR_OR_NULL(ad->switch_class))
		class_destroy(ad->switch_class);
	misc_deregister(&fire_accdet_misc);
}

static const struct of_device_id fire_accdet_match[] = {
	{ .compatible = "mediatek,mt6358-accdet" },
	{ }
};
MODULE_DEVICE_TABLE(of, fire_accdet_match);

static const struct platform_device_id fire_accdet_ids[] = {
	{ "mt6358-accdet" },
	{ }
};
MODULE_DEVICE_TABLE(platform, fire_accdet_ids);

static struct platform_driver fire_accdet_driver = {
	.id_table = fire_accdet_ids,
	.probe = fire_accdet_probe,
	.remove = fire_accdet_remove,
	.driver = {
		.name = "pmic-codec-accdet",
		.groups = fire_accdet_groups,
		.of_match_table = fire_accdet_match,
	},
};
module_platform_driver(fire_accdet_driver);
MODULE_LICENSE("GPL");
