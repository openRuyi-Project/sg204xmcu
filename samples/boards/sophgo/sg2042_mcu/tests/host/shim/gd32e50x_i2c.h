/* SPDX-FileCopyrightText: Copyright The Zephyr Project Contributors
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef SHIM_GD32E50X_I2C_H
#define SHIM_GD32E50X_I2C_H

/* Tests supply the hardware status snapshot for each interrupt. */
static uint32_t evb_ctl, evb_int, evb_stat, evb_state, evb_data, evb_addr, evb_aux;
#define I2C0 0
#define I2C_CTL0(base) evb_ctl
#define I2C_CTL1(base) evb_int
#define I2C_SADDR0(base) evb_addr
#define I2C_SADDR1(base) evb_aux
#define I2C_STAT0(base) evb_stat
#define I2C_STAT1(base) evb_state
#define I2C_DATA(base) evb_data
#define I2C_CTL0_I2CEN (1U << 0)
#define I2C_CTL0_ACKEN (1U << 10)
#define I2C_CTL1_ERRIE (1U << 8)
#define I2C_CTL1_EVIE (1U << 9)
#define I2C_CTL1_BUFIE (1U << 10)
#define I2C_SADDR1_DUADEN (1U << 0)
#define I2C_STAT0_ADDSEND (1U << 1)
#define I2C_STAT0_BTC (1U << 2)
#define I2C_STAT0_STPDET (1U << 4)
#define I2C_STAT0_RBNE (1U << 6)
#define I2C_STAT0_TBE (1U << 7)
#define I2C_STAT0_BERR (1U << 8)
#define I2C_STAT0_LOSTARB (1U << 9)
#define I2C_STAT0_AERR (1U << 10)
#define I2C_STAT0_OUERR (1U << 11)
#define I2C_STAT0_PECERR (1U << 12)
#define I2C_STAT0_SMBTO (1U << 14)
#define I2C_STAT0_SMBALT (1U << 15)
#define I2C_STAT1_I2CBSY (1U << 1)
#define I2C_STAT1_TR (1U << 2)
#define I2C_STAT1_DUMODF (1U << 7)
#define i2c_clock_config(...) ((void)0)

static uint32_t ctl, stat, clear, rx, tx, timing, addr0, addr1;
#define I2C2 2
#define I2C2_EV_IRQn 0
#define I2C2_ER_IRQn 1
#define I2C2_STAT(base) stat
#define I2C2_STATC(base) clear
#define I2C2_RDATA(base) rx
#define I2C2_TDATA(base) tx
#define I2C2_CTL0(base) ctl
#define I2C2_TIMING(base) timing
#define I2C2_SADDR0(base) addr0
#define I2C2_SADDR1(base) addr1
#define I2C2_STAT_TBE (1U << 0)
#define I2C2_STAT_TI (1U << 1)
#define I2C2_STAT_RBNE (1U << 2)
#define I2C2_STAT_ADDSEND (1U << 3)
#define I2C2_STAT_NACK (1U << 4)
#define I2C2_STAT_STPDET (1U << 5)
#define I2C2_STAT_BERR (1U << 8)
#define I2C2_STAT_LOSTARB (1U << 9)
#define I2C2_STAT_OUERR (1U << 10)
#define I2C2_STAT_PECERR (1U << 11)
#define I2C2_STAT_TIMEOUT (1U << 12)
#define I2C2_STAT_I2CBSY (1U << 15)
#define I2C2_STAT_TR (1U << 16)
#define I2C2_STATC_NACKC I2C2_STAT_NACK
#define I2C2_STATC_STPDETC I2C2_STAT_STPDET
#define I2C2_STATC_ADDSENDC I2C2_STAT_ADDSEND
#define I2C2_CTL0_I2CEN (1U << 0)
#define I2C2_CTL0_TIE (1U << 1)
#define I2C2_CTL0_RBNEIE (1U << 2)
#define I2C2_CTL0_ADDMIE (1U << 3)
#define I2C2_CTL0_NACKIE (1U << 4)
#define I2C2_CTL0_STPDETIE (1U << 5)
#define I2C2_CTL0_ERRIE (1U << 7)
#define I2C2_SADDR0_ADDRESSEN (1U << 15)
#define I2C2_TIMING_SCLDELY 20
#define I2C2_TIMING_SCLH 8
#define I2C2_TIMING_SCLL 0
#define FIELD_PREP(shift, value) ((value) << (shift))

#endif
