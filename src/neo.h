/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// arqNEO's machine: SNK's Neo Geo, as the MVS arcade board or the AES console (docs/PLAN.md).

#ifndef ARQ_NEO_H
#define ARQ_NEO_H

#include "bios.h"
#include "sets.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ARQ_NEO_VERSION "0.1"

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
	uint8_t joypad[2];  // NEO_UP... a player, set while held
	uint8_t start, select;  // bit 0 player 1, bit 1 player 2
	uint8_t coin;       // bits 0-3: the MVS's coin slots 1 to 4
	uint8_t service, test;  // the MVS's service coin and test button
	uint8_t dip;        // the MVS's DIP switches, a bit set for a switch on
};
extern struct NeoInput neoInput;

extern struct NeoGame neoGame;
extern struct NeoBios neoBios;

struct NeoConfig {
	int system;                // enum NeoSystem
	int bios;                  // an index into neoBiosFiles, -1 for the system's first
	const char* systemFolder;  // where the BIOS zips are when they aren't beside the game; NULL for none
};

// Loads the cartridge at path (a set's zip, or a .neo file) and the system's BIOS; false with the reason
// in problem. On success problem holds anything odd about them, or nothing.
bool neoLoad(const char* path, const struct NeoConfig* config, char* problem, size_t size);
void neoUnload(void);
void neoPower(void);
void neoRunFrame(void);

// What a game keeps: the MVS's battery-backed RAM (64 KB, 16-bit words in the host's byte order) and
// the memory card (2 KB) after it. A frontend reads and writes it in place.
enum { NEO_SAVE_SIZE = 0x10000 + 0x800 };
uint8_t* neoSaveData(void);
// The memory card in its slot, or taken out.
void neoCardInsert(bool inserted);
// The MVS's calendar: the time it keeps (the weekday 0 for Sunday). Kept across neoLoad and neoPower.
void neoClockSet(int year, int month, int day, int weekday, int hour, int minute, int second);

size_t neoStateSize(void);
void neoStateSave(void* data);
bool neoStateLoad(const void* data, size_t size);

#endif
