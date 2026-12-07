/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// A set loaded as MAME loads it: each region made and filled, each file found in the set's zip or its
// parent's (a split set's clone holds only the files that differ) and spread over its region; then
// what the cartridge's chips did to the ROMs undone (src/carts.c).

#include "sets.h"
#include "crc32.h"
#include "zip.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

const char* const neoRegionNames[NEO_REGIONS] = {"P", "S", "M", "MCRYPT", "V1", "V2", "C", "BIOS", "MCU", "PLD", "HD64180"};

uint32_t neoNameCrc(const char* name, size_t n) {
	char lower[256];
	if (n > sizeof(lower)) {
		return 0;
	}
	for (size_t i = 0; i < n; i++) {
		lower[i] = (char) tolower((unsigned char) name[i]);
	}
	return arqCrc32(lower, n);
}

const struct NeoSet* neoSetByName(const char* path) {
	const char* slash = strrchr(path, '/');
	const char* base = slash ? slash + 1 : path;
	size_t n = strlen(base);
	if (n > 4 && !strcasecmp(base + n - 4, ".zip")) {
		n -= 4;
	}
	uint32_t const crc = neoNameCrc(base, n);
	for (size_t i = 0; i < NEO_SET_COUNT; i++) {
		if (neoSets[i].name == crc) {
			return &neoSets[i];
		}
	}
	return NULL;
}

// A file's bytes spread over its region, `group` at a time with `skip` passed over after each.
static void spread(struct NeoRegionData* r, const struct NeoStep* s, const uint8_t* data) {
	uint32_t at = s->offset;
	uint32_t const group = s->group ? s->group : 1;
	for (uint32_t i = 0; i < s->length; i += group) {
		for (uint32_t j = 0; j < group && i + j < s->length; j++) {
			uint32_t const from = i + ((s->flags & NEO_ROM_SWAP) ? group - 1 - j : j);
			if (at + j < r->size && from < s->length) {
				r->data[at + j] = data[from];
			}
		}
		at += group + s->skip;
	}
}

// MAME's 16-bit regions are big-endian and kept in the host's order; so are arqNEO's.
static void wordsToHost(struct NeoRegionData* r) {
	for (uint32_t i = 0; i + 1 < r->size; i += 2) {
		uint8_t const t = r->data[i];
		r->data[i] = r->data[i + 1];
		r->data[i + 1] = t;
	}
}

void neoGameFree(struct NeoGame* g) {
	for (int i = 0; i < NEO_REGIONS; i++) {
		free(g->region[i].data);
	}
	memset(g, 0, sizeof(*g));
}

static bool fail(struct NeoGame* g, const char* why) {
	struct NeoGame keep = *g;
	for (int i = 0; i < NEO_REGIONS; i++) {
		free(g->region[i].data);
	}
	memset(g, 0, sizeof(*g));
	g->set = keep.set;
	g->cart = keep.cart;
	if (why) {
		snprintf(g->problem, sizeof(g->problem), "%s", why);
	} else {
		memcpy(g->problem, keep.problem, sizeof(g->problem));
	}
	return false;
}

bool neoGameLoad(struct NeoGame* g, const char* path) {
	memset(g, 0, sizeof(*g));
	g->set = neoSetByName(path);
	if (!g->set) {
		snprintf(g->problem, sizeof(g->problem),
			"this zip's name isn't one of the Neo Geo sets arqNEO knows (it knows them by their MAME 0.289 names)");
		return false;
	}
	g->cart = g->set->cart;
	// The set's zip and its parent's.
	struct NeoZip zip[2];
	memset(zip, 0, sizeof(zip));
	if (!neoZipOpen(&zip[0], path)) {
		return fail(g, "the zip couldn't be read");
	}
	char other[4096 + 256];
	if (g->set->parent && neoZipFindBeside(path, g->set->parent, other, sizeof(other))) {
		neoZipOpen(&zip[1], other);
	}
	int missing = 0;
	char missingList[256] = "";
	bool failed = false;
	uint8_t* file = NULL;  // the last file found, which a continue or reload reads more of
	uint32_t fileSize = 0, position = 0;
	bool fileMissing = false, biosLoaded = false;
	struct NeoRegionData* region = NULL;
	for (unsigned i = 0; i < g->set->count && !failed; i++) {
		const struct NeoStep* s = &neoSteps[g->set->first + i];
		switch (s->op) {
		case NEO_STEP_REGION:
			region = &g->region[s->region];
			free(region->data);
			region->data = malloc(s->length ? s->length : 1);
			region->size = s->length;
			if (!region->data) {
				snprintf(g->problem, sizeof(g->problem), "out of memory");
				failed = true;
				break;
			}
			memset(region->data, s->flags, s->length);
			break;
		case NEO_STEP_FILL:
			if (region && s->offset <= region->size && s->length <= region->size - s->offset) {
				memset(region->data + s->offset, (int) s->crc, s->length);
			}
			break;
		case NEO_STEP_COPY: {
			const struct NeoRegionData* from = &g->region[s->flags < NEO_REGIONS ? s->flags : 0];
			if (region && from->data && s->crc <= from->size && s->length <= from->size - s->crc && s->offset <= region->size &&
				s->length <= region->size - s->offset) {
				memmove(region->data + s->offset, from->data + s->crc, s->length);
			}
			break;
		}
		case NEO_STEP_LOAD:
		case NEO_STEP_BIOS: {
			free(file);
			file = NULL;
			fileMissing = false;
			fileSize = s->fileSize;
			position = 0;
			// A set's own BIOS: MAME loads the first of its choices; arqNEO the first it finds.
			if (s->op == NEO_STEP_BIOS && biosLoaded) {
				break;
			}
			if (s->flags & NEO_ROM_NODUMP) {
				fileMissing = true;
				break;
			}
			bool renamed = false;
			int in = -1;
			int found = neoZipFindFile(zip, 2, s->crc, s->name, fileSize, &in, &renamed);
			if (found < 0) {
				fileMissing = true;
				if (s->op == NEO_STEP_BIOS) {
					break;
				}
				missing++;
				char one[32];
				snprintf(one, sizeof(one), "%s%08x (%u KB)", missing > 1 ? ", " : "", s->crc, fileSize / 1024);
				if (strlen(missingList) + strlen(one) < sizeof(missingList) - 4) {
					strcat(missingList, one);
				}
				break;
			}
			g->renamed += renamed;
			file = neoZipExtract(&zip[in], found, fileSize);
			if (!file) {
				snprintf(g->problem, sizeof(g->problem), "a file in the zip couldn't be unpacked");
				failed = true;
				break;
			}
			if (s->flags & NEO_ROM_BADDUMP) {
				g->badDumps++;
			}
			biosLoaded |= s->op == NEO_STEP_BIOS;
		}
			// The file's first bytes are spread as a continue spreads the next ones.
			__attribute__((fallthrough));
		case NEO_STEP_CONTINUE:
		case NEO_STEP_RELOAD:
			if (s->op == NEO_STEP_RELOAD) {
				position = 0;
			}
			if (!file || fileMissing || !region) {
				break;
			}
			if (position > fileSize || s->length > fileSize - position) {
				snprintf(g->problem, sizeof(g->problem), "the set's table reads more of a file than there is");
				failed = true;
				break;
			}
			if (s->op == NEO_STEP_BIOS) {
				// A BIOS step's offset names its choice; every choice loads at the region's start.
				struct NeoStep at = *s;
				at.offset = 0;
				spread(region, &at, file);
			} else {
				spread(region, s, file + position);
			}
			position += s->length;
			break;
		case NEO_STEP_IGNORE:
			position += s->length;
			break;
		default:
			break;
		}
	}
	free(file);
	if (!failed && g->region[NEO_R_SETBIOS].data && !biosLoaded) {
		missing++;
		snprintf(missingList + strlen(missingList), sizeof(missingList) - strlen(missingList), "%sany of the set's own BIOSes",
			missing > 1 ? ", " : "");
	}
	bool const parentFound = zip[1].open;
	neoZipClose(&zip[0]);
	neoZipClose(&zip[1]);
	if (failed) {
		return fail(g, NULL);
	}
	if (missing) {
		snprintf(g->problem, sizeof(g->problem), "%d of the set's files %s missing (by CRC: %s)%s", missing, missing == 1 ? "is" : "are",
			missingList, g->set->parent && !parentFound ? "; its parent's zip wasn't found beside it" : "");
		return fail(g, NULL);
	}
	wordsToHost(&g->region[NEO_R_P]);
	wordsToHost(&g->region[NEO_R_SETBIOS]);
	char problem[256];
	if (!neoCartPrepare(g, problem, sizeof(problem))) {
		return fail(g, problem);
	}
	if (g->renamed) {
		snprintf(g->problem, sizeof(g->problem), "%d file%s found by name, with a CRC other than MAME 0.289's", g->renamed,
			g->renamed == 1 ? "" : "s");
	}
	return true;
}
