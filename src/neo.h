/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// arqNEO's machine: SNK's Neo Geo, as the MVS arcade board or the AES console. So far a cartridge set
// and the system's BIOS are loaded and checked, and a frame is black and silent: the board comes next
// (docs/PLAN.md).

#ifndef ARQ_NEO_H
#define ARQ_NEO_H

#include "bios.h"
#include "sets.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ARQ_NEO_VERSION "0.1"

// The picture: 320x224 of a 384x264 field at a 6 MHz pixel clock (the 24 MHz crystal divided by 4).
enum {
	NEO_VIDEO_WIDTH = 320,
	NEO_VIDEO_HEIGHT = 224,
	NEO_AUDIO_RATE = 44100,
};
#define NEO_FRAME_RATE (6000000.0 / (384.0 * 264.0))

extern uint32_t neoVideo[NEO_VIDEO_WIDTH * NEO_VIDEO_HEIGHT];  // XRGB8888
extern int16_t neoAudio[2 * 1024];  // stereo pairs
extern unsigned neoAudioCount;      // pairs in neoAudio this frame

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

size_t neoStateSize(void);
void neoStateSave(void* data);
bool neoStateLoad(const void* data, size_t size);

#endif
