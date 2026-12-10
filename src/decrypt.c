/* Copyright (c) S. Smith, David Haywood, Fabio Priuli, Razoola, Mr.K and the other MAME contributors
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Ported from MAME 0.289's src/devices/bus/neogeo/prot_*.cpp: the CMC, PCM2, SMA and PVC chips' files and
 * those of the 2002 boards and the overlay board; and its src/mame/snk/neopcb.cpp, the JAMMA PCBs' extra
 * scrambling (BSD-3-Clause); see LICENSES/BSD-3-Clause-MAME.txt. */

// What the later cartridges' chips do to their ROMs, undone once at load. The algorithms and their
// constants are MAME's; what differs is that each board's constants are data here, picked by src/carts.c.
//
// The program region (NEO_R_P) holds 16-bit words in the host's byte order, which must be little-endian
// (as MAME's is on such a host, where its BYTE_XOR_LE is no change); the other regions are bytes.

#include "decrypt.h"

#include <stdlib.h>
#include <string.h>

_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the program region's words are laid out for a little-endian host");

#include "cmc-tables.inc"

// MAME's bitswap: bit i of the result (counting from the top, `bits` long) is bit order[i] of value.
static uint32_t bitswap(uint32_t value, int bits, const uint8_t* order) {
	uint32_t out = 0;
	for (int i = 0; i < bits; i++) {
		out |= ((value >> order[i]) & 1u) << (bits - 1 - i);
	}
	return out;
}

#define BITSWAP(value, bits, ...) bitswap((value), (bits), (const uint8_t[]) { __VA_ARGS__ })

// The same as bitswap for values of up to 24 bits, by tables: each byte's bits looked up where they go,
// for the loops that swap millions of values.
struct BitSwap {
	uint32_t byte[3][256];
};

static void bitSwapMake(struct BitSwap* s, int bits, const uint8_t* order) {
	for (int b = 0; b < 3; b++) {
		for (uint32_t v = 0; v < 256; v++) {
			s->byte[b][v] = bitswap(v << (8 * b), bits, order);
		}
	}
}

static inline uint32_t bitSwapped(const struct BitSwap* s, uint32_t v) {
	return s->byte[0][v & 0xff] | s->byte[1][(v >> 8) & 0xff] | s->byte[2][(v >> 16) & 0xff];
}

static uint16_t get16(const uint8_t* p, uint32_t word) {
	uint16_t v;
	memcpy(&v, p + 2 * (size_t) word, 2);
	return v;
}

static void put16(uint8_t* p, uint32_t word, uint16_t v) {
	memcpy(p + 2 * (size_t) word, &v, 2);
}

// ---- NEO-CMC42 and NEO-CMC50: sprites, fix layer, the Z80's program

struct CmcTables {
	const uint8_t *type0_t03, *type0_t12, *type1_t03, *type1_t12;
	const uint8_t *address_8_15_xor1, *address_8_15_xor2, *address_16_23_xor1, *address_16_23_xor2, *address_0_7_xor;
};

static const struct CmcTables cmc42 = {
	cmc42_type0_t03, cmc42_type0_t12, cmc42_type1_t03, cmc42_type1_t12,
	cmc42_address_8_15_xor1, cmc42_address_8_15_xor2, cmc42_address_16_23_xor1, cmc42_address_16_23_xor2, cmc42_address_0_7_xor,
};

static const struct CmcTables cmc50 = {
	cmc50_type0_t03, cmc50_type0_t12, cmc50_type1_t03, cmc50_type1_t12,
	cmc50_address_8_15_xor1, cmc50_address_8_15_xor2, cmc50_address_16_23_xor1, cmc50_address_16_23_xor2, cmc50_address_0_7_xor,
};

// A pair of a longword's bytes (0 and 3, or 1 and 2), each xored with a value from the tables by the
// longword's address, and swapped when invert is set.
static void cmcPair(uint8_t* r0, uint8_t* r1, uint8_t c0, uint8_t c1, const uint8_t* table0hi, const uint8_t* table0lo,
	const uint8_t* table1, uint32_t base, unsigned invert, const struct CmcTables* t) {
	uint8_t const tmp = table1[(base & 0xff) ^ t->address_0_7_xor[(base >> 8) & 0xff]];
	uint8_t const xor0 = (uint8_t) ((table0hi[(base >> 8) & 0xff] & 0xfe) | (tmp & 0x01));
	uint8_t const xor1 = (uint8_t) ((tmp & 0xfe) | (table0lo[(base >> 8) & 0xff] & 0x01));
	if (invert) {
		*r0 = c1 ^ xor0;
		*r1 = c0 ^ xor1;
	} else {
		*r0 = c0 ^ xor0;
		*r1 = c1 ^ xor1;
	}
}

// Where a decrypted longword comes from in the encrypted ROM: five steps, each xoring 8 bits of its
// address by a value the other bits pick.
static inline uint32_t cmcAddress(uint32_t rpos, uint32_t size, unsigned key, const struct CmcTables* t) {
	uint32_t baser = rpos ^ key;
	baser ^= (uint32_t) t->address_8_15_xor1[(baser >> 16) & 0xff] << 8;
	baser ^= (uint32_t) t->address_8_15_xor2[baser & 0xff] << 8;
	baser ^= (uint32_t) t->address_16_23_xor1[baser & 0xff] << 16;
	baser ^= (uint32_t) t->address_16_23_xor2[(baser >> 8) & 0xff] << 16;
	baser ^= t->address_0_7_xor[(baser >> 8) & 0xff];
	// Boards of 48 MB and 96 MB: a power of two of ROM and 16 MB more, each part on its own.
	if (size == 0x3000000) {
		return rpos < 0x2000000 / 4 ? baser & (0x2000000 / 4 - 1) : 0x2000000 / 4 + (baser & (0x1000000 / 4 - 1));
	}
	if (size == 0x6000000) {
		return rpos < 0x4000000 / 4 ? baser & (0x4000000 / 4 - 1) : 0x4000000 / 4 + (baser & (0x1000000 / 4 - 1));
	}
	return baser & (size / 4 - 1);
}

bool neoCmcSprites(uint8_t* rom, uint32_t size, bool isCmc50, unsigned key) {
	const struct CmcTables* t = isCmc50 ? &cmc50 : &cmc42;
	uint32_t const longs = size / 4;
	uint8_t* buf = malloc(size ? size : 1);
	if (!buf) {
		return false;
	}
	// The data: each byte xored by the longword's address in the encrypted ROM.
	for (uint32_t rpos = 0; rpos < longs; rpos++) {
		cmcPair(&buf[4 * rpos + 0], &buf[4 * rpos + 3], rom[4 * rpos + 0], rom[4 * rpos + 3], t->type0_t03, t->type0_t12,
			t->type1_t03, rpos, (rpos >> 8) & 1, t);
		cmcPair(&buf[4 * rpos + 1], &buf[4 * rpos + 2], rom[4 * rpos + 1], rom[4 * rpos + 2], t->type0_t12, t->type0_t03,
			t->type1_t12, rpos, ((rpos >> 16) ^ t->address_16_23_xor2[(rpos >> 8) & 0xff]) & 1, t);
	}
	// The address: each longword from where cmcAddress says, which is all over the ROM; fetched a
	// little ahead, so the reads' waits overlap.
	enum { AHEAD = 32 };
	for (uint32_t rpos = 0; rpos < longs; rpos++) {
		if (rpos + AHEAD < longs) {
			__builtin_prefetch(&buf[4 * (size_t) cmcAddress(rpos + AHEAD, size, key, t)]);
		}
		memcpy(&rom[4 * (size_t) rpos], &buf[4 * (size_t) cmcAddress(rpos, size, key, t)], 4);
	}
	free(buf);
	return true;
}

void neoCmcFix(const uint8_t* c, uint32_t cSize, uint8_t* s, uint32_t sSize) {
	const uint8_t* src = c + cSize - sSize;
	for (uint32_t i = 0; i < sSize; i++) {
		s[i] = src[(i & ~0x1fu) + ((i & 7) << 2) + ((~i & 8) >> 2) + ((i & 0x10) >> 4)];
	}
}

static uint32_t cmc50SoundAddress(uint32_t address, uint16_t key) {
	static const uint8_t p1[8][16] = {
		{15, 14, 10, 7, 1, 2, 3, 8, 0, 12, 11, 13, 6, 9, 5, 4},
		{7, 1, 8, 11, 15, 9, 2, 3, 5, 13, 4, 14, 10, 0, 6, 12},
		{8, 6, 14, 3, 10, 7, 15, 1, 4, 0, 2, 5, 13, 11, 12, 9},
		{2, 8, 15, 9, 3, 4, 11, 7, 13, 6, 0, 10, 1, 12, 14, 5},
		{1, 13, 6, 15, 14, 3, 8, 10, 9, 4, 7, 12, 5, 2, 0, 11},
		{11, 15, 3, 4, 7, 0, 9, 2, 6, 14, 12, 1, 8, 5, 10, 13},
		{10, 5, 13, 8, 6, 15, 1, 14, 11, 9, 3, 0, 12, 7, 4, 2},
		{9, 3, 7, 0, 2, 12, 4, 11, 14, 10, 5, 8, 15, 13, 1, 6},
	};
	uint32_t const block = (address >> 16) & 7;
	uint32_t aux = address & 0xffff;
	aux ^= BITSWAP(key, 16, 12, 0, 2, 4, 8, 15, 7, 13, 10, 1, 3, 6, 11, 9, 14, 5);
	uint8_t order[16];
	for (int i = 0; i < 16; i++) {
		order[i] = p1[block][15 - i];
	}
	aux = bitswap(aux, 16, order);
	aux ^= cmc50_m1_address_0_7_xor[(aux >> 8) & 0xff];
	aux ^= (uint32_t) cmc50_m1_address_8_15_xor[aux & 0xff] << 8;
	aux = BITSWAP(aux, 16, 7, 15, 14, 6, 5, 13, 12, 4, 11, 3, 10, 2, 9, 1, 8, 0);
	return block << 16 | aux;
}

bool neoCmc50Sound(uint8_t* crypt, uint8_t* m) {
	enum { SIZE = 0x80000 };
	uint8_t* buf = malloc(SIZE);
	if (!buf) {
		return false;
	}
	// The key is the 16-bit sum of the first 64 KB's bytes, as the chip computes it.
	uint16_t key = 0;
	for (uint32_t i = 0; i < 0x10000; i++) {
		key = (uint16_t) (key + crypt[i]);
	}
	for (uint32_t i = 0; i < SIZE; i++) {
		buf[i] = crypt[cmc50SoundAddress(i, key)];
	}
	memcpy(crypt, buf, SIZE);
	memcpy(m, crypt, 0x10000);
	memcpy(m + 0x10000, crypt, SIZE);
	free(buf);
	return true;
}

// ---- NEO-PCM2: the samples

bool neoPcm2Samples(uint8_t* v, uint32_t size, unsigned block) {
	uint8_t buf[16];
	if (block > sizeof(buf) || block < 4 || size % block) {
		return false;
	}
	unsigned const words = block / 2;
	for (uint32_t i = 0; i < size; i += block) {
		memcpy(buf, v + i, block);
		for (unsigned j = 0; j < words; j++) {
			memcpy(v + i + 2 * j, buf + 2 * (j ^ (block / 4)), 2);
		}
	}
	return true;
}

bool neoPcm2Scramble(uint8_t* v, uint32_t size, unsigned kind) {
	static const uint32_t addrs[7][2] = {
		{0x000000, 0xa5000}, {0xffce20, 0x01000}, {0xfe2cf6, 0x4e001}, {0xffac28, 0xc2000},
		{0xfeb2c0, 0x0a000}, {0xff14ea, 0xa7001}, {0xffb440, 0x02000},
	};
	static const uint8_t xordata[7][8] = {
		{0xf9, 0xe0, 0x5d, 0xf3, 0xea, 0x92, 0xbe, 0xef}, {0xc4, 0x83, 0xa8, 0x5f, 0x21, 0x27, 0x64, 0xaf},
		{0xc3, 0xfd, 0x81, 0xac, 0x6d, 0xe7, 0xbf, 0x9e}, {0xc3, 0xfd, 0x81, 0xac, 0x6d, 0xe7, 0xbf, 0x9e},
		{0xcb, 0x29, 0x7d, 0x43, 0xd2, 0x3a, 0xc2, 0xb4}, {0x4b, 0xa4, 0x63, 0x46, 0xf0, 0x91, 0xea, 0x62},
		{0x4b, 0xa4, 0x63, 0x46, 0xf0, 0x91, 0xea, 0x62},
	};
	enum { SIZE = 0x1000000 };
	if (kind > 6 || size < SIZE) {
		return false;
	}
	uint8_t* buf = malloc(SIZE);
	if (!buf) {
		return false;
	}
	memcpy(buf, v, SIZE);
	for (uint32_t i = 0; i < SIZE; i++) {
		// MAME's bitswap of the address with bits 0 and 16 exchanged, the rest in place.
		uint32_t j = (i & ~0x10001u) | (i >> 16 & 1) | (i & 1) << 16;
		j ^= addrs[kind][1];
		uint32_t const d = (i + addrs[kind][0]) & 0xffffff;
		v[j] = buf[d] ^ xordata[kind][j & 7];
	}
	free(buf);
	return true;
}

// ---- NEO-SMA: the program

// Each board's wiring: the data lines over the whole banked program, the address lines within each
// block of the banked part, and the fixed first 768 KB, taken from inside the banked part through its
// own address wiring. Half the boards move the fixed part before the banks are unscrambled.
struct SmaKind {
	uint8_t data[16];
	bool fixedFirst;
	uint32_t fixedFrom;
	uint8_t fixed[19];
	uint32_t bankedLength, block;
	uint8_t blockBits;
	uint8_t bank[15];
};

static const struct SmaKind smaKinds[6] = {
	{{13, 7, 3, 0, 9, 4, 5, 6, 1, 12, 8, 14, 10, 11, 2, 15}, false, 0x700000,
		{18, 11, 6, 14, 17, 16, 5, 8, 10, 12, 0, 4, 3, 2, 7, 9, 15, 13, 1}, 0x600000, 0x800, 10, {6, 2, 4, 9, 8, 3, 1, 7, 0, 5}},
	{{13, 12, 14, 10, 8, 2, 3, 1, 5, 9, 11, 4, 15, 0, 6, 7}, true, 0x710000,
		{18, 4, 5, 16, 14, 7, 9, 6, 13, 17, 15, 3, 1, 2, 12, 11, 8, 10, 0}, 0x800000, 0x8000, 14,
		{9, 4, 8, 3, 13, 6, 2, 7, 0, 12, 1, 11, 10, 5}},
	{{14, 5, 1, 11, 7, 4, 10, 15, 3, 12, 8, 13, 0, 2, 9, 6}, true, 0x7f8000,
		{18, 5, 16, 11, 2, 6, 7, 17, 3, 12, 8, 14, 4, 0, 9, 1, 10, 15, 13}, 0x800000, 0x8000, 14,
		{12, 8, 1, 7, 11, 3, 13, 10, 6, 9, 5, 4, 0, 2}},
	{{4, 11, 14, 3, 1, 13, 0, 7, 2, 8, 12, 15, 10, 9, 5, 6}, true, 0x5d0000,
		{18, 15, 2, 1, 13, 3, 0, 9, 6, 16, 4, 11, 5, 7, 12, 17, 14, 10, 8}, 0x800000, 0x10000, 15,
		{2, 11, 0, 14, 6, 4, 13, 8, 9, 3, 10, 7, 5, 12, 1}},
	{{2, 11, 12, 14, 9, 3, 1, 4, 13, 7, 6, 8, 10, 15, 0, 5}, true, 0x5d0000,
		{18, 1, 16, 14, 7, 17, 5, 8, 4, 15, 6, 3, 2, 0, 13, 10, 12, 9, 11}, 0x800000, 0x10000, 15,
		{12, 0, 11, 3, 4, 13, 6, 8, 14, 7, 5, 2, 10, 9, 1}},
	{{12, 8, 11, 3, 15, 14, 7, 0, 10, 13, 6, 5, 9, 2, 1, 4}, false, 0x73a000,
		{18, 8, 4, 15, 13, 3, 14, 16, 2, 6, 17, 7, 12, 10, 0, 5, 11, 1, 9}, 0x63a000, 0x800, 10, {4, 1, 3, 8, 6, 2, 7, 0, 9, 5}},
};

static void smaFixed(uint8_t* p, const struct SmaKind* k) {
	static struct BitSwap swap;
	bitSwapMake(&swap, 19, k->fixed);
	for (uint32_t i = 0; i < 0xc0000 / 2; i++) {
		put16(p, i, get16(p, k->fixedFrom / 2 + bitSwapped(&swap, i)));
	}
}

bool neoSmaProgram(uint8_t* p, uint32_t size, unsigned kind) {
	if (kind >= 6 || size < 0x900000) {
		return false;
	}
	const struct SmaKind* k = &smaKinds[kind];
	uint8_t* banked = p + 0x100000;
	static struct BitSwap swap;
	bitSwapMake(&swap, 16, k->data);
	for (uint32_t i = 0; i < 0x800000 / 2; i++) {
		put16(banked, i, (uint16_t) bitSwapped(&swap, get16(banked, i)));
	}
	if (k->fixedFirst) {
		smaFixed(p, k);
	}
	uint8_t* buffer = malloc(k->block);
	if (!buffer) {
		return false;
	}
	bitSwapMake(&swap, k->blockBits, k->bank);
	for (uint32_t i = 0; i < k->bankedLength / 2; i += k->block / 2) {
		memcpy(buffer, banked + 2 * i, k->block);
		for (uint32_t j = 0; j < k->block / 2; j++) {
			put16(banked, i + j, get16(buffer, bitSwapped(&swap, j)));
		}
	}
	free(buffer);
	if (!k->fixedFirst) {
		smaFixed(p, k);
	}
	return true;
}

// ---- The 2002 boards: the program's blocks

bool neoBlocksProgram(uint8_t* p, uint32_t size, unsigned kind) {
	static const uint32_t order[3][16] = {
		{0x100000, 0x280000, 0x300000, 0x180000, 0x000000, 0x380000, 0x200000, 0x080000},
		{0x000000, 0x080000, 0x700000, 0x680000, 0x500000, 0x180000, 0x200000, 0x480000, 0x300000, 0x780000, 0x600000,
			0x280000, 0x100000, 0x580000, 0x400000, 0x380000},
		{0x000000, 0x080000, 0x500000, 0x480000, 0x600000, 0x580000, 0x700000, 0x280000, 0x100000, 0x680000, 0x400000,
			0x780000, 0x200000, 0x380000, 0x300000, 0x180000},
	};
	if (kind > 2) {
		return false;
	}
	// The first board's kind moves the 4 MB after the first 1 MB; the others the whole 8 MB.
	uint32_t const start = kind == 0 ? 0x100000 : 0;
	uint32_t const length = kind == 0 ? 0x400000 : 0x800000;
	if (size < start + length) {
		return false;
	}
	uint8_t* src = p + start;
	uint8_t* copy = malloc(length);
	if (!copy) {
		return false;
	}
	memcpy(copy, src, length);
	for (uint32_t i = 0; i < length / 0x80000; i++) {
		memcpy(src + i * 0x80000, copy + order[kind][i], 0x80000);
	}
	free(copy);
	return true;
}

// ---- NEO-PVC: the program

// Each board's constants: the bytes' xors (first MB, the rest), the data lines of the banked part's
// words, the order of the first MB's 64 KB blocks, and of the banked part's 256-byte blocks. The two
// 9 MB boards also fold their last MB in first and assemble the result in another order.
struct PvcKind {
	uint8_t xor1[32], xor2[32];
	uint8_t data[16];
	uint8_t firstBlocks[8];
	uint32_t blockXor;
	uint8_t blocks[8];
	bool nineMegabytes;
};

static const struct PvcKind pvcKinds[5] = {
	{{0xc2, 0x4b, 0x74, 0xfd, 0x0b, 0x34, 0xeb, 0xd7, 0x10, 0x6d, 0xf9, 0xce, 0x5d, 0xd5, 0x61, 0x29, 0xf5, 0xbe, 0x0d, 0x82, 0x72,
		0x45, 0x0f, 0x24, 0xb3, 0x34, 0x1b, 0x99, 0xea, 0x09, 0xf3, 0x03},
		{0x36, 0x09, 0xb0, 0x64, 0x95, 0x0f, 0x90, 0x42, 0x6e, 0x0f, 0x30, 0xf6, 0xe5, 0x08, 0x30, 0x64, 0x08, 0x04, 0x00, 0x2f, 0x72,
			0x09, 0xa0, 0x13, 0xc9, 0x0b, 0xa0, 0x3e, 0xc2, 0x00, 0x40, 0x2b},
		{15, 14, 13, 12, 10, 11, 8, 9, 6, 7, 4, 5, 3, 2, 1, 0}, {7, 6, 5, 4, 1, 0, 3, 2}, 0x700, {5, 4, 7, 6, 1, 0, 3, 2}, false},
	{{0x3b, 0x6a, 0xf7, 0xb7, 0xe8, 0xa9, 0x20, 0x99, 0x9f, 0x39, 0x34, 0x0c, 0xc3, 0x9a, 0xa5, 0xc8, 0xb8, 0x18, 0xce, 0x56, 0x94,
		0x44, 0xe3, 0x7a, 0xf7, 0xdd, 0x42, 0xf0, 0x18, 0x60, 0x92, 0x9f},
		{0x69, 0x0b, 0x60, 0xd6, 0x4f, 0x01, 0x40, 0x1a, 0x9f, 0x0b, 0xf0, 0x75, 0x58, 0x0e, 0x60, 0xb4, 0x14, 0x04, 0x20, 0xe4, 0xb9,
			0x0d, 0x10, 0x89, 0xeb, 0x07, 0x30, 0x90, 0x50, 0x0e, 0x20, 0x26},
		{15, 14, 13, 12, 10, 11, 8, 9, 6, 7, 4, 5, 3, 2, 1, 0}, {7, 6, 5, 4, 2, 3, 0, 1}, 0xa00, {4, 5, 6, 7, 1, 0, 3, 2}, false},
	{{0x3b, 0x6a, 0xf7, 0xb7, 0xe8, 0xa9, 0x20, 0x99, 0x9f, 0x39, 0x34, 0x0c, 0xc3, 0x9a, 0xa5, 0xc8, 0xb8, 0x18, 0xce, 0x56, 0x94,
		0x44, 0xe3, 0x7a, 0xf7, 0xdd, 0x42, 0xf0, 0x18, 0x60, 0x92, 0x9f},
		{0x2f, 0x02, 0x60, 0xbb, 0x77, 0x01, 0x30, 0x08, 0xd8, 0x01, 0xa0, 0xdf, 0x37, 0x0a, 0xf0, 0x65, 0x28, 0x03, 0xd0, 0x23, 0xd3,
			0x03, 0x70, 0x42, 0xbb, 0x06, 0xf0, 0x28, 0xba, 0x0f, 0xf0, 0x7a},
		{15, 14, 13, 12, 5, 4, 7, 6, 9, 8, 11, 10, 3, 2, 1, 0}, {7, 6, 5, 4, 0, 1, 2, 3}, 0x800, {4, 5, 6, 7, 1, 0, 3, 2}, true},
	{{0xc2, 0x4b, 0x74, 0xfd, 0x0b, 0x34, 0xeb, 0xd7, 0x10, 0x6d, 0xf9, 0xce, 0x5d, 0xd5, 0x61, 0x29, 0xf5, 0xbe, 0x0d, 0x82, 0x72,
		0x45, 0x0f, 0x24, 0xb3, 0x34, 0x1b, 0x99, 0xea, 0x09, 0xf3, 0x03},
		{0x2b, 0x09, 0xd0, 0x7f, 0x51, 0x0b, 0x10, 0x4c, 0x5b, 0x07, 0x70, 0x9d, 0x3e, 0x0b, 0xb0, 0xb6, 0x54, 0x09, 0xe0, 0xcc, 0x3d,
			0x0d, 0x80, 0x99, 0x87, 0x03, 0x90, 0x82, 0xfe, 0x04, 0x20, 0x18},
		{15, 14, 13, 12, 10, 11, 8, 9, 6, 7, 4, 5, 3, 2, 1, 0}, {7, 6, 5, 4, 1, 0, 3, 2}, 0x400, {6, 7, 4, 5, 0, 1, 2, 3}, true},
	// The 2003 JAMMA PCB's: no xor on its first MB (MAME's has no such pass).
	{{0},
		{0xb4, 0x0f, 0x40, 0x6c, 0x38, 0x07, 0xd0, 0x3f, 0x53, 0x08, 0x80, 0xaa, 0xbe, 0x07, 0xc0, 0xfa, 0xd0, 0x08, 0x10, 0xd2, 0xf1,
			0x03, 0x70, 0x7e, 0x87, 0x0b, 0x40, 0xf6, 0x2a, 0x0a, 0xe0, 0xf9},
		{15, 14, 13, 12, 4, 5, 6, 7, 8, 9, 10, 11, 3, 2, 1, 0}, {7, 6, 5, 4, 1, 0, 3, 2}, 0x300, {4, 5, 6, 7, 1, 0, 3, 2}, true},
};

bool neoPvcProgram(uint8_t* rom, uint32_t size, unsigned kind) {
	if (kind >= sizeof(pvcKinds) / sizeof(pvcKinds[0])) {
		return false;
	}
	const struct PvcKind* k = &pvcKinds[kind];
	uint32_t const romSize = k->nineMegabytes ? 0x900000 : 0x800000;
	if (size < romSize) {
		return false;
	}
	uint8_t* buf = malloc(romSize);
	if (!buf) {
		return false;
	}
	if (k->nineMegabytes) {
		for (uint32_t i = 0; i < 0x100000; i++) {
			rom[0x800000 + i] ^= rom[0x100002 | i];
		}
	}
	for (uint32_t i = 0; i < 0x100000; i++) {
		rom[i] ^= k->xor1[i % 0x20];
	}
	for (uint32_t i = 0x100000; i < 0x800000; i++) {
		rom[i] ^= k->xor2[i % 0x20];
	}
	static struct BitSwap swap;
	bitSwapMake(&swap, 16, k->data);
	for (uint32_t i = 0x100000; i < 0x800000; i += 4) {
		uint16_t w = (uint16_t) (rom[i + 1] | rom[i + 2] << 8);
		w = (uint16_t) bitSwapped(&swap, w);
		rom[i + 1] = (uint8_t) w;
		rom[i + 2] = (uint8_t) (w >> 8);
	}
	// The 8 MB boards move blocks within the ROM (from a copy); the 9 MB boards build the copy.
	uint8_t* to = k->nineMegabytes ? buf : rom;
	const uint8_t* from = k->nineMegabytes ? rom : buf;
	if (!k->nineMegabytes) {
		memcpy(buf, rom, romSize);
	}
	for (uint32_t i = 0; i < 0x100000 / 0x10000; i++) {
		uint32_t const ofst = (i & 0xf0) + bitswap(i & 0x0f, 8, k->firstBlocks);
		memcpy(&to[i * 0x10000], &from[ofst * 0x10000], 0x10000);
	}
	for (uint32_t i = 0x100000; i < romSize; i += 0x100) {
		uint32_t const ofst = (i & 0xf000ff) + ((i & 0x000f00) ^ k->blockXor) + (bitswap((i & 0x0ff000) >> 12, 8, k->blocks) << 12);
		memcpy(&to[i], &from[ofst], 0x100);
	}
	if (k->nineMegabytes) {
		memcpy(&rom[0x000000], &buf[0x000000], 0x100000);
		memcpy(&rom[0x100000], &buf[0x800000], 0x100000);
		memcpy(&rom[0x200000], &buf[0x100000], 0x700000);
	} else {
		memcpy(buf, rom, romSize);
		memcpy(&rom[0x100000], &buf[0x700000], 0x100000);
		memcpy(&rom[0x200000], &buf[0x100000], 0x600000);
	}
	free(buf);
	return true;
}

// ---- The JAMMA PCBs: scrambling on top of their chips' (MAME's neopcb.cpp)

// The sprites, before NEO-CMC50 sees them: each byte xored, each longword's bits swapped, then the
// longwords moved, gathered (the 2003 PCBs of games 268 and 269) or scattered (game 271's).
bool neoPcbSprites(uint8_t* rom, uint32_t size, bool board271) {
	static const uint8_t xorval[4] = {0x34, 0x21, 0xc4, 0xe9};
	static const uint8_t bits[32] = {0x09, 0x0d, 0x13, 0x00, 0x17, 0x0f, 0x03, 0x05, 0x04, 0x0c, 0x11, 0x1e, 0x12, 0x15, 0x0b, 0x06,
		0x1b, 0x0a, 0x1a, 0x1c, 0x14, 0x02, 0x0e, 0x1d, 0x18, 0x08, 0x01, 0x10, 0x19, 0x1f, 0x07, 0x16};
	static const uint8_t gather[24] = {0x17, 0x16, 0x15, 0x04, 0x0b, 0x0e, 0x08, 0x0c, 0x10, 0x00, 0x0a, 0x13, 0x03, 0x06, 0x02, 0x07,
		0x0d, 0x01, 0x11, 0x09, 0x14, 0x0f, 0x12, 0x05};
	static const uint8_t scatter[24] = {0x17, 0x15, 0x0a, 0x14, 0x13, 0x16, 0x12, 0x11, 0x10, 0x0f, 0x0e, 0x0d, 0x0c, 0x0b, 0x09, 0x08,
		0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01, 0x00};
	if (size % 4) {
		return false;
	}
	uint8_t* buf = malloc(size ? size : 1);
	if (!buf) {
		return false;
	}
	// The longword's bits: where each of its four bytes' bits go (the xor folded in), by table.
	static uint32_t byteBits[4][256];
	for (int at = 0; at < 4; at++) {
		for (unsigned v = 0; v < 256; v++) {
			byteBits[at][v] = bitswap((uint32_t) (v ^ xorval[at]) << (8 * at), 32, bits);
		}
	}
	for (uint32_t i = 0; i < size; i += 4) {
		uint32_t const w = byteBits[0][rom[i]] | byteBits[1][rom[i + 1]] | byteBits[2][rom[i + 2]] | byteBits[3][rom[i + 3]];
		buf[i] = (uint8_t) w, buf[i + 1] = (uint8_t) (w >> 8), buf[i + 2] = (uint8_t) (w >> 16), buf[i + 3] = (uint8_t) (w >> 24);
	}
	static struct BitSwap move;
	bitSwapMake(&move, 24, board271 ? scatter : gather);
	if (!board271) {
		for (uint32_t i = 0; i < size / 4; i++) {
			uint32_t const ofst = (bitSwapped(&move, i & 0x1fffff) ^ 0x0c8923) + (i & 0xffe00000u);
			if ((size_t) ofst * 4 + 4 > size) {
				free(buf);
				return false;
			}
			memcpy(&rom[(size_t) i * 4], &buf[(size_t) ofst * 4], 4);
		}
	} else {
		for (uint32_t i = 0; i < size; i += 4) {
			uint32_t const ofst = bitSwapped(&move, i & 0x7fffff) + (i & 0xff800000u);
			if ((size_t) ofst + 4 > size) {
				free(buf);
				return false;
			}
			memcpy(&rom[ofst], &buf[i], 4);
		}
	}
	free(buf);
	return true;
}

// The fix layer, after NEO-CMC50 has taken it from the end of the sprites: game 271's PCB takes its two
// halves from two places in the sprites instead; then each byte is xored and its bits swapped.
void neoPcbFix(uint8_t* s, uint32_t sSize, const uint8_t* c, uint32_t cSize, bool board271) {
	static const uint8_t bits[8] = {4, 0, 7, 2, 5, 1, 6, 3};
	if (board271 && cSize >= 0x1000000 + 0x80000 && sSize / 2 <= 0x80000) {
		const uint8_t* const from[2] = {c + cSize - 0x1000000 - 0x80000, c + cSize - 0x80000};
		for (int half = 0; half < 2; half++) {
			uint8_t* const to = s + (half ? 0x80000 : 0);
			for (uint32_t i = 0; i < sSize / 2; i++) {
				to[i] = from[half][(i & ~0x1fu) + ((i & 7) << 2) + ((~i & 8) >> 2) + ((i & 0x10) >> 4)];
			}
		}
	}
	for (uint32_t i = 0; i < sSize; i++) {
		s[i] = (uint8_t) bitswap(s[i] ^ 0xd2u, 8, bits);
	}
}

// Game 271's PCB: the Z80's program, once NEO-CMC50's scrambling is undone, has each byte's bits swapped.
void neoPcbSound(uint8_t* m, uint32_t size) {
	static const uint8_t bits[8] = {5, 6, 1, 4, 3, 0, 7, 2};
	for (uint32_t i = 0; i < size; i++) {
		m[i] = (uint8_t) bitswap(m[i], 8, bits);
	}
}

// Game 271's PCB: its 512 KB BIOS, its words moved by an xor of their address and their data's low bits
// changed. bios holds 16-bit words in the host's order.
bool neoPcbBios(uint8_t* bios, uint32_t size) {
	static const uint8_t address[0x40] = {
		0x04, 0x0a, 0x04, 0x0a, 0x04, 0x0a, 0x04, 0x0a, 0x0a, 0x04, 0x0a, 0x04, 0x0a, 0x04, 0x0a, 0x04,
		0x09, 0x07, 0x09, 0x07, 0x09, 0x07, 0x09, 0x07, 0x09, 0x09, 0x04, 0x04, 0x09, 0x09, 0x04, 0x04,
		0x0b, 0x0d, 0x0b, 0x0d, 0x03, 0x05, 0x03, 0x05, 0x0e, 0x0e, 0x03, 0x03, 0x0e, 0x0e, 0x03, 0x03,
		0x03, 0x05, 0x0b, 0x0d, 0x03, 0x05, 0x0b, 0x0d, 0x04, 0x00, 0x04, 0x00, 0x0e, 0x0a, 0x0e, 0x0a};
	if (size < 0x80000) {
		return false;
	}
	uint16_t* const buf = malloc(0x80000);
	if (!buf) {
		return false;
	}
	for (uint32_t i = 0; i < 0x80000 / 2; i++) {
		uint32_t addr = i ^ 0x0020;
		if (i & 0x00020) addr ^= 0x0010;
		if (~i & 0x00010) addr ^= 0x0040;
		if (~i & 0x00004) addr ^= 0x0080;
		if (i & 0x00200) addr ^= 0x0100;
		if (~i & 0x02000) addr ^= 0x0400;
		if (~i & 0x10000) addr ^= 0x1000;
		if (i & 0x02000) addr ^= 0x8000;
		addr ^= address[((i >> 1) & 0x38) | (i & 7)];
		uint16_t w = get16(bios, addr);
		if (w & 0x0004) w ^= 0x0001;
		if (w & 0x0010) w ^= 0x0002;
		if (w & 0x0020) w ^= 0x0008;
		buf[i] = w;
	}
	memcpy(bios, buf, 0x80000);
	free(buf);
	return true;
}

// ---- The overlay board (cartridge 242): the program

bool neoOverlayProgram(uint8_t* src, uint32_t size) {
	static const uint32_t sec[] = {0x000000, 0x100000, 0x000004, 0x100004, 0x10000a, 0x00000a, 0x10000e, 0x00000e};
	static const uint32_t pos[] = {0x000, 0x004, 0x00a, 0x00e};
	if (size < 0x600000) {
		return false;
	}
	uint8_t* dst = malloc(0x200000);
	if (!dst) {
		return false;
	}
	memcpy(dst, src, 0x200000);
	for (uint32_t i = 0x800; i < 0x100000; i += 0x200) {
		for (uint32_t j = 0; j < 0x100; j += 0x10) {
			for (uint32_t k = 0; k < 16; k += 2) {
				memcpy(&src[i + j + k], &dst[i + j + sec[k / 2] + 0x100], 2);
				memcpy(&src[i + j + k + 0x100], &dst[i + j + sec[k / 2]], 2);
			}
			if (i >= 0x080000 && i < 0x0c0000) {
				for (uint32_t k = 0; k < 4; k++) {
					memcpy(&src[i + j + pos[k]], &dst[i + j + pos[k]], 2);
					memcpy(&src[i + j + pos[k] + 0x100], &dst[i + j + pos[k] + 0x100], 2);
				}
			} else if (i >= 0x0c0000) {
				for (uint32_t k = 0; k < 4; k++) {
					memcpy(&src[i + j + pos[k]], &dst[i + j + pos[k] + 0x100], 2);
					memcpy(&src[i + j + pos[k] + 0x100], &dst[i + j + pos[k]], 2);
				}
			}
		}
		memcpy(&src[i + 0x000000], &dst[i + 0x000000], 2);
		memcpy(&src[i + 0x000002], &dst[i + 0x100000], 2);
		memcpy(&src[i + 0x000100], &dst[i + 0x000100], 2);
		memcpy(&src[i + 0x000102], &dst[i + 0x100100], 2);
	}
	memmove(&src[0x100000], &src[0x200000], 0x400000);
	free(dst);
	return true;
}
