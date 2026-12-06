// SPDX-License-Identifier: GPL-2.0-only

#include <linux/math64.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm.h>
#include <linux/power_supply.h>
#include <linux/slab.h>
#include <linux/thermal.h>
#include <linux/workqueue.h>

struct mz_thermal_source {
	const char *name;
	s32 weight;
};

struct mz_virtual_thermal {
	struct thermal_zone_device *zone;
	struct delayed_work work;
	u32 sampling_ms;
	s32 compensate;
	s32 denominator;
	int temperature;
	int num_sources;
	struct mz_thermal_source sources[];
};

static DEFINE_MUTEX(mz_sample_lock);

static int mz_virtual_get_temp(void *data, int *temp)
{
	struct mz_virtual_thermal *virt = data;
	int value = READ_ONCE(virt->temperature);

	if (value == THERMAL_TEMP_INVALID)
		return -EAGAIN;

	*temp = value;
	return 0;
}

static const struct thermal_zone_of_device_ops mz_virtual_ops = {
	.get_temp = mz_virtual_get_temp,
};

static int mz_read_source(const char *name, int *temp)
{
	struct thermal_zone_device *zone;

	/* The battery zone is owned by the removable power supply driver. */
	if (!strcmp(name, "battery")) {
		struct power_supply *psy = power_supply_get_by_name(name);
		union power_supply_propval value;
		int ret;

		if (!psy)
			return -ENODEV;
		ret = power_supply_get_property(psy, POWER_SUPPLY_PROP_TEMP, &value);
		power_supply_put(psy);
		if (!ret)
			*temp = value.intval * 100;
		return ret;
	}

	zone = thermal_zone_get_zone_by_name(name);
	if (IS_ERR(zone))
		return PTR_ERR(zone);
	return thermal_zone_get_temp(zone, temp);
}

static int mz_virtual_sample(struct mz_virtual_thermal *virt, int *result)
{
	s64 sum = (s64)virt->compensate * 1000;
	int i, ret, temp;

	for (i = 0; i < virt->num_sources; i++) {
		ret = mz_read_source(virt->sources[i].name, &temp);
		if (ret)
			return ret;
		sum += (s64)virt->sources[i].weight * temp;
	}
	*result = div_s64(sum, virt->denominator);
	return 0;
}

static void mz_virtual_work(struct work_struct *work)
{
	struct mz_virtual_thermal *virt =
		container_of(to_delayed_work(work), struct mz_virtual_thermal, work);
	int temp, ret;

	mutex_lock(&mz_sample_lock);
	ret = mz_virtual_sample(virt, &temp);
	mutex_unlock(&mz_sample_lock);
	if (!ret) {
		WRITE_ONCE(virt->temperature, temp);
		thermal_zone_device_update(virt->zone, THERMAL_EVENT_TEMP_SAMPLE);
	}
	queue_delayed_work(system_freezable_wq, &virt->work,
			   msecs_to_jiffies(virt->sampling_ms));
}

static int mz_virtual_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct mz_virtual_thermal *virt;
	int count, i;

	count = of_property_count_strings(np, "sensors");
	if (count <= 0 || of_property_count_u32_elems(np, "weights") != count ||
	    of_property_count_u32_elems(np, "signs") != count)
		return dev_err_probe(dev, -EINVAL, "invalid sensor list or coefficients\n");

	virt = devm_kzalloc(dev, struct_size(virt, sources, count), GFP_KERNEL);
	if (!virt)
		return -ENOMEM;
	virt->num_sources = count;
	for (i = 0; i < count; i++) {
		struct mz_thermal_source *source = &virt->sources[i];
		u32 weight, sign;

		if (of_property_read_string_index(np, "sensors", i, &source->name) ||
		    of_property_read_u32_index(np, "weights", i, &weight) ||
		    of_property_read_u32_index(np, "signs", i, &sign) ||
		    weight > S32_MAX || sign > 1)
			return dev_err_probe(dev, -EINVAL, "invalid thermal source %d\n", i);
		source->weight = sign ? -(s32)weight : (s32)weight;
	}

	if (of_property_read_s32(np, "compensate", &virt->compensate) ||
	    of_property_read_s32(np, "denominator", &virt->denominator) ||
	    virt->denominator <= 0)
		return dev_err_probe(dev, -EINVAL, "invalid thermal coefficients\n");
	virt->sampling_ms = 1000;
	if (of_find_property(np, "sampling", NULL) &&
	    (of_property_read_u32(np, "sampling", &virt->sampling_ms) || !virt->sampling_ms))
		return dev_err_probe(dev, -EINVAL, "invalid sampling interval\n");

	virt->temperature = THERMAL_TEMP_INVALID;
	INIT_DELAYED_WORK(&virt->work, mz_virtual_work);
	virt->zone = devm_thermal_zone_of_sensor_register(dev, 0, virt, &mz_virtual_ops);
	if (IS_ERR(virt->zone))
		return dev_err_probe(dev, PTR_ERR(virt->zone), "failed to register thermal zone\n");

	platform_set_drvdata(pdev, virt);
	queue_delayed_work(system_freezable_wq, &virt->work, 0);
	return 0;
}

static int __maybe_unused mz_virtual_suspend(struct device *dev)
{
	struct mz_virtual_thermal *virt = dev_get_drvdata(dev);

	cancel_delayed_work_sync(&virt->work);
	return 0;
}

static int __maybe_unused mz_virtual_resume(struct device *dev)
{
	struct mz_virtual_thermal *virt = dev_get_drvdata(dev);

	queue_delayed_work(system_freezable_wq, &virt->work, 0);
	return 0;
}

static SIMPLE_DEV_PM_OPS(mz_virtual_pm_ops, mz_virtual_suspend, mz_virtual_resume);

static int mz_virtual_remove(struct platform_device *pdev)
{
	struct mz_virtual_thermal *virt = platform_get_drvdata(pdev);

	cancel_delayed_work_sync(&virt->work);
	return 0;
}

static const struct of_device_id mz_virtual_match[] = {
	{ .compatible = "meizu,thermal-virtual" },
	{}
};
MODULE_DEVICE_TABLE(of, mz_virtual_match);

static struct platform_driver mz_virtual_driver = {
	.probe = mz_virtual_probe,
	.remove = mz_virtual_remove,
	.driver = {
		.name = "mz-thermal-virtual",
		.of_match_table = mz_virtual_match,
		.pm = &mz_virtual_pm_ops,
	},
};
module_platform_driver(mz_virtual_driver);

MODULE_DESCRIPTION("Meizu 21 Note virtual thermal zones");
MODULE_LICENSE("GPL");
