/* SPDX-License-Identifier: Apache-2.0 */
/* Minimal single-threaded stand-ins for the Zephyr APIs used by the
 * register and update code. Work items run when the test calls
 * shim_run_work().
 */
#ifndef SHIM_ZEPHYR_KERNEL_H
#define SHIM_ZEPHYR_KERNEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#define BUILD_ASSERT(cond, ...) _Static_assert(cond, #cond)

typedef struct { int64_t ms; } k_timeout_t;
#define K_MSEC(ms) ((k_timeout_t){ (ms) })
#define K_SECONDS(s) ((k_timeout_t){ (s) * 1000 })
#define K_NO_WAIT ((k_timeout_t){ 0 })
#define K_FOREVER ((k_timeout_t){ -1 })
#define K_PRIO_PREEMPT(p) (p)

struct k_work;
typedef void (*k_work_handler_t)(struct k_work *work);
struct k_work {
	k_work_handler_t handler;
	bool pending;
};
struct k_work_delayable {
	struct k_work work;
	int64_t due;
};
#define K_WORK_DEFINE(name, fn) struct k_work name = { .handler = (fn) }
#define K_WORK_DELAYABLE_DEFINE(name, fn) \
	struct k_work_delayable name = { .work = { .handler = (fn) } }
int k_work_submit(struct k_work *work);
int k_work_schedule(struct k_work_delayable *dwork, k_timeout_t delay);
int k_work_reschedule(struct k_work_delayable *dwork, k_timeout_t delay);
/* Run every pending work item and every delayed item that is due. */
void shim_run_work(void);

struct k_mutex { int locked; };
#define K_MUTEX_DEFINE(name) struct k_mutex name
static inline int k_mutex_lock(struct k_mutex *m, k_timeout_t t) { (void)t; m->locked++; return 0; }
static inline int k_mutex_unlock(struct k_mutex *m) { m->locked--; return 0; }

struct k_spinlock { int unused; };
typedef int k_spinlock_key_t;
static inline k_spinlock_key_t k_spin_lock(struct k_spinlock *l) { (void)l; return 0; }
static inline void k_spin_unlock(struct k_spinlock *l, k_spinlock_key_t k) { (void)l; (void)k; }

static inline unsigned int irq_lock(void) { return 0; }
static inline void irq_unlock(unsigned int key) { (void)key; }

extern int64_t shim_uptime_ms;
static inline int64_t k_uptime_get(void) { return shim_uptime_ms; }
static inline int32_t k_sleep(k_timeout_t t) { shim_uptime_ms += t.ms; return 0; }
static inline int32_t k_msleep(int32_t ms) { shim_uptime_ms += ms; return 0; }
static inline void k_busy_wait(uint32_t us) { (void)us; }

struct k_thread { int unused; };
typedef void (*k_thread_entry_t)(void *, void *, void *);
#define K_THREAD_STACK_DEFINE(name, size) char name[size]
#define K_THREAD_STACK_SIZEOF(s) sizeof(s)
static inline void *k_thread_create(struct k_thread *t, char *stack, size_t size,
				    k_thread_entry_t entry, void *p1, void *p2, void *p3,
				    int prio, uint32_t options, k_timeout_t delay)
{
	(void)t; (void)stack; (void)size; (void)entry; (void)p1; (void)p2; (void)p3;
	(void)prio; (void)options; (void)delay;
	return t;
}

#endif
