// SPDX-License-Identifier: GPL-2.0

/* 4.19: the auxiliary bus is v5.11; kernel::auxiliary needs CONFIG_AUXILIARY_BUS. */
#if __has_include(<linux/auxiliary_bus.h>)
#include <linux/auxiliary_bus.h>

__rust_helper void
rust_helper_auxiliary_device_uninit(struct auxiliary_device *adev)
{
	return auxiliary_device_uninit(adev);
}

__rust_helper void
rust_helper_auxiliary_device_delete(struct auxiliary_device *adev)
{
	return auxiliary_device_delete(adev);
}
#endif
