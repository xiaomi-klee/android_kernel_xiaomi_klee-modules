// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2024 Xiaomi Inc. */

#include <linux/cpu.h>
#include <linux/cpufreq.h>
#include <linux/ctype.h>
#include <linux/list.h>
#include <linux/pm_qos.h>
#include <linux/slab.h>
#include <linux/sort.h>
#include <linux/string.h>

#include "powersave.h"

struct ps_policy {
	struct list_head node;
	struct cpufreq_policy *policy;
	struct freq_qos_request request;
	unsigned int limit;
	unsigned int count;
	unsigned int freqs[];
};

static LIST_HEAD(ps_policies);
static bool ps_boosted;

static void ps_apply_limit(struct ps_policy *ps)
{
	freq_qos_update_request(&ps->request,
		ps_boosted ? FREQ_QOS_MAX_DEFAULT_VALUE : ps->limit);
}

static char *ps_next_token(char **input)
{
	char *token;

	while ((token = strsep(input, " \t\r\n"))) {
		if (*token)
			return token;
	}
	return NULL;
}

/* The HAL supplies pairs of CPU names and rates, such as "cpu0 75.0". */
static int ps_parse_limits(char *input, unsigned int *rates)
{
	char *cpu, *value, *fraction;
	unsigned int index, rate;
	int ret;

	while ((cpu = ps_next_token(&input))) {
		if (!strstarts(cpu, "cpu"))
			return -EINVAL;
		ret = kstrtouint(cpu + 3, 10, &index);
		if (ret)
			return ret;
		if (index >= nr_cpu_ids || !cpu_possible(index))
			return -EINVAL;

		value = ps_next_token(&input);
		if (!value)
			return -EINVAL;
		fraction = strchr(value, '.');
		if (fraction) {
			*fraction++ = '\0';
			if (!*fraction)
				return -EINVAL;
			for (; *fraction; ++fraction) {
				if (!isdigit(*fraction))
					return -EINVAL;
			}
		}
		ret = kstrtouint(value, 10, &rate);
		if (ret)
			return ret;
		if (rate > 100)
			return -ERANGE;
		rates[index] = rate;
	}
	return 0;
}

int ps_set_limits(const char *buf)
{
	struct ps_policy *ps;
	unsigned int *rates;
	char *input;
	int ret;

	rates = kmalloc_array(nr_cpu_ids, sizeof(*rates), GFP_KERNEL);
	if (!rates)
		return -ENOMEM;
	input = kstrdup(buf, GFP_KERNEL);
	if (!input) {
		kfree(rates);
		return -ENOMEM;
	}

	for (unsigned int cpu = 0; cpu < nr_cpu_ids; ++cpu)
		rates[cpu] = 100;
	ret = ps_parse_limits(input, rates);
	if (!ret) {
		list_for_each_entry(ps, &ps_policies, node) {
			unsigned int cpu, rate = 100;
			unsigned int index;

			for_each_cpu(cpu, ps->policy->related_cpus)
				rate = min(rate, rates[cpu]);
			index = (ps->count - 1) * (100 - rate) / 100;
			ps->limit = index ? ps->freqs[index] : FREQ_QOS_MAX_DEFAULT_VALUE;
			ps_apply_limit(ps);
		}
	}

	kfree(input);
	kfree(rates);
	return ret;
}

void ps_set_boost(bool enabled)
{
	struct ps_policy *ps;

	ps_boosted = enabled;
	list_for_each_entry(ps, &ps_policies, node)
		ps_apply_limit(ps);
}

static int ps_freq_cmp(const void *a, const void *b)
{
	unsigned int first = *(const unsigned int *)a;
	unsigned int second = *(const unsigned int *)b;

	return (first < second) - (first > second);
}

static int ps_add_policy(struct cpufreq_policy *policy)
{
	struct cpufreq_frequency_table *entry;
	unsigned int count, i = 0;
	struct ps_policy *ps;
	int ret;

	if (!policy->freq_table)
		return -ENODEV;
	count = cpufreq_table_count_valid_entries(policy);
	if (!count)
		return -ENODEV;

	ps = kzalloc(struct_size(ps, freqs, count), GFP_KERNEL);
	if (!ps)
		return -ENOMEM;

	cpufreq_for_each_valid_entry(entry, policy->freq_table)
		ps->freqs[i++] = entry->frequency;
	sort(ps->freqs, count, sizeof(*ps->freqs), ps_freq_cmp, NULL);

	ps->policy = policy;
	ps->count = count;
	ps->limit = FREQ_QOS_MAX_DEFAULT_VALUE;

	ret = freq_qos_add_request(&policy->constraints, &ps->request,
				   FREQ_QOS_MAX, ps->limit);
	if (ret < 0) {
		kfree(ps);
		return ret;
	}
	list_add_tail(&ps->node, &ps_policies);
	return 0;
}

int ps_policy_init(void)
{
	struct cpufreq_policy *policy;
	struct ps_policy *ps;
	int cpu, ret;

	for_each_possible_cpu(cpu) {
		policy = cpufreq_cpu_get(cpu);
		if (!policy)
			continue;

		list_for_each_entry(ps, &ps_policies, node) {
			if (ps->policy == policy)
				break;
		}
		if (!list_entry_is_head(ps, &ps_policies, node)) {
			cpufreq_cpu_put(policy);
			continue;
		}

		ret = ps_add_policy(policy);
		if (ret) {
			cpufreq_cpu_put(policy);
			ps_policy_exit();
			return ret;
		}
	}

	return list_empty(&ps_policies) ? -ENODEV : 0;
}

void ps_policy_exit(void)
{
	struct ps_policy *ps, *next;

	list_for_each_entry_safe(ps, next, &ps_policies, node) {
		list_del(&ps->node);
		freq_qos_remove_request(&ps->request);
		cpufreq_cpu_put(ps->policy);
		kfree(ps);
	}
}
