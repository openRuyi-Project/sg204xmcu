/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/shell/shell.h>

#include "power.h"
#include "update.h"

static const char *state_name(const struct sg2042_update_status *st)
{
	switch (st->log.kind) {
	case PMCU_IDLE: return "idle";
	case PMCU_PENDING:
		if (st->upload_open) {
			return "upload in progress";
		}
		if (st->staged_result != PMCU_IMAGE_OK ||
		    !sg2042_update_matches(&st->log, &st->staged)) {
			return "staged package does not match the pending request";
		}
		return "pending install";
	case PMCU_INSTALL: return "install interrupted";
	case PMCU_TRIAL: return "new firmware not confirmed yet";
	case PMCU_CONFIRMED: return "new firmware confirmed";
	case PMCU_REVERT: return "revert interrupted";
	case PMCU_REVERTED: return "previous firmware restored";
	case PMCU_REJECTED: return "staged package rejected at boot";
	}
	return "unknown";
}

static int cmd_upgrade_status(const struct shell *sh, size_t argc, char **argv)
{
	struct sg2042_update_status st;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	sg2042_update_get_status(&st);
	shell_print(sh, "Running firmware: version %u, CRC 0x%08x",
		    (unsigned int)st.running.version, (unsigned int)st.running.crc);
	shell_print(sh, "Update state: %s", state_name(&st));
	if (st.log.kind == PMCU_TRIAL) {
		shell_print(sh, "Uploads: refused until the new firmware confirms itself");
	}
	if (st.upload_open) {
		shell_print(sh, "Staged package: upload not finished. Run mcu-util again.");
	} else if (st.staged_result == PMCU_IMAGE_OK) {
		shell_print(sh, "Staged package: version %u, CRC 0x%08x",
			    (unsigned int)st.staged.version, (unsigned int)st.staged.crc);
	} else {
		shell_print(sh, "Staged package: %s", pmcu_image_error(st.staged_result));
	}
	shell_print(sh, "Install at next host power-off or reboot: %s", st.armed ? "yes" : "no");
	return 0;
}

static int cmd_upgrade_apply(const struct shell *sh, size_t argc, char **argv)
{
	bool host_on = sg2042_power_is_on();
	int err;

	if (host_on && (argc < 2 || strcmp(argv[1], "force"))) {
		shell_error(sh, "The host is on. Shut it down, or use 'upgrade apply force'.");
		return -EBUSY;
	}
	shell_print(sh, "Installing. The MCU restarts.");
	/* A host that was on is powered on again by the new firmware. A
	 * host that was off stays off on the first boot of the new firmware.
	 */
	err = sg2042_update_install(!host_on);
	if (err == -ENOENT) {
		shell_error(sh, "No new valid package is staged.");
	} else if (err) {
		shell_error(sh, "Install failed (%d)", err);
	}
	return err;
}

SHELL_STATIC_SUBCMD_SET_CREATE(upgrade_cmds,
	SHELL_CMD_ARG(apply, NULL,
		      "Install a pending package now. The MCU restarts. Add 'force' when the "
		      "host is on. The host loses power and starts again.",
		      cmd_upgrade_apply, 1, 1),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_ARG_REGISTER(upgrade, &upgrade_cmds,
		       "Show the firmware update state. Use mcu-util to upload packages over I2C.",
		       cmd_upgrade_status, 1, 0);
