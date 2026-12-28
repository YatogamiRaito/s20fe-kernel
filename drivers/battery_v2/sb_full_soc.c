/*
 *  sb_full_soc.c
 *  Samsung Mobile Battery Full SoC Module
 *
 *  Copyright (C) 2023 Samsung Electronics
 *
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 */

#include <linux/of.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/device.h>
#include <linux/module.h>
#include <linux/platform_device.h>

#include "include/sb_full_soc.h"
#include "include/sec_battery.h"

struct sb_full_soc {
	/* written from sysfs, used by the monitor work; protected by lock */
	int full_capacity;
	unsigned int full_cap_event;
	bool full_cap_update;
	bool pass_through;

	/* capacity held by pass_through, 0 if none; used by the monitor work only */
	int pass_through_cap;

	bool is_eu_eco_rechg;
	bool eu_eco_rechg_state;
	sec_battery_recharge_condition_t old_recharge_condition_type;
	unsigned int old_recharge_condition_soc;

	bool eu_eco_chg_done;

	struct mutex lock;
	struct wakeup_source *ws;
	struct delayed_work eu_eco_work;

	struct sec_battery_info *battery;
};

enum {
	SB_FULL_CAP_EVENT_NONE = 0,
	SB_FULL_CAP_EVENT_HIGHSOC,
	SB_FULL_CAP_EVENT_SLEEP,
	SB_FULL_CAP_EVENT_OPTION,
};

#define MAX_CAP_EVENT_STR	16
#define DEF_ECO_RECHG_DIF	5
#define DEF_RECHG_SOC_DIF	2
#define MIN_HIGHSOC_CAP	50
#define MIN_PASS_THROUGH_CAP	20

static int conv_full_cap_event_value(const char *str)
{
	if (str == NULL)
		return SB_FULL_CAP_EVENT_NONE;

	if (!strncmp(str, "HIGHSOC", MAX_CAP_EVENT_STR))
		return SB_FULL_CAP_EVENT_HIGHSOC;

	if (!strncmp(str, "SLEEP", MAX_CAP_EVENT_STR))
		return SB_FULL_CAP_EVENT_SLEEP;

	if (!strncmp(str, "OPTION", MAX_CAP_EVENT_STR))
		return SB_FULL_CAP_EVENT_OPTION;

	return SB_FULL_CAP_EVENT_NONE;
}

static const char *conv_full_cap_str(unsigned int val)
{
	switch (val) {
	case SB_FULL_CAP_EVENT_HIGHSOC:
		return "HIGHSOC";
	case SB_FULL_CAP_EVENT_SLEEP:
		return "SLEEP";
	case SB_FULL_CAP_EVENT_OPTION:
		return "OPTION";
	}

	return "NONE";
}

int get_full_capacity(struct sb_full_soc *fs)
{
	if (fs == NULL)
		return 100;

	return fs->full_capacity;
}
EXPORT_SYMBOL(get_full_capacity);

bool is_full_capacity(struct sb_full_soc *fs)
{
	if (fs == NULL)
		return false;

	return ((fs->full_capacity > 0) && (fs->full_capacity < 100));
}
EXPORT_SYMBOL(is_full_capacity);

/* usb suspend mode of pd max power 0, see sec_bat_cable_work() */
static bool sb_full_soc_is_pd_power_zero(struct sec_battery_info *battery)
{
	return is_pd_wire_type(battery->cable_type) && battery->charge_power == 0;
}

/*
 * There is no charging vote in this driver: the last sec_bat_set_charge() wins.
 * So the charger is only touched here when nothing else holds it off. The
 * temperature check, the slate mode and the cable work restart charging by
 * themselves when their reason is gone.
 */
static bool sb_full_soc_can_charge(struct sec_battery_info *battery)
{
	if (battery->health != POWER_SUPPLY_HEALTH_GOOD || battery->swelling_mode)
		return false;

	if (is_nocharge_type(battery->cable_type) || is_slate_mode(battery) ||
		(battery->current_event & SEC_BAT_CURRENT_EVENT_USB_SUSPENDED))
		return false;

	if (sb_full_soc_is_pd_power_zero(battery))
		return false;

	return true;
}

/* pass_through keeps the charger off and nothing else is wrong */
bool is_pass_through_hold(struct sec_battery_info *battery)
{
	unsigned int hold = BATT_MISC_EVENT_PASS_THROUGH | BATT_MISC_EVENT_FULL_CAPACITY;

	return (battery->misc_event & hold) == hold &&
		battery->status == POWER_SUPPLY_STATUS_NOT_CHARGING &&
		battery->health == POWER_SUPPLY_HEALTH_GOOD && !battery->swelling_mode;
}
EXPORT_SYMBOL(is_pass_through_hold);

bool is_eu_eco_rechg(struct sb_full_soc *fs)
{
	if (fs == NULL)
		return false;

	return fs->is_eu_eco_rechg;
}
EXPORT_SYMBOL(is_eu_eco_rechg);

bool check_eu_eco_full_status(struct sec_battery_info *battery)
{
	struct sb_full_soc *fs = battery->fs;

	if (fs == NULL)
		return false;

	/* eu_eco_work() had to wait */
	if (fs->is_eu_eco_rechg != fs->eu_eco_rechg_state) {
		__pm_stay_awake(fs->ws);
		queue_delayed_work(battery->monitor_wqueue, &fs->eu_eco_work, 0);
	}

	if ((!fs->is_eu_eco_rechg) ||
		(battery->status != POWER_SUPPLY_STATUS_FULL)) {
		fs->eu_eco_chg_done = false;
		return false;
	}

	if (battery->capacity >= 100) {
		fs->eu_eco_chg_done = true;
	} else if (fs->eu_eco_chg_done) {
		fs->eu_eco_chg_done = false;

		if ((battery->is_recharging) ||
			(battery->charging_mode == SEC_BATTERY_CHARGING_2ND)) {
			pr_info("%s: fixed the 2nd fullcharged!!!(%d, %d)\n",
				__func__, battery->is_recharging, battery->charging_mode);
			return true;
		}
	}

	return false;
}
EXPORT_SYMBOL(check_eu_eco_full_status);

static void enable_eu_eco_rechg(struct sec_battery_info *battery)
{
	battery->pdata->recharge_condition_type = SEC_BATTERY_RECHARGE_CONDITION_SOC;
	battery->pdata->recharge_condition_soc = 100 - DEF_ECO_RECHG_DIF;
}

static void disable_eu_eco_rechg(struct sec_battery_info *battery)
{
	struct sb_full_soc *fs = battery->fs;

	battery->pdata->recharge_condition_type = fs->old_recharge_condition_type;
	battery->pdata->recharge_condition_soc = fs->old_recharge_condition_soc;
}

bool check_eu_eco_rechg_ui_condition(struct sec_battery_info *battery)
{
	if (battery->pdata->recharge_condition_type & SEC_BATTERY_RECHARGE_CONDITION_SOC)
		return (battery->capacity <= battery->pdata->recharge_condition_soc);

	return false;
}
EXPORT_SYMBOL(check_eu_eco_rechg_ui_condition);

static void eu_eco_work(struct work_struct *work)
{
	struct sb_full_soc *fs = container_of(work, struct sb_full_soc, eu_eco_work.work);
	struct sec_battery_info *battery = fs->battery;
	union power_supply_propval value = {0, };

	pr_info("%s: start (%d, %d, %d, %d)\n",
		__func__,
		fs->eu_eco_rechg_state, fs->is_eu_eco_rechg,
		battery->status, battery->capacity);

	mutex_lock(&fs->lock);
	if (fs->is_eu_eco_rechg == fs->eu_eco_rechg_state)
		goto end_work;

	/* wait: leaving the eco mode here would show 100% for a battery that is not full */
	if (!fs->eu_eco_rechg_state && battery->status == POWER_SUPPLY_STATUS_FULL &&
		battery->capacity < 100 && !sb_full_soc_can_charge(battery))
		goto end_work;

	if (fs->eu_eco_rechg_state)
		enable_eu_eco_rechg(battery);
	else
		disable_eu_eco_rechg(battery);

	if ((battery->status != POWER_SUPPLY_STATUS_FULL) ||
		(battery->capacity >= 100))
		goto update_state;

	if (fs->eu_eco_rechg_state) {
		pr_info("%s : Update fg scale to %d%%\n", __func__, battery->capacity);
		value.intval = 99;
		psy_do_property(battery->pdata->fuelgauge_name, set,
			POWER_SUPPLY_PROP_CHARGE_FULL, value);
	} else {
		sec_bat_set_charging_status(battery, POWER_SUPPLY_STATUS_CHARGING);
		battery->is_recharging = false;
		battery->charging_mode = SEC_BATTERY_CHARGING_1ST;
		sec_bat_set_charge(battery, SEC_BAT_CHG_MODE_CHARGING);
		battery->polling_count = 1;	/* with the temperature check */
		pr_info("%s: battery status full -> charging, Cap(%d)\n",
			__func__, battery->capacity);
		value.intval = POWER_SUPPLY_STATUS_CHARGING;
		psy_do_property(battery->pdata->wireless_charger_name, set,
			POWER_SUPPLY_PROP_STATUS, value);
	}

	/* start polling work */
	__pm_stay_awake(battery->monitor_wake_lock);
	queue_delayed_work(battery->monitor_wqueue, &battery->monitor_work, 0);

update_state:
	pr_info("%s: update eu eco rechg(%d --> %d)\n",
		__func__, fs->is_eu_eco_rechg, fs->eu_eco_rechg_state);
	fs->is_eu_eco_rechg = fs->eu_eco_rechg_state;
end_work:
	mutex_unlock(&fs->lock);
	__pm_relax(fs->ws);
}

static ssize_t
sb_full_soc_show_attrs(struct device *, struct device_attribute *, char *);
static ssize_t
sb_full_soc_store_attrs(struct device *, struct device_attribute *, const char *, size_t);

#define SB_FULL_SOC_ATTR(_name)	\
{	\
	.attr = {.name = #_name, .mode = 0664},	\
	.show = sb_full_soc_show_attrs,	\
	.store = sb_full_soc_store_attrs,	\
}

enum sec_bat_attrs {
	BATT_FULL_CAPACITY = 0,
	BATT_SOC_RECHG,
	PASS_THROUGH,
#if defined(CONFIG_ENG_BATTERY_CONCEPT)
	BATT_FULL_CAP_EVENT,
	BATT_FULL_SOC_TEST,
#endif
};

static struct device_attribute sb_full_soc_attrs[] = {
	SB_FULL_SOC_ATTR(batt_full_capacity),
	SB_FULL_SOC_ATTR(batt_soc_rechg),
	SB_FULL_SOC_ATTR(pass_through),
#if defined(CONFIG_ENG_BATTERY_CONCEPT)
	SB_FULL_SOC_ATTR(batt_full_cap_event),
	SB_FULL_SOC_ATTR(batt_full_soc_test),
#endif
};


static ssize_t sb_full_soc_show_attrs(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct power_supply *psy = dev_get_drvdata(dev);
	struct sec_battery_info *battery = power_supply_get_drvdata(psy);
	const ptrdiff_t offset = attr - sb_full_soc_attrs;
	int i = 0;

	switch (offset) {
	case BATT_FULL_CAPACITY:
		i += scnprintf(buf, PAGE_SIZE, "%d\n", get_full_capacity(battery->fs));
		break;
	case BATT_SOC_RECHG:
		i += scnprintf(buf, PAGE_SIZE, "%d\n", is_eu_eco_rechg(battery->fs));
		break;
	case PASS_THROUGH:
		i += scnprintf(buf, PAGE_SIZE, "%d\n", battery->fs->pass_through);
		break;
#if defined(CONFIG_ENG_BATTERY_CONCEPT)
	case BATT_FULL_CAP_EVENT:
		i += scnprintf(buf, PAGE_SIZE, "%s\n",
			conv_full_cap_str(battery->fs->full_cap_event));
		break;
	case BATT_FULL_SOC_TEST:
		i += scnprintf(buf, PAGE_SIZE, "%d, 0x%x, %d\n",
			is_eu_eco_rechg(battery->fs),
			battery->pdata->recharge_condition_type,
			battery->pdata->recharge_condition_soc);
		break;
#endif
	default:
		return -EINVAL;
	}

	return i;
}

static ssize_t sb_full_soc_store_attrs(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct power_supply *psy = dev_get_drvdata(dev);
	struct sec_battery_info *battery = power_supply_get_drvdata(psy);
	const ptrdiff_t offset = attr - sb_full_soc_attrs;

	switch (offset) {
	case BATT_FULL_CAPACITY:
	{
		struct sb_full_soc *fs = battery->fs;
		unsigned int full_cap_event = SB_FULL_CAP_EVENT_NONE;
		char cap_event[MAX_CAP_EVENT_STR] = { 0, };
		int x = 0;
		bool is_changed = false;

		if (sscanf(buf, "%10d %15s", &x, cap_event) < 1) {
			pr_info("%s: invalid arguments\n", __func__);
			return -EINVAL;
		} else if (x < 0 || x > 100) {
			pr_info("%s: out of range(%d)\n", __func__, x);
			break;
		}
		full_cap_event = conv_full_cap_event_value(cap_event);
		/* HIGHSOC discharges the battery down to the limit */
		if (full_cap_event == SB_FULL_CAP_EVENT_HIGHSOC && x > 0 && x < MIN_HIGHSOC_CAP) {
			pr_info("%s: too low for highsoc(%d)\n", __func__, x);
			break;
		}

		/* the monitor work applies it: it owns the charging state */
		mutex_lock(&fs->lock);
		if (fs->full_capacity != x || fs->full_cap_event != full_cap_event) {
			fs->full_capacity = x;
			fs->full_cap_event = full_cap_event;
			fs->full_cap_update = true;
			is_changed = true;
		}
		mutex_unlock(&fs->lock);

		if (is_changed) {
			__pm_stay_awake(battery->monitor_wake_lock);
			mod_delayed_work(battery->monitor_wqueue, &battery->monitor_work, 0);
		}
		pr_info("%s: %s full cap(%d, %s)\n",
			__func__, (is_changed ? "set" : "same"), x, conv_full_cap_str(full_cap_event));
	}
		break;
	case BATT_SOC_RECHG:
	{
		int x = 0;

		if (sscanf(buf, "%10d\n", &x) != 1) {
			pr_info("%s: invalid arguments\n", __func__);
			return -EINVAL;
		}

		mutex_lock(&battery->fs->lock);
		battery->fs->eu_eco_rechg_state = !!x;

		/* start eu eco work */
		__pm_stay_awake(battery->fs->ws);
		queue_delayed_work(battery->monitor_wqueue, &battery->fs->eu_eco_work, 0);
		mutex_unlock(&battery->fs->lock);

		pr_info("%s: set eu eco rechg(%d)\n", __func__, !!x);
	}
		break;
	case PASS_THROUGH:
	{
		struct sb_full_soc *fs = battery->fs;
		bool is_changed = false;
		int x = 0;

		if (sscanf(buf, "%10d\n", &x) != 1) {
			pr_info("%s: invalid arguments\n", __func__);
			return -EINVAL;
		}

		mutex_lock(&fs->lock);
		if (fs->pass_through != !!x) {
			fs->pass_through = !!x;
			fs->full_cap_update = true;
			is_changed = true;
		}
		mutex_unlock(&fs->lock);

		if (is_changed) {
			__pm_stay_awake(battery->monitor_wake_lock);
			mod_delayed_work(battery->monitor_wqueue, &battery->monitor_work, 0);
		}
		pr_info("%s: %s pass through(%d)\n",
			__func__, (is_changed ? "set" : "same"), !!x);
	}
		break;
#if defined(CONFIG_ENG_BATTERY_CONCEPT)
	case BATT_FULL_CAP_EVENT:
		break;
	case BATT_FULL_SOC_TEST:
	{
		int x;

		if (sscanf(buf, "%10d\n", &x) != 1) {
			pr_info("%s: invalid arguments\n", __func__);
			return -EINVAL;
		}

		battery->pdata->recharge_condition_soc = x;
	}
		break;
#endif
	default:
		return -EINVAL;
	}

	return count;
}

static int sb_full_soc_create_attrs(struct device *dev)
{
	unsigned long i = 0;
	int rc = 0;

	for (i = 0; i < ARRAY_SIZE(sb_full_soc_attrs); i++) {
		rc = device_create_file(dev, &sb_full_soc_attrs[i]);
		if (rc)
			goto create_attrs_failed;
	}
	goto create_attrs_succeed;

create_attrs_failed:
	while (i--)
		device_remove_file(dev, &sb_full_soc_attrs[i]);
create_attrs_succeed:
	return rc;
}

/*
 * The swelling check leaves its mode without restoring the float voltage when
 * the limit stops charging, and the aging step is not written in the swelling
 * mode. Start again from the normal voltage: the swelling check of the same
 * monitor work lowers it when the temperature still asks for that.
 */
static void sb_full_soc_restore_vfloat(struct sec_battery_info *battery)
{
#if defined(CONFIG_BATTERY_SWELLING)
	union power_supply_propval val = {0, };

	psy_do_property(battery->pdata->charger_name, get,
		POWER_SUPPLY_PROP_VOLTAGE_MAX, val);
	if (val.intval == battery->pdata->swelling_normal_float_voltage)
		return;

	val.intval = battery->pdata->swelling_normal_float_voltage;
	psy_do_property(battery->pdata->charger_name, set,
		POWER_SUPPLY_PROP_VOLTAGE_MAX, val);
	pr_info("%s: float voltage = %d\n", __func__, val.intval);
#endif
}

static void sb_full_soc_hold(struct sec_battery_info *battery, int chg_mode)
{
	/* the temperature check does not clear this one while the limit is on */
	if (battery->health == POWER_SUPPLY_HEALTH_GOOD)
		battery->is_abnormal_temp = false;

	sec_bat_set_charging_status(battery, POWER_SUPPLY_STATUS_NOT_CHARGING);
	sec_bat_set_charge(battery, chg_mode);
}

/* runs in the monitor work only */
void sec_bat_recov_full_capacity(struct sec_battery_info *battery)
{
	/* the temperature check would start charging without the event: keep it */
	if (sb_full_soc_is_pd_power_zero(battery))
		return;

	sec_bat_set_misc_event(battery, 0, BATT_MISC_EVENT_FULL_CAPACITY);

	/* the time at the limit is no charging time, do not count it */
	battery->expired_time = battery->pdata->expired_time;
	battery->prev_safety_time = 0;

	if (!sb_full_soc_can_charge(battery) ||
		(battery->status != POWER_SUPPLY_STATUS_NOT_CHARGING &&
		 battery->status != POWER_SUPPLY_STATUS_CHARGING))
		return;

	battery->is_abnormal_temp = false;
	sb_full_soc_restore_vfloat(battery);

	/* no 2nd charging or recharging below 100%, no mode if the cable came at the limit */
	if (battery->capacity < 100 ||
		battery->charging_mode == SEC_BATTERY_CHARGING_NONE) {
		battery->is_recharging = false;
		battery->charging_mode = SEC_BATTERY_CHARGING_1ST;
	}

#if defined(CONFIG_ENABLE_FULL_BY_SOC)
	if (battery->capacity >= 100)
		sec_bat_set_charging_status(battery, POWER_SUPPLY_STATUS_FULL);
	else
#endif
		sec_bat_set_charging_status(battery, POWER_SUPPLY_STATUS_CHARGING);
	sec_bat_set_charge(battery, SEC_BAT_CHG_MODE_CHARGING);

	/* no short routine now: check the temperature and set the current at once */
	battery->polling_count = 1;
}
EXPORT_SYMBOL(sec_bat_recov_full_capacity);

/*
 * Pass through (pause charging while gaming): hold the capacity the battery had
 * when it was turned on, so the phone runs on the cable. Newer devices do this
 * with the direct charger; here the switching charger feeds the system with
 * charging off, the same way as at the full capacity limit.
 */
static int sb_full_soc_get_pass_through_cap(struct sec_battery_info *battery, bool enable)
{
	struct sb_full_soc *fs = battery->fs;
	int cap = fs->pass_through_cap;

	if (!enable || !is_wired_type(battery->cable_type) ||
		is_nocharge_type(battery->cable_type) ||
		battery->status == POWER_SUPPLY_STATUS_DISCHARGING)
		cap = 0;
	else if (!cap && battery->capacity > MIN_PASS_THROUGH_CAP)
		cap = battery->capacity;

	if (cap != fs->pass_through_cap) {
		pr_info("%s: %d -> %d\n", __func__, fs->pass_through_cap, cap);
		fs->pass_through_cap = cap;
		sec_bat_set_misc_event(battery, cap ? BATT_MISC_EVENT_PASS_THROUGH : 0,
			BATT_MISC_EVENT_PASS_THROUGH);
	}

	return cap;
}

/* runs in the monitor work, before the temperature and the swelling check */
void sec_bat_check_full_capacity(struct sec_battery_info *battery)
{
	struct sb_full_soc *fs = battery->fs;
	int full_capacity, pt_cap, chg_mode = SEC_BAT_CHG_MODE_CHARGING_OFF;
	unsigned int event;
	bool update, pass_through;

	if (fs == NULL)
		return;

	mutex_lock(&fs->lock);
	full_capacity = fs->full_capacity;
	event = fs->full_cap_event;
	update = fs->full_cap_update;
	pass_through = fs->pass_through;
	fs->full_cap_update = false;
	mutex_unlock(&fs->lock);

	pt_cap = sb_full_soc_get_pass_through_cap(battery, pass_through);
	if (pt_cap) {
		/* the lower limit wins, but do not discharge the battery meanwhile */
		if (full_capacity <= 0 || full_capacity > pt_cap)
			full_capacity = pt_cap;
		event = SB_FULL_CAP_EVENT_NONE;
	}

	if (full_capacity <= 0 || full_capacity >= 100 ||
		battery->status == POWER_SUPPLY_STATUS_DISCHARGING) {
		if (battery->misc_event & BATT_MISC_EVENT_FULL_CAPACITY) {
			pr_info("%s: full_capacity(%d) status(%d)\n",
				__func__, full_capacity, battery->status);
			sec_bat_recov_full_capacity(battery);
		}
		return;
	}

	/* HIGHSOC: run on the battery until it is down to the limit */
	if (event == SB_FULL_CAP_EVENT_HIGHSOC && battery->capacity > full_capacity)
		chg_mode = SEC_BAT_CHG_MODE_BUCK_OFF;

	if (battery->misc_event & BATT_MISC_EVENT_FULL_CAPACITY) {
		if (battery->capacity <= full_capacity - DEF_RECHG_SOC_DIF ||
			(battery->capacity < full_capacity &&
			 (update || battery->status == POWER_SUPPLY_STATUS_CHARGING))) {
			pr_info("%s : start re-charging(%d, %d) status(%d)\n",
				__func__, battery->capacity, full_capacity, battery->status);
			sec_bat_recov_full_capacity(battery);
		} else if ((battery->status != POWER_SUPPLY_STATUS_NOT_CHARGING ||
			battery->charger_mode != chg_mode) &&
			sb_full_soc_can_charge(battery)) {
			/* the cable, the event or the temperature changed at the limit */
			sb_full_soc_hold(battery, chg_mode);
		}
	} else if (battery->capacity >= full_capacity) {
		union power_supply_propval value = {0, };

		pr_info("%s : stop charging(%d, %d, %s)\n", __func__,
			battery->capacity, full_capacity, conv_full_cap_str(event));
		sec_bat_set_misc_event(battery, BATT_MISC_EVENT_FULL_CAPACITY,
			BATT_MISC_EVENT_FULL_CAPACITY);

		/* held off for another reason: the branch above follows when it is gone */
		if (!sb_full_soc_can_charge(battery) && battery->charging_block)
			return;

		sb_full_soc_hold(battery, chg_mode);

		if (is_wireless_fake_type(battery->cable_type)) {
			value.intval = POWER_SUPPLY_STATUS_FULL;
			psy_do_property(battery->pdata->wireless_charger_name, set,
				POWER_SUPPLY_PROP_STATUS, value);
		}
	}
}
EXPORT_SYMBOL(sec_bat_check_full_capacity);

int sb_full_soc_init(struct sec_battery_info *battery)
{
	struct sb_full_soc *fs;
	int ret = 0;

	fs = kzalloc(sizeof(struct sb_full_soc), GFP_KERNEL);
	if (!fs)
		return -ENOMEM;

	fs->ws = wakeup_source_register(battery->dev, "full-soc");
	if (!fs->ws) {
		pr_err("%s: failed to register wakeup\n", __func__);
		ret = -ENOMEM;
		goto err_ws;
	}

	mutex_init(&fs->lock);
	INIT_DELAYED_WORK(&fs->eu_eco_work, eu_eco_work);

	fs->battery = battery;
	fs->full_cap_event = SB_FULL_CAP_EVENT_NONE;
	fs->old_recharge_condition_type = battery->pdata->recharge_condition_type;
	fs->old_recharge_condition_soc = battery->pdata->recharge_condition_soc;

	/* the monitor work is running already and the nodes use battery->fs */
	smp_store_release(&battery->fs, fs);

	ret = sb_full_soc_create_attrs(&battery->psy_bat->dev);
	if (ret)	/* keep fs, the monitor work may be using it */
		pr_err("%s: failed to create attrs(%d)\n", __func__, ret);

	return ret;

err_ws:
	kfree(fs);
	return ret;
}
EXPORT_SYMBOL(sb_full_soc_init);
