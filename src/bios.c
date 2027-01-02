/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "bios.h"
#include "neo.h"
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

// The zip named so (its name's CRC) beside the game, in the system folder or in its folder fbneo.
static bool openNamed(struct NeoZip* z, const char* name, const char* gamePath, const char* systemFolder) {
	char path[4096 + 256];
	uint32_t const crc = neoNameCrc(name, strlen(name));
	if (gamePath && neoZipFindBeside(gamePath, crc, path, sizeof(path)) && neoZipOpen(z, path)) {
		return true;
	}
	if (!systemFolder || !*systemFolder) {
		return false;
	}
	if (neoZipFindIn(systemFolder, crc, path, sizeof(path)) && neoZipOpen(z, path)) {
		return true;
	}
	// Where FinalBurn Neo's core looks as well.
	char folder[4096];
	snprintf(folder, sizeof(folder), "%s/fbneo", systemFolder);
	return neoZipFindIn(folder, crc, path, sizeof(path)) && neoZipOpen(z, path);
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

// The Neo Geo CD

// A CD BIOS: its model, and whether it's one of MAME's dumps (its CRC with each word's low byte first,
// as here) or another (patched).
struct CdBios {
	int model;
	bool universe, known;
	uint32_t crc;
};

static const uint32_t cdBiosCrcs[] = {
	0xcac62307,  // front-sp1.bin
	0xc36a47c0,  // top-sp1.bin
	0xdf9de490,  // neocd.bin (the CDZ's)
	0xff3abc59,  // uni-bioscd.rom 3.3
	0x0ffb3127,  // uni-bioscd.rom 3.2
};

static uint32_t bigLong(const uint8_t* rom, uint32_t at) {
	// A long of the 68000's from a ROM whose words hold their low byte first.
	return (uint32_t) rom[at + 1] << 24 | (uint32_t) rom[at] << 16 | (uint32_t) rom[at + 3] << 8 | rom[at + 2];
}

// What a 512 KB image is, its words turned round first if it's the other way: false for no CD BIOS.
// They're known by their first vector (the stack at 0x10f300) and told apart by their level 3
// interrupt's (at 0x6c); the Universe BIOS by its name in its text.
static bool cdBiosIdentify(uint8_t* rom, uint32_t size, struct CdBios* what) {
	if (size != 0x80000) {
		return false;
	}
	if (bigLong(rom, 0) != 0x0010f300) {
		for (uint32_t i = 0; i < size; i += 2) {
			uint8_t const t = rom[i];
			rom[i] = rom[i + 1];
			rom[i + 1] = t;
		}
		if (bigLong(rom, 0) != 0x0010f300) {
			return false;
		}
	}
	switch (bigLong(rom, 0x6c)) {
	case 0x00c0c85e: what->model = NEO_CD_FRONT; break;
	case 0x00c0c222: what->model = NEO_CD_TOP; break;
	case 0x00c0a3e8: what->model = NEO_CD_Z; break;
	default: return false;
	}
	static const char name[] = "UNIVERSE BIOS";
	what->universe = false;
	for (uint32_t i = 0; i + sizeof(name) < size && !what->universe; i++) {
		uint32_t k = 0;
		while (k < sizeof(name) - 1 && rom[(i + k) ^ 1] == (uint8_t) name[k]) {
			k++;
		}
		what->universe = k == sizeof(name) - 1;
	}
	what->crc = (uint32_t) mz_crc32(MZ_CRC32_INIT, rom, size);
	what->known = false;
	for (size_t i = 0; i < sizeof(cdBiosCrcs) / sizeof(cdBiosCrcs[0]); i++) {
		what->known |= what->crc == cdBiosCrcs[i];
	}
	return true;
}

// How well an image answers what's wanted: 0 not at all (the Universe BIOS never stands in for SNK's);
// the model's or the Universe BIOS's above any other, and for a Universe BIOS not found the CDZ's
// (whose it is) above the others; a dump above a patched copy; the Universe BIOS's later version above
// its earlier.
static int cdBiosScore(const struct CdBios* what, int model, bool universe) {
	if (what->universe && !universe) {
		return 0;
	}
	int score = 1;
	if (universe ? what->universe : what->model == model) {
		score += 16;
	} else if (universe && what->model == NEO_CD_Z) {
		score += 4;
	}
	if (what->known) {
		score += 2;
	}
	if (what->crc == 0xff3abc59) {
		score += 1;
	}
	return score;
}

static uint8_t* readFile(const char* path, uint32_t size) {
	FILE* const f = fopen(path, "rb");
	if (!f) {
		return NULL;
	}
	uint8_t* data = NULL;
	if (!fseek(f, 0, SEEK_END) && ftell(f) == (long) size && !fseek(f, 0, SEEK_SET) && (data = malloc(size))) {
		if (fread(data, 1, size, f) != size) {
			free(data);
			data = NULL;
		}
	}
	fclose(f);
	return data;
}

// The best so far, kept; another taken in its place if it's better.
static void cdBiosOffer(struct NeoBios* b, struct CdBios* best, int* bestScore, uint8_t* rom, int model, bool universe) {
	struct CdBios what;
	int score = 0;
	if (rom && cdBiosIdentify(rom, 0x80000, &what)) {
		score = cdBiosScore(&what, model, universe);
	}
	if (score > *bestScore) {
		free(b->rom);
		b->rom = rom;
		*best = what;
		*bestScore = score;
	} else {
		free(rom);
	}
}

static const char* const cdBiosNames[] = {
	"front-sp1.bin", "top-sp1.bin", "neocd.bin", "uni-bioscd.rom", "uni-bioscd32.rom", "uni-bioscd33.rom",
	"neocd_f.rom", "neocd_t.rom", "neocd_z.rom", "neocd_sf.rom", "neocd_st.rom", "neocd_sz.rom",
};

static const char* const cdModelNames[] = {"front loader", "top loader", "CDZ"};

bool neoCdBiosLoad(struct NeoBios* b, int* model, bool universe, const char* gamePath, const char* systemFolder) {
	memset(b, 0, sizeof(*b));
	struct NeoZip zips[3];
	memset(zips, 0, sizeof(zips));
	openNamed(&zips[0], "neocd", gamePath, systemFolder);
	openNamed(&zips[1], "neocdz", gamePath, systemFolder);
	openNamed(&zips[2], "neogeo", gamePath, systemFolder);
	struct CdBios best;
	int bestScore = 0;
	// The zips' 512 KB files, then the loose ones.
	for (int z = 0; z < 2; z++) {
		if (!zips[z].open) {
			continue;
		}
		mz_uint const n = mz_zip_reader_get_num_files(&zips[z].zip);
		for (mz_uint i = 0; i < n; i++) {
			mz_zip_archive_file_stat stat;
			if (mz_zip_reader_file_stat(&zips[z].zip, i, &stat) && stat.m_uncomp_size == 0x80000) {
				cdBiosOffer(b, &best, &bestScore, neoZipExtract(&zips[z], (int) i, 0x80000), *model, universe);
			}
		}
	}
	char path[4096 + 64];
	static const char* const folders[] = {"", "/neocd"};
	for (int f = 0; systemFolder && *systemFolder && f < 2; f++) {
		for (size_t i = 0; i < sizeof(cdBiosNames) / sizeof(cdBiosNames[0]); i++) {
			snprintf(path, sizeof(path), "%s%s/%s", systemFolder, folders[f], cdBiosNames[i]);
			cdBiosOffer(b, &best, &bestScore, readFile(path, 0x80000), *model, universe);
		}
	}
	// 000-lo
	int in = 0;
	bool renamed = false;
	int const at = neoZipFindFile(zips, 3, zoom.crc, zoom.name, zoom.size, &in, &renamed);
	if (at >= 0 && !renamed) {
		b->zoom = neoZipExtract(&zips[in], at, zoom.size);
	}
	for (int f = 0; !b->zoom && systemFolder && *systemFolder && f < 2; f++) {
		snprintf(path, sizeof(path), "%s%s/000-lo.lo", systemFolder, folders[f]);
		b->zoom = readFile(path, zoom.size);
		if (!b->zoom) {
			snprintf(path, sizeof(path), "%s%s/ng-lo.rom", systemFolder, folders[f]);
			uint8_t* const half = readFile(path, zoom.size / 2);
			if (half && (b->zoom = malloc(zoom.size))) {
				memcpy(b->zoom, half, zoom.size / 2);
				memcpy(b->zoom + zoom.size / 2, half, zoom.size / 2);
			}
			free(half);
		}
		if (b->zoom && mz_crc32(MZ_CRC32_INIT, b->zoom, zoom.size) != zoom.crc) {
			free(b->zoom);
			b->zoom = NULL;
		}
	}
	for (int z = 0; z < 3; z++) {
		neoZipClose(&zips[z]);
	}
	if (!b->rom || !b->zoom) {
		char why[512];
		snprintf(why, sizeof(why), "the Neo Geo CD's %s wasn't found (neocd.zip or neocdz.zip beside the game or in the "
			"system folder, or its files in the system folder or its folder neocd)",
			!b->rom && !b->zoom ? "BIOS and 000-lo.lo" : !b->rom ? "BIOS" : "000-lo.lo (also in neogeo.zip)");
		neoBiosFree(b);
		snprintf(b->problem, sizeof(b->problem), "%s", why);
		return false;
	}
	b->romSize = 0x80000;
	b->universe = best.universe;
	if (universe && !best.universe) {
		snprintf(b->problem, sizeof(b->problem), "the Universe BIOS's CD version wasn't found; the %s's BIOS plays instead",
			cdModelNames[best.model]);
	} else if (!universe && best.model != *model) {
		snprintf(b->problem, sizeof(b->problem), "the %s's BIOS wasn't found; the %s's plays instead",
			cdModelNames[*model], cdModelNames[best.model]);
	} else if (!best.known) {
		snprintf(b->problem, sizeof(b->problem), "the %s's BIOS found isn't a known dump (a patched copy?)",
			best.universe ? "Universe BIOS" : cdModelNames[best.model]);
	}
	*model = best.model;
	return true;
}
