/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PMCU_FLASH_HW_H
#define PMCU_FLASH_HW_H

#include <stdbool.h>
#include <stdint.h>

#include "layout.h"

/*
 * Flash primitives. Addresses are absolute CPU addresses. The target
 * implementation is gd32_flash.c. The host tests supply a simulator.
 * Both refuse an erase or write outside pmcu_flash_writable() with
 * -EINVAL.
 */

/* True when the range is inside flash and outside the bootloader page. */
static inline bool pmcu_flash_writable(uint32_t addr, uint32_t len)
{
	return addr >= PMCU_FLASH_BASE + PMCU_BOOT_SIZE &&
	       addr <= PMCU_FLASH_BASE + PMCU_FLASH_SIZE &&
	       len <= PMCU_FLASH_BASE + PMCU_FLASH_SIZE - addr;
}

/* Erase the page at the page-aligned address. */
int pmcu_flash_erase(uint32_t addr);
/* Program erased flash. Words that are 0xffffffff are left untouched. */
int pmcu_flash_write(uint32_t addr, const void *data, uint32_t len);
/* Return a pointer for reading flash at the address. */
const uint8_t *pmcu_flash_ptr(uint32_t addr);

#endif
