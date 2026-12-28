/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * pps-gpio.h -- PPS client for GPIOs
 *
 * Copyright (C) 2011 James Nuss <jamesnuss@nanometrics.ca>
 */

#ifndef _PPS_GPIO_H
#define _PPS_GPIO_H

struct pps_gpio_platform_data {
	bool assert_falling_edge;
	bool capture_clear;
	unsigned int gpio_pin;
	const char *gpio_label;
};

#endif /* _PPS_GPIO_H */
