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

static uint8_t pkg_a[PMCU_PACKAGE_SIZE];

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

int main(int argc, char **argv)
{
	if (argc != 2) {
		fprintf(stderr, "usage: %s fixture-directory\n", argv[0]);
		return 2;
	}
	load_file(argv[1], "a.bin", pkg_a);
	test_identity();
	test_evb_identity();
	test_policy_registers();
	test_rails();
	test_temperatures();
	test_repower();
	test_transfers();
	if (failures) {
		fprintf(stderr, "test_regs: %d failures\n", failures);
		return 1;
	}
	printf("test_regs: pass\n");
	return 0;
}
