/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SG2042_POWER_H
#define SG2042_POWER_H

#include <stdbool.h>
#include <stdint.h>

#include "identify.h"

enum sg2042_start_mode {
	SG2042_START_AUTO,
	SG2042_START_MANUAL,
	SG2042_START_WHEN_COOL,
};

int sg2042_power_init(enum sg2042_board board, enum sg2042_start_mode mode);

/* Power control calls may sleep. Call them from thread context. */
int sg2042_power_on(void);
int sg2042_power_off(void);
/* Request one automatic start after a successful shutdown. */
int sg2042_power_wait_for_cooling(void);
bool sg2042_power_restart_pending(void);
int sg2042_power_reset(void);
int sg2042_power_cycle(void);
/* Finish a previously requested power cycle after the thermal policy allows it. */
int sg2042_power_repower(void);
int sg2042_power_soft_off(void);
int sg2042_power_soft_reset(void);

/* Nonblocking snapshots for the I2C target. Uptime is measured in seconds. */
bool sg2042_power_is_on(void);
uint32_t sg2042_power_uptime(void);
uint32_t sg2042_power_reset_count(void);

#endif
