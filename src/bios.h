/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The system's own ROMs, from MAME's BIOS zips: neogeo.zip for the MVS (the main BIOS, the Z80's
// sm1, the fix layer's sfix and the sprites' zoom table 000-lo), aes.zip for the AES (the main BIOS
// and 000-lo; the AES has no sm1 or sfix, and plays the cartridge's), neocd.zip and neocdz.zip for the
// Neo Geo CD (the main BIOS; 000-lo from them or neogeo.zip).

#ifndef ARQ_NEO_BIOS_H
#define ARQ_NEO_BIOS_H

#include "sets.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
	NEO_SM1_SIZE = 0x20000,
	NEO_SFIX_SIZE = 0x20000,
	NEO_ZOOM_SIZE = 0x20000,
};

struct NeoBios {
	const struct NeoBiosFile* main;  // the main BIOS loaded, NULL when the set brings its own
	uint8_t* rom;                    // it, as 16-bit words in the host's order
	uint32_t romSize;
	uint8_t* sm1;   // the MVS's
	uint8_t* sfix;  // the MVS's
	uint8_t* zoom;
	bool universe;  // the Neo Geo CD's is the Universe BIOS
	char problem[512];  // why they didn't load, or what was odd about it
};

// Loads the system's ROMs: from the zip beside the game, or else from systemFolder (NULL for none).
// choice is an index into neoBiosFiles of that system's, -1 for the first (MAME's default). With
// needMain false (the set brings its own main BIOS) that one isn't loaded. When the BIOS chosen isn't
// found another of the system's is taken, and problem says so. False with the reason in problem.
bool neoBiosLoad(struct NeoBios* b, int system, int choice, bool needMain, const char* gamePath, const char* systemFolder);
void neoBiosFree(struct NeoBios* b);

// The Neo Geo CD's: its BIOS and 000-lo. The BIOS is the model's (enum NeoCdModel): front-sp1.bin or
// top-sp1.bin from neocd.zip, neocd.bin from neocdz.zip, or with universe the Universe BIOS's CD
// version (the CDZ's) from neocdz.zip; or loose, in the system folder or its folder neocd, by MAME's
// names or other emulators' (their copies with each word's bytes the other way round, or patched). A
// BIOS is known by what's in it, not its name. When the model's isn't found another's is taken, model
// says which, and problem says so. 000-lo from those zips or neogeo.zip, or loose as 000-lo.lo or as
// ng-lo.rom (its 64 KB, twice over). False with the reason in problem.
bool neoCdBiosLoad(struct NeoBios* b, int* model, bool universe, const char* gamePath, const char* systemFolder);

#endif
