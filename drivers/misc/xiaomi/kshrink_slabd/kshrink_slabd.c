// SPDX-License-Identifier: GPL-2.0-only

#include <linux/gfp.h>
#include <linux/init.h>
#include <linux/jiffies.h>
#include <linux/memcontrol.h>
#include <linux/mmzone.h>
#include <linux/module.h>
#include <linux/spinlock.h>
#include <linux/swap.h>
#include <linux/workqueue.h>
#include <trace/hooks/vmscan.h>

extern unsigned long shrink_slab(gfp_t gfp_mask, int nid,
				 struct mem_cgroup *memcg, int priority);

struct slab_reclaim_request {
	gfp_t gfp_mask;
	int nid;
	struct mem_cgroup *memcg;
	int priority;
};

static DEFINE_SPINLOCK(reclaim_lock);
static struct slab_reclaim_request reclaim_request;
static struct workqueue_struct *reclaim_wq;
static bool reclaim_pending;
static unsigned long next_reclaim;

static void reclaim_slab_in_background(struct work_struct *work)
{
	struct slab_reclaim_request request;
	unsigned long flags;

	spin_lock_irqsave(&reclaim_lock, flags);
	request = reclaim_request;
	spin_unlock_irqrestore(&reclaim_lock, flags);

	shrink_slab(request.gfp_mask, request.nid, request.memcg, request.priority);
	if (request.memcg)
		css_put(&request.memcg->css);

	spin_lock_irqsave(&reclaim_lock, flags);
	reclaim_pending = false;
	spin_unlock_irqrestore(&reclaim_lock, flags);
}

static DECLARE_WORK(reclaim_work, reclaim_slab_in_background);

static void queue_background_reclaim(void *unused, gfp_t gfp_mask, int nid,
				     struct mem_cgroup *memcg, int priority,
				     bool *bypass)
{
	unsigned long flags;
	bool put_memcg = false;

	/* Keep direct reclaim and kswapd's higher pressure passes synchronous. */
	if (*bypass || !current_is_kswapd() || priority != DEF_PRIORITY ||
	    !gfpflags_allow_blocking(gfp_mask))
		return;

	spin_lock_irqsave(&reclaim_lock, flags);
	if (reclaim_pending || time_before(jiffies, next_reclaim))
		goto unlock;
	if (memcg && !css_tryget_online(&memcg->css))
		goto unlock;

	reclaim_request = (struct slab_reclaim_request) {
		.gfp_mask = gfp_mask,
		.nid = nid,
		.memcg = memcg,
		.priority = priority,
	};
	reclaim_pending = true;
	if (queue_work(reclaim_wq, &reclaim_work)) {
		next_reclaim = jiffies + HZ;
		*bypass = true;
	} else {
		reclaim_pending = false;
		put_memcg = true;
	}

unlock:
	spin_unlock_irqrestore(&reclaim_lock, flags);
	if (put_memcg && memcg)
		css_put(&memcg->css);
}

static int __init kshrink_slabd_init(void)
{
	int ret;

	reclaim_wq = alloc_ordered_workqueue("kshrink_slabd",
					    WQ_MEM_RECLAIM | WQ_FREEZABLE);
	if (!reclaim_wq)
		return -ENOMEM;

	next_reclaim = jiffies;
	ret = register_trace_android_vh_shrink_slab_bypass(queue_background_reclaim, NULL);
	if (ret)
		destroy_workqueue(reclaim_wq);

	return ret;
}

static void __exit kshrink_slabd_exit(void)
{
	unregister_trace_android_vh_shrink_slab_bypass(queue_background_reclaim, NULL);
	tracepoint_synchronize_unregister();
	destroy_workqueue(reclaim_wq);
}

module_init(kshrink_slabd_init);
module_exit(kshrink_slabd_exit);

MODULE_DESCRIPTION("Background slab reclaim for Klee");
MODULE_LICENSE("GPL v2");
