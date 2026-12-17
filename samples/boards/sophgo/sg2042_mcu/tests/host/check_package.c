/* SPDX-License-Identifier: Apache-2.0 */
/* Check a built update package with the bootloader's image check. */
#include <stdio.h>

#include "flash_sim.h"
#include "image.h"
#include "layout.h"

int main(int argc, char **argv)
{
	struct pmcu_image img;
	FILE *f;
	size_t n;
	int err;

	if (argc != 2) {
		fprintf(stderr, "usage: %s sg2042-mcu.bin\n", argv[0]);
		return 2;
	}
	f = fopen(argv[1], "rb");
	if (!f) {
		perror(argv[1]);
		return 2;
	}
	sim_erase_all();
	n = fread(sim_flash, 1, PMCU_PACKAGE_SIZE + 1, f);
	fclose(f);
	if (n != PMCU_PACKAGE_SIZE) {
		fprintf(stderr, "%s: %zu bytes, expected %u\n", argv[1], n, PMCU_PACKAGE_SIZE);
		return 1;
	}
	err = pmcu_image_check(PMCU_PRIMARY, &img);
	if (err) {
		fprintf(stderr, "%s: %s\n", argv[1], pmcu_image_error(err));
		return 1;
	}
	if (img.version != EXPECTED_VERSION) {
		fprintf(stderr, "%s: expected version %u, got %u\n", argv[1],
			(unsigned int)EXPECTED_VERSION, (unsigned int)img.version);
		return 1;
	}
	printf("%s: version %u, application %u bytes, CRC 0x%08x\n", argv[1],
	       (unsigned int)img.version, (unsigned int)img.size, (unsigned int)img.crc);
	return 0;
}
