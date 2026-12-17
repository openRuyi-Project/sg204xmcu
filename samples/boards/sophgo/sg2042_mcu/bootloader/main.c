/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Resident bootloader. It finishes a pending install or revert from the
 * update log and starts the application in the primary slot. The flash
 * driver refuses to erase or write the bootloader page.
 */
#include <stddef.h>
#include <stdint.h>

#include "boot.h"
#include "layout.h"

#define SCB_VTOR	(*(volatile uint32_t *)0xe000ed08u)
#define FMC_WS		(*(volatile uint32_t *)0x40022000u)
#define WS_ICEN		(1u << 9)
#define WS_ICRST	(1u << 11)

extern uint32_t __data_load[], __data_start[], __data_end[], __bss_start[], __bss_end[];
extern uint32_t __stack_top[];

void reset_handler(void);
static void halt(void);

__attribute__((section(".vectors"), used))
static void (*const vectors[16])(void) = {
	(void (*)(void))__stack_top,
	reset_handler,
	halt,		/* NMI */
	halt,		/* HardFault */
	halt,		/* MemManage */
	halt,		/* BusFault */
	halt,		/* UsageFault */
	halt,		/* SecureFault */
};

void *memcpy(void *dst, const void *src, size_t n)
{
	uint8_t *d = dst;
	const uint8_t *s = src;

	while (n--) {
		*d++ = *s++;
	}
	return dst;
}

void *memset(void *dst, int c, size_t n)
{
	uint8_t *d = dst;

	while (n--) {
		*d++ = (uint8_t)c;
	}
	return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
	const uint8_t *x = a, *y = b;

	for (; n; n--, x++, y++) {
		if (*x != *y) {
			return *x < *y ? -1 : 1;
		}
	}
	return 0;
}

static void halt(void)
{
	/* A reset can resume an interrupted update. */
	for (;;) {
		__asm__ volatile("wfi");
	}
}

static void start_application(void)
{
	const uint32_t base = PMCU_FLASH_BASE + PMCU_APP_OFFSET;
	const uint32_t *vector = (const uint32_t *)base;

	if (FMC_WS & WS_ICEN) {
		FMC_WS &= ~WS_ICEN;
		FMC_WS |= WS_ICRST;
		FMC_WS &= ~WS_ICRST;
		FMC_WS |= WS_ICEN;
	}
	SCB_VTOR = base;
	__asm__ volatile("dsb\n\tisb\n\t"
			 "msr msp, %0\n\t"
			 "bx %1\n"
			 : : "r"(vector[0]), "r"(vector[1]) : "memory");
	halt();
}

void reset_handler(void)
{
	uint32_t *src = __data_load;

	for (uint32_t *dst = __data_start; dst < __data_end; ) {
		*dst++ = *src++;
	}
	for (uint32_t *dst = __bss_start; dst < __bss_end; ) {
		*dst++ = 0;
	}
	/* A valid primary image alone does not prove the swap was recorded. */
	if (pmcu_boot() == 0) {
		start_application();
	}
	halt();
}
