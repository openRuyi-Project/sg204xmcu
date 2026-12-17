# SG2042 management MCU

Firmware v9 provides one `sg2042-mcu.bin` image for the GD32E503VCT6
management controller on SOPHGO SG2042 EVB v1 and Milk-V Pioneer.
At startup, the MCU reads the board ID on PA3 and selects the host
interface and power controls.

| Board | Board type in `info` | Register `0x00` | MCU host interface |
| --- | --- | --- | --- |
| SOPHGO SG2042 EVB v1 | `SG2042 X8 EVB` | `0x80` | I2C0 on PB6 and PB7 |
| Milk-V Pioneer | `MILKV PIONEER` | `0x90` | I2C2 on PA8 and PC9 |

Both interfaces use address `0x17`. The bus number in Linux can differ
from the controller number on the MCU.

## Installation

[Download and verify the image](#download) or [build it from source](#build).
Use the complete 128 KiB `sg2042-mcu.bin` for all installation methods.

| Task | Method |
| --- | --- |
| Replace the original SOPHGO v8 firmware | [Install over I2C with `upgrade-full`](#first-installation-over-i2c) or [use SWD](#install-through-swd). |
| Update a board with this project's bootloader | [Update the application over I2C](#update-over-i2c). |
| Recover an unresponsive MCU or replace unknown firmware | [Program the complete image through SWD](#install-through-swd). |
| Check the installed version | Run `info` on the [MCU console](#serial-console) and look for `MCU_SW_VER: 9`. |

## Download

Download `sg2042-mcu.bin` and `SHA256SUMS` from the same GitHub release.
Verify the image in the download directory before installation.

```sh
sha256sum -c SHA256SUMS
```

## Build

The `ruyi` branch is based on Zephyr `v4.5.1-rc1`. The board and
application are part of this Zephyr tree. Install west, the Zephyr build
dependencies and an Arm toolchain. Clone this branch as `zephyr` in an
empty workspace. The example assumes a configured Zephyr SDK.
For the Ubuntu 24.04 Arm toolchain, see the
[CI setup and build commands](../../../../.github/workflows/sg2042-mcu.yml).

Run these commands from the workspace root.

```sh
west init -l zephyr
west update cmsis cmsis_6 hal_gigadevice
west build -p always -b sg2042_mcu zephyr/samples/boards/sophgo/sg2042_mcu
```

The build produces `build/zephyr/sg2042-mcu.bin`. It contains the
bootloader, application and firmware information block. The block
includes the application descriptor with the version, size and CRC.
Do not flash `zephyr.bin` alone. It contains only the application.

The console, I2C register `0x01` and application descriptor use the major
version from [VERSION](VERSION). Use a pristine build directory when
switching versions. Remove any previous firmware version override
from your build command.

## Find the Linux I2C bus

Connect the [MCU console](#serial-console) before uploading an image.
On the host, find the MCU at address `0x17`.

```sh
grep -H sg2042 /sys/bus/i2c/devices/*-0017/name
```

For example, `1-0017` identifies bus 1. Replace the bus number `1`
in all `mcu-util` and `i2cset` commands with the number for your board.

## First installation over I2C

Use this procedure with the original SOPHGO v8 firmware. Run `info` on
the [MCU console](#serial-console). Check that the board type matches
the table above and the MCU reports `MCU_SW_VER: 8` before you continue.

**Keep power connected throughout the transfer.** The original firmware
writes directly to the active flash. An interrupted write can leave
the MCU unable to boot. Use [SWD](#install-through-swd) for recovery.

1. [Find the Linux I2C bus](#find-the-linux-i2c-bus). On the host,
   run the original SOPHGO `mcu-util` in the image directory.

   ```sh
   mcu-util upgrade-full 1 0x17 sg2042-mcu.bin
   ```

   Use `upgrade-full` to write the new bootloader and application.
   The `upgrade` command skips the first 32 KiB, including the bootloader.

2. Check that the command succeeds and prints `verify flash data ok`.
   If verification fails, keep the MCU powered and retry `upgrade-full`
   while it still responds.
3. After verification, shut down the host. Restart the MCU by cycling
   standby power or by resetting the MCU through an attached SWD probe.
   On EVB v1, set the power switch to ON. Pioneer starts automatically.
4. Run `info` on the MCU console. Check for `MCU_SW_VER: 9`.

## Install through SWD

Shut down the host before connecting the probe.

### Connect the probe to J2005

Use a CMSIS-DAP probe and the six-pin J2005 header. See sheet 18 of
the SG2042 EVB v1 schematic or sheet 4 of the
[Pioneer v1.2 schematic](https://github.com/milkv-pioneer/pioneer-files/blob/main/hardware/milk-v_pioneer_SCH_v1.2.pdf)
for the connections to the GD32E503VCT6 (U2009).

Set the probe and the debugger to **SWD**. J2005 uses 3.3 V logic
and does not support four-wire JTAG. On probes that share SWD and
JTAG pins, TCK carries SWCLK and TMS carries SWDIO in SWD mode.

Disconnect the board's power supply, including standby power, before
wiring. Use the pin 1 marking next to J2005 to orient the connector.
A white dot can help locate pin 1. The schematic symbol does not show
the physical orientation. If you cannot confirm pin 1, stop before
connecting any wires.

| J2005 pin | Board signal | Probe pin | Connection |
| --- | --- | --- | --- |
| 1 | Unconnected on EVB v1, `TEST_MOD` on Pioneer | None | Leave open. |
| 2 | `GND` | GND | Required. Connect the probe and board grounds. |
| 3 | `MCU_SWCLK` | SWCLK (TCK) | Required. Connects to PA14 through R2024 (22 Ω). |
| 4 | `MCU_SWDIO` | SWDIO (TMS) | Required. Connects to PA13 through R2023 (22 Ω). |
| 5 | `MCU_NRST` | NRST | Optional. Recommended for hardware reset. |
| 6 | `VDD_MCU` | VTREF or VREF | 3.3 V reference. Connect only to a voltage-sense input. |

Connect pins 2, 3 and 4 at a minimum. If the probe has a VTREF or
VREF input, connect it to pin 6 for voltage sensing. **Never power
the board through pin 6.** Leave the probe's power output disconnected.
Restore power through the board's normal supply before starting the
debugger.

On Pioneer, J90039, marked `MCU-DEBUG`, is the MCU serial console
(`MCU_USART1_TX` and `MCU_USART1_RX`). Use J2005 for SWD.

### Flash the MCU

Restoring standby power can start the host automatically. Check that
the host is off before flashing. If it started, shut it down normally
and leave standby power connected.

Install pyOCD. Run these commands in the download directory or in
`build/zephyr` if you built the firmware locally.

```sh
pyocd pack install gd32e503vc
pyocd flash -O dap_protocol=swd -t gd32e503vc -a 0x08000000 sg2042-mcu.bin
```

Do not run `west flash`. It writes only the application. If the
bootloader cannot find a valid image in either slot, the MCU cannot
start the host or accept an update over I2C. Program the complete
image through SWD to recover.

After reset, run `info` on the MCU console. Check the board type and
`MCU_SW_VER: 9`. Run `upgrade` to check the running application CRC.

## Update over I2C

Use these steps when this project's bootloader is already installed.
The MCU stages the upload and replaces only the application. For
the original SOPHGO v8 firmware, follow the [first installation
procedure](#first-installation-over-i2c).

1. Connect the [MCU console](#serial-console) and
   [find the Linux I2C bus](#find-the-linux-i2c-bus). On the host,
   run the original SOPHGO `mcu-util` in the image directory.

   ```sh
   mcu-util upgrade 1 0x17 sg2042-mcu.bin
   ```

   This sends the application and firmware information block.
   `upgrade-full` also works. The bootloader stays in place in both cases.

2. Run `upgrade` on the MCU console. Record the version and CRC shown
   under `Staged package`.
   If the running and staged application CRCs match, no install is needed.
   A valid package with a different CRC can replace an application with
   a higher version number.

3. Continue only if the console shows `pending install`. Choose one method.

| Method | Result |
| --- | --- |
| Shut down the host, then run `upgrade apply` on the MCU console. | The MCU restarts. The host stays off during the first boot of the new application. |
| Run `i2cset -f -y 1 0x17 0x03 0x08` on the host, then shut it down or reboot it. | The next host power-off or reboot command triggers installation. After a reboot the MCU powers the host on again. |
| Shut down the host, disconnect standby power and reconnect it. | The MCU installs the package at startup. On EVB v1, set the power switch to ON. |

The `-f` option lets `i2cset` access the address claimed by the
`sg2042-mcu` driver. A new upload clears the request set by command
`0x08` and cancels the pending install. If the MCU reports
`Cannot cancel the pending install`, the previous package can still
install on reset. Repeat the upload and check the staged CRC before
resetting the MCU. If you use the host command, arm the install again.

**Avoid `upgrade apply force` while the host is running.** It cuts
host power immediately. Unsaved data can be lost.

### Trial and rollback

The bootloader swaps the active and staged applications one flash
page at a time. It records progress in the update log and resumes an
interrupted swap at the next MCU start.

The new application attempts to record confirmation ten seconds after
startup succeeds. After ten seconds, run `upgrade` on the MCU console.
If the application is still in trial, run `upgrade` again to refresh
the status. Wait for `Update state: new firmware confirmed` before
resetting the MCU or uploading another image.

After confirmation, compare the version and CRC under `Running firmware`
with the values recorded in step 2. After the MCU erases the staged
firmware information block, `upgrade` shows
`Staged package: no firmware information`. Run `info` and check for
`MCU_SW_VER: 9`.

An MCU reset during an unconfirmed trial restores the previous valid
application. The restored application erases the staged firmware
information block and follows the normal power sequence for the board.

If the MCU reports `Cannot retire the staged image`, it blocks uploads.
Shut down the host and restart the MCU to retry the erase. If the
bootloader cannot record a swap, it stops before starting the application.
Restart the MCU to resume the swap. Use [SWD](#install-through-swd) if
the MCU still cannot start.

## Board identification

The MCU averages four PA3 readings. It retries if a reading is out of
range or the readings identify different boards. Strap codes 0 through 8
select EVB v1. Codes 9 through 19 select Pioneer. Register `0x02` reports
the PCB revision within the selected range, starting at zero.

If the ADC fails or the value is out of range, the host stays off.
Run `info` to see the last error and ADC value. The MCU retries every
100 ms for the first 20 attempts. After 20 failures, a trial application
restarts the MCU for rollback. An established application reports the
error and retries once per second.

## Power and I2C recovery

EVB v1 follows the active-low `PWR_OK_C` input on PE14. After a
software shutdown, turn the power switch off and back on to restart.
Pioneer drives the ATX enable and starts automatically after standby
power returns. To start Pioneer manually, press the power button for
more than 200 ms and release it.

Before releasing reset, the MCU waits up to 500 ms for all required
power-good inputs to stay high together for 5 ms. Both boards use the
core and DDR 0.8 V inputs. EVB v1 also uses the two DDR VDDQ inputs.
On timeout, the MCU holds the host in reset and turns off the rails.
Check the supply before trying again.

After a host reboot request, the MCU waits for a fresh temperature
reading below the restart limits. The console reports whether the
MCU is waiting for the sensor or for cooling. A failed power sequence
requires a new start request. Manual power control cancels a deferred
restart.

The management I2C target is inactive while the host is off. Run
`info` to check its recovery counter. When the MCU detects a bus error
or a stalled transfer, it discards the partial transaction before
restarting the target.

## Flash layout

| Offset | Size | Content |
| --- | --- | --- |
| `0x00000` | 8 KiB | Resident bootloader |
| `0x02000` | 16 KiB | Update log |
| `0x06000` | 8 KiB | Swap scratch page |
| `0x08000` | 96 KiB | Application. The firmware information block is at `0x1ff80`. |
| `0x20000` | 128 KiB | Staging slot. It holds an uploaded package. |

## Serial console

Use the MCU serial port at 115200 baud, 8N1. EVB v1 routes USART1 to
the USB serial bridge. On Pioneer, connect to J90039.

| Command | Action |
| --- | --- |
| `info` | Show the PCB revision, firmware version, host power state, uptime and I2C recovery counters. |
| `poweron`, `poweroff` | Enable or disable the host power rails. |
| `reset` | Pulse the host reset signal. |
| `reboot` | Turn off host power for at least 500 ms, then turn it back on. |
| `warmreboot`, `warmpoweroff` | Pulse the host reset or power button on Pioneer. |
| `temp` | Read the latest SoC and board temperatures in degrees Celsius. |
| `current` | Show the averaged rail monitor inputs in millivolts at the ADC pins and the temperatures. |
| `enprint 1`, `enprint 0` | Start or stop the `current` report every second. |
| `upgrade` | Show the running firmware, the update state and the staged package. |
| `upgrade apply` | Install a pending package now. Shut down the host first. |
| `hello` | Print a greeting. |
| `query` | Read register pairs from the EVB v1 SLT window. Pioneer returns zeros. |

## Host registers

| Address | Meaning |
| --- | --- |
| `0x00` | Board type. EVB v1 returns `0x80`. Pioneer returns `0x90`. |
| `0x01` | MCU software version `0x09`. |
| `0x02` | PCB revision read from PA3. |
| `0x03` | Command register. Write `0x08` to arm an update. |
| `0x0d` | Last power-off reason. |
| `0x63` | Staging flash control. Unlocking cancels a pending installation. |
| `0x7c` to `0x7f` | Big-endian offset in the staging slot. |
| `0x80` to `0xff` | Staging data window. Reads return `0xff` during an unconfirmed trial. |

EVB v1 also provides a 64-byte SLT register window at I2C address
`0x68`. The first byte of a write selects the offset. Subsequent reads
and writes wrap at 64 bytes. Powering off the host clears this window.

## Host tests

Run the tests from the workspace root with Python 3 and a host C
compiler that supports the address and undefined behavior sanitizers.

```sh
make -C zephyr/samples/boards/sophgo/sg2042_mcu/tests/host check \
  PACKAGE="$PWD/build/zephyr/sg2042-mcu.bin"
```

To test both upload commands with the original tool, also pass
`MCU_UTIL_SRC` with the absolute path to the vendor's `tools/util`
directory.

The tests cover both board IDs, power sequencing, host I2C interrupts,
register transfers, the application descriptor and the update log.
The flash simulator interrupts each bootloader write and erase during
installation and rollback. It does not simulate power loss during
application writes.

## Continuous integration and releases

The [SG2042 MCU firmware workflow](../../../../.github/workflows/sg2042-mcu.yml) builds
the complete image and runs the host tests on pushes to `ruyi`, pull requests
targeting `ruyi` and manual runs.

To download an unreleased build, open the **Actions** tab. Select a
successful push to `ruyi`, check the commit ID and download the
`sg2042-mcu` artifact.

Only tags of the form `sg2042-vX` trigger a firmware release. Before
tagging, check that `X` matches the major version in [VERSION](VERSION).
After the tests pass, the workflow publishes `sg2042-mcu.bin` and
`SHA256SUMS`.

To publish v9, tag the tested commit at the tip of `ruyi`. This example
starts at the workspace root. It assumes that `origin` points to the
GitHub repository and `sg2042-v9` is unused.

```sh
cd zephyr
git switch ruyi
git push origin ruyi
git tag -a sg2042-v9 -m "SG2042 MCU v9"
git push origin refs/tags/sg2042-v9
```
