// SPDX-License-Identifier: GPL-2.0

#include <linux/spinlock.h>

/*
 * 4.19: no local_interrupt_disable() (include/linux/interrupt_rc.h and the
 * kernel/softirq.c counters are an ACK backport of upstream v7.3); the Rust
 * SpinLockIrq/interrupt module is compiled out.
 */
#if __has_include(<linux/interrupt_rc.h>)
__rust_helper void rust_helper_local_interrupt_disable(void)
{
	local_interrupt_disable();
}

__rust_helper void rust_helper_local_interrupt_enable(void)
{
	local_interrupt_enable();
}
#endif
