/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <stddef.h>
#include <string.h>

#include "crc32.h"
#include "flash_hw.h"
#include "layout.h"
#include "update_log.h"

#define RECORD_MAGIC	0x474c4d50u	/* "PMLG" */
#define KIND_HEADER	0x01
#define SLOTS		(PMCU_PAGE_SIZE / sizeof(struct record))

struct record {
	uint32_t magic;
	uint8_t kind;
	uint8_t step;
	uint8_t flags;
	uint8_t reserved;
	uint32_t value;
	uint32_t crc;
};

_Static_assert(sizeof(struct record) == 16, "record size");

struct page_info {
	int valid;
	uint32_t generation;
	int last;		/* Index of the last valid record, 0 if none */
	unsigned int next;	/* First free slot after all used slots */
};

static uint32_t page_addr(unsigned int page)
{
	return PMCU_FLASH_BASE + PMCU_LOG_OFFSET + page * PMCU_PAGE_SIZE;
}

static void slot_read(unsigned int page, unsigned int slot, struct record *rec)
{
	memcpy(rec, pmcu_flash_ptr(page_addr(page) + slot * sizeof(*rec)), sizeof(*rec));
}

static int record_valid(const struct record *rec)
{
	return rec->magic == RECORD_MAGIC &&
	       rec->crc == pmcu_crc32(0, rec, offsetof(struct record, crc));
}

static int record_erased(const struct record *rec)
{
	const uint8_t *p = (const uint8_t *)rec;

	for (size_t i = 0; i < sizeof(*rec); i++) {
		if (p[i] != 0xff) {
			return 0;
		}
	}
	return 1;
}

static void scan(unsigned int page, struct page_info *info)
{
	struct record rec;

	memset(info, 0, sizeof(*info));
	slot_read(page, 0, &rec);
	if (!record_valid(&rec) || rec.kind != KIND_HEADER) {
		return;
	}
	info->valid = 1;
	info->generation = rec.value;
	info->next = 1;
	for (unsigned int slot = 1; slot < SLOTS; slot++) {
		slot_read(page, slot, &rec);
		if (record_erased(&rec)) {
			continue;
		}
		/* A torn record is skipped and its slot is not reused. */
		info->next = slot + 1;
		if (record_valid(&rec) && rec.kind != KIND_HEADER) {
			info->last = (int)slot;
		}
	}
}

static int active_page(struct page_info *info)
{
	struct page_info other;

	scan(0, info);
	scan(1, &other);
	if (other.valid && (!info->valid || other.generation > info->generation)) {
		*info = other;
		return 1;
	}
	return info->valid ? 0 : -1;
}

void pmcu_log_read(struct pmcu_state *state)
{
	struct page_info info;
	struct record rec;
	int page = active_page(&info);

	memset(state, 0, sizeof(*state));
	state->kind = PMCU_IDLE;
	if (page < 0 || info.last == 0) {
		return;
	}
	slot_read((unsigned int)page, (unsigned int)info.last, &rec);
	state->kind = rec.kind;
	state->step = rec.step;
	state->flags = rec.flags;
	state->value = rec.value;
}

static int put(unsigned int page, unsigned int slot, uint8_t kind, uint8_t step,
	       uint8_t flags, uint32_t value)
{
	struct record rec = {
		.magic = RECORD_MAGIC,
		.kind = kind,
		.step = step,
		.flags = flags,
		.value = value,
	};

	uint32_t addr = page_addr(page) + slot * sizeof(rec);
	int err;

	rec.crc = pmcu_crc32(0, &rec, offsetof(struct record, crc));
	err = pmcu_flash_write(addr, &rec, sizeof(rec));
	if (!err && memcmp(pmcu_flash_ptr(addr), &rec, sizeof(rec))) {
		err = -EIO;
	}
	return err;
}

int pmcu_log_append(const struct pmcu_state *state)
{
	struct page_info info;
	int page = active_page(&info);
	unsigned int target;
	int err;

	if (page >= 0 && info.next < SLOTS) {
		return put((unsigned int)page, info.next, state->kind, state->step,
			   state->flags, state->value);
	}
	/* Start a new page. Its header is written last, so an interrupted
	 * compaction leaves the old page in effect.
	 */
	target = page == 0 ? 1 : 0;
	err = pmcu_flash_erase(page_addr(target));
	if (!err) {
		err = put(target, 1, state->kind, state->step, state->flags, state->value);
	}
	if (!err) {
		err = put(target, 0, KIND_HEADER, 0, 0, page >= 0 ? info.generation + 1 : 1);
	}
	return err;
}
