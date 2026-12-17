/* SPDX-License-Identifier: Apache-2.0 */
#include "host.h"
#include "power.h"

#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(sg2042_power);

#define POWER_NODE DT_NODELABEL(sg2042_power)
#define PIN(name) GPIO_DT_SPEC_GET(POWER_NODE, name##_gpios)
#define POWER_POLL_MS 10
#define POWER_ON_KEY_MS 200
#define SOFT_KEY_MS 500
#define FORCE_KEY_MS 2000
#define BUTTON_PULSE_MS 150
#define POWER_CYCLE_MS 50
#define CONSOLE_REBOOT_MS 500

#define POWER_GOOD_TIMEOUT_MS 500
#define POWER_GOOD_STABLE_MS 5

enum step_type { STEP_ENABLE, STEP_RELEASE_RESET, STEP_ASSERT_RESET };

struct power_step {
	struct gpio_dt_spec pin;
	enum step_type type;
	uint8_t delay_ms;
};

/* SYS_RST_X_H is electrically high, low, then high at the end of startup. */
static const struct power_step sequence[] = {
	{ PIN(vdd_3v3), STEP_ENABLE, 1 },
	{ PIN(vddio18), STEP_ENABLE, 1 },
	{ PIN(vddc), STEP_ENABLE, 1 },
	{ PIN(vddio33), STEP_ENABLE, 1 },
	{ PIN(ddr_vdd), STEP_ENABLE, 0 },
	{ PIN(pcie_digital), STEP_ENABLE, 0 },
	{ PIN(pll), STEP_ENABLE, 0 },
	{ PIN(pcie_analog), STEP_ENABLE, 1 },
	{ PIN(ddr01_vpp), STEP_ENABLE, 0 },
	{ PIN(ddr23_vpp), STEP_ENABLE, 1 },
	{ PIN(ddr01_vddq), STEP_ENABLE, 0 },
	{ PIN(ddr23_vddq), STEP_ENABLE, 1 },
	{ PIN(ddr01_vtt), STEP_ENABLE, 0 },
	{ PIN(ddr23_vtt), STEP_ENABLE, 1 },
	{ PIN(vqps18), STEP_ENABLE, 30 },
	{ PIN(host_reset), STEP_RELEASE_RESET, 30 },
	{ PIN(host_reset), STEP_ASSERT_RESET, 30 },
};

static const struct gpio_dt_spec atx_on = PIN(atx_on);
static const struct gpio_dt_spec evb_power_ok = PIN(evb_power_ok);
static const struct gpio_dt_spec evb_ddr01_good = PIN(evb_ddr01_good);
static const struct gpio_dt_spec evb_ddr23_good = PIN(evb_ddr23_good);
static const struct gpio_dt_spec vddc_good = PIN(vddc_good);
static const struct gpio_dt_spec ddr_good = PIN(ddr_vdd_good);
static const struct gpio_dt_spec host_reset = PIN(host_reset);
static const struct gpio_dt_spec soft_off = PIN(host_power_button);
static const struct gpio_dt_spec soft_reset = PIN(host_reset_button);
static const struct gpio_dt_spec power_key = PIN(power_key);
static const struct gpio_dt_spec reset_key = PIN(reset_key);
static const struct gpio_dt_spec power_led = PIN(power_led);
static const struct gpio_dt_spec status_led = PIN(status_led);

static K_MUTEX_DEFINE(control_lock);
static struct k_spinlock state_lock;
static enum sg2042_board board;
static bool evb_switch_on;
static bool initialized;
static bool restart_pending;
static int64_t powered_at = -1;
static uint32_t reset_count;
static int64_t switched_off_at;
static int64_t auto_on_at;
static int64_t next_blink;

struct button {
	int64_t pressed_at;
	bool down;
	bool handled;
};

static struct button power_button;
static struct button reset_button;

static void poll_work(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(input_work, poll_work);

static void set_power_state(bool running, bool count_reset)
{
	int64_t now = k_uptime_get();
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	powered_at = running ? now : -1;
	if (count_reset) {
		reset_count++;
	}
	k_spin_unlock(&state_lock, key);
}

bool sg2042_power_is_on(void)
{
	k_spinlock_key_t key = k_spin_lock(&state_lock);
	bool on = powered_at >= 0;

	k_spin_unlock(&state_lock, key);
	return on;
}

uint32_t sg2042_power_uptime(void)
{
	k_spinlock_key_t key = k_spin_lock(&state_lock);
	int64_t start = powered_at;

	k_spin_unlock(&state_lock, key);
	return start < 0 ? 0 : (uint32_t)((k_uptime_get() - start) / 1000);
}

uint32_t sg2042_power_reset_count(void)
{
	k_spinlock_key_t key = k_spin_lock(&state_lock);
	uint32_t count = reset_count;

	k_spin_unlock(&state_lock, key);
	return count;
}

static int configure_pin(const struct gpio_dt_spec *pin, gpio_flags_t flags)
{
	if (!gpio_is_ready_dt(pin)) {
		return -ENODEV;
	}
	return gpio_pin_configure_dt(pin, flags);
}

static int cut_power(void)
{
	int ret;

	sg2042_host_power_off();
	ret = gpio_pin_set_dt(&host_reset, 1);

	set_power_state(false, false);
	for (size_t i = ARRAY_SIZE(sequence); i > 0; i--) {
		const struct power_step *s = &sequence[i - 1];

		if (s->type == STEP_ENABLE) {
			int rc = gpio_pin_set_dt(&s->pin, 0);

			if (ret == 0) {
				ret = rc;
			}
		}
	}
	if (board == SG2042_PIONEER) {
		int rc = gpio_pin_set_dt(&atx_on, 0);

		if (ret == 0) {
			ret = rc;
		}
	}
	switched_off_at = k_uptime_get();
	gpio_pin_set_dt(&power_led, 0);
	gpio_pin_set_dt(&status_led, 0);
	return ret;
}

/* The EVB routes two additional VDDQ status signals to the MCU. */
static int wait_power_good(void)
{
	const struct gpio_dt_spec *const inputs[] = {
		&vddc_good, &ddr_good, &evb_ddr01_good, &evb_ddr23_good,
	};
	static const char *const names[] = { "core", "DDR", "VDDQ01", "VDDQ23" };
	size_t count = board == SG2042_EVB ? ARRAY_SIZE(inputs) : 2U;
	int64_t deadline = k_uptime_get() + POWER_GOOD_TIMEOUT_MS;
	int64_t stable_since = -1;

	for (;;) {
		int64_t now = k_uptime_get();
		size_t i;

		if (board == SG2042_EVB && gpio_pin_get_dt(&evb_power_ok) <= 0) {
			return -EHOSTDOWN;
		}
		for (i = 0; i < count; i++) {
			int level = gpio_pin_get_dt(inputs[i]);

			if (level < 0) {
				LOG_ERR("%s power-good read failed (%d)", names[i], level);
				return level;
			}
			if (level == 0) {
				break;
			}
		}
		if (i != count) {
			stable_since = -1;
		} else if (stable_since < 0) {
			stable_since = now;
		} else if (now - stable_since >= POWER_GOOD_STABLE_MS) {
			return 0;
		}
		if (now >= deadline) {
			LOG_ERR("Power-good timeout: %s", i == count ? "unstable" : names[i]);
			return -ETIMEDOUT;
		}
		k_msleep(1);
	}
}

static int release_host(void)
{
	int ret = wait_power_good();

	if (ret < 0) {
		return ret;
	}
	sg2042_host_set_online(true);
	return gpio_pin_set_dt(&host_reset, 0);
}

static int start_power(uint32_t min_off_ms)
{
	int ret;

	if (sg2042_power_is_on()) {
		return 0;
	}
	if (min_off_ms) {
		int64_t remaining = switched_off_at + min_off_ms - k_uptime_get();

		if (remaining > 0) {
			k_msleep((int32_t)remaining);
		}
	}
	if (board == SG2042_EVB) {
		if (gpio_pin_get_dt(&evb_power_ok) <= 0) {
			return -EHOSTDOWN;
		}
	} else {
		ret = gpio_pin_set_dt(&atx_on, 1);
		if (ret < 0) {
			goto failed;
		}
	}
	k_busy_wait(1000);
	for (size_t i = 0; i < ARRAY_SIZE(sequence); i++) {
		const struct power_step *s = &sequence[i];

		if (s->type == STEP_RELEASE_RESET) {
			ret = wait_power_good();
			if (ret < 0) {
				goto failed;
			}
		}
		ret = gpio_pin_set_dt(&s->pin, s->type != STEP_RELEASE_RESET);
		if (ret < 0) {
			goto failed;
		}
		if (s->delay_ms == 1) {
			k_busy_wait(1000);
		} else if (s->delay_ms) {
			k_msleep(s->delay_ms);
		}
	}
	ret = release_host();
	if (ret < 0) {
		goto failed;
	}
	set_power_state(true, min_off_ms != 0);
	gpio_pin_set_dt(&power_led, 1);
	next_blink = k_uptime_get() + 500;
	return 0;
failed:
	cut_power();
	return ret;
}

enum request {
	REQ_ON, REQ_OFF, REQ_RESET, REQ_CYCLE, REQ_CONSOLE_REBOOT,
	REQ_COOL_DOWN, REQ_REPOWER, REQ_SOFT_OFF, REQ_SOFT_RESET
};

static int operate(enum request req)
{
	const struct gpio_dt_spec *pin;
	int ret;

	/* Requests from the console and power button supersede a deferred
	 * restart, even if the new attempt fails a power-good check.
	 */
	if (board == SG2042_EVB && (req == REQ_SOFT_OFF || req == REQ_SOFT_RESET)) {
		return -ENOTSUP;
	}
	if (req == REQ_REPOWER && !restart_pending) {
		return -ECANCELED;
	}
	restart_pending = false;
	switch (req) {
	case REQ_ON:
		return start_power(0);
	case REQ_COOL_DOWN:
		ret = cut_power();
		restart_pending = ret == 0;
		return ret;
	case REQ_REPOWER:
		return start_power(POWER_CYCLE_MS);
	case REQ_OFF:
		return cut_power();
	case REQ_CYCLE:
	case REQ_CONSOLE_REBOOT:
		ret = cut_power();
		if (ret < 0) {
			return ret;
		}
		return start_power(req == REQ_CONSOLE_REBOOT ? CONSOLE_REBOOT_MS : POWER_CYCLE_MS);
	case REQ_RESET:
		if (!sg2042_power_is_on()) {
			return -EHOSTDOWN;
		}
		ret = gpio_pin_set_dt(&host_reset, 1);
		if (ret < 0) {
			return ret;
		}
		sg2042_host_set_online(false);
		set_power_state(false, false);
		k_msleep(30);
		ret = release_host();
		if (ret == 0) {
			set_power_state(true, true);
		} else {
			cut_power();
		}
		return ret;
	case REQ_SOFT_OFF:
	case REQ_SOFT_RESET:
		if (!sg2042_power_is_on()) {
			return -EHOSTDOWN;
		}
		pin = req == REQ_SOFT_OFF ? &soft_off : &soft_reset;
		ret = gpio_pin_set_dt(pin, 1);
		if (ret < 0) {
			return ret;
		}
		k_msleep(BUTTON_PULSE_MS);
		return gpio_pin_set_dt(pin, 0);
	}
	return -EINVAL;
}

static int request_power(enum request req)
{
	int ret;

	k_mutex_lock(&control_lock, K_FOREVER);
	auto_on_at = -1;
	ret = initialized ? operate(req) : -EAGAIN;
	k_mutex_unlock(&control_lock);
	return ret;
}

int sg2042_power_on(void)
{
	return request_power(REQ_ON);
}

int sg2042_power_off(void)
{
	return request_power(REQ_OFF);
}

int sg2042_power_reset(void)
{
	return request_power(REQ_RESET);
}

int sg2042_power_cycle(void)
{
	return request_power(REQ_CONSOLE_REBOOT);
}

int sg2042_power_wait_for_cooling(void)
{
	return request_power(REQ_COOL_DOWN);
}

bool sg2042_power_restart_pending(void)
{
	bool pending;

	k_mutex_lock(&control_lock, K_FOREVER);
	pending = restart_pending;
	k_mutex_unlock(&control_lock);
	return pending;
}

int sg2042_power_repower(void)
{
	return request_power(REQ_REPOWER);
}

int sg2042_power_soft_off(void)
{
	return request_power(REQ_SOFT_OFF);
}

int sg2042_power_soft_reset(void)
{
	return request_power(REQ_SOFT_RESET);
}


static void poll_button(struct button *b, bool power, int level, int64_t now)
{
	int64_t elapsed;
	enum request action;

	if (level < 0) {
		return;
	}
	if (level && !b->down) {
		b->down = true;
		b->handled = false;
		b->pressed_at = now;
		return;
	}
	if (!b->down) {
		return;
	}
	elapsed = now - b->pressed_at;
	b->down = level != 0;
	if (b->handled) {
		return;
	}
	if (!sg2042_power_is_on()) {
		if (!power || level || elapsed <= POWER_ON_KEY_MS) {
			return;
		}
		action = REQ_ON;
	} else if (elapsed > FORCE_KEY_MS) {
		action = power ? REQ_OFF : REQ_CYCLE;
	} else if (!level && elapsed > SOFT_KEY_MS) {
		action = power ? REQ_SOFT_OFF : REQ_SOFT_RESET;
	} else {
		return;
	}
	b->handled = true;
	auto_on_at = -1;
	int rc = operate(action);

	if (rc < 0) {
		LOG_ERR("Power button action failed (%d)", rc);
	}
}

/* A software shutdown must stay off until the next physical switch cycle. */
static void poll_evb_switch(void)
{
	int level = gpio_pin_get_dt(&evb_power_ok);
	int ret;

	if (level < 0 || (level != 0) == evb_switch_on) {
		return;
	}
	evb_switch_on = level != 0;
	ret = operate(evb_switch_on ? REQ_ON : REQ_OFF);
	if (ret < 0) {
		LOG_ERR("EVB power switch failed (%d)", ret);
	}
}

static void poll_work(struct k_work *work)
{
	ARG_UNUSED(work);
	k_mutex_lock(&control_lock, K_FOREVER);
	int64_t now = k_uptime_get();

	if (auto_on_at >= 0 && now >= auto_on_at) {
		auto_on_at = -1;
		int rc = start_power(0);

		if (rc < 0) {
			LOG_ERR("Automatic power-on failed (%d)", rc);
		}
	}
	if (board == SG2042_EVB) {
		poll_evb_switch();
	} else {
		poll_button(&power_button, true, gpio_pin_get_dt(&power_key), now);
		poll_button(&reset_button, false, gpio_pin_get_dt(&reset_key), k_uptime_get());
	}
	if (sg2042_power_is_on() && now >= next_blink) {
		gpio_pin_toggle_dt(&status_led);
		next_blink = now + 500;
	}
	k_mutex_unlock(&control_lock);
	k_work_reschedule(&input_work, K_MSEC(POWER_POLL_MS));
}

int sg2042_power_init(enum sg2042_board model, enum sg2042_start_mode mode)
{
	const struct gpio_dt_spec *const outputs[] = { &power_led, &status_led };
	const struct gpio_dt_spec *const inputs[] = { &vddc_good, &ddr_good };
	const struct gpio_dt_spec *const evb_inputs[] = {
		&evb_power_ok, &evb_ddr01_good, &evb_ddr23_good,
	};
	const struct gpio_dt_spec *const buttons[] = { &power_key, &reset_key };
	const struct gpio_dt_spec *const controls[] = { &atx_on, &soft_off, &soft_reset };
	int ret;

	if (model != SG2042_EVB && model != SG2042_PIONEER) {
		return -EINVAL;
	}
	k_mutex_lock(&control_lock, K_FOREVER);
	if (initialized) {
		k_mutex_unlock(&control_lock);
		return 0;
	}
	board = model;
	ret = configure_pin(&host_reset, GPIO_OUTPUT_ACTIVE);
	for (size_t i = 0; ret == 0 && i < ARRAY_SIZE(sequence); i++) {
		const struct power_step *s = &sequence[i];

		if (s->type == STEP_ENABLE) {
			ret = configure_pin(&s->pin, GPIO_OUTPUT_INACTIVE);
		}
	}
	for (size_t i = 0; ret == 0 && i < ARRAY_SIZE(outputs); i++) {
		ret = configure_pin(outputs[i], GPIO_OUTPUT_INACTIVE);
	}
	for (size_t i = 0; ret == 0 && i < ARRAY_SIZE(inputs); i++) {
		ret = configure_pin(inputs[i], GPIO_INPUT);
	}
	if (board == SG2042_EVB) {
		for (size_t i = 0; ret == 0 && i < ARRAY_SIZE(evb_inputs); i++) {
			ret = configure_pin(evb_inputs[i], GPIO_INPUT);
		}
		if (ret == 0) {
			int level = gpio_pin_get_dt(&evb_power_ok);

			if (level < 0) {
				ret = level;
			}
			evb_switch_on = level != 0 && mode != SG2042_START_AUTO;
		}
	} else {
		for (size_t i = 0; ret == 0 && i < ARRAY_SIZE(controls); i++) {
			ret = configure_pin(controls[i], GPIO_OUTPUT_INACTIVE);
		}
		for (size_t i = 0; ret == 0 && i < ARRAY_SIZE(buttons); i++) {
			ret = configure_pin(buttons[i], GPIO_INPUT);
		}
	}
	if (ret == 0) {
		auto_on_at = board == SG2042_PIONEER && mode == SG2042_START_AUTO ?
			     k_uptime_get() + 1000 : -1;
		restart_pending = mode == SG2042_START_WHEN_COOL &&
				  (board == SG2042_PIONEER || evb_switch_on);
		initialized = true;
		k_work_reschedule(&input_work, K_MSEC(POWER_POLL_MS));
	}
	k_mutex_unlock(&control_lock);
	return ret;
}
