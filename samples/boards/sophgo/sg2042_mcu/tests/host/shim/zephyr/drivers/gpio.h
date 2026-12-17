/* SPDX-FileCopyrightText: Copyright The Zephyr Project Contributors
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef SHIM_ZEPHYR_GPIO_H
#define SHIM_ZEPHYR_GPIO_H

#include <zephyr/device.h>

typedef unsigned int gpio_flags_t;
struct gpio_dt_spec {
	const char *name;
};

#define GPIO_DT_SPEC_GET(node, prop) { .name = #prop }
#define GPIO_OUTPUT_INACTIVE 0U
#define GPIO_OUTPUT_ACTIVE 1U
#define GPIO_INPUT 2U

static inline bool gpio_is_ready_dt(const struct gpio_dt_spec *pin)
{
	return pin->name != NULL;
}

int gpio_pin_configure_dt(const struct gpio_dt_spec *pin, gpio_flags_t flags);
int gpio_pin_set_dt(const struct gpio_dt_spec *pin, int level);
int gpio_pin_get_dt(const struct gpio_dt_spec *pin);
int gpio_pin_toggle_dt(const struct gpio_dt_spec *pin);

#endif
