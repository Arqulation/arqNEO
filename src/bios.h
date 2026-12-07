/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The system's own ROMs, from MAME's BIOS zips: neogeo.zip for the MVS (the main BIOS, the Z80's
// sm1, the fix layer's sfix and the sprites' zoom table 000-lo), aes.zip for the AES (the main BIOS
// and 000-lo; the AES has no sm1 or sfix, and plays the cartridge's).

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
	char problem[512];  // why they didn't load, or what was odd about it
};

// Loads the system's ROMs: from the zip beside the game, or else from systemFolder (NULL for none).
// choice is an index into neoBiosFiles of that system's, -1 for the first (MAME's default). With
// needMain false (the set brings its own main BIOS) that one isn't loaded. When the BIOS chosen isn't
// found another of the system's is taken, and problem says so. False with the reason in problem.
bool neoBiosLoad(struct NeoBios* b, int system, int choice, bool needMain, const char* gamePath, const char* systemFolder);
void neoBiosFree(struct NeoBios* b);

#endif
