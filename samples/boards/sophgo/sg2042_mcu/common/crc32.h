/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PMCU_CRC32_H
#define PMCU_CRC32_H

#include <stddef.h>
#include <stdint.h>

/* IEEE 802.3 CRC-32, the same value as zlib.crc32(). Start with 0. */
uint32_t pmcu_crc32(uint32_t crc, const void *data, size_t len);

#endif
