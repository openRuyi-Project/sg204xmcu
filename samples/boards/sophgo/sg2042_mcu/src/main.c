/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <gd32e50x_gpio.h>
#include <gd32e50x_rcu.h>
#include <zephyr/app_version.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>

#include "host.h"
#include "identify.h"
#include "power.h"
#include "sensor_bus.h"
#include "update.h"

static struct sg2042_identity identity;
static bool identified;

static const char *board_name(void)
{
	return identity.board == SG2042_EVB ? "SG2042 X8 EVB" : "MILKV PIONEER";
}

static int cmd_info(const struct shell *sh, size_t argc, char **argv)
{
	struct sensor_bus_stats bus;

	if (!identified) {
		shell_error(sh, "SG2042 board identification failed (%d, PA3 ADC %u, attempt %u). "
			    "The host stays off.", identity.error, identity.raw,
			    identity.attempts);
		return -ENODEV;
	}
	shell_print(sh, "Chip type: SG2042\nPCB Version: %u\n"
		    "Board type: %s\nMCU_SW_VER: %u",
		    identity.revision, board_name(), APP_VERSION_MAJOR);
	shell_print(sh, "Host power: %s; uptime: %u s", sg2042_power_is_on() ? "on" : "off",
		    sg2042_power_uptime());
	sensor_bus_get_stats(&bus);
	shell_print(sh, "Host I2C target resets: %u", sg2042_host_recoveries());
	shell_print(sh, "Sensor I2C errors: %u, bus recoveries: %u", bus.errors, bus.recoveries);
	return 0;
}

static int cmd_power(const struct shell *sh, size_t argc, char **argv)
{
	static const struct {
		const char *name;
		int (*run)(void);
	} commands[] = {
		{ "poweron", sg2042_power_on }, { "poweroff", sg2042_power_off },
		{ "reboot", sg2042_power_cycle }, { "reset", sg2042_power_reset },
		{ "warmpoweroff", sg2042_power_soft_off },
		{ "warmreboot", sg2042_power_soft_reset },
	};

	for (size_t i = 0; i < ARRAY_SIZE(commands); ++i) {
		if (!strcmp(argv[0], commands[i].name)) {
			int err = commands[i].run();

			if (err) {
				shell_error(sh, "%s failed (%d)", argv[0], err);
			} else {
				shell_print(sh, "%s complete", argv[0]);
			}
			return err;
		}
	}
	return -EINVAL;
}

SHELL_CMD_ARG_REGISTER(info, NULL, "Show the board revision and host power state.", cmd_info, 1, 0);
SHELL_CMD_ARG_REGISTER(poweron, NULL, "Power on the host.", cmd_power, 1, 0);
SHELL_CMD_ARG_REGISTER(poweroff, NULL, "Power off the host.", cmd_power, 1, 0);
SHELL_CMD_ARG_REGISTER(reboot, NULL, "Power-cycle the host.", cmd_power, 1, 0);
SHELL_CMD_ARG_REGISTER(reset, NULL, "Pulse the host reset line.", cmd_power, 1, 0);
SHELL_CMD_ARG_REGISTER(warmreboot, NULL, "Pulse the host reset button.", cmd_power, 1, 0);
SHELL_CMD_ARG_REGISTER(warmpoweroff, NULL, "Pulse the host power button.", cmd_power, 1, 0);

static void identification_failed(const struct sg2042_identity *id)
{
	printk("SG2042 board identification failed (%d, PA3 ADC %u). "
	       "The host stays off. Retrying every %d ms.\n",
	       id->error, id->raw, IDENTIFY_SLOW_RETRY_MS);
	/* A new image that cannot identify the board is not confirmed. */
	sg2042_update_failed();
}

int main(void)
{
	const struct gpio_dt_spec boot_select =
		GPIO_DT_SPEC_GET(DT_NODELABEL(sg2042_power), boot_select_gpios);
	int err;

	sg2042_update_init();
	/* Select the power and host interfaces only after decoding PA3. */
	sg2042_identify(&identity, identification_failed);
	if (identity.attempts > 1) {
		printk("SG2042 board identified at attempt %u\n", identity.attempts);
	}
	identified = true;
	rcu_periph_clock_enable(RCU_AF);
	/* PB3 and PB4 carry host buttons. Keep PA13 and PA14 available for SWD. */
	gpio_pin_remap_config(GPIO_SWJ_SWDPENABLE_REMAP, ENABLE);
	err = gpio_pin_configure_dt(&boot_select, GPIO_OUTPUT_INACTIVE);
	if (!err) {
		err = sg2042_host_init(&identity, APP_VERSION_MAJOR);
	}
	if (!err) {
		err = sg2042_power_init(identity.board, sg2042_update_start_mode());
	}
	if (err) {
		printk("SG2042 management startup failed (%d)\n", err);
		sg2042_update_failed();
		return err;
	}
	sg2042_update_started();
	printk("%s PCB %u, MCU firmware %u\n", board_name(), identity.revision, APP_VERSION_MAJOR);
	return 0;
}
