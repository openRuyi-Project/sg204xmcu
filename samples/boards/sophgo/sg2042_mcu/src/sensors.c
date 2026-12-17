/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#include "sensor_bus.h"
#include "sensors.h"

#define NCT_CONFIG_READ 0x03
#define NCT_CONFIG_WRITE 0x09
#define NCT_EXTENDED_RANGE BIT(2)
#define NCT_ALERT_THERM2 0x22
#define NCT_SMBUS_TIMEOUT BIT(7)

#define NCT_ADDR DT_REG_ADDR(DT_NODELABEL(tempmon))
static bool bus_ready, nct_ready;

static int nct_prepare(void)
{
	uint8_t value;
	int err;

	if (!bus_ready) {
		err = sensor_bus_init();
		if (err) {
			return err;
		}
		bus_ready = true;
	}
	/* The SMBus timeout makes the NCT218 release a stalled bus. */
	err = sensor_bus_read(NCT_ADDR, NCT_ALERT_THERM2, &value);
	if (!err && !(value & NCT_SMBUS_TIMEOUT)) {
		err = sensor_bus_write(NCT_ADDR, NCT_ALERT_THERM2, value | NCT_SMBUS_TIMEOUT);
	}
	if (!err) {
		err = sensor_bus_read(NCT_ADDR, NCT_CONFIG_READ, &value);
	}
	if (!err && !(value & NCT_EXTENDED_RANGE)) {
		err = sensor_bus_write(NCT_ADDR, NCT_CONFIG_WRITE, value | NCT_EXTENDED_RANGE);
	}
	if (!err) {
		k_msleep(65);
		nct_ready = true;
	}
	return err;
}

int sg2042_sensors_read_temperature(int *soc, int *board)
{
	uint8_t local, remote;
	int err = nct_ready ? 0 : nct_prepare();

	if (!err) {
		err = sensor_bus_read(NCT_ADDR, 0x00, &local);
	}
	if (!err) {
		err = sensor_bus_read(NCT_ADDR, 0x01, &remote);
	}
	if (err) {
		nct_ready = false;
		return err;
	}

	/* Extended range is offset by 64 C. The SG2042 remote channel uses a -5 C correction. */
	*board = (int)local - 64;
	*soc = (int)remote - 64 - 5;
	return 0;
}
