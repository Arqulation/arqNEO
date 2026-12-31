/* Copyright (c) 2026 Magnominus
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What arqNEO adds to the shared app (app-hooks.h has what each hook is for).

#include "app-hooks.h"
#include "neo.h"
#include "rc_consoles.h"
#include "rc_hash.h"

const char* arqNeoDiscImage(void);  // (libretro.c)

// RetroAchievements files the Neo Geo's cartridges under Arcade, and has the Neo Geo CD on its own.
static uint32_t cheevosConsole(const uint8_t* data, size_t size) {
	(void) data;
	(void) size;
	return neoIsCd() ? RC_CONSOLE_NEO_GEO_CD : RC_CONSOLE_ARCADE;
}

// The disc read for its achievements' hash as the core reads it (every format it opens), and one in an
// archive through the archive the core has open: a .7z isn't unpacked again.
static void* openTrack(const char* path, uint32_t track) {
	const char* const image = arqNeoDiscImage();
	return appDiscReader.open_track(image ? image : path, track);
}

static size_t readSector(void* track, uint32_t sector, void* buffer, size_t bytes) {
	return appDiscReader.read_sector(track, sector, buffer, bytes);
}

static void closeTrack(void* track) {
	appDiscReader.close_track(track);
}

static uint32_t firstSector(void* track) {
	return appDiscReader.first_track_sector(track);
}

static struct rc_hash_cdreader discReader = { openTrack, readSector, closeTrack, firstSector, NULL };

const struct AppHooks appHooks = {
	.cheevosConsole = cheevosConsole,
	.cheevosCdreader = &discReader,
};
