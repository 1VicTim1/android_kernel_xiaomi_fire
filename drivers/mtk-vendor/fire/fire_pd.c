// SPDX-License-Identifier: GPL-2.0
/* The Xiaomi DT describes the connector using the legacy MTK PD binding. */
#include <linux/gpio.h>
#include <linux/i2c.h>
#include <linux/interrupt.h>
#include <linux/mutex.h>
#include <linux/of_gpio.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/property.h>
#include <linux/regmap.h>
#include <linux/usb/pd.h>
#include <linux/usb/tcpci.h>
#include <linux/usb/tcpm.h>
#include "fire_charger.h"

#define FIRE_PSY "tcpm-source-psy-fire-pd"

struct fire_pd {
	struct tcpci_data data;
	struct tcpci *port;
	struct platform_device *pdev;
	struct notifier_block nb;
	int irq;
	bool wake_irq;
};

static DEFINE_MUTEX(fire_pd_lock);
static struct fire_pd *fire_port;

/* Android sees TCPM as a second USB supply. If the charger sees no
 * input but TCPM still reports a sink, check the TCPC independently.
 * Let TCPM reread the pin and handle a missed alert or a quick replug.
 */
void fire_pd_check_unplug(void)
{
	struct power_supply *psy;
	union power_supply_propval online;
	unsigned int status;
	bool stale;

	guard(mutex)(&fire_pd_lock);
	if (!fire_port)
		return;
	psy = power_supply_get_by_name(FIRE_PSY);
	if (!psy)
		return;
	stale = !power_supply_get_property(psy, POWER_SUPPLY_PROP_ONLINE, &online) &&
		online.intval;
	power_supply_put(psy);
	if (stale && !regmap_read(fire_port->data.regmap, TCPC_POWER_STATUS, &status) &&
	    !(status & TCPC_POWER_STATUS_VBUS_PRES)) {
		pr_info_ratelimited("fire-pd: VBUS absent while TCPM online, resampling\n");
		tcpm_vbus_change(tcpci_get_tcpm_port(fire_port->port));
	}
}

static const u32 sink_pdos[] = {
	PDO_FIXED(5000, 2000, PDO_FIXED_USB_COMM),
	PDO_FIXED(9000, 2000, 0),
};

static const struct property_entry connector_props[] = {
	PROPERTY_ENTRY_STRING("power-role", "sink"),
	PROPERTY_ENTRY_STRING("data-role", "device"),
	PROPERTY_ENTRY_U32_ARRAY("sink-pdos", sink_pdos),
	PROPERTY_ENTRY_U32("op-sink-microwatt", 10000000),
	PROPERTY_ENTRY_BOOL("accessory-mode-audio"),
	{}
};

static const struct software_node pd_node = { .name = "fire-pd" };
static const struct software_node connector = {
	.name = "connector", .parent = &pd_node, .properties = connector_props,
};
static const struct software_node *pd_nodes[] = { &pd_node, &connector, NULL };

static const struct regmap_config pd_map = {
	.reg_bits = 8, .val_bits = 8, .max_register = 0xff,
};

static int fire_pd_init(struct tcpci *port, struct tcpci_data *data)
{
	/* Vendor BMC_CTRL: bandgap, VBUS detector and oscillator on. */
	return regmap_write(data->regmap, 0x90, 0x07);
}

static irqreturn_t fire_pd_irq(int irq, void *arg)
{
	struct fire_pd *pd = arg;

	return tcpci_irq(pd->port);
}

static int fire_pd_notify(struct notifier_block *nb, unsigned long event, void *arg)
{
	struct power_supply *psy = arg;

	if (event == PSY_EVENT_PROP_CHANGED && !strcmp(psy->desc->name, FIRE_PSY))
		fire_charger_pd_changed();
	return NOTIFY_OK;
}

void fire_pd_read(struct fire_charger_state *st)
{
	struct power_supply *psy = power_supply_get_by_name(FIRE_PSY);
	union power_supply_propval online, type, mv, ma;

	if (!psy)
		return;
	if (!power_supply_get_property(psy, POWER_SUPPLY_PROP_ONLINE, &online) &&
	    online.intval &&
	    !power_supply_get_property(psy, POWER_SUPPLY_PROP_USB_TYPE, &type) &&
	    !power_supply_get_property(psy, POWER_SUPPLY_PROP_VOLTAGE_NOW, &mv) &&
	    !power_supply_get_property(psy, POWER_SUPPLY_PROP_CURRENT_MAX, &ma)) {
		/* TCPM can report PPS support while using our fixed PDO. */
		st->pd = type.intval == POWER_SUPPLY_USB_TYPE_PD ||
			 type.intval == POWER_SUPPLY_USB_TYPE_PD_PPS;
		st->contract_mv = mv.intval / 1000;
		st->contract_ma = ma.intval / 1000;
		if (!st->pd && st->contract_mv == 5000 && st->contract_ma >= 1500)
			st->typec_rp = true;
	}
	power_supply_put(psy);
}

int fire_pd_start(struct i2c_client *client, struct fire_pd **result)
{
	struct device *dev = &client->dev;
	struct platform_device_info info = {
		.name = "fire-pd", .id = PLATFORM_DEVID_NONE, .parent = dev,
	};
	struct device_node *caps;
	struct fire_pd *pd;
	int gpio, ret;
	u32 pdo;

	caps = of_get_child_by_name(dev->of_node, "pd-data");
	ret = of_property_read_u32(caps, "pd,sink-pdo-data", &pdo);
	of_node_put(caps);
	if (ret || pdo != PDO_FIXED(9000, 2000, 0))
		return -ENODEV;

	gpio = of_get_named_gpio(dev->of_node, "rt1711pd,intr-gpio", 0);
	if (gpio < 0)
		return gpio;
	ret = devm_gpio_request_one(dev, gpio, GPIOF_IN, "fire-pd-alert");
	if (ret)
		return ret;
	pd = devm_kzalloc(dev, sizeof(*pd), GFP_KERNEL);
	if (!pd)
		return -ENOMEM;
	pd->irq = gpio_to_irq(gpio);
	if (pd->irq < 0)
		return pd->irq;
	pd->data.regmap = devm_regmap_init_i2c(client, &pd_map);
	if (IS_ERR(pd->data.regmap))
		return PTR_ERR(pd->data.regmap);
	pd->data.init = fire_pd_init;
	ret = software_node_register_node_group(pd_nodes);
	if (ret)
		return ret;
	info.fwnode = software_node_fwnode(&pd_node);
	pd->pdev = platform_device_register_full(&info);
	if (IS_ERR(pd->pdev)) {
		ret = PTR_ERR(pd->pdev);
		goto nodes;
	}
	pd->port = tcpci_register_port(&pd->pdev->dev, &pd->data);
	if (IS_ERR(pd->port)) {
		ret = PTR_ERR(pd->port);
		goto device;
	}
	ret = request_threaded_irq(pd->irq, NULL, fire_pd_irq,
				   IRQF_ONESHOT | IRQF_TRIGGER_LOW, "fire-pd", pd);
	if (ret)
		goto port;
	pd->nb.notifier_call = fire_pd_notify;
	ret = power_supply_reg_notifier(&pd->nb);
	if (ret) {
		free_irq(pd->irq, pd);
		goto port;
	}
	pd->wake_irq = !enable_irq_wake(pd->irq);
	if (!pd->wake_irq)
		dev_warn(dev, "TCPM alert cannot wake system\n");
	*result = pd;
	scoped_guard(mutex, &fire_pd_lock)
		fire_port = pd;
	fire_charger_pd_changed();
	dev_info(dev, "TCPM fixed sink 5V/9V up to 2A, IRQ %d\n", pd->irq);
	return 0;
port:
	tcpci_unregister_port(pd->port);
device:
	platform_device_unregister(pd->pdev);
nodes:
	software_node_unregister_node_group(pd_nodes);
	return ret;
}

void fire_pd_stop(struct fire_pd *pd)
{
	scoped_guard(mutex, &fire_pd_lock)
		fire_port = NULL;
	power_supply_unreg_notifier(&pd->nb);
	if (pd->wake_irq)
		disable_irq_wake(pd->irq);
	free_irq(pd->irq, pd);
	tcpci_unregister_port(pd->port);
	platform_device_unregister(pd->pdev);
	software_node_unregister_node_group(pd_nodes);
	fire_charger_pd_changed();
}
