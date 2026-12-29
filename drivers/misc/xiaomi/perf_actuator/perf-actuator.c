// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 GitHub @YorokobiMaster */

#include <linux/errno.h>
#include <linux/fs.h>
#include <linux/ioctl.h>
#include <linux/kernel.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/rwsem.h>

#include "perf_actuator.h"

#define PERF_ACTUATOR_MAGIC	'x'

struct perf_actuator_entry {
	unsigned int cmd;
	perf_actuator_callback_t callback;
};

struct perf_actuator_device {
	struct miscdevice misc;
	struct perf_actuator_entry *table;
	size_t count;
};

static DECLARE_RWSEM(table_rwsem);
static struct perf_actuator_entry actuator_table[42];
static struct perf_actuator_entry xr_fbt_table[12];

static int perf_register(struct perf_actuator_device *dev, unsigned int cmd,
			 perf_actuator_callback_t callback)
{
	unsigned int index = _IOC_NR(cmd);
	int ret = 0;

	if (_IOC_TYPE(cmd) != PERF_ACTUATOR_MAGIC || index >= dev->count || !callback)
		return -EINVAL;

	down_write(&table_rwsem);
	if (dev->table[index].callback) {
		ret = -EBUSY;
	} else {
		dev->table[index].cmd = cmd;
		dev->table[index].callback = callback;
	}
	up_write(&table_rwsem);

	return ret;
}

static int perf_unregister(struct perf_actuator_device *dev, unsigned int cmd)
{
	unsigned int index = _IOC_NR(cmd);
	int ret = 0;

	if (_IOC_TYPE(cmd) != PERF_ACTUATOR_MAGIC || index >= dev->count)
		return -EINVAL;

	down_write(&table_rwsem);
	if (dev->table[index].callback && dev->table[index].cmd == cmd)
		dev->table[index] = (struct perf_actuator_entry) {};
	else
		ret = -ENOENT;
	up_write(&table_rwsem);

	return ret;
}

static long perf_actuator_ioctl(struct file *file, unsigned int cmd,
				unsigned long arg)
{
	struct perf_actuator_device *dev;
	struct perf_actuator_entry *entry;
	unsigned int index = _IOC_NR(cmd);
	long ret = -ENOENT;

	dev = container_of(file->private_data, struct perf_actuator_device, misc);
	if (!arg || _IOC_TYPE(cmd) != PERF_ACTUATOR_MAGIC)
		return -EINVAL;
	if (index >= dev->count)
		return -ERANGE;

	down_read(&table_rwsem);
	entry = &dev->table[index];
	if (entry->callback && entry->cmd == cmd)
		ret = entry->callback((void __user *)arg);
	up_read(&table_rwsem);

	return ret;
}

static const struct file_operations perf_actuator_fops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = perf_actuator_ioctl,
	.llseek = no_llseek,
};

static struct perf_actuator_device actuator = {
	.misc = {
		.minor = MISC_DYNAMIC_MINOR,
		.name = "xr_perf_actuator",
		.fops = &perf_actuator_fops,
	},
	.table = actuator_table,
	.count = ARRAY_SIZE(actuator_table),
};

static struct perf_actuator_device xr_fbt = {
	.misc = {
		.minor = MISC_DYNAMIC_MINOR,
		.name = "xr_fbt",
		.fops = &perf_actuator_fops,
	},
	.table = xr_fbt_table,
	.count = ARRAY_SIZE(xr_fbt_table),
};

int register_perf_actuator(unsigned int cmd, perf_actuator_callback_t callback)
{
	return perf_register(&actuator, cmd, callback);
}
EXPORT_SYMBOL_GPL(register_perf_actuator);

int unregister_perf_actuator(unsigned int cmd)
{
	return perf_unregister(&actuator, cmd);
}
EXPORT_SYMBOL_GPL(unregister_perf_actuator);

int register_xr_fbt(unsigned int cmd, perf_actuator_callback_t callback)
{
	return perf_register(&xr_fbt, cmd, callback);
}
EXPORT_SYMBOL_GPL(register_xr_fbt);

int unregister_xr_fbt(unsigned int cmd)
{
	return perf_unregister(&xr_fbt, cmd);
}
EXPORT_SYMBOL_GPL(unregister_xr_fbt);

static int __init perf_actuator_init(void)
{
	int ret;

	ret = misc_register(&actuator.misc);
	if (ret)
		return ret;

	ret = misc_register(&xr_fbt.misc);
	if (ret)
		misc_deregister(&actuator.misc);

	return ret;
}

static void __exit perf_actuator_exit(void)
{
	misc_deregister(&xr_fbt.misc);
	misc_deregister(&actuator.misc);
}

module_init(perf_actuator_init);
module_exit(perf_actuator_exit);

MODULE_LICENSE("GPL v2");
