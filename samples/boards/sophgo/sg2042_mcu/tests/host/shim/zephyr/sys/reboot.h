/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SHIM_ZEPHYR_REBOOT_H
#define SHIM_ZEPHYR_REBOOT_H

#define SYS_REBOOT_COLD 1
/* The test harness records the call and jumps back to the test. */
void sys_reboot(int type);

#endif
