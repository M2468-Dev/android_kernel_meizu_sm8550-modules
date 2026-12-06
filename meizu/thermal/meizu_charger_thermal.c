// SPDX-License-Identifier: GPL-2.0-only

#include <linux/device.h>
#include <linux/module.h>
#include <linux/notifier.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/string.h>
#include <linux/thermal.h>
#include <linux/workqueue.h>

enum meizu_charger_sensor_id {
	USB_USER,
	BATTERY_HIGH,
	BATTERY_LOW,
};

static const char * const supply_names[] = {
	[USB_USER] = "usb",
	[BATTERY_HIGH] = "battery",
	[BATTERY_LOW] = "battery",
};

struct meizu_charger_sensor {
	const char *supply_name;
	struct thermal_zone_device *zone;
	struct work_struct update_work;
};

struct meizu_charger_thermal {
	struct notifier_block notifier;
	struct meizu_charger_sensor sensors[ARRAY_SIZE(supply_names)];
};

static int meizu_charger_get_temp(void *data, int *temp)
{
	struct meizu_charger_sensor *sensor = data;
	union power_supply_propval value;
	struct power_supply *psy;
	int ret;

	psy = power_supply_get_by_name(sensor->supply_name);
	if (!psy)
		return -ENODEV;

	ret = power_supply_get_property(psy, POWER_SUPPLY_PROP_TEMP, &value);
	power_supply_put(psy);
	if (ret)
		return ret;

	/* Convert tenths of a degree Celsius to millidegrees. */
	*temp = value.intval * 100;
	return 0;
}

static const struct thermal_zone_of_device_ops meizu_charger_thermal_ops = {
	.get_temp = meizu_charger_get_temp,
};

static void meizu_charger_update_zone(struct work_struct *work)
{
	struct meizu_charger_sensor *sensor =
		container_of(work, struct meizu_charger_sensor, update_work);

	thermal_zone_device_update(sensor->zone, THERMAL_EVENT_UNSPECIFIED);
}

static int meizu_charger_supply_changed(struct notifier_block *nb,
					unsigned long event, void *data)
{
	struct meizu_charger_thermal *thermal =
		container_of(nb, struct meizu_charger_thermal, notifier);
	struct power_supply *psy = data;
	int i;

	if (event != PSY_EVENT_PROP_CHANGED)
		return NOTIFY_DONE;

	/* The 5.15 power supply notifier is atomic. GLINK reads can sleep. */
	for (i = 0; i < ARRAY_SIZE(thermal->sensors); i++) {
		struct meizu_charger_sensor *sensor = &thermal->sensors[i];

		if (!strcmp(psy->desc->name, sensor->supply_name))
			schedule_work(&sensor->update_work);
	}
	return NOTIFY_DONE;
}

static int meizu_charger_thermal_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct meizu_charger_thermal *thermal;
	int i, ret;

	thermal = devm_kzalloc(dev, sizeof(*thermal), GFP_KERNEL);
	if (!thermal)
		return -ENOMEM;

	for (i = 0; i < ARRAY_SIZE(thermal->sensors); i++) {
		struct meizu_charger_sensor *sensor = &thermal->sensors[i];

		sensor->supply_name = supply_names[i];
		INIT_WORK(&sensor->update_work, meizu_charger_update_zone);
		sensor->zone = devm_thermal_zone_of_sensor_register(dev, i, sensor,
								    &meizu_charger_thermal_ops);
		if (IS_ERR(sensor->zone))
			return dev_err_probe(dev, PTR_ERR(sensor->zone),
					     "failed to register thermal sensor %d\n", i);
	}

	thermal->notifier.notifier_call = meizu_charger_supply_changed;
	ret = power_supply_reg_notifier(&thermal->notifier);
	if (ret)
		return dev_err_probe(dev, ret, "failed to register power supply notifier\n");

	platform_set_drvdata(pdev, thermal);
	return 0;
}

static int meizu_charger_thermal_remove(struct platform_device *pdev)
{
	struct meizu_charger_thermal *thermal = platform_get_drvdata(pdev);
	int i;

	power_supply_unreg_notifier(&thermal->notifier);
	for (i = 0; i < ARRAY_SIZE(thermal->sensors); i++)
		cancel_work_sync(&thermal->sensors[i].update_work);
	return 0;
}

static const struct of_device_id meizu_charger_thermal_match[] = {
	{ .compatible = "meizu,charger_thermal" },
	{}
};
MODULE_DEVICE_TABLE(of, meizu_charger_thermal_match);

static struct platform_driver meizu_charger_thermal_driver = {
	.probe = meizu_charger_thermal_probe,
	.remove = meizu_charger_thermal_remove,
	.driver = {
		.name = "meizu-charger-thermal",
		.of_match_table = meizu_charger_thermal_match,
	},
};
module_platform_driver(meizu_charger_thermal_driver);

MODULE_DESCRIPTION("Meizu 21 Note charger thermal zone provider");
MODULE_LICENSE("GPL");
