/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The header: "NEO" and 1; then, as 32-bit little-endian numbers, the sizes of the P, S, M, V1, V2 and C
// ROMs at 4 to 24 (V2 0 when the cartridge has one bus for both kinds of sample), the year at 28, the
// genre at 32, the screenshot at 36 and the cartridge number (NGH, its digits as hex digits) at 40; the
// name at 44 (33 bytes) and the maker at 77 (17 bytes). The ROMs follow from 4096, in that order. The
// P ROM's words are stored low byte first, as in MAME's files. The ROMs are decrypted, laid out as the
// board's chips leave them (as MAME's regions are once it has decrypted them), so all that's left is to
// know the board, for what it does while the game runs: by the program where it's one of MAME's sets'
// (which tells its controls too), or by the cartridge number.
//
// Checked with files neorun -neo writes, not with one TerraOnion's tool made (docs/OPEN-QUESTIONS.md).

#include "neofile.h"

#include "decrypt.h"
#include "miniz.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "neofile.inc"  // knownPrograms: each MAME set's program as its board leaves it, by CRC-32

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

// A byte of the program at the 68000's address.
static unsigned programByte(const struct NeoGame* g, uint32_t address) {
	const struct NeoRegionData* const p = &g->region[NEO_R_P];
	uint16_t word = 0;
	if (address < p->size) {
		memcpy(&word, p->data + (address & ~1u), 2);
	}
	return (address & 1) ? word & 0xff : word >> 8;
}

// The board of a cartridge whose program isn't one of MAME's sets' (a hack, or a file laid out otherwise),
// by the cartridge number in its header and, where a number has boards of more than one kind, by bytes of
// the program: Geolith's tests (geo_neo.c). The ROMs are decrypted, so only what the board does while the
// game runs matters: of the boards with the same chips and fix layer banks, any will do.
static int boardByNumber(struct NeoGame* g, uint32_t ngh) {
	uint32_t const p = g->region[NEO_R_P].size;
	switch (ngh) {
	case 0x008: return NEO_CART_CMC50_008;
	case 0x047: case 0x052: return NEO_CART_CT0;
	case 0x070: return NEO_CART_CMC42_070;
	case 0x152: return NEO_CART_CMC42_152;
	case 0x242: return NEO_CART_OVERLAY_242;
	case 0x250: return NEO_CART_CHALLENGE_250;
	case 0x151: case 0x251: return p > 0x500000 ? NEO_CART_SMA_251 : NEO_CART_ROM;
	case 0x252: return NEO_CART_CMC42_252;
	case 0x253:
		switch (programByte(g, 0xfe481)) {
		case 0x9f: return NEO_CART_SMA_253_AES;
		case 0x41: return NEO_CART_SMA_253;
		default: return NEO_CART_ROM;
		}
	case 0x254: return NEO_CART_CMC42_254;
	case 0x255: return NEO_CART_CMC42_255;
	case 0x256: return p <= 0x500000 ? NEO_CART_CMC42_256 : programByte(g, 0x141) == 0x33 ? NEO_CART_SMA_256_ALT : NEO_CART_SMA_256;
	case 0x257: return p > 0x500000 ? NEO_CART_SMA_257 : NEO_CART_CMC50_257;
	case 0x259: return NEO_CART_CMC42_259;
	case 0x260: return NEO_CART_CMC42_260;
	case 0x261: return NEO_CART_CMC42_261;
	case 0x262: return NEO_CART_CMC50_262;
	case 0x263: return programByte(g, 0x809) == 0x0c ? NEO_CART_ROM : NEO_CART_PCM2_263;
	case 0x264: return NEO_CART_PCM2_264;
	case 0x266: return programByte(g, 0x500088) == 0x22 ? NEO_CART_BOOT_04 : NEO_CART_K2K2_266;
	case 0x267: return NEO_CART_PCM2_267;
	case 0x268:
		return programByte(g, 0x26b) == 0xb9 ? NEO_CART_BOOT_23 : programByte(g, 0x267) == 0x4f ? NEO_CART_PVC_268 : NEO_CART_ROM;
	case 0x269:
		return programByte(g, 0x2f8f) != 0xc0 ? NEO_CART_ROM : programByte(g, 0x3d25) == 0xc4 ? NEO_CART_PVC_269 : NEO_CART_BOOT_05;
	case 0x270: return NEO_CART_K2K2_270;
	case 0x271: return programByte(g, 0x689) == 0x10 ? NEO_CART_BOOT_13 : programByte(g, 0xc1) == 0x02 ? NEO_CART_BOOT_12 : NEO_CART_PVC_271;
	case 0x272: return NEO_CART_K2K2_272;
	case 0x275:
		// (0x0d where the chip's patches are in the file, as MAME has them)
		return programByte(g, 0x125) == 0x00 || (programByte(g, 0x124) == 0x00 && programByte(g, 0x125) == 0x0d) ? NEO_CART_BOOT_26 : NEO_CART_ROM;
	case 0x3e7: case 0x999: return NEO_CART_ROM_RAM;  // (written as hex or as decimal)
	case 0x5003: return programByte(g, 0x30d9) == 0x03 ? NEO_CART_ROM : NEO_CART_BOOT_01;
	case 0xfecd: case 0xfedc: return NEO_CART_BOOT_27;
	default: return NEO_CART_ROM;
	}
}

// And its controls.
static int controlsByNumber(uint32_t ngh) {
	switch (ngh) {
	case 0x027: case 0x036: case 0x048: return NEO_CONTROLS_MAHJONG;
	case 0x236: return NEO_CONTROLS_TRACKBALL;
	case 0x237: return NEO_CONTROLS_DIAL;
	case 0x3e7: case 0x999: return NEO_CONTROLS_PANEL;
	default: return NEO_CONTROLS_JOYSTICK;
	}
}

// The set with that program, or NULL.
static const struct NeoSet* knownSet(uint32_t crc, uint32_t size) {
	for (size_t i = 0; i < sizeof(knownPrograms) / sizeof(knownPrograms[0]); i++) {
		if (knownPrograms[i].program != crc || knownPrograms[i].size != size) {
			continue;
		}
		for (int n = 0; n < NEO_SET_COUNT; n++) {
			if (neoSets[n].name == knownPrograms[i].set) {
				return &neoSets[n];
			}
		}
	}
	return NULL;
}

// The same for a file without the blank end of the set's program (TerraOnion's tool leaves it out), put back.
static const struct NeoSet* trimmedSet(struct NeoRegionData* p) {
	enum { STEP = 0x80000, MOST = 0x900000 };
	static const uint8_t blanks[2] = {0xff, 0x00};
	for (int b = 0; b < 2; b++) {
		uint8_t blank[0x1000];
		memset(blank, blanks[b], sizeof(blank));
		mz_ulong crc = mz_crc32(MZ_CRC32_INIT, p->data, p->size);
		for (uint32_t size = p->size; size < MOST;) {
			uint32_t const n = sizeof(blank) - size % sizeof(blank);
			crc = mz_crc32(crc, blank, n);
			size += n;
			const struct NeoSet* const set = size % STEP ? NULL : knownSet((uint32_t) crc, size);
			uint8_t* const data = set ? realloc(p->data, size) : NULL;
			if (data) {
				memset(data + p->size, blanks[b], size - p->size);
				p->data = data;
				p->size = size;
				return set;
			}
		}
	}
	return NULL;
}

static void pickBoard(struct NeoGame* g, uint32_t ngh) {
	struct NeoRegionData* const p = &g->region[NEO_R_P];
	g->set = knownSet((uint32_t) mz_crc32(MZ_CRC32_INIT, p->data, p->size), p->size);
	if (!g->set) {
		g->set = trimmedSet(p);
	}
	g->cart = g->set ? g->set->cart : (uint8_t) boardByNumber(g, ngh);
	g->controls = (uint8_t) (g->set ? g->set->controls : controlsByNumber(ngh));
	struct NeoRegionData* const s = &g->region[NEO_R_S];
	const struct NeoRegionData* const c = &g->region[NEO_R_C];
	if (g->cart == NEO_CART_BOOT_04 && s->size && c->size >= s->size) {
		neoCmcFix(c->data, c->size, s->data, s->size);  // TerraOnion's tool gets this one's wrong (Geolith's note)
	}
}

bool neoFileLoad(struct NeoGame* g, const char* path) {
	memset(g, 0, sizeof(*g));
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
	pickBoard(g, ngh);
	return true;
}
