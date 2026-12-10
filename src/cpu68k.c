/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The board's 68000, Arqulators' (cpu/m68k) at 12 MHz: two master clocks a cycle. Its bus is
// src/neo.c's; this file runs it between the board's events, takes its interrupts and its address
// errors, and saves it.

#define M68K_FAULTS
#include "m68k.h"
#include "machine.h"

#include <setjmp.h>

static struct M68000 cpu;
static jmp_buf faultJump;
static int irqLevel;      // the level the board asks for
static uint16_t lastBus;  // the last word on the data bus, what a read nothing answers returns

static inline uint16_t busRead(unsigned upper, unsigned lower, uint32_t address) {
	const uint8_t* const page = neoReadPage[address >> 16];
	uint16_t data;
	if (__builtin_expect(page != NULL, 1)) {
		memcpy(&data, page + (address & 0xffff), 2);
	} else {
		data = neoBusRead(upper, lower, address);
	}
	return lastBus = data;
}

static inline void busWrite(unsigned upper, unsigned lower, uint32_t address, uint16_t data) {
	lastBus = data;
	uint8_t* const page = neoWritePage[address >> 16];
	if (__builtin_expect(page != NULL, 1)) {
		uint8_t* const at = page + (address & 0xffff);
		if (upper & lower) {
			memcpy(at, &data, 2);
		} else {
			uint16_t word;
			memcpy(&word, at, 2);
			word = upper ? (uint16_t) ((word & 0x00ff) | (data & 0xff00)) : (uint16_t) ((word & 0xff00) | (data & 0x00ff));
			memcpy(at, &word, 2);
		}
		return;
	}
	neoBusWrite(upper, lower, address, data);
}

#define m68k cpu
// Every interrupt on the cartridge boards is autovectored: its acknowledge is a 6800-style cycle on VPA,
// which the 68000 times by its E clock (its clock over 10: 6 low, 4 high). It waits for E to fall, then
// takes a whole E period, so the cycle runs 10 to 19 clocks after the 4 the core idles before it. Where
// E's edges fall is anyone's guess on a board; here they're where MAME's are (on master clocks 10 mod 20
// at this point), which keeps the two in step. The Neo Geo CD's are vectored: its acknowledge is a read
// cycle of 4 clocks that brings the vector (src/cd.c gives it, as the interrupt is taken).
static inline void iack(void) {
	if (neoRoms.cd) {
		neo.clock += 4 * NEO_MCLK_68K;
	} else {
		neo.clock += (30 - neo.clock % 20) % 20 + 10 * NEO_MCLK_68K;
	}
}

// The 68000's clock against the board's (neoCpuSpeed): 100 percent, its 12 MHz, unless changed (25 to
// 400), when its clocks take that much less or more of the master clock's time (the remainder carried on).
static unsigned speed = 100;
static uint64_t speedCarry;

void neoCpuSpeed(unsigned percent) {
	speed = percent < 25 ? 25 : percent > 400 ? 400 : percent;
	speedCarry = 0;
}

static inline uint64_t time68k(unsigned clocks) {
	if (__builtin_expect(speed == 100, 1)) {
		return NEO_MCLK_68K * (uint64_t) clocks;
	}
	uint64_t const t = (uint64_t) clocks * NEO_MCLK_68K * 100 + speedCarry;
	speedCarry = t % speed;
	return t / speed;
}

// Time with nothing on the bus; during the RESET instruction's, the 68000 pulls /RESET (src/neo.c).
static inline void idle(unsigned clocks) {
	if (cpu.r.reset) {
		neoResetPulled(clocks);
	} else {
		neo.clock += time68k(clocks);
	}
}

#define M68K_IDLE(clocks) idle(clocks)
#define M68K_WAIT(clocks) (neo.clock += time68k(clocks))
#define M68K_READ(upper, lower, address, data) busRead((upper), (lower), (address))
#define M68K_WRITE(upper, lower, address, data) busWrite((upper), (lower), (address), (data))
#define M68K_LOCKABLE 1
#define M68K_ADDRESS_ERROR() longjmp(faultJump, 1)
#define M68K_SPLIT
#define M68K_IACK(level) iack()
#include "m68k.inc"

void neo68kPower(void) {
	m68kPower();
	irqLevel = 0;
	lastBus = 0;
}

// /RESET (at power, from the watchdog): the supervisor stack pointer and the program counter from the
// vectors, which the latch's reset has made the BIOS's.
void neo68kReset(void) {
	if (!cpu.r.s) {
		uint32_t const usp = cpu.r.a[7];
		cpu.r.a[7] = cpu.r.sp;
		cpu.r.sp = usp;
	}
	cpu.r.s = 1;
	cpu.r.t = 0;
	cpu.r.i = 7;
	cpu.r.stop = false;
	cpu.r.fault = cpu.r.faulting = cpu.r.halt = false;
	cpu.r.a[7] = (uint32_t) busRead(1, 1, 0) << 16 | busRead(1, 1, 2);
	cpu.r.pc = (uint32_t) busRead(1, 1, 4) << 16 | busRead(1, 1, 6);
	if (setjmp(faultJump)) {
		return;  // an odd reset vector: its address error is taken before the first instruction
	}
	m_prefetch();
	m_prefetch();
}

// Held by /RESET: nothing runs until neo68kReset.
void neo68kHalt(void) {
	cpu.r.halt = true;
	cpu.r.stop = false;
}

void neo68kIrq(int level) {
	irqLevel = level;
}

uint16_t neo68kOpenBus(void) {
	return lastBus;
}

void neo68kRun(void) {
	// An address error longjmps back here, its exception due before the next instruction.
	setjmp(faultJump);
	while (neo.clock < neo.frameEnd) {
		if (neo.clock >= neo.nextEvent) {
			neoEvents();
			continue;
		}
		// (The board never asks for level 7, whose edge-triggered rule this leaves out.)
		if (irqLevel > cpu.r.i && !cpu.r.halt) {
			int const level = irqLevel;
			m68kInterrupt(neoRoms.cd ? neoCdIack(level) : Vector_Level1 + (uint32_t) level - 1, (uint32_t) level);
			continue;
		}
		if (cpu.r.stop || cpu.r.halt) {
			// Stopped until an interrupt, or halted until a reset: nothing happens before the next event.
			uint64_t const to = neo.nextEvent < neo.frameEnd ? neo.nextEvent : neo.frameEnd;
			if (to > neo.clock) {
				neo.clock = to;
			}
			continue;
		}
		m68kInstruction();
	}
}

size_t neo68kStateSize(void) {
	return sizeof(cpu.r) + sizeof(int32_t) + sizeof(uint16_t);
}

void neo68kStateSave(uint8_t* data) {
	memcpy(data, &cpu.r, sizeof(cpu.r));
	int32_t const level = irqLevel;
	memcpy(data + sizeof(cpu.r), &level, sizeof(level));
	memcpy(data + sizeof(cpu.r) + sizeof(level), &lastBus, sizeof(lastBus));
}

void neo68kStateLoad(const uint8_t* data) {
	memcpy(&cpu.r, data, sizeof(cpu.r));
	int32_t level;
	memcpy(&level, data + sizeof(cpu.r), sizeof(level));
	irqLevel = level;
	memcpy(&lastBus, data + sizeof(cpu.r) + sizeof(level), sizeof(lastBus));
	m68kLoaded();  // a crafted state's flags and masks brought into range; a saved one unchanged
}
