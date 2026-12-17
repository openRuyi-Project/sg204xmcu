/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/pinctrl.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include <gd32e50x_adc.h>
#include <gd32e50x_rcu.h>

#include "sensors.h"

#define ADC_NODE DT_NODELABEL(adc0)
#define BASE DT_REG_ADDR(ADC_NODE)
#define PCB_CHANNEL 3
#define CALIBRATION_TIMEOUT_US 10000
#define CONVERSION_TIMEOUT_US 1000

BUILD_ASSERT(DT_NODE_HAS_COMPAT(ADC_NODE, sophgo_sg2042_mcu_monitor_adc));
BUILD_ASSERT(BASE == ADC0);
PINCTRL_DT_DEFINE(ADC_NODE);
K_MUTEX_DEFINE(adc_lock);
static bool ready;

static int wait_clear(volatile uint32_t *reg, uint32_t mask, unsigned int us)
{
	while ((*reg & mask) != 0) {
		if (us-- == 0) {
			return -ETIMEDOUT;
		}
		k_busy_wait(1);
	}
	return 0;
}

static int configure_adc(void)
{
	rcu_periph_clock_enable(RCU_ADC0);
	rcu_adc_clock_config(RCU_CKADC_CKAPB2_DIV8);
	rcu_periph_reset_enable(RCU_ADC0RST);
	rcu_periph_reset_disable(RCU_ADC0RST);

	/* Free-running calibration is done with ADCON set. Reset register
	 * values select one right-aligned 12-bit regular conversion.
	 */
	ADC_CTL1(BASE) = ADC_CTL1_ADCON;
	k_busy_wait(15);
	ADC_CTL1(BASE) |= ADC_CTL1_RSTCLB;
	int err = wait_clear(&ADC_CTL1(BASE), ADC_CTL1_RSTCLB, CALIBRATION_TIMEOUT_US);

	if (!err) {
		ADC_CTL1(BASE) |= ADC_CTL1_CLB;
		err = wait_clear(&ADC_CTL1(BASE), ADC_CTL1_CLB, CALIBRATION_TIMEOUT_US);

	}
	if (err) {
		ADC_CTL1(BASE) = 0;
		return err;
	}

	/* Set the trigger with ADCON clear, before the first conversion. */
	ADC_CTL1(BASE) = 0;
	for (unsigned int ch = 0; ch < 16; ++ch) {
		if (ch < 10) {
			ADC_SAMPT1(BASE) |= ADC_SAMPLETIME_55POINT5 << (3 * ch);
		} else {
			ADC_SAMPT0(BASE) |= ADC_SAMPLETIME_55POINT5 << (3 * (ch - 10));
		}
	}
	ADC_CTL1(BASE) = ADC_CTL1_ETERC | ADC0_1_2_EXTTRIG_REGULAR_NONE;
	ADC_CTL1(BASE) |= ADC_CTL1_ADCON;
	k_busy_wait(15);
	ready = true;
	return 0;
}

int sg2042_sensors_init(void)
{
	int err = pinctrl_apply_state(PINCTRL_DT_DEV_CONFIG_GET(ADC_NODE), PINCTRL_STATE_DEFAULT);

	if (err) {
		return err;
	}
	k_mutex_lock(&adc_lock, K_FOREVER);
	ready = false;
	err = configure_adc();
	k_mutex_unlock(&adc_lock);
	return err;
}

static int sample_adc(unsigned int channel, uint16_t *sample)
{
	int err;

	k_mutex_lock(&adc_lock, K_FOREVER);
	err = ready ? 0 : configure_adc();
	if (!err) {
		ADC_RSQ2(BASE) = channel;
		ADC_STAT(BASE) = 0;
		ADC_CTL1(BASE) |= ADC_CTL1_SWRCST;
		err = wait_clear(&ADC_CTL1(BASE), ADC_CTL1_SWRCST, CONVERSION_TIMEOUT_US);
		unsigned int us = CONVERSION_TIMEOUT_US;

		while (!err && !(ADC_STAT(BASE) & ADC_STAT_EOC)) {
			if (us-- == 0) {
				err = -ETIMEDOUT;
				break;
			}
			k_busy_wait(1);
		}
		if (err) {
			ready = false;
			ADC_CTL1(BASE) = 0;
		} else {
			*sample = ADC_RDATA(BASE) & ADC_RDATA_RDATA;
		}
	}
	k_mutex_unlock(&adc_lock);
	return err;
}

int sg2042_sensors_read_strap(uint16_t *sample)
{
	return sample_adc(PCB_CHANNEL, sample);
}

int sg2042_sensors_read_rail(unsigned int channel, uint16_t *sample)
{
	if (channel >= 16 || channel == PCB_CHANNEL) {
		return -EINVAL;
	}
	return sample_adc(channel, sample);
}
