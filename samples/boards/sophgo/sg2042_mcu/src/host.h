/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SG2042_HOST_H
#define SG2042_HOST_H

#include <stdbool.h>
#include <stdint.h>

#include "identify.h"

/* Prepare the SG2042 management target at seven-bit address 0x17. */
int sg2042_host_init(const struct sg2042_identity *id, uint8_t firmware_version);
/* Keep the host interface disabled while the host has no power or is held in reset. */
void sg2042_host_set_online(bool online);
void sg2042_host_power_off(void);
/* Read a little-endian pair from the EVB SLT register file. */
uint16_t sg2042_slt_read(uint8_t offset);
/* Number of target resets after errors or stalled transfers. */
uint32_t sg2042_host_recoveries(void);

#endif
