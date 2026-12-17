/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>

#include "flash_hw.h"
#include "layout.h"

/* GD32E50x FMC bank 0. The 256 KiB parts use 8 KiB pages. */
#define FMC_BASE	0x40022000u
#define FMC_WS		(*(volatile uint32_t *)(FMC_BASE + 0x00u))
#define FMC_KEY		(*(volatile uint32_t *)(FMC_BASE + 0x04u))
#define FMC_STAT	(*(volatile uint32_t *)(FMC_BASE + 0x0cu))
#define FMC_CTL		(*(volatile uint32_t *)(FMC_BASE + 0x10u))
#define FMC_ADDR	(*(volatile uint32_t *)(FMC_BASE + 0x14u))

#define WS_DCEN		(1u << 10)
#define WS_DCRST	(1u << 12)
#define STAT_BUSY	(1u << 0)
#define STAT_PGERR	(1u << 2)
#define STAT_PGAERR	(1u << 3)
#define STAT_WPERR	(1u << 4)
#define STAT_ENDF	(1u << 5)
#define STAT_ERRORS	(STAT_PGERR | STAT_PGAERR | STAT_WPERR)
#define CTL_PG		(1u << 0)
#define CTL_PER		(1u << 1)
#define CTL_START	(1u << 6)
#define CTL_LK		(1u << 7)
#define KEY0		0x45670123u
#define KEY1		0xcdef89abu

/* An 8 KiB erase stays far below this bound at any core clock. */
#define BUSY_LIMIT	0x01000000u

static void unlock(void)
{
	if (FMC_CTL & CTL_LK) {
		FMC_KEY = KEY0;
		FMC_KEY = KEY1;
	}
	FMC_STAT = STAT_ERRORS | STAT_ENDF;
}

static int finish(uint32_t mode)
{
	uint32_t n = BUSY_LIMIT;
	uint32_t stat;

	while ((stat = FMC_STAT) & STAT_BUSY) {
		if (--n == 0) {
			break;
		}
	}
	FMC_CTL &= ~mode;
	FMC_STAT = STAT_ERRORS | STAT_ENDF;
	if (n == 0) {
		return -ETIMEDOUT;
	}
	return (stat & STAT_ERRORS) ? -EIO : 0;
}

static void lock(void)
{
	FMC_CTL |= CTL_LK;
	/* Drop data cache lines of the modified area. */
	if (FMC_WS & WS_DCEN) {
		FMC_WS &= ~WS_DCEN;
		FMC_WS |= WS_DCRST;
		FMC_WS &= ~WS_DCRST;
		FMC_WS |= WS_DCEN;
	}
}

int pmcu_flash_erase(uint32_t addr)
{
	int err;

	if ((addr & (PMCU_PAGE_SIZE - 1)) || !pmcu_flash_writable(addr, PMCU_PAGE_SIZE)) {
		return -EINVAL;
	}
	unlock();
	FMC_CTL |= CTL_PER;
	FMC_ADDR = addr;
	FMC_CTL |= CTL_START;
	err = finish(CTL_PER);
	lock();
	return err;
}

int pmcu_flash_write(uint32_t addr, const void *data, uint32_t len)
{
	const uint8_t *src = data;
	int err = 0;

	if ((addr & 3u) || (len & 3u) || !pmcu_flash_writable(addr, len)) {
		return -EINVAL;
	}
	unlock();
	for (uint32_t i = 0; i < len && !err; i += 4) {
		uint32_t word = (uint32_t)src[i] | (uint32_t)src[i + 1] << 8 |
				(uint32_t)src[i + 2] << 16 | (uint32_t)src[i + 3] << 24;

		if (word == 0xffffffffu) {
			continue;
		}
		FMC_CTL |= CTL_PG;
		*(volatile uint32_t *)(addr + i) = word;
		err = finish(CTL_PG);
	}
	lock();
	return err;
}

const uint8_t *pmcu_flash_ptr(uint32_t addr)
{
	return (const uint8_t *)addr;
}
