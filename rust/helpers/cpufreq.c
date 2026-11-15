// SPDX-License-Identifier: GPL-2.0

#include <linux/cpufreq.h>

/*
 * 4.19: cpufreq_register_em_with_opp() is v5.16 (energy model registration
 * through OPP); kernel::cpufreq is compiled out (see rust/kernel/lib.rs).
 */
#if 0 /* was: #ifdef CONFIG_CPU_FREQ */
__rust_helper void
rust_helper_cpufreq_register_em_with_opp(struct cpufreq_policy *policy)
{
	cpufreq_register_em_with_opp(policy);
}
#endif
