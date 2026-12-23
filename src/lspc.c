/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * The sprite and fix layer rules (the lists, the zoom tables, the chains, auto animation, the line
 * timing) and the colour DAC follow MAME's neogeo_spr.cpp, neogeo_v.cpp and neogeo.cpp (BSD-3-Clause;
 * see LICENSES/BSD-3-Clause-MAME.txt). */

// The LSPC: video RAM, the palette, the sprites and fix layer, the display position timer and auto
// animation. The picture is made a line at a time, at the start of the next line (as the chip fills a
// line buffer while the line before shows), with video RAM and the palette as they are then: raster
// effects come out at the line the program makes them.

#include "machine.h"

#include <stdlib.h>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#elif defined(__SSE2__)
#include <emmintrin.h>
#endif

enum {
	SPRITES = 381,          // in the lists the chip makes
	SPRITES_PER_LINE = 96,
};

// The colours each palette entry gives: normal, then with the shadow (the latch's Q0) darkening the
// whole picture. 0x2000 entries each (both banks).
static uint32_t pens[2][0x2000];
static uint16_t pensOf[0x2000];  // the palette they were made from (all 0, black, gives all 0)
static uint8_t dac[32][4];  // a 5-bit level: normal, dark, shadow, dark and shadow

// The C ROMs as the renderer reads them: 4 bits a pixel, two to a byte (low nibble first), each tile's
// 16 rows of 16 pixels in order. romaddr = code << 8 | row << 4 | x, masked.

// The resistor DAC on each colour: five bits through 3900, 2200, 1000, 470 and 220 ohms; the dark bit
// adds an 8200 ohm pulldown, the shadow a 150 ohm one. Full scale is 255 with all five on and no pulldown.
static void makeDac(void) {
	static const double ohms[5] = {3900, 2200, 1000, 470, 220};
	static const double pulldowns[4] = {0, 8200, 150, 1.0 / (1.0 / 8200 + 1.0 / 150)};
	double total = 0;
	for (int i = 0; i < 5; i++) {
		total += 1.0 / ohms[i];
	}
	double weights[4][5];
	for (int p = 0; p < 4; p++) {
		double const g = total + (pulldowns[p] ? 1.0 / pulldowns[p] : 1e-12);
		for (int i = 0; i < 5; i++) {
			weights[p][i] = (1.0 / ohms[i]) / g;  // the output with bit i alone high, Vcc = 1
		}
	}
	// One scale for all four, so that the normal network's full output is 255.
	double sum = 0;
	for (int i = 0; i < 5; i++) {
		sum += weights[0][i];
	}
	double const scale = 255.0 / sum;
	for (int v = 0; v < 32; v++) {
		for (int p = 0; p < 4; p++) {
			double level = 0;
			for (int i = 0; i < 5; i++) {
				if (v >> i & 1) {
					level += weights[p][i] * scale;
				}
			}
			dac[v][p] = (uint8_t) (int) (level + 0.5);
		}
	}
}

// A palette entry's two colours, for a painter's pens.
void neoLspcPen(uint32_t (*to)[0x2000], unsigned index, uint16_t data) {
	unsigned const dark = data >> 15;
	unsigned const r = ((data >> 14) & 1) | ((data >> 7) & 0x1e);
	unsigned const g = ((data >> 13) & 1) | ((data >> 3) & 0x1e);
	unsigned const b = ((data >> 12) & 1) | ((data << 1) & 0x1e);
	to[0][index] = (uint32_t) dac[r][dark] << 16 | (uint32_t) dac[g][dark] << 8 | dac[b][dark];
	to[1][index] = (uint32_t) dac[r][dark + 2] << 16 | (uint32_t) dac[g][dark + 2] << 8 | dac[b][dark + 2];
}

void neoLspcPens(uint32_t (*to)[0x2000]) {
	memcpy(to, pens, sizeof(pens));
}

// The lines drawn here, from the board's own video RAM and colours (or on the picture's thread, from
// its copies: src/lspcthread.c).
static struct NeoPainter live = { neo.lspc.vram, pens, .chainsStale = true };

// Only the entries that changed: run-ahead loads a state every frame.
void neoLspcRefresh(void) {
	for (unsigned i = 0; i < 0x2000; i += 16) {
		if (memcmp(&pensOf[i], &neo.lspc.palette[i], 16 * sizeof(pensOf[0]))) {
			for (unsigned k = i; k < i + 16; k++) {
				neoLspcPen(pens, k, neo.lspc.palette[k]);
				pensOf[k] = neo.lspc.palette[k];
			}
		}
	}
	live.chainsStale = true;
	neoPictureSync();
}

void neoLspcPower(void) {
	static bool dacMade;
	if (!dacMade) {
		makeDac();
		dacMade = true;
	}
	memset(&neo.lspc, 0, sizeof(neo.lspc));
	neoLspcTimerReset(0);
	neoLspcRefresh();
}

// The C ROMs turned to the renderer's layout, in place. Each 128-byte tile holds 16 rows; a row's
// pixels 8-15 are in bytes 0-3 of the row's group (y << 2), pixels 0-7 in bytes 0x40-0x43, bit x of each
// byte one of the pixel's planes (bytes 3, 1, 2, 0: planes 3 to 0). The region is padded to a power of
// two so that a pixel's address can be masked.
uint8_t* neoLspcFixRows(const uint8_t* gfx, uint32_t size) {
	uint8_t* const rows = size ? calloc((size + 31) >> 5, 1) : NULL;
	// A tile's 32 bytes: its row r in bytes r, r + 8, r + 16 and r + 24.
	for (uint32_t i = 0; rows && i < size; i++) {
		if (gfx[i]) {
			rows[i >> 5] |= (uint8_t) (1 << (i & 7));
		}
	}
	return rows;
}

bool neoLspcPrepare(struct NeoRegionData* c, uint32_t* mask) {
	*mask = 0;
	if (!c->data || !c->size) {
		return true;
	}
	uint32_t size = 1;
	while (size < c->size) {
		size <<= 1;
	}
	if (size != c->size) {
		uint8_t* const grown = realloc(c->data, size);
		if (!grown) {
			return false;
		}
		memset(grown + c->size, 0, size - c->size);
		c->data = grown;
		c->size = size;
	}
	// A plane's byte spread out: its bit k to bit 4k, so four planes make 8 pixels of 4 bits.
	uint32_t spread[256];
	for (unsigned v = 0; v < 256; v++) {
		spread[v] = 0;
		for (unsigned k = 0; k < 8; k++) {
			spread[v] |= ((v >> k) & 1u) << (4 * k);
		}
	}
	uint8_t tile[128];
	for (uint32_t t = 0; t + 128 <= size; t += 128) {
		memcpy(tile, c->data + t, sizeof(tile));
		uint8_t* dst = c->data + t;
		for (unsigned y = 0; y < 16; y++) {
			for (int half = 0; half < 2; half++) {
				// 8 pixels, pixel k from bit k of the four planes (planes 3, 1, 2 and 0 its bits 3 to 0),
				// in 4 bytes, low nibble first.
				const uint8_t* const planes = &tile[(half ? 0x00 : 0x40) | (y << 2)];
				uint32_t const pixels = spread[planes[3]] << 3 | spread[planes[1]] << 2 | spread[planes[2]] << 1 | spread[planes[0]];
				*dst++ = (uint8_t) pixels;
				*dst++ = (uint8_t) (pixels >> 8);
				*dst++ = (uint8_t) (pixels >> 16);
				*dst++ = (uint8_t) (pixels >> 24);
			}
		}
	}
	*mask = size * 2 - 1;  // in pixels
	return true;
}

// Video RAM: the address register's write reads the word there at once into the read buffer.
static void setAddress(uint16_t data) {
	neo.lspc.vramAddress = data & 0x8000 ? data & 0x87ff : data;
	neo.lspc.vramRead = neo.lspc.vram[neo.lspc.vramAddress];
}

// The display position counter counts down at each of the pixel clock's falling edges (every 4 master
// clocks from a line's start). Its interrupt comes at the edge after it reaches 0, whether a count or a
// load put it there, and the 68000 sees it at the clock's next rising edge, half a pixel on: an
// interrupt every reload value + 1 pixels, as the LSPC's netlist (the MiSTer core's) has it and as the
// neogeodev wiki's example has it. At the interrupt's edge, a counter told to reload there takes the
// reload value; one that isn't goes on down from 0xffffffff, 2^32 pixels round. A write to REG_TIMERLOW
// that loads it does so at the second edge after the write (the LSPC's synchroniser); the vertical
// blank's load comes at a fixed point in line 0x1f0.
//
// A reload value of 0 reloaded at 0 keeps the counter at 0: its interrupt line goes up a pixel after it
// gets there and stays up (parked), so the 68000 gets one interrupt and no more until the line comes
// down (the reload value or the mode changes) or the interrupt's enable comes on again. The wiki has an
// interrupt every pixel there, which nobody has measured; a Neo Geo CD game loads 0 with the timer on
// and repeating and sets its real period a few instructions later, which it couldn't with an interrupt
// every pixel (docs/OPEN-QUESTIONS.md).
enum { TIMER_OFF, TIMER_COUNTING, TIMER_PARKED };

// The pixel clock's next falling edge after `clock`. Lines start on one, and the clock starts again with
// the LSPC's counters when /RESET lets go, which the 68000's RESET instruction can do between them.
static uint64_t nextEdge(uint64_t clock) {
	uint64_t const phase = neo.lineStart % NEO_MCLK_PIXEL;
	return (clock - phase) / NEO_MCLK_PIXEL * NEO_MCLK_PIXEL + phase + NEO_MCLK_PIXEL;
}

// The counter's interrupt `pixels` edges after the edge `edge`, which the 68000 sees half a pixel later.
static void timerCount(uint64_t edge, uint64_t pixels) {
	neo.lspc.timerArmed = TIMER_COUNTING;
	neo.lspc.timerDeadline = edge + pixels * NEO_MCLK_PIXEL + NEO_MCLK_PIXEL / 2;
	neoScheduleEvent(neo.lspc.timerDeadline);
}

// The reload value put in the counter at the edge `edge`.
static void timerLoad(uint64_t edge) {
	if (neo.lspc.timerCounter || !(neo.lspc.timerControl & 0x80)) {
		timerCount(edge, (uint64_t) neo.lspc.timerCounter + 1);
	} else if (neo.lspc.timerArmed != TIMER_PARKED) {
		timerCount(edge, 1);  // 0, and reloaded at 0: its one interrupt, then parked there
	}
}

// At power and at the board's reset: the counter cleared (0xffffffff to go), its mode's bits off; the
// reload value is kept.
void neoLspcTimerReset(uint64_t clock) {
	neo.lspc.timerControl = 0;
	neo.lspc.animationDisabled = 0;
	timerCount(nextEdge(clock), (uint64_t) 1 << 32);
}

void neoLspcTimerReload(uint64_t at) {
	if (neo.lspc.timerControl & 0x40) {
		timerLoad(at);
	}
}

void neoLspcTimerDue(void) {
	// From the edge it came at, not from when the board got to it.
	uint64_t const edge = neo.lspc.timerDeadline - NEO_MCLK_PIXEL / 2;
	if (neo.lspc.timerControl & 0x10) {
		neoIrqRaise(NEO_IRQ_TIMER);
	}
	if (!(neo.lspc.timerControl & 0x80)) {
		timerCount(edge, (uint64_t) 1 << 32);
	} else if (neo.lspc.timerCounter) {
		timerCount(edge, (uint64_t) neo.lspc.timerCounter + 1);
	} else {
		neo.lspc.timerArmed = TIMER_PARKED;
		neo.lspc.timerDeadline = UINT64_MAX;
	}
}

// REG_LSPCMODE: the count of lines (0xf8-0x1ff, 0x100 at line 0; 0x000-0x0ff after a restart), and the
// auto animation's count.
static uint16_t mode(void) {
	unsigned const v = neoRaster(neo.clock);
	return (uint16_t) (v << 7 | (neo.lspc.animationCounter & 7));  // bit 3, PAL, is 0: an NTSC board
}

uint16_t neoLspcRead(uint32_t address, unsigned upper, unsigned lower) {
	if (!upper) {
		(void) lower;
		return neo68kOpenBus() & 0x00ff;  // the low byte alone isn't decoded
	}
	switch ((address >> 1) & 3) {
	case 0:
	case 1:
		return neo.lspc.vramRead;
	case 2:
		return neo.lspc.vramModulo;
	default:
		return mode();
	}
}

void neoLspcWrite(uint32_t address, uint16_t data, unsigned upper, unsigned lower) {
	if (!upper) {
		return;  // the low byte alone isn't decoded
	}
	if (!lower) {
		data = (uint16_t) ((data & 0xff00) | (data >> 8));
	}
	switch ((address >> 1) & 7) {
	case 0:
		setAddress(data);
		break;
	case 1:
		neo.lspc.vram[neo.lspc.vramAddress] = data;
		if ((neo.lspc.vramAddress & 0xfe00) == 0x8200) {
			live.chainsStale = true;  // a sprite's control word
		}
		if (neoPictureThreaded) {
			neoPictureVram(neo.lspc.vramAddress, data);
		}
		// The address moves on by the modulo; bit 15 stays.
		setAddress((uint16_t) ((neo.lspc.vramAddress & 0x8000) | ((neo.lspc.vramAddress + neo.lspc.vramModulo) & 0x7fff)));
		break;
	case 2:
		neo.lspc.vramModulo = data;
		break;
	case 3:
		neo.lspc.animationSpeed = (uint8_t) (data >> 8);
		neo.lspc.animationDisabled = (data >> 3) & 1;
		if (neo.lspc.timerArmed == TIMER_PARKED) {
			// Parked, its interrupt line up: the enable coming on lets the line through again, and the
			// reload at 0 turned off sends the counter on down from 0 at the next edge.
			if ((data & 0x10) && !(neo.lspc.timerControl & 0x10)) {
				neoIrqRaise(NEO_IRQ_TIMER);
			}
			if (!(data & 0x80)) {
				neo.lspc.timerControl = (uint8_t) (data & 0xf0);
				timerCount(nextEdge(neo.clock), (uint64_t) 1 << 32);
			}
		}
		neo.lspc.timerControl = (uint8_t) (data & 0xf0);
		break;
	case 4:
		neo.lspc.timerCounter = (neo.lspc.timerCounter & 0x0000ffff) | (uint32_t) data << 16;
		if (neo.lspc.timerArmed == TIMER_PARKED && neo.lspc.timerCounter) {
			timerLoad(nextEdge(neo.clock));  // the parked counter's reload at the next edge
		}
		break;
	case 5:
		neo.lspc.timerCounter = (neo.lspc.timerCounter & 0xffff0000) | data;
		if (neo.lspc.timerControl & 0x20) {
			timerLoad(nextEdge(neo.clock) + NEO_MCLK_PIXEL);  // through the synchroniser: the second edge
		} else if (neo.lspc.timerArmed == TIMER_PARKED && neo.lspc.timerCounter) {
			timerLoad(nextEdge(neo.clock));
		}
		break;
	case 6:
		// REG_IRQACK: bit 0 the cold boot's, 1 the timer's, 2 the vertical blank's (on the Neo Geo CD, where
		// the two share level 3, bit 0 or 1 either)
		if (neoRoms.cd && (data & 3)) {
			data |= 3;
		}
		neo.irqPending &= (uint8_t) ~(data & 7);
		neoIrqUpdate();
		break;
	case 7:
		break;  // REG_TIMERSTOP: the timer paused for 32 lines on a PAL board; NTSC here
	}
}

uint16_t neoPaletteRead(uint32_t address) {
	return neo.lspc.palette[((neo.latch & NEO_LATCH_PALETTE_BANK) ? 0x1000 : 0) | ((address >> 1) & 0xfff)];
}

// The palette's RAM takes the whole word whichever byte is written; the 68000 puts a byte on both
// halves of the data bus.
void neoPaletteWrite(uint32_t address, uint16_t data, unsigned upper, unsigned lower) {
	(void) upper, (void) lower;
	unsigned const index = ((neo.latch & NEO_LATCH_PALETTE_BANK) ? 0x1000 : 0) | ((address >> 1) & 0xfff);
	neo.lspc.palette[index] = data;
	neoLspcPen(pens, index, data);
	pensOf[index] = data;
	if (neoPictureThreaded) {
		neoPicturePalette(index, data);
	}
}

// /RESET let go: the auto animation's count is cleared (its counter's clear is nRESETP in the netlist;
// the frame count before it isn't).
void neoLspcRestart(void) {
	neo.lspc.animationCounter = 0;
}

// The count of lines past 0x0ff (bit 8 rising): the auto animation's frame count.
void neoLspcAnimationStep(void) {
	if (neo.lspc.animationFrames == 0) {
		neo.lspc.animationFrames = neo.lspc.animationSpeed;
		neo.lspc.animationCounter++;
	} else {
		neo.lspc.animationFrames--;
	}
}

// The line sprites are found for: MAME's vpos, the LSPC's count of lines less 0x100 on the picture's
// lines, which after a restart (264-519, counts 0x000-0x0ff) is the line less 8.
static inline unsigned spriteLine(unsigned line) {
	return line >= NEO_RESTART_LINE ? line - 8 : line;
}

static inline bool onLine(unsigned line, unsigned y, unsigned rows) {
	return rows == 0 || rows >= 0x20 || ((line - y) & 0x1ff) < rows * 16;
}

// The sprites in order as chains: each sprite whose control word isn't chained (bit 6) starts one, with
// its position and height, and those after it that are chained join it. Every sprite of a chain is on
// the same lines, so a line's list is the chains that are on it, a sprite at a time. Chains of no rows
// (on no line) are left out. Made again when a control word is written.
static void makeChains(struct NeoPainter* p) {
	p->chainCount = 0;
	struct NeoChain* c = NULL;
	unsigned y = 0, rows = 0;
	for (unsigned n = 0; n < SPRITES; n++) {
		uint16_t const control = p->vram[0x8200 | n];
		if (!(control & 0x40) || n == 0) {
			if (!(control & 0x40)) {
				y = 0x200 - (control >> 7);
				rows = control & 0x3f;
			}
			c = rows ? &p->chains[p->chainCount] : NULL;
			if (c) {
				*c = (struct NeoChain) { (uint16_t) n, 0 };
				p->chainY[p->chainCount] = (uint16_t) y;
				p->chainHeight[p->chainCount++] = (uint16_t) (rows >= 0x20 ? 0x200 : rows * 16);
			}
		}
		if (c) {
			c->count++;
		}
	}
	for (unsigned k = p->chainCount; k & 7; k++) {
		p->chainHeight[k] = 0;
	}
	p->chainsStale = false;
}

// Which of the eight chains from y and height are on a line: a byte each, 0xff or 0.
static inline uint64_t chainsOn(const uint16_t* y, const uint16_t* height, unsigned line) {
#if defined(__ARM_NEON)
	uint16x8_t const down = vandq_u16(vsubq_u16(vdupq_n_u16((uint16_t) line), vld1q_u16(y)), vdupq_n_u16(0x1ff));
	return vget_lane_u64(vreinterpret_u64_u8(vmovn_u16(vcltq_u16(down, vld1q_u16(height)))), 0);
#elif defined(__SSE2__)
	__m128i const down = _mm_and_si128(_mm_sub_epi16(_mm_set1_epi16((short) line), _mm_loadu_si128((const __m128i*) y)),
		_mm_set1_epi16(0x1ff));
	__m128i const on = _mm_cmplt_epi16(down, _mm_loadu_si128((const __m128i*) height));
	uint64_t bytes;
	_mm_storel_epi64((__m128i*) &bytes, _mm_packs_epi16(on, on));
	return bytes;
#else
	uint64_t bytes = 0;
	for (unsigned k = 0; k < 8; k++) {
		bytes |= ((line - y[k]) & 0x1ff) < height[k] ? 0xffull << (k * 8) : 0;
	}
	return bytes;
#endif
}

// The sprites on a line, found at its start into the list for its parity (0x8600 even, 0x8680 odd):
// up to 96, the rest of the list 0.
// With no limit (an option, not the chip), the ones past 96 go in the painter's own list.
static void findSprites(struct NeoPainter* p, unsigned line, bool noLimit) {
	if (p->chainsStale) {
		makeChains(p);
	}
	uint16_t* list = &p->vram[(line & 1) ? 0x8680 : 0x8600];
	uint16_t* const beyond = p->beyond[line & 1];
	unsigned found = 0, more = 0;
	unsigned const most = noLimit ? SPRITES_PER_LINE + 382 : SPRITES_PER_LINE;
	for (unsigned k = 0; k < p->chainCount && found + more < most; k += 8) {
		uint64_t on = chainsOn(&p->chainY[k], &p->chainHeight[k], line);
		while (on) {
			unsigned const at = (unsigned) __builtin_ctzll(on) & ~7u;
			on &= ~(0xffull << at);
			struct NeoChain const c = p->chains[k + at / 8];
			for (unsigned n = c.first; n < (unsigned) c.first + c.count && found + more < most; n++) {
				if (found < SPRITES_PER_LINE) {
					list[found++] = (uint16_t) n;
				} else {
					beyond[more++] = (uint16_t) n;
				}
			}
		}
	}
	p->beyondCount[line & 1] = more;
	// The list's rest, and the word after it, cleared.
	memset(list + found, 0, (SPRITES_PER_LINE - found + 1) * sizeof(uint16_t));
}

// The horizontal shrink, from MAME's table (from the board): at each of the 16 sizes, which of a tile's
// 16 pixels show, as their positions left to right.
static const uint8_t shrinkKeep[16][16] = {
	{8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
	{4, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
	{4, 8, 12, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
	{2, 4, 8, 12, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
	{2, 4, 8, 12, 14, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
	{2, 4, 6, 8, 12, 14, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
	{2, 4, 6, 8, 10, 12, 14, 0, 0, 0, 0, 0, 0, 0, 0, 0},
	{0, 2, 4, 6, 8, 10, 12, 14, 0, 0, 0, 0, 0, 0, 0, 0},
	{0, 2, 4, 6, 8, 9, 10, 12, 14, 0, 0, 0, 0, 0, 0, 0},
	{0, 2, 3, 4, 6, 8, 9, 10, 12, 14, 0, 0, 0, 0, 0, 0},
	{0, 2, 3, 4, 6, 8, 9, 10, 12, 14, 15, 0, 0, 0, 0, 0},
	{0, 2, 3, 4, 6, 7, 8, 9, 10, 12, 14, 15, 0, 0, 0, 0},
	{0, 2, 3, 4, 6, 7, 8, 9, 10, 12, 13, 14, 15, 0, 0, 0},
	{0, 1, 2, 3, 4, 6, 7, 8, 9, 10, 12, 13, 14, 15, 0, 0},
	{0, 1, 2, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 0},
	{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
};

// A row of a tile's 16 pixels, pixel k in bits 4k-4k+3 (a row is 8 bytes in order, low nibble first; the
// mask is a power of two of at least a row, so a row never wraps).
static inline uint64_t spriteRow(const uint8_t* sprites, uint32_t mask, uint32_t address) {
	uint64_t row;
	memcpy(&row, sprites + ((address & mask) >> 1), sizeof(row));
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
	row = __builtin_bswap64(row);
#endif
	return row;
}

// A row's pixels put in the line 8 or 16 at a time: NEON on ARM, SSE2 on x86-64; one at a time otherwise.
// rowBytes spreads a row's pixels (pixel k in bits 4k-4k+3) one to a byte, and putEight puts eight of them
// (as 16 bits) at d, as palette | colour where the colour isn't 0, writing back what's there where it is.
#if defined(__ARM_NEON)
static inline uint8x16_t rowBytes(uint64_t pixels) {
	uint8x8_t const v = vcreate_u8(pixels);
	uint8x8x2_t const z = vzip_u8(vand_u8(v, vdup_n_u8(15)), vshr_n_u8(v, 4));
	return vcombine_u8(z.val[0], z.val[1]);
}
static inline void putEight(uint16_t* d, uint8x8_t colours, uint16_t palette) {
	uint16x8_t const c = vmovl_u8(colours);
	vst1q_u16(d, vbslq_u16(vtstq_u16(c, c), vorrq_u16(c, vdupq_n_u16(palette)), vld1q_u16(d)));
}
static inline void putRow16(uint16_t* d, uint64_t pixels, uint16_t palette) {
	uint8x16_t const b = rowBytes(pixels);
	putEight(d, vget_low_u8(b), palette);
	putEight(d + 8, vget_high_u8(b), palette);
}
static inline void putRow8(uint16_t* d, uint32_t pixels, uint16_t palette) {
	putEight(d, vget_low_u8(rowBytes(pixels)), palette);
}
#elif defined(__SSE2__)
static inline __m128i rowBytes(uint64_t pixels) {
	__m128i const v = _mm_loadl_epi64((const __m128i*) &pixels);
	__m128i const low = _mm_set1_epi8(15);
	return _mm_unpacklo_epi8(_mm_and_si128(v, low), _mm_and_si128(_mm_srli_epi16(v, 4), low));
}
static inline void putEight(uint16_t* d, __m128i colours, uint16_t palette) {
	__m128i const clear = _mm_cmpeq_epi16(colours, _mm_setzero_si128());
	__m128i const shown = _mm_or_si128(colours, _mm_set1_epi16((short) palette));
	__m128i const old = _mm_loadu_si128((const __m128i*) d);
	_mm_storeu_si128((__m128i*) d, _mm_or_si128(_mm_and_si128(clear, old), _mm_andnot_si128(clear, shown)));
}
static inline void putRow16(uint16_t* d, uint64_t pixels, uint16_t palette) {
	__m128i const b = rowBytes(pixels);
	putEight(d, _mm_unpacklo_epi8(b, _mm_setzero_si128()), palette);
	putEight(d + 8, _mm_unpackhi_epi8(b, _mm_setzero_si128()), palette);
}
static inline void putRow8(uint16_t* d, uint32_t pixels, uint16_t palette) {
	putEight(d, _mm_unpacklo_epi8(rowBytes(pixels), _mm_setzero_si128()), palette);
}
#else
static inline void putRow16(uint16_t* d, uint64_t pixels, uint16_t palette) {
	for (unsigned k = 0; k < 16; k++) {
		unsigned const colour = (unsigned) (pixels >> (k << 2)) & 15;
		d[k] = colour ? (uint16_t) (palette | colour) : d[k];
	}
}
static inline void putRow8(uint16_t* d, uint32_t pixels, uint16_t palette) {
	for (unsigned k = 0; k < 8; k++) {
		unsigned const colour = (pixels >> (k << 2)) & 15;
		d[k] = colour ? (uint16_t) (palette | colour) : d[k];
	}
}
#endif

// A row's pixels in the other order (flipped horizontally).
static inline uint64_t mirrorRow(uint64_t row) {
	row = __builtin_bswap64(row);
	return (row >> 4 & 0x0f0f0f0f0f0f0f0full) | (row & 0x0f0f0f0f0f0f0f0full) << 4;
}

static void drawSprites(struct NeoPainter* p, const struct NeoLine* l, unsigned line) {
	const uint16_t* const vram = p->vram;
	uint16_t* const lineBuffer = p->lineBuffer;
	const uint16_t* const list = &vram[(line & 1) ? 0x8680 : 0x8600];
	const uint8_t* const sprites = l->sprites;
	uint32_t const mask = l->spriteMask;
	// The chip goes through all 96 entries; the ones left 0 draw sprite 0 again, which puts the same
	// pixels in the same place unless sprite 0 is chained. So past the last entry that isn't 0 one more
	// does the same, unless it's chained.
	int last = SPRITES_PER_LINE - 1;
	if (!(vram[0x8200] & 0x40)) {
		while (last >= 0 && list[last] == 0) {
			last--;
		}
		if (last != SPRITES_PER_LINE - 1) {
			last++;
		}
	}
	// Past a full list, any the limit left out (none unless the option's set; the chip's 96 are all used then).
	unsigned const beyondCount = l->noSpriteLimit && last == SPRITES_PER_LINE - 1 ? p->beyondCount[line & 1] : 0;
	const uint16_t* const beyond = p->beyond[line & 1];
	unsigned x = 0, y = 0, rows = 0, zoomY = 0, zoomX = 0;
	for (int i = 0; i <= last + (int) beyondCount; i++) {
		unsigned const n = (i < SPRITES_PER_LINE ? list[i] : beyond[i - SPRITES_PER_LINE]) & 0x1ff;
		uint16_t const control = vram[0x8200 | n];
		uint16_t const zoom = vram[0x8000 | n];
		if (control & 0x40) {
			// Chained: on to the right of the last, with a new horizontal shrink.
			x = (x + zoomX + 1) & 0x1ff;
			zoomX = (zoom >> 8) & 15;
		} else {
			y = 0x200 - (control >> 7);
			x = vram[0x8400 | n] >> 7;
			zoomY = zoom & 0xff;
			zoomX = (zoom >> 8) & 15;
			rows = control & 0x3f;
		}
		if (x >= 0x140 && x <= 0x1f0) {
			continue;  // all of it off the screen
		}
		if (!onLine(line, y, rows)) {
			continue;  // moved since it was found
		}
		unsigned const spriteLine = (line - y) & 0x1ff;
		unsigned zoomLine = spriteLine & 0xff;
		bool invert = spriteLine & 0x100;
		if (invert) {
			zoomLine ^= 0xff;
		}
		if (rows > 0x20) {
			// Taller than 32 tiles: the shrunk sprite repeats.
			zoomLine %= (zoomY + 1) << 1;
			if (zoomLine > zoomY) {
				zoomLine = ((zoomY + 1) << 1) - 1 - zoomLine;
				invert = !invert;
			}
		}
		uint8_t const rowAndTile = l->zoom ? l->zoom[(zoomY << 8) | zoomLine] : 0;
		unsigned row = rowAndTile & 15, tile = rowAndTile >> 4;
		if (invert) {
			row ^= 15;
			tile ^= 0x1f;
		}
		unsigned const at = (n << 6) | (tile << 1);
		uint16_t const attr = vram[at + 1];
		uint32_t code = ((uint32_t) (attr << 12) & 0xf0000) | vram[at];
		if (!l->animationDisabled) {
			if (attr & 8) {
				code = (code & ~7u) | (l->animationCounter & 7);
			} else if (attr & 4) {
				code = (code & ~3u) | (l->animationCounter & 3);
			}
		}
		if (attr & 2) {
			row ^= 15;  // flipped vertically
		}
		if (!sprites) {
			continue;
		}
		uint64_t pixels = spriteRow(sprites, mask, code << 8 | row << 4);
		if (!pixels) {
			continue;  // a clear row
		}
		if (attr & 1) {
			pixels = mirrorRow(pixels);  // flipped horizontally
		}
		uint16_t const palette = (uint16_t) ((attr >> 8) << 4);
		// The pixels shown, at the size's positions; a pixel 0 is clear. Past 0x1ff they wrap to the line's
		// start, as a sprite comes in from the left; short of that, a straight run the compiler can do
		// several at a time (a clear pixel writes back what was there).
		const uint8_t* const keep = shrinkKeep[zoomX];
		unsigned const count = zoomX + 1;
		if (x + count <= 0x200) {
			uint16_t* const d = lineBuffer + x;
			if (count == 16) {
				putRow16(d, pixels, palette);
			} else {
#if defined(__ARM_NEON) && defined(__aarch64__)
				// The kept pixels picked by a table lookup into the first `count` bytes, the rest made clear
				// (so the 16 written past them are what was there: the line has room for them).
				static const uint8_t lanes[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
				uint8x16_t const kept = vandq_u8(vqtbl1q_u8(rowBytes(pixels), vld1q_u8(keep)),
					vcltq_u8(vld1q_u8(lanes), vdupq_n_u8((uint8_t) count)));
				putEight(d, vget_low_u8(kept), palette);
				putEight(d + 8, vget_high_u8(kept), palette);
#else
				for (unsigned k = 0; k < count; k++) {
					unsigned const colour = (unsigned) (pixels >> (keep[k] << 2)) & 15;
					d[k] = colour ? (uint16_t) (palette | colour) : d[k];
				}
#endif
			}
		} else {
			for (unsigned k = 0; k < count; k++) {
				unsigned const colour = (unsigned) (pixels >> (keep[k] << 2)) & 15;
				if (colour) {
					lineBuffer[(x + k) & 0x1ff] = (uint16_t) (palette | colour);
				}
			}
		}
	}
}

// The fix layer's tile banks, on the boards with more than 128 KB of fix tiles: the bank of each row of
// tiles comes from video RAM the program fills (MAME's two kinds).
static void fixBanks(const uint16_t* vram, int kind, unsigned row, int banks[40]) {
	if (kind == NEO_FIX_BANKS_ROWS) {
		// A row's bank (0-3, inverted) set by an entry pair in two of the map's columns.
		int bank = 0, y = 0, k = 0;
		int rows[34] = {0};
		while (y < 32) {
			if (vram[0x7500 + k] == 0x0200 && (vram[0x7580 + k] & 0xff00) == 0xff00) {
				bank = vram[0x7580 + k] & 3;
				rows[y++] = bank;
			}
			rows[y++] = bank;
			k += 2;
		}
		for (int c = 0; c < 40; c++) {
			banks[c] = rows[(row - 2) & 31] ^ 3;
		}
	} else {
		// Each cell's own: two bits a cell, six cells to a word in the map's column at 0x7500.
		for (int c = 0; c < 40; c++) {
			banks[c] = ((vram[0x7500 + ((row - 1) & 31) + 32 * (c / 6)] >> (5 - (c % 6)) * 2) & 3) ^ 3;
		}
	}
}

static void drawFix(struct NeoPainter* p, const struct NeoLine* l, unsigned line) {
	bool const cart = (l->latch & NEO_LATCH_CART_FIX) || !l->sfix;
	const uint8_t* const gfx = cart ? l->s : l->sfix;
	if (!gfx) {
		return;
	}
	// The rows that aren't clear, when the ROM's known: a clear one draws nothing.
	const uint8_t* const rows = cart ? l->sRows : l->sfixRows;
	uint8_t const bit = (uint8_t) (1 << (line & 7));
	uint32_t const mask = (cart ? l->sSize : NEO_SFIX_SIZE) - 1;
	int banks[40] = {0};
	if (cart && mask > 0x1ffff && l->fixBanks != NEO_FIX_BANKS_NONE) {
		fixBanks(p->vram, l->fixBanks, line >> 3, banks);
	}
	const uint16_t* map = &p->vram[0x7000 | (line >> 3)];
	static const uint8_t columns[4] = {0x10, 0x18, 0x00, 0x08};
	uint16_t* out = p->lineBuffer;
	for (int c = 0; c < 40; c++, map += 0x20) {
		uint16_t const entry = *map;
		unsigned const code = (entry & 0x0fffu) + 0x1000u * (unsigned) banks[c];
		uint32_t const at = (code << 5) | (line & 7);
		if (rows && !(rows[(at & mask) >> 5] & bit)) {
			out += 8;
			continue;
		}
		uint16_t const palette = (uint16_t) ((entry >> 12) << 4);
		// The row's four bytes, two pixels each (low nibble on the left), from its columns in the tile.
		uint32_t const pixels = (uint32_t) gfx[(at + columns[0]) & mask] | (uint32_t) gfx[(at + columns[1]) & mask] << 8 |
			(uint32_t) gfx[(at + columns[2]) & mask] << 16 | (uint32_t) gfx[(at + columns[3]) & mask] << 24;
		if (pixels) {
			putRow8(out, pixels, palette);
		}
		out += 8;
	}
}

// A line's start with p: the line before drawn, if it's in the picture, then this one's sprites found.
void neoLspcLine(struct NeoPainter* p, const struct NeoLine* l) {
	unsigned const line = l->line;
	unsigned const drawn = line ? line - 1 : NEO_LINES - 1;  // (the lines after a restart, 264 on, aren't)
	if (drawn >= NEO_FIRST_LINE && drawn < NEO_VBLANK_LINE) {
		uint32_t* const out = &neoVideo[(drawn - NEO_FIRST_LINE) * NEO_VIDEO_WIDTH];
		if (l->black) {
			memset(out, 0, NEO_VIDEO_WIDTH * sizeof(out[0]));
		} else {
			// (Only the picture's 320 are filled: sprites' pixels past it are never shown.)
			uint16_t const background = 0xfff;
			for (unsigned i = 0; i < NEO_VIDEO_WIDTH; i++) {
				p->lineBuffer[i] = background;
			}
			if (!l->hideSprites) {
				drawSprites(p, l, drawn);
			}
			if (!l->hideFix) {
				drawFix(p, l, drawn);
			}
			unsigned const bank = (l->latch & NEO_LATCH_PALETTE_BANK) ? 0x1000 : 0;
			const uint32_t* const pen = p->pens[l->latch & NEO_LATCH_SHADOW ? 1 : 0] + bank;
			// Eight at a time, their lookups started together (an in-order core would wait on each in turn).
			const uint16_t* const index = p->lineBuffer;
			for (unsigned x = 0; x < NEO_VIDEO_WIDTH; x += 8) {
				uint32_t const c0 = pen[index[x]], c1 = pen[index[x + 1]], c2 = pen[index[x + 2]], c3 = pen[index[x + 3]];
				uint32_t const c4 = pen[index[x + 4]], c5 = pen[index[x + 5]], c6 = pen[index[x + 6]], c7 = pen[index[x + 7]];
				out[x] = c0, out[x + 1] = c1, out[x + 2] = c2, out[x + 3] = c3;
				out[x + 4] = c4, out[x + 5] = c5, out[x + 6] = c6, out[x + 7] = c7;
			}
		}
	}
	findSprites(p, spriteLine(line), l->noSpriteLimit);
}

static bool noSpriteLimit, hideSprites, hideFix;  // neoVideoOptions
bool neoPictureSkipped;

void neoVideoOptions(bool noLimit, bool noSprites, bool noFix) {
	noSpriteLimit = noLimit;
	hideSprites = noSprites;
	hideFix = noFix;
}

// The start of line neo.line, with video RAM, the colours and the board's switches as they are now:
// drawn here, or given to the picture's thread (which finds the sprites on its copy of video RAM, as
// they're found here into the board's).
void neoLspcLineStart(void) {
	if (neoPictureSkipped) {
		findSprites(&live, spriteLine(neo.line), noSpriteLimit);
		return;
	}
	struct NeoLine const l = {
		neoRoms.sprites, neoRoms.zoom, neoRoms.s, neoRoms.sfix, neoRoms.spriteMask, neoRoms.sSize, neo.line, neo.latch,
		neo.lspc.animationCounter, neo.lspc.animationDisabled, neo.lspc.fixBanks,
		// The Neo Geo CD's own switches: its picture off (black) while 0xff0119 is 0, as at reset, and its
		// sprites or fix layer hidden.
		neoRoms.cd && !neoCd.video, (neoRoms.cd && neoCd.hideSprites) || hideSprites, (neoRoms.cd && neoCd.hideFix) || hideFix,
		noSpriteLimit, neoRoms.sRows, neoRoms.sfixRows,
	};
	if (neoPictureLine(&l)) {
		findSprites(&live, spriteLine(neo.line), l.noSpriteLimit);
	} else {
		neoLspcLine(&live, &l);
	}
}
