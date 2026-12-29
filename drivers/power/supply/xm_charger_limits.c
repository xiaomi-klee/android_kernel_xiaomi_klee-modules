// SPDX-License-Identifier: GPL-2.0-only

#include <linux/err.h>
#include <linux/kernel.h>

#include "mtk_charger.h"
#include "pmic_voter.h"

static const char * const limit_names[XM_CHARGER_LIMIT_COUNT] = {
	[XM_CHARGER_FCC] = "CHARGER_FCC",
	[XM_CHARGER_FV] = "CHARGER_FV",
	[XM_CHARGER_ICL] = "CHARGER_ICL",
};
static struct votable *limits[XM_CHARGER_LIMIT_COUNT];

int xm_charger_limits_init(void)
{
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(limits); i++) {
		limits[i] = create_votable(limit_names[i], VOTE_MIN, NULL, NULL);
		if (IS_ERR(limits[i])) {
			ret = PTR_ERR(limits[i]);
			xm_charger_limits_exit();
			return ret;
		}
	}

	return 0;
}

void xm_charger_limits_exit(void)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(limits); i++) {
		destroy_votable(limits[i]);
		limits[i] = NULL;
	}
}

int xm_charger_apply_limit(enum xm_charger_limit limit, int current_limit)
{
	int value;

	value = get_effective_result(limits[limit]);
	if (value < 0 || value > INT_MAX / 1000)
		return current_limit;

	/* Xiaomi votes use mA or mV; MediaTek's charger path uses uA or uV. */
	value *= 1000;
	return current_limit < 0 ? value : min(current_limit, value);
}
