/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Host tests for the I2C register state machine at address 0x17 and for
 * the flash registers.
 */
#include <errno.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/sys/util.h>

#include "boot.h"
#include "flash_sim.h"
#include "flash_window.h"
#include "image.h"
#include "layout.h"
#include "target.h"
#include "update.h"
#include "update_log.h"

extern jmp_buf *shim_reboot_jump;
extern int64_t shim_uptime_ms;
void shim_run_work(void);

static int failures;

#define CHECK(cond) do { \
	if (!(cond)) { \
		fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
		failures++; \
	} \
} while (0)

static uint8_t pkg_a[PMCU_PACKAGE_SIZE], pkg_b[PMCU_PACKAGE_SIZE];
static uint8_t pkg_c[PMCU_PACKAGE_SIZE];

static void load_file(const char *dir, const char *name, uint8_t *buf)
{
	char path[512];
	FILE *f;

	snprintf(path, sizeof(path), "%s/%s", dir, name);
	f = fopen(path, "rb");
	if (!f || fread(buf, 1, PMCU_PACKAGE_SIZE, f) != PMCU_PACKAGE_SIZE) {
		fprintf(stderr, "cannot read %s\n", path);
		exit(2);
	}
	fclose(f);
}

static void fresh_board(void)
{
	sim_erase_all();
	sim_arm(0, NULL);
	sim_load(0, pkg_a, PMCU_PACKAGE_SIZE);
	memset(&model, 0, sizeof(model));
	model.power_on = 1;
	target_init();
}

static void test_identity(void)
{
	uint8_t buf[2];

	fresh_board();
	CHECK(target_read_byte(0x00) == 0x90);
	CHECK(target_read_byte(0x01) == 9);
	CHECK(target_read_byte(0x02) == 0);
	CHECK(target_read_byte(0x03) == 0);
	CHECK(target_read_byte(0x0a) == 3);
	CHECK(target_read_byte(0x18) == 1);
	/* The original returned the MCU family here because of a missing break. */
	CHECK(target_read_byte(0x0d) == 0);
	for (int reg = 0x06; reg <= 0x09; reg++) {
		CHECK(target_read_byte((uint8_t)reg) == 0);
	}
	CHECK(target_read(0x0b, buf, 2) == 2);
	CHECK(buf[0] == 0x34 && buf[1] == 0x12);
	CHECK(target_read_byte(0x28) == 0xff);
	CHECK(target_read_byte(0x20) == 0xff);
	CHECK(target_read_byte(0x63) == 0xff);
	CHECK(target_read_byte(0x65) == 2);
	CHECK(target_read_byte(0x66) == 105);
	CHECK(target_read_byte(0x67) == 60);
}

static void test_evb_identity(void)
{
	target_set_board(SG2042_EVB, 8);
	fresh_board();
	CHECK(target_read_byte(0x00) == 0x80);
	CHECK(target_read_byte(0x01) == 9);
	CHECK(target_read_byte(0x02) == 8);
	CHECK(target_read_byte(0x18) == 1);
	CHECK(target_read_byte(0x65) == 1);
	target_set_board(SG2042_PIONEER, 0);
}

static void test_policy_registers(void)
{
	const uint8_t invalidated[] = { 1, 0, 0 };

	fresh_board();
	target_write_aborted(0x65, invalidated, sizeof(invalidated));
	CHECK(target_read_byte(0x65) == 2);
	CHECK(target_read_byte(0x66) == 105);
	CHECK(target_read_byte(0x67) == 60);
	target_write_byte(0x65, 1);
	target_write_byte(0x66, 95);
	target_write_byte(0x67, 50);
	CHECK(target_read_byte(0x65) == 1);
	CHECK(target_read_byte(0x66) == 95);
	CHECK(target_read_byte(0x67) == 50);
	/* Only the two original policies are accepted. */
	target_write_byte(0x65, 7);
	CHECK(target_read_byte(0x65) == 1);
}

static void test_rails(void)
{
	static const struct { uint8_t high, low, channel; } map[] = {
		{0x29, 0x30, 8}, {0x31, 0x32, 0}, {0x33, 0x34, 1}, {0x35, 0x36, 2},
		{0x37, 0x38, 9}, {0x39, 0x40, 11}, {0x41, 0x42, 12}, {0x43, 0x44, 7},
		{0x45, 0x46, 6}, {0x47, 0x48, 14}, {0x49, 0x50, 5}, {0x51, 0x52, 10},
		{0x53, 0x54, 13}, {0x55, 0x56, 15}, {0x57, 0x58, 4},
	};

	fresh_board();
	for (unsigned int ch = 0; ch < 16; ch++) {
		model.rail[ch] = (uint16_t)(0x100 * ch + 0x40 + ch);
	}
	/* Four-sample moving average from zero, as in the original. */
	target_sample();
	for (size_t i = 0; i < ARRAY_SIZE(map); i++) {
		int v = model.rail[map[i].channel] / 4;

		CHECK(target_read_byte(map[i].high) == (v >> 8));
		CHECK(target_read_byte(map[i].low) == (v & 0xff));
	}
	for (int n = 0; n < 3; n++) {
		target_sample();
	}
	for (size_t i = 0; i < ARRAY_SIZE(map); i++) {
		int v = model.rail[map[i].channel];
		uint8_t buf[2];

		CHECK(target_read_byte(map[i].high) == (v >> 8));
		CHECK(target_read_byte(map[i].low) == (v & 0xff));
		if (map[i].low == map[i].high + 1) {
			target_read(map[i].high, buf, 2);
			CHECK(buf[0] == (v >> 8) && buf[1] == (v & 0xff));
		}
	}
}

static void test_temperatures(void)
{
	fresh_board();
	model.soc = 47;
	model.board = 31;
	target_sample();
	CHECK(target_read_byte(0x04) == 47);
	CHECK(target_read_byte(0x05) == 31);
	/* A failed sensor read keeps the cached values. */
	model.temperature_error = 1;
	model.soc = 99;
	target_sample();
	CHECK(target_read_byte(0x04) == 47);
}

static void test_repower(void)
{
	fresh_board();
	model.soc = 30;
	model.board = 25;
	target_sample();
	target_write_byte(0x03, 0x07);
	shim_run_work();
	CHECK(!model.power_on);
	/* The old cool sample cannot authorize a restart after a failed read. */
	model.temperature_error = 1;
	target_sample();
	CHECK(model.repower_calls == 0);
	model.temperature_error = 0;
	model.board = 80;
	target_sample();
	CHECK(model.repower_calls == 0);
	model.board = 25;
	model.soc = target_read_byte(0x67);
	target_sample();
	CHECK(model.repower_calls == 0);
	model.soc--;
	target_sample();
	CHECK(model.power_on && model.repower_calls == 1);

	/* A failed rail check must not schedule repeated power cycles. */
	target_write_byte(0x03, 0x07);
	shim_run_work();
	model.repower_error = -ETIMEDOUT;
	target_sample();
	target_sample();
	CHECK(!model.power_on && model.repower_calls == 2);
}

static void test_transfers(void)
{
	uint8_t buf[4];
	uint8_t data[2] = { 0x02, 0x00 };

	fresh_board();
	/* The index wraps from 0xff to 0x00. */
	target_read(0xff, buf, 2);
	CHECK(buf[1] == 0x90);

	/* A command takes effect at STOP only. */
	target_write_aborted(0x03, data, 1);
	shim_run_work();
	CHECK(model.power_off_calls == 0);
	/* The aborted transfer leaves no stale index behind. */
	CHECK(target_read_byte(0x00) == 0x90);
	target_write_byte(0x03, 0x02);
	shim_run_work();
	CHECK(model.power_off_calls == 1 && model.power_on == 0);
	CHECK(target_read_byte(0x0d) == 0x80);
	/* A repeated read does not repeat the command. */
	CHECK(target_read_byte(0x03) == 0);
	shim_run_work();
	CHECK(model.power_off_calls == 1);

	model.power_on = 1;
	target_write_byte(0x03, 0x03);
	shim_run_work();
	CHECK(model.reset_calls == 1);
	CHECK(target_read_byte(0x0d) == 0x81);

	/* Unknown commands are ignored. */
	target_write_byte(0x03, 0x55);
	shim_run_work();
	CHECK(model.power_off_calls == 1 && model.reset_calls == 1);

	/* A multi-byte write continues at the next register. */
	data[0] = 1;
	data[1] = 90;
	target_write(0x65, data, 2);
	CHECK(target_read_byte(0x65) == 1 && target_read_byte(0x66) == 90);
}

static void put_offset(uint32_t off)
{
	uint8_t be[4] = { off >> 24, off >> 16, off >> 8, off };

	target_write(FW_REG_OFFSET, be, 4);
}

/* Program one 128-byte block as mcu-util does, in 32-byte writes. */
static void put_block(uint32_t off, const uint8_t *data)
{
	put_offset(off);
	for (int i = 0; i < 128; i += 32) {
		target_write((uint8_t)(FW_REG_DATA + i), data + i, 32);
	}
}

static void upload(const uint8_t *pkg, uint32_t from, uint32_t to)
{
	target_write_byte(FW_REG_CMD, FW_CMD_UNLOCK);
	for (uint32_t off = from & ~(PMCU_PAGE_SIZE - 1); off < to; off += PMCU_PAGE_SIZE) {
		put_offset(off);
		target_write_byte(FW_REG_CMD, FW_CMD_ERASE);
	}
	for (uint32_t off = from; off < to; off += 128) {
		put_block(off, pkg + off);
	}
	target_write_byte(FW_REG_CMD, FW_CMD_LOCK);
}

static void test_aborted_flash_commands(void)
{
	uint8_t cmd = FW_CMD_UNLOCK;

	fresh_board();
	target_write_aborted(FW_REG_CMD, &cmd, 1);
	CHECK(!fw_window_unlocked());
	target_write_byte(FW_REG_CMD, FW_CMD_UNLOCK);
	sim_load(PMCU_STAGING_OFFSET, pkg_b, PMCU_PACKAGE_SIZE);
	put_offset(0);
	cmd = FW_CMD_ERASE;
	target_write_aborted(FW_REG_CMD, &cmd, 1);
	cmd = FW_CMD_LOCK;
	target_write_aborted(FW_REG_CMD, &cmd, 1);
	shim_run_work();
	CHECK(fw_window_unlocked());
	CHECK(!memcmp(sim_flash + PMCU_STAGING_OFFSET, pkg_b, PMCU_PACKAGE_SIZE));
	CHECK(target_read_byte(0x00) == SG2042_PIONEER && fw_window_unlocked());
}

static void test_flash_window(void)
{
	uint8_t buf[128], block[128];
	struct sg2042_update_status st;

	fresh_board();
	/* Writes need the unlock command. */
	put_offset(0);
	target_write_byte(FW_REG_CMD, FW_CMD_ERASE);
	memset(block, 0x5a, sizeof(block));
	put_block(0x100, block);
	CHECK(sim_flash[PMCU_STAGING_OFFSET + 0x100] == 0xff);

	/* The host sees only the staging slot. */
	target_write_byte(FW_REG_CMD, FW_CMD_UNLOCK);
	put_offset(0);
	target_write_byte(FW_REG_CMD, FW_CMD_ERASE);
	put_block(0x100, block);
	put_offset(0x100);
	target_read(FW_REG_DATA, buf, 32);
	CHECK(!memcmp(buf, block, 32));
	CHECK(sim_flash[PMCU_STAGING_OFFSET + 0x100] == 0x5a);
	CHECK(!memcmp(sim_flash, pkg_a, PMCU_PACKAGE_SIZE));
	/* Erase is ignored outside the window and off page boundaries. */
	put_offset(0x100);
	target_write_byte(FW_REG_CMD, FW_CMD_ERASE);
	CHECK(sim_flash[PMCU_STAGING_OFFSET + 0x100] == 0x5a);
	put_offset(PMCU_PACKAGE_SIZE);
	target_write_byte(FW_REG_CMD, FW_CMD_ERASE);
	put_offset(0x20000);
	target_read(FW_REG_DATA, buf, 4);
	CHECK(buf[0] == 0xff && buf[3] == 0xff);
	/* A block that ends with a bus error is not programmed. */
	put_offset(0x200);
	target_write(FW_REG_DATA, block, 32);
	target_write(FW_REG_DATA + 32, block, 32);
	target_write(FW_REG_DATA + 64, block, 32);
	target_write_aborted(FW_REG_DATA + 96, block, 32);
	target_write_byte(0x65, 2);
	CHECK(sim_flash[PMCU_STAGING_OFFSET + 0x200] == 0xff);
	target_write_byte(FW_REG_CMD, FW_CMD_LOCK);
	shim_run_work();
	sg2042_update_get_status(&st);
	CHECK(!st.upload_open && st.staged_result != PMCU_IMAGE_OK);
	CHECK(st.log.kind == PMCU_IDLE);
}

/* True when the staging slot holds the application of pkg. */
static int holds_staged(const uint8_t *pkg)
{
	return !memcmp(sim_flash + PMCU_STAGING_OFFSET + PMCU_APP_OFFSET, pkg + PMCU_APP_OFFSET,
		       PMCU_PACKAGE_SIZE - PMCU_APP_OFFSET);
}

static void reboot_board(void)
{
	sim_arm(0, NULL);
	CHECK(pmcu_boot() == 0);
	memset(&model, 0, sizeof(model));
	target_init();
}

static void test_update(void)
{
	static jmp_buf env;
	struct sg2042_update_status st;
	struct pmcu_state log;

	fresh_board();
	shim_reboot_jump = &env;
	/* Same order as "mcu-util upgrade-full". */
	upload(pkg_b, 0, PMCU_PACKAGE_SIZE);
	CHECK(!memcmp(sim_flash + PMCU_STAGING_OFFSET, pkg_b, PMCU_PACKAGE_SIZE));
	CHECK(!memcmp(sim_flash, pkg_a, PMCU_PACKAGE_SIZE));
	shim_run_work();
	sg2042_update_get_status(&st);
	CHECK(st.staged_result == PMCU_IMAGE_OK && st.staged.version == 10);
	CHECK(st.log.kind == PMCU_PENDING && st.log.value == st.staged.crc);
	CHECK(model.power_on == 1);

	/* REG_CMD 0x08 arms the install. A normal power-off installs it. */
	target_write_byte(0x03, 0x08);
	shim_run_work();
	CHECK(sg2042_update_is_armed());
	CHECK(model.reboots == 0 && model.power_on == 1);
	if (setjmp(env) == 0) {
		target_write_byte(0x03, 0x02);
		shim_run_work();
	}
	CHECK(model.reboots == 1 && model.power_on == 0);
	pmcu_log_read(&log);
	CHECK(log.kind == PMCU_PENDING && (log.flags & PMCU_FLAG_HOST_OFF));

	/* The bootloader installs it. The host stays off on this boot. */
	reboot_board();
	CHECK(!memcmp(sim_flash + PMCU_APP_OFFSET, pkg_b + PMCU_APP_OFFSET,
		      PMCU_FWINFO_OFFSET - PMCU_APP_OFFSET));
	CHECK(sg2042_update_start_mode() == SG2042_START_MANUAL);
	sg2042_update_get_status(&st);
	CHECK(st.at_boot.kind == PMCU_TRIAL && st.running.version == 10);
	CHECK(st.staged_result == PMCU_IMAGE_OK && st.staged.version == 9);
	CHECK(target_read_byte(0x01) == 10);
	/* Keep the rollback image until confirmation runs. */
	shim_uptime_ms += 9999;
	shim_run_work();
	sg2042_update_get_status(&st);
	CHECK(st.log.kind == PMCU_TRIAL && st.staged_result == PMCU_IMAGE_OK);
	shim_uptime_ms++;
	shim_run_work();
	pmcu_log_read(&log);
	CHECK(log.kind == PMCU_CONFIRMED);
	/* Check the console snapshot before a flash lock refreshes it. */
	sg2042_update_get_status(&st);
	CHECK(st.log.kind == PMCU_CONFIRMED && st.running.version == 10);
	CHECK(st.staged_result == PMCU_IMAGE_NO_FWINFO);
	CHECK(st.staged.version == 0 && st.staged.crc == 0 && st.staged.size == 0);
	CHECK(pmcu_image_check(PMCU_STAGING, NULL) == st.staged_result);
	/* A lock command must not make the previous image pending again. */
	target_write_byte(FW_REG_CMD, FW_CMD_UNLOCK);
	target_write_byte(FW_REG_CMD, FW_CMD_LOCK);
	shim_run_work();
	pmcu_log_read(&log);
	CHECK(log.kind == PMCU_CONFIRMED);
	CHECK(pmcu_image_check(PMCU_STAGING, NULL) != PMCU_IMAGE_OK);
	reboot_board();
	CHECK(sg2042_update_start_mode() == SG2042_START_AUTO);

	/* Arming an update without a staged package cannot install anything. */
	model.power_on = 1;
	target_write_byte(0x03, 0x08);
	shim_run_work();
	if (setjmp(env) == 0) {
		target_write_byte(0x03, 0x07);
		shim_run_work();
	}
	CHECK(model.reboots == 0);
	CHECK(model.power_off_calls == 1);
	pmcu_log_read(&log);
	CHECK(log.kind == PMCU_CONFIRMED);
}

static void test_update_reboot(void)
{
	static jmp_buf env;
	struct sg2042_update_status st;
	struct pmcu_state log;

	fresh_board();
	shim_reboot_jump = &env;
	/* Same order as "mcu-util upgrade": fwinfo page, application, fwinfo. */
	target_write_byte(FW_REG_CMD, FW_CMD_UNLOCK);
	put_offset(0x1e000);
	target_write_byte(FW_REG_CMD, FW_CMD_ERASE);
	for (uint32_t off = 0x8000; off < 0x8000 + 0x18000 - 0x2000; off += PMCU_PAGE_SIZE) {
		put_offset(off);
		target_write_byte(FW_REG_CMD, FW_CMD_ERASE);
	}
	for (uint32_t off = 0x8000; off < PMCU_FWINFO_OFFSET; off += 128) {
		put_block(off, pkg_b + off);
	}
	put_block(PMCU_FWINFO_OFFSET, pkg_b + PMCU_FWINFO_OFFSET);
	target_write_byte(FW_REG_CMD, FW_CMD_LOCK);
	shim_run_work();
	pmcu_log_read(&log);
	CHECK(log.kind == PMCU_PENDING);

	/* A reboot command installs the update and powers the host on. */
	target_write_byte(0x03, 0x08);
	if (setjmp(env) == 0) {
		target_write_byte(0x03, 0x07);
		shim_run_work();
	}
	CHECK(model.reboots == 1);
	pmcu_log_read(&log);
	CHECK(log.kind == PMCU_PENDING && !(log.flags & PMCU_FLAG_HOST_OFF));
	reboot_board();
	CHECK(sg2042_update_start_mode() == SG2042_START_WHEN_COOL);

	/* A reset before confirmation restores the previous image. */
	reboot_board();
	pmcu_log_read(&log);
	CHECK(log.kind == PMCU_REVERTED);
	CHECK(!memcmp(sim_flash + PMCU_APP_OFFSET, pkg_a + PMCU_APP_OFFSET,
		      PMCU_FWINFO_OFFSET - PMCU_APP_OFFSET));
	/* The rejected image left in staging is retired at startup. */
	CHECK(pmcu_image_check(PMCU_STAGING, NULL) != PMCU_IMAGE_OK);
	sg2042_update_get_status(&st);
	CHECK(st.staged_result == PMCU_IMAGE_NO_FWINFO);
	CHECK(st.staged.version == 0 && st.staged.crc == 0 && st.staged.size == 0);
}

static void test_upload_during_trial(void)
{
	static jmp_buf env;
	struct pmcu_state log;
	uint8_t buf[4];

	fresh_board();
	shim_reboot_jump = &env;
	upload(pkg_b, 0, PMCU_PACKAGE_SIZE);
	shim_run_work();
	if (setjmp(env) == 0) {
		target_write_byte(0x03, 0x08);
		target_write_byte(0x03, 0x07);
		shim_run_work();
	}
	reboot_board();
	/* Before the confirmation the staging slot keeps the previous image. */
	upload(pkg_b, 0, PMCU_PACKAGE_SIZE);
	shim_run_work();
	CHECK(holds_staged(pkg_a));
	put_offset(0);
	target_read(FW_REG_DATA, buf, 4);
	CHECK(buf[0] == 0xff && buf[3] == 0xff);
	pmcu_log_read(&log);
	CHECK(log.kind == PMCU_TRIAL);
	/* A lock command alone does not make the previous image pending. */
	target_write_byte(FW_REG_CMD, FW_CMD_LOCK);
	shim_run_work();
	pmcu_log_read(&log);
	CHECK(log.kind == PMCU_TRIAL);
	/* A reset now still restores the previous image. */
	reboot_board();
	pmcu_log_read(&log);
	CHECK(log.kind == PMCU_REVERTED);
	CHECK(!memcmp(sim_flash + PMCU_APP_OFFSET, pkg_a + PMCU_APP_OFFSET,
		      PMCU_FWINFO_OFFSET - PMCU_APP_OFFSET));
}

static void test_unfinished_swap(void)
{
	struct pmcu_state state = { .kind = PMCU_INSTALL, .step = PMCU_SWAP_STEPS };
	struct sg2042_update_status st;

	/* An older bootloader could start the primary image before recording
	 * the trial. Preserve the other slot for the next boot.
	 */
	fresh_board();
	sim_load(PMCU_STAGING_OFFSET, pkg_b, PMCU_PACKAGE_SIZE);
	CHECK(pmcu_log_append(&state) == 0);
	target_init();
	target_write_byte(FW_REG_CMD, FW_CMD_UNLOCK);
	sg2042_update_get_status(&st);
	CHECK(!st.upload_open && holds_staged(pkg_b));
	target_write_byte(FW_REG_CMD, FW_CMD_LOCK);
	shim_run_work();
	pmcu_log_read(&state);
	CHECK(state.kind == PMCU_INSTALL && state.step == PMCU_SWAP_STEPS);
}

static void test_failed_retirement(void)
{
	struct sg2042_update_status st;

	fresh_board();
	upload(pkg_b, 0, PMCU_PACKAGE_SIZE);
	shim_run_work();
	reboot_board();
	/* Persist confirmation, then fail the erase of the previous image. */
	sim_arm(2, NULL);
	shim_uptime_ms += 10000;
	shim_run_work();
	CHECK(sim_ops == 2);
	target_write_byte(FW_REG_CMD, FW_CMD_UNLOCK);
	target_write_byte(FW_REG_CMD, FW_CMD_LOCK);
	shim_run_work();
	sg2042_update_get_status(&st);
	CHECK(st.log.kind == PMCU_CONFIRMED && st.running.version == 10);
	CHECK(st.staged_result == PMCU_IMAGE_OK && st.staged.version == 9);

	/* Restarting retries the erase without reinstalling the old image. */
	reboot_board();
	sg2042_update_get_status(&st);
	CHECK(st.log.kind == PMCU_CONFIRMED && st.running.version == 10);
	CHECK(st.staged_result == PMCU_IMAGE_NO_FWINFO);
	upload(pkg_a, 0, PMCU_PACKAGE_SIZE);
	shim_run_work();
	sg2042_update_get_status(&st);
	CHECK(st.log.kind == PMCU_PENDING && st.staged.version == 9);
}

static void test_upload_after_confirm(void)
{
	static jmp_buf env;
	struct pmcu_state log;

	fresh_board();
	shim_reboot_jump = &env;
	upload(pkg_b, 0, PMCU_PACKAGE_SIZE);
	shim_run_work();
	if (setjmp(env) == 0) {
		target_write_byte(0x03, 0x08);
		target_write_byte(0x03, 0x07);
		shim_run_work();
	}
	reboot_board();
	shim_uptime_ms += 10000;
	shim_run_work();
	pmcu_log_read(&log);
	CHECK(log.kind == PMCU_CONFIRMED);
	/* After the confirmation the host can upload again. */
	upload(pkg_a, 0, PMCU_PACKAGE_SIZE);
	shim_run_work();
	CHECK(holds_staged(pkg_a));
	pmcu_log_read(&log);
	CHECK(log.kind == PMCU_PENDING);
}

static void test_pending_crc_mismatch(void)
{
	struct sg2042_update_status st;

	fresh_board();
	upload(pkg_b, 0, PMCU_PACKAGE_SIZE);
	shim_run_work();
	sg2042_update_get_status(&st);
	CHECK(sg2042_update_matches(&st.log, &st.staged));

	/* The old record survived cancellation. Fail the replacement
	 * record after the host has changed the contents of the slot.
	 */
	sim_load(PMCU_STAGING_OFFSET, pkg_c, PMCU_PACKAGE_SIZE);
	sim_arm(1, NULL);
	target_write_byte(FW_REG_CMD, FW_CMD_LOCK);
	shim_run_work();
	sg2042_update_get_status(&st);
	CHECK(st.log.kind == PMCU_PENDING && st.staged_result == PMCU_IMAGE_OK);
	CHECK(!sg2042_update_matches(&st.log, &st.staged));
	CHECK(sg2042_update_install(false) == -ENOENT);
	CHECK(model.power_on && !model.reboots);
}

static void test_cancel_write_error(void)
{
	struct pmcu_state log;

	fresh_board();
	upload(pkg_b, 0, PMCU_PACKAGE_SIZE);
	shim_run_work();
	pmcu_log_read(&log);
	CHECK(log.kind == PMCU_PENDING);
	/* Fail the first cancellation record before the next upload has
	 * overwritten any bytes in the staging slot.
	 */
	sim_arm(1, NULL);
	target_write_byte(FW_REG_CMD, FW_CMD_UNLOCK);
	shim_run_work();
	pmcu_log_read(&log);
	CHECK(log.kind == PMCU_IDLE);
	reboot_board();
	CHECK(target_read_byte(0x01) == 9);
}

static void test_upload_cancels_pending(void)
{
	static jmp_buf env;
	struct sg2042_update_status st;
	struct pmcu_state log;

	fresh_board();
	shim_reboot_jump = &env;
	upload(pkg_b, 0, PMCU_PACKAGE_SIZE);
	shim_run_work();
	target_write_byte(0x03, 0x08);
	shim_run_work();
	CHECK(sg2042_update_is_armed());

	/* "mcu-util upgrade-full" erases the slot, locks, unlocks again and
	 * stops in the middle of the program step.
	 */
	target_write_byte(FW_REG_CMD, FW_CMD_UNLOCK);
	for (uint32_t off = 0; off < PMCU_PACKAGE_SIZE; off += PMCU_PAGE_SIZE) {
		put_offset(off);
		target_write_byte(FW_REG_CMD, FW_CMD_ERASE);
	}
	target_write_byte(FW_REG_CMD, FW_CMD_LOCK);
	shim_run_work();
	sg2042_update_get_status(&st);
	CHECK(st.staged_result == PMCU_IMAGE_NO_FWINFO);
	CHECK(st.log.kind == PMCU_IDLE && !st.armed);
	target_write_byte(FW_REG_CMD, FW_CMD_UNLOCK);
	for (uint32_t off = 0; off < 0x4000; off += 128) {
		put_block(off, pkg_a + off);
	}
	shim_run_work();
	sg2042_update_get_status(&st);
	CHECK(st.upload_open && st.log.kind == PMCU_IDLE && !st.armed);
	pmcu_log_read(&log);
	CHECK(log.kind == PMCU_IDLE);
	/* A power-off does not try to install. */
	if (setjmp(env) == 0) {
		target_write_byte(0x03, 0x02);
		shim_run_work();
	}
	CHECK(model.reboots == 0 && model.power_off_calls == 1);
	reboot_board();
	pmcu_log_read(&log);
	CHECK(log.kind == PMCU_IDLE);
	CHECK(!memcmp(sim_flash + PMCU_APP_OFFSET, pkg_a + PMCU_APP_OFFSET,
		      PMCU_PACKAGE_SIZE - PMCU_APP_OFFSET));
	sg2042_update_get_status(&st);
	CHECK(!st.upload_open && st.staged_result == PMCU_IMAGE_NO_FWINFO);

	/* An unlock alone cancels the pending install, even before any
	 * erase. The next lock checks the slot again.
	 */
	upload(pkg_b, 0, PMCU_PACKAGE_SIZE);
	shim_run_work();
	target_write_byte(0x03, 0x08);
	target_write_byte(FW_REG_CMD, FW_CMD_UNLOCK);
	shim_run_work();
	sg2042_update_get_status(&st);
	CHECK(st.upload_open && st.log.kind == PMCU_IDLE && !st.armed);
	if (setjmp(env) == 0) {
		target_write_byte(0x03, 0x07);
		shim_run_work();
	}
	CHECK(model.reboots == 0);
	target_write_byte(FW_REG_CMD, FW_CMD_LOCK);
	shim_run_work();
	sg2042_update_get_status(&st);
	CHECK(!st.upload_open && st.log.kind == PMCU_PENDING && !st.armed);

	/* An upload of the running firmware leaves nothing to install. */
	upload(pkg_a, 0, PMCU_PACKAGE_SIZE);
	shim_run_work();
	sg2042_update_get_status(&st);
	CHECK(st.staged_result == PMCU_IMAGE_OK && st.staged.crc == st.running.crc);
	CHECK(st.log.kind == PMCU_IDLE);

	/* A complete upload makes the package pending again. */
	upload(pkg_b, 0, PMCU_PACKAGE_SIZE);
	shim_run_work();
	target_write_byte(0x03, 0x08);
	if (setjmp(env) == 0) {
		target_write_byte(0x03, 0x07);
		shim_run_work();
	}
	CHECK(model.reboots == 1);
	reboot_board();
	CHECK(!memcmp(sim_flash + PMCU_APP_OFFSET, pkg_b + PMCU_APP_OFFSET,
		      PMCU_FWINFO_OFFSET - PMCU_APP_OFFSET));
}

int main(int argc, char **argv)
{
	if (argc != 2) {
		fprintf(stderr, "usage: %s fixture-directory\n", argv[0]);
		return 2;
	}
	load_file(argv[1], "a.bin", pkg_a);
	load_file(argv[1], "b.bin", pkg_b);
	load_file(argv[1], "c.bin", pkg_c);
	test_identity();
	test_evb_identity();
	test_policy_registers();
	test_rails();
	test_temperatures();
	test_repower();
	test_transfers();
	test_aborted_flash_commands();
	test_flash_window();
	test_update();
	test_update_reboot();
	test_upload_during_trial();
	test_unfinished_swap();
	test_failed_retirement();
	test_upload_after_confirm();
	test_cancel_write_error();
	test_pending_crc_mismatch();
	test_upload_cancels_pending();
	if (failures) {
		fprintf(stderr, "test_regs: %d failures\n", failures);
		return 1;
	}
	printf("test_regs: pass\n");
	return 0;
}
