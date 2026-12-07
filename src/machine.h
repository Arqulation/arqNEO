/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The board's insides, shared by the files that make it up: src/neo.c (the 68000's memory map, the
// clocks and events, the system registers), src/cpu68k.c and src/cpuz80.c (the processors), src/lspc.c
// (the video chip), src/ym2610.c and src/ymsound.c (the sound chip), src/rtc.c (the calendar) and
// src/card.c (the memory card). Everything a save state holds is in `neo`, one flat struct, besides
// the processors' and the sound chip's insides; the ROMs are in neoRoms.
//
// Time is counted in master clocks, the 24 MHz crystal's: the 68000 runs at 12 MHz (2 a cycle), the Z80
// at 4 MHz (6), the YM2610 at 8 MHz (3), the pixels at 6 MHz (4). A line is 1536 of them (384 pixels),
// a frame 264 lines. Line numbers here are MAME's vpos: 0 is the line the LSPC counts as 0x100, the
// picture is lines 16 to 239, the vertical blank starts at 240 and the sync at 256.

#ifndef ARQ_NEO_MACHINE_H
#define ARQ_NEO_MACHINE_H

#include "neo.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum {
	NEO_MCLK_PIXEL = 4,
	NEO_MCLK_68K = 2,
	NEO_MCLK_Z80 = 6,
	NEO_MCLK_YM = 3,
	NEO_LINE = 1536,
	NEO_LINES = 264,
	NEO_FRAME = NEO_LINE * NEO_LINES,
	NEO_FIRST_LINE = 16,        // the first line of the picture
	NEO_VBLANK_LINE = 240,      // the vertical blank's first line
	NEO_VSYNC_LINE = 256,
	NEO_VBLANK_IRQ_AT = 58,     // master clocks into line 240 that the vertical blank interrupt comes
	NEO_TIMER_RELOAD_AT = 1146, // and that the timer reloads, when told to (MAME's, from the wiki)
	NEO_WATCHDOG = 3244030,     // master clocks the watchdog waits for a kick before it resets the board
};

// The 68000's interrupts that wait to be acknowledged (REG_IRQACK's bits, in its order).
enum {
	NEO_IRQ_COLD = 1 << 0,    // level 3: the board just powered on
	NEO_IRQ_TIMER = 1 << 1,   // the display position timer, level 2 (level 1 on the CD)
	NEO_IRQ_VBLANK = 1 << 2,  // level 1 (level 2 on the CD)
};

// The system latch's outputs (an HC259 at 0x3a0000; bit n is output Qn).
enum {
	NEO_LATCH_SHADOW = 1 << 0,     // the picture darkened
	NEO_LATCH_CART_VECTORS = 1 << 1,
	NEO_LATCH_CARD_LOCK1 = 1 << 2,
	NEO_LATCH_CARD_UNLOCK2 = 1 << 3,
	NEO_LATCH_CARD_REGSEL = 1 << 4,
	NEO_LATCH_CART_FIX = 1 << 5,   // the cartridge's fix layer and Z80 program (the MVS's; the AES has only those)
	NEO_LATCH_SRAM_UNLOCK = 1 << 6,
	NEO_LATCH_PALETTE_BANK = 1 << 7,
};

struct NeoLspc {
	uint16_t vram[0x8800];      // 32K words of sprite tile maps and the fix map, 2K of sprite attributes
	uint16_t palette[0x2000];   // two banks of 256 palettes of 16 colours
	uint16_t vramAddress, vramRead, vramModulo;
	uint8_t animationSpeed, animationDisabled, animationCounter, animationFrames;
	uint8_t timerControl;       // REG_LSPCMODE's bits 4-7
	uint8_t timerArmed;
	uint32_t timerCounter;      // the display position counter's reload value
	uint64_t timerDeadline;     // when it next reaches 0, while armed
	uint8_t fixBanks;           // NEO_FIX_BANKS_*, the board's
};

// The YM2610's registers and timers as the Z80 sees them; its sound is src/ymsound.c's.
struct NeoYmPorts {
	uint16_t address;           // the register addressed: bit 8 the upper half's (ports 2 and 3)
	uint8_t regs[2][256];
	uint8_t status;             // the timers' flags (bits 0-1)
	uint8_t eos, flagMask;      // the ADPCM channels' end flags (bits 0-5 ADPCM-A, 7 ADPCM-B) and those shown
	uint8_t irq;
	uint16_t timerA;
	uint8_t timerB, mode;       // mode: register 0x27
	uint8_t runningA, runningB;
	uint64_t timerADeadline, timerBDeadline;  // in master clocks, while running
	uint64_t nextTimer;         // the earlier of them
	uint64_t busyUntil;
};

// What a cartridge's chips hold while the game runs (src/cartio.c).
struct NeoCartRegs {
	uint16_t rng;               // NEO-SMA's random number generator
	uint16_t command, counter;  // the challenge board's
	uint8_t overlay;            // the overlay board's: 0 the program's words, 1 and 2 its overlays
	uint32_t ct0;               // PRO-CT0's shift register
	uint8_t ct0Pins;            // and its LOAD, EVEN and H inputs (bits 0-2) as last driven
	uint16_t overlay16;         // a bootleg board's word at 0x58196
	uint32_t special;           // the 10th anniversary board's move of the program past 64 KB
};

// A cartridge in a slot that isn't picked: its chips, its program's bank and its Z80's (NEO-ZMC's).
struct NeoParkedCart {
	struct NeoCartRegs regs;
	uint32_t bankBase;
	uint8_t z80Bank[4];
};

struct NeoMachine {
	// Clocks
	uint64_t clock;             // the 68000's time, master clocks since power
	uint64_t nextEvent;         // the next time something besides the 68000 happens
	uint64_t z80Clock;
	uint64_t frameEnd;          // the start of the next vertical blank
	uint16_t line;              // the line the beam is on (vpos)
	uint8_t lineDone;           // line 240's events done: bit 0 the vertical blank interrupt, bit 1 the timer reload
	uint64_t lineStart;
	// The 68000's side of the board
	uint8_t ram[0x10000];       // work RAM, 16-bit words in the host's byte order
	// The cartridge's chips (src/cartio.c): the picked slot's
	struct NeoCartRegs cart;
	uint8_t irqPending;         // NEO_IRQ_*
	uint8_t latch;              // NEO_LATCH_*
	uint32_t bankBase;          // where in the P ROM the 0x200000 window starts
	uint8_t cardBank;
	uint8_t outputs;            // REG_POUTPUT: what the controller ports are told
	uint64_t watchdogDeadline;
	uint8_t soundCommand, soundReply, soundPending, nmiEnabled, nmiLine, nmiRequest;
	uint8_t cardInserted;
	// The Z80's side
	uint8_t z80Ram[0x800];
	uint8_t z80Bank[4];         // the windows at 0xf000 (2 KB), 0xe000 (4 KB), 0xc000 (8 KB), 0x8000 (16 KB)
	struct NeoYmPorts ym;
	struct NeoLspc lspc;
	// The uPD4990A calendar (MVS)
	struct {
		uint8_t shift[6], command, clk, stb, dataIn, dataOut, mode, counting;
		uint8_t time[6];        // seconds, minutes, hours, day, month << 4 | weekday, year (BCD)
		uint64_t secondStart;   // master clock of the current second's start
		// TP and the data out pulse toggle `rate` times every `per` seconds from `start` (the first toggle
		// at start), or stay put while rate is 0.
		uint64_t tpStart, dataStart;
		uint32_t tpRate, tpPer, dataRate;
		uint8_t tp0, data0;
	} rtc;
	// The slots (a multi-slot MVS's): the cartridge picked, how many the board has (1, 2, 4 or 6), and
	// what the others keep on themselves meanwhile
	uint8_t slot, slots;
	struct NeoParkedCart parked[NEO_SLOTS_MAX];
	// Last, what outlives the power: the save file (neoSaveData), and a state up to the board's slots
	uint8_t backup[0x10000];    // the MVS's battery-backed RAM, host-order words
	uint8_t card[0x800];        // the memory card
	uint8_t cartRam[NEO_SLOTS_MAX][0x2000];  // each slot's cartridge's RAM, host-order words (in the save
	                            // file up to the last slot whose cartridge keeps it with a battery)
};

extern struct NeoMachine neo;

// What the board reads its ROMs from, set up at load (not saved).
struct NeoRoms {
	const uint8_t* p; uint32_t pSize;       // the program, host-order words
	const uint8_t* bios; uint32_t biosSize; // the main BIOS, host-order words
	const uint8_t* m; uint32_t mSize;       // the cartridge's Z80 program, as MAME lays it out
	const uint8_t* sm1;                     // the MVS's Z80 BIOS (NULL on the AES)
	const uint8_t* s; uint32_t sSize;       // the cartridge's fix layer
	const uint8_t* sfix;                    // the MVS's (NULL on the AES)
	const uint8_t* zoom;                    // the vertical shrink table (000-lo)
	uint8_t* sprites; uint32_t spriteMask;  // the C ROMs, 4 bits a pixel, a pixel's index & spriteMask
	const uint8_t* v1; uint32_t v1Size;
	const uint8_t* v2; uint32_t v2Size;
	bool aes;
};
extern struct NeoRoms neoRoms;

static inline uint16_t neoRomWord(const uint8_t* rom, uint32_t size, uint32_t at, uint16_t open) {
	if (rom && at + 2 <= size) {
		uint16_t word;
		memcpy(&word, rom + at, 2);
		return word;
	}
	return open;
}

// The 68000's 64 KB pages that are plain memory (host-order words), NULL where neoBusRead and neoBusWrite answer.
extern const uint8_t* neoReadPage[256];
extern uint8_t* neoWritePage[256];

// src/neo.c
void neoEvents(void);                       // what's due at neo.clock (neo.clock >= neo.nextEvent)
void neoScheduleEvent(uint64_t at);         // something new is due then
uint16_t neoBusRead(unsigned upper, unsigned lower, uint32_t address);
void neoBusWrite(unsigned upper, unsigned lower, uint32_t address, uint16_t data);
void neoIrqUpdate(void);
void neoZ80Sync(void);                      // the Z80 caught up with the 68000
void neoMapBank(void);                      // the window at 0x200000 made again from neo.bankBase
void neoSelectBank(uint16_t data);          // the bank switch every board over 1 MB of program has
void neoProgramPatch(uint32_t address, uint16_t word);  // a word put over the program's first 64 KB

// src/cartio.c
extern uint16_t neoWindowPlain;             // bit n: page 0x20 + n is the program's bank alone
void neoCartLoad(int cart, uint8_t* fix, uint32_t fixSize);  // the picked slot's board (fix: its S ROM)
bool neoCartBattery(void);
void neoCartPower(void);
void neoCartReset(void);
void neoCartRestore(void);
void neoCartMapProgram(void);               // after the program's pages are made: those the board changes
size_t neoCartStateSize(void);              // what of the board isn't in `neo`
void neoCartStateSave(uint8_t* data);
void neoCartStateLoad(const uint8_t* data);
uint16_t neoCartRead(unsigned upper, unsigned lower, uint32_t address, uint16_t open);
void neoCartWrite(unsigned upper, unsigned lower, uint32_t address, uint16_t data);

// src/cpu68k.c
void neo68kPower(void);
void neo68kReset(void);                     // its /RESET: the stack pointer and PC from the vectors
void neo68kRun(uint64_t until);
void neo68kIrq(int level);                  // the level the board asks for (0 for none)
uint16_t neo68kOpenBus(void);               // the last word on its data bus
size_t neo68kStateSize(void);
void neo68kStateSave(uint8_t* data);
void neo68kStateLoad(const uint8_t* data);

// src/cpuz80.c
void neoZ80Power(void);
void neoZ80Reset(void);
void neoZ80Run(uint64_t until);
void neoZ80Map(void);                       // its memory windows made again
void neoZ80Command(uint8_t command);        // the 68000's command latched (and the NMI asked for)
size_t neoZ80StateSize(void);
void neoZ80StateSave(uint8_t* data);
void neoZ80StateLoad(const uint8_t* data);

// src/lspc.c
void neoLspcPower(void);
bool neoLspcPrepare(struct NeoRegionData* c, uint32_t* mask);  // the C ROMs turned to the renderer's layout
                                            // (neoRoms.sprites), at load; mask: neoRoms.spriteMask's
uint16_t neoLspcRead(uint32_t address, unsigned upper, unsigned lower);
void neoLspcWrite(uint32_t address, uint16_t data, unsigned upper, unsigned lower);
uint16_t neoPaletteRead(uint32_t address);
void neoPaletteWrite(uint32_t address, uint16_t data, unsigned upper, unsigned lower);
void neoPaletteRefresh(void);               // the colours made again (after a state load)
void neoLspcLineStart(void);                // the line neo.line starts: the last one drawn, this one's sprites found
void neoLspcFrameStart(void);               // the vertical sync: the auto animation's count
void neoLspcTimerReload(void);
void neoLspcTimerDue(void);

// src/ym2610.c: the ports, registers and timers
void neoYmPower(void);
uint8_t neoYmRead(unsigned port);
void neoYmWrite(unsigned port, uint8_t data);
void neoYmTimersDue(uint64_t now);
static inline void neoYmTimers(uint64_t now) {  // the timers caught up to now (the Z80's clock)
	if (now >= neo.ym.nextTimer) {
		neoYmTimersDue(now);
	}
}

// src/ymsound.c: the sound
extern void (*neoCommandTrace)(uint64_t clock, uint8_t command);  // tools only: each sound command
extern void (*neoReplyTrace)(uint64_t clock, uint8_t reply);  // tools only: each reply the Z80 sets
extern void (*neoIoTrace)(uint64_t clock, uint32_t address, uint16_t data, unsigned size);  // tools only
extern void (*neoZ80WriteTrace)(uint64_t clock, uint16_t address, uint8_t data);  // tools only
extern void (*neoYmTrace)(uint64_t clock, unsigned port, uint8_t data);  // tools only: each port write
void neoYmSoundStart(void);                 // the board's power: from nothing
void neoYmSoundPower(void);                 // the chip's reset
uint8_t neoYmSsgRead(unsigned address);
void neoYmRegister(unsigned address, uint8_t data);  // a register written (after neoYmRun up to then)
void neoYmRun(uint64_t until);              // the sound made up to then
void neoYmCsm(uint64_t at);                 // timer A's overflow in the CSM mode
void neoYmFrame(uint64_t end);              // the frame's sound into neoAudio
size_t neoYmStateSize(void);
void neoYmStateSave(uint8_t* data);
void neoYmStateLoad(const uint8_t* data);

// src/card.c
bool neoCardPresent(void);
uint16_t neoCardRead(unsigned upper, uint32_t address);
void neoCardWrite(unsigned upper, uint32_t address, uint16_t data);

// src/rtc.c
void neoRtcPower(void);
void neoRtcSet(int year, int month, int day, int weekday, int hour, int minute, int second);
void neoRtcWrite(uint8_t data);             // REG_RTCCTRL: data in, clock, strobe
unsigned neoRtcTp(void);
unsigned neoRtcData(void);

#endif
