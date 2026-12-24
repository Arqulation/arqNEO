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
// picture is lines 16 to 239, the vertical blank starts at 240 and the sync at 256. Lines 264 to 519 are
// the LSPC's counts 0x000 to 0x0ff, which it only goes through after /RESET lets go (neo.c's restart).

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
	NEO_TIMER_RELOAD_AT = 1140, // and that the timer loads, when told to (its interrupt from a load of 0 is
	                            // seen at 1146, where Charles MacDonald's measurements put it)
	NEO_BLANK_END_LINE = 16,    // the line the vertical blank ends on (0x110)
	NEO_RASTER_CHANGE_AT = 56,  // master clocks into a line that the LSPC's count of lines changes, and
	                            // with it the vertical blank's edges (BNKB) and the auto animation
	NEO_RESTART_LINE = 264,     // the line after a restart, the LSPC's count 0x000
	NEO_RESTART_BLANK_END_LINE = 280,  // its 0x010, where the vertical blank ends
	NEO_RESTART_VBLANK_LINE = 504,     // its 0x0f0, where the vertical blank starts
	NEO_RESTART_END = 520,      // after its 0x0ff comes line 0 (0x100)
};

// The 68000's interrupts that wait to be acknowledged (REG_IRQACK's bits, in its order).
enum {
	NEO_IRQ_COLD = 1 << 0,    // level 3: the board just powered on
	NEO_IRQ_TIMER = 1 << 1,   // the display position timer, level 2 (level 3 on the CD)
	NEO_IRQ_VBLANK = 1 << 2,  // level 1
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
	uint8_t timerArmed;         // the counter: counting, or parked at 0 (src/lspc.c)
	uint32_t timerCounter;      // the display position counter's reload value
	uint64_t timerDeadline;     // when the 68000 next sees its interrupt (UINT64_MAX while parked)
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
	uint32_t special;           // board 26's move of the program past 64 KB (a 2005 bootleg anniversary
	                            // edition of a fighting series picks it with a write at 0x2ffff8)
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
	uint16_t line;              // the line the beam is on (vpos, or 264-519 after a restart)
	uint16_t lineBefore;        // the one before it
	uint8_t lineDone;           // the line's events done: bit 0 the vertical blank interrupt, bit 1 the timer
	                            // reload (lines 240 and 504), bit 2 the auto animation's step (line 0)
	uint8_t displays[3];        // the cabinet's displays: the two credits' and the lit marquee panel (neoDisplay*)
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
	uint64_t watchdogDeadline;  // when the watchdog's count gets to 8, or, holding /RESET, when it lets go
	uint8_t resetHeld;          // the watchdog holding /RESET (at power too)
	uint8_t resetPulled;        // the 68000's RESET instruction pulling it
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
	uint8_t ledData, ledLatches;  // REG_LEDDATA and REG_LEDLATCHES as last written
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
	uint8_t* sRows; uint8_t* sfixRows;      // neoLspcFixRows of s and sfix (NULL for the CD's fix RAM)
	const uint8_t* v1; uint32_t v1Size;
	const uint8_t* v2; uint32_t v2Size;
	bool aes;
	bool cd;                                // a Neo Geo CD (then aes too: its ports and video are the AES's)
};
extern struct NeoRoms neoRoms;
extern unsigned neoMuted;  // neoSoundMute's NEO_MUTE_*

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
void neoWatchdogKick(void);                 // a kick (or the Neo Geo CD's 0xff016f written): its count from 0
uint64_t neoTimeLoaded(uint64_t at);       // a time from a state: neo.clock if it's over a second from it
void neoResetPulled(unsigned clocks);       // the 68000's RESET instruction: /RESET pulled, then let go
unsigned neoRaster(uint64_t clock);         // the LSPC's count of lines then (0x000-0x1ff)
extern bool neoMameTiming;                  // the board started and run as MAME's is (neoTimingLikeMame)
extern unsigned neoWatchdogResets;          // the watchdog's resets since power (for neorun; not in a state)
uint16_t neoBusRead(unsigned upper, unsigned lower, uint32_t address);
void neoBusWrite(unsigned upper, unsigned lower, uint32_t address, uint16_t data);
void neoIrqUpdate(void);
void neoIrqRaise(uint8_t irq);              // NEO_IRQ_* comes
void neoZ80Sync(void);                      // the Z80 caught up with the 68000
void neoMapBank(void);                      // the window at 0x200000 made again from neo.bankBase
void neoSelectBank(uint16_t data);          // the bank switch every board over 1 MB of program has
void neoProgramPatch(uint32_t address, uint16_t word);  // a word put over the program's first 64 KB

// src/cartio.c
extern uint16_t neoWindowPlain;             // bit n: page 0x20 + n is the program's bank alone
void neoCartLoad(int cart, uint8_t* fix, uint32_t fixSize);  // the picked slot's board (fix: its S ROM)
bool neoCartWritesFix(void);  // the picked slot's board changes its S ROM's tiles as it runs
bool neoCartBattery(void);
void neoCartPower(void);
void neoCartReset(void);
void neoCartRestore(void);
void neoCartMapProgram(void);               // after the program's pages are made: those the board changes
size_t neoCartStateSize(void);              // what of the board isn't in `neo`
void neoCartStateSave(uint8_t* data);
void neoCartStateLoad(const uint8_t* data);
uint16_t neoCartRead(unsigned upper, unsigned lower, uint32_t address, uint16_t open);
void neoCartProgramWrite(uint32_t address);  // a write to the program's addresses (0x000000-0x01ffff)
void neoCartWrite(unsigned upper, unsigned lower, uint32_t address, uint16_t data);

// The Neo Geo CD's own hardware (src/cd.c), in neoCd while a disc is loaded: what replaces the
// cartridge (RAM the program, sprites, fix layer, samples and the Z80's program are loaded into), the
// DMA controller that loads them, the CD controller (an LC8951) and the drive it talks to, nibble by
// nibble. All of it goes in a save state; the save file is the internal memory card (backup).
enum {
	NEO_CD_AUDIO_RING = 4096,   // stereo samples of CD audio between the drive and the mixer (a power of 2)
};
struct NeoCd {
	// The registers at 0xff0000
	uint8_t area;               // REG_TRANSAREA: what the window at 0xe00000 shows
	uint8_t spriteBank, pcmBank;
	uint8_t busSprites, busPcm, busZ80, busFix;  // what the 68000 holds the bus of
	uint8_t hideSprites, hideFix, video;
	uint8_t z80Released;        // 0xff0183: the Z80 (and the YM2610) out of reset
	uint8_t watchdogOn;         // 0xff016f
	uint8_t irqEnabled;         // 0xff0181
	uint16_t irqMask1, irqMask2;  // 0xff0002, 0xff0004
	uint8_t irqFlags;           // 0xff000f: 0x20 the decoder's, 0x10 the drive's, until acknowledged there
	uint8_t irqSources;         // the two waiting for the 68000 (bit 0 the decoder's, bit 1 the drive's)
	uint8_t irqTaken;           // NEO_IRQ_* the 68000 has taken since they came (each comes once)
	uint8_t vblankHeld;         // a vertical blank interrupt that 0xff0004 holds back
	// The DMA controller
	uint32_t dmaAddress1, dmaAddress2, dmaCount;
	uint16_t dmaValue, dmaMode;
	// The LC8951
	struct {
		uint8_t pointer, ifstat, ifctrl, ctrl0, ctrl1, stat[4], head[4], bypassed;
		uint16_t dbc, dac, wa, pt;
		uint8_t buffer[0x10000];
	} cdc;
	// The drive and its link
	struct {
		uint8_t command[5], response[5];
		uint8_t commandAt, responseAt, strobe;
		uint8_t status;         // what it's doing (the response's high nibble)
		uint8_t data, audio;    // reading a data track, playing an audio one
		uint32_t lba;           // where it is (0: track 1's INDEX 01)
		uint64_t lastTick, nextTick;  // its sector clock's
	} drive;
	// CD audio from the drive for the mixer: 44.1 kHz sample k at audio[k % NEO_CD_AUDIO_RING]; those
	// before audioCleared are mixed and silenced.
	uint64_t audioCleared;
	int16_t audio[NEO_CD_AUDIO_RING * 2];
	// RAM
	uint8_t backup[0x2000];     // the internal memory card: the save file
	uint8_t z80[0x10000];
	uint8_t fix[0x20000];
	uint8_t pcm[0x100000];      // both of the YM2610's sample buses
	uint8_t program[0x200000];  // host-order words
	uint8_t sprites[0x400000];  // the renderer's layout (src/lspc.c), turned from the 68000's at each write
};
extern struct NeoCd neoCd;

// src/cdquick.c: quick states of it, for run-ahead. The RAM from fix on is in 64 KB blocks; one not kept
// since the last quick state is kept before it's written, by neoCdTouch.
enum { NEO_CD_BLOCKS = 114 };
extern uint8_t neoCdUnkept[NEO_CD_BLOCKS];
void neoCdKeep(unsigned block);
void neoCdKeepAll(void);                    // before all of it is written
size_t neoCdQuickSize(void);
void neoCdQuickSave(uint8_t* p);
bool neoCdQuickGood(const uint8_t* p);      // whether it can be loaded
void neoCdQuickLoad(const uint8_t* p);
void neoCdQuickForget(void);                // none can be loaded any more
static inline void neoCdTouch(const uint8_t* at) {
	unsigned const block = (unsigned) ((size_t) (at - neoCd.fix) >> 16);
	if (__builtin_expect(neoCdUnkept[block], 0)) {
		neoCdKeep(block);
	}
}

// src/cd.c
extern void (*neoCdTrace)(uint64_t clock, const uint8_t* command, const uint8_t* response);  // tools only:
                                            // each command the drive takes, and its answer (5 bytes each)
bool neoCdOpen(const char* path, char* problem, size_t size);  // the disc
void neoCdClose(void);
void neoCdConfigure(int model, int region);  // enum NeoCdModel, enum NeoCdRegion
void neoCdPower(void);                      // at power, after neo's
void neoCdReset(void);                      // at power and the watchdog's reset, before the 68000's
void neoCdTick(void);                       // the drive's sector clock
uint32_t neoCdIack(int level);              // the 68000 takes an interrupt: its vector
void neoCdIrqRaise(uint8_t irq);            // NEO_IRQ_* comes
uint16_t neoCdRead(unsigned upper, unsigned lower, uint32_t address, uint16_t open);  // 0x000000-0x2fffff, 0x800000-0xbfffff, 0xd00000 on
bool neoCdWrite(unsigned upper, unsigned lower, uint32_t address, uint16_t data);  // the same; false: not the CD's
bool neoCdSoundCommand(uint8_t command);    // 0x320000: false if the Z80 can't take it
void neoCdMixAudio(int16_t* out, unsigned count, uint64_t first);  // CD audio added to the YM2610's samples
bool neoCdZ80Held(void);
void neoCdMapProgram(void);                 // pages 0x000000-0x1fffff
void neoCdLoaded(void);                     // after a state's neoCd is copied: its indices brought into range

// src/cpu68k.c
void neo68kPower(void);
void neo68kReset(void);                     // its /RESET: the stack pointer and PC from the vectors
void neo68kHalt(void);                      // held in reset until neo68kReset
void neo68kRun(void);                       // to neo.frameEnd, which a restart can move
void neo68kIrq(int level);                  // the level the board asks for (0 for none)
uint16_t neo68kOpenBus(void);               // the last word on its data bus
size_t neo68kStateSize(void);
void neo68kStateSave(uint8_t* data);
void neo68kStateLoad(const uint8_t* data);

// src/cpuz80.c
void neoZ80Power(void);
void neoZ80Reset(void);
void neoZ80CpuReset(void);                  // the processor's reset alone (the Neo Geo CD's)
void neoZ80Run(uint64_t until);
void neoZ80Map(void);                       // its memory windows made again
void neoZ80Command(uint8_t command);        // the 68000's command latched (and the NMI asked for)
size_t neoZ80StateSize(void);
void neoZ80StateSave(uint8_t* data);
void neoZ80StateLoad(const uint8_t* data);

// src/lspc.c
void neoLspcPower(void);
bool neoLspcPrepare(struct NeoRegionData* c, uint32_t* mask);  // the C ROMs turned to the renderer's layout
// A fix ROM's rows that aren't clear: a byte a tile, bit r for its row r (malloc'd; NULL without memory).
uint8_t* neoLspcFixRows(const uint8_t* gfx, uint32_t size);
                                            // (neoRoms.sprites), at load; mask: neoRoms.spriteMask's
uint16_t neoLspcRead(uint32_t address, unsigned upper, unsigned lower);
void neoLspcWrite(uint32_t address, uint16_t data, unsigned upper, unsigned lower);
uint16_t neoPaletteRead(uint32_t address);
void neoPaletteWrite(uint32_t address, uint16_t data, unsigned upper, unsigned lower);
void neoLspcRefresh(void);                  // the colours and sprite chains made again (after a state load)
void neoLspcLineStart(void);                // the line neo.line starts: the last one drawn, this one's sprites found
void neoLspcAnimationStep(void);            // the count of lines past 0x0ff: the auto animation's count
void neoLspcRestart(void);                  // /RESET let go: the auto animation's count cleared
void neoLspcTimerReload(uint64_t at);        // the vertical blank's load, when told to
void neoLspcTimerReset(uint64_t clock);      // at power and the board's reset: the counter cleared, its mode off
void neoLspcTimerDue(void);

// What draws lines: video RAM and the colours as its lines see them (the board's own, or the picture
// thread's copies), the sprites' chains made from video RAM, and a line's palette indices by x (320 on
// are off the picture's right side).
struct NeoChain {
	uint16_t first, count;           // its sprites
};
struct NeoPainter {
	uint16_t* vram;                  // the sprites each line finds are put in it, as the chip does
	uint32_t (*pens)[0x2000];        // each palette entry's colour, normal and shadowed
	bool chainsStale;                // a sprite's control word written since the chains were made
	unsigned chainCount;
	struct NeoChain chains[384];
	uint16_t chainY[384], chainHeight[384];  // where each is, in lines (heights 0 past the last, to a multiple of 8)
	uint16_t lineBuffer[0x200 + 16];  // (16 past its end, as a shrunk sprite's row is written 16 at a time)
	uint16_t beyond[2][382];         // with no sprite limit, each list's sprites past its 96 (neoVideoOptions)
	unsigned beyondCount[2];
};
// A line's start as drawing sees the board, besides video RAM and the colours.
struct NeoLine {
	const uint8_t* sprites;
	const uint8_t* zoom;
	const uint8_t* s;
	const uint8_t* sfix;
	uint32_t spriteMask, sSize;
	uint16_t line;                   // the line starting: the one before is drawn
	uint8_t latch;                   // NEO_LATCH_*
	uint8_t animationCounter, animationDisabled, fixBanks;
	bool black, hideSprites, hideFix;  // the Neo Geo CD's switches (or the options')
	bool noSpriteLimit;              // neoVideoOptions
	const uint8_t* sRows;            // neoLspcFixRows of s and sfix, or NULL
	const uint8_t* sfixRows;
};
void neoLspcPen(uint32_t (*to)[0x2000], unsigned index, uint16_t data);  // a palette entry's colours
void neoLspcPens(uint32_t (*to)[0x2000]);  // all of the board's, copied
void neoLspcLine(struct NeoPainter* p, const struct NeoLine* l);  // the line before drawn, this one's sprites found

// src/lspcthread.c: Fast's picture drawn on a thread of its own
extern bool neoPictureThreaded;             // lines go to the thread
void neoPictureWanted(bool on);             // whether they may (the thread starts at the next line)
bool neoPictureLine(const struct NeoLine* l);  // the line given to the thread, or false to draw it here
void neoPictureVram(uint16_t address, uint16_t data);  // the board's writes, for the thread's copies
void neoPicturePalette(unsigned index, uint16_t data);
void neoPictureFence(void);                 // every line given to the thread drawn: before the picture's
                                            // read, or what lines read (the sprites' and fix tiles' memory) changed
void neoPictureSync(void);                  // the thread's copies made the board's again (a state loaded, power)
void neoPictureStop(void);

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
