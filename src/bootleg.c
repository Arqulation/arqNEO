/* Copyright (c) S. Smith, David Haywood, Fabio Priuli, Razoola, Mr.K, iq_132 and the other MAME contributors
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Ported from MAME 0.289's src/devices/bus/neogeo/: the bootleg boards' files (boot_*.cpp, prot_misc.cpp
 * and the bootleg protection and homebrew boards' files; BSD-3-Clause); see LICENSES/BSD-3-Clause-MAME.txt. */

// What the bootleg boards did to their ROMs, undone once at load, board by board in MAME's order
// (BOOT_01 to BOOT_27, src/carts.h). Most shuffle the program's blocks or words, the sprites' tiles,
// the fix layer's bytes or the samples' bits; some boards' own chips also put a few words over the
// program, which is done here too, as MAME does it. What they do while the game runs is src/cartio.c's.
//
// Regions as src/decrypt.c has them: the program in host-order words (a little-endian host), the
// rest bytes, the Z80's program as MAME lays it out (its first 64 KB, then the whole ROM from 0x10000).

#include "decrypt.h"
#include "sets.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t bitswap(uint32_t value, int bits, const uint8_t* order) {
	uint32_t out = 0;
	for (int i = 0; i < bits; i++) {
		out |= ((value >> order[i]) & 1u) << (bits - 1 - i);
	}
	return out;
}

#define BITSWAP(value, bits, ...) bitswap((value), (bits), (const uint8_t[]) { __VA_ARGS__ })

static uint16_t get16(const uint8_t* p, uint32_t word) {
	uint16_t v;
	memcpy(&v, p + 2 * (size_t) word, 2);
	return v;
}

static void put16(uint8_t* p, uint32_t word, uint16_t v) {
	memcpy(p + 2 * (size_t) word, &v, 2);
}

static uint8_t* copyOf(const uint8_t* p, size_t size) {
	uint8_t* copy = malloc(size);
	if (copy) {
		memcpy(copy, p, size);
	}
	return copy;
}

// ---- Shared by several boards

// The sprites' 64-byte halves of each tile pair swapped.
static bool cxSwap(uint8_t* c, uint32_t size) {
	uint8_t* buf = copyOf(c, size);
	if (!buf) {
		return false;
	}
	for (uint32_t i = 0; i < size / 0x40; i++) {
		memcpy(&c[i * 0x40], &buf[(i ^ 1) * 0x40], 0x40);
	}
	free(buf);
	return true;
}

// The fix layer: kind 1 swaps each 16 bytes' halves, kind 2 each byte's bits 0 and 5.
static bool sxDecrypt(uint8_t* s, uint32_t size, int kind) {
	if (kind == 1) {
		uint8_t* buf = copyOf(s, size);
		if (!buf) {
			return false;
		}
		for (uint32_t i = 0; i + 0x10 <= size; i += 0x10) {
			memcpy(&s[i], &buf[i + 8], 8);
			memcpy(&s[i + 8], &buf[i], 8);
		}
		free(buf);
	} else {
		for (uint32_t i = 0; i < size; i++) {
			s[i] = (uint8_t) BITSWAP(s[i], 8, 7, 6, 0, 4, 3, 2, 1, 5);
		}
	}
	return true;
}

// ---- BOOT_01 to BOOT_04: the 2003 bootlegs of the 2001 boards

static void board1FixDo(uint8_t* c, uint32_t start, uint32_t end, int bit3, int bit2, int bit1, int bit0, uint8_t* tiles) {
	enum { TILE = 128 };
	uint8_t* real = c + (size_t) start * TILE;
	for (uint32_t i = 0; i < (end - start) / 16; i++) {
		for (unsigned j = 0; j < 16; j++) {
			unsigned const offset = (j & 1) << bit0 | ((j >> 1) & 1) << bit1 | ((j >> 2) & 1) << bit2 | ((j >> 3) & 1) << bit3;
			memcpy(&tiles[j * TILE], real + offset * TILE, TILE);
		}
		memcpy(real, tiles, TILE * 16);
		real += 16 * TILE;
	}
}

static void board1AddressFix(uint8_t* c, uint32_t start, uint32_t end, uint8_t* tiles) {
	board1FixDo(c, start + 512 * 0, end + 512 * 0, 0, 3, 2, 1, tiles);
	board1FixDo(c, start + 512 * 1, end + 512 * 1, 1, 0, 3, 2, tiles);
	board1FixDo(c, start + 512 * 2, end + 512 * 2, 2, 1, 0, 3, tiles);
	board1FixDo(c, start + 512 * 5, end + 512 * 5, 0, 1, 2, 3, tiles);
	board1FixDo(c, start + 512 * 6, end + 512 * 6, 0, 1, 2, 3, tiles);
	board1FixDo(c, start + 512 * 7, end + 512 * 7, 0, 2, 3, 1, tiles);
}

// The sprites: the first 64 MB, in 512-tile groups (MAME's function for board 1's sprites).
static void board1Sprites(uint8_t* c) {
	uint8_t tiles[16 * 128];
	static const uint32_t ranges[6][2] = {{0, 192}, {200, 392}, {400, 592}, {600, 792}, {800, 992}, {1000, 1016}};
	for (int r = 0; r < 6; r++) {
		for (uint32_t i = ranges[r][0]; i <= ranges[r][1]; i += 8) {
			board1AddressFix(c, i * 512, i * 512 + 512, tiles);
		}
	}
}

// 128 KB in four 32 KB quarters, the middle two swapped.
static bool board1Quarters(uint8_t* p) {
	enum { QUARTER = 8 * 32 * 128 };
	uint8_t* tmp = malloc(4 * QUARTER);
	if (!tmp) {
		return false;
	}
	memcpy(&tmp[0 * QUARTER], p + 0 * QUARTER, QUARTER);
	memcpy(&tmp[1 * QUARTER], p + 2 * QUARTER, QUARTER);
	memcpy(&tmp[2 * QUARTER], p + 1 * QUARTER, QUARTER);
	memcpy(&tmp[3 * QUARTER], p + 3 * QUARTER, QUARTER);
	memcpy(p, tmp, 4 * QUARTER);
	free(tmp);
	return true;
}

// The Z80's program: its 128 KB's quarters, and its first 64 KB again at the region's start.
static bool board1Sound(uint8_t* m) {
	if (!board1Quarters(m + 0x10000)) {
		return false;
	}
	memcpy(m, m + 0x10000, 0x10000);
	return true;
}

static void board1Patch(uint8_t* p) {
	put16(p, 0xf415a / 2, 0x4ef9);
	put16(p, 0xf415c / 2, 0x000f);
	put16(p, 0xf415e / 2, 0x4cf2);
	for (uint32_t i = 0x1ae290 / 2; i < 0x1ae8d0 / 2; i++) {
		put16(p, i, 0x0000);
	}
	for (uint32_t i = 0x1f8ef0 / 2; i < 0x1fa1f0 / 2; i += 2) {
		put16(p, i, (uint16_t) (get16(p, i) - 0x7000));
		put16(p, i + 1, (uint16_t) (get16(p, i + 1) - 0x0010));
	}
	for (uint32_t i = 0xac500 / 2; i < 0xac520 / 2; i++) {
		put16(p, i, 0xffff);
	}
	put16(p, 0x991d0 / 2, 0xdd03);
	put16(p, 0x99306 / 2, 0xdd03);
	put16(p, 0x99354 / 2, 0xdd03);
	put16(p, 0x9943e / 2, 0xdd03);
}

static bool board2Fix(uint8_t* s, uint32_t size) {
	uint8_t* buf = copyOf(s, size);
	if (!buf) {
		return false;
	}
	for (uint32_t i = 0; i < size; i++) {
		uint32_t ofst = BITSWAP(i & 0x1ffff, 24, 23, 22, 21, 20, 19, 18, 17, 3, 0, 1, 4, 2, 13, 14, 16, 15, 5, 6, 11, 10, 9, 8, 7, 12);
		ofst += (i >> 17) << 17;
		s[i] = ofst < size ? buf[ofst] : 0xff;
	}
	memcpy(buf, s, size);
	memcpy(&s[0x08000], &buf[0x10000], 0x8000);
	memcpy(&s[0x10000], &buf[0x08000], 0x8000);
	memcpy(&s[0x28000], &buf[0x30000], 0x8000);
	memcpy(&s[0x30000], &buf[0x28000], 0x8000);
	free(buf);
	return true;
}

static uint32_t board4Z80(uint32_t i) {
	return i ^ (BITSWAP(i & 3, 8, 4, 3, 1, 2, 0, 7, 6, 5) << 8);
}

static bool board4Sound(uint8_t* m) {
	uint8_t* rom = m + 0x10000;
	uint8_t* buf = copyOf(rom, 0x20000);
	if (!buf) {
		return false;
	}
	for (uint32_t i = 0; i < 0x20000; i++) {
		uint32_t j;
		if (i & 0x10000) {
			j = (i & 0x800) ? board4Z80(i) ^ 0x10000 : board4Z80(i ^ 1);
		} else {
			j = (i & 0x800) ? board4Z80(i ^ 1) ^ 0x10000 : board4Z80(i);
		}
		rom[j] = buf[i];
	}
	free(buf);
	memcpy(m, rom, 0x10000);
	return true;
}

// ---- BOOT_05 to BOOT_08: the bootlegs of the NEO-PVC board of cartridge 269

static bool board5Program(uint8_t* p, uint32_t size) {
	static const uint8_t sec[] = {0x06, 0x07, 0x01, 0x02, 0x03, 0x04, 0x05, 0x00};
	uint8_t* dst = malloc(size);
	if (!dst) {
		return false;
	}
	for (uint32_t i = 0; i < size / 0x100000; i++) {
		memcpy(&dst[i * 0x100000], &p[sec[i] * 0x100000], 0x100000);
	}
	for (uint32_t i = 0; i < size / 2; i++) {
		uint32_t const ofst = BITSWAP(i & 0xff, 8, 7, 6, 1, 0, 3, 2, 5, 4) + (i & 0xffff00);
		memcpy(&p[i * 2], &dst[ofst * 2], 2);
	}
	free(dst);
	return true;
}

static bool board5Sprites(uint8_t* c, uint32_t size) {
	static const uint8_t index[0x10] = {0, 1, 0, 1, 2, 3, 2, 3, 3, 4, 3, 4, 4, 5, 4, 5};
	static const uint8_t swaps[6][4] = {{3, 0, 1, 2}, {2, 3, 0, 1}, {1, 2, 3, 0}, {0, 1, 2, 3}, {3, 2, 1, 0}, {3, 0, 2, 1}};
	uint8_t* dst = copyOf(c, size);
	if (!dst) {
		return false;
	}
	for (uint32_t i = 0; i < size / 0x80; i++) {
		const uint8_t* b = swaps[index[(i & 0xf00) >> 8]];
		uint32_t const ofst = BITSWAP(i & 0xff, 8, 7, 6, 5, 4, b[3], b[2], b[1], b[0]) + (i & 0xfffff00);
		memcpy(&c[i * 0x80], &dst[ofst * 0x80], 0x80);
	}
	free(dst);
	return true;
}

static bool board6Program(uint8_t* p, uint32_t size) {
	static const uint8_t sec[] = {0x00, 0x03, 0x02, 0x05, 0x04, 0x01};
	uint8_t* dst = copyOf(p, size);
	if (!dst) {
		return false;
	}
	for (uint32_t i = 0; i < size / 2; i++) {
		uint32_t ofst = BITSWAP(i & 0xfffff, 24, 0x17, 0x16, 0x15, 0x14, 0x13, 0x00, 0x01, 0x02, 0x0f, 0x0e, 0x0d, 0x0c, 0x0b,
			0x0a, 0x09, 0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x10, 0x11, 0x12);
		ofst ^= 0x0f0007;
		ofst += i & 0xff00000;
		memcpy(&p[i * 2], &dst[ofst * 2], 2);
	}
	memcpy(dst, p, size);
	for (uint32_t i = 0; i < 6; i++) {
		memcpy(&p[i * 0x100000], &dst[sec[i] * 0x100000], 0x100000);
	}
	free(dst);
	return true;
}

static bool board7Program(uint8_t* p, uint32_t size) {
	static const uint8_t sec[] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x00};
	uint8_t* dst = copyOf(p, size);
	if (!dst) {
		return false;
	}
	for (uint32_t i = 0; i < 6; i++) {
		memcpy(&p[i * 0x100000], &dst[sec[i] * 0x100000], 0x100000);
	}
	free(dst);
	return true;
}

static bool board8Program(uint8_t* p, uint32_t size) {
	static const uint8_t sec[] = {0x06, 0x07, 0x01, 0x02, 0x03, 0x04, 0x05, 0x00};
	uint8_t* dst = copyOf(p, size);
	if (!dst) {
		return false;
	}
	for (uint32_t i = 0; i < size / 2; i++) {
		uint32_t ofst = BITSWAP(i & 0x7fff, 16, 0x0f, 0x00, 0x08, 0x09, 0x0b, 0x0a, 0x0c, 0x0d, 0x04, 0x03, 0x01, 0x07, 0x06, 0x02,
			0x05, 0x0e);
		ofst += i & 0x078000;
		ofst += (uint32_t) sec[(i & 0xf80000) >> 19] << 19;
		memcpy(&p[i * 2], &dst[ofst * 2], 2);
	}
	free(dst);
	return true;
}

// ---- BOOT_09 to BOOT_11: the bootlegs of cartridge 265's board

static bool board9Graphics(uint8_t* src, uint32_t size) {
	static const uint8_t t[8][6] = {
		{0, 8, 7, 6, 2, 1}, {1, 0, 8, 7, 6, 2}, {2, 1, 0, 8, 7, 6}, {6, 2, 1, 0, 8, 7},
		{7, 6, 2, 1, 0, 8}, {0, 1, 2, 6, 7, 8}, {2, 1, 0, 6, 7, 8}, {8, 0, 7, 6, 2, 1},
	};
	uint8_t* dst = malloc(0x10000);
	if (!dst) {
		return false;
	}
	for (uint32_t i = 0; i + 0x10000 <= size; i += 0x10000) {
		memcpy(dst, src + i, 0x10000);
		for (uint32_t j = 0; j < 0x200; j++) {
			const uint8_t* n = t[(j & 0x38) >> 3];
			uint32_t const ofst = BITSWAP(j, 16, 15, 14, 13, 12, 11, 10, 9, n[0], n[1], n[2], 5, 4, 3, n[3], n[4], n[5]);
			memcpy(src + i + ofst * 128, &dst[j * 128], 128);
		}
	}
	free(dst);
	return true;
}

static void board10Program(uint8_t* p) {
	uint8_t dst[0x80];
	memmove(p, p + 0x300000, 0x500000);
	for (uint32_t i = 0; i < 0x800000; i += 0x80) {
		for (uint32_t j = 0; j < 0x80 / 2; j++) {
			uint32_t const ofst = BITSWAP(j, 8, 6, 7, 2, 3, 4, 5, 0, 1);
			memcpy(dst + j * 2, p + i + ofst * 2, 2);
		}
		memcpy(p + i, dst, 0x80);
	}
}

static bool board11Program(uint8_t* p) {
	uint8_t* dst = calloc(1, 0x600000);  // its last megabyte stays 0
	if (!dst) {
		return false;
	}
	memcpy(&dst[0x000000], &p[0x1c0000], 0x040000);
	memcpy(&dst[0x040000], &p[0x140000], 0x080000);
	memcpy(&dst[0x0c0000], &p[0x100000], 0x040000);
	memcpy(&dst[0x100000], &p[0x200000], 0x400000);
	memcpy(p, dst, 0x600000);
	free(dst);
	return true;
}

// ---- BOOT_12 to BOOT_14: the bootlegs of cartridge 271's board

static bool board13Program(uint8_t* p) {
	uint8_t* tmp = malloc(0x100000);
	if (!tmp) {
		return false;
	}
	for (uint32_t i = 0; i < 0x700000 / 2; i += 0x100000 / 2) {
		memcpy(tmp, p + 2 * i, 0x100000);
		for (uint32_t j = 0; j < 0x100000 / 2; j++) {
			put16(p, i + j, get16(tmp, BITSWAP(j, 24, 23, 22, 21, 20, 19, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18)));
		}
	}
	free(tmp);
	put16(p, 0xf38ac / 2, 0x4e75);  // the board's chip's patch
	return true;
}

static void board14Program(uint8_t* p) {
	memmove(p + 0x100000, p, 0x600000);
	memmove(p, p + 0x700000, 0x100000);
	uint8_t* rom = p + 0xfe000;
	const uint8_t* buf = p + 0xd0610;
	for (uint32_t i = 0; i < 0x2000 / 2; i++) {
		uint32_t const ofst = (i & 0xff00) + BITSWAP(i & 0xff, 8, 7, 6, 0, 4, 3, 2, 1, 5);
		memcpy(&rom[i * 2], &buf[ofst * 2], 2);
	}
}

// ---- BOOT_15 to BOOT_27: the rest

static bool board16Program(uint8_t* p) {
	uint8_t* tmp = malloc(0x500000);
	if (!tmp) {
		return false;
	}
	for (uint32_t i = 0; i < 0x500000 / 2; i++) {
		put16(tmp, i, get16(p, i ^ 0x7ffef));
	}
	memcpy(p, tmp, 0x500000);
	free(tmp);
	return true;
}

static bool board17Program(uint8_t* p) {
	uint8_t* buf = malloc(0x100000);
	if (!buf) {
		return false;
	}
	memcpy(&buf[0x000000], &p[0x060000], 0x20000);
	memcpy(&buf[0x020000], &p[0x100000], 0x20000);
	memcpy(&buf[0x040000], &p[0x0e0000], 0x20000);
	memcpy(&buf[0x060000], &p[0x180000], 0x20000);
	memcpy(&buf[0x080000], &p[0x020000], 0x20000);
	memcpy(&buf[0x0a0000], &p[0x140000], 0x20000);
	memcpy(&buf[0x0c0000], &p[0x0c0000], 0x20000);
	memcpy(&buf[0x0e0000], &p[0x1a0000], 0x20000);
	memcpy(&buf[0x0002e0], &p[0x0402e0], 0x6a);   // banked code copied where the program runs it
	memcpy(&buf[0x0f92bc], &p[0x0492bc], 0xb9e);
	memcpy(p, buf, 0x100000);
	free(buf);
	for (uint32_t i = 0xf92bc / 2; i < 0xf9e58 / 2; i++) {
		if ((get16(p, i) == 0x4eb9 || get16(p, i) == 0x4ef9) && get16(p, i + 1) == 0x0000) {
			put16(p, i + 1, 0x000f);  // the moved code's JSRs and JMPs
		}
	}
	put16(p, 0x00342 / 2, 0x000f);
	memmove(&p[0x100000], &p[0x200000], 0x600000);
	return true;
}

static void board18Program(uint8_t* p) {
	uint8_t dst[0x80];
	for (uint32_t i = 0; i < 0x800000; i += 0x80) {
		for (uint32_t j = 0; j < 0x80; j += 2) {
			uint32_t const ofst = BITSWAP(j, 8, 0, 3, 4, 5, 6, 1, 2, 7);
			memcpy(&dst[j], p + i + ofst, 2);
		}
		memcpy(p + i, dst, 0x80);
	}
	memcpy(p, p + 0x600000, 0x100000);
}

static void nibbleSwap(uint8_t* p, uint32_t size) {
	for (uint32_t i = 0; i < size; i++) {
		p[i] = (uint8_t) BITSWAP(p[i], 8, 4, 5, 6, 7, 0, 1, 2, 3);
	}
}

static bool board19Program(uint8_t* p) {
	static const uint32_t sec[] = {0x300000, 0x200000, 0x100000, 0x000000};
	uint8_t* src = p + 0x100000;
	uint8_t* dst = copyOf(src, 0x400000);
	if (!dst) {
		return false;
	}
	for (int i = 0; i < 4; i++) {
		memcpy(src + i * 0x100000, &dst[sec[i]], 0x100000);
	}
	free(dst);
	return true;
}

static void samplesBits(uint8_t* v, uint32_t size) {
	for (uint32_t i = 0; i < size; i++) {
		v[i] = (uint8_t) BITSWAP(v[i], 8, 0, 1, 5, 4, 3, 2, 6, 7);
	}
}

// The first 6 MB from 128 KB blocks, as boards 20 and 25 have them (the last megabyte 0).
static bool blocks6(uint8_t* p, uint8_t** out) {
	static const uint8_t sec[] = {0x3, 0x8, 0x7, 0xc, 0x1, 0xa, 0x6, 0xd};
	uint8_t* dst = calloc(1, 0x600000);
	if (!dst) {
		return false;
	}
	for (int i = 0; i < 8; i++) {
		memcpy(&dst[i * 0x20000], p + sec[i] * 0x20000, 0x20000);
	}
	*out = dst;
	return true;
}

static bool board20Program(uint8_t* p) {
	uint8_t* dst;
	if (!blocks6(p, &dst)) {
		return false;
	}
	memcpy(&dst[0x0bbb00], p + 0x045b00, 0x001710);
	memcpy(&dst[0x02fff0], p + 0x1a92be, 0x000010);
	memcpy(&dst[0x100000], p + 0x200000, 0x400000);
	memcpy(p, dst, 0x600000);
	free(dst);
	for (uint32_t i = 0xbbb00 / 2; i < 0xbe000 / 2; i++) {
		uint16_t const w = get16(p, i);
		if (((w & 0xffbf) == 0x4eb9 || (w & 0xffbf) == 0x43b9) && get16(p, i + 1) == 0x0000) {
			put16(p, i + 1, 0x000b);
			put16(p, i + 2, (uint16_t) (get16(p, i + 2) + 0x6000));
		}
	}
	// The board's chip's patches.
	put16(p, 0x2d15c / 2, 0x000b);
	put16(p, 0x2d15e / 2, 0xbb00);
	put16(p, 0x2d1e4 / 2, 0x6002);
	put16(p, 0x2ea7e / 2, 0x6002);
	put16(p, 0xbbcd0 / 2, 0x6002);
	put16(p, 0xbbdf2 / 2, 0x6002);
	put16(p, 0xbbe42 / 2, 0x6002);
	return true;
}

static bool board21Program(uint8_t* p, uint32_t size) {
	uint8_t* buf = copyOf(p, size);
	if (!buf) {
		return false;
	}
	for (uint32_t i = 0; i < size / 2; i++) {
		uint32_t ofst = BITSWAP(i & 0xff, 8, 7, 6, 5, 4, 3, 0, 1, 2);
		ofst += i & 0xfffff00;
		ofst ^= 0x060005;
		memcpy(&p[i * 2], &buf[ofst * 2], 2);
	}
	memcpy(buf, p, size);
	memcpy(&p[0x000000], &buf[0x700000], 0x100000);
	memcpy(&p[0x100000], &buf[0x000000], 0x700000);
	free(buf);
	return true;
}

static void board24Samples(uint8_t* v, uint32_t size) {
	for (uint32_t i = 1; i < size; i += 2) {
		v[i] = (uint8_t) BITSWAP(v[i], 8, 3, 2, 4, 1, 5, 0, 6, 7);
	}
}

static bool board24Sprites(uint8_t* c, uint32_t size) {
	uint8_t* buf = copyOf(c, size);
	if (!buf) {
		return false;
	}
	for (uint32_t i = 1; i < 128; i += 4) {
		memcpy(&c[i * 0x80000], &buf[(i + 1) * 0x80000], 0x80000);
		memcpy(&c[(i + 1) * 0x80000], &buf[i * 0x80000], 0x80000);
	}
	free(buf);
	return true;
}

static bool board25Program(uint8_t* p) {
	uint8_t* dst;
	if (!blocks6(p, &dst)) {
		return false;
	}
	memcpy(&dst[0x0007a6], p + 0x0407a6, 0x000006);
	memcpy(&dst[0x0007c6], p + 0x0407c6, 0x000006);
	memcpy(&dst[0x0007e6], p + 0x0407e6, 0x000006);
	memcpy(&dst[0x090000], p + 0x040000, 0x004000);
	memcpy(&dst[0x100000], p + 0x200000, 0x400000);
	memcpy(p, dst, 0x600000);
	free(dst);
	for (uint32_t i = 0x90000 / 2; i < 0x94000 / 2; i++) {
		uint16_t const w = get16(p, i);
		if (((w & 0xffbf) == 0x4eb9 || w == 0x43f9) && !get16(p, i + 1)) {
			put16(p, i + 1, 0x0009);
		}
		if (w == 0x4eb8) {
			put16(p, i, 0x6100);
		}
	}
	static const uint32_t patches[][2] = {
		{0x007a8, 0x0009}, {0x007c8, 0x0009}, {0x007e8, 0x0009}, {0x93408, 0xf168}, {0x9340c, 0xfb7a}, {0x924ac, 0x0009},
		{0x9251c, 0x0009}, {0x93966, 0xffda}, {0x93974, 0xffcc}, {0x93982, 0xffbe}, {0x93990, 0xffb0}, {0x9399e, 0xffa2},
		{0x939ac, 0xff94}, {0x939ba, 0xff86}, {0x939c8, 0xff78}, {0x939d4, 0xfa5c}, {0x939e0, 0xfa50}, {0x939ec, 0xfa44},
		{0x939f8, 0xfa38}, {0x93a04, 0xfa2c}, {0x93a10, 0xfa20}, {0x93a1c, 0xfa14}, {0x93a28, 0xfa08}, {0x93a34, 0xf9fc},
		{0x93a40, 0xf9f0}, {0x93a4c, 0xfd14}, {0x93a58, 0xfd08}, {0x93a66, 0xf9ca}, {0x93a72, 0xf9be},
	};
	for (size_t k = 0; k < sizeof(patches) / sizeof(patches[0]); k++) {
		put16(p, patches[k][0] / 2, (uint16_t) patches[k][1]);
	}
	return true;
}

static bool board26Program(uint8_t* p) {
	uint8_t* dst = malloc(0x900000);
	if (!dst) {
		return false;
	}
	memcpy(&dst[0x000000], p + 0x700000, 0x100000);
	memcpy(&dst[0x100000], p + 0x000000, 0x800000);
	for (uint32_t i = 0; i < 0x900000; i++) {
		uint32_t const j = BITSWAP(i, 24, 23, 22, 21, 20, 19, 18, 17, 16, 15, 14, 13, 12, 11, 2, 9, 8, 7, 1, 5, 4, 3, 10, 6, 0);
		p[j] = dst[i];
	}
	free(dst);
	put16(p, 0x0124 / 2, 0x000d);  // the board's chip's: the XOR for RAM moves, the soft DIPs, the USA region
	put16(p, 0x0126 / 2, 0xf7a8);
	put16(p, 0x8bf4 / 2, 0x4ef9);  // and the call of the code that changes the fix layer's tiles
	put16(p, 0x8bf6 / 2, 0x000d);
	put16(p, 0x8bf8 / 2, 0xf980);
	return true;
}

// ---- The boards

struct Regions {
	uint8_t *p, *s, *m, *mcrypt, *v, *c;
	uint32_t pSize, sSize, mSize, vSize, cSize;
};

static bool need(struct NeoGame* g, int region, uint32_t size, char* problem, size_t n) {
	if (g->region[region].data && g->region[region].size >= size) {
		return true;
	}
	snprintf(problem, n, "the board needs a %s region of %u KB or more, and the set's has %u KB", neoRegionNames[region], size / 1024,
		g->region[region].data ? g->region[region].size / 1024 : 0);
	return false;
}

bool neoBootlegPrepare(struct NeoGame* g, unsigned board, char* problem, size_t n) {
	struct Regions r = {
		g->region[NEO_R_P].data, g->region[NEO_R_S].data, g->region[NEO_R_M].data, g->region[NEO_R_MCRYPT].data,
		g->region[NEO_R_V1].data, g->region[NEO_R_C].data,
		g->region[NEO_R_P].size, g->region[NEO_R_S].size, g->region[NEO_R_M].size, g->region[NEO_R_V1].size, g->region[NEO_R_C].size,
	};
#define NEED(region, size) \
	if (!need(g, region, size, problem, n)) { \
		return false; \
	}
#define DO(x) \
	if (!(x)) { \
		return false; \
	}
	switch (board) {
	case 1:
	case 2:
	case 3:
		NEED(NEO_R_C, 0x4000000) NEED(NEO_R_M, 0x30000) NEED(NEO_R_P, 0x200000)
		if (board == 1) {
			NEED(NEO_R_S, 0x20000)
			DO(board1Quarters(r.s))
		} else if (board == 2) {
			NEED(NEO_R_S, 0x38000)
			DO(board2Fix(r.s, r.sSize))
		}
		DO(board1Sound(r.m))
		board1Sprites(r.c);
		board1Patch(r.p);
		return true;
	case 4:
		NEED(NEO_R_C, 0x4000000) NEED(NEO_R_M, 0x30000) NEED(NEO_R_S, 1)
		DO(need(g, NEO_R_P, 0x500000, problem, n) && neoBlocksProgram(r.p, r.pSize, 0))
		neoCmcFix(r.c, r.cSize, r.s, r.sSize);
		DO(board4Sound(r.m))
		board1Sprites(r.c);
		return true;
	case 5:
		NEED(NEO_R_P, 0x800000)
		DO(r.pSize <= 0x800000 && board5Program(r.p, r.pSize))
		DO(board5Sprites(r.c, r.cSize))
		return true;
	case 6:
	case 7:
		NEED(NEO_R_P, 0x600000)
		DO(board == 6 ? board6Program(r.p, r.pSize) : board7Program(r.p, r.pSize))
		DO(board5Sprites(r.c, r.cSize))
		if (board == 6) {
			NEED(NEO_R_S, 1)
			DO(sxDecrypt(r.s, r.sSize, 1))
		}
		put16(r.p, 0x0f8016 / 2, 0x33c1);  // the board's chip's patch
		return true;
	case 8:
		NEED(NEO_R_P, 0x800000) NEED(NEO_R_S, 1)
		DO(r.pSize <= 0x800000 && board8Program(r.p, r.pSize))
		DO(sxDecrypt(r.s, r.sSize, 2))
		DO(board5Sprites(r.c, r.cSize))
		put16(r.p, 0x9e90 / 2, 0x000f);  // the board's chip's patches
		put16(r.p, 0x9e92 / 2, 0xc9c0);
		put16(r.p, 0xa10c / 2, 0x4eb9);
		put16(r.p, 0xa10e / 2, 0x000e);
		put16(r.p, 0xa110 / 2, 0x9750);
		return true;
	case 9:
	case 10:
	case 11:
		NEED(NEO_R_MCRYPT, 0x80000) NEED(NEO_R_M, 0x90000) NEED(NEO_R_S, 0x20000) NEED(NEO_R_V1, 0x1000000)
		if (board == 9) {
			DO(need(g, NEO_R_P, 0x500000, problem, n) && neoBlocksProgram(r.p, r.pSize, 0))
		} else if (board == 10) {
			NEED(NEO_R_P, 0x800000)
			board10Program(r.p);
		} else {
			NEED(NEO_R_P, 0x600000)
			DO(board11Program(r.p))
		}
		DO(neoPcm2Scramble(r.v, r.vSize, 0))
		DO(neoCmc50Sound(r.mcrypt, r.m))
		if (board == 9) {
			NEED(NEO_R_C, 0x4000000)
			DO(board9Graphics(r.c, 0x4000000))
			DO(board9Graphics(r.s, 0x20000))
		} else {
			DO(sxDecrypt(r.s, r.sSize, board == 10 ? 2 : 1))
			DO(neoCmcSprites(r.c, r.cSize, true, 0xec))
		}
		return true;
	case 12:
	case 13:
	case 14:
		NEED(NEO_R_V1, 0x1000000) NEED(NEO_R_S, 1) NEED(NEO_R_C, 4)
		DO(neoCmcSprites(r.c, r.cSize, true, 0x9d))
		DO(neoPcm2Scramble(r.v, r.vSize, 5))
		if (board == 13) {
			NEED(NEO_R_P, 0x700000)
			DO(board13Program(r.p))
		} else if (board == 14) {
			NEED(NEO_R_P, 0x800000)
			board14Program(r.p);
		}
		DO(sxDecrypt(r.s, r.sSize, board == 14 ? 2 : 1))
		return true;
	case 15:
		NEED(NEO_R_S, 1) NEED(NEO_R_C, 4)
		DO(sxDecrypt(r.s, r.sSize, 2))
		DO(cxSwap(r.c, r.cSize))
		return true;
	case 16:
		NEED(NEO_R_P, 0x500000) NEED(NEO_R_S, 1) NEED(NEO_R_C, 4)
		DO(board16Program(r.p))
		DO(sxDecrypt(r.s, r.sSize, 1))
		DO(cxSwap(r.c, r.cSize))
		return true;
	case 17:
		NEED(NEO_R_P, 0x800000) NEED(NEO_R_S, 1)
		DO(board17Program(r.p))
		DO(sxDecrypt(r.s, r.sSize, 1))
		return true;
	case 18:
		NEED(NEO_R_P, 0x800000) NEED(NEO_R_S, 0x20000) NEED(NEO_R_M, 0x30000)
		board18Program(r.p);
		nibbleSwap(r.s, 0x20000);
		nibbleSwap(r.m, 0x30000);
		return true;
	case 19:
		NEED(NEO_R_P, 0x500000)
		DO(board19Program(r.p))
		return true;
	case 20:
		NEED(NEO_R_P, 0x600000) NEED(NEO_R_V1, 0xa00000) NEED(NEO_R_S, 1) NEED(NEO_R_C, 4)
		DO(board20Program(r.p))
		samplesBits(r.v, 0xa00000);
		DO(sxDecrypt(r.s, r.sSize, 1))
		DO(cxSwap(r.c, r.cSize))
		return true;
	case 21:
		NEED(NEO_R_P, 0x800000) NEED(NEO_R_V1, 1) NEED(NEO_R_S, 1) NEED(NEO_R_C, 4)
		DO(board21Program(r.p, r.pSize))
		samplesBits(r.v, r.vSize);
		DO(sxDecrypt(r.s, r.sSize, 1))
		DO(cxSwap(r.c, r.cSize))
		return true;
	case 22:
		NEED(NEO_R_S, 1) NEED(NEO_R_C, 4)
		DO(sxDecrypt(r.s, r.sSize, 2))
		DO(neoCmcSprites(r.c, r.cSize, false, 0xad))
		return true;
	case 23:
		NEED(NEO_R_MCRYPT, 0x80000) NEED(NEO_R_M, 0x90000) NEED(NEO_R_V1, 0x1000000) NEED(NEO_R_S, 1) NEED(NEO_R_C, 4)
		DO(neoCmc50Sound(r.mcrypt, r.m))
		DO(neoCmcSprites(r.c, r.cSize, true, 0x19))
		DO(neoPcm2Scramble(r.v, r.vSize, 2))
		DO(sxDecrypt(r.s, r.sSize, 1))
		return true;
	case 24:
		NEED(NEO_R_V1, 1) NEED(NEO_R_S, 1) NEED(NEO_R_C, 0x4000000)
		board24Samples(r.v, r.vSize);
		DO(sxDecrypt(r.s, r.sSize, 2))
		DO(board24Sprites(r.c, r.cSize))
		return true;
	case 25:
		NEED(NEO_R_P, 0x600000) NEED(NEO_R_S, 1) NEED(NEO_R_C, 4)
		DO(board25Program(r.p))
		DO(sxDecrypt(r.s, r.sSize, 1))
		DO(cxSwap(r.c, r.cSize))
		return true;
	case 26:
		NEED(NEO_R_P, 0x900000) NEED(NEO_R_S, 0x20000)
		DO(board26Program(r.p))
		return true;
	case 27:
		NEED(NEO_R_P, 0x40000)
		return true;  // (its chip is in neoBootlegFold and src/cartio.c)
	default:
		snprintf(problem, n, "the bootleg board %u isn't one arqNEO knows", board);
		return false;
	}
#undef NEED
#undef DO
}

void neoBootlegFold(struct NeoGame* g) {
	uint8_t* const p = g->region[NEO_R_P].data;
	if (g->cart == NEO_CART_BOOT_25 && g->region[NEO_R_P].size >= 0x100000) {
		// Board 25: the board's jumper over 0x0ffffe, the title's language: English (MAME's default).
		put16(p, 0x0ffffe / 2, 0xff01);
	} else if (g->cart == NEO_CART_BOOT_27 && g->region[NEO_R_P].size >= 0x40000) {
		// Board 27: the board's chip answers reads of 0x200-0x1fff with the program's words' nibbles swapped in
		// each byte (but at 0xd5e). A .neo file may have them swapped already: then it has more of the
		// 68000's rts there than of what one is with its nibbles swapped.
		int plain = 0, swapped = 0;
		for (uint32_t a = 0x200; a < 0x2000; a += 2) {
			plain += get16(p, a / 2) == 0x4e75;
			swapped += get16(p, a / 2) == 0xe457;
		}
		// And the patches others put in place of its chip (src/cartio.c has it): the call taken out, put back.
		if (get16(p, 0x2a6f8 / 2) == 0x4e71 && get16(p, 0x2a6fa / 2) == 0x4e71 && get16(p, 0x2a6fc / 2) == 0x4e71) {
			put16(p, 0x2a6f8 / 2, 0x4eb9);
			put16(p, 0x2a6fa / 2, 0x0000);
			put16(p, 0x2a6fc / 2, 0x2a3e);
		}
		if (plain > swapped) {
			return;
		}
		for (uint32_t a = 0x200; a < 0x2000; a += 2) {
			if (a != 0xd5e) {
				uint16_t const w = get16(p, a / 2);
				put16(p, a / 2, (uint16_t) BITSWAP(w, 16, 11, 10, 9, 8, 15, 14, 13, 12, 3, 2, 1, 0, 7, 6, 5, 4));
			}
		}
	}
}
