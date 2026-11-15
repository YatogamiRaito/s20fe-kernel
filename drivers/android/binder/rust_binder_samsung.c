// SPDX-License-Identifier: GPL-2.0-only
/*
 * Samsung (freecess) and WALT hooks for Rust Binder.
 *
 * The C Binder driver of this tree carries vendor code that has no
 * counterpart in ACK's Rust Binder:
 *
 *  - freecess, binder -> freecess: freecess_sync_binder_report() and
 *    freecess_async_binder_report() in binder.c, and the "free_buffer_full"
 *    report in binder_alloc_new_buf_locked() (binder_alloc.c);
 *  - freecess, freecess -> binder: binders_in_transcation(uid), called by
 *    drivers/staging/android/freecess_pkg.c;
 *  - WALT: task->low_latency is set on the Binder thread that is woken up for
 *    new work (binder_wakeup_thread_ilocked(),
 *    binder_wakeup_poll_threads_ilocked()) and cleared by the reader once a
 *    BR_TRANSACTION/BR_REPLY has been copied to userspace.
 *
 * The conditions are kept here, in C, line for line as in binder.c and
 * binder_alloc.c, so that both implementations report the same events to
 * the same Samsung code. Rust Binder only decides where to call them.
 */

#include <linux/cred.h>
#include <linux/kernel.h>
#include <linux/sched.h>
#include <linux/sched/jobctl.h>
#include <linux/sched/prio.h>
#include <linux/sched/signal.h>
#include <linux/uaccess.h>
#include <uapi/linux/android/binder.h>

#ifdef CONFIG_SAMSUNG_FREECESS
#include <linux/freecess.h>
#endif

#include "rust_binder.h"

#ifdef CONFIG_SAMSUNG_FREECESS
/*
 * binder.c freecess_sync_binder_report(): a synchronous transaction from
 * another process to an app (euid > 10000) whose thread group is frozen.
 * @target is the target process' group leader (binder_proc->tsk), @from_pid
 * and @target_pid are the tgids (binder_proc->pid). Called before the
 * security_binder_transaction() check, as in binder.c.
 */
void rust_binder_freecess_sync_report(struct task_struct *target, int from_pid,
				      int target_pid, u32 flags)
{
	if ((!(flags & TF_ONE_WAY)) && target
		&& task_euid(target).val > 10000
		&& (from_pid != target_pid)
		&& thread_group_is_frozen(target)) {
		//if sync binder, we don't need detecting info, so set code and interfacename as default value.
		binder_report(target, 0, "sync_binder", flags & TF_ONE_WAY);
	}
}

/*
 * binder.c freecess_async_binder_report(): a oneway transaction to a frozen
 * app. The interface token is parsed out of the sender's user buffer exactly
 * as binder.c does:
 * 1) Skip first 8(P)/12(Q) bytes (useless data)
 * 2) Make sure that the invalid address issue is not occuring (j=9, j+=2)
 * 3) Java layer uses 2 bytes char. And only the first byte has the data. (p+=2)
 * 4) Parcel::writeInterfaceToken() in frameworks/native/libs/binder/Parcel.cpp
 *
 * @data/@data_size are tr->data.ptr.buffer and tr->data_size; binder.c's
 * t->buffer->data_size is the same value.
 */
void rust_binder_freecess_async_report(struct task_struct *target, int from_pid,
				       int target_pid, u32 flags, u32 code,
				       const void __user *data, u64 data_size)
{
	char buf_user[INTERFACETOKEN_BUFF_SIZE] = {0};
	char buf[INTERFACETOKEN_BUFF_SIZE] = {0};
	char *p = NULL;
	int i = 0;
	int j = 0;
	int skip_bytes = 8;

	// for android P/Q/R verson, skip 8/12/16 bytes;
	if (freecess_fw_version == 0)
		skip_bytes = 8;
	else if (freecess_fw_version == 1)
		skip_bytes = 12;
	else if (freecess_fw_version == 2)
		skip_bytes = 16;

	if ((flags & TF_ONE_WAY) && target
		&& task_euid(target).val > 10000
		&& (from_pid != target_pid)) {
		if (thread_group_is_frozen(target)) {
			if (data_size > skip_bytes) {
				if (0 == copy_from_user(buf_user, data,
					min_t(u64, data_size, INTERFACETOKEN_BUFF_SIZE - 2))) {
					p = &buf_user[skip_bytes];
					i = 0;
					j = skip_bytes + 1;
					while (i < INTERFACETOKEN_BUFF_SIZE && j < data_size && *p != '\0') {
						buf[i++] = *p;
						j += 2;
						p += 2;
					}
					if (i == INTERFACETOKEN_BUFF_SIZE) buf[i-1] = '\0';
				}
				binder_report(target, code, buf, flags & TF_ONE_WAY);
			}
		}
	}
}

/*
 * binder_alloc.c binder_alloc_new_buf_locked(): the receiver's async space is
 * running low. The space test is done by the caller (Rust); this part does
 * the frozen test and the report. binder_alloc.c looks the task up with
 * find_task_by_vpid(alloc->pid) and drops the RCU lock before using it; Rust
 * passes the process' group leader, which it holds a reference on, so no
 * lookup is needed.
 */
void rust_binder_freecess_buffer_full(struct task_struct *p, bool is_async)
{
	if (p && (thread_group_is_frozen(p) || p->jobctl & JOBCTL_TRAP_FREEZE))
		binder_report(p, -1, "free_buffer_full", is_async);
}

/* binder.c binder_in_transaction(): report to freecess why @uid is busy. */
void rust_binder_freecess_cfb_report(int uid, const char *reason)
{
	cfb_report(uid, reason);
}

#if !IS_ENABLED(CONFIG_ANDROID_BINDER_IPC)
/*
 * Without the C driver, Rust Binder provides the entry point freecess_pkg.c
 * calls. With the C driver built in, binder.c defines it and forwards to
 * Rust when Rust Binder is the active implementation.
 */
void binders_in_transcation(int uid)
{
	rust_binders_in_transcation(uid);
}
#endif
#endif /* CONFIG_SAMSUNG_FREECESS */

/*
 * binder.c binder_wakeup_thread_ilocked() and
 * binder_wakeup_poll_threads_ilocked(): boost the Binder thread that is about
 * to be woken up for new work when the waker is a foreground-ish task.
 */
void rust_binder_walt_boost(struct task_struct *task)
{
#ifdef CONFIG_SCHED_WALT
	if (task && current->signal &&
		(current->signal->oom_score_adj == 0) &&
		(current->prio < DEFAULT_PRIO))
		task->low_latency = true;
#endif
}

/*
 * binder.c binder_thread_read(): clear the boost once the woken thread has
 * received its BR_TRANSACTION/BR_REPLY.
 */
void rust_binder_walt_clear(void)
{
#ifdef CONFIG_SCHED_WALT
	if (current->low_latency)
		current->low_latency = false;
#endif
}
