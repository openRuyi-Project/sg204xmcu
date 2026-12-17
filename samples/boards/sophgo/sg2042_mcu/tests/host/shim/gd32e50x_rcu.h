/* SPDX-FileCopyrightText: Copyright The Zephyr Project Contributors
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef SHIM_GD32E50X_RCU_H
#define SHIM_GD32E50X_RCU_H

#define SUCCESS 1
#define rcu_osci_on(...) ((void)0)
#define rcu_osci_stab_wait(...) SUCCESS
#define rcu_periph_clock_enable(...) ((void)0)
#define rcu_periph_reset_enable(...) ((void)0)
#define rcu_periph_reset_disable(...) ((void)0)
#define rcu_i2c2_clock_config(...) ((void)0)

#endif
