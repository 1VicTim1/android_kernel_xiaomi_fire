// SPDX-License-Identifier: GPL-2.0
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/usb/typec.h>
#include <linux/workqueue.h>

#include "fire_charger.h"

#define TCPC_VENDOR_ID		0x00
#define TCPC_ALERT		0x10
#define TCPC_ROLE_CTRL		0x1A
#define TCPC_CC_STATUS		0x1D
#define TCPC_POWER_STATUS	0x1E
#define TCPC_COMMAND		0x23
#define TCPC_CMD_ENABLE_VBUS_DETECT	0x33
#define TCPC_CMD_LOOK4CONNECTION	0x99

#define TCPC_CC_STATUS_CC1_MASK	0x03
#define TCPC_CC_STATUS_CC2_SHIFT 2
#define TCPC_CC_STATUS_CC2_MASK	0x0C
#define TCPC_CC_STATUS_TOGGLING BIT(5)
#define TCPC_POWER_INVALID (BIT(7) | BIT(6) | BIT(4))
#define TCPC_CC_STATUS_TERM	BIT(4)
#define TCPC_POWER_VBUS_PRES	BIT(2)

struct fire_husb311 {
	struct fire_pd *pd;
	struct i2c_client *client;
	struct typec_port *port;
	struct typec_partner *partner;
	struct delayed_work poll_work;
	enum typec_orientation orientation;
	enum typec_role role;
	bool initialized;
	enum typec_pwr_opmode mode;
	enum typec_pwr_opmode candidate;
	u8 rp_cc;
};

/* TCPCI CC_STATUS codes describe Rp only when presenting Rd as a sink. */
static enum typec_pwr_opmode fire_rp_mode(int cc, int pwr)
{
	int a = cc & TCPC_CC_STATUS_CC1_MASK;
	int b = (cc & TCPC_CC_STATUS_CC2_MASK) >> TCPC_CC_STATUS_CC2_SHIFT;

	if (cc < 0 || pwr < 0 || (cc & TCPC_CC_STATUS_TOGGLING) ||
	    !(cc & TCPC_CC_STATUS_TERM) || !(pwr & TCPC_POWER_VBUS_PRES) ||
	    (pwr & TCPC_POWER_INVALID) || (!!a == !!b))
		return TYPEC_PWR_MODE_USB;

	switch (a | b) {
	case 2:
		return TYPEC_PWR_MODE_1_5A;
	case 3:
		return TYPEC_PWR_MODE_3_0A;
	default:
		return TYPEC_PWR_MODE_USB;
	}
}

static void fire_update_rp(struct fire_husb311 *chip, int cc, int pwr)
{
	enum typec_pwr_opmode mode = fire_rp_mode(cc, pwr);

	/* Require two consecutive samples to raise, drop on the first loss. */
	if (mode && cc != chip->rp_cc) {
		chip->rp_cc = cc;
		chip->candidate = mode;
		mode = TYPEC_PWR_MODE_USB;
	} else {
		chip->candidate = mode;
		if (!mode)
			chip->rp_cc = 0;
	}
	if (mode || mode != chip->mode)
		fire_charger_typec_current(mode != TYPEC_PWR_MODE_USB);
	if (mode != chip->mode) {
		chip->mode = mode;
		typec_set_pwr_opmode(chip->port, mode);
	}
}

static void fire_husb311_update(struct fire_husb311 *chip)
{
	int cc, pwr, alert;
	u8 cc1, cc2;
	enum typec_orientation orient = TYPEC_ORIENTATION_NONE;
	enum typec_role pwr_role = TYPEC_SINK;
	enum typec_data_role data_role = TYPEC_DEVICE;
	bool attached;

	alert = i2c_smbus_read_word_data(chip->client, TCPC_ALERT);
	if (alert > 0)
		i2c_smbus_write_word_data(chip->client, TCPC_ALERT, alert);

	cc = i2c_smbus_read_byte_data(chip->client, TCPC_CC_STATUS);
	pwr = i2c_smbus_read_byte_data(chip->client, TCPC_POWER_STATUS);
	fire_update_rp(chip, cc, pwr);
	if (cc < 0 || pwr < 0)
		return;

	cc1 = cc & TCPC_CC_STATUS_CC1_MASK;
	cc2 = (cc & TCPC_CC_STATUS_CC2_MASK) >> TCPC_CC_STATUS_CC2_SHIFT;

	if (cc1 && !cc2)
		orient = TYPEC_ORIENTATION_NORMAL;
	else if (cc2 && !cc1)
		orient = TYPEC_ORIENTATION_REVERSE;
	else if (cc1 && cc2)
		orient = TYPEC_ORIENTATION_NORMAL;

	attached = (cc1 != 0 || cc2 != 0 || (pwr & TCPC_POWER_VBUS_PRES));
	if (attached && !(cc & TCPC_CC_STATUS_TERM) && !(pwr & TCPC_POWER_VBUS_PRES)) {
		pwr_role = TYPEC_SOURCE;
		data_role = TYPEC_HOST;
	}

	/*
	 * Unattached DRP toggling alternates CC_STATUS 0x20/0x30.
	 * typec_set_orientation() emits a uevent even for the same value.
	 */
	if (chip->initialized && chip->orientation == orient &&
	    chip->role == pwr_role && !!chip->partner == attached)
		return;

	if (!chip->initialized || chip->orientation != orient) {
		if (typec_set_orientation(chip->port, orient))
			return;
		chip->orientation = orient;
	}
	if (!chip->initialized || chip->role != pwr_role) {
		typec_set_pwr_role(chip->port, pwr_role);
		typec_set_data_role(chip->port, data_role);
		chip->role = pwr_role;
	}
	chip->initialized = true;

	if (attached && !chip->partner) {
		struct typec_partner_desc desc = {
			.accessory = (cc1 == 3 && cc2 == 3) ?
				     TYPEC_ACCESSORY_AUDIO : TYPEC_ACCESSORY_NONE,
		};
		chip->partner = typec_register_partner(chip->port, &desc);
		if (IS_ERR(chip->partner)) {
			dev_warn_ratelimited(&chip->client->dev, "partner registration: %ld\n",
					     PTR_ERR(chip->partner));
			chip->partner = NULL;
			return;
		}
		if (pwr_role == TYPEC_SINK)
			fire_charger_attached();
	} else if (!attached && chip->partner) {
		typec_unregister_partner(chip->partner);
		chip->partner = NULL;
	}

	dev_info(&chip->client->dev, "husb311 cc=0x%02x pwr=0x%02x orient=%d\n",
		 cc, pwr, orient);
}

static void fire_husb311_poll(struct work_struct *work)
{
	struct fire_husb311 *chip = container_of(work, struct fire_husb311, poll_work.work);
	fire_husb311_update(chip);
	schedule_delayed_work(&chip->poll_work,
			      msecs_to_jiffies(chip->candidate ? 30 : 300));
}

static int fire_husb311_start(struct i2c_client *client)
{
	int ret;

	ret = i2c_smbus_write_byte_data(client, TCPC_ROLE_CTRL, 0x4a);
	if (ret < 0)
		return ret;
	/* Rp is only usable when POWER_STATUS confirms VBUS. */
	ret = i2c_smbus_write_byte_data(client, TCPC_COMMAND, TCPC_CMD_ENABLE_VBUS_DETECT);
	if (ret < 0)
		return ret;
	return i2c_smbus_write_byte_data(client, TCPC_COMMAND, TCPC_CMD_LOOK4CONNECTION);
}

static int fire_husb311_probe(struct i2c_client *client)
{
	struct fire_husb311 *chip;
	struct typec_capability cap = { };
	int vid, ret;

	vid = i2c_smbus_read_word_data(client, TCPC_VENDOR_ID);
	if (vid < 0)
		return -ENODEV;

	chip = devm_kzalloc(&client->dev, sizeof(*chip), GFP_KERNEL);
	if (!chip)
		return -ENOMEM;

	chip->client = client;
	i2c_set_clientdata(client, chip);

#if IS_BUILTIN(CONFIG_TYPEC_TCPCI) && IS_BUILTIN(CONFIG_FIRE_CHARGER)
	/* Match the controller itself, not just the shared DT compatible. */
	if (vid == 0x2e99 && i2c_smbus_read_word_data(client, 0x02) == 0x0311) {
		ret = fire_pd_start(client, &chip->pd);
		if (!ret || ret == -EPROBE_DEFER)
			return ret;
		dev_warn(&client->dev, "TCPM unavailable (%d), using CC detection\n", ret);
	}
#endif
	cap.type = TYPEC_PORT_DRP;
	cap.data = TYPEC_PORT_DRD;
	cap.revision = 0x0120;
	cap.prefer_role = TYPEC_SINK;
	cap.accessory[0] = TYPEC_ACCESSORY_AUDIO;
	cap.fwnode = dev_fwnode(&client->dev);

	chip->port = typec_register_port(&client->dev, &cap);
	if (IS_ERR(chip->port))
		return PTR_ERR(chip->port);

	ret = fire_husb311_start(client);
	if (ret < 0) {
		typec_unregister_port(chip->port);
		return dev_err_probe(&client->dev, ret, "Type-C detection setup failed\n");
	}

	INIT_DELAYED_WORK(&chip->poll_work, fire_husb311_poll);
	fire_husb311_update(chip);
	schedule_delayed_work(&chip->poll_work,
			      msecs_to_jiffies(chip->candidate ? 30 : 300));

	dev_info(&client->dev, "HUSB311 Type-C port registered (vid=0x%04x)\n", vid);
	return 0;
}

static void fire_husb311_remove(struct i2c_client *client)
{
	struct fire_husb311 *chip = i2c_get_clientdata(client);

#if IS_BUILTIN(CONFIG_TYPEC_TCPCI) && IS_BUILTIN(CONFIG_FIRE_CHARGER)
	if (chip->pd) {
		fire_pd_stop(chip->pd);
		return;
	}
#endif
	cancel_delayed_work_sync(&chip->poll_work);
	fire_charger_typec_current(false);
	if (chip->partner)
		typec_unregister_partner(chip->partner);
	typec_unregister_port(chip->port);
}

static const struct of_device_id fire_husb311_match[] = {
	{ .compatible = "mediatek,usb_type_c" },
	{ }
};
MODULE_DEVICE_TABLE(of, fire_husb311_match);

static struct i2c_driver fire_husb311_driver = {
	.driver = {
		.name = "fire-husb311",
		.of_match_table = fire_husb311_match,
	},
	.probe = fire_husb311_probe,
	.remove = fire_husb311_remove,
};
module_i2c_driver(fire_husb311_driver);
MODULE_LICENSE("GPL");
