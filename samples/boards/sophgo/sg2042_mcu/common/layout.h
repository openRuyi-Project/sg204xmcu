/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PMCU_LAYOUT_H
#define PMCU_LAYOUT_H

/*
 * Flash map of the 256 KiB GD32E503VC. The update package is a raw image
 * of the first 128 KiB, so the original host tool can install it at
 * offset 0. The running firmware stores an uploaded package in the
 * staging slot instead.
 *
 *   0x00000  resident bootloader
 *   0x02000  update log, two pages
 *   0x06000  swap scratch page (the package stores its EFIT here)
 *            EFIT: the table of struct efie entries that the original
 *            mcu-util tool reads
 *   0x08000  application slot, firmware information block (fwinfo)
 *            in the last 128 bytes of the package
 *   0x20000  staging slot, holds a complete package
 */
#define PMCU_FLASH_BASE		0x08000000u
#define PMCU_FLASH_SIZE		0x40000u
#define PMCU_PAGE_SIZE		0x2000u
#define PMCU_SRAM_BASE		0x20000000u
#define PMCU_SRAM_SIZE		0x18000u

#define PMCU_BOOT_OFFSET	0x00000u
#define PMCU_BOOT_SIZE		0x02000u
#define PMCU_LOG_OFFSET		0x02000u
#define PMCU_LOG_PAGES		2u
#define PMCU_SCRATCH_OFFSET	0x06000u
#define PMCU_EFIT_OFFSET	0x06000u
#define PMCU_APP_OFFSET		0x08000u
#define PMCU_APP_SLOT_SIZE	0x18000u
#define PMCU_PACKAGE_SIZE	0x20000u
#define PMCU_FWINFO_SIZE	128u
#define PMCU_FWINFO_OFFSET	(PMCU_PACKAGE_SIZE - PMCU_FWINFO_SIZE)
#define PMCU_APP_MAX_SIZE	(PMCU_FWINFO_OFFSET - PMCU_APP_OFFSET)
#define PMCU_STAGING_OFFSET	0x20000u
#define PMCU_SWAP_PAGES		(PMCU_APP_SLOT_SIZE / PMCU_PAGE_SIZE)

/* Base addresses of the two package views. */
#define PMCU_PRIMARY		(PMCU_FLASH_BASE)
#define PMCU_STAGING		(PMCU_FLASH_BASE + PMCU_STAGING_OFFSET)

#endif
