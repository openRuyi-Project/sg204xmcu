/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SHIM_ZEPHYR_DEVICETREE_H
#define SHIM_ZEPHYR_DEVICETREE_H

/* Partitions of boards/sophgo/sg2042_mcu/sg2042_mcu.dts. */
#define DT_NODELABEL(label) label
#define SHIM_CAT2(a, b) a##b
#define SHIM_CAT(a, b) SHIM_CAT2(a, b)
#define DT_REG_ADDR(node) SHIM_CAT(DT_REG_ADDR_, node)
#define DT_REG_SIZE(node) SHIM_CAT(DT_REG_SIZE_, node)
#define DT_REG_ADDR_slot0_partition 0x8000
#define DT_REG_SIZE_slot0_partition 0x18000
#define DT_REG_ADDR_slot1_partition 0x20000
#define DT_REG_ADDR_update_log_partition 0x2000
#define DT_REG_ADDR_scratch_partition 0x6000

#endif
