/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Host tests for the update log and the bootloader swap. The flash
 * simulator cuts power at every erase or write call in turn.
 */
#include <errno.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "boot.h"
#include "crc32.h"
#include "flash_hw.h"
#include "flash_sim.h"
#include "image.h"
#include "layout.h"
#include "update_log.h"

static int failures;

#define CHECK(cond) do { \
	if (!(cond)) { \
		fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
		failures++; \
	} \
} while (0)

static uint8_t pkg_a[PMCU_PACKAGE_SIZE], pkg_b[PMCU_PACKAGE_SIZE], pkg_c[PMCU_PACKAGE_SIZE];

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

static uint32_t app_size(const uint8_t *pkg)
{
	struct pmcu_fwinfo info;

	memcpy(&info, pkg + PMCU_FWINFO_OFFSET, sizeof(info));
	return info.desc.app_size;
}

/* True when the package view at offset runs the application of pkg. */
static int holds(uint32_t offset, const uint8_t *pkg)
{
	return !memcmp(sim_flash + offset + PMCU_APP_OFFSET, pkg + PMCU_APP_OFFSET,
		       app_size(pkg)) &&
	       !memcmp(sim_flash + offset + PMCU_FWINFO_OFFSET, pkg + PMCU_FWINFO_OFFSET,
		       PMCU_FWINFO_SIZE);
}

static void setup_pending(const uint8_t *running, const uint8_t *staged)
{
	struct pmcu_state st = { .kind = PMCU_PENDING };
	struct pmcu_image img;

	sim_erase_all();
	sim_load(0, running, PMCU_PACKAGE_SIZE);
	sim_load(PMCU_STAGING_OFFSET, staged, PMCU_PACKAGE_SIZE);
	sim_arm(0, NULL);
	CHECK(pmcu_image_check(PMCU_STAGING, &img) == PMCU_IMAGE_OK);
	st.value = img.crc;
	CHECK(pmcu_log_append(&st) == 0);
}

/* Boot until pmcu_boot() returns. The first boot loses power at cut.
 * A second cut hits the recovery when second is not zero.
 */
static int boot_with_cuts(unsigned long cut, unsigned long second)
{
	static jmp_buf env;
	volatile int round = 0;
	int ret;

	for (;;) {
		unsigned long at = round == 0 ? cut : round == 1 ? second : 0;

		sim_arm(at, &env);
		if (setjmp(env) == 0) {
			ret = pmcu_boot();
			sim_arm(0, NULL);
			return ret;
		}
		round++;
		if (round > 3) {
			return -1;
		}
	}
}

static unsigned long count_ops(void)
{
	sim_arm(0, NULL);
	CHECK(pmcu_boot() == 0);
	return sim_ops;
}

static void test_crc(void)
{
	CHECK(pmcu_crc32(0, "123456789", 9) == 0xcbf43926u);
}

static void test_image_checks(void)
{
	struct pmcu_image img;
	uint8_t vendor[0x10000];

	sim_erase_all();
	sim_load(0, pkg_a, sizeof(pkg_a));
	CHECK(pmcu_image_check(PMCU_PRIMARY, &img) == PMCU_IMAGE_OK);
	CHECK(img.version == 9 && img.size == app_size(pkg_a));
	sim_flash[PMCU_APP_OFFSET + 100] ^= 1;
	CHECK(pmcu_image_check(PMCU_PRIMARY, NULL) == PMCU_IMAGE_BAD_CRC);

	/* An original 64 KiB image keeps its fwinfo at 0xff80. */
	memset(vendor, 0xff, sizeof(vendor));
	memcpy(vendor + 0xff80, pkg_a + PMCU_FWINFO_OFFSET, 128);
	sim_erase_all();
	sim_load(PMCU_STAGING_OFFSET, vendor, sizeof(vendor));
	CHECK(pmcu_image_check(PMCU_STAGING, NULL) == PMCU_IMAGE_NO_FWINFO);
}

static void test_log(void)
{
	static jmp_buf env;
	struct pmcu_state st, got;
	const unsigned int total = 1200;

	sim_erase_all();
	sim_arm(0, NULL);
	pmcu_log_read(&got);
	CHECK(got.kind == PMCU_IDLE);
	for (unsigned int i = 0; i < total; i++) {
		st = (struct pmcu_state){ .kind = PMCU_INSTALL, .step = i % 37, .value = i };
		CHECK(pmcu_log_append(&st) == 0);
		pmcu_log_read(&got);
		CHECK(got.kind == PMCU_INSTALL && got.value == i && got.step == i % 37);
	}

	/* Cut power at every call around a compaction. */
	for (unsigned long cut = 1; cut <= 6; cut++) {
		volatile unsigned int done = 0;

		sim_erase_all();
		sim_arm(0, NULL);
		for (unsigned int i = 0; i < 510; i++) {
			st = (struct pmcu_state){ .kind = PMCU_INSTALL, .value = i };
			pmcu_log_append(&st);
		}
		done = 510;
		sim_arm(cut, &env);
		if (setjmp(env) == 0) {
			for (; done < 520; done++) {
				st = (struct pmcu_state){ .kind = PMCU_INSTALL, .value = done };
				CHECK(pmcu_log_append(&st) == 0);
			}
		}
		sim_arm(0, NULL);
		pmcu_log_read(&got);
		CHECK(got.value == done || got.value + 1 == done);
		st = (struct pmcu_state){ .kind = PMCU_TRIAL, .value = 9999 };
		CHECK(pmcu_log_append(&st) == 0);
		pmcu_log_read(&got);
		CHECK(got.kind == PMCU_TRIAL && got.value == 9999);
	}
}

/* The flash primitives refuse the bootloader page and addresses
 * outside the flash. gd32_flash.c uses the same range check.
 */
static void test_flash_guard(void)
{
	const uint32_t boot = PMCU_FLASH_BASE + PMCU_BOOT_OFFSET;
	const uint32_t end = PMCU_FLASH_BASE + PMCU_FLASH_SIZE;
	uint8_t data[16];

	memset(data, 0, sizeof(data));
	sim_erase_all();
	sim_load(0, pkg_a, PMCU_PACKAGE_SIZE);
	sim_arm(0, NULL);
	CHECK(!pmcu_flash_writable(boot, 4));
	CHECK(!pmcu_flash_writable(boot + PMCU_BOOT_SIZE - 4, 4));
	CHECK(!pmcu_flash_writable(boot + PMCU_BOOT_SIZE - 4, 8));
	CHECK(pmcu_flash_writable(boot + PMCU_BOOT_SIZE, PMCU_PAGE_SIZE));
	CHECK(pmcu_flash_writable(end - PMCU_PAGE_SIZE, PMCU_PAGE_SIZE));
	CHECK(!pmcu_flash_writable(end - 4, 8));
	CHECK(!pmcu_flash_writable(end, 4));
	CHECK(!pmcu_flash_writable(0xfffffffcu, 8));
	CHECK(pmcu_flash_erase(boot) == -EINVAL);
	CHECK(pmcu_flash_write(boot, data, sizeof(data)) == -EINVAL);
	CHECK(pmcu_flash_write(boot + PMCU_BOOT_SIZE - 8, data, sizeof(data)) == -EINVAL);
	CHECK(pmcu_flash_erase(end) == -EINVAL);
	CHECK(sim_ops == 0);
	CHECK(!memcmp(sim_flash, pkg_a, PMCU_BOOT_SIZE));
}

static void test_install(void)
{
	unsigned long ops;
	struct pmcu_state st;

	setup_pending(pkg_a, pkg_b);
	ops = count_ops();
	CHECK(holds(0, pkg_b) && holds(PMCU_STAGING_OFFSET, pkg_a));
	pmcu_log_read(&st);
	CHECK(st.kind == PMCU_TRIAL);
	printf("install: %lu flash calls, each one cut in turn\n", ops);

	for (unsigned long cut = 1; cut <= ops; cut++) {
		setup_pending(pkg_a, pkg_b);
		sim_seed((unsigned int)cut);
		CHECK(boot_with_cuts(cut, cut % 3 ? 0 : 1 + cut % 17) == 0);
		CHECK(holds(0, pkg_b) && holds(PMCU_STAGING_OFFSET, pkg_a));
		CHECK(!memcmp(sim_flash, pkg_a, PMCU_BOOT_SIZE));
		pmcu_log_read(&st);
		CHECK(st.kind == PMCU_TRIAL);
	}
}

static void setup_trial(void)
{
	setup_pending(pkg_a, pkg_b);
	CHECK(boot_with_cuts(0, 0) == 0);
}

static void test_revert(void)
{
	unsigned long ops;
	struct pmcu_state st;

	/* A reset before the new image confirms itself restores image A. */
	setup_trial();
	ops = count_ops();
	CHECK(holds(0, pkg_a) && holds(PMCU_STAGING_OFFSET, pkg_b));
	pmcu_log_read(&st);
	CHECK(st.kind == PMCU_REVERTED);
	for (unsigned long cut = 1; cut <= ops; cut++) {
		setup_trial();
		sim_seed((unsigned int)cut * 7u);
		CHECK(boot_with_cuts(cut, cut % 4 ? 0 : 2) == 0);
		CHECK(holds(0, pkg_a) && holds(PMCU_STAGING_OFFSET, pkg_b));
		pmcu_log_read(&st);
		CHECK(st.kind == PMCU_REVERTED);
	}
	/* Later resets keep image A. */
	CHECK(boot_with_cuts(0, 0) == 0 && holds(0, pkg_a));
}

static void test_trial_record_error(void)
{
	struct pmcu_state st;
	unsigned long last;

	setup_pending(pkg_a, pkg_b);
	last = count_ops();
	setup_pending(pkg_a, pkg_b);
	/* Fail the trial record after both complete images have moved. */
	sim_arm(last, NULL);
	CHECK(pmcu_boot() == -EIO);
	CHECK(holds(0, pkg_b) && holds(PMCU_STAGING_OFFSET, pkg_a));
	pmcu_log_read(&st);
	CHECK(st.kind == PMCU_INSTALL && st.step == PMCU_SWAP_STEPS);

	/* The next reset must finish the log before starting the new image. */
	CHECK(boot_with_cuts(0, 0) == 0);
	pmcu_log_read(&st);
	CHECK(st.kind == PMCU_TRIAL);
	CHECK(boot_with_cuts(0, 0) == 0);
	CHECK(holds(0, pkg_a));
}

static void test_confirmed(void)
{
	struct pmcu_state st = { .kind = PMCU_CONFIRMED };

	setup_trial();
	CHECK(pmcu_log_append(&st) == 0);
	CHECK(count_ops() == 0);
	CHECK(holds(0, pkg_b));
	/* A second update starts from the confirmed image. */
	sim_load(PMCU_STAGING_OFFSET, pkg_c, PMCU_PACKAGE_SIZE);
	{
		struct pmcu_image img;

		CHECK(pmcu_image_check(PMCU_STAGING, &img) == PMCU_IMAGE_OK);
		st = (struct pmcu_state){ .kind = PMCU_PENDING, .value = img.crc };
	}
	sim_erase_all();
	sim_load(0, pkg_b, PMCU_PACKAGE_SIZE);
	sim_load(PMCU_STAGING_OFFSET, pkg_c, PMCU_PACKAGE_SIZE);
	CHECK(pmcu_log_append(&st) == 0);
	CHECK(boot_with_cuts(0, 0) == 0);
	CHECK(holds(0, pkg_c) && holds(PMCU_STAGING_OFFSET, pkg_b));
}

static void test_rejected(void)
{
	struct pmcu_state st;

	/* A staged image changed after the request is not installed. */
	setup_pending(pkg_a, pkg_b);
	sim_flash[PMCU_STAGING_OFFSET + PMCU_APP_OFFSET + 4000] ^= 0x10;
	CHECK(boot_with_cuts(0, 0) == 0);
	CHECK(holds(0, pkg_a));
	pmcu_log_read(&st);
	CHECK(st.kind == PMCU_REJECTED);

	/* A request for another image is not installed. */
	setup_pending(pkg_a, pkg_b);
	sim_load(PMCU_STAGING_OFFSET, pkg_c, PMCU_PACKAGE_SIZE);
	CHECK(boot_with_cuts(0, 0) == 0);
	CHECK(holds(0, pkg_a));
	pmcu_log_read(&st);
	CHECK(st.kind == PMCU_REJECTED);
}

static void test_broken_primary(void)
{
	struct pmcu_state st;

	/* A valid staged image replaces a damaged primary image. */
	sim_erase_all();
	sim_load(0, pkg_a, PMCU_PACKAGE_SIZE);
	sim_load(PMCU_STAGING_OFFSET, pkg_b, PMCU_PACKAGE_SIZE);
	sim_flash[PMCU_APP_OFFSET + 10] ^= 0xff;
	CHECK(boot_with_cuts(0, 0) == 0);
	CHECK(holds(0, pkg_b));
	pmcu_log_read(&st);
	CHECK(st.kind == PMCU_TRIAL);
	/* No revert to a damaged image. */
	CHECK(boot_with_cuts(0, 0) == 0);
	CHECK(holds(0, pkg_b));
	pmcu_log_read(&st);
	CHECK(st.kind == PMCU_CONFIRMED);

	/* Nothing to start. */
	sim_erase_all();
	sim_load(0, pkg_a, PMCU_PACKAGE_SIZE);
	sim_flash[PMCU_APP_OFFSET + 10] ^= 0xff;
	CHECK(boot_with_cuts(0, 0) != 0);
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
	test_crc();
	test_image_checks();
	test_log();
	test_flash_guard();
	test_install();
	test_revert();
	test_trial_record_error();
	test_confirmed();
	test_rejected();
	test_broken_primary();
	if (failures) {
		fprintf(stderr, "test_boot: %d failures\n", failures);
		return 1;
	}
	printf("test_boot: pass\n");
	return 0;
}
