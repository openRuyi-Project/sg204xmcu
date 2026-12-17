/* SPDX-FileCopyrightText: Copyright The Zephyr Project Contributors
 * SPDX-License-Identifier: Apache-2.0
 */
#include <assert.h>
#include <stdio.h>

#define DT_REG_ADDR_i2c0 0
#define DT_REG_ADDR_i2c2 2
#define SHIM_IRQ(node, name) node##_##name
#define DT_IRQ_BY_NAME(node, name, cell) SHIM_IRQ(node, name)
#define i2c2_event 0
#define i2c2_error 1
#define i2c0_event 2
#define i2c0_error 3

#include "../../src/host.c"

static unsigned int stops, aborts, received, sent;

void sg2042_regs_init(const struct sg2042_identity *id, uint8_t version)
{
	assert(id->revision == 1 && version == 9);
}

void sg2042_regs_begin_write(void)
{
	assert(transfer == RECEIVING);
}

void sg2042_regs_begin_read(void)
{
	assert(transfer == TRANSMITTING);
}

void sg2042_regs_receive(uint8_t value)
{
	assert(value == 0x17);
	received++;
}

uint8_t sg2042_regs_transmit(void)
{
	return sent++;
}

void sg2042_regs_stop(void)
{
	stops++;
}

void sg2042_regs_abort(void)
{
	aborts++;
}

int k_work_reschedule(struct k_work_delayable *work, k_timeout_t delay)
{
	assert(work == &supervise_work && delay.ms == 25);
	return 0;
}

static void interrupt(uint32_t flags)
{
	stat = flags;
	target_isr(NULL);
}

static void check_recovery(void)
{
	uint32_t before = sg2042_host_recoveries();

	assert(ctl == 0 && irqs == 0);
	supervise(NULL);
	assert(sg2042_host_recoveries() == before + 1U);
	assert(irqs == 3 && (ctl & I2C2_CTL0_ERRIE) != 0U);
	assert((ctl & I2C2_CTL0_TIE) == 0U && addr0 == 0x802e && timing == 0x201f25);
}

static void evb_interrupt(uint32_t flags, uint32_t state, uint8_t data)
{
	evb_stat = flags;
	evb_state = state;
	evb_data = data;
	target_isr(NULL);
}

static void test_evb(void)
{
	struct sg2042_identity id = { .board = SG2042_EVB, .revision = 1 };
	unsigned int before = stops;

	assert(sg2042_host_init(&id, 9) == 0);
	sg2042_host_set_online(true);
	assert(irqs == 12 && evb_ctl == 0x401 && evb_int == 0x700);
	assert(ctl == 0 && evb_addr == 0x2e && evb_aux == 0xd1);
	sent = 0;
	received = 0;
	evb_interrupt(I2C_STAT0_ADDSEND, 0, 0);
	evb_interrupt(I2C_STAT0_RBNE | I2C_STAT0_ADDSEND, I2C_STAT1_TR, 0x17);
	assert(received == 1 && sent == 1 && evb_data == 0);
	evb_interrupt(I2C_STAT0_TBE, I2C_STAT1_TR, 0);
	assert(sent == 2 && evb_data == 1);
	evb_interrupt(I2C_STAT0_AERR | I2C_STAT0_TBE, 0, 0);
	assert(transfer == IDLE && stops == before + 1U && sent == 2);
	evb_interrupt(I2C_STAT0_STPDET, 0, 0);
	assert(stops == before + 1U);

	/* The secondary address has an independent, wrapping 64-byte window. */
	evb_interrupt(I2C_STAT0_ADDSEND, I2C_STAT1_DUMODF, 0);
	evb_interrupt(I2C_STAT0_RBNE, 0, 63);
	evb_interrupt(I2C_STAT0_RBNE, 0, 0x34);
	evb_interrupt(I2C_STAT0_RBNE | I2C_STAT0_STPDET, 0, 0x12);
	assert(sg2042_slt_read(63) == 0x1234 && received == 1);
	evb_interrupt(I2C_STAT0_ADDSEND, I2C_STAT1_DUMODF, 0);
	evb_interrupt(I2C_STAT0_RBNE, 0, 63);
	evb_interrupt(I2C_STAT0_ADDSEND, I2C_STAT1_DUMODF | I2C_STAT1_TR, 0);
	assert(evb_data == 0x34);
	evb_interrupt(I2C_STAT0_TBE, 0, 0);
	assert(evb_data == 0x12);
	evb_interrupt(I2C_STAT0_AERR, 0, 0);
	assert(stops == before + 1U && sent == 2);
	evb_interrupt(I2C_STAT0_ADDSEND, 0, 0);
	evb_interrupt(I2C_STAT0_RBNE | I2C_STAT0_STPDET, 0, 0x17);
	assert(received == 2 && stops == before + 2U);
	evb_interrupt(I2C_STAT0_BERR | I2C_STAT0_STPDET, 0, 0);
	assert(irqs == 0 && evb_ctl == 0 && stops == before + 2U);
	supervise(NULL);
	assert(irqs == 12 && evb_ctl == 0x401);
	evb_state = I2C_STAT1_I2CBSY;
	for (unsigned int i = 0; i < STALL_PERIODS; i++) {
		supervise(NULL);
	}
	assert(sg2042_host_recoveries() == 6 && irqs == 12);
	sg2042_host_set_online(false);
	sg2042_host_set_online(true);
	assert(sg2042_slt_read(63) == 0x1234);
	sg2042_host_power_off();
	assert(irqs == 0 && evb_ctl == 0 && sg2042_slt_read(63) == 0);
}

int main(void)
{
	struct sg2042_identity id = { .revision = 1 };

	assert(sg2042_host_init(&id, 9) == -ENODEV);
	id.board = SG2042_PIONEER;
	assert(sg2042_host_init(&id, 9) == 0);
	assert(irqs == 0);
	sg2042_host_set_online(true);
	assert(irqs == 3);
	rx = 0x17;
	/* A repeated START must not discard the last index byte. */
	interrupt(I2C2_STAT_ADDSEND);
	interrupt(I2C2_STAT_RBNE | I2C2_STAT_ADDSEND | I2C2_STAT_TR | I2C2_STAT_TI);
	assert(received == 1 && sent == 1);
	interrupt(I2C2_STAT_NACK | I2C2_STAT_TI);
	interrupt(I2C2_STAT_STPDET);
	assert(sent == 1 && stops == 1 && aborts == 0);

	/* A burst of complete transfers does not consume the next request's budget. */
	for (int i = 0; i < 1000; ++i) {
		interrupt(I2C2_STAT_ADDSEND);
		interrupt(I2C2_STAT_RBNE | I2C2_STAT_STPDET);
	}
	assert(stops == 1001 && received == 1001);
	interrupt(I2C2_STAT_ADDSEND);
	interrupt(I2C2_STAT_BERR | I2C2_STAT_RBNE | I2C2_STAT_STPDET);
	assert(aborts == 1 && received == 1001 && stops == 1001);
	check_recovery();

	/* No byte is ready and neither IRQ can be allowed to starve the worker. */
	for (unsigned int i = 0; i < MAX_EMPTY_IRQS; ++i) {
		interrupt(I2C2_STAT_I2CBSY);
	}
	check_recovery();
	for (unsigned int i = 0; i <= MAX_TRANSFER_IRQS; ++i) {
		interrupt(I2C2_STAT_ADDSEND);
	}
	check_recovery();

	/* A legitimate long transfer continues to make progress. */
	interrupt(I2C2_STAT_ADDSEND);
	for (int i = 0; i < 128; ++i) {
		interrupt(I2C2_STAT_I2CBSY | I2C2_STAT_RBNE);
		supervise(NULL);
		assert(irqs == 3);
	}
	stat = I2C2_STAT_I2CBSY;
	for (unsigned int i = 1; i < STALL_PERIODS; ++i) {
		supervise(NULL);
		assert(irqs == 3);
	}
	supervise(NULL);
	assert(sg2042_host_recoveries() == 4 && aborts == 4);
	/* A pending recovery cannot re-enable an unpowered host. */
	interrupt(I2C2_STAT_OUERR);
	sg2042_host_set_online(false);
	supervise(NULL);
	assert(irqs == 0 && ctl == 0 && sg2042_host_recoveries() == 4);
	sg2042_host_set_online(true);
	assert(irqs == 3 && (ctl & I2C2_CTL0_I2CEN) != 0U);
	interrupt(I2C2_STAT_ADDSEND);
	sg2042_host_set_online(false);
	assert(irqs == 0 && ctl == 0 && transfer == IDLE);
	test_evb();
	puts("test_host: pass");
	return 0;
}
