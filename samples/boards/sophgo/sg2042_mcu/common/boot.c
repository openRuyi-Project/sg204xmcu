/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>

#include "boot.h"
#include "flash_hw.h"
#include "image.h"
#include "layout.h"
#include "update_log.h"

#define STEP_RETRIES 3

static uint32_t primary_page(unsigned int page)
{
	return PMCU_PRIMARY + PMCU_APP_OFFSET + page * PMCU_PAGE_SIZE;
}

static uint32_t staging_page(unsigned int page)
{
	return PMCU_STAGING + PMCU_APP_OFFSET + page * PMCU_PAGE_SIZE;
}

static int copy_page(uint32_t dst, uint32_t src)
{
	int err = pmcu_flash_erase(dst);

	if (!err) {
		err = pmcu_flash_write(dst, pmcu_flash_ptr(src), PMCU_PAGE_SIZE);
	}
	if (!err && memcmp(pmcu_flash_ptr(dst), pmcu_flash_ptr(src), PMCU_PAGE_SIZE)) {
		err = -EIO;
	}
	return err;
}

static int swap_step(unsigned int step)
{
	const uint32_t scratch = PMCU_FLASH_BASE + PMCU_SCRATCH_OFFSET;
	unsigned int page = step / 3;
	int err = -EIO;

	for (int tries = 0; tries < STEP_RETRIES && err; tries++) {
		switch (step % 3) {
		case 0:
			err = copy_page(scratch, primary_page(page));
			break;
		case 1:
			err = copy_page(primary_page(page), staging_page(page));
			break;
		default:
			err = copy_page(staging_page(page), scratch);
			break;
		}
	}
	return err;
}

/* Run the swap from the recorded step and record each finished step. */
static int swap(struct pmcu_state *state)
{
	while (state->step < PMCU_SWAP_STEPS) {
		int err = swap_step(state->step);

		if (err) {
			return err;
		}
		state->step++;
		err = pmcu_log_append(state);
		if (err) {
			return err;
		}
	}
	return 0;
}

static int set(struct pmcu_state *state, uint8_t kind, uint32_t value)
{
	state->kind = kind;
	state->step = 0;
	state->value = value;
	return pmcu_log_append(state);
}

static int start_install(struct pmcu_state *state, uint32_t crc)
{
	int err = set(state, PMCU_INSTALL, crc);

	if (!err) {
		err = swap(state);
	}
	if (!err) {
		err = set(state, PMCU_TRIAL, crc);
	}
	return err;
}

static int start_revert(struct pmcu_state *state, uint32_t crc)
{
	int err = set(state, PMCU_REVERT, crc);

	if (!err) {
		err = swap(state);
	}
	if (!err) {
		err = set(state, PMCU_REVERTED, crc);
	}
	return err;
}

int pmcu_boot(void)
{
	struct pmcu_state state;
	struct pmcu_image staged;
	int err = 0;

	pmcu_log_read(&state);
	switch (state.kind) {
	case PMCU_PENDING:
		if (pmcu_image_check(PMCU_STAGING, &staged) == PMCU_IMAGE_OK &&
		    staged.crc == state.value) {
			err = start_install(&state, staged.crc);
		} else {
			state.flags = 0;
			err = set(&state, PMCU_REJECTED, state.value);
		}
		break;
	case PMCU_INSTALL:
		err = swap(&state);
		if (!err) {
			err = set(&state, PMCU_TRIAL, state.value);
		}
		break;
	case PMCU_TRIAL:
		/* The new image did not confirm itself before this reset. */
		state.flags = 0;
		if (pmcu_image_check(PMCU_STAGING, &staged) == PMCU_IMAGE_OK) {
			err = start_revert(&state, staged.crc);
		} else {
			err = set(&state, PMCU_CONFIRMED, state.value);
		}
		break;
	case PMCU_REVERT:
		err = swap(&state);
		if (!err) {
			err = set(&state, PMCU_REVERTED, state.value);
		}
		break;
	default:
		break;
	}
	if (err) {
		return err;
	}
	if (pmcu_image_check(PMCU_PRIMARY, NULL) == PMCU_IMAGE_OK) {
		return 0;
	}
	/* Last resort: install a valid staged image over a broken primary. */
	if (pmcu_image_check(PMCU_STAGING, &staged) == PMCU_IMAGE_OK) {
		state.flags = 0;
		err = start_install(&state, staged.crc);
		if (!err && pmcu_image_check(PMCU_PRIMARY, NULL) == PMCU_IMAGE_OK) {
			return 0;
		}
	}
	return err ? err : -ENOENT;
}
