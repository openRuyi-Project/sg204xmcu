/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SHIM_ZEPHYR_ATOMIC_H
#define SHIM_ZEPHYR_ATOMIC_H

typedef long atomic_t;
typedef long atomic_val_t;
#define ATOMIC_INIT(v) (v)
static inline atomic_val_t atomic_get(const atomic_t *a) { return *a; }
static inline atomic_val_t atomic_set(atomic_t *a, atomic_val_t v)
{
	atomic_val_t old = *a;

	*a = v;
	return old;
}

#endif
