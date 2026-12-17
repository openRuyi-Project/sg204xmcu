/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SG2042_UPDATE_H
#define SG2042_UPDATE_H

#include <stdbool.h>
#include <stdint.h>

#include "image.h"
#include "power.h"
#include "update_log.h"

struct sg2042_update_status {
	struct pmcu_state log;		/* Current update log state */
	struct pmcu_state at_boot;	/* Update log state at startup */
	struct pmcu_image running;
	struct pmcu_image staged;
	int staged_result;		/* PMCU_IMAGE_* of the last check */
	bool armed;
	bool upload_open;		/* Unlocked, and not locked again yet */
};

/* Read the update log. Call once before the host interfaces start. */
void sg2042_update_init(void);
/* Report a failed startup. A new image restarts into the bootloader,
 * which restores the previous image.
 */
void sg2042_update_failed(void);
/* Report a complete startup. A new image confirms itself 10 s later.
 * Until then the host cannot unlock the flash registers.
 */
void sg2042_update_started(void);
/* Preserve the shutdown or restart request across the MCU reset. */
enum sg2042_start_mode sg2042_update_start_mode(void);
void sg2042_update_get_status(struct sg2042_update_status *status);
/* A pending request names one validated application by its CRC. */
bool sg2042_update_matches(const struct pmcu_state *log, const struct pmcu_image *image);

/* Handle REG_CMD 0x08: install at the next host power-off or reboot.
 * An unlock of the flash registers, or a check that finds no new valid
 * package in the staging slot, cancels the pending install and this
 * request.
 */
void sg2042_update_arm(void);
bool sg2042_update_is_armed(void);

/*
 * Turn the host off and restart the MCU into the bootloader, which
 * installs the staged image. Returns an error and leaves the host
 * untouched when no valid new image is staged.
 */
int sg2042_update_install(bool keep_host_off);

#endif
