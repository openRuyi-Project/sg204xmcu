/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/reboot.h>

#include "flash_hw.h"
#include "flash_window.h"
#include "layout.h"
#include "power.h"
#include "update.h"

LOG_MODULE_REGISTER(sg2042_update);

/* A new image confirms itself after it has run for this long. */
#define CONFIRM_DELAY K_SECONDS(10)

BUILD_ASSERT(DT_REG_ADDR(DT_NODELABEL(slot0_partition)) == PMCU_APP_OFFSET);
BUILD_ASSERT(DT_REG_SIZE(DT_NODELABEL(slot0_partition)) == PMCU_APP_SLOT_SIZE);
BUILD_ASSERT(DT_REG_ADDR(DT_NODELABEL(slot1_partition)) == PMCU_STAGING_OFFSET);
BUILD_ASSERT(DT_REG_ADDR(DT_NODELABEL(update_log_partition)) == PMCU_LOG_OFFSET);
BUILD_ASSERT(DT_REG_ADDR(DT_NODELABEL(scratch_partition)) == PMCU_SCRATCH_OFFSET);

static struct sg2042_update_status status;
static struct k_spinlock status_lock;
static atomic_t armed;
static void validate(struct k_work *work);
static void upload_started(struct k_work *work);
static void confirm_trial(struct k_work *work);
static K_WORK_DEFINE(validate_work, validate);
static K_WORK_DEFINE(upload_work, upload_started);
static K_WORK_DELAYABLE_DEFINE(confirm_work, confirm_trial);

/* The I2C interrupt also programs flash. Keep it out while the log
 * changes, so the two flash sequences never interleave.
 */
static int log_append(const struct pmcu_state *state)
{
	unsigned int key = irq_lock();
	int err = pmcu_log_append(state);

	if (!err) {
		status.log = *state;
	}
	irq_unlock(key);
	return err;
}

/* Read back the slot before the host can start another upload. */
static int refresh_staged(void)
{
	struct pmcu_image image = { 0 };
	int result = pmcu_image_check(PMCU_STAGING, &image);
	k_spinlock_key_t key = k_spin_lock(&status_lock);

	status.staged = image;
	status.staged_result = result;
	k_spin_unlock(&status_lock, key);
	return result;
}

/* A lock command must never schedule the old image for installation.
 * If the erase fails, leave the window closed until the next startup.
 */
static void retire_staged(void)
{
	int err = 0;

	if (pmcu_image_check(PMCU_STAGING, NULL) == PMCU_IMAGE_OK) {
		uint32_t page = PMCU_FWINFO_OFFSET & ~(PMCU_PAGE_SIZE - 1);
		unsigned int key = irq_lock();

		err = pmcu_flash_erase(PMCU_STAGING + page);
		irq_unlock(key);
	}
	if (refresh_staged() == PMCU_IMAGE_OK || err) {
		LOG_ERR("Cannot retire the staged image. Uploads disabled until reset");
		return;
	}
	fw_window_allow_unlock(true);
}

static void confirm_trial(struct k_work *work)
{
	struct pmcu_state state = { .kind = PMCU_CONFIRMED, .value = status.running.crc };
	unsigned int key;
	int err = 0;

	ARG_UNUSED(work);
	key = irq_lock();
	if (status.log.kind == PMCU_TRIAL) {
		err = pmcu_log_append(&state);
		if (!err) {
			status.log = state;
		}
	}
	irq_unlock(key);
	if (err) {
		LOG_ERR("Cannot confirm the new firmware");
		return;
	}
	if (status.log.kind == PMCU_CONFIRMED) {
		retire_staged();
		LOG_INF("New firmware confirmed");
	}
}

/* With interrupts locked, return 1 for a recorded cancellation, 0 if
 * nothing was pending or a negative error if the request is still live.
 */
static int drop_pending(void)
{
	struct pmcu_state idle = { .kind = PMCU_IDLE };
	int err;

	atomic_set(&armed, 0);
	if (status.log.kind != PMCU_PENDING) {
		return 0;
	}
	err = pmcu_log_append(&idle);
	if (err) {
		/* A failed write can consume a slot. Let the log find the
		 * next free record before giving up.
		 */
		err = pmcu_log_append(&idle);
		if (err) {
			return err;
		}
	}
	status.log = idle;
	return 1;
}

static void report_cancellation(int result)
{
	if (result < 0) {
		LOG_ERR("Cannot cancel the pending install (%d)", result);
	} else if (result > 0) {
		LOG_INF("The pending install is cancelled.");
	}
}

/* The host unlocked the flash registers to change the staging slot.
 * The staged package is no longer known to be valid until the next
 * lock command and check.
 */
static void upload_started(struct k_work *work)
{
	unsigned int key;
	int dropped;

	ARG_UNUSED(work);
	key = irq_lock();
	dropped = drop_pending();
	irq_unlock(key);
	report_cancellation(dropped);
}

static void flash_unlocked(void)
{
	/* Interrupt context. A later power command must not install. */
	atomic_set(&armed, 0);
	k_work_submit(&upload_work);
}

bool sg2042_update_matches(const struct pmcu_state *log, const struct pmcu_image *image)
{
	return log->kind == PMCU_PENDING && log->value == image->crc;
}

/* Check the staged package after the host locks the flash. */
static void validate(struct k_work *work)
{
	uint32_t generation = fw_window_generation();
	struct pmcu_image image = { 0 };
	int result = pmcu_image_check(PMCU_STAGING, &image);
	struct pmcu_state pending = { .kind = PMCU_PENDING, .value = image.crc };
	int dropped = 0;
	int err = 0;
	unsigned int key;

	ARG_UNUSED(work);
	key = irq_lock();
	if (generation != fw_window_generation()) {
		/* The host changed the staging slot again. */
		irq_unlock(key);
		return;
	}
	status.staged_result = result;
	status.staged = image;
	/* During the trial the staging slot holds the previous image for a
	 * revert. It must not become pending.
	 */
	if (result == PMCU_IMAGE_OK && image.crc != status.running.crc &&
	    status.log.kind != PMCU_TRIAL) {
		if (!sg2042_update_matches(&status.log, &image)) {
			err = pmcu_log_append(&pending);
			if (!err) {
				status.log = pending;
			}
		}
	} else {
		/* The staging slot no longer holds the pending package. */
		dropped = drop_pending();
	}
	irq_unlock(key);
	if (err) {
		LOG_ERR("Cannot record the pending install (%d)", err);
	} else if (result == PMCU_IMAGE_OK) {
		LOG_INF("Staged firmware version %u is valid", (unsigned int)image.version);
	} else {
		LOG_WRN("Staged package rejected: %s", pmcu_image_error(result));
	}
	report_cancellation(dropped);
}

static void flash_locked(void)
{
	k_work_submit(&validate_work);
}

void sg2042_update_init(void)
{
	pmcu_log_read(&status.log);
	status.at_boot = status.log;
	if (pmcu_image_check(PMCU_PRIMARY, &status.running) != PMCU_IMAGE_OK) {
		/* Started without the bootloader, for example by a debugger. */
		status.running.crc = 0;
	}
	fw_window_init(flash_unlocked, flash_locked);
	fw_window_allow_unlock(false);
	if (status.at_boot.kind == PMCU_REVERTED) {
		LOG_WRN("The previous firmware was restored after a failed update");
	}
	/* An older bootloader can start the primary application after a log
	 * error. Leave both slots intact until it completes the swap.
	 */
	if (status.at_boot.kind == PMCU_TRIAL || status.at_boot.kind == PMCU_INSTALL ||
	    status.at_boot.kind == PMCU_REVERT) {
		refresh_staged();
	} else {
		retire_staged();
	}
}

void sg2042_update_failed(void)
{
	/* Let the bootloader restore the previous image. */
	if (status.at_boot.kind == PMCU_TRIAL) {
		LOG_ERR("New firmware failed to start");
		k_msleep(20);
		sys_reboot(SYS_REBOOT_COLD);
	}
}

void sg2042_update_started(void)
{
	if (status.at_boot.kind == PMCU_TRIAL) {
		k_work_schedule(&confirm_work, CONFIRM_DELAY);
	}
}

enum sg2042_start_mode sg2042_update_start_mode(void)
{
	if (status.at_boot.kind != PMCU_TRIAL) {
		return SG2042_START_AUTO;
	}
	if ((status.at_boot.flags & PMCU_FLAG_HOST_OFF) != 0U) {
		return SG2042_START_MANUAL;
	}
	return SG2042_START_WHEN_COOL;
}

void sg2042_update_get_status(struct sg2042_update_status *out)
{
	k_spinlock_key_t key = k_spin_lock(&status_lock);

	*out = status;
	out->armed = atomic_get(&armed);
	out->upload_open = fw_window_unlocked();
	k_spin_unlock(&status_lock, key);
}

void sg2042_update_arm(void)
{
	atomic_set(&armed, 1);
}

bool sg2042_update_is_armed(void)
{
	return atomic_get(&armed);
}

int sg2042_update_install(bool keep_host_off)
{
	struct pmcu_image image;
	struct pmcu_state pending = { .kind = PMCU_PENDING };
	int err;

	atomic_set(&armed, 0);
	/* Install only an image that passed the check after an upload. The
	 * staging slot also holds the previous image after an install.
	 */
	if (pmcu_image_check(PMCU_STAGING, &image) != PMCU_IMAGE_OK ||
	    !sg2042_update_matches(&status.log, &image)) {
		return -ENOENT;
	}
	pending.value = image.crc;
	pending.flags = keep_host_off ? PMCU_FLAG_HOST_OFF : 0;
	err = sg2042_power_off();
	if (err) {
		return err;
	}
	err = log_append(&pending);
	if (err) {
		return err;
	}
	LOG_INF("Restarting to install firmware version %u", (unsigned int)image.version);
	k_msleep(20);
	sys_reboot(SYS_REBOOT_COLD);
	return 0;
}
