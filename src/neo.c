/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * The memory map, the system latch, the I/O ports and the interrupts' timing follow MAME's
 * neogeo.cpp (BSD-3-Clause; see LICENSES/BSD-3-Clause-MAME.txt). */

// The board: the 68000's memory map, the system latch, the controllers and the cabinet's inputs, the
// clocks and the events (lines, the vertical blank, the display position timer, the watchdog), and the
// frame. The 68000 reads and writes most memory through neoReadPage and neoWritePage, 64 KB pages that
// point straight at memory; whatever isn't plain memory comes here (neoBusRead, neoBusWrite).
//
// 68000 memory (MVS; the AES's differences in brackets):
//   0x000000 the cartridge's first 1 MB of program; its first 128 bytes the BIOS's vectors until the
//            latch's Q1 picks the cartridge's
//   0x100000 64 KB of work RAM, mirrored to 0x1fffff
//   0x200000 a 1 MB window into the program past its first 1 MB, picked by a write to 0x2ffff0
//   0x300000 player 1 (high byte) and the DIP switches; at 0x300080, the test button. A write to
//            0x300001 kicks the watchdog. [player 1 alone]
//   0x320000 the Z80's reply (high byte), the coins and the calendar; a write sends the Z80 a command
//   0x340000 player 2
//   0x380000 starts and selects, the memory card's state, the board's kind; writes to the odd bytes
//            up to 0x3800ff: the controllers' outputs, the card's bank, the calendar, the coin counters
//   0x3a0000 the system latch: writes to its odd bytes set or clear one of its outputs
//   0x3c0000 the LSPC's registers
//   0x400000 the palette (8 KB, mirrored to 0x7fffff)
//   0x800000 the memory card
//   0xc00000 the BIOS (128 KB, mirrored to 0xcfffff)
//   0xd00000 64 KB of battery-backed RAM, writable while the latch's Q6 is set [nothing]
// What no chip answers reads as the last word on the data bus.

#include "machine.h"
#include "neofile.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

uint32_t neoVideo[NEO_VIDEO_WIDTH * NEO_VIDEO_HEIGHT];
int16_t neoAudio[2 * NEO_AUDIO_MAX];
unsigned neoAudioCount;
struct NeoGame neoGame;
struct NeoBios neoBios;
struct NeoInput neoInput;
void (*neoCommandTrace)(uint64_t clock, uint8_t command);
void (*neoIoTrace)(uint64_t clock, uint32_t address, uint16_t data, unsigned size);
struct NeoMachine neo;
struct NeoRoms neoRoms;
const uint8_t* neoReadPage[256];
uint8_t* neoWritePage[256];

static uint8_t vectorPage[0x10000];  // the program's first 64 KB with the BIOS's vectors over its first 128 bytes
static bool loaded;

// Pages

static const uint8_t* romPage(const uint8_t* rom, uint32_t size, uint32_t at) {
	return rom && at + 0x10000 <= size ? rom + at : NULL;
}

static void mapProgram(void) {
	neoReadPage[0x00] = (neo.latch & NEO_LATCH_CART_VECTORS) ? romPage(neoRoms.p, neoRoms.pSize, 0) : vectorPage;
	for (unsigned p = 1; p < 0x10; p++) {
		neoReadPage[p] = romPage(neoRoms.p, neoRoms.pSize, p << 16);
	}
}

static void mapBank(void) {
	for (unsigned p = 0; p < 0x10; p++) {
		neoReadPage[0x20 + p] = romPage(neoRoms.p, neoRoms.pSize, neo.bankBase + (p << 16));
	}
}

static void mapBackup(void) {
	for (unsigned p = 0xd0; p < 0xe0; p++) {
		neoReadPage[p] = neoRoms.aes ? NULL : neo.backup;
		neoWritePage[p] = !neoRoms.aes && (neo.latch & NEO_LATCH_SRAM_UNLOCK) ? neo.backup : NULL;
	}
}

static void mapPages(void) {
	memset(neoReadPage, 0, sizeof(neoReadPage));
	memset(neoWritePage, 0, sizeof(neoWritePage));
	mapProgram();
	for (unsigned p = 0x10; p < 0x20; p++) {
		neoReadPage[p] = neo.ram;
		neoWritePage[p] = neo.ram;
	}
	mapBank();
	for (unsigned p = 0xc0; p < 0xd0; p++) {
		neoReadPage[p] = romPage(neoRoms.bios, neoRoms.biosSize, (p << 16) & (neoRoms.biosSize - 1));
	}
	mapBackup();
}

// Events

static uint64_t vblankIrqAt(void) {
	return neo.line == NEO_VBLANK_LINE && !(neo.lineDone & 1) ? neo.lineStart + NEO_VBLANK_IRQ_AT : UINT64_MAX;
}

static uint64_t timerReloadAt(void) {
	return neo.line == NEO_VBLANK_LINE && !(neo.lineDone & 2) ? neo.lineStart + NEO_TIMER_RELOAD_AT : UINT64_MAX;
}

static void nextEvent(void) {
	uint64_t next = neo.lineStart + NEO_LINE;
	uint64_t const vblank = vblankIrqAt(), reload = timerReloadAt();
	if (vblank < next) {
		next = vblank;
	}
	if (reload < next) {
		next = reload;
	}
	if (neo.lspc.timerArmed && neo.lspc.timerDeadline < next) {
		next = neo.lspc.timerDeadline;
	}
	if (neo.watchdogDeadline < next) {
		next = neo.watchdogDeadline;
	}
	neo.nextEvent = next;
}

void neoScheduleEvent(uint64_t at) {
	if (at < neo.nextEvent) {
		neo.nextEvent = at;
	}
}

void neoIrqUpdate(void) {
	int level = 0;
	if (neo.irqPending & NEO_IRQ_COLD) {
		level = 3;
	} else if (neo.irqPending & NEO_IRQ_TIMER) {
		level = 2;
	} else if (neo.irqPending & NEO_IRQ_VBLANK) {
		level = 1;
	}
	neo68kIrq(level);
}

void neoZ80Sync(void) {
	neoZ80Run(neo.clock);
}

static void setLatch(unsigned output, unsigned value);

// What the watchdog's /RESET does: the latch clears, so the BIOS's vectors, fix layer and Z80 program
// are back, and the processors and the sound chip start again. The cold boot interrupt isn't asked for.
static void reset(void) {
	neoZ80Sync();
	for (unsigned q = 0; q < 8; q++) {
		setLatch(q, 0);
	}
	neoZ80Reset();
	neoYmPower();
	neo68kReset();
	neo.watchdogDeadline = neo.clock + NEO_WATCHDOG;
}

static void lineStart(void) {
	neo.lineStart += NEO_LINE;
	neo.line = (uint16_t) ((neo.line + 1) % NEO_LINES);
	neo.lineDone = 0;
	if (neo.line == NEO_VSYNC_LINE) {
		neoLspcFrameStart();
	}
	neoLspcLineStart();
}

void neoEvents(void) {
	for (;;) {
		// The earliest due first.
		uint64_t const line = neo.lineStart + NEO_LINE, vblank = vblankIrqAt(), reload = timerReloadAt();
		uint64_t const timer = neo.lspc.timerArmed ? neo.lspc.timerDeadline : UINT64_MAX;
		uint64_t first = line;
		int which = 0;
		if (vblank < first) {
			first = vblank, which = 1;
		}
		if (reload < first) {
			first = reload, which = 2;
		}
		if (timer < first) {
			first = timer, which = 3;
		}
		if (neo.watchdogDeadline < first) {
			first = neo.watchdogDeadline, which = 4;
		}
		if (first > neo.clock) {
			break;
		}
		switch (which) {
		case 0:
			lineStart();
			break;
		case 1:
			neo.lineDone |= 1;
			neo.irqPending |= NEO_IRQ_VBLANK;
			neoIrqUpdate();
			break;
		case 2:
			neo.lineDone |= 2;
			neoLspcTimerReload();
			break;
		case 3:
			neoLspcTimerDue();
			break;
		case 4:
			reset();
			break;
		}
	}
	nextEvent();
}

// The system latch

static void setLatch(unsigned output, unsigned value) {
	uint8_t const bit = (uint8_t) (1u << output);
	uint8_t const was = neo.latch;
	uint8_t const now = value ? (uint8_t) (was | bit) : (uint8_t) (was & ~bit);
	if (now == was) {
		return;
	}
	if (bit == NEO_LATCH_CART_FIX) {
		neoZ80Sync();  // the Z80's program changes under it: it catches up first
	}
	neo.latch = now;
	switch (bit) {
	case NEO_LATCH_CART_VECTORS:
		mapProgram();
		break;
	case NEO_LATCH_CART_FIX:
		neoZ80Map();
		break;
	case NEO_LATCH_SRAM_UNLOCK:
		mapBackup();
		break;
	}
}

// The P ROM's bank, on the boards with more than 1 MB of program (MAME's rule for a bank past the
// end: the first).
static void selectBank(uint16_t data) {
	uint32_t const size = neoRoms.pSize;
	if (size <= 0x100000 && (data & 7)) {
		return;
	}
	unsigned bank = data & 7;
	if ((bank + 1) * 0x100000u >= size) {
		bank = 0;
	}
	neo.bankBase = (bank + 1) * 0x100000u;
	mapBank();
}

// Inputs

static uint16_t player(int p) {
	return (uint16_t) (~neoInput.joypad[p] & 0xff);
}

// Starts and selects: bit 8 player 1's start, 9 its select, 10 player 2's start, 11 its select; low.
static uint16_t startSelect(void) {
	unsigned bits = 0;
	for (int p = 0; p < 2; p++) {
		bits |= (unsigned) ((neoInput.start >> p) & 1) << (2 * p);
		bits |= (unsigned) ((neoInput.select >> p) & 1) << (2 * p + 1);
	}
	return (uint16_t) ((~bits & 15) << 8);
}

static uint16_t memoryCardState(void) {
	return neoCardPresent() ? 0x0000 : 0x7000;  // bits 12-13 the card's two detect pins, 14 its write protect
}

static uint16_t romWord(const uint8_t* rom, uint32_t size, uint32_t at, uint16_t open) {
	if (rom && at + 2 <= size) {
		uint16_t word;
		memcpy(&word, rom + at, 2);
		return word;
	}
	return open;
}

uint16_t neoBusRead(unsigned upper, unsigned lower, uint32_t address) {
	uint16_t const open = neo68kOpenBus();
	if (address < 0x100000) {
		if (address < 0x80 && !(neo.latch & NEO_LATCH_CART_VECTORS)) {
			return romWord(vectorPage, sizeof(vectorPage), address, open);
		}
		return romWord(neoRoms.p, neoRoms.pSize, address, open);
	}
	if (address >= 0x200000 && address < 0x300000) {
		return romWord(neoRoms.p, neoRoms.pSize, neo.bankBase + (address & 0xfffff), open);
	}
	if (address >= 0x400000 && address < 0x800000) {
		return neoPaletteRead(address);
	}
	if (address >= 0x800000 && address < 0xc00000) {
		neo.clock += 2 * NEO_MCLK_68K;  // the card's two wait states
		return neoCardRead(upper, address);
	}
	if (address >= 0xc00000 && address < 0xd00000) {
		return romWord(neoRoms.bios, neoRoms.biosSize, address & (neoRoms.biosSize - 1), open);
	}
	if (address >= 0xd00000 && address < 0xe00000 && !neoRoms.aes) {
		return romWord(neo.backup, sizeof(neo.backup), address & 0xffff, open);
	}
	switch (address >> 17) {
	case 0x18:  // 0x300000
		if (neoRoms.aes) {
			return (uint16_t) (player(0) << 8 | (open & 0xff));
		}
		if (address & 0x80) {
			return (uint16_t) (0xff00 | (neoInput.test ? 0x00 : 0x80));  // bit 6: 0, a JAMMA cabinet
		}
		return (uint16_t) (player(0) << 8 | (~neoInput.dip & 0xff));
	case 0x19: {  // 0x320000
		neoZ80Sync();
		uint16_t data = (uint16_t) (neo.soundReply << 8);
		if (!neoRoms.aes) {
			// Coins 1 and 2, service, coins 3 and 4 (low); bit 5 0, not a 4-slot board; the calendar's TP
			// and data out.
			unsigned const coins = (neoInput.coin & 3) | (neoInput.service ? 4 : 0) | (neoInput.coin & 0x0c) << 1;
			data |= (uint16_t) ((~coins & 0x1f) | neoRtcTp() << 6 | neoRtcData() << 7);
		}
		return data;
	}
	case 0x1a:  // 0x340000
		return (uint16_t) (player(1) << 8 | (neoRoms.aes ? (open & 0xff) : 0xff));
	case 0x1c:  // 0x380000
		return (uint16_t) ((neoRoms.aes ? 0x0000 : 0x8000) | memoryCardState() | startSelect() | 0x00ff);
	case 0x1e:  // 0x3c0000
		return neoLspcRead(address, upper, lower);
	default:
		return open;
	}
}

// REG_POUTPUT and the rest at 0x380000-0x3800ff, A1-A7 (the odd bytes).
static void ioControl(unsigned offset, uint8_t data) {
	switch (offset & 0x78) {
	case 0x00:
		neo.outputs = data;  // the controller ports' outputs (the mahjong panel's rows, the 4-player board)
		break;
	case 0x08:
		neo.cardBank = data & 7;
		break;
	case 0x28:
		if (!neoRoms.aes) {
			neoRtcWrite(data);
		}
		break;
	default:
		// 0x10 the slot (a 1-slot board), 0x18 and 0x20 the multi-slot boards' displays, 0x30 and 0x70 the
		// coin counters and lockouts: nothing to show.
		break;
	}
}

void neoBusWrite(unsigned upper, unsigned lower, uint32_t address, uint16_t data) {
	if (neoIoTrace && address >= 0x300000 && address < 0x400000) {
		neoIoTrace(neo.clock, address | !upper, data, upper && lower ? 2 : 1);
	}
	if (address >= 0x200000 && address < 0x300000) {
		if ((address & 0xfffff0) == 0x2ffff0) {
			selectBank(data);
		}
		return;
	}
	if (address >= 0x400000 && address < 0x800000) {
		neoPaletteWrite(address, data, upper, lower);
		return;
	}
	if (address >= 0x800000 && address < 0xc00000) {
		neo.clock += 2 * NEO_MCLK_68K;
		neoCardWrite(upper, address, data);
		return;
	}
	switch (address >> 17) {
	case 0x18:  // 0x300000
		if (lower) {
			neo.watchdogDeadline = neo.clock + NEO_WATCHDOG;
			nextEvent();
		}
		break;
	case 0x19:  // 0x320000
		if (upper) {
			neoZ80Sync();
			if (neoCommandTrace) {
				neoCommandTrace(neo.clock, (uint8_t) (data >> 8));
			}
			neoZ80Command((uint8_t) (data >> 8));
		}
		break;
	case 0x1c:  // 0x380000
		if (lower) {
			ioControl((address & 0xff) >> 1, (uint8_t) data);
		}
		break;
	case 0x1d:  // 0x3a0000
		if (lower) {
			unsigned const offset = (address & 0x1f) >> 1;
			setLatch(offset & 7, (offset >> 3) & 1);
		}
		break;
	case 0x1e:  // 0x3c0000
		neoLspcWrite(address, data, upper, lower);
		nextEvent();  // the timer may have moved
		break;
	}
}

_Static_assert(offsetof(struct NeoMachine, card) == offsetof(struct NeoMachine, backup) + 0x10000, "the save file is the two together");

uint8_t* neoSaveData(void) {
	return neo.backup;
}

void neoCardInsert(bool inserted) {
	neo.cardInserted = inserted;
}

void neoClockSet(int year, int month, int day, int weekday, int hour, int minute, int second) {
	neoRtcSet(year, month, day, weekday, hour, minute, second);
}

// Loading

static bool isNeoFile(const char* path) {
	size_t const n = strlen(path);
	return n > 4 && !strcasecmp(path + n - 4, ".neo");
}

static const uint8_t* region(int r, uint32_t* size) {
	*size = neoGame.region[r].size;
	return neoGame.region[r].data;
}

bool neoLoad(const char* path, const struct NeoConfig* config, char* problem, size_t size) {
	neoUnload();
	bool const ok = isNeoFile(path) ? neoFileLoad(&neoGame, path) : neoGameLoad(&neoGame, path);
	if (!ok) {
		snprintf(problem, size, "%s", neoGame.problem);
		neoGameFree(&neoGame);
		return false;
	}
	bool const ownBios = neoGame.region[NEO_R_SETBIOS].data != NULL;
	int bios = config->bios;
	if (bios < 0 && neoGame.set && (neoGame.set->flags & NEO_SET_JAPAN_BIOS)) {
		// The sets MAME starts on a Japanese BIOS (its mahjong panel's menus): the system's first.
		for (int i = 0; i < NEO_BIOS_COUNT && bios < 0; i++) {
			if (neoBiosFiles[i].system == config->system && !strncmp(neoBiosFiles[i].key, "japan", 5)) {
				bios = i;
			}
		}
	}
	if (!neoBiosLoad(&neoBios, config->system, bios, !ownBios, path, config->systemFolder)) {
		snprintf(problem, size, "%s", neoBios.problem);
		neoUnload();
		return false;
	}
	snprintf(problem, size, "%s%s%s", neoGame.problem, *neoGame.problem && *neoBios.problem ? "; " : "", neoBios.problem);
	memset(&neoRoms, 0, sizeof(neoRoms));
	neoRoms.aes = config->system == NEO_SYSTEM_AES;
	neoRoms.p = region(NEO_R_P, &neoRoms.pSize);
	if (ownBios) {
		neoRoms.bios = region(NEO_R_SETBIOS, &neoRoms.biosSize);
	} else {
		neoRoms.bios = neoBios.rom;
		neoRoms.biosSize = neoBios.romSize;
	}
	neoRoms.m = region(NEO_R_M, &neoRoms.mSize);
	neoRoms.sm1 = neoRoms.aes ? NULL : neoBios.sm1;
	neoRoms.s = region(NEO_R_S, &neoRoms.sSize);
	neoRoms.sfix = neoRoms.aes ? NULL : neoBios.sfix;
	neoRoms.zoom = neoBios.zoom;
	neoRoms.v1 = region(NEO_R_V1, &neoRoms.v1Size);
	neoRoms.v2 = region(NEO_R_V2, &neoRoms.v2Size);
	if (!neoLspcPrepare(&neoGame.region[NEO_R_C])) {
		snprintf(problem, size, "out of memory for the sprites");
		neoUnload();
		return false;
	}
	// What page 0x000000 shows while the BIOS's vectors are picked.
	memset(vectorPage, 0xff, sizeof(vectorPage));
	if (neoRoms.p) {
		memcpy(vectorPage, neoRoms.p, neoRoms.pSize < sizeof(vectorPage) ? neoRoms.pSize : sizeof(vectorPage));
	}
	if (neoRoms.bios) {
		memcpy(vectorPage, neoRoms.bios, 0x80);
	}
	loaded = true;
	neoPower();
	return true;
}

void neoUnload(void) {
	loaded = false;
	neoGameFree(&neoGame);
	neoBiosFree(&neoBios);
	memset(&neoRoms, 0, sizeof(neoRoms));
}

// Power: everything from nothing but what outlives it: the battery-backed RAM, the memory card and the
// calendar (the frontend's files).
void neoPower(void) {
	static uint8_t backup[sizeof(neo.backup)], card[sizeof(neo.card)];
	memcpy(backup, neo.backup, sizeof(backup));
	memcpy(card, neo.card, sizeof(card));
	uint8_t const inserted = neo.cardInserted;
	uint8_t time[sizeof(neo.rtc.time)];
	memcpy(time, neo.rtc.time, sizeof(time));
	memset(&neo, 0, sizeof(neo));
	memcpy(neo.backup, backup, sizeof(backup));
	memcpy(neo.card, card, sizeof(card));
	neo.cardInserted = inserted;
	memcpy(neo.rtc.time, time, sizeof(time));
	memset(neoVideo, 0, sizeof(neoVideo));
	neoAudioCount = 0;
	if (!loaded) {
		return;
	}
	// The board starts at the top of the vertical blank (line 240), as MAME's screen does: where the
	// LSPC's count is at power is anyone's guess, and the same start keeps the two comparable. A frame
	// ends there, so the first is a whole one.
	neo.line = NEO_VBLANK_LINE;
	neo.frameEnd = NEO_FRAME;
	neo.bankBase = neoRoms.pSize > 0x100000 ? 0x100000 : 0;
	neo.irqPending = NEO_IRQ_COLD;  // at power, not at a reset
	mapPages();
	neoRtcPower();
	neoLspcPower();
	neoYmSoundStart();
	neoYmPower();
	neoZ80Power();
	// The 68000 comes out of reset 44 master clocks in, so that it's where MAME's is: its reset takes
	// the manual's 40 clocks here, 62 in MAME's. Where it is against the LSPC at power is anyone's
	// guess on a board, so this costs nothing and keeps the two comparable.
	neo.clock = 44;
	neo68kPower();
	neo68kReset();
	neo.watchdogDeadline = NEO_WATCHDOG;
	neoIrqUpdate();
	neoLspcLineStart();  // line 240's sprites
	nextEvent();
}

void neoRunFrame(void) {
	if (!loaded) {
		return;
	}
	neo68kRun(neo.frameEnd);
	if (neo.clock >= neo.nextEvent) {
		neoEvents();  // the last line drawn
	}
	neoZ80Sync();
	neoYmFrame(neo.frameEnd);
	neo.frameEnd += NEO_FRAME;
}

// States: the machine, then the processors and the sound chip's insides.

static const char stateTag[8] = "arqNEO1";

size_t neoStateSize(void) {
	return sizeof(stateTag) + sizeof(neo) + neo68kStateSize() + neoZ80StateSize() + neoYmStateSize();
}

void neoStateSave(void* data) {
	uint8_t* p = data;
	memcpy(p, stateTag, sizeof(stateTag));
	p += sizeof(stateTag);
	memcpy(p, &neo, sizeof(neo));
	p += sizeof(neo);
	neo68kStateSave(p);
	p += neo68kStateSize();
	neoZ80StateSave(p);
	p += neoZ80StateSize();
	neoYmStateSave(p);
}

bool neoStateLoad(const void* data, size_t size) {
	const uint8_t* p = data;
	if (!loaded || size < neoStateSize() || memcmp(p, stateTag, sizeof(stateTag))) {
		return false;
	}
	p += sizeof(stateTag);
	memcpy(&neo, p, sizeof(neo));
	p += sizeof(neo);
	neo68kStateLoad(p);
	p += neo68kStateSize();
	neoZ80StateLoad(p);
	p += neoZ80StateSize();
	neoYmStateLoad(p);
	mapPages();
	neoPaletteRefresh();
	neoIrqUpdate();
	return true;
}
