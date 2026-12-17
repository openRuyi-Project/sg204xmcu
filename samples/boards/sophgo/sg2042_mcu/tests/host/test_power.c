/* SPDX-FileCopyrightText: Copyright The Zephyr Project Contributors
 * SPDX-License-Identifier: Apache-2.0
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/kernel.h>

#define k_busy_wait(us) (shim_uptime_ms += (us) / 1000)
#include "../../src/power.c"

int64_t shim_uptime_ms;
static int64_t enabled_at, first_release, removed_at;
static int core_ok = 1, ddr_ok = 1;
static bool online, reset_held, atx, glitch, drop_after_release;
static int key_level;
static int switch_level;
static int vddq_ok = 1;
static bool evb_test;
static unsigned int evb_switch_reads;

static bool pioneer_only(const struct gpio_dt_spec *pin)
{
	return pin == &atx_on || pin == &soft_off || pin == &soft_reset ||
	       pin == &power_key || pin == &reset_key;
}

int k_work_reschedule(struct k_work_delayable *work, k_timeout_t delay)
{
	assert(work == &input_work && delay.ms == POWER_POLL_MS);
	return 0;
}

void sg2042_host_set_online(bool enable)
{
	if (enable) {
		assert((evb_test ? switch_level == 1 : atx) && reset_held);
	}
	online = enable;
}

void sg2042_host_power_off(void)
{
	sg2042_host_set_online(false);
}

int gpio_pin_configure_dt(const struct gpio_dt_spec *pin, gpio_flags_t flags)
{
	if (evb_test) {
		assert(!pioneer_only(pin));
	} else {
		assert(pin != &evb_power_ok && pin != &evb_ddr01_good && pin != &evb_ddr23_good);
	}
	if (pin == &host_reset) {
		reset_held = flags == GPIO_OUTPUT_ACTIVE;
	}
	return 0;
}

int gpio_pin_toggle_dt(const struct gpio_dt_spec *pin)
{
	assert(pin == &status_led);
	return 0;
}

int gpio_pin_set_dt(const struct gpio_dt_spec *pin, int level)
{
	assert(!evb_test || !pioneer_only(pin));
	if (strcmp(pin->name, "atx_on_gpios") == 0) {
		atx = level != 0;
		if (atx) {
			enabled_at = shim_uptime_ms;
			first_release = -1;
		} else {
			assert(!online && reset_held);
			removed_at = shim_uptime_ms;
		}
	}
	if (strcmp(pin->name, "host_reset_gpios") == 0) {
		reset_held = level != 0;
		if (!reset_held && first_release < 0) {
			first_release = shim_uptime_ms;
		}
	}
	return 0;
}

int gpio_pin_get_dt(const struct gpio_dt_spec *pin)
{
	int64_t elapsed = shim_uptime_ms - enabled_at;

	assert(!evb_test || !pioneer_only(pin));
	if (pin == &evb_power_ok) {
		evb_switch_reads++;
		return switch_level;
	}
	if (pin == &evb_ddr01_good || pin == &evb_ddr23_good) {
		assert(evb_test);
		return vddq_ok;
	}
	if (pin == &power_key) {
		return key_level;
	}
	if (pin == &reset_key) {
		return 0;
	}
	assert(pin == &vddc_good || pin == &ddr_good);
	if (glitch && elapsed < 70) {
		return elapsed >= 42 && elapsed < 44;
	}
	if (drop_after_release && first_release >= 0) {
		return 0;
	}
	return pin == &vddc_good ? core_ok : ddr_ok;
}

static void check_off(void)
{
	assert(!atx && !online && reset_held && !sg2042_power_is_on());
}

static void test_evb(void)
{
	assert(sg2042_power_off() == 0);
	initialized = false;
	evb_test = true;
	assert(sg2042_power_init(SG2042_EVB, SG2042_START_AUTO) == 0);
	shim_uptime_ms += 2000;
	poll_work(NULL);
	check_off();
	assert(evb_switch_reads != 0U);
	assert(sg2042_power_on() == -EHOSTDOWN);

	switch_level = 1;
	poll_work(NULL);
	assert(online && sg2042_power_is_on() && !atx);
	assert(sg2042_power_soft_reset() == -ENOTSUP);
	assert(sg2042_power_soft_off() == -ENOTSUP);
	assert(sg2042_power_off() == 0);
	poll_work(NULL);
	check_off();
	/* Software shutdown stays latched until an off/on transition. */
	switch_level = 0;
	poll_work(NULL);
	switch_level = 1;
	poll_work(NULL);
	assert(online && sg2042_power_is_on());

	switch_level = 0;
	poll_work(NULL);
	check_off();
	vddq_ok = 0;
	switch_level = 1;
	poll_work(NULL);
	check_off();
	vddq_ok = 1;
	poll_work(NULL);
	check_off();
	switch_level = 0;
	poll_work(NULL);
	switch_level = 1;
	poll_work(NULL);
	assert(online && sg2042_power_is_on());

	assert(sg2042_power_off() == 0);
	initialized = false;
	assert(sg2042_power_init(SG2042_EVB, SG2042_START_MANUAL) == 0);
	poll_work(NULL);
	check_off();
	initialized = false;
	assert(sg2042_power_init(SG2042_EVB, SG2042_START_WHEN_COOL) == 0);
	poll_work(NULL);
	check_off();
	assert(sg2042_power_restart_pending());
	assert(sg2042_power_repower() == 0 && online);
	switch_level = 0;
	poll_work(NULL);
	check_off();
}

int main(void)
{
	assert(sg2042_power_init(SG2042_PIONEER, SG2042_START_AUTO) == 0);
	shim_uptime_ms = 999;
	poll_work(NULL);
	check_off();
	glitch = true;
	shim_uptime_ms++;
	poll_work(NULL);
	assert(first_release - enabled_at >= 70 + POWER_GOOD_STABLE_MS);
	assert(sg2042_power_is_on() && online);
	glitch = false;
	assert(sg2042_power_cycle() == 0);
	assert(enabled_at - removed_at >= CONSOLE_REBOOT_MS);
	assert(sg2042_power_off() == 0);
	check_off();

	core_ok = 0;
	assert(sg2042_power_on() == -ETIMEDOUT);
	assert(first_release < 0 && removed_at - enabled_at < 600);
	check_off();
	core_ok = 1;
	ddr_ok = 0;
	assert(sg2042_power_on() == -ETIMEDOUT);
	assert(first_release < 0);
	check_off();
	ddr_ok = -EIO;
	assert(sg2042_power_on() == -EIO);
	check_off();
	ddr_ok = 1;
	drop_after_release = true;
	assert(sg2042_power_on() == -ETIMEDOUT);
	assert(first_release >= 0);
	check_off();
	drop_after_release = false;

	/* A failed attempt must not consume the next press or repeat a held key. */
	key_level = 1;
	poll_work(NULL);
	shim_uptime_ms += POWER_ON_KEY_MS + POWER_POLL_MS;
	key_level = 0;
	poll_work(NULL);
	assert(atx && online && sg2042_power_is_on());
	key_level = 1;
	poll_work(NULL);
	shim_uptime_ms += FORCE_KEY_MS + POWER_POLL_MS;
	poll_work(NULL);
	check_off();
	shim_uptime_ms += FORCE_KEY_MS + POWER_POLL_MS;
	poll_work(NULL);
	key_level = 0;
	poll_work(NULL);
	check_off();
	assert(sg2042_power_wait_for_cooling() == 0);
	assert(sg2042_power_restart_pending());
	assert(sg2042_power_off() == 0);
	assert(sg2042_power_repower() == -ECANCELED);
	check_off();
	assert(sg2042_power_wait_for_cooling() == 0);
	core_ok = 0;
	assert(sg2042_power_on() == -ETIMEDOUT);
	assert(!sg2042_power_restart_pending());
	core_ok = 1;
	assert(sg2042_power_wait_for_cooling() == 0);
	assert(sg2042_power_repower() == 0 && online);
	assert(enabled_at - removed_at >= POWER_CYCLE_MS);
	ddr_ok = 0;
	assert(sg2042_power_reset() == -ETIMEDOUT);
	check_off();
	/* A reboot that installed an update still needs thermal clearance. */
	initialized = false;
	assert(sg2042_power_init(SG2042_PIONEER, SG2042_START_WHEN_COOL) == 0);
	shim_uptime_ms += 2000;
	poll_work(NULL);
	check_off();
	assert(sg2042_power_restart_pending());
	ddr_ok = 1;
	assert(sg2042_power_repower() == 0 && online);
	test_evb();
	puts("test_power: pass");
	return 0;
}
