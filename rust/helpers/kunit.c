// SPDX-License-Identifier: GPL-2.0

/* 4.19: no KUnit. */
#if __has_include(<kunit/test-bug.h>)
#include <kunit/test-bug.h>

__rust_helper struct kunit *rust_helper_kunit_get_current_test(void)
{
	return kunit_get_current_test();
}
#endif
