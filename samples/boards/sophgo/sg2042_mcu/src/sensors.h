/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SG2042_SENSORS_H
#define SG2042_SENSORS_H

#include <stdint.h>

/* Configure the ADC again. Thread context only. */
int sg2042_sensors_init(void);
/* Read the PCB revision strap on PA3. src/identify.c decodes it. */
int sg2042_sensors_read_strap(uint16_t *sample);
/* Thread-only functions. Temperatures are in degrees Celsius, ADC counts are unsigned 12 bit. */
int sg2042_sensors_read_temperature(int *soc, int *board);
int sg2042_sensors_read_rail(unsigned int channel, uint16_t *sample);

#endif
