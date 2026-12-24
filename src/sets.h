/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The cartridge sets arqNEO knows, and a set loaded from its zip (and its parent's) into the regions its
// board reads. The table is src/sets.inc, made by tools/mksets.py from MAME 0.289's ROM lists.

#ifndef ARQ_NEO_SETS_H
#define ARQ_NEO_SETS_H

#include "carts.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// A cartridge's memories, as MAME names its regions.
enum NeoRegion {
	NEO_R_P,        // the 68000's program (P ROMs), as 16-bit words in the host's byte order
	NEO_R_S,        // the fix layer's tiles (S ROM)
	NEO_R_M,        // the Z80's program (M1 ROM), its first 64 KB again after itself as MAME lays it out
	NEO_R_MCRYPT,   // an encrypted M1 ROM, before decryption makes NEO_R_M of it
	NEO_R_V1,       // ADPCM-A samples (V ROMs)
	NEO_R_V2,       // ADPCM-B samples, where the cartridge has a bus of their own
	NEO_R_C,        // the sprites' tiles (C ROMs), each pair interleaved a byte at a time
	NEO_R_SETBIOS,  // a BIOS the set brings itself, 16-bit words as NEO_R_P
	NEO_R_MCU,      // a microcontroller's program on the few sets that have one
	NEO_R_PLD,      // a logic device's dump (kept, not used)
	NEO_R_HD64180,  // the program of a board's own HD64180
	NEO_REGIONS
};

// The most of one kind of ROM a cartridge has, and so the largest region: 128 MB (the C ROMs', a
// sprite's tile number being 20 bits). A set loaded by its files' names is held to it.
enum { NEO_PART_MAX = 0x8000000 };

enum NeoStepOp {
	NEO_STEP_REGION,    // a region of `length` bytes, filled with `flags`
	NEO_STEP_LOAD,      // `length` bytes of a file (of `fileSize` bytes in all) into the last region made
	NEO_STEP_CONTINUE,  // the same file's next `length` bytes, at `offset`
	NEO_STEP_RELOAD,    // the same file's first `length` bytes again, at `offset`
	NEO_STEP_IGNORE,    // the same file's next `length` bytes passed over
	NEO_STEP_FILL,      // `length` bytes at `offset` set to the value in `crc`
	NEO_STEP_COPY,      // `length` bytes from region `flags` at offset `crc`, to `offset`
	NEO_STEP_BIOS,      // a BIOS the set offers: the file `name`/`crc` of `length` bytes, named neoBiosLabels[offset]
};

enum {
	NEO_ROM_SWAP = 1 << 0,     // each group's bytes reversed
	NEO_ROM_NODUMP = 1 << 1,   // never read out of a board: nothing to load
	NEO_ROM_BADDUMP = 1 << 2,  // MAME marks the dump as known to be bad
};

// A step of a set's loading, as MAME lists its ROMs. A file's `length` bytes go to `offset` in the
// region, `group` bytes at a time with `skip` bytes passed over after each group.
struct NeoStep {
	uint8_t op, region;
	uint32_t name;  // the CRC-32 of the file's name, in lower case
	uint32_t crc;
	uint32_t offset, length;
	uint32_t fileSize;
	uint8_t group, skip;
	uint8_t flags;
};

// The controls a set's cabinet has.
enum NeoControls {
	NEO_CONTROLS_JOYSTICK,      // a joystick and four buttons a player
	NEO_CONTROLS_MAHJONG,       // the mahjong panel
	NEO_CONTROLS_FOUR_PLAYERS,  // the four-player extension board
	NEO_CONTROLS_DIAL,          // a dial a player
	NEO_CONTROLS_TRACKBALL,     // a trackball, with the set's own BIOS
	NEO_CONTROLS_PANEL,         // a panel of its own, read through the cartridge
};

enum {
	NEO_SET_MEMCARD = 1 << 0,      // the board has the memory card slot
	NEO_SET_MONO = 1 << 1,         // mono sound
	NEO_SET_JAPAN_BIOS = 1 << 2,   // MAME starts it with a Japanese BIOS (for its controls in the BIOS's menus)
	NEO_SET_NOT_WORKING = 1 << 3,  // MAME 0.289 marks it not working
};

struct NeoSet {
	uint32_t name;    // the CRC-32 of the set's name, in lower case
	uint32_t parent;  // the same of its parent's, 0 for none
	uint8_t cart;     // enum NeoCart
	uint8_t controls;
	uint16_t flags;
	uint16_t first, count;  // its steps
};

enum NeoSystem { NEO_SYSTEM_MVS, NEO_SYSTEM_AES };

// A BIOS MAME lists for the MVS (in neogeo.zip) or the AES (aes.zip).
struct NeoBiosFile {
	uint8_t system;
	const char* key;    // MAME's name for it (the BIOS option's value)
	const char* label;
	uint32_t name, crc, size;
};

#include "sets.inc"

enum {
	NEO_SET_COUNT = sizeof(neoSets) / sizeof(neoSets[0]),
	NEO_BIOS_COUNT = sizeof(neoBiosFiles) / sizeof(neoBiosFiles[0]),
};

struct NeoRegionData {
	uint8_t* data;
	uint32_t size;
};

struct NeoGame {
	const struct NeoSet* set;  // NULL for a cartridge that isn't one of them
	uint8_t cart;              // enum NeoCart
	uint8_t controls;          // enum NeoControls, where set is NULL
	struct NeoRegionData region[NEO_REGIONS];
	int badDumps;  // files loaded that MAME marks as bad dumps
	int renamed;   // files found by their name whose CRC differs from MAME's
	char problem[512];  // why it didn't load, or what was odd about it
};

// Loads the set whose zip is at path, finding its parent's zip in the same folder, and decrypts what
// its cartridge has encrypted (src/carts.c). False with the reason in g->problem.
bool neoGameLoad(struct NeoGame* g, const char* path);
void neoGameFree(struct NeoGame* g);
// The set whose zip has this name (a path; the folders and .zip are dropped), NULL for none.
const struct NeoSet* neoSetByName(const char* path);
// The set whose files are in the zip, by their CRCs; its name decides between sets with the same files and
// in a zip of several versions. A clone's parent's zip is looked for beside it. NULL when it isn't one.
// With another name, only some of a set's files and others besides (a hack) it gives that set, but
// neoGameLoad then goes by the files' names.
const struct NeoSet* neoSetIn(const char* path);
// The CRC-32 of a name in lower case, as tools/mksets.py keeps names.
uint32_t neoNameCrc(const char* name, size_t n);
extern const char* const neoRegionNames[NEO_REGIONS];

#endif
