// SPDX-License-Identifier: GPL-2.0
/*
 *  Samsung Block Write Booster
 *
 *  Copyright (C) 2023 Jisoo Oh <jisoo2146.oh@samsung.com>
 *  Copyright (C) 2023 Changheun Lee <nanich.lee@samsung.com>
 *
 *  4.19 port: the UFS side is the existing Samsung turbo write callback
 *  (scsi_host_template::tw_ctrl -> ufshcd_tw_ctrl) of the internal disk's
 *  scsi_device instead of ufs_sec_wb_ctrl(). ufshcd keeps its own TW state
 *  and resets it on UFS reset / system suspend, so every request change is
 *  forwarded (no "already in this state" short cut here) and a reset notify
 *  re-applies the current request.
 */

#include <linux/sysfs.h>
#include <linux/module.h>
#include <linux/blk_types.h>
#include <linux/blkdev.h>
#include <linux/genhd.h>
#include <linux/timer.h>
#include <scsi/scsi_device.h>
#include <scsi/scsi_host.h>

#include "blk-sec.h"

#define MIN_ENABLE_MS 100
#define MAX_ENABLE_MS 5000

enum {
	WB_OFF = 0,
	WB_ON
};

struct blk_sec_wb {
	struct mutex lock;

	volatile unsigned long request;
	unsigned int state;

	struct work_struct ctrl_work;
	struct timer_list user_wb_off_timer;
};

static struct blk_sec_wb wb;
static bool wb_ready;

static struct scsi_device *internal_sdev(void)
{
	struct gendisk *gd = blk_sec_internal_disk();
	struct scsi_device *sdev;

	if (!gd || !gd->queue || !gd->queue->mq_ops)
		return NULL;

	sdev = gd->queue->queuedata;
	if (!sdev || !sdev->support_tw_lu || !sdev->host->hostt->tw_ctrl)
		return NULL;

	return sdev;
}

static void notify_wb_change(bool enabled)
{
#define BUF_SIZE 16
	char buf[BUF_SIZE];
	char *envp[] = { "NAME=BLK_SEC_WB", buf, NULL, };
	int ret;

	if (IS_ERR_OR_NULL(blk_sec_dev))
		return;

	memset(buf, 0, BUF_SIZE);
	snprintf(buf, BUF_SIZE, "ENABLED=%d", enabled);
	ret = kobject_uevent_env(&blk_sec_dev->kobj, KOBJ_CHANGE, envp);
	if (ret)
		pr_err("%s: couldn't send uevent (%d)", __func__, ret);
}

/*
 * don't call this function in interrupt context,
 * ufshcd_tw_ctrl() takes a mutex and resumes the host (runtime PM)
 *
 * Context: can sleep
 */
static int wb_ctrl(bool enable)
{
	struct scsi_device *sdev;
	int ret = 0;

	might_sleep();

	mutex_lock(&wb.lock);

	sdev = internal_sdev();
	if (!sdev) {
		ret = -ENODEV;
		goto out;
	}

	sdev->host->hostt->tw_ctrl(sdev, enable);

	if (wb.state != (enable ? WB_ON : WB_OFF)) {
		wb.state = enable ? WB_ON : WB_OFF;
		notify_wb_change(enable);
	}

out:
	mutex_unlock(&wb.lock);
	return ret;
}

static void wb_ctrl_work(struct work_struct *work)
{
	wb_ctrl(!!wb.request);
}

static void user_wb_off_handler(struct timer_list *timer)
{
	clear_bit(WB_REQ_USER, &wb.request);
	queue_work(blk_sec_common_wq, &wb.ctrl_work);
}

/*
 * Called after the UFS turbo write state was reset (UFS reset, system
 * suspend/resume). Re-apply the current request from process context.
 *
 * Context: any
 */
void blk_sec_wb_reset_notify(void)
{
	if (!wb_ready || !blk_sec_common_wq)
		return;

	queue_work(blk_sec_common_wq, &wb.ctrl_work);
}
EXPORT_SYMBOL(blk_sec_wb_reset_notify);

int blk_sec_wb_ctrl(bool enable, int req_type)
{
	if (req_type < 0 || req_type >= NR_WB_REQ_TYPE)
		return -EINVAL;

	if (!wb_ready)
		return -ENODEV;

	if (enable)
		set_bit(req_type, &wb.request);
	else
		clear_bit(req_type, &wb.request);

	return wb_ctrl(!!wb.request);
}
EXPORT_SYMBOL(blk_sec_wb_ctrl);

int blk_sec_wb_ctrl_async(bool enable, int req_type)
{
	if (req_type < 0 || req_type >= NR_WB_REQ_TYPE)
		return -EINVAL;

	if (!wb_ready || !blk_sec_common_wq)
		return -ENODEV;

	if (enable)
		set_bit(req_type, &wb.request);
	else
		clear_bit(req_type, &wb.request);

	queue_work(blk_sec_common_wq, &wb.ctrl_work);
	return 0;
}
EXPORT_SYMBOL(blk_sec_wb_ctrl_async);

bool blk_sec_wb_is_supported(struct gendisk *gd)
{
	struct scsi_device *sdev;

	if (!wb_ready || blk_sec_internal_disk() != gd)
		return false;

	sdev = internal_sdev();
	return sdev && sdev->request_queue == gd->queue;
}
EXPORT_SYMBOL(blk_sec_wb_is_supported);

static ssize_t request_show(struct kobject *kobj,
		struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%lx\n", wb.request);
}

static ssize_t state_show(struct kobject *kobj,
		struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%u\n", wb.state);
}

static ssize_t enable_ms_show(struct kobject *kobj,
		struct kobj_attribute *attr, char *buf)
{
	unsigned long expire_jiffies = wb.user_wb_off_timer.expires;
	unsigned long current_jiffies = jiffies;

	return scnprintf(buf, PAGE_SIZE, "%u\n",
			time_after(expire_jiffies, current_jiffies) ?
			jiffies_to_msecs(expire_jiffies - current_jiffies) : 0);
}

static ssize_t enable_ms_store(struct kobject *kobj,
		struct kobj_attribute *attr, const char *buf, size_t count)
{
	int wb_on_duration = 0;
	unsigned long expire_jiffies = 0;
	int ret;

	ret = kstrtoint(buf, 10, &wb_on_duration);
	if (ret)
		return ret;

	if (wb_on_duration <= 0)
		return count;

	if (wb_on_duration < MIN_ENABLE_MS)
		wb_on_duration = MIN_ENABLE_MS;
	if (wb_on_duration > MAX_ENABLE_MS)
		wb_on_duration = MAX_ENABLE_MS;

	expire_jiffies = jiffies + msecs_to_jiffies(wb_on_duration);
	if (time_after(expire_jiffies, wb.user_wb_off_timer.expires))
		mod_timer(&wb.user_wb_off_timer, expire_jiffies);

	blk_sec_wb_ctrl(true, WB_REQ_USER);

	return count;
}

static struct kobj_attribute request_attr = __ATTR_RO(request);
static struct kobj_attribute state_attr = __ATTR_RO(state);
static struct kobj_attribute enable_ms_attr =
__ATTR(enable_ms, 0644, enable_ms_show, enable_ms_store);

static const struct attribute *blk_sec_wb_attrs[] = {
	&request_attr.attr,
	&state_attr.attr,
	&enable_ms_attr.attr,
	NULL,
};

static struct kobject *blk_sec_wb_kobj;

static int __init blk_sec_wb_init(void)
{
	int retval;

	mutex_init(&wb.lock);
	wb.state = WB_OFF;
	INIT_WORK(&wb.ctrl_work, wb_ctrl_work);
	timer_setup(&wb.user_wb_off_timer, user_wb_off_handler, 0);

	blk_sec_wb_kobj = kobject_create_and_add("blk_sec_wb", kernel_kobj);
	if (!blk_sec_wb_kobj)
		return -ENOMEM;

	retval = sysfs_create_files(blk_sec_wb_kobj, blk_sec_wb_attrs);
	if (retval) {
		kobject_put(blk_sec_wb_kobj);
		return retval;
	}

	wb_ready = true;
	return 0;
}

static void __exit blk_sec_wb_exit(void)
{
	wb_ready = false;
	del_timer_sync(&wb.user_wb_off_timer);
	sysfs_remove_files(blk_sec_wb_kobj, blk_sec_wb_attrs);
	kobject_put(blk_sec_wb_kobj);
}

/* after blk_sec_common (module_init): late_initcall */
late_initcall(blk_sec_wb_init);
module_exit(blk_sec_wb_exit);
MODULE_LICENSE("GPL v2");
MODULE_AUTHOR("Jisoo Oh <jisoo2146.oh@samsung.com>");
MODULE_DESCRIPTION("Samsung write booster module in block layer");
MODULE_VERSION("1.0");
