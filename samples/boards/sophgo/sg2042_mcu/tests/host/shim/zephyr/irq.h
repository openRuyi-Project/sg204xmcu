/* SPDX-FileCopyrightText: Copyright The Zephyr Project Contributors
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef SHIM_ZEPHYR_IRQ_H
#define SHIM_ZEPHYR_IRQ_H

static unsigned int irqs;
#define IRQ_CONNECT(...) ((void)0)
#define irq_enable(n) (irqs |= 1U << (n))
#define irq_disable(n) (irqs &= ~(1U << (n)))

#endif
