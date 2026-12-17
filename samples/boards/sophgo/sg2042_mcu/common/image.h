/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PMCU_IMAGE_H
#define PMCU_IMAGE_H

#include <stdint.h>

/* The bootloader and host tools build without the Zephyr headers. */
#ifndef __packed
#define __packed __attribute__((__packed__))
#endif

/* Values that the original host tool checks before an update. */
#define PMCU_FWINFO_MAGIC	"MCUF"
#define PMCU_FW_TYPE		0x80	/* SG2042EVB family, accepted for board 0x90 */
#define PMCU_MCU_FAMILY		1	/* GD32E50 */

#define PMCU_DESC_MAGIC		0x55434d50u	/* "PMCU" */
#define PMCU_EFIE_TYPE_APP	0

/* The application descriptor occupies the reserved area of the original
 * firmware information block.
 */
struct pmcu_desc {
	uint32_t magic;
	uint32_t app_size;
	uint32_t app_crc;
	uint32_t version;
	uint32_t crc;		/* CRC-32 of the preceding fields */
} __packed;

/* Firmware information block: the last 128 bytes of the package. The
 * layout follows the original tool.
 */
struct pmcu_fwinfo {
	uint8_t md5[16];	/* MD5 of the package before this block */
	uint8_t magic[4];
	uint8_t type;
	uint8_t mcu_family;
	uint8_t reserved0[2];
	uint32_t timestamp;
	struct pmcu_desc desc;
	uint8_t reserved1[80];
} __packed;

/* Executable file information entry at package offset 0x6000. */
struct pmcu_efie {
	uint32_t offset;
	uint32_t length;
	uint8_t checksum[16];
	uint8_t is_checked;
	uint8_t type;
	uint8_t padding[102];
} __packed;

struct pmcu_image {
	uint32_t size;
	uint32_t crc;
	uint32_t version;
};

enum {
	PMCU_IMAGE_OK = 0,
	PMCU_IMAGE_NO_FWINFO = -1,
	PMCU_IMAGE_FOREIGN = -2,
	PMCU_IMAGE_BAD_SIZE = -3,
	PMCU_IMAGE_BAD_CRC = -4,
	PMCU_IMAGE_BAD_VECTOR = -5,
};

/*
 * Check the package view at base, which is PMCU_PRIMARY or PMCU_STAGING.
 * The application must be linked for the primary slot.
 */
int pmcu_image_check(uint32_t base, struct pmcu_image *image);
const char *pmcu_image_error(int err);

#endif
