// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2024 Xiaomi Inc. */

#include <linux/kobject.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/string.h>
#include <linux/sysfs.h>

#include "powersave.h"

static struct kobject *ps_kobj;
static DEFINE_MUTEX(ps_lock);
static char limit_buf[128];
static unsigned int boost;

static ssize_t limit_buf_show(struct kobject *kobj, struct kobj_attribute *attr,
			      char *buf)
{
	ssize_t len;

	mutex_lock(&ps_lock);
	len = sysfs_emit(buf, "%s", limit_buf);
	mutex_unlock(&ps_lock);
	return len;
}

static ssize_t limit_buf_store(struct kobject *kobj, struct kobj_attribute *attr,
			       const char *buf, size_t count)
{
	int ret;

	if (count >= sizeof(limit_buf))
		return -E2BIG;
	if (memchr(buf, '\0', count))
		return -EINVAL;

	mutex_lock(&ps_lock);
	ret = ps_set_limits(buf);
	if (!ret)
		strscpy(limit_buf, buf, sizeof(limit_buf));
	mutex_unlock(&ps_lock);
	return ret ? ret : count;
}
static struct kobj_attribute limit_buf_attr =
	__ATTR(limit_buf, 0664, limit_buf_show, limit_buf_store);

static ssize_t boost_show(struct kobject *kobj, struct kobj_attribute *attr,
			  char *buf)
{
	return sysfs_emit(buf, "%u\n", READ_ONCE(boost));
}

static ssize_t boost_store(struct kobject *kobj, struct kobj_attribute *attr,
			   const char *buf, size_t count)
{
	unsigned int val;
	int ret;

	ret = kstrtouint(buf, 10, &val);
	if (ret)
		return ret;

	mutex_lock(&ps_lock);
	ps_set_boost(val == 1);
	WRITE_ONCE(boost, val);
	mutex_unlock(&ps_lock);
	return count;
}
static struct kobj_attribute boost_attr = __ATTR(boost, 0664, boost_show, boost_store);

static struct attribute *ps_attrs[] = {
	&boost_attr.attr,
	&limit_buf_attr.attr,
	NULL,
};
ATTRIBUTE_GROUPS(ps);

static int __init ps_init(void)
{
	int ret;

	ret = ps_policy_init();
	if (ret)
		return ret;

	ps_kobj = kobject_create_and_add("powersave", NULL);
	if (!ps_kobj) {
		ret = -ENOMEM;
		goto free_policies;
	}

	ret = sysfs_create_groups(ps_kobj, ps_groups);
	if (ret)
		goto put_kobject;
	return 0;

put_kobject:
	kobject_put(ps_kobj);
free_policies:
	ps_policy_exit();
	return ret;
}

static void __exit ps_exit(void)
{
	sysfs_remove_groups(ps_kobj, ps_groups);
	kobject_put(ps_kobj);
	ps_policy_exit();
}

module_init(ps_init);
module_exit(ps_exit);
MODULE_LICENSE("GPL");
