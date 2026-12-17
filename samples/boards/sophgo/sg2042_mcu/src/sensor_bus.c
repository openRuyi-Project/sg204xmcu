/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/pinctrl.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include <gd32e50x_i2c.h>
#include <gd32e50x_rcu.h>

#include "sensor_bus.h"

#define BUS_NODE DT_COMPAT_GET_ANY_STATUS_OKAY(sophgo_sg2042_mcu_sensor_i2c)
#define BASE DT_REG_ADDR(BUS_NODE)
/* A register read takes about 0.4 ms at 100 kHz. */
#define TRANSFER_TIMEOUT_US 5000
#define HALF_PERIOD_US 5
#define STAT0_ERRORS (I2C_STAT0_BERR | I2C_STAT0_LOSTARB | I2C_STAT0_AERR | I2C_STAT0_OUERR)

BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(sophgo_sg2042_mcu_sensor_i2c) == 1);
BUILD_ASSERT(BASE == I2C1);
PINCTRL_DT_DEFINE(BUS_NODE);

static const struct gpio_dt_spec scl = GPIO_DT_SPEC_GET(BUS_NODE, scl_gpios);
static const struct gpio_dt_spec sda = GPIO_DT_SPEC_GET(BUS_NODE, sda_gpios);
static struct sensor_bus_stats stats;
K_MUTEX_DEFINE(bus_lock);

static void controller_init(void)
{
	rcu_periph_clock_enable(RCU_I2C1);
	rcu_periph_reset_enable(RCU_I2C1RST);
	rcu_periph_reset_disable(RCU_I2C1RST);
	i2c_clock_config(BASE, DT_PROP(BUS_NODE, clock_frequency), I2C_DTCY_2);
	I2C_CTL0(BASE) = I2C_CTL0_I2CEN;
}

/* Clock out a target that holds SDA low, then send STOP. */
static void bus_clear(void)
{
	I2C_CTL0(BASE) = 0;
	gpio_pin_configure_dt(&sda, GPIO_INPUT);
	gpio_pin_configure_dt(&scl, GPIO_OUTPUT_HIGH);
	k_busy_wait(HALF_PERIOD_US);
	for (int i = 0; i < 9 && gpio_pin_get_dt(&sda) == 0; i++) {
		gpio_pin_set_dt(&scl, 0);
		k_busy_wait(HALF_PERIOD_US);
		gpio_pin_set_dt(&scl, 1);
		k_busy_wait(HALF_PERIOD_US);
	}
	gpio_pin_set_dt(&scl, 0);
	gpio_pin_configure_dt(&sda, GPIO_OUTPUT_LOW);
	k_busy_wait(HALF_PERIOD_US);
	gpio_pin_set_dt(&scl, 1);
	k_busy_wait(HALF_PERIOD_US);
	gpio_pin_set_dt(&sda, 1);
	k_busy_wait(HALF_PERIOD_US);
	(void)pinctrl_apply_state(PINCTRL_DT_DEV_CONFIG_GET(BUS_NODE), PINCTRL_STATE_DEFAULT);
	controller_init();
	stats.recoveries++;
}

/* Wait until all bits of mask are set in STAT0. Returns -EIO on a
 * NACK or bus error and -ETIMEDOUT at the deadline.
 */
static int wait_stat0(uint32_t mask, uint32_t start)
{
	for (;;) {
		uint32_t stat = I2C_STAT0(BASE);

		if (stat & STAT0_ERRORS) {
			return -EIO;
		}
		if ((stat & mask) == mask) {
			return 0;
		}
		if (k_cyc_to_us_floor32(k_cycle_get_32() - start) > TRANSFER_TIMEOUT_US) {
			return -ETIMEDOUT;
		}
	}
}

static int start(uint8_t addr_rw, uint32_t t0)
{
	int err;

	I2C_CTL0(BASE) |= I2C_CTL0_START;
	err = wait_stat0(I2C_STAT0_SBSEND, t0);
	if (!err) {
		I2C_DATA(BASE) = addr_rw;
		err = wait_stat0(I2C_STAT0_ADDSEND, t0);
	}
	return err;
}

static int finish(int err, uint32_t t0)
{
	if (!err) {
		/* STOP clears itself when it has been sent. */
		while (I2C_CTL0(BASE) & I2C_CTL0_STOP) {
			if (k_cyc_to_us_floor32(k_cycle_get_32() - t0) > TRANSFER_TIMEOUT_US) {
				err = -ETIMEDOUT;
				break;
			}
		}
	}
	if (err) {
		stats.errors++;
		bus_clear();
	}
	return err;
}

static int idle(uint32_t t0)
{
	while (I2C_STAT1(BASE) & I2C_STAT1_I2CBSY) {
		if (k_cyc_to_us_floor32(k_cycle_get_32() - t0) > TRANSFER_TIMEOUT_US) {
			return -EBUSY;
		}
	}
	return 0;
}

int sensor_bus_read(uint8_t addr, uint8_t reg, uint8_t *value)
{
	uint32_t t0 = k_cycle_get_32();
	unsigned int key;
	int err;

	k_mutex_lock(&bus_lock, K_FOREVER);
	err = idle(t0);
	if (!err) {
		I2C_CTL0(BASE) |= I2C_CTL0_ACKEN;
		err = start(addr << 1, t0);
	}
	if (!err) {
		(void)I2C_STAT1(BASE);
		I2C_DATA(BASE) = reg;
		err = wait_stat0(I2C_STAT0_BTC, t0);
	}
	if (!err) {
		/* Single-byte read: NACK and STOP must be set right after the
		 * address phase, before the byte is clocked in.
		 */
		I2C_CTL0(BASE) &= ~I2C_CTL0_ACKEN;
		err = start((addr << 1) | 1, t0);
	}
	if (!err) {
		key = irq_lock();
		(void)I2C_STAT1(BASE);
		I2C_CTL0(BASE) |= I2C_CTL0_STOP;
		irq_unlock(key);
		err = wait_stat0(I2C_STAT0_RBNE, t0);
	}
	if (!err) {
		*value = (uint8_t)I2C_DATA(BASE);
	} else {
		I2C_CTL0(BASE) |= I2C_CTL0_STOP;
	}
	err = finish(err, t0);
	k_mutex_unlock(&bus_lock);
	return err;
}

int sensor_bus_write(uint8_t addr, uint8_t reg, uint8_t value)
{
	uint32_t t0 = k_cycle_get_32();
	int err;

	k_mutex_lock(&bus_lock, K_FOREVER);
	err = idle(t0);
	if (!err) {
		err = start(addr << 1, t0);
	}
	if (!err) {
		(void)I2C_STAT1(BASE);
		I2C_DATA(BASE) = reg;
		err = wait_stat0(I2C_STAT0_TBE, t0);
	}
	if (!err) {
		I2C_DATA(BASE) = value;
		err = wait_stat0(I2C_STAT0_BTC, t0);
	}
	I2C_CTL0(BASE) |= I2C_CTL0_STOP;
	err = finish(err, t0);
	k_mutex_unlock(&bus_lock);
	return err;
}

int sensor_bus_init(void)
{
	if (!gpio_is_ready_dt(&scl) || !gpio_is_ready_dt(&sda)) {
		return -ENODEV;
	}
	k_mutex_lock(&bus_lock, K_FOREVER);
	bus_clear();
	stats.recoveries = 0;
	k_mutex_unlock(&bus_lock);
	return 0;
}

void sensor_bus_get_stats(struct sensor_bus_stats *out)
{
	k_mutex_lock(&bus_lock, K_FOREVER);
	*out = stats;
	k_mutex_unlock(&bus_lock);
}
