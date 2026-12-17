/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Run the original mcu-util tool against the register code. The tool is
 * built from its unchanged source with main() renamed. Its /dev/i2c-N
 * access is redirected into the target model by symbol wrapping.
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "boot.h"
#include "flash_sim.h"
#include "image.h"
#include "layout.h"
#include "target.h"
#include "update.h"
#include "update_log.h"

#define FAKE_FD 1000

int mcu_util_main(int argc, char *argv[]);
int __real_open(const char *path, int flags, ...);
int __real_close(int fd);
int __real_ioctl(int fd, unsigned long request, ...);
extern jmp_buf *shim_reboot_jump;
extern int64_t shim_uptime_ms;
void shim_run_work(void);

static int failures;
static unsigned long transfers;
/* Transfers left before the bus fails, as if the tool were killed. */
static long budget = -1;

#define CHECK(cond) do { \
	if (!(cond)) { \
		fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
		failures++; \
	} \
} while (0)

int __wrap_open(const char *path, int flags, ...)
{
	va_list ap;
	int mode;

	if (!strncmp(path, "/dev/i2c-", 9)) {
		return FAKE_FD;
	}
	va_start(ap, flags);
	mode = va_arg(ap, int);
	va_end(ap);
	return __real_open(path, flags, mode);
}

int __wrap_close(int fd)
{
	return fd == FAKE_FD ? 0 : __real_close(fd);
}

static int smbus(struct i2c_smbus_ioctl_data *args)
{
	union i2c_smbus_data *data = args->data;
	uint8_t buf[I2C_SMBUS_BLOCK_MAX];

	if (budget == 0) {
		errno = EIO;
		return -1;
	}
	if (budget > 0) {
		budget--;
	}
	transfers++;
	switch (args->size) {
	case I2C_SMBUS_BYTE_DATA:
		if (args->read_write == I2C_SMBUS_READ) {
			data->byte = (uint8_t)target_read_byte(args->command);
		} else {
			target_write_byte(args->command, data->byte);
		}
		break;
	case I2C_SMBUS_I2C_BLOCK_DATA:
		if (data->block[0] > I2C_SMBUS_BLOCK_MAX) {
			return -EINVAL;
		}
		if (args->read_write == I2C_SMBUS_READ) {
			target_read(args->command, buf, data->block[0]);
			memcpy(&data->block[1], buf, data->block[0]);
		} else {
			target_write(args->command, &data->block[1], data->block[0]);
		}
		break;
	default:
		errno = EOPNOTSUPP;
		return -1;
	}
	/* The work queue runs between host transfers. */
	shim_run_work();
	return 0;
}

int __wrap_ioctl(int fd, unsigned long request, ...)
{
	va_list ap;
	void *arg;

	va_start(ap, request);
	arg = va_arg(ap, void *);
	va_end(ap);
	if (fd != FAKE_FD) {
		return __real_ioctl(fd, request, arg);
	}
	if (request == I2C_SLAVE_FORCE || request == I2C_SLAVE) {
		return (unsigned long)arg == 0x17 ? 0 : -1;
	}
	if (request == I2C_SMBUS) {
		return smbus(arg);
	}
	errno = EINVAL;
	return -1;
}

static int run(const char *cmd, const char *file)
{
	char *argv[6] = {
		"mcu-util", (char *)cmd, "1", "0x17", (char *)file, NULL,
	};

	fflush(stdout);
	return mcu_util_main(5, argv);
}

static void reboot_board(void)
{
	sim_arm(0, NULL);
	CHECK(pmcu_boot() == 0);
	target_init();
}

static int primary_runs(const uint8_t *pkg)
{
	return !memcmp(sim_flash + PMCU_APP_OFFSET, pkg + PMCU_APP_OFFSET,
		       PMCU_PACKAGE_SIZE - PMCU_APP_OFFSET);
}

static void load(const char *path, uint8_t *buf)
{
	FILE *f = fopen(path, "rb");

	if (!f || fread(buf, 1, PMCU_PACKAGE_SIZE, f) != PMCU_PACKAGE_SIZE) {
		fprintf(stderr, "cannot read %s\n", path);
		exit(2);
	}
	fclose(f);
}

static void test_updates(const char *dir, enum sg2042_board board)
{
	static uint8_t pkg_a[PMCU_PACKAGE_SIZE], pkg_b[PMCU_PACKAGE_SIZE];
	static jmp_buf env;
	char a[512], b[512];
	struct sg2042_update_status st;

	target_set_board(board, 0);
	transfers = 0;
	snprintf(a, sizeof(a), "%s/a.bin", dir);
	snprintf(b, sizeof(b), "%s/b.bin", dir);
	load(a, pkg_a);
	load(b, pkg_b);
	shim_reboot_jump = &env;

	/* upgrade-full: erase, write and verify the whole package. */
	sim_erase_all();
	sim_load(0, pkg_a, PMCU_PACKAGE_SIZE);
	target_init();
	CHECK(target_read_byte(0x00) == (int)board);
	CHECK(run("upgrade-full", b) == 0);
	printf("upgrade-full: %lu SMBus transfers\n", transfers);
	sg2042_update_get_status(&st);
	CHECK(st.staged_result == PMCU_IMAGE_OK && st.log.kind == PMCU_PENDING);
	CHECK(primary_runs(pkg_a));

	/* An upload that stops in the program step cancels the pending
	 * install and the arm request.
	 */
	target_write_byte(0x03, 0x08);
	CHECK(sg2042_update_is_armed());
	budget = 500;
	CHECK(run("upgrade-full", a) != 0);
	budget = -1;
	sg2042_update_get_status(&st);
	CHECK(st.upload_open && st.log.kind == PMCU_IDLE && !st.armed);
	if (setjmp(env) == 0) {
		target_write_byte(0x03, 0x02);
		shim_run_work();
	}
	CHECK(primary_runs(pkg_a));
	reboot_board();
	CHECK(primary_runs(pkg_a));
	sg2042_update_get_status(&st);
	CHECK(st.log.kind == PMCU_IDLE && st.staged_result != PMCU_IMAGE_OK);
	CHECK(run("upgrade-full", b) == 0);
	sg2042_update_get_status(&st);
	CHECK(st.staged_result == PMCU_IMAGE_OK && st.log.kind == PMCU_PENDING);

	if (setjmp(env) == 0) {
		uint8_t cmd[2] = { 0x08, 0x07 };

		target_write(0x03, cmd, 1);
		target_write(0x03, cmd + 1, 1);
		shim_run_work();
	}
	reboot_board();
	CHECK(primary_runs(pkg_b));
	/* Before the confirmation the read-back check of the tool fails and
	 * the staging slot keeps the previous image.
	 */
	CHECK(run("upgrade", a) != 0);
	CHECK(run("upgrade-full", b) != 0);
	CHECK(!memcmp(sim_flash + PMCU_STAGING_OFFSET + PMCU_APP_OFFSET,
		      pkg_a + PMCU_APP_OFFSET, PMCU_PACKAGE_SIZE - PMCU_APP_OFFSET));
	sg2042_update_get_status(&st);
	CHECK(st.log.kind == PMCU_TRIAL && !st.upload_open);
	shim_uptime_ms += 20000;
	shim_run_work();

	/* upgrade: fwinfo page, application pages, application, fwinfo. */
	transfers = 0;
	CHECK(run("upgrade", a) == 0);
	printf("upgrade: %lu SMBus transfers\n", transfers);
	sg2042_update_get_status(&st);
	CHECK(st.staged_result == PMCU_IMAGE_OK && st.staged.version == 9);
	CHECK(st.log.kind == PMCU_PENDING);
	if (setjmp(env) == 0) {
		uint8_t cmd[2] = { 0x08, 0x02 };

		target_write(0x03, cmd, 1);
		target_write(0x03, cmd + 1, 1);
		shim_run_work();
	}
	reboot_board();
	CHECK(primary_runs(pkg_a));
	CHECK(target_read_byte(0x01) == 9);
	CHECK(sg2042_update_start_mode() == SG2042_START_MANUAL);
	CHECK(target_read_byte(0x00) == (int)board);
	printf("board 0x%02x: upgrade-full and upgrade complete\n", board);
}

int main(int argc, char **argv)
{
	if (argc != 2) {
		fprintf(stderr, "usage: %s fixture-directory\n", argv[0]);
		return 2;
	}
	test_updates(argv[1], SG2042_EVB);
	test_updates(argv[1], SG2042_PIONEER);
	if (failures) {
		fprintf(stderr, "test_mcu_util: %d failures\n", failures);
		return 1;
	}
	printf("test_mcu_util: pass\n");
	return 0;
}
