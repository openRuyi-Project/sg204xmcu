/* SPDX-License-Identifier: Apache-2.0 */
/* PCB identification at startup. It has no hardware dependencies, so
 * the host tests use the same code.
 */
#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#include "identify.h"
#include "sensors.h"

#define FIRST_PIONEER_ADC 1220U
#define INVALID_ADC 3343U

int sg2042_decode_strap(uint16_t raw, struct sg2042_identity *id)
{
	/* The first nine PA3 codes belong to EVB v1. Pioneer numbering
	 * starts at zero again at the next resistor value.
	 */
	static const uint16_t upper[] = {
		50, 201, 364, 502, 645, 789, 921, 1066, FIRST_PIONEER_ADC, 1414,
		1586, 1829, 2053, 2284, 2464, 2608, 2781, 2923, 3088, INVALID_ADC,
	};
	const unsigned int first_pioneer = 9U;

	for (unsigned int i = 0; i < ARRAY_SIZE(upper); ++i) {
		if (raw < upper[i]) {
			id->board = i < first_pioneer ? SG2042_EVB : SG2042_PIONEER;
			id->revision = i < first_pioneer ? i : i - first_pioneer;
			return 0;
		}
	}
	return -ENODEV;
}

static int attempt(struct sg2042_identity *id)
{
	uint32_t total = 0;
	bool pioneer = false;
	int err = sg2042_sensors_init();

	for (unsigned int i = 0; !err && i < IDENTIFY_SAMPLES; i++) {
		uint16_t sample;

		err = sg2042_sensors_read_strap(&sample);
		if (err != 0) {
			return err;
		}
		/* A single outlier must not select another board's outputs. */
		id->raw = sample;
		if (sample >= INVALID_ADC ||
		    (i != 0U && pioneer != (sample >= FIRST_PIONEER_ADC))) {
			return -ENODEV;
		}
		pioneer = sample >= FIRST_PIONEER_ADC;
		total += sample;
	}
	if (err) {
		return err;
	}
	id->raw = (uint16_t)(total / IDENTIFY_SAMPLES);
	return sg2042_decode_strap(id->raw, id);
}

void sg2042_identify(struct sg2042_identity *id,
		      void (*failed)(const struct sg2042_identity *id))
{
	id->attempts = 0;
	for (;;) {
		id->attempts++;
		id->error = attempt(id);
		if (!id->error) {
			return;
		}
		if (id->attempts < IDENTIFY_FAST_ATTEMPTS) {
			k_msleep(IDENTIFY_FAST_RETRY_MS);
			continue;
		}
		if (id->attempts == IDENTIFY_FAST_ATTEMPTS) {
			failed(id);
		}
		k_msleep(IDENTIFY_SLOW_RETRY_MS);
	}
}
