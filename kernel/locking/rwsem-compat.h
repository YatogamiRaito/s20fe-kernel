/* SPDX-License-Identifier: GPL-2.0 */
/* 4.19 shims for the v6.6 rwsem implementation. */
#ifndef __RWSEM_COMPAT_H
#define __RWSEM_COMPAT_H

#include <linux/sched.h>
#include <linux/sched/wake_q.h>

static inline bool owner_on_cpu(struct task_struct *owner)
{
	/*
	 * As lock holder preemption issue, we both skip spinning if
	 * task is not on cpu or its cpu is preempted
	 */
	return READ_ONCE(owner->on_cpu) && !vcpu_is_preempted(task_cpu(owner));
}

#endif
