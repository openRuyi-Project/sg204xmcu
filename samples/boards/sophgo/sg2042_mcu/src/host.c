/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/devicetree.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#include <gd32e50x_gpio.h>
#include <gd32e50x_i2c.h>
#include <gd32e50x_rcu.h>

#include "host.h"
#include "host_regs.h"

#define EVB_NODE DT_NODELABEL(i2c0)
#define PIONEER_NODE DT_NODELABEL(i2c2)
#define SLT_ADDR 0x68
#define SLT_SIZE 64U
#define HOST_ADDR 0x17
#define EVB_ERRORS (I2C_STAT0_BERR | I2C_STAT0_LOSTARB | I2C_STAT0_OUERR | \
		    I2C_STAT0_SMBTO | I2C_STAT0_PECERR | I2C_STAT0_SMBALT)
#define PIONEER_ERRORS (I2C2_STAT_BERR | I2C2_STAT_LOSTARB | I2C2_STAT_OUERR | \
		I2C2_STAT_TIMEOUT | I2C2_STAT_PECERR)

BUILD_ASSERT(DT_REG_ADDR(EVB_NODE) == I2C0);
BUILD_ASSERT(DT_REG_ADDR(PIONEER_NODE) == I2C2);

static bool evb;
static unsigned int event_irq, error_irq;
static uint8_t slt[SLT_SIZE];
static uint8_t slt_offset;
static bool slt_selected, slt_index;

uint16_t sg2042_slt_read(uint8_t offset)
{
	unsigned int key = irq_lock();
	uint16_t value = slt[offset % SLT_SIZE] |
			 ((uint16_t)slt[(offset + 1U) % SLT_SIZE] << 8);

	irq_unlock(key);
	return value;
}

/* Poll independently of IRQ traffic. A single host request can span
 * the 256-byte register file, address phases and termination events.
 */
#define SUPERVISE_PERIOD K_MSEC(25)
#define STALL_PERIODS 4U
#define MAX_EMPTY_IRQS 4U
#define MAX_TRANSFER_IRQS 512U

static enum { IDLE, RECEIVING, TRANSMITTING, WAIT_STOP } transfer;
static enum { OFFLINE, LISTENING, RECOVERING } target;
static uint16_t transfer_irqs;
static uint8_t empty_irqs;
static uint8_t stalled;
static bool progressed;
static uint32_t recoveries;
static void supervise(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(supervise_work, supervise);

static void discard_tx(void)
{
	I2C2_CTL0(I2C2) &= ~I2C2_CTL0_TIE;
	/* On I2C2, setting TBE flushes the transmit byte after a NACK or STOP. */
	I2C2_STAT(I2C2) = I2C2_STAT_TBE;
}

/* Stop the peripheral before leaving the ISR. A level interrupt that
 * keeps firing would otherwise starve the power button and recovery work.
 * The supervisor restarts the selected target outside the interrupt.
 */
static void stop_target(void)
{
	irq_disable(event_irq);
	irq_disable(error_irq);
	if (evb) {
		I2C_CTL1(I2C0) = 0U;
		I2C_CTL0(I2C0) = 0U;
	} else {
		I2C2_CTL0(I2C2) = 0U;
	}
	transfer = IDLE;
	sg2042_regs_abort();
}

static int pioneer_transfer(void)
{
	uint32_t flags = I2C2_STAT(I2C2);
	bool advanced = false;

	if ((flags & PIONEER_ERRORS) != 0U) {
		I2C2_STATC(I2C2) = flags & PIONEER_ERRORS;
		return -EIO;
	}
	if ((flags & I2C2_STAT_RBNE) != 0U) {
		/* Consume the last byte before STOP or a repeated START. */
		uint8_t byte = (uint8_t)I2C2_RDATA(I2C2);

		if (transfer == RECEIVING) {
			sg2042_regs_receive(byte);
			advanced = true;
		}
	}
	if ((flags & I2C2_STAT_NACK) != 0U) {
		I2C2_STATC(I2C2) = I2C2_STATC_NACKC;
		discard_tx();
		if (transfer == TRANSMITTING) {
			transfer = WAIT_STOP;
			advanced = true;
		}
	}
	if ((flags & I2C2_STAT_STPDET) != 0U) {
		I2C2_STATC(I2C2) = I2C2_STATC_STPDETC;
		discard_tx();
		if (transfer != IDLE) {
			transfer = IDLE;
			sg2042_regs_stop();
			advanced = true;
			transfer_irqs = 0U;
		}
	}
	if ((flags & I2C2_STAT_ADDSEND) != 0U) {
		if ((flags & I2C2_STAT_TR) != 0U) {
			transfer = TRANSMITTING;
			sg2042_regs_begin_read();
			I2C2_CTL0(I2C2) |= I2C2_CTL0_TIE;
		} else {
			discard_tx();
			transfer = RECEIVING;
			sg2042_regs_begin_write();
		}
		I2C2_STATC(I2C2) = I2C2_STATC_ADDSENDC;
		advanced = true;
	}
	if (transfer == TRANSMITTING && (I2C2_STAT(I2C2) & I2C2_STAT_TI) != 0U) {
		I2C2_TDATA(I2C2) = sg2042_regs_transmit();
		advanced = true;
	}
	return advanced;
}

static uint8_t evb_transmit(void)
{
	if (!slt_selected) {
		return sg2042_regs_transmit();
	}
	return slt[slt_offset++ % SLT_SIZE];
}

static void evb_receive(uint8_t byte)
{
	if (!slt_selected) {
		sg2042_regs_receive(byte);
	} else if (slt_index) {
		slt_index = false;
		slt_offset = byte % SLT_SIZE;
	} else {
		slt[slt_offset++ % SLT_SIZE] = byte;
	}
}

static void evb_stop(void)
{
	if (transfer != IDLE && !slt_selected) {
		sg2042_regs_stop();
	}
	transfer = IDLE;
	transfer_irqs = 0U;
}

/* On I2C0 a transmitter can see AERR without a subsequent STOP. Reading
 * STAT1 clears an address match, so drain a preceding write first.
 */
static int evb_transfer(void)
{
	uint32_t flags = I2C_STAT0(I2C0);
	bool advanced = false;

	if ((flags & EVB_ERRORS) != 0U) {
		return -EIO;
	}
	if ((flags & I2C_STAT0_RBNE) != 0U && transfer == RECEIVING) {
		evb_receive(I2C_DATA(I2C0));
		if ((flags & I2C_STAT0_BTC) != 0U &&
		    (I2C_STAT0(I2C0) & I2C_STAT0_RBNE) != 0U) {
			evb_receive(I2C_DATA(I2C0));
		}
		advanced = true;
	}
	if ((flags & I2C_STAT0_AERR) != 0U) {
		I2C_STAT0(I2C0) = ~I2C_STAT0_AERR;
		if (transfer != TRANSMITTING) {
			return -EIO;
		}
		evb_stop();
		advanced = true;
	}
	if ((flags & I2C_STAT0_STPDET) != 0U) {
		I2C_CTL0(I2C0) |= I2C_CTL0_I2CEN;
		if (transfer != IDLE) {
			evb_stop();
			advanced = true;
		}
	}
	if ((flags & I2C_STAT0_ADDSEND) != 0U) {
		uint32_t state = I2C_STAT1(I2C0);
		bool secondary = (state & I2C_STAT1_DUMODF) != 0U;

		if (transfer != IDLE && secondary != slt_selected) {
			sg2042_regs_abort();
		}
		slt_selected = secondary;
		if ((state & I2C_STAT1_TR) != 0U) {
			transfer = TRANSMITTING;
			if (!slt_selected) {
				sg2042_regs_begin_read();
			}
			I2C_DATA(I2C0) = evb_transmit();
		} else {
			transfer = RECEIVING;
			if (slt_selected) {
				slt_index = true;
			} else {
				sg2042_regs_begin_write();
			}
		}
		advanced = true;
	} else if (transfer == TRANSMITTING && (flags & I2C_STAT0_TBE) != 0U) {
		I2C_DATA(I2C0) = evb_transmit();
		advanced = true;
	}
	return advanced;
}

static void target_isr(const void *unused)
{
	int rc;

	ARG_UNUSED(unused);
	if (target != LISTENING) {
		return;
	}
	rc = ++transfer_irqs > MAX_TRANSFER_IRQS ? -EIO :
		(evb ? evb_transfer() : pioneer_transfer());
	if (rc > 0) {
		empty_irqs = 0U;
		progressed = true;
	} else if (rc < 0 || ++empty_irqs >= MAX_EMPTY_IRQS) {
		stop_target();
		target = RECOVERING;
	}
}

static void start_evb(void)
{
	rcu_periph_reset_enable(RCU_I2C0RST);
	rcu_periph_reset_disable(RCU_I2C0RST);
	i2c_clock_config(I2C0, DT_PROP(EVB_NODE, clock_frequency), I2C_DTCY_2);
	I2C_SADDR0(I2C0) = HOST_ADDR << 1;
	I2C_SADDR1(I2C0) = (SLT_ADDR << 1) | I2C_SADDR1_DUADEN;
	I2C_CTL0(I2C0) = I2C_CTL0_I2CEN | I2C_CTL0_ACKEN;
	I2C_CTL1(I2C0) |= I2C_CTL1_BUFIE | I2C_CTL1_EVIE | I2C_CTL1_ERRIE;
}

static void start_pioneer(void)
{
	rcu_periph_reset_enable(RCU_I2C2RST);
	rcu_periph_reset_disable(RCU_I2C2RST);
	/* 100 kHz host bus. Analog filter and target clock stretching on.
	 * The SMBus clock timeout stays off, because the target stretches
	 * SCL while it runs an erase command of the flash registers.
	 */
	I2C2_CTL0(I2C2) = 0;
	I2C2_TIMING(I2C2) = FIELD_PREP(I2C2_TIMING_SCLDELY, 2) |
			    FIELD_PREP(I2C2_TIMING_SCLH, 31) |
			    FIELD_PREP(I2C2_TIMING_SCLL, 37);
	I2C2_SADDR0(I2C2) = I2C2_SADDR0_ADDRESSEN | (HOST_ADDR << 1);
	I2C2_SADDR1(I2C2) = 0;
	I2C2_CTL0(I2C2) = I2C2_CTL0_I2CEN | I2C2_CTL0_RBNEIE | I2C2_CTL0_ADDMIE |
			  I2C2_CTL0_STPDETIE | I2C2_CTL0_NACKIE | I2C2_CTL0_ERRIE;
}

static void start_target(void)
{
	transfer = IDLE;
	transfer_irqs = 0U;
	empty_irqs = 0U;
	stalled = 0U;
	progressed = false;
	if (evb) {
		start_evb();
	} else {
		start_pioneer();
	}
	target = LISTENING;
	irq_enable(event_irq);
	irq_enable(error_irq);
}

void sg2042_host_set_online(bool online)
{
	unsigned int key = irq_lock();

	if (online && target == OFFLINE) {
		start_target();
	} else if (!online && target != OFFLINE) {
		stop_target();
		target = OFFLINE;
	}
	irq_unlock(key);
}

void sg2042_host_power_off(void)
{
	sg2042_host_set_online(false);
	/* A CPU reset preserves the EVB test results. Power loss clears them. */
	memset(slt, 0, sizeof(slt));
	slt_offset = 0;
	slt_selected = false;
}

static void supervise(struct k_work *work)
{
	unsigned int key = irq_lock();

	ARG_UNUSED(work);
	if (target == LISTENING) {
		bool busy = evb ? (I2C_STAT1(I2C0) & I2C_STAT1_I2CBSY) != 0U :
				  (I2C2_STAT(I2C2) & I2C2_STAT_I2CBSY) != 0U;

		if (progressed || !busy) {
			stalled = 0U;
		} else if (++stalled >= STALL_PERIODS) {
			stop_target();
			target = RECOVERING;
		}
		progressed = false;
	}
	if (target == RECOVERING) {
		start_target();
		recoveries++;
	}
	irq_unlock(key);
	k_work_reschedule(&supervise_work, SUPERVISE_PERIOD);
}

uint32_t sg2042_host_recoveries(void)
{
	return recoveries;
}

static int init_pioneer(void)
{
	/* The GD32E503 I2C2 peripheral differs from I2C0/1. Its target
	 * timing is based on the 8 MHz IRC, independent of the PLL rate.
	 */
	rcu_osci_on(RCU_IRC8M);
	if (rcu_osci_stab_wait(RCU_IRC8M) != SUCCESS) {
		return -ETIMEDOUT;
	}
	rcu_periph_clock_enable(RCU_AF);
	rcu_periph_clock_enable(RCU_GPIOA);
	rcu_periph_clock_enable(RCU_GPIOC);
	rcu_periph_clock_enable(RCU_I2C2);
	rcu_i2c2_clock_config(RCU_I2C2SRCSRC_CKIRC8M);
	gpio_afio_port_config(AFIO_PA8_I2C2_CFG, ENABLE);
	gpio_afio_port_config(AFIO_PC9_I2C2_CFG, ENABLE);
	gpio_init(GPIOA, GPIO_MODE_AF_OD, GPIO_OSPEED_10MHZ, GPIO_PIN_8);
	gpio_init(GPIOC, GPIO_MODE_AF_OD, GPIO_OSPEED_10MHZ, GPIO_PIN_9);

	return 0;
}

int sg2042_host_init(const struct sg2042_identity *id, uint8_t firmware_version)
{
	if (id->board == SG2042_EVB) {
		evb = true;
		event_irq = DT_IRQ_BY_NAME(EVB_NODE, event, irq);
		error_irq = DT_IRQ_BY_NAME(EVB_NODE, error, irq);
		rcu_periph_clock_enable(RCU_AF);
		rcu_periph_clock_enable(RCU_GPIOB);
		rcu_periph_clock_enable(RCU_I2C0);
		gpio_pin_remap_config(GPIO_I2C0_REMAP, DISABLE);
		gpio_init(GPIOB, GPIO_MODE_AF_OD, GPIO_OSPEED_10MHZ, GPIO_PIN_6 | GPIO_PIN_7);
	} else if (id->board == SG2042_PIONEER) {
		int err = init_pioneer();

		if (err != 0) {
			return err;
		}
		evb = false;
		event_irq = DT_IRQ_BY_NAME(PIONEER_NODE, event, irq);
		error_irq = DT_IRQ_BY_NAME(PIONEER_NODE, error, irq);
	} else {
		return -ENODEV;
	}

	sg2042_regs_init(id, firmware_version);
	IRQ_CONNECT(DT_IRQ_BY_NAME(EVB_NODE, event, irq),
		    DT_IRQ_BY_NAME(EVB_NODE, event, priority), target_isr, NULL, 0);
	IRQ_CONNECT(DT_IRQ_BY_NAME(EVB_NODE, error, irq),
		    DT_IRQ_BY_NAME(EVB_NODE, error, priority), target_isr, NULL, 0);
	IRQ_CONNECT(DT_IRQ_BY_NAME(PIONEER_NODE, event, irq),
		    DT_IRQ_BY_NAME(PIONEER_NODE, event, priority), target_isr, NULL, 0);
	IRQ_CONNECT(DT_IRQ_BY_NAME(PIONEER_NODE, error, irq),
		    DT_IRQ_BY_NAME(PIONEER_NODE, error, priority), target_isr, NULL, 0);
	k_work_reschedule(&supervise_work, SUPERVISE_PERIOD);
	return 0;
}
