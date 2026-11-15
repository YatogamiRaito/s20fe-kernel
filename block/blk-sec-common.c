// SPDX-License-Identifier: GPL-2.0
/*
 *  Samsung specific module in block layer
 *
 *  Copyright (C) 2021 Manjong Lee <mj0123.lee@samsung.com>
 *  Copyright (C) 2021 Junho Kim <junho89.kim@samsung.com>
 *  Copyright (C) 2021 Changheun Lee <nanich.lee@samsung.com>
 *  Copyright (C) 2021 Seunghwan Hyun <seunghwan.hyun@samsung.com>
 *  Copyright (C) 2021 Tran Xuan Nam <nam.tx2@samsung.com>
 */

#include <linux/sysfs.h>
#include <linux/module.h>
#include <linux/blk_types.h>
#include <linux/blkdev.h>
#include <linux/genhd.h>
#include <linux/workqueue.h>
#include <linux/mmc/card.h>

#if IS_ENABLED(CONFIG_DRV_SAMSUNG)
#include <linux/sec_class.h>
#else
static struct class *blk_sec_class;
#endif

#include "blk-sec.h"
#include "../drivers/mmc/core/queue.h"

struct disk_info {
	/* fields related with target device itself */
	struct gendisk *gd;
	struct request_queue *queue;
};

struct device *blk_sec_dev;
EXPORT_SYMBOL(blk_sec_dev);

struct workqueue_struct *blk_sec_common_wq;
EXPORT_SYMBOL(blk_sec_common_wq);

static struct disk_info internal_disk;
static unsigned int internal_min_size_mb = 10 * 1024; /* 10GB */

#define SECTORS2MB(x) ((x) / 2 / 1024)

#define SCSI_DISK0_MAJOR 8
#define MMC_BLOCK_MAJOR 179
#define MAJOR8_DEV_NUM 16	/* maximum number of minor devices in scsi disk0 */
#define SCSI_MINORS 16		/* first minor number of scsi disk0 */
#define MMC_TARGET_DEV 16	/* number of mmc devices set of target (maximum 256) */
#define MMC_MINORS 8		/* first minor number of mmc disk */

static bool is_mmc_card(struct gendisk *disk)
{
	struct mmc_queue *mq = disk->queue->queuedata;
	struct mmc_card *card = mq->card;

	return card->type == MMC_TYPE_MMC;
}

static bool is_internal_disk(struct gendisk *disk)
{
	int size_mb;

	if (disk->flags & GENHD_FL_REMOVABLE)
		return false;

	if (disk->major == MMC_BLOCK_MAJOR && !is_mmc_card(disk))
		return false;

	size_mb = SECTORS2MB(get_capacity(disk));
	if (size_mb >= internal_min_size_mb)
		return true;

	return false;
}

static struct gendisk *find_disk(dev_t devno)
{
	struct gendisk *gd;
	int partno = 0;

	gd = get_gendisk(devno, &partno);
	if (!gd)
		return NULL;

	if (!partno && is_internal_disk(gd))
		return gd;

	put_disk_and_module(gd);
	return NULL;
}

static struct gendisk *find_internal_disk(void)
{
	struct gendisk *gd;
	int idx;

	for (idx = 0; idx < MAJOR8_DEV_NUM; idx++) {
		gd = find_disk(MKDEV(SCSI_DISK0_MAJOR, SCSI_MINORS * idx));
		if (gd)
			return gd;
	}

	for (idx = 0; idx < MMC_TARGET_DEV; idx++) {
		gd = find_disk(MKDEV(MMC_BLOCK_MAJOR, MMC_MINORS * idx));
		if (gd)
			return gd;
	}

	return NULL;
}

/* storage probes asynchronously; keep looking for a while after boot */
#define FIND_DISK_RETRY_MS	1000
#define FIND_DISK_MAX_RETRY	120

static DEFINE_MUTEX(internal_disk_lock);
static int find_disk_retry;

static void find_internal_disk_work(struct work_struct *work);
static DECLARE_DELAYED_WORK(find_disk_dwork, find_internal_disk_work);

static int init_internal_disk_info(void)
{
	struct gendisk *gd;
	int ret = 0;

	mutex_lock(&internal_disk_lock);
	if (!internal_disk.gd) {
		gd = find_internal_disk();
		if (unlikely(!gd)) {
			ret = -ENODEV;
		} else {
			internal_disk.queue = gd->queue;
			/* pairs with READ_ONCE() in blk_sec_internal_disk() */
			smp_store_release(&internal_disk.gd, gd);
			pr_info("blk_sec: internal disk is %s\n", gd->disk_name);
		}
	}
	mutex_unlock(&internal_disk_lock);

	return ret;
}

static void find_internal_disk_work(struct work_struct *work)
{
	if (!init_internal_disk_info())
		return;

	if (++find_disk_retry < FIND_DISK_MAX_RETRY)
		queue_delayed_work(system_wq, &find_disk_dwork,
				   msecs_to_jiffies(FIND_DISK_RETRY_MS));
	else
		pr_err("%s: can't find internal disk\n", __func__);
}

static inline void clear_internal_disk_info(void)
{
	cancel_delayed_work_sync(&find_disk_dwork);
	internal_disk.gd = NULL;
	internal_disk.queue = NULL;
}

/* Never sleeps: may be called from request completion (IRQ context). */
struct gendisk *blk_sec_internal_disk(void)
{
	struct gendisk *gd = smp_load_acquire(&internal_disk.gd);

	if (unlikely(!gd) && find_disk_retry >= FIND_DISK_MAX_RETRY)
		queue_delayed_work(system_wq, &find_disk_dwork, 0);

	return gd;
}
EXPORT_SYMBOL(blk_sec_internal_disk);

static int blk_sec_uevent(struct device *dev, struct kobj_uevent_env *env)
{
	return add_uevent_var(env, "DEVNAME=%s", dev->kobj.name);
}

static struct device_type blk_sec_type = {
	.uevent = blk_sec_uevent,
};

static int __init blk_sec_common_init(void)
{
#if IS_ENABLED(CONFIG_DRV_SAMSUNG)
	blk_sec_dev = sec_device_create(NULL, "blk_sec");
	if (IS_ERR(blk_sec_dev)) {
		pr_err("%s: Failed to create blk_sec device\n", __func__);
		return PTR_ERR(blk_sec_dev);
	}
#else
	blk_sec_class = class_create(THIS_MODULE, "blk_sec");
	if (IS_ERR(blk_sec_class)) {
		pr_err("%s: couldn't create blk_sec class\n", __func__);
		return PTR_ERR(blk_sec_class);
	}

	blk_sec_dev = device_create(blk_sec_class, NULL, MKDEV(0, 0), NULL, "blk_sec");
	if (IS_ERR(blk_sec_dev)) {
		pr_err("%s: Failed to create blk_sec device\n", __func__);
		class_destroy(blk_sec_class);
		return PTR_ERR(blk_sec_dev);
	}
#endif

	blk_sec_dev->type = &blk_sec_type;

	blk_sec_common_wq = create_freezable_workqueue("blk_sec_common");

	queue_delayed_work(system_wq, &find_disk_dwork, 0);

	return 0;
}

static void __exit blk_sec_common_exit(void)
{
#if IS_ENABLED(CONFIG_DRV_SAMSUNG)
	sec_device_destroy(blk_sec_dev->devt);
#else
	device_destroy(blk_sec_class, MKDEV(0, 0));
	class_destroy(blk_sec_class);
#endif

	clear_internal_disk_info();
}

module_init(blk_sec_common_init);
module_exit(blk_sec_common_exit);
MODULE_LICENSE("GPL v2");
MODULE_AUTHOR("Changheun Lee <nanich.lee@samsung.com>");
MODULE_DESCRIPTION("Samsung specific module in block layer");
MODULE_VERSION("1.0");
