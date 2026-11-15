// SPDX-License-Identifier: GPL-2.0
/*
 * Helpers for interfaces that the Rust kernel crate (ACK android17-6.18)
 * uses but which do not exist in this 4.19 kernel. Each helper is written
 * with the 4.19 primitive that gives the same result.
 */

#include <linux/freezer.h>
#include <linux/mm.h>
#include <linux/rcupdate.h>
#include <linux/srcu.h>
#include <linux/timer.h>

/*
 * TASK_FREEZABLE (v6.1) does not exist; freezable sleeps use PF_FREEZER_SKIP.
 * See CondVar::wait_interruptible_freezable().
 */
__rust_helper void rust_helper_freezer_do_not_count(void)
{
	freezer_do_not_count();
}

__rust_helper void rust_helper_freezer_count(void)
{
	freezer_count();
}

/*
 * kvfree_call_rcu(head, ptr) is v6.3 (two-argument form of the v5.9
 * kvfree_rcu() rework). 4.19 frees kmalloc memory after a grace period with
 * kfree_call_rcu(head, offset): rcu_reclaim() kfree()s "head - offset" when
 * the callback value is below 4096 (__is_kfree_rcu_offset()), which is what
 * kfree_rcu() expands to.
 *
 * The Rust user (PollCondVar) is a KBox, i.e. kmalloc memory with the
 * rcu_head inside it. Anything else is unexpected; it is handled correctly
 * but synchronously.
 */
__rust_helper void rust_helper_kvfree_call_rcu(struct rcu_head *head, void *ptr)
{
	unsigned long offset = (unsigned long)head - (unsigned long)ptr;

	if (WARN_ON_ONCE(is_vmalloc_addr(ptr) || (void *)head < ptr ||
			 !__is_kfree_rcu_offset(offset))) {
		synchronize_rcu();
		kvfree(ptr);
		return;
	}

	kfree_call_rcu(head, (rcu_callback_t)offset);
}

/*
 * timer_init_key() is the v6.15 name of init_timer_key() (same arguments);
 * kernel::workqueue::DelayedWork uses it.
 */
__rust_helper void rust_helper_timer_init_key(struct timer_list *timer,
					      void (*func)(struct timer_list *),
					      unsigned int flags, const char *name,
					      struct lock_class_key *key)
{
	init_timer_key(timer, func, flags, name, key);
}

/*
 * cleanup_srcu_struct() is a static inline over _cleanup_srcu_struct() on
 * 4.19 (an exported function since v5.0), so bindgen does not see it.
 */
__rust_helper void rust_helper_cleanup_srcu_struct(struct srcu_struct *ssp)
{
	cleanup_srcu_struct(ssp);
}
