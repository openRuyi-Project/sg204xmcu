/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "flash_hw.h"
#include "flash_sim.h"
#include "layout.h"

uint8_t sim_flash[SIM_SIZE];
unsigned long sim_ops;
static unsigned long cut;
static jmp_buf *jump;
static unsigned int rng = 1;

static unsigned int next_random(void)
{
	rng = rng * 1103515245u + 12345u;
	return rng >> 8;
}

void sim_seed(unsigned int seed)
{
	rng = seed ? seed : 1;
}

void sim_arm(unsigned long cut_at, jmp_buf *where)
{
	sim_ops = 0;
	cut = cut_at;
	jump = where;
}

void sim_load(uint32_t offset, const void *data, size_t len)
{
	memcpy(sim_flash + offset, data, len);
}

void sim_erase_all(void)
{
	memset(sim_flash, 0xff, sizeof(sim_flash));
}

static int cut_now(void)
{
	return ++sim_ops == cut && cut;
}

static void power_off(void)
{
	cut = 0;
	longjmp(*jump, 1);
}

_Static_assert(SIM_SIZE == PMCU_FLASH_SIZE, "the simulator covers the whole flash");

int pmcu_flash_erase(uint32_t addr)
{
	uint8_t *page;

	if ((addr & (PMCU_PAGE_SIZE - 1)) || !pmcu_flash_writable(addr, PMCU_PAGE_SIZE)) {
		return -EINVAL;
	}
	page = sim_flash + (addr - PMCU_FLASH_BASE);
	if (!cut_now()) {
		memset(page, 0xff, PMCU_PAGE_SIZE);
		return 0;
	}
	if (!jump) {
		return -EIO;
	}
	/* An interrupted erase leaves a mix of erased and old bytes. */
	for (uint32_t i = 0; i < PMCU_PAGE_SIZE; i++) {
		if (next_random() & 1) {
			page[i] = 0xff;
		}
	}
	power_off();
	return 0;
}

int pmcu_flash_write(uint32_t addr, const void *data, uint32_t len)
{
	const uint8_t *src = data;
	uint8_t *dst;
	uint32_t stop = len;
	int torn = 0;

	if ((addr & 3u) || (len & 3u) || !pmcu_flash_writable(addr, len)) {
		return -EINVAL;
	}
	dst = sim_flash + (addr - PMCU_FLASH_BASE);
	if (cut_now()) {
		if (!jump) {
			return -EIO;
		}
		torn = 1;
		stop = len ? (next_random() % (len / 4)) * 4 : 0;
	}
	for (uint32_t i = 0; i < stop; i += 4) {
		uint32_t old, word;

		memcpy(&old, dst + i, 4);
		memcpy(&word, src + i, 4);
		if (word == 0xffffffffu) {
			continue;
		}
		if (old != 0xffffffffu) {
			return -EIO;	/* The FMC refuses to program a used word. */
		}
		memcpy(dst + i, &word, 4);
	}
	if (torn) {
		if (stop < len) {
			uint32_t old, word;

			/* The word being programmed gets only some of its bits. */
			memcpy(&old, dst + stop, 4);
			memcpy(&word, src + stop, 4);
			old &= word | (uint32_t)next_random();
			memcpy(dst + stop, &old, 4);
		}
		power_off();
	}
	return 0;
}

const uint8_t *pmcu_flash_ptr(uint32_t addr)
{
	return sim_flash + (addr - PMCU_FLASH_BASE);
}
