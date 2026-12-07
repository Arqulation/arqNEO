/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Checks the set table tools/mksets.py makes (src/sets.inc) for what the loader takes for granted: each
// set's steps in the table, each one's region made before it fills it, its bytes inside that region,
// parents in the table, and names of boards for every set; and a few properties of the decryption that
// hold whatever the data.

#include "carts.h"
#include "decrypt.h"
#include "sets.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(cond, ...) \
	do { \
		if (!(cond)) { \
			failures++; \
			if (failures <= 40) { \
				printf("fail: " __VA_ARGS__); \
				printf("\n"); \
			} \
		} \
	} while (0)

// The last byte a step writes, as spread() lays it out.
static uint64_t lastByte(const struct NeoStep* s) {
	uint32_t const group = s->group ? s->group : 1;
	uint64_t const groups = (s->length + group - 1) / group;
	return s->offset + (groups - 1) * (uint64_t) (group + s->skip) + group - 1;
}

static void checkTable(void) {
	size_t const steps = sizeof(neoSteps) / sizeof(neoSteps[0]);
	size_t const labels = sizeof(neoBiosLabels) / sizeof(neoBiosLabels[0]);
	for (size_t i = 0; i < NEO_SET_COUNT; i++) {
		const struct NeoSet* set = &neoSets[i];
		CHECK(set->count > 0 && set->first + (size_t) set->count <= steps, "set %08x: its steps are outside the table", set->name);
		CHECK(set->cart < NEO_CARTS, "set %08x: board %u", set->name, set->cart);
		CHECK(set->controls <= NEO_CONTROLS_PANEL, "set %08x: controls %u", set->name, set->controls);
		for (size_t j = 0; j < i; j++) {
			CHECK(neoSets[j].name != set->name, "set %08x is in the table twice", set->name);
		}
		if (set->parent) {
			bool found = false;
			for (size_t j = 0; j < NEO_SET_COUNT; j++) {
				if (neoSets[j].name == set->parent) {
					found = true;
					CHECK(!neoSets[j].parent, "set %08x: its parent %08x has a parent", set->name, set->parent);
				}
			}
			CHECK(found, "set %08x: parent %08x isn't in the table", set->name, set->parent);
		}
		uint32_t size[NEO_REGIONS] = {0};
		bool made[NEO_REGIONS] = {false};
		int last = -1;
		bool hasP = false, hasC = false;
		for (unsigned k = 0; set->count && k < set->count && set->first + k < steps; k++) {
			const struct NeoStep* s = &neoSteps[set->first + k];
			CHECK(s->region < NEO_REGIONS, "set %08x step %u: region %u", set->name, k, s->region);
			if (s->region >= NEO_REGIONS) {
				continue;
			}
			switch (s->op) {
			case NEO_STEP_REGION:
				made[s->region] = true;
				size[s->region] = s->length;
				last = s->region;
				hasP |= s->region == NEO_R_P;
				hasC |= s->region == NEO_R_C;
				break;
			case NEO_STEP_LOAD:
			case NEO_STEP_CONTINUE:
			case NEO_STEP_RELOAD:
				CHECK(last == s->region, "set %08x step %u: fills a region other than the last made", set->name, k);
				CHECK(lastByte(s) < size[s->region], "set %08x step %u: writes past its region", set->name, k);
				CHECK(s->length <= s->fileSize, "set %08x step %u: more bytes than its file has", set->name, k);
				CHECK(s->group == 1 || s->group == 2, "set %08x step %u: group %u", set->name, k, s->group);
				break;
			case NEO_STEP_IGNORE:
				break;
			case NEO_STEP_FILL:
				CHECK(made[s->region] && s->offset + (uint64_t) s->length <= size[s->region], "set %08x step %u: fill outside its region", set->name, k);
				break;
			case NEO_STEP_COPY:
				CHECK(s->flags < NEO_REGIONS && made[s->flags], "set %08x step %u: copies from a region not made", set->name, k);
				CHECK(s->flags < NEO_REGIONS && s->crc + (uint64_t) s->length <= size[s->flags], "set %08x step %u: copies from outside", set->name, k);
				CHECK(s->offset + (uint64_t) s->length <= size[s->region], "set %08x step %u: copies to outside", set->name, k);
				break;
			case NEO_STEP_BIOS:
				CHECK(s->region == NEO_R_SETBIOS && s->offset < labels, "set %08x step %u: a BIOS label %u", set->name, k, s->offset);
				CHECK(s->length <= size[s->region], "set %08x step %u: a BIOS bigger than its region", set->name, k);
				break;
			default:
				CHECK(false, "set %08x step %u: op %u", set->name, k, s->op);
			}
		}
		CHECK(hasP && hasC, "set %08x: no P or no C region", set->name);
		char name[64];
		CHECK(*neoCartName(set->cart, name, sizeof(name)), "set %08x: its board has no name", set->name);
	}
	for (int i = 0; i < NEO_BIOS_COUNT; i++) {
		const struct NeoBiosFile* b = &neoBiosFiles[i];
		CHECK(b->system <= NEO_SYSTEM_AES && b->label && *b->label && (b->size == 0x20000 || b->size == 0x80000), "BIOS %d", i);
	}
	printf("%u sets, %zu steps, %d BIOSes\n", (unsigned) NEO_SET_COUNT, steps, NEO_BIOS_COUNT);
}

// Properties of the decryption that hold for any data.
static void checkDecryption(void) {
	enum { SIZE = 0x10000 };
	uint8_t* a = malloc(SIZE);
	uint8_t* b = malloc(SIZE);
	for (uint32_t i = 0; i < SIZE; i++) {
		a[i] = (uint8_t) (i * 2654435761u >> 13);
	}
	// NEO-PCM2's sample swap is its own inverse.
	for (unsigned block = 4; block <= 16; block *= 2) {
		memcpy(b, a, SIZE);
		CHECK(neoPcm2Samples(b, SIZE, block) && neoPcm2Samples(b, SIZE, block) && !memcmp(a, b, SIZE), "PCM2 samples, block %u", block);
	}
	CHECK(!neoPcm2Samples(b, SIZE, 3), "PCM2 samples take a block of 3 bytes");
	// The fix layer takes each byte of the sprites' last 128 KB once: a permutation within each 32 bytes.
	uint8_t c[64], s[32];
	for (int i = 0; i < 64; i++) {
		c[i] = (uint8_t) i;
	}
	neoCmcFix(c, sizeof(c), s, sizeof(s));
	uint32_t seen = 0;
	for (int i = 0; i < 32; i++) {
		CHECK(s[i] >= 32, "fix layer byte %d came from outside the sprites' end", i);
		seen |= 1u << (s[i] & 31);
	}
	CHECK(seen == 0xffffffffu, "the fix layer took some bytes twice");
	// NEO-CMC50's sound: the Z80's region is the first 64 KB, then all 512 KB.
	uint8_t* crypt = malloc(0x80000);
	uint8_t* m = malloc(0x90000);
	for (uint32_t i = 0; i < 0x80000; i++) {
		crypt[i] = (uint8_t) (i * 40503u >> 7);
	}
	CHECK(neoCmc50Sound(crypt, m), "CMC50 sound");
	CHECK(!memcmp(m, crypt, 0x10000) && !memcmp(m + 0x10000, crypt, 0x80000), "CMC50 sound: the Z80's region isn't laid out as MAME's");
	free(crypt);
	free(m);
	free(a);
	free(b);
}

int main(void) {
	checkTable();
	checkDecryption();
	if (failures) {
		printf("%d failures\n", failures);
		return 1;
	}
	printf("ok\n");
	return 0;
}
