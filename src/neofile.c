/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The header: "NEO" and 1; then, as 32-bit little-endian numbers, the sizes of the P, S, M, V1, V2 and C
// ROMs at 4 to 24 (V2 0 when the cartridge has one bus for both kinds of sample), the year at 28, the
// genre at 32, the screenshot at 36 and the cartridge number (NGH, its digits as hex digits) at 40; the
// name at 44 (33 bytes) and the maker at 77 (17 bytes). The ROMs follow from 4096, in that order. The
// P ROM's words are stored low byte first, as in MAME's files.
//
// Not yet checked against a .neo file: there are none here (docs/OPEN-QUESTIONS.md).

#include "neofile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The cartridge numbers of the boards that do more than bank their program, by MAME's lists: their
// .neo files aren't taken until those boards are done.
static const uint16_t protectedBoards[] = {
	0x008, 0x047, 0x052, 0x070, 0x152, 0x242, 0x250, 0x251, 0x252, 0x253, 0x254, 0x255, 0x256, 0x257, 0x259,
	0x260, 0x261, 0x262, 0x263, 0x264, 0x265, 0x266, 0x267, 0x268, 0x269, 0x270, 0x271, 0x272,
};

static uint32_t le32(const uint8_t* p) {
	return (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24;
}

static bool readRegion(struct NeoGame* g, FILE* f, int region, uint32_t size, uint32_t extra) {
	struct NeoRegionData* r = &g->region[region];
	r->data = malloc((size_t) size + extra);
	r->size = size + extra;
	if (!r->data) {
		snprintf(g->problem, sizeof(g->problem), "out of memory");
		return false;
	}
	if (fread(r->data + extra, 1, size, f) != size) {
		snprintf(g->problem, sizeof(g->problem), "the .neo file is shorter than its header says");
		return false;
	}
	return true;
}

bool neoFileLoad(struct NeoGame* g, const char* path) {
	memset(g, 0, sizeof(*g));
	g->cart = NEO_CART_ROM;
	FILE* f = fopen(path, "rb");
	if (!f) {
		snprintf(g->problem, sizeof(g->problem), "the .neo file couldn't be read");
		return false;
	}
	uint8_t header[4096];
	bool ok = fread(header, 1, sizeof(header), f) == sizeof(header) && !memcmp(header, "NEO\x01", 4);
	if (!ok) {
		snprintf(g->problem, sizeof(g->problem), "this isn't a .neo file (its header is wrong)");
	}
	uint32_t const p = le32(header + 4), s = le32(header + 8), m = le32(header + 12), v1 = le32(header + 16),
		v2 = le32(header + 20), c = le32(header + 24), ngh = le32(header + 40);
	for (size_t i = 0; ok && i < sizeof(protectedBoards) / sizeof(protectedBoards[0]); i++) {
		if (ngh == protectedBoards[i]) {
			snprintf(g->problem, sizeof(g->problem), "the .neo file is for cartridge %03x, whose board arqNEO plays only from MAME's sets so far", ngh);
			ok = false;
		}
	}
	if (ok && (p < 0x100 || p > 0x1000000 || s > 0x100000 || m > 0x100000 || v1 > 0x4000000 || v2 > 0x4000000 || c > 0x8000000)) {
		snprintf(g->problem, sizeof(g->problem), "the .neo file's sizes are out of range");
		ok = false;
	}
	// The M region as MAME lays it out: the first 64 KB, then all of it.
	ok = ok && readRegion(g, f, NEO_R_P, p, 0) && readRegion(g, f, NEO_R_S, s, 0) && readRegion(g, f, NEO_R_M, m, 0x10000) &&
		readRegion(g, f, NEO_R_V1, v1, 0) && (!v2 || readRegion(g, f, NEO_R_V2, v2, 0)) && readRegion(g, f, NEO_R_C, c, 0);
	fclose(f);
	if (!ok) {
		char why[sizeof(g->problem)];
		memcpy(why, g->problem, sizeof(why));
		neoGameFree(g);
		memcpy(g->problem, why, sizeof(why));
		return false;
	}
	memcpy(g->region[NEO_R_M].data, g->region[NEO_R_M].data + 0x10000, m < 0x10000 ? m : 0x10000);
	return true;
}
