/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SG2042_IDENTIFY_H
#define SG2042_IDENTIFY_H

#include <stdint.h>

/* Fast retries at startup, then the slow retry period. */
#define IDENTIFY_FAST_ATTEMPTS 20
#define IDENTIFY_FAST_RETRY_MS 100
#define IDENTIFY_SLOW_RETRY_MS 1000
/* PA3 samples averaged in one attempt. */
#define IDENTIFY_SAMPLES 4

/* Values exposed in management register 0x00. */
enum sg2042_board {
	SG2042_EVB = 0x80,
	SG2042_PIONEER = 0x90,
};

struct sg2042_identity {
	enum sg2042_board board;
	uint8_t revision;
	uint16_t raw;		/* Average PA3 ADC value of the last attempt */
	int error;		/* Result of the last attempt */
	unsigned int attempts;
};

/* Decode the board and the revision within that board's strap range. */
int sg2042_decode_strap(uint16_t raw, struct sg2042_identity *id);

/*
 * Read the PCB revision from PA3. Each attempt configures the ADC
 * again. The function retries every IDENTIFY_FAST_RETRY_MS. If
 * IDENTIFY_FAST_ATTEMPTS attempts fail, it calls failed() once and then
 * retries every IDENTIFY_SLOW_RETRY_MS. It returns only after an
 * attempt succeeds. Thread context only.
 */
void sg2042_identify(struct sg2042_identity *id,
		      void (*failed)(const struct sg2042_identity *id));

#endif
