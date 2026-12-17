/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SG2042_FLASH_WINDOW_H
#define SG2042_FLASH_WINDOW_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Flash registers of the original firmware at I2C address 0x17:
 *
 *   0x63       command: 2 unlock, 3 lock, 4 erase the page at the offset
 *   0x7c-0x7f  offset, big endian
 *   0x80-0xff  write: 128-byte buffer, programmed at STOP after 0xff
 *              read: flash bytes from the offset
 *
 * Offsets address the staging slot. The running image and the
 * bootloader are never visible to the host.
 */
#define FW_REG_CMD	0x63
#define FW_REG_OFFSET	0x7c
#define FW_REG_DATA	0x80
#define FW_CMD_UNLOCK	0x02
#define FW_CMD_LOCK	0x03
#define FW_CMD_ERASE	0x04

/* on_unlock runs in the caller's context after an accepted unlock
 * command, on_lock after a lock command while uploads are allowed.
 */
void fw_window_init(void (*on_unlock)(void), void (*on_lock)(void));
bool fw_window_owns(uint8_t reg);
void fw_window_write(uint8_t reg, uint8_t byte);
uint8_t fw_window_read(uint8_t reg);
/* Commit the command or completed data block at STOP. */
void fw_window_stop(void);
/* Discard any pending command and data block on a bus error. */
void fw_window_abort(void);
/* While unlock is not allowed, the unlock command has no effect, so
 * erase and program commands are ignored. Reads of the data registers
 * return 0xff, so the read-back check of mcu-util reports a failure.
 */
void fw_window_allow_unlock(bool allow);
/* True from an accepted unlock command to the next lock command. */
bool fw_window_unlocked(void);
/* Changes on every erase, program and unlock. */
uint32_t fw_window_generation(void);

#endif
