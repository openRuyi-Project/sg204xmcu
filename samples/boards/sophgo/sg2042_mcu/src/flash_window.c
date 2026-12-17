/* SPDX-License-Identifier: Apache-2.0 */
/* Byte-level model of the original flash registers. It has no Zephyr
 * dependencies, so the host tests use the same code.
 */
#include <string.h>

#include "flash_hw.h"
#include "flash_window.h"
#include "layout.h"

#define BLOCK 128u

static struct {
	void (*on_unlock)(void);
	void (*on_lock)(void);
	bool may_unlock;
	bool unlocked;
	bool flush;
	uint8_t pending_command;
	uint8_t offset[4];
	uint8_t data[BLOCK];
	uint32_t generation;
} w;

void fw_window_init(void (*on_unlock)(void), void (*on_lock)(void))
{
	memset(&w, 0, sizeof(w));
	w.on_unlock = on_unlock;
	w.on_lock = on_lock;
	w.may_unlock = true;
}

void fw_window_allow_unlock(bool allow)
{
	w.may_unlock = allow;
	if (!allow) {
		w.unlocked = false;
	}
}

static uint32_t offset(void)
{
	return (uint32_t)w.offset[0] << 24 | (uint32_t)w.offset[1] << 16 |
	       (uint32_t)w.offset[2] << 8 | w.offset[3];
}

bool fw_window_owns(uint8_t reg)
{
	return reg == FW_REG_CMD || reg >= FW_REG_OFFSET;
}

static void command(uint8_t cmd)
{
	uint32_t off = offset();

	switch (cmd) {
	case FW_CMD_UNLOCK:
		if (!w.may_unlock) {
			break;
		}
		w.unlocked = true;
		w.generation++;
		if (w.on_unlock) {
			w.on_unlock();
		}
		break;
	case FW_CMD_LOCK:
		w.unlocked = false;
		if (w.may_unlock && w.on_lock) {
			w.on_lock();
		}
		break;
	case FW_CMD_ERASE:
		/* Like the original, ignore unaligned or out-of-range offsets. */
		if (w.unlocked && !(off & (PMCU_PAGE_SIZE - 1)) && off < PMCU_PACKAGE_SIZE) {
			w.generation++;
			(void)pmcu_flash_erase(PMCU_STAGING + off);
		}
		break;
	default:
		break;
	}
}

void fw_window_write(uint8_t reg, uint8_t byte)
{
	if (reg == FW_REG_CMD) {
		w.pending_command = byte;
	} else if (reg >= FW_REG_DATA) {
		w.data[reg - FW_REG_DATA] = byte;
		if (reg == 0xff) {
			w.flush = true;
		}
	} else if (reg >= FW_REG_OFFSET) {
		w.offset[reg - FW_REG_OFFSET] = byte;
	}
}

uint8_t fw_window_read(uint8_t reg)
{
	uint32_t off;

	if (reg >= FW_REG_DATA) {
		if (!w.may_unlock) {
			return 0xff;
		}
		off = offset() + (reg - FW_REG_DATA);
		return off < PMCU_PACKAGE_SIZE ? *pmcu_flash_ptr(PMCU_STAGING + off) : 0xff;
	}
	if (reg >= FW_REG_OFFSET) {
		return w.offset[reg - FW_REG_OFFSET];
	}
	return 0xff;
}

void fw_window_stop(void)
{
	uint32_t off = offset() & ~(BLOCK - 1);

	if (w.pending_command != 0U) {
		command(w.pending_command);
		w.pending_command = 0U;
	}
	if (!w.flush) {
		return;
	}
	w.flush = false;
	if (w.unlocked && off < PMCU_PACKAGE_SIZE) {
		w.generation++;
		(void)pmcu_flash_write(PMCU_STAGING + off, w.data, BLOCK);
	}
}

void fw_window_abort(void)
{
	w.pending_command = 0U;
	w.flush = false;
}

bool fw_window_unlocked(void)
{
	return w.unlocked;
}

uint32_t fw_window_generation(void)
{
	return w.generation;
}
