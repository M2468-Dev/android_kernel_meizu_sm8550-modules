// SPDX-License-Identifier: GPL-2.0-only
/* Meizu M2468 board identity compatibility interface. */

#include <linux/err.h>
#include <linux/errno.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/sizes.h>
#include <linux/soc/qcom/smem.h>
#include <linux/string.h>

#include "meizu_info_compat.h"

#define MEIZU_SMEM_UNIT_INFO	134
#define MEIZU_UNIT_INFO_MAGIC	0x77665544

/* Layout shared with the Meizu 21 Note modem firmware. */
struct meizu_unit_info {
	u32 magic;
	u32 project_id;
	u32 hw_version;
	u8 reserved[SZ_1K - 3 * sizeof(u32)];
};

static struct proc_dir_entry *meizu_info_dir;
static u32 meizu_rf_id;

int nfc_read_rf_id(void)
{
	return meizu_rf_id;
}
EXPORT_SYMBOL(nfc_read_rf_id);

static int meizu_model_name_show(struct seq_file *m, void *unused)
{
	seq_puts(m, "m2468\n");
	return 0;
}

static int meizu_rf_id_show(struct seq_file *m, void *unused)
{
	seq_printf(m, "0x%x\n", meizu_rf_id);
	return 0;
}

static int __init meizu_init_modem_info(struct device_node *bootinfo)
{
	static struct meizu_unit_info info __initdata = {
		.magic = MEIZU_UNIT_INFO_MAGIC,
	};
	size_t size;
	void *smem;
	int ret;

	ret = of_property_read_u32(bootinfo, "project_id", &info.project_id);
	if (ret)
		return ret;

	ret = of_property_read_u32(bootinfo, "hw_version", &info.hw_version);
	if (ret)
		return ret;

	ret = qcom_smem_alloc(QCOM_SMEM_HOST_ANY, MEIZU_SMEM_UNIT_INFO, sizeof(info));
	if (ret)
		return ret;

	smem = qcom_smem_get(QCOM_SMEM_HOST_ANY, MEIZU_SMEM_UNIT_INFO, &size);
	if (IS_ERR(smem))
		return PTR_ERR(smem);
	if (!smem || size != sizeof(info))
		return -EINVAL;

	memcpy(smem, &info, sizeof(info));
	pr_info("meizu_info_compat: modem SMEM project_id=0x%x hw_version=0x%x\n",
		info.project_id, info.hw_version);
	return 0;
}

static int __init meizu_info_compat_init(void)
{
	struct device_node *bootinfo;
	int ret;

	bootinfo = of_find_node_by_path("/bootinfo");
	if (!bootinfo) {
		pr_err("meizu_info_compat: missing /bootinfo\n");
		return -ENODEV;
	}

	ret = of_property_read_u32(bootinfo, "rf_id", &meizu_rf_id);
	if (ret) {
		of_node_put(bootinfo);
		pr_err("meizu_info_compat: cannot read RF-ID: %d\n", ret);
		return ret;
	}

	ret = meizu_init_modem_info(bootinfo);
	of_node_put(bootinfo);
	if (ret)
		pr_warn("meizu_info_compat: failed to set modem SMEM: %d\n", ret);

	meizu_info_dir = proc_mkdir("mz_info", NULL);
	if (!meizu_info_dir)
		return -ENOMEM;

	if (!proc_create_single("model_name", 0444, meizu_info_dir,
				meizu_model_name_show) ||
	    !proc_create_single("rf_id", 0444, meizu_info_dir,
				meizu_rf_id_show)) {
		proc_remove(meizu_info_dir);
		return -ENOMEM;
	}

	pr_info("meizu_info_compat: RF-ID = 0x%x\n", meizu_rf_id);
	return 0;
}
module_init(meizu_info_compat_init);

static void __exit meizu_info_compat_exit(void)
{
	proc_remove(meizu_info_dir);
}
module_exit(meizu_info_compat_exit);

MODULE_DESCRIPTION("Meizu M2468 board identity compatibility ABI");
MODULE_LICENSE("GPL");
