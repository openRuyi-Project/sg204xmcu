/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SG2042_HOST_REGS_H
#define SG2042_HOST_REGS_H

#include <stdint.h>

#include "identify.h"

void sg2042_regs_init(const struct sg2042_identity *id, uint8_t version);
void sg2042_regs_begin_write(void);
void sg2042_regs_begin_read(void);
void sg2042_regs_receive(uint8_t byte);
uint8_t sg2042_regs_transmit(void);
void sg2042_regs_stop(void);
void sg2042_regs_abort(void);
int sg2042_regs_temperature(int *soc, int *board);
/* Averaged ADC counts of all 16 channels, as in registers 0x29 to 0x58. */
void sg2042_regs_rails(uint16_t rail[16]);

#endif
