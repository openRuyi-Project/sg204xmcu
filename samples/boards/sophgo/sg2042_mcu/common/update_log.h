/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PMCU_UPDATE_LOG_H
#define PMCU_UPDATE_LOG_H

#include <stdint.h>

/*
 * Append-only log of the update state in two flash pages. Each record
 * holds the complete state, so the last valid record is the current
 * state. A full page is compacted into the other page.
 */
enum pmcu_state_kind {
	PMCU_IDLE = 0x10,	/* No update in progress */
	PMCU_PENDING = 0x11,	/* Install the staged image, value = its CRC */
	PMCU_INSTALL = 0x12,	/* Swap in progress, step = finished steps */
	PMCU_TRIAL = 0x13,	/* New image runs and is not confirmed yet */
	PMCU_CONFIRMED = 0x14,	/* New image confirmed by itself */
	PMCU_REVERT = 0x15,	/* Swap back in progress */
	PMCU_REVERTED = 0x16,	/* Previous image restored */
	PMCU_REJECTED = 0x17,	/* Staged image failed the check at boot */
};

/* Keep the host powered off after the bootloader installs the update. */
#define PMCU_FLAG_HOST_OFF	0x01

struct pmcu_state {
	uint8_t kind;
	uint8_t step;
	uint8_t flags;
	uint32_t value;
};

/* Read the current state. An empty log reads as PMCU_IDLE. */
void pmcu_log_read(struct pmcu_state *state);
/* Make state the current state. Returns 0 or a negative error. */
int pmcu_log_append(const struct pmcu_state *state);

#endif
