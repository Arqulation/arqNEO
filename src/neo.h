/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// arqNEO's machine: SNK's Neo Geo, as the MVS arcade board, the AES console or the Neo Geo CD
// (docs/PLAN.md).

#ifndef ARQ_NEO_H
#define ARQ_NEO_H

#include "bios.h"
#include "sets.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ARQ_NEO_VERSION "1.6"

// The picture: 320x224 of a 384x264 field at a 6 MHz pixel clock (the 24 MHz crystal divided by 4).
// The sound at the YM2610's own rate: its 8 MHz clock over 144.
enum {
	NEO_VIDEO_WIDTH = 320,
	NEO_VIDEO_HEIGHT = 224,
	NEO_AUDIO_MAX = 2048,  // stereo pairs a frame can hold
};
#define NEO_FRAME_RATE (6000000.0 / (384.0 * 264.0))
#define NEO_AUDIO_RATE (8000000.0 / 144.0)

extern uint32_t neoVideo[NEO_VIDEO_WIDTH * NEO_VIDEO_HEIGHT];  // XRGB8888
extern int16_t neoAudio[2 * NEO_AUDIO_MAX];  // stereo pairs
extern unsigned neoAudioCount;               // pairs in neoAudio this frame

// What the player does, set by the frontend before each frame.
enum {
	NEO_UP = 1 << 0, NEO_DOWN = 1 << 1, NEO_LEFT = 1 << 2, NEO_RIGHT = 1 << 3,
	NEO_A = 1 << 4, NEO_B = 1 << 5, NEO_C = 1 << 6, NEO_D = 1 << 7,
};
struct NeoInput {
	uint8_t joypad[4];  // NEO_UP... a player, set while held (players 3 and 4: the four-player board's)
	uint8_t start, select;  // bit n player n + 1 (on a multi-slot MVS, select 1 and 2 are its next and
	                        // previous game buttons)
	uint8_t coin;       // bits 0-3: the MVS's coin slots 1 to 4
	uint8_t service, test;  // the MVS's service coin and test button
	uint8_t dip;        // the MVS's DIP switches, a bit set for a switch on
	uint8_t panel;      // NEO_PANEL_*: the buttons of a board's own panel
	uint32_t mahjong;   // NEO_MJ_*: the mahjong panel's keys, set while held
	uint8_t dial[2];    // each player's dial: a count that goes up as it turns right, wrapping
	uint8_t trackball[2];  // the trackball's x and y: counts that go up as it rolls right and down
};
enum { NEO_PANEL_MENU = 1 << 0, NEO_PANEL_CLEAR = 1 << 1, NEO_PANEL_HOPPER = 1 << 2 };
// The mahjong panel's keys: three rows of the board's, A-G, H-N and the calls.
enum {
	NEO_MJ_A = 1 << 0, NEO_MJ_B = 1 << 1, NEO_MJ_C = 1 << 2, NEO_MJ_D = 1 << 3, NEO_MJ_E = 1 << 4,
	NEO_MJ_F = 1 << 5, NEO_MJ_G = 1 << 6,
	NEO_MJ_H = 1 << 8, NEO_MJ_I = 1 << 9, NEO_MJ_J = 1 << 10, NEO_MJ_K = 1 << 11, NEO_MJ_L = 1 << 12,
	NEO_MJ_M = 1 << 13, NEO_MJ_N = 1 << 14,
	NEO_MJ_PON = 1 << 16, NEO_MJ_CHI = 1 << 17, NEO_MJ_KAN = 1 << 18, NEO_MJ_RON = 1 << 19,
	NEO_MJ_REACH = 1 << 20,
};
extern struct NeoInput neoInput;

extern struct NeoGame neoGame;
extern struct NeoBios neoBios;

enum { NEO_SLOTS_MAX = 6 };

// The Neo Geo CD's models: the front loader, the top loader and the CDZ (whose drive reads data at
// double speed); and the nationality its jumpers give it.
enum NeoCdModel { NEO_CD_FRONT, NEO_CD_TOP, NEO_CD_Z };
enum NeoCdRegion { NEO_REGION_JAPAN, NEO_REGION_USA, NEO_REGION_EUROPE };

struct NeoConfig {
	int system;                // enum NeoSystem (a disc plays on the Neo Geo CD whatever this is)
	int bios;                  // an index into neoBiosFiles, -1 for the system's first
	const char* systemFolder;  // where the BIOS zips are when they aren't beside the game; NULL for none
	int cdModel;               // enum NeoCdModel
	int cdRegion;              // enum NeoCdRegion
	bool cdUniverse;           // the Universe BIOS's CD version, on the CDZ, when it's found
	const char* discImage;     // the image of a disc whose archive is open (Arqulators' archive.h), read in place
	                           // of the path, beside which the BIOS is still looked for; NULL to read the path
};

// Loads the cartridge at path (a set's zip, or a .neo file) and the system's BIOS; false with the reason
// in problem. On success problem holds anything odd about them, or nothing.
//
// Or a multi-slot MVS's cartridges: path a list (a text file ending .mvs) of up to NEO_SLOTS_MAX sets'
// zips or .neo files, one a line, in slot order (a path relative to the list's folder or absolute; blank
// lines and those starting with # skipped). The board is the smallest with that many slots (2, 4 or 6),
// the system the MVS (an AES config is refused), and the controls the first set's. A set that brings its
// own BIOS needs a board to itself.
bool neoLoad(const char* path, const struct NeoConfig* config, char* problem, size_t size);
// Whether path is a multi-slot list (by its name), for a frontend to pick the MVS before neoLoad.
bool neoIsSlotList(const char* path);
// Whether path is a disc, which neoLoad plays on the Neo Geo CD: a .cue, .chd, .ccd, .iso, .mds, .ecm or
// .m3u; a .zip with one of those in it (a cartridge set's holds ROMs only); or any .7z (a set is never one).
bool neoIsDisc(const char* path);
// Whether the loaded game is a disc.
bool neoIsCd(void);
// The Neo Geo CD's drive reading data this many times faster than its own (1, as at load: the CDZ's
// double speed, the others' single), CD audio as it is. Kept across neoLoad; not in a save state.
void neoCdSpeed(unsigned times);
// The loaded board's slots: 1 for a one-slot board (the AES's too), 2, 4 or 6.
int neoSlots(void);
// The cabinet's displays as the BIOS last set them: the credits of players 1 and 2 (two BCD digits each, a
// digit past 9 being dark) and the marquee's lit panel (the slot, from 1). None on an AES or a disc.
enum { NEO_DISPLAY_CREDITS1, NEO_DISPLAY_CREDITS2, NEO_DISPLAY_MARQUEE, NEO_DISPLAYS };
bool neoDisplays(uint8_t values[NEO_DISPLAYS]);
// Draws them over the bottom of the picture (neoVideo), inside a border of these many pixels cropped off.
void neoDrawDisplays(unsigned sides, unsigned lines);
void neoUnload(void);
// For comparisons with MAME (tools/mamecmp.sh): from the next neoPower the board starts as MAME's does,
// the 68000 running at once with the LSPC's count of lines at 0x1f0, and keeps MAME's ways where they
// part from the LSPC's netlist: no hold of /RESET at power and no restart of the LSPC's counters when it
// lets go, the count of lines read as changing at a line's start, the auto animation stepped at the
// sync, and the 68000's RESET instruction doing nothing. Off by default; kept across neoLoad.
void neoTimingLikeMame(bool on);
void neoPower(void);
// A frame: up to the start of the next vertical blank, so each is a whole picture of 264 lines. When
// /RESET lets go the LSPC's counters start again, and that frame runs on to their first vertical blank,
// 240 lines later, and the next is 256 lines.
void neoRunFrame(void);
// The controls the loaded game's cabinet has (enum NeoControls): the set's on the MVS; on the AES, whose
// two ports take joysticks or the mahjong panel, a mahjong set's panel on port 1 and joysticks for the
// rest.
int neoControls(void);
// The DIP switches the game's cabinet is set up with, a bit set for a switch on (bit 0 switch 1): a
// mahjong cabinet's switch 3, the four-player board's switch 2, as MAME sets them.
uint8_t neoCabinetSwitches(void);

// What a game keeps: the MVS's battery-backed RAM (64 KB, 16-bit words in the host's byte order), the
// memory card (2 KB) after it, and on the boards that have it the cartridge's own battery-backed RAM
// (8 KB, words as the first) after that; on a multi-slot board, 8 KB for each slot in turn up to the
// last whose cartridge has it. The Neo Geo CD's: its internal memory card (8 KB, a byte each). A
// frontend reads and writes it in place.
uint8_t* neoSaveData(void);
size_t neoSaveSize(void);
// The memory card in its slot, or taken out.
void neoCardInsert(bool inserted);
// The MVS's calendar: the time it keeps (the weekday 0 for Sunday). Kept across neoLoad and neoPower.
void neoClockSet(int year, int month, int day, int weekday, int hour, int minute, int second);

// How the board runs (enum NeoMode). Exact and Balanced run it all on one thread; Fast draws the picture
// on a thread of its own when threads is true. All three give the same pictures and sound. Kept across
// neoLoad.
enum NeoMode { NEO_MODE_EXACT, NEO_MODE_BALANCED, NEO_MODE_FAST };
void neoSetMode(int mode, bool threads);

// The 68000's RAM as it sees it: the work RAM (0x100000-0x1fffff, 64 KB mirrored) and the Neo Geo CD's
// program RAM (0x000000-0x1fffff, its work RAM the part at 0x100000). A byte at address, or false where
// there's no RAM there. For cheats and high-score tables.
bool neoPeek(uint32_t address, uint8_t* value);
bool neoPoke(uint32_t address, uint8_t value);
// The work RAM at 0x100000, 64 KB of 16-bit words in the host's byte order (the byte at an even address
// is a word's high byte), for a frontend to read and write in place; NULL without a game.
uint8_t* neoWorkRam(void);
// The Neo Geo CD's 2 MB of program RAM, as the work RAM is kept; NULL for a cartridge.
uint8_t* neoProgramRam(void);
// The 68000's clock, as a percentage of the board's 12 MHz (100, the default, and up): faster cuts a
// game's slowdown, and some games run too fast or go wrong for it. Not in a save state.
void neoCpuSpeed(unsigned percent);
// Drawing: no limit of 96 sprites a line (the chip has one; past it sprites go missing, which some games
// count on), and the sprites or the fix layer hidden. Kept across neoLoad; not in a save state.
void neoVideoOptions(bool noSpriteLimit, bool hideSprites, bool hideFix);

// Set for a frame that won't be seen (run-ahead's): the machine runs the same, and neoVideo isn't drawn.
extern bool neoPictureSkipped;
// The sound's parts left out of the mix (still played, so turning one back on is in step): NEO_MUTE_*.
enum { NEO_MUTE_FM = 1, NEO_MUTE_SSG = 2, NEO_MUTE_ADPCM_A = 4, NEO_MUTE_ADPCM_B = 8, NEO_MUTE_CD = 16 };
void neoSoundMute(unsigned mask);
size_t neoStateSize(void);
void neoStateSave(void* data);
// One only for neoStateLoad in this process, soon: a disc's is made much faster (src/cdquick.c), and can't
// be loaded once 32 more are made. The same size.
void neoStateSaveQuick(void* data);
bool neoStateLoad(const void* data, size_t size);

#endif
