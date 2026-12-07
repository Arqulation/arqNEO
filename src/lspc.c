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

enum {
	SPRITES = 381,          // in the lists the chip makes
	SPRITES_PER_LINE = 96,
};

// The colours each palette entry gives: normal, then with the shadow (the latch's Q0) darkening the
// whole picture. 0x2000 entries each (both banks).
static uint32_t pens[2][0x2000];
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

static void makePen(unsigned index) {
	uint16_t const data = neo.lspc.palette[index];
	unsigned const dark = data >> 15;
	unsigned const r = ((data >> 14) & 1) | ((data >> 7) & 0x1e);
	unsigned const g = ((data >> 13) & 1) | ((data >> 3) & 0x1e);
	unsigned const b = ((data >> 12) & 1) | ((data << 1) & 0x1e);
	pens[0][index] = (uint32_t) dac[r][dark] << 16 | (uint32_t) dac[g][dark] << 8 | dac[b][dark];
	pens[1][index] = (uint32_t) dac[r][dark + 2] << 16 | (uint32_t) dac[g][dark + 2] << 8 | dac[b][dark + 2];
}

void neoPaletteRefresh(void) {
	for (unsigned i = 0; i < 0x2000; i++) {
		makePen(i);
	}
}

void neoLspcPower(void) {
	static bool dacMade;
	if (!dacMade) {
		makeDac();
		dacMade = true;
	}
	memset(&neo.lspc, 0, sizeof(neo.lspc));
	neoPaletteRefresh();
}

// The C ROMs turned to the renderer's layout, in place. Each 128-byte tile holds 16 rows; a row's
// pixels 8-15 are in bytes 0-3 of the row's group (y << 2), pixels 0-7 in bytes 0x40-0x43, bit x of each
// byte one of the pixel's planes (bytes 3, 1, 2, 0: planes 3 to 0). The region is padded to a power of
// two so that a pixel's address can be masked.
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
	uint8_t tile[128];
	for (uint32_t t = 0; t + 128 <= size; t += 128) {
		const uint8_t* const src = c->data + t;
		memcpy(tile, src, sizeof(tile));
		uint8_t* dst = c->data + t;
		for (unsigned y = 0; y < 16; y++) {
			for (int half = 0; half < 2; half++) {
				unsigned const base = (half ? 0x00 : 0x40) | (y << 2);
				for (unsigned x = 0; x < 8; x += 2) {
					unsigned pixel[2];
					for (unsigned k = 0; k < 2; k++) {
						unsigned const bit = x + k;
						pixel[k] = ((tile[base | 3] >> bit) & 1) << 3 | ((tile[base | 1] >> bit) & 1) << 2 |
							((tile[base | 2] >> bit) & 1) << 1 | ((tile[base | 0] >> bit) & 1);
					}
					*dst++ = (uint8_t) (pixel[0] | pixel[1] << 4);
				}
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

// The display position counter's next interrupt: (counter + 1) pixels from now.
static void timerReload(void) {
	neo.lspc.timerDeadline = neo.clock + (uint64_t) ((uint64_t) neo.lspc.timerCounter + 1) * NEO_MCLK_PIXEL;
	neo.lspc.timerArmed = 1;
	neoScheduleEvent(neo.lspc.timerDeadline);
}

void neoLspcTimerReload(void) {
	if (neo.lspc.timerControl & 0x40) {
		timerReload();
	}
}

void neoLspcTimerDue(void) {
	uint64_t const due = neo.lspc.timerDeadline;
	neo.lspc.timerArmed = 0;
	if (neo.lspc.timerControl & 0x10) {
		neo.irqPending |= NEO_IRQ_TIMER;
		neoIrqUpdate();
	}
	if (neo.lspc.timerControl & 0x80) {
		// Repeating: from when it came, not from when the board got to it.
		neo.lspc.timerDeadline = due + (uint64_t) ((uint64_t) neo.lspc.timerCounter + 1) * NEO_MCLK_PIXEL;
		neo.lspc.timerArmed = 1;
		neoScheduleEvent(neo.lspc.timerDeadline);
	}
}

// REG_LSPCMODE: the line counter (0xf8-0x1ff, 0x100 at line 0), and the auto animation's count.
static uint16_t mode(void) {
	unsigned const vpos = (unsigned) ((neo.clock / NEO_LINE) % NEO_LINES);
	unsigned v = vpos + 0x100;
	if (v >= 0x200) {
		v -= NEO_LINES;
	}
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
		// The address moves on by the modulo; bit 15 stays.
		setAddress((uint16_t) ((neo.lspc.vramAddress & 0x8000) | ((neo.lspc.vramAddress + neo.lspc.vramModulo) & 0x7fff)));
		break;
	case 2:
		neo.lspc.vramModulo = data;
		break;
	case 3:
		neo.lspc.animationSpeed = (uint8_t) (data >> 8);
		neo.lspc.animationDisabled = (data >> 3) & 1;
		neo.lspc.timerControl = (uint8_t) (data & 0xf0);
		break;
	case 4:
		neo.lspc.timerCounter = (neo.lspc.timerCounter & 0x0000ffff) | (uint32_t) data << 16;
		break;
	case 5:
		neo.lspc.timerCounter = (neo.lspc.timerCounter & 0xffff0000) | data;
		if (neo.lspc.timerControl & 0x20) {
			timerReload();
		}
		break;
	case 6:
		// REG_IRQACK: bit 0 the cold boot's, 1 the timer's, 2 the vertical blank's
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
	makePen(index);
}

// The vertical sync: the auto animation's frame count.
void neoLspcFrameStart(void) {
	if (neo.lspc.animationFrames == 0) {
		neo.lspc.animationFrames = neo.lspc.animationSpeed;
		neo.lspc.animationCounter++;
	} else {
		neo.lspc.animationFrames--;
	}
}

static inline bool onLine(unsigned line, unsigned y, unsigned rows) {
	return rows == 0 || rows >= 0x20 || ((line - y) & 0x1ff) < rows * 16;
}

// The sprites on a line, found at its start into the list for its parity (0x8600 even, 0x8680 odd):
// up to 96, the rest of the list 0.
static void findSprites(unsigned line) {
	uint16_t* list = &neo.lspc.vram[(line & 1) ? 0x8680 : 0x8600];
	unsigned y = 0, rows = 0, found = 0;
	for (unsigned n = 0; n < SPRITES; n++) {
		uint16_t const control = neo.lspc.vram[0x8200 | n];
		if (!(control & 0x40)) {
			y = 0x200 - (control >> 7);
			rows = control & 0x3f;
		}
		if (rows == 0 || !onLine(line, y, rows)) {
			continue;
		}
		list[found++] = (uint16_t) n;
		if (found == SPRITES_PER_LINE) {
			break;
		}
	}
	// The list's rest, and the word after it, cleared.
	memset(list + found, 0, (SPRITES_PER_LINE - found + 1) * sizeof(uint16_t));
}

// The horizontal shrink: which of a tile's 16 pixels show at each of the 16 sizes (MAME's table, from
// the board).
static const uint16_t shrinkX[16] = {
	0x0080, 0x0880, 0x0888, 0x2888, 0x288a, 0x2a8a, 0x2aaa, 0xaaaa, 0xaaea, 0xbaea, 0xbaeb, 0xbbeb, 0xbbef, 0xfbef, 0xfbff, 0xffff,
};

// A line's palette indices (palette << 4 | colour) by the sprites' x: 0 is the picture's first pixel,
// 320 on are off its right side.
static uint16_t lineBuffer[0x200];

static inline unsigned spritePixel(const uint8_t* sprites, uint32_t mask, uint32_t address) {
	address &= mask;
	return (sprites[address >> 1] >> ((address & 1) << 2)) & 15;
}

static void drawSprites(unsigned line) {
	const uint16_t* const vram = neo.lspc.vram;
	const uint16_t* const list = &vram[(line & 1) ? 0x8680 : 0x8600];
	const uint8_t* const sprites = neoRoms.sprites;
	uint32_t const mask = neoRoms.spriteMask;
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
	unsigned x = 0, y = 0, rows = 0, zoomY = 0, zoomX = 0;
	for (int i = 0; i <= last; i++) {
		unsigned const n = list[i] & 0x1ff;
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
		uint8_t const rowAndTile = neoRoms.zoom ? neoRoms.zoom[(zoomY << 8) | zoomLine] : 0;
		unsigned row = rowAndTile & 15, tile = rowAndTile >> 4;
		if (invert) {
			row ^= 15;
			tile ^= 0x1f;
		}
		unsigned const at = (n << 6) | (tile << 1);
		uint16_t const attr = vram[at + 1];
		uint32_t code = ((uint32_t) (attr << 12) & 0xf0000) | vram[at];
		if (!neo.lspc.animationDisabled) {
			if (attr & 8) {
				code = (code & ~7u) | (neo.lspc.animationCounter & 7);
			} else if (attr & 4) {
				code = (code & ~3u) | (neo.lspc.animationCounter & 3);
			}
		}
		if (attr & 2) {
			row ^= 15;  // flipped vertically
		}
		if (!sprites) {
			continue;
		}
		uint32_t address = code << 8 | row << 4;
		int step = 1;
		if (attr & 1) {
			address += 15;  // flipped horizontally
			step = -1;
		}
		uint16_t const palette = (uint16_t) ((attr >> 8) << 4);
		uint16_t shrink = shrinkX[zoomX];
		unsigned px = x;
		for (int k = 0; k < 16 && shrink; k++) {
			if (shrink & 0x8000) {
				// Pixels past 0x1ff wrap to the line's start, as a sprite comes in from the left.
				unsigned const colour = spritePixel(sprites, mask, address);
				if (colour) {
					lineBuffer[px & 0x1ff] = palette | (uint16_t) colour;
				}
				px++;
			}
			shrink = (uint16_t) (shrink << 1);
			address += (uint32_t) step;
		}
	}
}

// The fix layer's tile banks, on the boards with more than 128 KB of fix tiles: the bank of each row of
// tiles comes from video RAM the program fills (MAME's two kinds).
static void fixBanks(unsigned row, int banks[40]) {
	const uint16_t* const vram = neo.lspc.vram;
	if (neo.lspc.fixBanks == NEO_FIX_BANKS_ROWS) {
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

static void drawFix(unsigned line) {
	bool const cart = (neo.latch & NEO_LATCH_CART_FIX) || !neoRoms.sfix;
	const uint8_t* const gfx = cart ? neoRoms.s : neoRoms.sfix;
	if (!gfx) {
		return;
	}
	uint32_t const mask = (cart ? neoRoms.sSize : NEO_SFIX_SIZE) - 1;
	int banks[40] = {0};
	if (cart && mask > 0x1ffff && neo.lspc.fixBanks != NEO_FIX_BANKS_NONE) {
		fixBanks(line >> 3, banks);
	}
	const uint16_t* map = &neo.lspc.vram[0x7000 | (line >> 3)];
	static const uint8_t columns[4] = {0x10, 0x18, 0x00, 0x08};
	uint16_t* out = lineBuffer;
	for (int c = 0; c < 40; c++, map += 0x20) {
		uint16_t const entry = *map;
		unsigned const code = (entry & 0x0fffu) + 0x1000u * (unsigned) banks[c];
		uint32_t const at = (code << 5) | (line & 7);
		uint16_t const palette = (uint16_t) ((entry >> 12) << 4);
		for (int k = 0; k < 4; k++) {
			uint8_t const pair = gfx[(at + columns[k]) & mask];
			if (pair & 0x0f) {
				out[0] = palette | (pair & 0x0f);
			}
			if (pair & 0xf0) {
				out[1] = palette | (pair >> 4);
			}
			out += 2;
		}
	}
}

// The start of line neo.line: the line before drawn, if it's in the picture, then this one's sprites found.
void neoLspcLineStart(void) {
	unsigned const line = neo.line;
	unsigned const drawn = (line + NEO_LINES - 1) % NEO_LINES;
	if (drawn >= NEO_FIRST_LINE && drawn < NEO_VBLANK_LINE) {
		uint16_t const background = 0xfff;
		for (unsigned i = 0; i < 0x200; i++) {
			lineBuffer[i] = background;
		}
		drawSprites(drawn);
		drawFix(drawn);
		unsigned const bank = (neo.latch & NEO_LATCH_PALETTE_BANK) ? 0x1000 : 0;
		const uint32_t* const pen = pens[neo.latch & NEO_LATCH_SHADOW ? 1 : 0] + bank;
		uint32_t* const out = &neoVideo[(drawn - NEO_FIRST_LINE) * NEO_VIDEO_WIDTH];
		for (unsigned x = 0; x < NEO_VIDEO_WIDTH; x++) {
			out[x] = pen[lineBuffer[x]];
		}
	}
	findSprites(line);
}
