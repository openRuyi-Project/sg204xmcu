/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PMCU_BOOT_H
#define PMCU_BOOT_H

#include "layout.h"

/* Three steps move one page: primary to scratch, staging to primary,
 * scratch to staging.
 */
#define PMCU_SWAP_STEPS		(3u * PMCU_SWAP_PAGES)

/*
 * Finish or start a pending install or revert, then check the primary
 * slot. Only a zero return value permits starting the primary image.
 * Each step is recorded in the update log, so a later call resumes an
 * interrupted swap.
 */
int pmcu_boot(void);

#endif
