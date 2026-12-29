/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _KLEE_SC8585_COMMON_H
#define _KLEE_SC8585_COMMON_H

#include <linux/interrupt.h>

#include "charger_class.h"

static inline void sc8585_unregister_charger(void *data)
{
	charger_device_unregister(data);
}

static inline void sc8585_disable_irq_wake(void *data)
{
	disable_irq_wake((unsigned long)data);
}

static inline int sc8585_enable_irq_wake(struct device *dev, unsigned int irq)
{
	int ret;

	ret = enable_irq_wake(irq);
	if (ret)
		return ret;

	return devm_add_action_or_reset(dev, sc8585_disable_irq_wake,
					(void *)(unsigned long)irq);
}

#endif
