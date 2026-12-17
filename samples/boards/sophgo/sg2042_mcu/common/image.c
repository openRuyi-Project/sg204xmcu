/* SPDX-License-Identifier: Apache-2.0 */
#include <stddef.h>
#include <string.h>

#include "crc32.h"
#include "flash_hw.h"
#include "image.h"
#include "layout.h"

_Static_assert(sizeof(struct pmcu_desc) == 20, "descriptor size");
_Static_assert(offsetof(struct pmcu_fwinfo, desc) == 28, "descriptor offset");
_Static_assert(sizeof(struct pmcu_fwinfo) == PMCU_FWINFO_SIZE, "fwinfo size");
_Static_assert(sizeof(struct pmcu_efie) == 128, "efie size");

static uint32_t le32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
	       (uint32_t)p[3] << 24;
}

int pmcu_image_check(uint32_t base, struct pmcu_image *image)
{
	struct pmcu_fwinfo info;
	const uint8_t *app;
	uint32_t sp, entry;
	const uint32_t link = PMCU_FLASH_BASE + PMCU_APP_OFFSET;

	memcpy(&info, pmcu_flash_ptr(base + PMCU_FWINFO_OFFSET), sizeof(info));
	if (memcmp(info.magic, PMCU_FWINFO_MAGIC, sizeof(info.magic)) ||
	    info.type != PMCU_FW_TYPE || info.mcu_family != PMCU_MCU_FAMILY) {
		return PMCU_IMAGE_NO_FWINFO;
	}
	if (info.desc.magic != PMCU_DESC_MAGIC ||
	    pmcu_crc32(0, &info.desc, offsetof(struct pmcu_desc, crc)) != info.desc.crc) {
		return PMCU_IMAGE_FOREIGN;
	}
	if (info.desc.app_size < 8 || info.desc.app_size > PMCU_APP_MAX_SIZE) {
		return PMCU_IMAGE_BAD_SIZE;
	}
	app = pmcu_flash_ptr(base + PMCU_APP_OFFSET);
	if (pmcu_crc32(0, app, info.desc.app_size) != info.desc.app_crc) {
		return PMCU_IMAGE_BAD_CRC;
	}
	sp = le32(app);
	entry = le32(app + 4);
	if (sp <= PMCU_SRAM_BASE || sp > PMCU_SRAM_BASE + PMCU_SRAM_SIZE || (sp & 3u) ||
	    !(entry & 1u) || entry < link || entry >= link + info.desc.app_size) {
		return PMCU_IMAGE_BAD_VECTOR;
	}
	if (image) {
		image->size = info.desc.app_size;
		image->crc = info.desc.app_crc;
		image->version = info.desc.version;
	}
	return PMCU_IMAGE_OK;
}

const char *pmcu_image_error(int err)
{
	switch (err) {
	case PMCU_IMAGE_OK: return "valid";
	case PMCU_IMAGE_NO_FWINFO: return "no firmware information";
	case PMCU_IMAGE_FOREIGN: return "not a package for this firmware";
	case PMCU_IMAGE_BAD_SIZE: return "bad application size";
	case PMCU_IMAGE_BAD_CRC: return "application CRC mismatch";
	case PMCU_IMAGE_BAD_VECTOR: return "bad vector table";
	}
	return "unknown";
}
