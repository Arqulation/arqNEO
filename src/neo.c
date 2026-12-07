/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "neo.h"
#include "neofile.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

uint32_t neoVideo[NEO_VIDEO_WIDTH * NEO_VIDEO_HEIGHT];
int16_t neoAudio[2 * 1024];
unsigned neoAudioCount;
struct NeoGame neoGame;
struct NeoBios neoBios;

// The state saved: so far the frame count and the fraction of a sample the frames have left over (the
// board's own state isn't saved yet).
static struct {
	uint64_t frames;
	double audioCarry;
} state;

static bool isNeoFile(const char* path) {
	size_t const n = strlen(path);
	return n > 4 && !strcasecmp(path + n - 4, ".neo");
}

bool neoLoad(const char* path, const struct NeoConfig* config, char* problem, size_t size) {
	neoUnload();
	bool const loaded = isNeoFile(path) ? neoFileLoad(&neoGame, path) : neoGameLoad(&neoGame, path);
	if (!loaded) {
		snprintf(problem, size, "%s", neoGame.problem);
		neoGameFree(&neoGame);
		return false;
	}
	bool const ownBios = neoGame.region[NEO_R_SETBIOS].data != NULL;
	if (!neoBiosLoad(&neoBios, config->system, config->bios, !ownBios, path, config->systemFolder)) {
		snprintf(problem, size, "%s", neoBios.problem);
		neoUnload();
		return false;
	}
	snprintf(problem, size, "%s%s%s", neoGame.problem, *neoGame.problem && *neoBios.problem ? "; " : "", neoBios.problem);
	neoPower();
	return true;
}

void neoUnload(void) {
	neoGameFree(&neoGame);
	neoBiosFree(&neoBios);
}

void neoPower(void) {
	memset(&state, 0, sizeof(state));
	memset(neoVideo, 0, sizeof(neoVideo));
	neoAudioCount = 0;
}

void neoRunFrame(void) {
	state.frames++;
	// A frame's samples, the fractions carried over so that every second has its 44100.
	state.audioCarry += NEO_AUDIO_RATE / NEO_FRAME_RATE;
	neoAudioCount = (unsigned) state.audioCarry;
	state.audioCarry -= neoAudioCount;
	memset(neoAudio, 0, neoAudioCount * 2 * sizeof(int16_t));
}

size_t neoStateSize(void) {
	return sizeof(state);
}

void neoStateSave(void* data) {
	memcpy(data, &state, sizeof(state));
}

bool neoStateLoad(const void* data, size_t size) {
	if (size < sizeof(state)) {
		return false;
	}
	memcpy(&state, data, sizeof(state));
	return true;
}
