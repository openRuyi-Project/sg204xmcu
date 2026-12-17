/* SPDX-License-Identifier: Apache-2.0 */
#ifndef FLASH_SIM_H
#define FLASH_SIM_H

#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>

#define SIM_SIZE 0x40000u

extern uint8_t sim_flash[SIM_SIZE];
/* Number of erase and write calls since the last sim_arm(). */
extern unsigned long sim_ops;

/*
 * Cut power at the given erase or write call, counted from 1. Zero
 * disables the cut. With a jump buffer, interrupt the operation and
 * jump to the buffer. Without one, return -EIO before modifying flash.
 */
void sim_arm(unsigned long cut_at, jmp_buf *where);
void sim_seed(unsigned int seed);
void sim_load(uint32_t offset, const void *data, size_t len);
void sim_erase_all(void);

#endif
