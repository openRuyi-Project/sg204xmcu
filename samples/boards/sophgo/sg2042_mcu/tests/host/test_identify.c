/* SPDX-License-Identifier: Apache-2.0 */
/* Host tests for the PCB identification and its retries at startup. */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/sys/util.h>

#include "identify.h"
#include "sensors.h"

int64_t shim_uptime_ms;
static int failures;

#define CHECK(cond) do { \
	if (!(cond)) { \
		fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
		failures++; \
	} \
} while (0)

/* PA3 model: every ADC configuration starts a new attempt. bad_attempts
 * attempts read bad_value or fail with bad_error, later ones read good.
 */
static struct {
	unsigned int bad_attempts;
	uint16_t bad_value, good, jitter;
	int single_glitch;
	int bad_error, init_error;
	unsigned int inits, samples, failed_calls;
	int64_t failed_at;
} adc;

int sg2042_sensors_init(void)
{
	adc.inits++;
	return adc.inits <= adc.bad_attempts ? adc.init_error : 0;
}

int sg2042_sensors_read_strap(uint16_t *sample)
{
	adc.samples++;
	if (adc.inits <= adc.bad_attempts) {
		if (adc.bad_error) {
			return adc.bad_error;
		}
		*sample = adc.single_glitch && adc.samples > 1 ? adc.good : adc.bad_value;
	} else {
		*sample = adc.samples % 2 ? adc.good - adc.jitter : adc.good + adc.jitter;
	}
	return 0;
}

static void failed(const struct sg2042_identity *id)
{
	adc.failed_calls++;
	adc.failed_at = shim_uptime_ms;
	CHECK(id->attempts == IDENTIFY_FAST_ATTEMPTS && id->error != 0);
}

static void start(unsigned int bad_attempts, uint16_t bad_value, uint16_t good)
{
	memset(&adc, 0, sizeof(adc));
	adc.bad_attempts = bad_attempts;
	adc.bad_value = bad_value;
	adc.good = good;
	shim_uptime_ms = 0;
}

static void test_decode(void)
{
	/* Test every 12-bit ADC value, including the EVB/Pioneer boundary. */
	static const uint16_t lower[] = {
		0, 50, 201, 364, 502, 645, 789, 921, 1066, 1220,
		1414, 1586, 1829, 2053, 2284, 2464, 2608, 2781, 2923, 3088, 3343,
	};

	for (uint16_t raw = 0; raw < 4096; ++raw) {
		struct sg2042_identity id = { 0 };
		int err = sg2042_decode_strap(raw, &id);
		unsigned int code = 0;

		if (raw >= 3343) {
			CHECK(err == -ENODEV);
			continue;
		}
		while (code + 1U < ARRAY_SIZE(lower) && raw >= lower[code + 1U]) {
			code++;
		}
		CHECK(err == 0);
		CHECK(id.board == (raw < 1220 ? SG2042_EVB : SG2042_PIONEER));
		CHECK(id.revision == (code < 9 ? code : code - 9));
	}
}

static void test_first_attempt(void)
{
	struct sg2042_identity id;

	start(0, 0, 1500);
	sg2042_identify(&id, failed);
	CHECK(id.error == 0 && id.board == SG2042_PIONEER && id.revision == 1);
	CHECK(id.attempts == 1);
	CHECK(adc.inits == 1 && adc.samples == IDENTIFY_SAMPLES);
	CHECK(adc.failed_calls == 0 && shim_uptime_ms == 0);
}

static void test_transient(void)
{
	struct sg2042_identity id;

	/* Out-of-range reads, as reported by "identification failed (-19)". */
	start(3, 4095, 1500);
	sg2042_identify(&id, failed);
	CHECK(id.error == 0 && id.revision == 1 && id.attempts == 4);
	CHECK(adc.inits == 4 && adc.failed_calls == 0);
	CHECK(shim_uptime_ms == 3 * IDENTIFY_FAST_RETRY_MS);

	start(IDENTIFY_FAST_ATTEMPTS - 1, 4095, 1300);
	sg2042_identify(&id, failed);
	CHECK(id.error == 0 && id.revision == 0 && id.attempts == IDENTIFY_FAST_ATTEMPTS);
	CHECK(adc.failed_calls == 0);

	/* ADC errors are retried as well. */
	start(2, 0, 3000);
	adc.init_error = -ETIMEDOUT;
	sg2042_identify(&id, failed);
	CHECK(id.error == 0 && id.revision == 9 && id.attempts == 3);
	CHECK(adc.samples == IDENTIFY_SAMPLES);

	start(2, 0, 3000);
	adc.bad_error = -ETIMEDOUT;
	sg2042_identify(&id, failed);
	CHECK(id.error == 0 && id.revision == 9 && id.attempts == 3);
}

static void test_average(void)
{
	struct sg2042_identity id;

	start(1, 4095, 432);
	adc.single_glitch = 1;
	sg2042_identify(&id, failed);
	CHECK(id.attempts == 2 && id.board == SG2042_EVB && id.revision == 3);
	start(1, 1219, 1220);
	adc.single_glitch = 1;
	sg2042_identify(&id, failed);
	CHECK(id.attempts == 2 && id.board == SG2042_PIONEER && id.revision == 0);
	/* Decode the average of all samples. */
	start(0, 0, 1414);
	adc.jitter = 10;
	sg2042_identify(&id, failed);
	CHECK(id.error == 0 && id.raw == 1414 && id.revision == 1);
}

static void test_persistent(void)
{
	struct sg2042_identity id;
	unsigned int bad = IDENTIFY_FAST_ATTEMPTS + 5;

	/* The host is not powered while the reads fail. failed() runs once
	 * after the fast retries, then the slow retries continue.
	 */
	start(bad, 3343, 2500);
	sg2042_identify(&id, failed);
	CHECK(adc.failed_calls == 1);
	CHECK(adc.failed_at == (IDENTIFY_FAST_ATTEMPTS - 1) * IDENTIFY_FAST_RETRY_MS);
	CHECK(id.error == 0 && id.revision == 6 && id.attempts == bad + 1);
	CHECK(shim_uptime_ms == (IDENTIFY_FAST_ATTEMPTS - 1) * IDENTIFY_FAST_RETRY_MS +
				(bad + 1 - IDENTIFY_FAST_ATTEMPTS) * IDENTIFY_SLOW_RETRY_MS);
}

int main(void)
{
	test_decode();
	test_first_attempt();
	test_transient();
	test_average();
	test_persistent();
	if (failures) {
		fprintf(stderr, "test_identify: %d failures\n", failures);
		return 1;
	}
	printf("test_identify: pass\n");
	return 0;
}
