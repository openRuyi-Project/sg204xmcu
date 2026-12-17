/* SPDX-License-Identifier: Apache-2.0 */
#ifndef TARGET_H
#define TARGET_H

#include <stdint.h>

#include "identify.h"

/*
 * SMBus transfers as the host sends them, replayed into the register
 * code in the order that src/host.c calls it. A read transfers one
 * byte more than the host takes, because the I2C2 target loads the
 * next byte before the host NACKs.
 */
int target_write(uint8_t reg, const uint8_t *data, unsigned int len);
int target_read(uint8_t reg, uint8_t *data, unsigned int len);
int target_write_byte(uint8_t reg, uint8_t value);
int target_read_byte(uint8_t reg);
/* A write that ends with a bus error instead of STOP. */
void target_write_aborted(uint8_t reg, const uint8_t *data, unsigned int len);

/* Stand-ins for the firmware modules that the register code calls. */
struct target_model {
	int power_on;
	int power_off_calls;
	int repower_pending;
	int repower_calls;
	int repower_error;
	int reset_calls;
	int reboots;
	uint16_t rail[16];
	int soc, board;
	int temperature_error;
};
extern struct target_model model;

/* Start the register code with fresh state. */
void target_init(void);
void target_set_board(enum sg2042_board board, uint8_t revision);
/* Simulate the sensor thread for one ADC period. */
void target_sample(void);

#endif
