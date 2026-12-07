/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// neorun runs a cartridge without a frontend:
//
//   neorun [-f frames] [-aes] [-bios n] [-system folder] [-q] game.zip|game.neo
//
// It loads the cartridge as the core does (a set's zip with its parent's beside it, or a .neo file) and
// the BIOS (beside it, or in the system folder), prints the board and each region with its size and
// CRC-32 (not with -q), runs the frames asked for (none by default) and prints a hash of the last
// frame's picture and of all the sound. -aes plays it on the AES; -bios picks the BIOS by its index in
// neoBiosFiles (src/sets.inc).

#include "neo.h"
#include "miniz.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char** argv) {
	static const char usage[] = "usage: neorun [-f frames] [-aes] [-bios n] [-system folder] [-q] game.zip|game.neo\n";
	long frames = 0;
	const char* path = NULL;
	bool quiet = false;
	struct NeoConfig config = {NEO_SYSTEM_MVS, -1, NULL};
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-f") && i + 1 < argc) {
			frames = strtol(argv[++i], NULL, 0);
		} else if (!strcmp(argv[i], "-aes")) {
			config.system = NEO_SYSTEM_AES;
		} else if (!strcmp(argv[i], "-bios") && i + 1 < argc) {
			config.bios = (int) strtol(argv[++i], NULL, 0);
		} else if (!strcmp(argv[i], "-system") && i + 1 < argc) {
			config.systemFolder = argv[++i];
		} else if (!strcmp(argv[i], "-q")) {
			quiet = true;
		} else if (argv[i][0] != '-' && !path) {
			path = argv[i];
		} else {
			fprintf(stderr, "%s", usage);
			return 2;
		}
	}
	if (!path) {
		fprintf(stderr, "%s", usage);
		return 2;
	}
	char problem[1024];
	if (!neoLoad(path, &config, problem, sizeof(problem))) {
		fprintf(stderr, "neorun: %s\n", problem);
		return 1;
	}
	char board[64];
	printf("board: %s%s\n", neoCartName(neoGame.cart, board, sizeof(board)), neoGame.set && neoGame.set->parent ? ", a clone" : "");
	printf("BIOS: %s\n", neoBios.main ? neoBios.main->label : "the set's own");
	if (problem[0]) {
		printf("note: %s\n", problem);
	}
	if (neoGame.badDumps) {
		printf("note: %d of its files are dumps MAME marks as bad\n", neoGame.badDumps);
	}
	for (int r = 0; r < NEO_REGIONS && !quiet; r++) {
		if (neoGame.region[r].data) {
			printf("region %-12s 0x%07x bytes, crc %08x\n", neoRegionNames[r], neoGame.region[r].size,
				(uint32_t) mz_crc32(MZ_CRC32_INIT, neoGame.region[r].data, neoGame.region[r].size));
		}
	}
	uint32_t sound = 0;
	for (long f = 0; f < frames; f++) {
		neoRunFrame();
		sound = (uint32_t) mz_crc32(sound, (const uint8_t*) neoAudio, neoAudioCount * 2 * sizeof(int16_t));
	}
	if (frames > 0) {
		printf("%ld frames: picture %08x, sound %08x\n", frames, (uint32_t) mz_crc32(MZ_CRC32_INIT, (const uint8_t*) neoVideo, sizeof(neoVideo)), sound);
	}
	neoUnload();
	return 0;
}
