/* SPDX-License-Identifier: Apache-2.0 */
/* Host build of src/host_regs.c, src/update.c and their stand-ins. */
#include <errno.h>
#include <setjmp.h>
#include <string.h>

#include "../../src/host_regs.c"

#include "flash_window.h"
#include "target.h"
#include "update.h"

struct target_model model;
int64_t shim_uptime_ms;
jmp_buf *shim_reboot_jump;

#define MAX_WORK 8
static struct k_work *queue[MAX_WORK];
static struct k_work_delayable *delayed[MAX_WORK];

int k_work_submit(struct k_work *work)
{
	if (work->pending) {
		return 0;
	}
	for (int i = 0; i < MAX_WORK; i++) {
		if (!queue[i]) {
			queue[i] = work;
			work->pending = true;
			return 1;
		}
	}
	return -EBUSY;
}

int k_work_schedule(struct k_work_delayable *dwork, k_timeout_t delay)
{
	for (int i = 0; i < MAX_WORK; i++) {
		if (!delayed[i] || delayed[i] == dwork) {
			delayed[i] = dwork;
			dwork->due = shim_uptime_ms + delay.ms;
			return 1;
		}
	}
	return -EBUSY;
}

int k_work_reschedule(struct k_work_delayable *dwork, k_timeout_t delay)
{
	return k_work_schedule(dwork, delay);
}

void shim_run_work(void)
{
	for (int i = 0; i < MAX_WORK; i++) {
		struct k_work *work = queue[i];

		if (work) {
			queue[i] = NULL;
			work->pending = false;
			work->handler(work);
		}
		if (delayed[i] && delayed[i]->due <= shim_uptime_ms) {
			struct k_work_delayable *dwork = delayed[i];

			delayed[i] = NULL;
			dwork->work.handler(&dwork->work);
		}
	}
}

void sys_reboot(int type)
{
	(void)type;
	model.reboots++;
	longjmp(*shim_reboot_jump, 1);
}

int sg2042_power_off(void)
{
	model.repower_pending = 0;
	model.power_off_calls++;
	model.power_on = 0;
	return 0;
}

int sg2042_power_reset(void)
{
	model.reset_calls++;
	return model.power_on ? 0 : -EHOSTDOWN;
}

int sg2042_power_wait_for_cooling(void)
{
	sg2042_power_off();
	model.repower_pending = 1;
	return 0;
}

bool sg2042_power_restart_pending(void)
{
	return model.repower_pending != 0;
}

int sg2042_power_repower(void)
{
	model.repower_pending = 0;
	model.repower_calls++;
	if (model.repower_error != 0) {
		return model.repower_error;
	}
	model.power_on = 1;
	return 0;
}

bool sg2042_power_is_on(void)
{
	return model.power_on;
}

uint32_t sg2042_power_uptime(void)
{
	return model.power_on ? 0x1234 : 0;
}

uint32_t sg2042_power_reset_count(void)
{
	return 3;
}

int sg2042_sensors_read_rail(unsigned int channel, uint16_t *sample)
{
	*sample = model.rail[channel];
	return 0;
}

int sg2042_sensors_read_temperature(int *soc, int *board)
{
	if (model.temperature_error) {
		return -EIO;
	}
	*soc = model.soc;
	*board = model.board;
	return 0;
}

static struct sg2042_identity identity = { .board = SG2042_PIONEER };

void target_set_board(enum sg2042_board board, uint8_t pcb)
{
	identity.board = board;
	identity.revision = pcb;
}

void target_init(void)
{
	struct sg2042_update_status status;

	memset(queue, 0, sizeof(queue));
	memset(delayed, 0, sizeof(delayed));
	memset(&live, 0, sizeof(live));
	model.repower_pending = 0;
	index_reg = 0;
	staged_command = 0;
	expect_index = false;
	atomic_set(&command, 0);
	sg2042_update_init();
	sg2042_update_get_status(&status);
	sg2042_regs_init(&identity, status.running.version);
	sg2042_update_started();
}

void target_sample(void)
{
	capture_rails();
	update_temperature();
}

int target_write(uint8_t reg, const uint8_t *data, unsigned int len)
{
	sg2042_regs_begin_write();
	sg2042_regs_receive(reg);
	for (unsigned int i = 0; i < len; i++) {
		sg2042_regs_receive(data[i]);
	}
	sg2042_regs_stop();
	return 0;
}

void target_write_aborted(uint8_t reg, const uint8_t *data, unsigned int len)
{
	sg2042_regs_begin_write();
	sg2042_regs_receive(reg);
	for (unsigned int i = 0; i < len; i++) {
		sg2042_regs_receive(data[i]);
	}
	sg2042_regs_abort();
}

int target_read(uint8_t reg, uint8_t *data, unsigned int len)
{
	sg2042_regs_begin_write();
	sg2042_regs_receive(reg);
	sg2042_regs_begin_read();
	for (unsigned int i = 0; i < len; i++) {
		data[i] = sg2042_regs_transmit();
	}
	(void)sg2042_regs_transmit();	/* Loaded, then flushed at NACK */
	sg2042_regs_stop();
	return (int)len;
}

int target_write_byte(uint8_t reg, uint8_t value)
{
	return target_write(reg, &value, 1);
}

int target_read_byte(uint8_t reg)
{
	uint8_t value;

	target_read(reg, &value, 1);
	return value;
}
