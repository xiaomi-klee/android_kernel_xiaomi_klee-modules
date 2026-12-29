// SPDX-License-Identifier: GPL-2.0-only

#include <linux/init.h>
#include <linux/kobject.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/string.h>
#include <linux/sysfs.h>

#define HWINFO_RECORD_MAX	255
#define HWINFO_BUFFER_SIZE	4096

static struct kobject *hwinfo_kobj;
static DEFINE_MUTEX(hwinfo_lock);
static char hwinfo_buffer[HWINFO_BUFFER_SIZE];
static size_t hwinfo_len;

static ssize_t hardw_info_show(struct kobject *kobj, struct kobj_attribute *attr,
			       char *buf)
{
	ssize_t len;

	mutex_lock(&hwinfo_lock);
	len = sysfs_emit(buf, "%s\n", hwinfo_buffer);
	mutex_unlock(&hwinfo_lock);

	return len;
}

static ssize_t hardw_info_store(struct kobject *kobj, struct kobj_attribute *attr,
				const char *buf, size_t count)
{
	size_t len = strnlen(buf, min_t(size_t, count, HWINFO_RECORD_MAX));
	ssize_t ret = count;

	if (!len)
		return -EINVAL;

	mutex_lock(&hwinfo_lock);
	/* Reserve space for the newline and NUL in a sysfs read. */
	if (len > min_t(size_t, HWINFO_BUFFER_SIZE, PAGE_SIZE) - 2 - hwinfo_len) {
		ret = -ENOSPC;
	} else {
		memcpy(hwinfo_buffer + hwinfo_len, buf, len);
		hwinfo_len += len;
		hwinfo_buffer[hwinfo_len] = '\0';
	}
	mutex_unlock(&hwinfo_lock);

	return ret;
}
static struct kobj_attribute hardw_info_attr =
	__ATTR(hardw_info, 0600, hardw_info_show, hardw_info_store);

static int __init hardwareinfo_init(void)
{
	int ret;

	hwinfo_kobj = kobject_create_and_add("hardware_info_to_dump", kernel_kobj);
	if (!hwinfo_kobj)
		return -ENOMEM;

	ret = sysfs_create_file(hwinfo_kobj, &hardw_info_attr.attr);
	if (ret)
		kobject_put(hwinfo_kobj);

	return ret;
}

static void __exit hardwareinfo_exit(void)
{
	sysfs_remove_file(hwinfo_kobj, &hardw_info_attr.attr);
	kobject_put(hwinfo_kobj);
}

module_init(hardwareinfo_init);
module_exit(hardwareinfo_exit);

MODULE_DESCRIPTION("Xiaomi hardware information sysfs interface");
MODULE_LICENSE("GPL");
