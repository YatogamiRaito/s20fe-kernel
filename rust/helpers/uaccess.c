// SPDX-License-Identifier: GPL-2.0

#include <linux/uaccess.h>

__rust_helper unsigned long
rust_helper_copy_from_user(void *to, const void __user *from, unsigned long n)
{
	return copy_from_user(to, from, n);
}

__rust_helper unsigned long
rust_helper_copy_to_user(void __user *to, const void *from, unsigned long n)
{
	return copy_to_user(to, from, n);
}

/*
 * 4.19: arm64 defines INLINE_COPY_{FROM,TO}_USER, so _copy_{from,to}_user()
 * are static inline and not exported. Upstream reaches them the same way
 * since d99dc586ca7c ("uaccess: decouple INLINE_COPY_FROM_USER and
 * CONFIG_RUST"); here the inline functions still carry the _copy_* names
 * (the _inline_copy_* rename of 1f9a8286bc0c is not taken, C is unchanged).
 */
#ifdef INLINE_COPY_FROM_USER
__rust_helper unsigned long
rust_helper__copy_from_user(void *to, const void __user *from, unsigned long n)
{
	return _copy_from_user(to, from, n);
}
#endif

#ifdef INLINE_COPY_TO_USER
__rust_helper unsigned long
rust_helper__copy_to_user(void __user *to, const void *from, unsigned long n)
{
	return _copy_to_user(to, from, n);
}
#endif
