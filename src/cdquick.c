/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Quick states of the Neo Geo CD, for run-ahead: 7 MB of its RAM (the fix tiles, samples, program and
// sprites) changes little from a frame to the next, and copying all of it out and back every frame took
// longer than running the frame. A quick state has the rest of the machine, and a number. After one is
// made, each 64 KB block of that RAM is kept as it was before the first write to it; loading the state
// puts those blocks back. It's only good in this process, and while its blocks are kept (the last
// QUICK_STATES made): the frontend says when that's all it needs. Ordinary states are whole.
//
// The 68000 writes its program RAM directly, through neoWritePage. A block not yet kept has no page
// there, so its first write comes to neoCdWrite; after that it's written directly again.
//
// The work RAM is in every quick state, whole: it changes every frame, and a frontend may write to it.

#include "machine.h"

#include <stdlib.h>
#include <time.h>

enum {
	BLOCK = 0x10000,
	PROGRAM_BLOCK = (offsetof(struct NeoCd, program) - offsetof(struct NeoCd, fix)) / BLOCK,
	WORK_BLOCK = PROGRAM_BLOCK + 0x10,
	QUICK_STATES = 32,  // (RetroArch's preemptive frames have up to 12 at once)
};
_Static_assert(offsetof(struct NeoCd, fix) + (size_t) NEO_CD_BLOCKS * BLOCK == offsetof(struct NeoCd, sprites) + sizeof(neoCd.sprites) &&
	(offsetof(struct NeoCd, program) - offsetof(struct NeoCd, fix)) % BLOCK == 0, "the RAM is whole blocks, one after the other");

// A block as it was when the era's state was made (and since the block's last change before it).
struct Kept {
	struct Kept* next;
	uint64_t era;
	unsigned block;
	uint8_t data[BLOCK];
};

uint8_t neoCdUnkept[NEO_CD_BLOCKS];
static struct Kept *first, *last, *spare;  // oldest first
static uint64_t era;       // the last quick state's number
static uint64_t oldest = 1;  // the first whose blocks are all kept
static uint64_t process;   // tells this process's states from another's

static uint8_t* blockAt(unsigned block) {
	return (uint8_t*) &neoCd + offsetof(struct NeoCd, fix) + (size_t) block * BLOCK;
}

void neoCdKeep(unsigned block) {
	struct Kept* k = spare;
	if (k) {
		spare = k->next;
	} else {
		k = malloc(sizeof(*k));
	}
	if (k) {
		k->next = NULL;
		k->era = era;
		k->block = block;
		memcpy(k->data, blockAt(block), BLOCK);
		if (last) {
			last->next = k;
		} else {
			first = k;
		}
		last = k;
	} else {
		oldest = era + 1;  // no memory: the states so far can't be loaded
	}
	neoCdUnkept[block] = 0;
	if (block >= PROGRAM_BLOCK && block < PROGRAM_BLOCK + 0x20) {
		neoWritePage[block - PROGRAM_BLOCK] = blockAt(block);
	}
}

void neoCdKeepAll(void) {
	for (unsigned b = 0; b < NEO_CD_BLOCKS; b++) {
		if (neoCdUnkept[b]) {
			neoCdKeep(b);
		}
	}
}

struct QuickHead {
	uint64_t era, process;
};

size_t neoCdQuickSize(void) {
	return sizeof(struct QuickHead) + offsetof(struct NeoCd, fix) + BLOCK;
}

void neoCdQuickSave(uint8_t* p) {
	if (!process) {
		process = (uint64_t) time(NULL) << 24 ^ (uint64_t) (uintptr_t) &neoCd ^ (uint64_t) clock();
		process |= !process;
	}
	era++;
	if (era > QUICK_STATES && oldest < era - QUICK_STATES + 1) {
		oldest = era - QUICK_STATES + 1;
	}
	while (first && first->era < oldest) {
		struct Kept* const k = first;
		first = k->next;
		last = first ? last : NULL;
		k->next = spare;
		spare = k;
	}
	memset(neoCdUnkept, 1, sizeof(neoCdUnkept));
	neoCdUnkept[WORK_BLOCK] = 0;
	neoCdMapProgram();
	struct QuickHead const head = { era, process };
	memcpy(p, &head, sizeof(head));
	p += sizeof(head);
	memcpy(p, &neoCd, offsetof(struct NeoCd, fix));
	memcpy(p + offsetof(struct NeoCd, fix), blockAt(WORK_BLOCK), BLOCK);
}

bool neoCdQuickGood(const uint8_t* p) {
	struct QuickHead head;
	memcpy(&head, p, sizeof(head));
	return process && head.process == process && head.era >= oldest && head.era <= era;
}

// (The pages are mapped again after a load.)
void neoCdQuickLoad(const uint8_t* p) {
	struct QuickHead head;
	memcpy(&head, p, sizeof(head));
	p += sizeof(head);
	// Each block that changed since: the first kept from then on is what it was. (Putting it back is a
	// change as any other, so states made after this one can still be loaded.)
	bool done[NEO_CD_BLOCKS] = {false};
	for (const struct Kept* k = first; k; k = k->next) {
		if (k->era >= head.era && !done[k->block]) {
			done[k->block] = true;
			neoCdTouch(blockAt(k->block));
			memcpy(blockAt(k->block), k->data, BLOCK);
		}
	}
	memcpy(&neoCd, p, offsetof(struct NeoCd, fix));
	memcpy(blockAt(WORK_BLOCK), p + offsetof(struct NeoCd, fix), BLOCK);
}

void neoCdQuickForget(void) {
	memset(neoCdUnkept, 0, sizeof(neoCdUnkept));
	oldest = era + 1;
	while (first || spare) {
		struct Kept** const from = first ? &first : &spare;
		struct Kept* const k = *from;
		*from = k->next;
		free(k);
	}
	last = NULL;
}
