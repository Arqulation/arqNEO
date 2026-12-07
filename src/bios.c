/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "bios.h"
#include "zip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The fixed files every MVS BIOS zip has, by MAME 0.289's CRCs (and their names' CRCs).
static const struct {
	uint32_t name, crc, size;
} sm1 = {0xff1083ae, 0x94416d67, NEO_SM1_SIZE}, sfix = {0x613cc47d, 0xc2ea0cfd, NEO_SFIX_SIZE},
  zoom = {0x47b57a2a, 0x5a86cff2, NEO_ZOOM_SIZE};

void neoBiosFree(struct NeoBios* b) {
	free(b->rom);
	free(b->sm1);
	free(b->sfix);
	free(b->zoom);
	memset(b, 0, sizeof(*b));
}

// The zip named so (its name's CRC) beside the game or in the system folder.
static bool openNamed(struct NeoZip* z, const char* name, const char* gamePath, const char* systemFolder) {
	char path[4096 + 256];
	uint32_t const crc = neoNameCrc(name, strlen(name));
	if (gamePath && neoZipFindBeside(gamePath, crc, path, sizeof(path)) && neoZipOpen(z, path)) {
		return true;
	}
	return systemFolder && *systemFolder && neoZipFindIn(systemFolder, crc, path, sizeof(path)) && neoZipOpen(z, path);
}

// A file by its CRC (its name only as a fallback), malloc'd; NULL for none.
static uint8_t* take(struct NeoZip* zips, int count, uint32_t crc, uint32_t name, uint32_t size) {
	int in = 0;
	bool renamed = false;
	int const at = neoZipFindFile(zips, count, crc, name, size, &in, &renamed);
	return at < 0 ? NULL : neoZipExtract(&zips[in], at, size);
}

bool neoBiosLoad(struct NeoBios* b, int system, int choice, bool needMain, const char* gamePath, const char* systemFolder) {
	memset(b, 0, sizeof(*b));
	// The AES's files are in aes.zip, but some keep them all in neogeo.zip: both are looked in.
	struct NeoZip zips[2];
	memset(zips, 0, sizeof(zips));
	const char* const first = system == NEO_SYSTEM_AES ? "aes" : "neogeo";
	openNamed(&zips[0], first, gamePath, systemFolder);
	if (system == NEO_SYSTEM_AES) {
		openNamed(&zips[1], "neogeo", gamePath, systemFolder);
	}
	if (!zips[0].open && !zips[1].open) {
		snprintf(b->problem, sizeof(b->problem), "the %s BIOS (%s.zip) wasn't found beside the game or in the system folder",
			system == NEO_SYSTEM_AES ? "AES" : "MVS", first);
		return false;
	}
	char missing[256] = "";
	if (needMain) {
		const struct NeoBiosFile* chosen = NULL;
		int n = 0;
		for (int i = 0; i < NEO_BIOS_COUNT; i++) {
			if (neoBiosFiles[i].system == system && (choice < 0 ? n == 0 : i == choice)) {
				chosen = &neoBiosFiles[i];
			}
			n += neoBiosFiles[i].system == system;
		}
		if (chosen && (b->rom = take(zips, 2, chosen->crc, chosen->name, chosen->size))) {
			b->main = chosen;
		}
		for (int i = 0; i < NEO_BIOS_COUNT && !b->rom; i++) {
			const struct NeoBiosFile* f = &neoBiosFiles[i];
			if (f->system == system && f != chosen && (b->rom = take(zips, 2, f->crc, f->name, f->size))) {
				b->main = f;
				snprintf(b->problem, sizeof(b->problem), "the BIOS chosen (%s) wasn't found; %s is played instead",
					chosen ? chosen->label : "?", f->label);
			}
		}
		if (b->rom) {
			b->romSize = b->main->size;
		} else {
			snprintf(missing, sizeof(missing), "a main BIOS");
		}
	}
	if (system == NEO_SYSTEM_MVS) {
		if (!(b->sm1 = take(zips, 2, sm1.crc, sm1.name, sm1.size))) {
			strcat(missing, *missing ? ", sm1.sm1" : "sm1.sm1");
		}
		if (!(b->sfix = take(zips, 2, sfix.crc, sfix.name, sfix.size))) {
			strcat(missing, *missing ? ", sfix.sfix" : "sfix.sfix");
		}
	}
	if (!(b->zoom = take(zips, 2, zoom.crc, zoom.name, zoom.size))) {
		strcat(missing, *missing ? ", 000-lo.lo" : "000-lo.lo");
	}
	neoZipClose(&zips[0]);
	neoZipClose(&zips[1]);
	if (*missing) {
		char why[512];
		snprintf(why, sizeof(why), "the %s BIOS zip lacks %s (by MAME 0.289's CRCs)", system == NEO_SYSTEM_AES ? "AES" : "MVS", missing);
		neoBiosFree(b);
		snprintf(b->problem, sizeof(b->problem), "%s", why);
		return false;
	}
	// The main BIOS is a 16-bit ROM whose files hold each word's low byte first: as the host holds them.
	return true;
}
