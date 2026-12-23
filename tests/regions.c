/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Loads the sets a reference lists and compares their regions with it:
//
//   regions reference sets-folder
//
// Each reference line is a set's name's CRC-32 (as tools/mksets.py keeps names), a region's name as
// neoRegionNames has it, its size and the CRC-32 of its contents, as MAME left the region once loaded and
// decrypted (tools/mameregions.lua). Sets whose zip isn't in the folder are passed over; a set on a board
// arqNEO doesn't load yet is counted apart. The main BIOS is compared only for a set that brings its own.
// A region that holds a file nobody has dumped is passed over too: MAME fills what it doesn't load with
// random bytes when its debugger is on, as it is for the reference.

#include "sets.h"
#include "zip.h"
#include "miniz.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Whether the set loads a file never dumped into the region.
static bool undumped(const struct NeoSet* set, int region) {
	int in = -1;
	for (unsigned i = 0; i < set->count; i++) {
		const struct NeoStep* s = &neoSteps[set->first + i];
		if (s->op == NEO_STEP_REGION) {
			in = s->region;
		} else if (s->op == NEO_STEP_LOAD && in == region && (s->flags & NEO_ROM_NODUMP)) {
			return true;
		}
	}
	return false;
}

int main(int argc, char** argv) {
	if (argc != 3) {
		fprintf(stderr, "usage: regions reference sets-folder\n");
		return 2;
	}
	FILE* ref = fopen(argv[1], "r");
	if (!ref) {
		fprintf(stderr, "regions: %s couldn't be read\n", argv[1]);
		return 2;
	}
	int sets = 0, absent = 0, notLoaded = 0, wrong = 0, checked = 0, unknown = 0, undumpedRegions = 0;
	uint32_t current = 0;
	bool loaded = false;
	struct NeoGame g;
	memset(&g, 0, sizeof(g));
	char line[256];
	while (fgets(line, sizeof(line), ref)) {
		unsigned setCrc, size, crc;
		char region[32];
		if (line[0] == '#' || sscanf(line, "%x %31s %x %x", &setCrc, region, &size, &crc) != 4) {
			continue;
		}
		if (setCrc != current) {
			neoGameFree(&g);
			loaded = false;
			current = setCrc;
			sets++;
			char path[4096 + 256];
			if (!neoZipFindIn(argv[2], setCrc, path, sizeof(path))) {
				absent++;
				continue;
			}
			loaded = neoGameLoad(&g, path);
			if (!loaded) {
				bool const bootleg = g.cart >= NEO_CART_BOOT_01 && g.cart <= NEO_CART_BOOT_27;
				notLoaded++;
				wrong += !bootleg;
				printf("%s %08x: %s\n", bootleg ? "not yet" : "FAIL", setCrc, g.problem);
				continue;
			}
		}
		if (!loaded) {
			continue;
		}
		int r = 0;
		while (r < NEO_REGIONS && strcmp(neoRegionNames[r], region)) {
			r++;
		}
		if (r == NEO_REGIONS) {
			unknown++;
			continue;
		}
		const struct NeoRegionData* d = &g.region[r];
		// MAME has the main BIOS for every set; it's the cartridge's only when the set brings its own.
		if (r == NEO_R_SETBIOS && !d->data) {
			continue;
		}
		if (undumped(g.set, r)) {
			undumpedRegions++;
			continue;
		}
		if (g.cart == NEO_CART_BOOT_27 && r == NEO_R_P && d->size > 0x40000) {
			// MAME patches this program where its chip would answer (src/cartio.c); arqNEO has the chip.
			static const struct { uint32_t at; uint16_t word; } patches[] = {
				{0x2a6f8, 0x4e71}, {0x2a6fa, 0x4e71}, {0x2a6fc, 0x4e71}, {0x3ff2c, 0x7001},
			};
			for (size_t i = 0; i < sizeof(patches) / sizeof(patches[0]); i++) {
				memcpy(d->data + patches[i].at, &patches[i].word, 2);
			}
		}
		checked++;
		uint32_t const have = d->data ? (uint32_t) mz_crc32(MZ_CRC32_INIT, d->data, d->size) : 0;
		if (!d->data || d->size != size || have != crc) {
			wrong++;
			printf("FAIL %08x %s: MAME has %u bytes, crc %08x; arqNEO %u bytes, crc %08x\n", setCrc, region, size, crc,
				d->data ? d->size : 0, have);
		}
	}
	neoGameFree(&g);
	fclose(ref);
	printf("%d sets: %d not in the folder, %d not loaded; %d regions compared, %d wrong; %d holding an undumped file passed over%s\n",
		sets, absent, notLoaded, checked, wrong, undumpedRegions, unknown ? " (and regions of names unknown)" : "");
	return wrong ? 1 : 0;
}
