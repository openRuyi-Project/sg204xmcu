# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(sg2042_mcu)

target_include_directories(app PRIVATE common)
target_sources(app PRIVATE
  src/main.c
  src/identify.c
  src/power.c
  src/host.c
  src/host_regs.c
  src/sensors.c
  src/sensors_adc.c
  src/sensor_bus.c
  src/flash_window.c
  src/update.c
  src/console_update.c
  common/crc32.c
  common/gd32_flash.c
  common/image.c
  common/update_log.c
)

# The resident bootloader is a separate bare-metal image.
set(boot_dir ${CMAKE_BINARY_DIR}/bootloader)
set(boot_sources
  ${CMAKE_CURRENT_SOURCE_DIR}/bootloader/main.c
  ${CMAKE_CURRENT_SOURCE_DIR}/common/boot.c
  ${CMAKE_CURRENT_SOURCE_DIR}/common/update_log.c
  ${CMAKE_CURRENT_SOURCE_DIR}/common/image.c
  ${CMAKE_CURRENT_SOURCE_DIR}/common/crc32.c
  ${CMAKE_CURRENT_SOURCE_DIR}/common/gd32_flash.c
)
set(boot_script ${CMAKE_CURRENT_SOURCE_DIR}/bootloader/bootloader.ld)
add_custom_command(
  OUTPUT ${boot_dir}/bootloader.elf ${boot_dir}/bootloader.bin
  COMMAND ${CMAKE_COMMAND} -E make_directory ${boot_dir}
  COMMAND ${CMAKE_C_COMPILER} -mcpu=cortex-m33 -mthumb -Os -g -std=gnu11
          -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns
          -ffunction-sections -fdata-sections -Wall -Wextra -Werror
          -I${CMAKE_CURRENT_SOURCE_DIR}/common -nostdlib -nostartfiles
          -Wl,--gc-sections -Wl,-Map,${boot_dir}/bootloader.map -T ${boot_script}
          ${boot_sources} -lgcc -o ${boot_dir}/bootloader.elf
  COMMAND ${CMAKE_OBJCOPY} -O binary ${boot_dir}/bootloader.elf
          ${boot_dir}/bootloader.bin
  DEPENDS ${boot_sources} ${boot_script}
          common/boot.h common/crc32.h common/flash_hw.h common/image.h
          common/layout.h common/update_log.h
  COMMENT "Building the SG2042 MCU bootloader"
)
add_custom_target(sg2042_bootloader DEPENDS ${boot_dir}/bootloader.bin)
add_dependencies(app sg2042_bootloader)

# sg2042-mcu.bin is the update package and the image for SWD.
set(package ${CMAKE_BINARY_DIR}/zephyr/sg2042-mcu.bin)
add_custom_command(
  OUTPUT ${package}
  COMMAND ${PYTHON_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/mkpackage.py
          --bootloader ${boot_dir}/bootloader.bin
          --app ${CMAKE_BINARY_DIR}/zephyr/${KERNEL_BIN_NAME}
          --version ${APP_VERSION_MAJOR}
          --output ${package}
  DEPENDS ${boot_dir}/bootloader.bin ${CMAKE_BINARY_DIR}/zephyr/${KERNEL_BIN_NAME}
          ${CMAKE_CURRENT_SOURCE_DIR}/VERSION
          ${CMAKE_CURRENT_SOURCE_DIR}/scripts/mkpackage.py
  COMMENT "Packing ${package}"
)
add_custom_target(sg2042_package ALL DEPENDS ${package})
add_dependencies(sg2042_package zephyr_final)
