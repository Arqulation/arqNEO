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
//
// The Neo Geo CD is an AES whose cartridge is RAM, with its own hardware past 0x800000: src/cd.c has
// its map and answers those addresses.

#include "decrypt.h"
#include "machine.h"
#include "neofile.h"
#include "zip.h"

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

static uint8_t vectorPage[0x10000];   // the program's first 64 KB with the BIOS's vectors over its first 128 bytes
static uint8_t programPage[0x10000];  // the program's first 64 KB (with what a cartridge's chips put over it)
static bool loaded;
bool neoMameTiming;
unsigned neoWatchdogResets;
static uint64_t frameFrom;  // where the frame being run started (neoRunFrame)

// The slots: the games in slots 1 on (slot 0's is neoGame), each slot's part of neoRoms, the state of
// each slot's chips that isn't in `neo` (cartio's, while it's parked) and how many slots the board has.
static struct NeoGame moreGames[NEO_SLOTS_MAX - 1];
static struct NeoRoms slotRoms[NEO_SLOTS_MAX];
static uint8_t* chipState[NEO_SLOTS_MAX];
static size_t chipStateSize[NEO_SLOTS_MAX];
static int boardSlots;
static void switchSlot(int slot);

// Pages

static const uint8_t* romPage(const uint8_t* rom, uint32_t size, uint32_t at) {
	return rom && at + 0x10000 <= size ? rom + at : NULL;
}

static void mapProgram(void) {
	if (neoRoms.cd) {
		neoCdMapProgram();
		return;
	}
	neoReadPage[0x00] = (neo.latch & NEO_LATCH_CART_VECTORS) ? programPage : vectorPage;
	for (unsigned p = 1; p < 0x10; p++) {
		neoReadPage[p] = romPage(neoRoms.p, neoRoms.pSize, p << 16);
	}
	neoCartMapProgram();
}

void neoMapBank(void) {
	for (unsigned p = 0; p < 0x10; p++) {
		neoReadPage[0x20 + p] = (neoWindowPlain >> p) & 1 ? romPage(neoRoms.p, neoRoms.pSize, neo.bankBase + (p << 16)) : NULL;
	}
}

void neoProgramPatch(uint32_t address, uint16_t word) {
	memcpy(programPage + (address & 0xfffe), &word, 2);
	if (address >= 0x80) {
		memcpy(vectorPage + (address & 0xfffe), &word, 2);
	}
}

static void mapBackup(void) {
	for (unsigned p = 0xd0; p < 0xe0; p++) {
		neoReadPage[p] = neoRoms.aes ? NULL : neo.backup;
		neoWritePage[p] = !neoRoms.aes && (neo.latch & NEO_LATCH_SRAM_UNLOCK) ? neo.backup : NULL;
	}
}

// A PCB's two BIOSes (neoCartDualBios), banked by DIP switch 3's line as MAME has it: switch on (the line
// low, MAME's default) the second, Asia's; off the first, Japan's. Looked at as each frame starts.
static const uint8_t* pcbBios;

static void pickPcbBios(void) {
	if (!pcbBios) {
		return;
	}
	const uint8_t* const bios = pcbBios + ((neoInput.dip & 0x04) ? 0x20000 : 0);
	if (bios == neoRoms.bios) {
		return;
	}
	neoRoms.bios = bios;
	neoRoms.biosSize = 0x20000;
	for (unsigned p = 0xc0; p < 0xd0; p++) {
		neoReadPage[p] = romPage(neoRoms.bios, neoRoms.biosSize, (p << 16) & (neoRoms.biosSize - 1));
	}
	memcpy(vectorPage, neoRoms.bios, 0x80);
}

static void mapPages(void) {
	memset(neoReadPage, 0, sizeof(neoReadPage));
	memset(neoWritePage, 0, sizeof(neoWritePage));
	mapProgram();
	if (!neoRoms.cd) {
		for (unsigned p = 0x10; p < 0x20; p++) {
			neoReadPage[p] = neo.ram;
			neoWritePage[p] = neo.ram;
		}
		neoMapBank();
	}
	for (unsigned p = 0xc0; p < 0xd0; p++) {
		neoReadPage[p] = romPage(neoRoms.bios, neoRoms.biosSize, (p << 16) & (neoRoms.biosSize - 1));
	}
	mapBackup();
}

// Slots
//
// A one-slot board's cartridge is slot 0. A multi-slot board (MV-2F, MV-4F, MV-6F) has 2, 4 or 6, one
// picked at a time by a write to 0x380021: the program, the Z80's program, the fix layer's and the
// sprites' tiles and the sound samples are then the picked cartridge's. Each cartridge keeps its own
// chips (its program's bank, its Z80's banks, its protection chips, its RAM); while another is picked
// they wait in neo.parked and chipState. The board doesn't reset the Z80 or the sound chip for a slot:
// the BIOS asks the sound driver to wait in its RAM first (command 1), and to start again once the new
// cartridge's program is in (command 3).

static struct NeoGame* slotGame(int slot) {
	return slot ? &moreGames[slot - 1] : &neoGame;
}

// The slot's ROMs and chips put in: neoRoms' cartridge half, the program's first page, the board.
static void pickSlot(int slot) {
	const struct NeoRoms* const r = &slotRoms[slot];
	neoRoms.p = r->p, neoRoms.pSize = r->pSize;
	neoRoms.m = r->m, neoRoms.mSize = r->mSize;
	neoRoms.s = r->s, neoRoms.sSize = r->sSize;
	neoRoms.sprites = r->sprites, neoRoms.spriteMask = r->spriteMask;
	neoRoms.sRows = r->sRows;
	neoRoms.v1 = r->v1, neoRoms.v1Size = r->v1Size;
	neoRoms.v2 = r->v2, neoRoms.v2Size = r->v2Size;
	// What page 0x000000 shows: the program's first 64 KB, and while the BIOS's vectors are picked
	// those over its first 128 bytes.
	memset(programPage, 0xff, sizeof(programPage));
	if (neoRoms.p) {
		memcpy(programPage, neoRoms.p, neoRoms.pSize < sizeof(programPage) ? neoRoms.pSize : sizeof(programPage));
	}
	memcpy(vectorPage, programPage, sizeof(vectorPage));
	if (neoRoms.bios) {
		memcpy(vectorPage, neoRoms.bios, 0x80);
	}
	struct NeoGame* const g = slotGame(slot);
	neoCartLoad(g->cart, g->region[NEO_R_S].data, g->region[NEO_R_S].size);
	neo.lspc.fixBanks = neoCartChips(g->cart).fixBanks;
}

static void park(int slot) {
	neo.parked[slot].regs = neo.cart;
	neo.parked[slot].bankBase = neo.bankBase;
	memcpy(neo.parked[slot].z80Bank, neo.z80Bank, sizeof(neo.z80Bank));
	if (chipStateSize[slot]) {
		neoCartStateSave(chipState[slot]);
	}
}

static void unpark(int slot) {
	neo.cart = neo.parked[slot].regs;
	neo.bankBase = neo.parked[slot].bankBase;
	memcpy(neo.z80Bank, neo.parked[slot].z80Bank, sizeof(neo.z80Bank));
	if (chipStateSize[slot]) {
		neoCartStateLoad(chipState[slot]);
	}
}

// The picked slot's memory mapped for both processors.
static void mapSlot(void) {
	mapPages();
	if (!neoRoms.cd) {
		neoCartRestore();
	}
	neoZ80Map();
}

static void switchSlot(int slot) {
	if (slot == neo.slot) {
		return;
	}
	neoZ80Sync();            // the Z80 caught up on the old cartridge's program
	neoYmRun(neo.z80Clock);  // and the sound on its samples
	park(neo.slot);
	neo.slot = (uint8_t) slot;
	pickSlot(slot);
	unpark(slot);
	mapSlot();
}

// What the cartridges' own reset does, to each (at power, then at each of the watchdog's), after the
// Z80's.
static void resetSlots(bool power) {
	int const picked = neo.slot;
	uint8_t start[sizeof(neo.z80Bank)];  // the Z80's banks as its reset left them
	memcpy(start, neo.z80Bank, sizeof(start));
	park(picked);
	for (int slot = boardSlots - 1; slot >= 0; slot--) {
		neo.slot = (uint8_t) slot;
		pickSlot(slot);
		unpark(slot);
		memcpy(neo.z80Bank, start, sizeof(start));
		if (power) {
			neoCartPower();
			neo.bankBase = neoRoms.pSize > 0x100000 ? 0x100000 : 0;
		} else {
			neoCartReset();
		}
		park(slot);
	}
	neo.slot = (uint8_t) picked;
	pickSlot(picked);
	unpark(picked);
	mapSlot();
}

// Events

// Lines in order: 0 to 263 round, and after a restart 264 to 519 (the LSPC's counts 0x000-0x0ff) into 0.
static unsigned linesOn(unsigned line, uint64_t n) {
	if (line >= NEO_RESTART_LINE) {
		if (n < (uint64_t) (NEO_RESTART_END - line)) {
			return line + (unsigned) n;
		}
		n -= NEO_RESTART_END - line;
		line = 0;
	}
	return (unsigned) ((line + n) % NEO_LINES);
}

// The LSPC's count of lines on a line: 0x100-0x1ff, then 0xf8-0xff; after a restart 0x000-0x0ff.
static unsigned rasterOf(unsigned line) {
	return line >= NEO_RESTART_LINE ? line - NEO_RESTART_LINE : line < 0x100 ? line + 0x100 : line - 0x100 + 0xf8;
}

// The count at `clock` (the 68000's time, at most a few hundred clocks past the line's start that's
// been dealt with): it changes NEO_RASTER_CHANGE_AT into a line, at the pixel counter's 0x100, as the
// vertical blank's edges do (the MiSTer core's netlist); MAME's at the line's start.
unsigned neoRaster(uint64_t clock) {
	uint64_t const into = neoMameTiming ? 0 : NEO_RASTER_CHANGE_AT;
	if (clock < neo.lineStart + into) {
		return rasterOf(neo.lineBefore);
	}
	return rasterOf(linesOn(neo.line, (clock - into - neo.lineStart) / NEO_LINE));
}

// The vertical blank starts on line 240 (0x1f0), and after a restart on line 504 (0x0f0) as well.
static bool vblankLine(unsigned line) {
	return line == NEO_VBLANK_LINE || line == NEO_RESTART_VBLANK_LINE;
}

static uint64_t vblankIrqAt(void) {
	return vblankLine(neo.line) && !(neo.lineDone & 1) ? neo.lineStart + NEO_VBLANK_IRQ_AT : UINT64_MAX;
}

static uint64_t timerReloadAt(void) {
	return vblankLine(neo.line) && !(neo.lineDone & 2) ? neo.lineStart + NEO_TIMER_RELOAD_AT : UINT64_MAX;
}

// The auto animation steps as the count of lines' bit 8 rises (0x0ff to 0x100, line 0), the LSPC's
// netlist has it; MAME steps it at the sync (line 256).
static uint64_t animationAt(void) {
	if (neo.lineDone & 4) {
		return UINT64_MAX;
	}
	if (neoMameTiming) {
		return neo.line == NEO_VSYNC_LINE ? neo.lineStart : UINT64_MAX;
	}
	return neo.line == 0 ? neo.lineStart + NEO_RASTER_CHANGE_AT : UINT64_MAX;
}

static void nextEvent(void) {
	uint64_t next = neo.lineStart + NEO_LINE;
	uint64_t const vblank = vblankIrqAt(), reload = timerReloadAt(), animation = animationAt();
	if (vblank < next) {
		next = vblank;
	}
	if (reload < next) {
		next = reload;
	}
	if (animation < next) {
		next = animation;
	}
	if (neo.lspc.timerArmed && neo.lspc.timerDeadline < next) {
		next = neo.lspc.timerDeadline;
	}
	if (neo.watchdogDeadline < next) {
		next = neo.watchdogDeadline;
	}
	if (neoRoms.cd && neoCd.drive.nextTick < next) {
		next = neoCd.drive.nextTick;
	}
	neo.nextEvent = next;
}

void neoScheduleEvent(uint64_t at) {
	if (at < neo.nextEvent) {
		neo.nextEvent = at;
	}
}

// The level the 68000 is asked for. On the Neo Geo CD an interrupt comes once: those the 68000 has
// taken (neoCd.irqTaken) don't count until they come again, and the CD's own two are on level 2.
void neoIrqUpdate(void) {
	int level = 0;
	if (neoRoms.cd) {
		uint8_t const lines = neo.irqPending & (uint8_t) ~neoCd.irqTaken;
		level = (lines & (NEO_IRQ_COLD | NEO_IRQ_TIMER)) ? 3 : neoCd.irqSources ? 2 : (lines & NEO_IRQ_VBLANK) ? 1 : 0;
	} else if (neo.irqPending & NEO_IRQ_COLD) {
		level = 3;
	} else if (neo.irqPending & NEO_IRQ_TIMER) {
		level = 2;
	} else if (neo.irqPending & NEO_IRQ_VBLANK) {
		level = 1;
	}
	neo68kIrq(level);
}

void neoIrqRaise(uint8_t irq) {
	if (neoRoms.cd) {
		neoCdIrqRaise(irq);
		return;
	}
	neo.irqPending |= irq;
	neoIrqUpdate();
}

void neoZ80Sync(void) {
	neoZ80Run(neo.clock);
}

// The watchdog (in NEO-B1, or the Neo Geo CD's NEO-GRC) is a 4-bit count of frames: it steps as each
// vertical blank ends (BNKB rising, line 0x110), a kick (a write to 0x300001) sets it to 0, and at 8 it
// pulls /RESET, which it lets go when the count comes round to 0 again, 8 frames later (the MiSTer core's
// netlist and the neogeodev wiki). Left alone it resets the board 7 to 8 frames after its last kick, as
// the kick falls in the frame. At power the count starts at 8, so /RESET is held for 8 frames then too.
// The Neo Geo CD's counts only while 0xff016f is 0.

// The `n`th end of a vertical blank after `clock` (from 1): line 16 (0x110) each frame, and after a
// restart line 280 (0x010) first, 256 lines before line 16.
static uint64_t blankEndAfter(uint64_t clock, unsigned n) {
	uint64_t start = neo.lineStart;
	unsigned line = neo.line;
	if (line >= NEO_RESTART_LINE) {
		if (line <= NEO_RESTART_BLANK_END_LINE) {
			uint64_t const at = start + (uint64_t) (NEO_RESTART_BLANK_END_LINE - line) * NEO_LINE + NEO_RASTER_CHANGE_AT;
			if (at > clock && --n == 0) {
				return at;
			}
		}
		start += (uint64_t) (NEO_RESTART_END - line) * NEO_LINE;
		line = 0;
	}
	uint64_t at = start + (uint64_t) ((NEO_BLANK_END_LINE - line + NEO_LINES) % NEO_LINES) * NEO_LINE + NEO_RASTER_CHANGE_AT;
	while (at <= clock) {
		at += NEO_FRAME;
	}
	return at + (uint64_t) (n - 1) * NEO_FRAME;
}

// Its count at 0 from `clock`: the reset at its eighth step.
static void watchdogFrom(uint64_t clock) {
	neo.watchdogDeadline = neoRoms.cd && !neoCd.watchdogOn ? UINT64_MAX : blankEndAfter(clock, 8);
}

static void kickWatchdog(void) {
	watchdogFrom(neo.clock);
}

void neoWatchdogKick(void) {
	if (!neo.resetHeld) {
		kickWatchdog();
		nextEvent();
	}
}

static void setLatch(unsigned output, unsigned value);

// What /RESET does to the board besides the 68000, from `at`: the latch clears, so the BIOS's vectors,
// fix layer and Z80 program are back; the Z80 and the sound chip stop and are reset, the LSPC's mode
// bits go off, and the cartridge's chips (or the Neo Geo CD's registers) are reset.
static void resetBoard(uint64_t at) {
	neoZ80Sync();
	for (unsigned q = 0; q < 8; q++) {
		setLatch(q, 0);
	}
	neoZ80Reset();
	neoYmPower();
	if (neoRoms.cd) {
		neoCdReset();
	} else if (boardSlots > 1) {
		resetSlots(false);
	} else {
		neoCartReset();
	}
	neoLspcTimerReset(at);
}

// The watchdog's /RESET, held for 8 frames from `at`: the board reset, and the 68000 stopped.
static void reset(uint64_t at) {
	neoWatchdogResets++;
	resetBoard(at);
	neo68kHalt();
	neo.resetHeld = 1;
	neo.watchdogDeadline = blankEndAfter(at, 8);
}

// /RESET's rising edge at `at` makes the LSPC's nRESETP, which starts its counters again (the MiSTer
// core's netlist: videosync.v, lspc2_clk.v): the count of lines at 0, which it never comes to
// otherwise, and the pixel counter at 0xf8, so the count steps to 1 eight pixels later. The lines
// 0x000-0x0ff are lines 264-519 here, with their own vertical blank (0x010-0x0ef shown, at the sync,
// so nothing of them reaches the screen), and after 0x0ff the count goes on at 0x100 as ever. The
// vertical blank is forced on: if it was off, the vertical blank interrupt comes. The auto animation's
// count is cleared; its frame count and the timer's reload value aren't. The frame in progress runs
// on to the first vertical blank, at 0x0f0.
static void restart(uint64_t at) {
	unsigned const raster = neoRaster(at);
	bool const shown = (raster >= 0x110 && raster < 0x1f0) || (raster >= 0x010 && raster < 0x0f0);
	neo.lineBefore = neo.line;
	neo.line = NEO_RESTART_LINE;
	neo.lineStart = at + 8 * NEO_MCLK_PIXEL - NEO_RASTER_CHANGE_AT - NEO_LINE;  // 0x001's start, a line on
	neo.lineDone = 0;
	// (Though no later than two frames from the frame's start: the 68000's RESET over and over, sooner
	// than every 0x0f0 lines, would hold the vertical blank off for good, and the frame with it.)
	uint64_t const vblank = neo.lineStart + (uint64_t) (NEO_RESTART_VBLANK_LINE - NEO_RESTART_LINE) * NEO_LINE;
	uint64_t const latest = frameFrom + 2 * (uint64_t) NEO_FRAME;
	neo.frameEnd = vblank < latest ? vblank : latest > at ? latest : at;
	neoLspcRestart();
	if (shown) {
		neoIrqRaise(NEO_IRQ_VBLANK);
	}
}

// And when the watchdog lets /RESET go: the 68000 starts from the vectors, the Z80 from 0, the LSPC's
// counters start again and its timer's counter is cleared, and the LSPC asks for the cold boot
// interrupt (its flop takes /RESET's rising edge, as MAME's reset raises it too).
static void resetEnd(uint64_t at) {
	neoZ80Sync();
	neo.resetHeld = 0;
	if (!neoMameTiming) {
		restart(at);
	}
	neoLspcTimerReset(at);
	neo68kReset();
	neoIrqRaise(NEO_IRQ_COLD);
	watchdogFrom(at);
}

// The 68000's RESET instruction pulls the same /RESET for 124 of its 128 idle clocks (Charles
// MacDonald's notes; NEO-B1's output is open collector so that it can, the MiSTer core's comment says):
// the board is reset as by the watchdog, but not the 68000, which drives the line, nor the watchdog's
// count. When it lets go the LSPC's counters start again and the cold boot interrupt comes, as after the
// watchdog. MAME's does nothing.
void neoResetPulled(unsigned clocks) {
	uint64_t const end = neo.clock + NEO_MCLK_68K * (uint64_t) clocks;
	if (neoMameTiming || clocks < 124) {
		neo.clock = end;
		return;
	}
	if (neo.clock >= neo.nextEvent) {
		neoEvents();
	}
	resetBoard(neo.clock);
	neo.resetPulled = 1;
	neo.clock += NEO_MCLK_68K * 124;
	if (neo.clock >= neo.nextEvent) {
		neoEvents();  // the lines meanwhile
	}
	neoZ80Sync();  // held through it
	neo.resetPulled = 0;
	// The watchdog's count goes on, but its steps (the vertical blank's ends) come by the new count of
	// lines: those it has to go, from the old.
	uint64_t const deadline = neo.watchdogDeadline;
	unsigned steps = 8;
	for (unsigned k = 1; deadline != UINT64_MAX && k <= 8; k++) {
		if (blankEndAfter(neo.clock, k) >= deadline) {
			steps = k;
			break;
		}
	}
	restart(neo.clock);
	if (deadline != UINT64_MAX) {
		neo.watchdogDeadline = blankEndAfter(neo.clock, steps);
	}
	neoLspcTimerReset(neo.clock);
	neoIrqRaise(NEO_IRQ_COLD);
	nextEvent();
	neo.clock = end;
}

static void lineStart(void) {
	neo.lineStart += NEO_LINE;
	neo.lineBefore = neo.line;
	neo.line = (uint16_t) linesOn(neo.line, 1);
	neo.lineDone = 0;
	neoLspcLineStart();
}

void neoEvents(void) {
	for (;;) {
		// The earliest due first.
		uint64_t const line = neo.lineStart + NEO_LINE, vblank = vblankIrqAt(), reload = timerReloadAt();
		uint64_t const timer = neo.lspc.timerArmed ? neo.lspc.timerDeadline : UINT64_MAX;
		uint64_t const drive = neoRoms.cd ? neoCd.drive.nextTick : UINT64_MAX;
		uint64_t const animation = animationAt();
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
		if (drive < first) {
			first = drive, which = 5;
		}
		if (animation < first) {
			first = animation, which = 6;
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
			neoIrqRaise(NEO_IRQ_VBLANK);
			break;
		case 2:
			neo.lineDone |= 2;
			neoLspcTimerReload(first);
			break;
		case 3:
			neoLspcTimerDue();
			break;
		case 4:
			if (neo.resetHeld) {
				resetEnd(first);
			} else {
				reset(first);
			}
			break;
		case 5:
			neoCdTick();
			break;
		case 6:
			neo.lineDone |= 4;
			neoLspcAnimationStep();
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
void neoSelectBank(uint16_t data) {
	uint32_t const size = neoRoms.pSize;
	if (size <= 0x100000 && (data & 7)) {
		return;
	}
	unsigned bank = data & 7;
	if ((bank + 1) * 0x100000u >= size) {
		bank = 0;
	}
	neo.bankBase = (bank + 1) * 0x100000u;
	neoMapBank();
}

// Inputs
//
// The MVS takes its players' controls through the JAMMA edge connector, where the cabinet's wiring (a
// device of MAME's bus/neogeo_ctrl) puts joysticks, dials, a trackball or the four-player board, and
// through two 15-pin ports where the mahjong panel goes; the AES through its two 15-pin ports alone.
// REG_POUTPUT's bits (neo.outputs) tell them what to give: bits 0-2 port 1's, 3-5 port 2's, all six the
// edge's. A byte read is active low throughout.

static int controls;  // enum NeoControls, the cabinet's (neoControls)

int neoControls(void) {
	return controls;
}

uint8_t neoCabinetSwitches(void) {
	if (neoRoms.aes) {
		return 0;
	}
	if (neoCartDualBios(neoGame.cart)) {
		return 1 << 2;  // as MAME has it, the switch on: the second BIOS
	}
	switch (controls) {
	case NEO_CONTROLS_MAHJONG:
		return 1 << 2;
	case NEO_CONTROLS_FOUR_PLAYERS:
		return 1 << 1;
	default:
		return 0;
	}
}

static void pickControls(void) {
	controls = neoGame.set ? neoGame.set->controls : neoGame.controls;
	if (neoRoms.aes && controls != NEO_CONTROLS_MAHJONG) {
		controls = NEO_CONTROLS_JOYSTICK;
	}
}

static uint8_t joystick(int p) {
	return (uint8_t) ~neoInput.joypad[p];
}

// The mahjong panel's rows that the port's three outputs pick, together.
static uint8_t mahjongRows(unsigned select) {
	uint8_t rows = 0xff;
	for (unsigned r = 0; r < 3; r++) {
		if ((select >> r) & 1) {
			rows &= (uint8_t) ~((neoInput.mahjong >> (8 * r)) & 0x7f);
		}
	}
	return rows;
}

// The edge connector's two player bytes (0x300000 and 0x340000's high bytes).
static uint8_t edgePlayer(int n) {
	unsigned const select = neo.outputs & 0x3f;
	switch (controls) {
	case NEO_CONTROLS_MAHJONG:
	case NEO_CONTROLS_PANEL:
		return 0xff;  // nothing on the edge's player lines
	case NEO_CONTROLS_FOUR_PLAYERS: {
		// Output 0 picks players 1 and 2 or 3 and 4; output 2 holds one of their buttons A (or B) down.
		unsigned const half = select & 1;
		uint8_t const held = (select & 4) ? (uint8_t) (1u << (half | 4)) : 0;
		return (uint8_t) (joystick((int) (half << 1) | n) & ~held);
	}
	case NEO_CONTROLS_DIAL:
		if (select & 1) {
			// The joystick and three buttons; button 1 is wired to bits 4 and 7.
			unsigned held = neoInput.joypad[n] & 0x7f;
			if (held & NEO_A) {
				held |= 0x80;
			}
			return (uint8_t) ~held;
		}
		return neoInput.dial[n];
	case NEO_CONTROLS_TRACKBALL:
		if (n == 0) {
			return (uint8_t) ~neoInput.trackball[select & 1];  // x or y, as the counter reads it
		}
		// The two players' two buttons.
		return (uint8_t) ~((neoInput.joypad[0] & (NEO_A | NEO_B)) | (neoInput.joypad[1] & (NEO_A | NEO_B)) << 2);
	default:
		return joystick(n);
	}
}

// The edge's starts: bit 0 player 1's, bit 2 player 2's (the four-player board's output 0 picks players
// 3 and 4's).
static unsigned edgeStarts(void) {
	unsigned start = neoInput.start;
	switch (controls) {
	case NEO_CONTROLS_MAHJONG:
	case NEO_CONTROLS_PANEL:
		return 0xff;
	case NEO_CONTROLS_FOUR_PLAYERS:
		if (neo.outputs & 1) {
			start >>= 2;
		}
		break;
	case NEO_CONTROLS_TRACKBALL:
		start &= 1;
		break;
	}
	return ~((start & 1) | (start & 2) << 1) & 0xff;
}

// The MVS's players 1 and 2: the edge, and on port 1 the mahjong panel.
static uint8_t mvsPlayer(int n) {
	uint8_t bits = edgePlayer(n);
	if (n == 0 && controls == NEO_CONTROLS_MAHJONG) {
		bits &= mahjongRows(neo.outputs & 7);
	}
	return bits;
}

// The AES's port n + 1: a joystick, whose button D reads held while the port's output 2 is set, or the
// mahjong panel.
static uint8_t aesPort(int n) {
	unsigned const select = (neo.outputs >> (3 * n)) & 7;
	if (n == 0 && controls == NEO_CONTROLS_MAHJONG) {
		return mahjongRows(select);
	}
	return (uint8_t) (joystick(n) & ((select & 4) ? 0x7f : 0xff));
}

// Starts and selects at 0x380000: bit 8 player 1's start, 9 its select, 10 player 2's start, 11 its
// select; low.
static uint16_t startSelect(void) {
	unsigned bits;
	if (neoRoms.aes) {
		bits = 0;
		for (int n = 0; n < 2; n++) {
			unsigned port = ~((neoInput.start >> n & 1) | (neoInput.select >> n & 1) << 1) & 3;
			if (n == 0 && controls == NEO_CONTROLS_MAHJONG && (neo.outputs & 4)) {
				port &= ~2u;  // the panel's select reads held while its row 2 is picked
			}
			bits |= port << (2 * n);
		}
	} else {
		// The edge's starts; a mahjong panel's start; the 15-pin ports' selects, which a one-slot board's
		// cabinet leaves unplugged. A multi-slot board has its next and previous game buttons there.
		bits = edgeStarts() | ~0x05u;
		if (controls == NEO_CONTROLS_MAHJONG) {
			bits &= (~neoInput.start & 1) | ~0x03u;
		}
		if (boardSlots > 1) {
			bits &= ~((neoInput.select & 1 ? 0x02u : 0) | (neoInput.select & 2 ? 0x08u : 0));
		}
	}
	return (uint16_t) ((bits & 15) << 8);
}

static uint16_t memoryCardState(void) {
	return neoCardPresent() ? 0x0000 : 0x7000;  // bits 12-13 the card's two detect pins, 14 its write protect
}

uint16_t neoBusRead(unsigned upper, unsigned lower, uint32_t address) {
	uint16_t const open = neo68kOpenBus();
	if (neoRoms.cd && (address < 0x300000 || (address >= 0x800000 && (address < 0xc00000 || address >= 0xd00000)))) {
		return neoCdRead(upper, lower, address, open);
	}
	if (address < 0x100000) {
		if (address < 0x10000) {
			return neoRomWord(neo.latch & NEO_LATCH_CART_VECTORS ? programPage : vectorPage, 0x10000, address, open);
		}
		return neoCartRead(upper, lower, address, open);
	}
	if (address >= 0x200000 && address < 0x300000) {
		return neoCartRead(upper, lower, address, open);
	}
	if (address >= 0x400000 && address < 0x800000) {
		return neoPaletteRead(address);
	}
	if (address >= 0x800000 && address < 0xc00000) {
		neo.clock += 2 * NEO_MCLK_68K;  // the card's two wait states
		return neoCardRead(upper, address);
	}
	if (address >= 0xc00000 && address < 0xd00000) {
		return neoRomWord(neoRoms.bios, neoRoms.biosSize, address & (neoRoms.biosSize - 1), open);
	}
	if (address >= 0xd00000 && address < 0xe00000 && !neoRoms.aes) {
		return neoRomWord(neo.backup, sizeof(neo.backup), address & 0xffff, open);
	}
	switch (address >> 17) {
	case 0x18:  // 0x300000
		if (neoRoms.aes) {
			return (uint16_t) (aesPort(0) << 8 | (open & 0xff));
		}
		if (address & 0x80) {
			// Bit 6 set on the 4- and 6-slot boards (the BIOS's count of slots: 2, or 4 or 6 by 0x320001's
			// bit 5).
			return (uint16_t) (0xff00 | (neoInput.test ? 0x00 : 0x80) | (boardSlots >= 4 ? 0x40 : 0x00));
		}
		if (controls == NEO_CONTROLS_PANEL) {
			return (uint16_t) (joystick(0) << 8 | (~neoInput.dip & 0xff));  // the panel's stick and buttons
		}
		return (uint16_t) (mvsPlayer(0) << 8 | (~neoInput.dip & 0xff));
	case 0x19: {  // 0x320000
		neoZ80Sync();
		uint16_t data = (uint16_t) (neo.soundReply << 8);
		if (!neoRoms.aes) {
			// Coins 1 and 2, service, coins 3 and 4 (low); bit 5 set on the one- and six-slot boards (with
			// 0x300081's bit 6 the board's slots: a survey of every board by the diagnostics BIOS's author,
			// docs/OPEN-QUESTIONS.md); the calendar's TP and data out. A board with its own panel takes the
			// coins there.
			unsigned const coins = controls == NEO_CONTROLS_PANEL ? 0 :
				(neoInput.coin & 3) | (neoInput.service ? 4 : 0) | (neoInput.coin & 0x0c) << 1;
			data |= (uint16_t) ((~coins & 0x1f) | (boardSlots == 6 || boardSlots == 1 ? 0x20 : 0) | neoRtcTp() << 6 | neoRtcData() << 7);
		}
		return data;
	}
	case 0x1a:  // 0x340000
		if (neoRoms.aes) {
			return (uint16_t) (aesPort(1) << 8 | (open & 0xff));
		}
		return (uint16_t) (mvsPlayer(1) << 8 | 0xff);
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
	case 0x10:
		// The slot, on a multi-slot board (one it hasn't, as MAME has it, ignored).
		if (data < boardSlots) {
			switchSlot(data);
		}
		break;
	case 0x18:
		// REG_LEDLATCHES: a display takes the data as its bit falls (the neogeodev wiki): bit 4 player 1's
		// credits, 5 player 2's, 3 the marquee's panel. The data comes inverted.
		if (!neoRoms.aes) {
			unsigned const falls = neo.ledLatches & ~data;
			for (unsigned i = 0; i < 3; i++) {
				if (falls & (i == NEO_DISPLAY_MARQUEE ? 0x08u : 0x10u << i)) {
					neo.displays[i] = (uint8_t) ~neo.ledData;
				}
			}
			neo.ledLatches = data;
		}
		break;
	case 0x20:
		neo.ledData = data;
		break;
	case 0x28:
		if (!neoRoms.aes) {
			neoRtcWrite(data);
		}
		break;
	default:
		// 0x30 and 0x70, the coin counters and lockouts: nothing to show.
		break;
	}
}

void neoBusWrite(unsigned upper, unsigned lower, uint32_t address, uint16_t data) {
	if (neoIoTrace && address >= 0x300000 && address < 0x400000) {
		neoIoTrace(neo.clock, address | !upper, data, upper && lower ? 2 : 1);
	}
	if (neoRoms.cd && neoCdWrite(upper, lower, address, data)) {
		return;
	}
	if (address >= 0x200000 && address < 0x300000) {
		neoCartWrite(upper, lower, address, data);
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
	case 0x00:
		neoCartProgramWrite(address);
		break;
	case 0x18:  // 0x300000
		if (lower) {
			neoWatchdogKick();
		}
		break;
	case 0x19:  // 0x320000
		if (upper) {
			neoZ80Sync();
			if (neoCommandTrace) {
				neoCommandTrace(neo.clock, (uint8_t) (data >> 8));
			}
			if (!neoRoms.cd || !neoCdSoundCommand((uint8_t) (data >> 8))) {
				neoZ80Command((uint8_t) (data >> 8));
			}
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

_Static_assert(offsetof(struct NeoMachine, card) == offsetof(struct NeoMachine, backup) + 0x10000 &&
	offsetof(struct NeoMachine, cartRam) == offsetof(struct NeoMachine, card) + 0x800 &&
	sizeof(struct NeoMachine) - offsetof(struct NeoMachine, cartRam) - sizeof(neo.cartRam) < _Alignof(struct NeoMachine),
	"the save file is the three together, at the end");

uint8_t* neoSaveData(void) {
	return loaded && neoRoms.cd ? neoCd.backup : neo.backup;
}

bool neoDisplays(uint8_t values[NEO_DISPLAYS]) {
	if (!loaded || neoRoms.aes) {
		return false;
	}
	memcpy(values, neo.displays, NEO_DISPLAYS);
	return true;
}

size_t neoSaveSize(void) {
	if (loaded && neoRoms.cd) {
		return sizeof(neoCd.backup);
	}
	int slots = 0;  // up to the last slot whose cartridge keeps its RAM
	for (int slot = 0; loaded && slot < boardSlots; slot++) {
		if (neoCartChips(slotGame(slot)->cart).battery) {
			slots = slot + 1;
		}
	}
	return sizeof(neo.backup) + sizeof(neo.card) + (size_t) slots * sizeof(neo.cartRam[0]);
}

int neoSlots(void) {
	return loaded ? boardSlots : 1;
}

void neoCardInsert(bool inserted) {
	neo.cardInserted = inserted;
}

void neoClockSet(int year, int month, int day, int weekday, int hour, int minute, int second) {
	neoRtcSet(year, month, day, weekday, hour, minute, second);
}

// Loading

static bool hasExtension(const char* path, const char* extension) {
	size_t const n = strlen(path), e = strlen(extension);
	return n > e && !strcasecmp(path + n - e, extension);
}

bool neoIsSlotList(const char* path) {
	return hasExtension(path, ".mvs");
}

static const char* const discImages[] = {".cue", ".chd", ".iso", ".ccd", ".m3u", ".mds", ".ecm"};

static bool isDiscImage(const char* path) {
	for (size_t i = 0; i < sizeof(discImages) / sizeof(discImages[0]); i++) {
		if (hasExtension(path, discImages[i])) {
			return true;
		}
	}
	return false;
}

bool neoIsDisc(const char* path) {
	if (isDiscImage(path) || hasExtension(path, ".7z")) {
		return true;  // (a set is a zip, never a .7z)
	}
	if (!hasExtension(path, ".zip")) {
		return false;
	}
	// A zip with a disc image in it, not a set's ROMs.
	struct NeoZip z;
	memset(&z, 0, sizeof(z));
	if (!neoZipOpen(&z, path)) {
		return false;
	}
	bool disc = false;
	mz_uint const n = mz_zip_reader_get_num_files(&z.zip);
	for (mz_uint i = 0; i < n && !disc; i++) {
		char name[1024];
		if (mz_zip_reader_get_filename(&z.zip, i, name, sizeof(name))) {
			disc = isDiscImage(name);
		}
	}
	neoZipClose(&z);
	return disc;
}

bool neoIsCd(void) {
	return loaded && neoRoms.cd;
}

// A multi-slot list's sets' paths, in slot order: false with the reason in problem.
static bool readSlotList(const char* path, char (*paths)[4096], int* count, char* problem, size_t size) {
	FILE* const f = fopen(path, "r");
	if (!f) {
		snprintf(problem, size, "can't open the slot list %s", path);
		return false;
	}
	// A relative path is the list's folder's.
	size_t folder = strlen(path);
	while (folder > 0 && path[folder - 1] != '/' && path[folder - 1] != '\\') {
		folder--;
	}
	*count = 0;
	char line[4096];
	bool ok = true;
	while (ok && fgets(line, sizeof(line), f)) {
		char* start = line;
		while (*start == ' ' || *start == '\t') {
			start++;
		}
		size_t n = strlen(start);
		while (n > 0 && (start[n - 1] == '\n' || start[n - 1] == '\r' || start[n - 1] == ' ' || start[n - 1] == '\t')) {
			start[--n] = 0;
		}
		if (!n || *start == '#') {
			continue;
		}
		if (*count == NEO_SLOTS_MAX) {
			snprintf(problem, size, "the slot list %s has more than %d sets", path, NEO_SLOTS_MAX);
			ok = false;
			break;
		}
		bool const absolute = *start == '/' || *start == '\\' || (n > 1 && start[1] == ':');
		int const written = absolute ? snprintf(paths[*count], sizeof(paths[0]), "%s", start)
		                             : snprintf(paths[*count], sizeof(paths[0]), "%.*s%s", (int) folder, path, start);
		if (written < 0 || (size_t) written >= sizeof(paths[0])) {
			snprintf(problem, size, "a path in the slot list %s is too long", path);
			ok = false;
			break;
		}
		(*count)++;
	}
	fclose(f);
	if (ok && !*count) {
		snprintf(problem, size, "the slot list %s names no sets", path);
		ok = false;
	}
	return ok;
}

static const uint8_t* region(const struct NeoGame* g, int r, uint32_t* size) {
	*size = g->region[r].size;
	return g->region[r].data;
}

// A disc, on the Neo Geo CD: its BIOS, the disc, and the RAMs the BIOS loads it into for ROMs.
static bool cdLoad(const char* path, const struct NeoConfig* config, char* problem, size_t size) {
	int model = config->cdUniverse ? NEO_CD_Z : config->cdModel;
	if (!neoCdBiosLoad(&neoBios, &model, config->cdUniverse, path, config->systemFolder)) {
		snprintf(problem, size, "%s", neoBios.problem);
		neoUnload();
		return false;
	}
	if (!neoCdOpen(config->discImage ? config->discImage : path, problem, size)) {
		neoUnload();
		return false;
	}
	snprintf(problem, size, "%s", neoBios.problem);
	memset(&neoRoms, 0, sizeof(neoRoms));
	neoRoms.aes = neoRoms.cd = true;
	neoRoms.bios = neoBios.rom;
	neoRoms.biosSize = neoBios.romSize;
	neoRoms.zoom = neoBios.zoom;
	neoRoms.m = neoCd.z80, neoRoms.mSize = sizeof(neoCd.z80);
	neoRoms.s = neoCd.fix, neoRoms.sSize = sizeof(neoCd.fix);
	neoRoms.sRows = NULL;  // (the fix RAM changes)
	neoRoms.sprites = neoCd.sprites, neoRoms.spriteMask = sizeof(neoCd.sprites) * 2 - 1;
	neoRoms.v1 = neoRoms.v2 = neoCd.pcm;
	neoRoms.v1Size = neoRoms.v2Size = sizeof(neoCd.pcm);
	neoCdConfigure(model, config->cdRegion);
	boardSlots = 1;
	pickControls();
	// The internal memory card from nothing, which a save file loaded over it replaces; the Universe
	// BIOS's own settings in it, for the CDZ and the region (Geolith's).
	memset(neoCd.backup, 0, sizeof(neoCd.backup));
	if (neoBios.universe) {
		static const uint8_t regions[] = {0x00, 0x10, 0x20};
		uint8_t const settings[4] = {0x56, 0x32, 0x02, regions[config->cdRegion % 3]};
		memcpy(neoCd.backup, settings, sizeof(settings));
	}
	loaded = true;
	neoPower();
	return true;
}

bool neoLoad(const char* path, const struct NeoConfig* config, char* problem, size_t size) {
	neoUnload();
	*problem = 0;
	if (neoIsDisc(path)) {
		return cdLoad(path, config, problem, size);
	}
	static char paths[NEO_SLOTS_MAX][4096];
	int count = 1;
	bool const list = neoIsSlotList(path);
	if (list) {
		if (config->system == NEO_SYSTEM_AES) {
			snprintf(problem, size, "a multi-slot board is an MVS's: the AES takes one cartridge");
			return false;
		}
		if (!readSlotList(path, paths, &count, problem, size)) {
			return false;
		}
	} else {
		snprintf(paths[0], sizeof(paths[0]), "%s", path);
	}
	for (int slot = 0; slot < count; slot++) {
		struct NeoGame* const g = slotGame(slot);
		bool const neoFile = hasExtension(paths[slot], ".neo");
		bool const ok = neoFile ? neoFileLoad(g, paths[slot]) : neoGameLoad(g, paths[slot]);
		if (ok) {
			neoBootlegFold(g);
		}
		if (!ok) {
			if (list) {
				snprintf(problem, size, "slot %d (%s): %s", slot + 1, paths[slot], g->problem);
			} else {
				snprintf(problem, size, "%s", g->problem);
			}
			neoUnload();
			return false;
		}
		if (list && g->region[NEO_R_SETBIOS].data) {
			snprintf(problem, size, "slot %d (%s): the set brings its own BIOS, so it needs a board to itself",
				slot + 1, paths[slot]);
			neoUnload();
			return false;
		}
	}
	boardSlots = !list ? 1 : count <= 2 ? 2 : count <= 4 ? 4 : 6;
	bool const ownBios = neoGame.region[NEO_R_SETBIOS].data != NULL;
	int bios = config->bios;
	if (bios < 0 && (neoGame.set ? (neoGame.set->flags & NEO_SET_JAPAN_BIOS) != 0 : neoGame.controls == NEO_CONTROLS_MAHJONG)) {
		// The sets MAME starts on a Japanese BIOS (its mahjong panel's menus): the system's first.
		for (int i = 0; i < NEO_BIOS_COUNT && bios < 0; i++) {
			if (neoBiosFiles[i].system == config->system && !strncmp(neoBiosFiles[i].key, "japan", 5)) {
				bios = i;
			}
		}
	}
	if (!neoBiosLoad(&neoBios, config->system, bios, !ownBios, list ? paths[0] : path, config->systemFolder)) {
		snprintf(problem, size, "%s", neoBios.problem);
		neoUnload();
		return false;
	}
	// Anything odd about the sets and the BIOS.
	size_t used = 0;
	for (int slot = 0; slot < count; slot++) {
		const char* const odd = slotGame(slot)->problem;
		if (*odd && used < size) {
			int const n = list ? snprintf(problem + used, size - used, "%sslot %d: %s", used ? "; " : "", slot + 1, odd)
			                   : snprintf(problem + used, size - used, "%s", odd);
			used += n > 0 ? (size_t) n : 0;
		}
	}
	if (*neoBios.problem && used < size) {
		snprintf(problem + used, size - used, "%s%s", used ? "; " : "", neoBios.problem);
	}
	memset(&neoRoms, 0, sizeof(neoRoms));
	neoRoms.aes = config->system == NEO_SYSTEM_AES;
	pickControls();
	pcbBios = NULL;
	if (ownBios) {
		neoRoms.bios = region(&neoGame, NEO_R_SETBIOS, &neoRoms.biosSize);
		if (neoCartDualBios(neoGame.cart) && neoRoms.biosSize >= 0x40000) {
			pcbBios = neoRoms.bios;
			neoRoms.bios = pcbBios + ((neoCabinetSwitches() & 0x04) ? 0x20000 : 0);
			neoRoms.biosSize = 0x20000;
		}
	} else {
		neoRoms.bios = neoBios.rom;
		neoRoms.biosSize = neoBios.romSize;
	}
	// The PCBs have no Z80 BIOS: the game's sound program is always the Z80's.
	neoRoms.sm1 = neoRoms.aes || neoCartPcb(neoGame.cart) ? NULL : neoBios.sm1;
	neoRoms.sfix = neoRoms.aes ? NULL : neoBios.sfix;
	neoRoms.sfixRows = neoRoms.sfix ? neoLspcFixRows(neoRoms.sfix, NEO_SFIX_SIZE) : NULL;
	neoRoms.zoom = neoBios.zoom;
	for (int slot = 0; slot < boardSlots; slot++) {
		struct NeoGame* const g = slotGame(slot);
		struct NeoRoms* const r = &slotRoms[slot];
		r->p = region(g, NEO_R_P, &r->pSize);
		r->m = region(g, NEO_R_M, &r->mSize);
		r->s = region(g, NEO_R_S, &r->sSize);
		r->sRows = r->s ? neoLspcFixRows(r->s, r->sSize) : NULL;
		r->v1 = region(g, NEO_R_V1, &r->v1Size);
		r->v2 = region(g, NEO_R_V2, &r->v2Size);
		if (!neoLspcPrepare(&g->region[NEO_R_C], &r->spriteMask)) {
			snprintf(problem, size, "out of memory for the sprites");
			neoUnload();
			return false;
		}
		r->sprites = g->region[NEO_R_C].data;
		// The chips' own state, for while the slot isn't picked.
		pickSlot(slot);
		if (neoCartWritesFix()) {
			free(r->sRows);  // (its tiles change, so which rows are clear isn't known ahead)
			r->sRows = NULL;
			neoRoms.sRows = NULL;
		}
		chipStateSize[slot] = neoCartStateSize();
		if (chipStateSize[slot] && !(chipState[slot] = calloc(1, chipStateSize[slot]))) {
			snprintf(problem, size, "out of memory for the cartridges");
			neoUnload();
			return false;
		}
	}
	loaded = true;
	neoPower();
	return true;
}

void neoUnload(void) {
	neoPictureStop();  // its lines read the ROMs freed here
	loaded = false;
	pcbBios = NULL;
	for (int slot = 0; slot < NEO_SLOTS_MAX; slot++) {
		free(slotRoms[slot].sRows);
		neoGameFree(slotGame(slot));
		free(chipState[slot]);
		chipState[slot] = NULL;
		chipStateSize[slot] = 0;
	}
	memset(slotRoms, 0, sizeof(slotRoms));
	boardSlots = 0;
	neoCdClose();
	neoCdQuickForget();
	neoBiosFree(&neoBios);
	free(neoRoms.sfixRows);
	memset(&neoRoms, 0, sizeof(neoRoms));
}

// Power: everything from nothing but what outlives it: the battery-backed RAM, the memory card, the
// cartridges' RAM and the calendar (the frontend's files).
void neoPower(void) {
	neoPictureFence();  // the lines given drawn before the picture and the memory they read are cleared
	uint8_t const inserted = neo.cardInserted;
	uint8_t time[sizeof(neo.rtc.time)];
	memcpy(time, neo.rtc.time, sizeof(time));
	memset(&neo, 0, offsetof(struct NeoMachine, backup));
	neo.cardInserted = inserted;
	memcpy(neo.rtc.time, time, sizeof(time));
	memset(neoVideo, 0, sizeof(neoVideo));
	neoAudioCount = 0;
	neoWatchdogResets = 0;
	if (!loaded) {
		return;
	}
	pickPcbBios();
	// The LSPC's counters start at the top of the vertical blank (line 240), as MAME's screen does:
	// where they are at power is anyone's guess, and on a board they start again when /RESET lets go
	// (restart). A frame ends there, so the first is a whole one.
	neo.line = NEO_VBLANK_LINE;
	neo.lineBefore = NEO_VBLANK_LINE - 1;
	neo.frameEnd = NEO_FRAME;
	neo.slots = (uint8_t) boardSlots;
	neoRtcPower();
	neoLspcPower();
	if (neoRoms.cd) {
		neoCdPower();
		neo.lspc.fixBanks = NEO_FIX_BANKS_NONE;
	} else {
		pickSlot(0);
	}
	neoYmSoundStart();
	neoYmPower();
	neoZ80Power();
	if (neoRoms.cd) {
		mapSlot();
		neoCdReset();
	} else {
		resetSlots(true);
	}
	neo68kPower();
	if (neoMameTiming) {
		// MAME's 68000 comes out of reset at once, with the cold boot interrupt asked for; here 44
		// master clocks in, where MAME's is (its reset takes the manual's 40 clocks here, 62 in MAME's).
		neo.clock = 44;
		neo.irqPending = NEO_IRQ_COLD;
		neo68kReset();
		kickWatchdog();
	} else {
		// NEO-B1's power-on reset sets the watchdog's count to 8 (the MiSTer core's netlist, the
		// neogeodev wiki's Reset page), so /RESET is held for 8 frames, to the count's eighth step, and
		// the 68000 starts there with the LSPC's counters (resetEnd).
		neo68kHalt();
		neo.resetHeld = 1;
		neo.watchdogDeadline = blankEndAfter(0, 8);
	}
	neoIrqUpdate();
	neoLspcLineStart();  // line 240's sprites
	nextEvent();
}

// The start of the first line after `after` that a vertical blank starts on (240, or 504 after a
// restart), from the line that's been dealt with.
static uint64_t vblankLineAfter(uint64_t after) {
	uint64_t start = neo.lineStart;
	unsigned line = neo.line;
	if (line >= NEO_RESTART_LINE) {
		if (line <= NEO_RESTART_VBLANK_LINE) {
			uint64_t const at = start + (uint64_t) (NEO_RESTART_VBLANK_LINE - line) * NEO_LINE;
			if (at > after) {
				return at;
			}
		}
		start += (uint64_t) (NEO_RESTART_END - line) * NEO_LINE;
		line = 0;
	}
	uint64_t at = start + (uint64_t) ((NEO_VBLANK_LINE - line + NEO_LINES) % NEO_LINES) * NEO_LINE;
	while (at <= after) {
		at += NEO_FRAME;
	}
	return at;
}

void neoRunFrame(void) {
	if (!loaded) {
		return;
	}
	pickPcbBios();
	frameFrom = neo.clock;
	do {
		neo68kRun();
		if (neo.clock >= neo.nextEvent) {
			neoEvents();  // the last line drawn
		}
	} while (neo.clock < neo.frameEnd);  // (a restart moves the end on)
	neoZ80Sync();
	neoYmFrame(neo.frameEnd);
	neo.frameEnd = vblankLineAfter(neo.frameEnd);
	neoPictureFence();  // the picture whole
}

void neoTimingLikeMame(bool on) {
	neoMameTiming = on;
}

void neoSetMode(int mode, bool threads) {
	neoPictureWanted(mode == NEO_MODE_FAST && threads);
}

// States: the machine up to the board's slots' RAM, the processors and the sound chip's insides, then
// each slot's chips' own state; or the Neo Geo CD's hardware.

// The 68000's RAM, through its write pages (RAM is all that's written there directly; ROM's pages
// have none). Words are in the host's byte order, little-endian here as elsewhere: an address's byte is
// at its offset with bit 0 flipped.
static uint8_t* ramByte(uint32_t address) {
	address &= 0xffffff;
	if (!loaded || address >= 0x200000) {
		return NULL;
	}
	if (neoRoms.cd) {
		return &neoCd.program[address ^ 1];  // (a page may be out for a quick state: src/cdquick.c)
	}
	return neoWritePage[address >> 16] ? &neoWritePage[address >> 16][(address & 0xffff) ^ 1] : NULL;
}

bool neoPeek(uint32_t address, uint8_t* value) {
	const uint8_t* const at = ramByte(address);
	if (at) {
		*value = *at;
	}
	return at;
}

bool neoPoke(uint32_t address, uint8_t value) {
	uint8_t* const at = ramByte(address);
	if (at) {
		if (neoRoms.cd) {
			neoCdTouch(at);
		}
		*at = value;
	}
	return at;
}

uint8_t* neoWorkRam(void) {
	if (!loaded) {
		return NULL;
	}
	return neoRoms.cd ? neoCd.program + 0x100000 : neo.ram;
}

uint8_t* neoProgramRam(void) {
	return loaded && neoRoms.cd ? neoCd.program : NULL;
}

static const char stateTag[8] = "arqNEO4";
static const char cdStateTag[8] = "arqNCD3";
static const char cdQuickTag[8] = "arqNCDQ";  // src/cdquick.c's

static const char* tag(void) {
	return neoRoms.cd ? cdStateTag : stateTag;
}

static size_t machineSize(void) {
	return offsetof(struct NeoMachine, cartRam) + (size_t) boardSlots * sizeof(neo.cartRam[0]);
}

static size_t chipStates(void) {
	size_t size = 0;
	for (int slot = 0; slot < boardSlots; slot++) {
		size += chipStateSize[slot];
	}
	return size;
}

static size_t cdSize(void) {
	return neoRoms.cd ? sizeof(neoCd) : 0;
}

size_t neoStateSize(void) {
	return sizeof(stateTag) + machineSize() + neo68kStateSize() + neoZ80StateSize() + neoYmStateSize() + chipStates() +
		cdSize();
}

static void stateSave(void* data, bool quick) {
	uint8_t* p = data;
	memcpy(p, quick ? cdQuickTag : tag(), sizeof(stateTag));
	p += sizeof(stateTag);
	memcpy(p, &neo, machineSize());
	p += machineSize();
	neo68kStateSave(p);
	p += neo68kStateSize();
	neoZ80StateSave(p);
	p += neoZ80StateSize();
	neoYmStateSave(p);
	p += neoYmStateSize();
	if (chipStateSize[neo.slot]) {
		neoCartStateSave(chipState[neo.slot]);  // the picked slot's, where the others' wait
	}
	for (int slot = 0; slot < boardSlots; slot++) {
		if (chipStateSize[slot]) {  // (none without a chip of its own, and memcpy takes no null even for 0)
			memcpy(p, chipState[slot], chipStateSize[slot]);
			p += chipStateSize[slot];
		}
	}
	if (quick) {
		neoCdQuickSave(p);
	} else {
		memcpy(p, &neoCd, cdSize());
	}
}

void neoStateSave(void* data) {
	stateSave(data, false);
}

void neoStateSaveQuick(void* data) {
	stateSave(data, neoRoms.cd);
}

// What a state's machine indexes memory with kept inside it, whatever the file says, as the board's
// own writes keep it; a saved state is unchanged. A program bank past the end of every program reads
// nothing wherever it is, so one further on is put at the end of the largest (no sum with it wraps).
static void cartLoaded(struct NeoCartRegs* c) {
	if (c->overlay > 2) {
		c->overlay = 0;
	}
	if (c->special != 0x700000 && c->special != 0x800000) {
		c->special = 0;
	}
}

// And its times: what the board does next is worked out from them, an event at a time, so one far behind
// the clock would be caught up on for hours. Those a saved state has are within a few frames of the
// clock, but for the exceptions below. The clock itself is held to 2^54 (23 years), where the sums made
// from it (the CD's samples, times 441) still fit in 64 bits.
#define SECOND 24000000ull  // master clocks

uint64_t neoTimeLoaded(uint64_t at) {
	uint64_t const from = neo.clock > SECOND ? neo.clock - SECOND : 0;
	return at < from || at > neo.clock + SECOND ? neo.clock : at;
}

static void timesLoaded(void) {
	if (neo.clock > (uint64_t) 1 << 54) {
		neo.clock = (uint64_t) 1 << 54;
	}
	neo.nextEvent = neoTimeLoaded(neo.nextEvent);
	neo.z80Clock = neoTimeLoaded(neo.z80Clock);
	neo.frameEnd = neoTimeLoaded(neo.frameEnd);
	neo.lineStart = neoTimeLoaded(neo.lineStart);
	// These may be far ahead (the timer's 2^32 pixels) or never (UINT64_MAX), but not far behind.
	if (neo.watchdogDeadline < neo.clock) {
		neo.watchdogDeadline = neoTimeLoaded(neo.watchdogDeadline);
	}
	if (neo.lspc.timerArmed && neo.lspc.timerDeadline < neo.clock) {
		neo.lspc.timerDeadline = neoTimeLoaded(neo.lspc.timerDeadline);
	}
	// The YM2610's timers; a stopped one's time is an old one, and isn't read.
	neo.ym.timerA &= 0x3ff;
	if (neo.ym.runningA) {
		neo.ym.timerADeadline = neoTimeLoaded(neo.ym.timerADeadline);
	}
	if (neo.ym.runningB) {
		neo.ym.timerBDeadline = neoTimeLoaded(neo.ym.timerBDeadline);
	}
	if (neo.ym.busyUntil > neo.clock) {
		neo.ym.busyUntil = neoTimeLoaded(neo.ym.busyUntil);
	}
	// The calendar counts its seconds up when it's read, so this may be hours old: a year at most.
	if (neo.rtc.secondStart > neo.clock || neo.clock - neo.rtc.secondStart > 366 * 86400 * SECOND) {
		neo.rtc.secondStart = neo.clock;
	}
}

static void machineLoaded(void) {
	timesLoaded();
	if (neo.line >= NEO_RESTART_END) {
		neo.line = 0;
	}
	if (neo.lineBefore >= NEO_RESTART_END) {
		neo.lineBefore = 0;
	}
	cartLoaded(&neo.cart);
	if (neo.bankBase > NEO_PART_MAX) {
		neo.bankBase = NEO_PART_MAX;
	}
	for (int s = 0; s < NEO_SLOTS_MAX; s++) {
		cartLoaded(&neo.parked[s].regs);
		if (neo.parked[s].bankBase > NEO_PART_MAX) {
			neo.parked[s].bankBase = NEO_PART_MAX;
		}
	}
	neo.cardBank &= 7;
	neo.ym.address &= 0x1ff;
	if (neo.lspc.vramAddress & 0x8000) {
		neo.lspc.vramAddress &= 0x87ff;
	}
	if (neo.rtc.tpRate && !neo.rtc.tpPer) {
		neo.rtc.tpPer = 1;
	}
}

bool neoStateLoad(const void* data, size_t size) {
	const uint8_t* p = data;
	if (!loaded || size < neoStateSize()) {
		return false;
	}
	bool const quick = neoRoms.cd && !memcmp(p, cdQuickTag, sizeof(stateTag));
	if (quick ? !neoCdQuickGood(p + neoStateSize() - cdSize()) : memcmp(p, tag(), sizeof(stateTag)) != 0) {
		return false;
	}
	p += sizeof(stateTag);
	uint8_t slot, slots;
	memcpy(&slot, p + offsetof(struct NeoMachine, slot), 1);
	memcpy(&slots, p + offsetof(struct NeoMachine, slots), 1);
	if (slots != boardSlots || slot >= slots) {
		return false;  // another board's
	}
	neoPictureFence();  // the lines given read the memory a state changes
	memcpy(&neo, p, machineSize());
	p += machineSize();
	machineLoaded();
	if (!neoRoms.cd) {
		pickSlot(neo.slot);
	} else {
		neo.lspc.fixBanks = NEO_FIX_BANKS_NONE;  // the board's, not the state's
	}
	neo68kStateLoad(p);
	p += neo68kStateSize();
	neoZ80StateLoad(p);
	p += neoZ80StateSize();
	neoYmStateLoad(p);
	p += neoYmStateSize();
	for (int s = 0; s < boardSlots; s++) {
		if (chipStateSize[s]) {
			memcpy(chipState[s], p, chipStateSize[s]);
			p += chipStateSize[s];
		}
	}
	if (chipStateSize[neo.slot]) {
		neoCartStateLoad(chipState[neo.slot]);
	}
	if (quick) {
		neoCdQuickLoad(p);
	} else if (neoRoms.cd) {
		neoCdKeepAll();
		memcpy(&neoCd, p, cdSize());
	}
	if (neoRoms.cd) {
		neoCdLoaded();
	}
	mapSlot();
	neoLspcRefresh();
	neoIrqUpdate();
	return true;
}
