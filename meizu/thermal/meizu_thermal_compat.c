// SPDX-License-Identifier: GPL-2.0-only

#include <linux/device.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/string.h>
#include <linux/thermal.h>
#include <soc/qcom/dcvs.h>

struct meizu_cooling_device {
	const char *name;
	unsigned long max_state;
	unsigned long state;
	int (*set_level)(unsigned int level);
	struct thermal_cooling_device *cdev;
};

static struct meizu_cooling_device cooling_devices[] = {
	/* Stock thermal-engine-v2 sends DCVS requests to cooling_device0. */
	{
		.name = "thermal-dcvs",
		.max_state = MEIZU_DCVS_MAX_LEVEL,
#ifdef CONFIG_MEIZU_THERMAL_DCVS
		.set_level = qcom_dcvs_set_thermal_level,
#endif
	},
	{ .name = "thermal-boost", .max_state = 16, .state = 1 },
};

static int meizu_get_max_state(struct thermal_cooling_device *cdev, unsigned long *state)
{
	struct meizu_cooling_device *cooling = cdev->devdata;

	*state = cooling->max_state;
	return 0;
}

static int meizu_get_cur_state(struct thermal_cooling_device *cdev, unsigned long *state)
{
	struct meizu_cooling_device *cooling = cdev->devdata;

	*state = READ_ONCE(cooling->state);
	return 0;
}

static int meizu_set_cur_state(struct thermal_cooling_device *cdev, unsigned long state)
{
	struct meizu_cooling_device *cooling = cdev->devdata;
	int ret;

	if (state > cooling->max_state)
		return -EINVAL;
	if (cooling->set_level) {
		ret = cooling->set_level(state);
		if (ret)
			return ret;
	}
	WRITE_ONCE(cooling->state, state);
	return 0;
}

static const struct thermal_cooling_device_ops meizu_cooling_ops = {
	.get_max_state = meizu_get_max_state,
	.get_cur_state = meizu_get_cur_state,
	.set_cur_state = meizu_set_cur_state,
};

static struct class *meizu_class;
static struct device *thermal_log;
static struct device *cpu_temp;
static DEFINE_MUTEX(scene_lock);
static char thermal_scene[32];

static ssize_t scene_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	ssize_t len;

	mutex_lock(&scene_lock);
	len = sysfs_emit(buf, "%s\n", thermal_scene);
	mutex_unlock(&scene_lock);
	return len;
}

static ssize_t scene_store(struct device *dev, struct device_attribute *attr,
			   const char *buf, size_t count)
{
	size_t len = strnlen(buf, count);

	if (len && buf[len - 1] == '\n')
		len--;
	if (len >= sizeof(thermal_scene))
		return -E2BIG;

	mutex_lock(&scene_lock);
	memcpy(thermal_scene, buf, len);
	thermal_scene[len] = '\0';
	mutex_unlock(&scene_lock);
	return count;
}
static DEVICE_ATTR_RW(scene);

static struct attribute *thermal_log_attrs[] = {
	&dev_attr_scene.attr,
	NULL,
};
ATTRIBUTE_GROUPS(thermal_log);

static ssize_t temp_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct thermal_zone_device *zone;
	int temp, ret;

	zone = thermal_zone_get_zone_by_name("cpuss-2");
	if (IS_ERR(zone))
		return PTR_ERR(zone);
	ret = thermal_zone_get_temp(zone, &temp);
	if (ret)
		return ret;
	return sysfs_emit(buf, "%d\n", temp);
}
static DEVICE_ATTR_RO(temp);

static struct attribute *cpu_temp_attrs[] = {
	&dev_attr_temp.attr,
	NULL,
};
ATTRIBUTE_GROUPS(cpu_temp);

static int __init meizu_thermal_compat_init(void)
{
	int i, ret;

	meizu_class = class_create(THIS_MODULE, "meizu");
	if (IS_ERR(meizu_class))
		return PTR_ERR(meizu_class);

	thermal_log = device_create_with_groups(meizu_class, NULL, 0, NULL,
						thermal_log_groups, "mz_thermal_log");
	if (IS_ERR(thermal_log)) {
		ret = PTR_ERR(thermal_log);
		goto destroy_class;
	}
	cpu_temp = device_create_with_groups(meizu_class, NULL, 0, NULL,
					     cpu_temp_groups, "cpu_temp");
	if (IS_ERR(cpu_temp)) {
		ret = PTR_ERR(cpu_temp);
		goto unregister_log;
	}

	for (i = 0; i < ARRAY_SIZE(cooling_devices); i++) {
		struct meizu_cooling_device *cooling = &cooling_devices[i];

		cooling->cdev = thermal_cooling_device_register(cooling->name, cooling,
								&meizu_cooling_ops);
		if (IS_ERR(cooling->cdev)) {
			ret = PTR_ERR(cooling->cdev);
			goto unregister_cooling;
		}
	}
	return 0;

unregister_cooling:
	while (i--)
		thermal_cooling_device_unregister(cooling_devices[i].cdev);
	device_unregister(cpu_temp);
unregister_log:
	device_unregister(thermal_log);
destroy_class:
	class_destroy(meizu_class);
	return ret;
}
module_init(meizu_thermal_compat_init);

static void __exit meizu_thermal_compat_exit(void)
{
	int i;

	for (i = ARRAY_SIZE(cooling_devices) - 1; i >= 0; i--)
		thermal_cooling_device_unregister(cooling_devices[i].cdev);
#ifdef CONFIG_MEIZU_THERMAL_DCVS
	qcom_dcvs_set_thermal_level(0);
#endif
	device_unregister(cpu_temp);
	device_unregister(thermal_log);
	class_destroy(meizu_class);
}
module_exit(meizu_thermal_compat_exit);

MODULE_DESCRIPTION("Meizu 21 Note thermal compatibility interfaces");
MODULE_LICENSE("GPL");
