/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SG2042_SENSOR_BUS_H
#define SG2042_SENSOR_BUS_H

#include <stdint.h>

/*
 * Polled I2C1 master for the temperature monitor. Every transfer ends
 * within a fixed time. After an error the controller is reset and the
 * bus is freed with up to nine SCL pulses and a STOP condition.
 * Thread context only.
 */
int sensor_bus_init(void);
int sensor_bus_read(uint8_t addr, uint8_t reg, uint8_t *value);
int sensor_bus_write(uint8_t addr, uint8_t reg, uint8_t value);

struct sensor_bus_stats {
	uint32_t errors;
	uint32_t recoveries;
};
void sensor_bus_get_stats(struct sensor_bus_stats *stats);

#endif
