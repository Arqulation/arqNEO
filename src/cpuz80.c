/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * The NEO-ZMC's bank windows, their starting banks and the port map follow MAME's neogeo.cpp
 * (BSD-3-Clause; see LICENSES/BSD-3-Clause-MAME.txt). */

// The board's Z80, Arqulators' (cpu/z80) at 4 MHz: six master clocks a T state. It runs the sound: its
// program is the cartridge's M1 ROM (or, on the MVS until the BIOS switches to the cartridge, the
// BIOS's SM1), its windows onto the rest of the M1 ROM are switched by the cartridge's NEO-ZMC through
// port reads, and it talks to the 68000 through two latches. It runs behind the 68000 and catches up
// before anything the 68000 can see of it (src/neo.c: neoZ80Sync), so it's exact without running in step.
//
// Memory: 0x0000-0x7fff the program's first 32 KB; 0x8000 16 KB, 0xc000 8 KB, 0xe000 4 KB and 0xf000
// 2 KB windows into the M1 ROM; 0xf800 2 KB of RAM. On the Neo Geo CD, 64 KB of RAM the 68000 loads the
// program into (src/cd.c), and no windows; there it waits while the 68000 holds it in reset or holds
// its bus.
// Ports (A0-A7; A8-A15 give the bank number of a window's read):
//   0x00 read: the 68000's command (which acknowledges it); write: the command cleared
//   0x04-0x07 the YM2610
//   0x08 write: NMIs on; 0x18 write: NMIs off
//   0x08-0x0b (and their mirrors in A4-A7) read: the 0xf000, 0xe000, 0xc000, 0x8000 window's bank
//   0x0c write: the reply the 68000 reads

#include "z80.h"
#include "machine.h"

static struct Z80 cpu;
void (*neoReplyTrace)(uint64_t clock, uint8_t reply);
static const uint8_t* readPage[32];  // 2 KB pages
static const uint8_t* program;       // what 0x0000-0x7fff shows
static uint8_t blank[0x10000];        // a missing ROM, read as 0xff

static const uint8_t* mRegion(void) {
	return neoRoms.m ? neoRoms.m : blank;
}

static uint32_t mSize(void) {
	return neoRoms.m ? neoRoms.mSize : sizeof(blank);
}

// Where window w (0: 0xf000, 1: 0xe000, 2: 0xc000, 3: 0x8000) starts in the M region (its first 64 KB
// are the M1 ROM's first 64 KB again, as MAME lays it out: the ROM itself starts at 0x10000).
static void mapWindow(int w) {
	static const uint16_t base[4] = {0xf000, 0xe000, 0xc000, 0x8000};
	uint32_t const size = mSize();
	uint32_t const mask = size > 0x10000 ? (size - 0x10000 - 1) & 0x3ffff : 0;
	uint32_t const at = 0x10000 + (((uint32_t) neo.z80Bank[w] << (11 + w)) & mask);
	unsigned const pages = 1u << w;
	for (unsigned p = 0; p < pages; p++) {
		uint32_t const offset = at + p * 0x800;
		readPage[(base[w] >> 11) + p] = offset + 0x800 <= size ? mRegion() + offset : blank;
	}
}

// The program at 0x0000: the BIOS's SM1 while the latch's Q5 shows the system's (the MVS's), the
// cartridge's otherwise.
static void mapProgram(void) {
	program = (neo.latch & NEO_LATCH_CART_FIX) || !neoRoms.sm1 ? mRegion() : neoRoms.sm1;
	for (unsigned p = 0; p < 16; p++) {
		readPage[p] = program + p * 0x800;
	}
}

void neoZ80Map(void) {
	if (neoRoms.cd) {
		for (unsigned p = 0; p < 32; p++) {
			readPage[p] = neoCd.z80 + p * 0x800;
		}
		return;
	}
	mapProgram();
	for (int w = 0; w < 4; w++) {
		mapWindow(w);
	}
	readPage[31] = neo.z80Ram;
}

static inline uint8_t read(uint16_t address) {
	return readPage[address >> 11][address & 0x7ff];
}

void (*neoZ80WriteTrace)(uint64_t clock, uint16_t address, uint8_t data);

static inline void write(uint16_t address, uint8_t data) {
	if (neoRoms.cd) {
		neoCd.z80[address] = data;
	} else if (address >= 0xf800) {
		neo.z80Ram[address & 0x7ff] = data;
	}
	if (neoZ80WriteTrace) {
		neoZ80WriteTrace(neo.z80Clock, address, data);
	}
}

static void nmiLine(void) {
	uint8_t const line = neo.soundPending && neo.nmiEnabled;
	if (line && !neo.nmiLine) {
		neo.nmiRequest = 1;
	}
	neo.nmiLine = line;
}

void neoZ80Command(uint8_t command) {
	neo.soundCommand = command;
	neo.soundPending = 1;
	nmiLine();
}

static uint8_t in(uint16_t port) {
	switch (port & 0xff) {
	case 0x00:
		neo.soundPending = 0;
		nmiLine();
		return neo.soundCommand;
	case 0x04: case 0x05: case 0x06: case 0x07:
		return neoYmRead(port & 3);
	}
	if ((port & 0x0c) == 0x08 && !neoRoms.cd) {
		// 0x08-0x0b, A4-A7 ignored: a window's bank from A8-A15.
		int const w = port & 3;
		neo.z80Bank[w] = (uint8_t) (port >> 8);
		mapWindow(w);
	}
	return 0;
}

static void out(uint16_t port, uint8_t data) {
	switch (port & 0xff) {
	case 0x00:
		neo.soundCommand = 0;
		break;
	case 0x04: case 0x05: case 0x06: case 0x07:
		neoYmWrite(port & 3, data);
		break;
	case 0x08:
		neo.nmiEnabled = 1;
		nmiLine();
		break;
	case 0x18:
		neo.nmiEnabled = 0;
		nmiLine();
		break;
	case 0x0c:
		neo.soundReply = data;
		if (neoReplyTrace) {
			neoReplyTrace(neo.z80Clock, data);
		}
		break;
	}
}

#define z80 cpu
#define Z80_STEP(n) (neo.z80Clock += NEO_MCLK_Z80 * (uint64_t) (n))
#define Z80_READ(address) read((address))
#define Z80_FETCH(address) read((address))
#define Z80_WRITE(address, data) write((address), (data))
#define Z80_IN(address) in((address))
#define Z80_OUT(address, data) out((address), (data))
#include "z80.inc"

void neoZ80Power(void) {
	memset(blank, 0xff, sizeof(blank));
	z80Power(MOSFET_NMOS);
	// What IX and IY hold at power isn't defined (only AF and SP are known: 0xffff); MAME's 0xffff keeps
	// the two comparable, as sound drivers push them before they set them.
	cpu.ix.word = cpu.iy.word = 0xffff;
	neoZ80Reset();
}

void neoZ80Reset(void) {
	z80Reset();
	memset(neo.z80Ram, 0, sizeof(neo.z80Ram));
	// MAME's starting banks: each window shows what it would with the ROM mapped straight through.
	neo.z80Bank[0] = 0x1e, neo.z80Bank[1] = 0x0e, neo.z80Bank[2] = 0x06, neo.z80Bank[3] = 0x02;
	neo.soundCommand = neo.soundReply = 0;
	neo.soundPending = neo.nmiEnabled = neo.nmiLine = neo.nmiRequest = 0;
	neoZ80Map();
}

// Its reset alone (the Neo Geo CD's, from the 68000): the processor, and the latches' side of it.
void neoZ80CpuReset(void) {
	z80Reset();
	neo.soundCommand = neo.soundReply = 0;
	neo.soundPending = neo.nmiEnabled = neo.nmiLine = neo.nmiRequest = 0;
}

void neoZ80Run(uint64_t until) {
	if ((neo.resetHeld || neo.resetPulled || (neoRoms.cd && neoCdZ80Held())) && neo.z80Clock < until) {
		// It waits; the sound chip's timers don't.
		neo.z80Clock = until;
		neoYmTimers(until);
		return;
	}
	while (neo.z80Clock < until) {
		neoYmTimers(neo.z80Clock);
		if (neo.nmiRequest) {
			neo.nmiRequest = 0;
			z80Nmi();
			continue;
		}
		if (neo.ym.irq && z80Irq(0xff)) {
			continue;
		}
		z80Instruction();
	}
}

size_t neoZ80StateSize(void) {
	return sizeof(cpu);
}

void neoZ80StateSave(uint8_t* data) {
	z80PackFlags();
	memcpy(data, &cpu, sizeof(cpu));
}

void neoZ80StateLoad(const uint8_t* data) {
	memcpy(&cpu, data, sizeof(cpu));
	z80UnpackFlags();
	z80Loaded();  // a crafted state's flags, prefix and mode brought into range; a saved one unchanged
	neoZ80Map();
}
