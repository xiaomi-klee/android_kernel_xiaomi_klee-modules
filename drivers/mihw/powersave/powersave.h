/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef POWERSAVE_H
#define POWERSAVE_H

#include <linux/types.h>

int ps_policy_init(void);
void ps_policy_exit(void);
int ps_set_limits(const char *buf);
void ps_set_boost(bool enabled);

#endif
