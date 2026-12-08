/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "hiscore.h"
#include "neo.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MOST_ENTRIES 64

static struct Entry {
	uint32_t address;
	uint32_t length;
	uint8_t start, end;  // the first and last bytes the game itself writes there
} entries[MOST_ENTRIES];
static unsigned entryCount;
static char hiPath[4096];
static bool active, restored;

// A hiscore.dat line "@:maincpu,program,ADDRESS,LENGTH,START,END" as an entry; false for any other CPU or
// space, or one the core does not reach.
static bool parseEntry(char* line, struct Entry* e) {
	char* field[6];
	unsigned n = 0;
	for (char* f = strtok(line, ","); f && n < 6; f = strtok(NULL, ",")) {
		field[n++] = f;
	}
	if (n < 6 || !strstr(field[0], "maincpu") || strcmp(field[1], "program")) {
		return false;
	}
	e->address = (uint32_t) strtoul(field[2], NULL, 16);
	e->length = (uint32_t) strtoul(field[3], NULL, 16);
	e->start = (uint8_t) strtoul(field[4], NULL, 16);
	e->end = (uint8_t) strtoul(field[5], NULL, 16);
	uint8_t byte;
	return e->length && e->length <= 0x10000 && neoPeek(e->address, &byte) && neoPeek(e->address + e->length - 1, &byte);
}

void hiscoreStart(const char* systemFolder, const char* saveFolder, const char* gamePath, uint32_t setName) {
	active = restored = false;
	entryCount = 0;
	if (!systemFolder || !saveFolder || !gamePath || !setName) {
		return;
	}
	char path[4096];
	snprintf(path, sizeof(path), "%s/hiscore.dat", systemFolder);
	FILE* const f = fopen(path, "r");
	if (!f) {
		return;
	}
	// A group is a run of set names, each ending in ':', then the entries they share.
	char line[512];
	bool named = false, inEntries = false, ok = true;
	while (fgets(line, sizeof(line), f)) {
		size_t n = strcspn(line, "\r\n;");
		while (n && isspace((unsigned char) line[n - 1])) {
			n--;
		}
		line[n] = 0;
		if (!n) {
			continue;
		}
		if (!strncmp(line, "@delay", 6)) {
			continue;  // a wait MAME adds before putting the table back; the check on its bytes is enough here
		}
		if (line[0] == '@') {
			inEntries = true;
			if (named && ok) {
				if (entryCount == MOST_ENTRIES || !parseEntry(line, &entries[entryCount])) {
					ok = false;
				} else {
					entryCount++;
				}
			}
		} else if (line[n - 1] == ':') {
			if (inEntries) {
				if (named) {
					break;  // the set's group is over
				}
				inEntries = false;
			}
			named = named || neoNameCrc(line, n - 1) == setName;
		}
	}
	fclose(f);
	if (!named || !ok || !entryCount) {
		entryCount = 0;
		return;
	}
	const char* base = strrchr(gamePath, '/');
	base = base ? base + 1 : gamePath;
	size_t length = strlen(base);
	const char* const dot = strrchr(base, '.');
	if (dot) {
		length = (size_t) (dot - base);
	}
	snprintf(hiPath, sizeof(hiPath), "%s/%.*s.hi", saveFolder, (int) length, base);
	active = true;
}

void hiscoreFrame(void) {
	if (!active || restored) {
		return;
	}
	for (unsigned i = 0; i < entryCount; i++) {
		uint8_t first, last;
		neoPeek(entries[i].address, &first);
		neoPeek(entries[i].address + entries[i].length - 1, &last);
		if (first != entries[i].start || last != entries[i].end) {
			return;
		}
	}
	restored = true;
	FILE* const f = fopen(hiPath, "rb");
	if (!f) {
		return;
	}
	for (unsigned i = 0; i < entryCount; i++) {
		for (uint32_t a = 0; a < entries[i].length; a++) {
			int const c = fgetc(f);
			if (c == EOF) {
				fclose(f);
				return;
			}
			neoPoke(entries[i].address + a, (uint8_t) c);
		}
	}
	fclose(f);
}

void hiscoreReset(void) {
	if (active && restored) {
		hiscoreStop();
		active = true;
	}
	restored = false;
}

void hiscoreStop(void) {
	if (active && restored) {
		FILE* const f = fopen(hiPath, "wb");
		for (unsigned i = 0; f && i < entryCount; i++) {
			for (uint32_t a = 0; a < entries[i].length; a++) {
				uint8_t byte = 0;
				neoPeek(entries[i].address + a, &byte);
				fputc(byte, f);
			}
		}
		if (f) {
			fclose(f);
		}
	}
	active = restored = false;
}
