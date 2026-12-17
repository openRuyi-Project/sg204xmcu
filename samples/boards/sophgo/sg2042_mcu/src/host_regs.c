/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <stddef.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>

#include "flash_window.h"
#include "host_regs.h"
#include "power.h"
#include "sensors.h"
#include "update.h"

LOG_MODULE_REGISTER(sg2042_regs);

#define MCU_GD32E50 1
#define POWER_OFF 0x02
#define RESET 0x03
#define REBOOT 0x07
#define UPDATE 0x08
#define REPOWER 1
#define STAY_OFF 2
#define ADC_PERIOD_MS 25
#define TEMP_PERIOD_MS 2000

struct status {
	uint16_t rail[16];
	int soc, board;
	uint8_t reason;
};

/* The high and low registers do not always occupy consecutive addresses. */
static const struct { uint8_t high, low, channel; } rails[] = {
	{0x29, 0x30, 8}, {0x31, 0x32, 0}, {0x33, 0x34, 1}, {0x35, 0x36, 2},
	{0x37, 0x38, 9}, {0x39, 0x40, 11}, {0x41, 0x42, 12}, {0x43, 0x44, 7},
	{0x45, 0x46, 6}, {0x47, 0x48, 14}, {0x49, 0x50, 5}, {0x51, 0x52, 10},
	{0x53, 0x54, 13}, {0x55, 0x56, 15}, {0x57, 0x58, 4},
};

static struct status live, reading;
static bool temperatures_valid;
static uint8_t board_type, revision, version, index_reg, staged_command;
static uint16_t uptime_latch;
static bool expect_index;
static atomic_t command, action = ATOMIC_INIT(STAY_OFF);
static atomic_t critical = ATOMIC_INIT(105), repower = ATOMIC_INIT(60);

/* The interrupt handler owns the pending bytes until STOP or abort. */
static struct {
	uint8_t action;
	uint8_t critical;
	uint8_t repower;
	bool set_critical;
	bool set_repower;
} pending_policy;
static void handle_power(struct k_work *work);
K_WORK_DEFINE(power_request, handle_power);
K_MUTEX_DEFINE(policy_lock);

int sg2042_regs_temperature(int *soc, int *board)
{
	unsigned int key = irq_lock();
	bool valid = temperatures_valid;

	if (valid) {
		*soc = live.soc;
		*board = live.board;
	}
	irq_unlock(key);
	return valid ? 0 : -EAGAIN;
}

void sg2042_regs_rails(uint16_t rail[16])
{
	unsigned int key = irq_lock();

	memcpy(rail, live.rail, sizeof(live.rail));
	irq_unlock(key);
}

void sg2042_regs_begin_write(void)
{
	expect_index = true;
}

void sg2042_regs_begin_read(void)
{
	/* Thread updates of live are protected against interrupt preemption. */
	reading = live;
}

void sg2042_regs_receive(uint8_t byte)
{
	if (expect_index) {
		index_reg = byte;
		expect_index = false;
		return;
	}
	if (fw_window_owns(index_reg)) {
		fw_window_write(index_reg++, byte);
		return;
	}
	switch (index_reg++) {
	case 0x03:
		staged_command = byte;
		break;
	case 0x65:
		if (byte == REPOWER || byte == STAY_OFF) {
			pending_policy.action = byte;
		}
		break;
	case 0x66:
		pending_policy.critical = byte;
		pending_policy.set_critical = true;
		break;
	case 0x67:
		pending_policy.repower = byte;
		pending_policy.set_repower = true;
		break;
	}
}

uint8_t sg2042_regs_transmit(void)
{
	uint8_t reg = index_reg++;

	if (fw_window_owns(reg)) {
		return fw_window_read(reg);
	}
	switch (reg) {
	case 0x00: return board_type;
	case 0x01: return version;
	case 0x02: return revision;
	case 0x03: return 0;
	case 0x04: return (uint8_t)reading.soc;
	case 0x05: return (uint8_t)reading.board;
	case 0x06: case 0x07: case 0x08: case 0x09: return 0;
	case 0x0a: return (uint8_t)sg2042_power_reset_count();
	case 0x0b:
		uptime_latch = (uint16_t)sg2042_power_uptime();
		return (uint8_t)uptime_latch;
	case 0x0c: return uptime_latch >> 8;
	case 0x0d: return reading.reason;
	case 0x18: return MCU_GD32E50;
	case 0x65: return atomic_get(&action);
	case 0x66: return atomic_get(&critical);
	case 0x67: return atomic_get(&repower);
	default:
		for (unsigned int i = 0; i < ARRAY_SIZE(rails); ++i) {
			if (reg == rails[i].high) {
				return reading.rail[rails[i].channel] >> 8;
			}
			if (reg == rails[i].low) {
				return (uint8_t)reading.rail[rails[i].channel];
			}
		}
		return UINT8_MAX;
	}
}

void sg2042_regs_stop(void)
{
	fw_window_stop();
	if (pending_policy.action != 0U) {
		atomic_set(&action, pending_policy.action);
	}
	if (pending_policy.set_critical) {
		atomic_set(&critical, pending_policy.critical);
	}
	if (pending_policy.set_repower) {
		atomic_set(&repower, pending_policy.repower);
	}
	memset(&pending_policy, 0, sizeof(pending_policy));
	switch (staged_command) {
	case UPDATE:
		/* Not queued, so a following power command cannot replace it. */
		sg2042_update_arm();
		break;
	case POWER_OFF: case RESET: case REBOOT:
		atomic_set(&command, staged_command);
		k_work_submit(&power_request);
		break;
	}
	staged_command = 0;
}

void sg2042_regs_abort(void)
{
	fw_window_abort();
	memset(&pending_policy, 0, sizeof(pending_policy));
	staged_command = 0;
	expect_index = true;
}

static void capture_rails(void)
{
	static uint16_t history[4][16], total[16];
	static uint8_t slot;
	uint16_t sample[16];

	for (size_t i = 0; i < ARRAY_SIZE(rails); i++) {
		unsigned int ch = rails[i].channel;

		uint16_t raw;

		if (sg2042_sensors_read_rail(ch, &raw)) {
			raw = history[slot][ch];
		}
		total[ch] = total[ch] - history[slot][ch] + raw;
		history[slot][ch] = raw;
		sample[ch] = total[ch] / 4;
	}
	slot = (slot + 1) % 4;
	unsigned int key = irq_lock();

	for (size_t i = 0; i < ARRAY_SIZE(rails); ++i) {
		unsigned int ch = rails[i].channel;

		live.rail[ch] = sample[ch];
	}
	irq_unlock(key);
}

/* Power requests must not wait for a sensor I2C transfer. Both paths use
 * the policy lock only after acquisition of any sensor data has finished.
 */
static void handle_power(struct k_work *work)
{
	int cmd;

	ARG_UNUSED(work);
	k_mutex_lock(&policy_lock, K_FOREVER);
	while ((cmd = atomic_set(&command, 0)) != 0) {
		if ((cmd == POWER_OFF || cmd == REBOOT) && sg2042_update_is_armed()) {
			/* Returns only when no valid update is staged. */
			int err = sg2042_update_install(cmd == POWER_OFF);

			if (err) {
				LOG_WRN("Armed update not installed (%d)", err);
			}
		}
		if (cmd == POWER_OFF || cmd == REBOOT) {
			int err = cmd == REBOOT ? sg2042_power_wait_for_cooling() :
						sg2042_power_off();

			if (err == 0) {
				live.reason = cmd == REBOOT ? 0x82 : 0x80;
			}
		} else if (cmd == RESET && sg2042_power_reset() == 0) {
			live.reason = 0x81;
		}
	}
	k_mutex_unlock(&policy_lock);
}

static void update_temperature(void)
{
	static unsigned int consecutive_hot;
	static enum { READY, SENSOR_ERROR, TOO_HOT } waiting;
	int soc, board;
	unsigned int key;
	bool pending = sg2042_power_restart_pending();
	int err = sg2042_sensors_read_temperature(&soc, &board);

	/* Never hold the policy lock during a sensor transfer. Only a
	 * sample taken after shutdown can authorize a restart.
	 */
	if (!pending) {
		waiting = READY;
	}
	if (err != 0) {
		consecutive_hot = 0;
		if (pending && waiting != SENSOR_ERROR) {
			LOG_WRN("Restart waiting for temperature readings (%d)", err);
			waiting = SENSOR_ERROR;
		}
		return;
	}
	key = irq_lock();
	live.soc = soc;
	live.board = board;
	temperatures_valid = true;
	irq_unlock(key);

	k_mutex_lock(&policy_lock, K_FOREVER);
	if (pending && sg2042_power_restart_pending()) {
		if (soc >= atomic_get(&repower) || board >= 80) {
			if (waiting != TOO_HOT) {
				LOG_WRN("Restart waiting for cooling: SoC %d C, board %d C",
					soc, board);
			}
			waiting = TOO_HOT;
		} else {
			waiting = READY;
			err = sg2042_power_repower();
			if (err != 0 && err != -ECANCELED) {
				LOG_ERR("Host power sequence failed (%d)", err);
			}
		}
	}
	if (sg2042_power_is_on() && soc > atomic_get(&critical)) {
		if (++consecutive_hot >= 6) {
			err = atomic_get(&action) == REPOWER ? sg2042_power_wait_for_cooling() :
							      sg2042_power_off();
			if (err == 0) {
				live.reason = 0x83;
				consecutive_hot = 0;
			}
		}
	} else {
		consecutive_hot = 0;
	}
	k_mutex_unlock(&policy_lock);
}

static void worker(void *unused1, void *unused2, void *unused3)
{
	int64_t next_temp = 0;

	ARG_UNUSED(unused1);
	ARG_UNUSED(unused2);
	ARG_UNUSED(unused3);
	for (;;) {
		capture_rails();
		if (k_uptime_get() >= next_temp) {
			update_temperature();
			next_temp = k_uptime_get() + TEMP_PERIOD_MS;
		}
		k_sleep(K_MSEC(ADC_PERIOD_MS));
	}
}

K_THREAD_STACK_DEFINE(host_stack, 1536);
static struct k_thread host_thread;

void sg2042_regs_init(const struct sg2042_identity *id, uint8_t firmware_version)
{
	board_type = id->board;
	revision = id->revision;
	atomic_set(&action, id->board == SG2042_EVB ? REPOWER : STAY_OFF);
	version = firmware_version;
	k_thread_create(&host_thread, host_stack, K_THREAD_STACK_SIZEOF(host_stack),
			worker, NULL, NULL, NULL, K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
}
