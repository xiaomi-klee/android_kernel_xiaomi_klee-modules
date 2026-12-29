// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (c) 2018-2021, The Linux Foundation. All rights reserved.
 * Copyright (c) 2024, Xiaomi Corporation, Inc. All rights reserved.
 */

#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/usb/typec.h>
#include <linux/module.h>
#include <linux/usb.h>
#include <linux/slab.h>
#include <linux/input.h>
#include <linux/debugfs.h>
#include <linux/dcache.h>
#include <sound/jack.h>
#include <sound/soc.h>
#include "typec_analog_acc.h"
#include "../../../../drivers/misc/mediatek/typec/tcpc/inc/tcpci_core.h"
#include "../../../../drivers/misc/mediatek/typec/tcpc/inc/tcpm.h"

/**
 * need match kernel define
 * use SND_JACK_VIDEOOUT for unsupported bit
 */
#define JACK_TYPEC_ANALOG_MASK (SND_JACK_VIDEOOUT | SND_JACK_HEADSET)
#define JACK_TYPEC_ANALOG_TYPES 6

#define HEADSET_STATUS_RECORD_INDEX_PLUGIN (0)
#define HEADSET_STATUS_RECORD_INDEX_PLUGOUT (4)
#define HEADSET_EVENT_PLUGIN_MICROPHONE (4)
#define HEADSET_EVENT_PLUGOUT_MICROPHONE (4)
#define HEADSET_EVENT_MAX (5)
#define DEBUGFS_DIR_NAME "accdet"
#define DEBUGFS_HEADSET_STATUS_FILE_NAME "headset_status_acc"
static u16 headset_status[HEADSET_EVENT_MAX] = {0,0,0,0,0};

struct typec_analog_acc_priv {
	struct notifier_block notifier;
	struct input_dev *input;
	struct tcpc_device *tcpc;
	struct dentry *debugfs_file;
	struct dentry *debugfs_dir;
	bool attached;
};

static const int jack_switch_types[JACK_TYPEC_ANALOG_TYPES] = {
    SW_HEADPHONE_INSERT,
    SW_MICROPHONE_INSERT,
    SW_LINEOUT_INSERT,
    SW_JACK_PHYSICAL_INSERT,
    SW_VIDEOOUT_INSERT,
    SW_LINEIN_INSERT,
};

static ssize_t headset_status_read(struct file *filp, char __user *buffer,
    size_t count, loff_t *ppos);
static ssize_t headset_status_write(struct file *filp, const char __user *buffer,
    size_t count, loff_t *ppos);
static void add_headset_event(u32 event_index, u32 event_offset);

static void add_headset_event(u32 event_index, u32 event_offset) {
    u16 status;
    if (event_index >= HEADSET_EVENT_MAX) {
        return;
    }
    status = (headset_status[event_index] & (0xF << event_offset));
    status += (0x1 << event_offset);
    if (status > (0xF << event_offset)) {
        status = (0xF << event_offset);
    }
    headset_status[event_index] = (headset_status[event_index] & (~(0xF << event_offset))) + status;
    return;
}
static ssize_t headset_status_read(struct file *filp, char __user *buffer,
    size_t count, loff_t *ppos) {
    char buf[64];
    sprintf(buf, "0x%04x 0x%04x 0x%04x 0x%04x 0x%04x\n",
            headset_status[0], headset_status[1],
            headset_status[2], headset_status[3],
            headset_status[4]);
    return simple_read_from_buffer(buffer, count, ppos, buf, strlen(buf));
}
static ssize_t headset_status_write(struct file *filp, const char __user *buffer,
    size_t count, loff_t *ppos) {
    char buf[4];
    size_t buf_size = min(count, sizeof(buf) - 1);
    if (!count)
        return 0;
    if (copy_from_user(buf, buffer, buf_size))
        return -EFAULT;
    if (strncmp(buf, "0", 1) == 0) {
        memset(headset_status, 0, sizeof(headset_status));
    }
    return count;
}
static const struct file_operations accdet_headset_status_fops = {
    .owner = THIS_MODULE,
    .read = headset_status_read,
    .write = headset_status_write,
};

static int typec_analog_acc_event_changed(struct notifier_block *nb,
					 unsigned long event, void *data)
{
	struct typec_analog_acc_priv *priv =
		container_of(nb, struct typec_analog_acc_priv, notifier);
	struct tcp_notify *notification = data;
	bool attached;
	int i;

	if (event != TCP_NOTIFY_TYPEC_STATE || !notification)
		return NOTIFY_DONE;

	switch (notification->typec_state.new_state) {
	case TYPEC_ATTACHED_AUDIO:
		attached = true;
		break;
	case TYPEC_UNATTACHED:
		attached = false;
		break;
	default:
		return NOTIFY_DONE;
	}

	for (i = 0; i < ARRAY_SIZE(jack_switch_types); i++)
		if (JACK_TYPEC_ANALOG_MASK & BIT(i))
			input_report_switch(priv->input, jack_switch_types[i], attached);
	input_sync(priv->input);

	if (priv->attached != attached)
		add_headset_event(attached ? HEADSET_STATUS_RECORD_INDEX_PLUGIN :
				  HEADSET_STATUS_RECORD_INDEX_PLUGOUT,
				  attached ? HEADSET_EVENT_PLUGIN_MICROPHONE :
				  HEADSET_EVENT_PLUGOUT_MICROPHONE);
	priv->attached = attached;

	return NOTIFY_OK;
}

static void typec_analog_acc_put_tcpc(void *data)
{
	struct tcpc_device *tcpc = data;

	put_device(&tcpc->dev);
}

static void typec_analog_acc_unregister(void *data)
{
	struct typec_analog_acc_priv *priv = data;

	unregister_tcp_dev_notifier(priv->tcpc, &priv->notifier, TCP_NOTIFY_TYPE_USB);
	debugfs_remove(priv->debugfs_file);
	debugfs_remove(priv->debugfs_dir);
}

int typec_analog_acc_init(struct snd_soc_card *card)
{
	struct device *dev = card->dev;
	struct typec_analog_acc_priv *priv;
	struct dentry *dir;
	bool borrowed_dir;
	int i, ret;

	priv = devm_kzalloc(dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->tcpc = tcpc_dev_get_by_name("type_c_port0");
	if (!priv->tcpc)
		return -EPROBE_DEFER;

	ret = devm_add_action_or_reset(dev, typec_analog_acc_put_tcpc, priv->tcpc);
	if (ret)
		return ret;

	priv->input = devm_input_allocate_device(dev);
	if (!priv->input)
		return -ENOMEM;

	priv->input->name = "Typec_analog Jack";
	for (i = 0; i < ARRAY_SIZE(jack_switch_types); i++)
		if (JACK_TYPEC_ANALOG_MASK & BIT(i))
			input_set_capability(priv->input, EV_SW, jack_switch_types[i]);

	ret = input_register_device(priv->input);
	if (ret)
		return ret;

	priv->notifier.notifier_call = typec_analog_acc_event_changed;
	ret = register_tcp_dev_notifier(priv->tcpc, &priv->notifier, TCP_NOTIFY_TYPE_USB);
	if (ret)
		return ret;

	dir = debugfs_lookup(DEBUGFS_DIR_NAME, NULL);
	borrowed_dir = !IS_ERR_OR_NULL(dir);
	if (!borrowed_dir) {
		dir = debugfs_create_dir(DEBUGFS_DIR_NAME, NULL);
		priv->debugfs_dir = dir;
	}

	if (!IS_ERR_OR_NULL(dir))
		priv->debugfs_file = debugfs_create_file(DEBUGFS_HEADSET_STATUS_FILE_NAME,
						       0666, dir, NULL,
						       &accdet_headset_status_fops);
	if (borrowed_dir)
		dput(dir);

	return devm_add_action_or_reset(dev, typec_analog_acc_unregister, priv);
}
EXPORT_SYMBOL(typec_analog_acc_init);

MODULE_DESCRIPTION("type analog accessory module");
MODULE_LICENSE("GPL v2");
