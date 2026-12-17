.. SPDX-FileCopyrightText: Copyright The Zephyr Project Contributors
.. SPDX-License-Identifier: Apache-2.0

.. zephyr:board:: sg2042_mcu

Overview
********

SOPHGO SG2042 EVB v1 and Milk-V Pioneer use the same GD32E503VCT6
management firmware. The MCU samples PA3 to select the board's power
controls and host I2C peripheral. It has 256 KiB of flash and 96 KiB of SRAM.

Programming
***********

Build the management firmware for the ``sg2042_mcu`` board. Use the complete
``sg2042-mcu.bin`` image for installation. The application alone does not
include the resident bootloader. See
``samples/boards/sophgo/sg2042_mcu/README.md``
for I2C updates and SWD recovery.
