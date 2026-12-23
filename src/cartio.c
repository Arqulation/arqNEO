/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * NEO-SMA's bank tables, ID and random numbers, NEO-PVC's colour packer and banks, the overlay board's
 * words and the challenge board's bit reader follow MAME 0.289's cartridge devices
 * (src/devices/bus/neogeo/prot_sma.cpp, prot_pvc.cpp and the overlay and challenge boards' files;
 * BSD-3-Clause, see LICENSES/BSD-3-Clause-MAME.txt), and PRO-CT0 MAME's ALPHA-8921
 * (src/devices/machine/alpha_8921.cpp and the PRO-CT0 board's file in bus/neogeo/). */

// The cartridge's chips while the game runs: what answers in the 1 MB window at 0x200000 (and, on the
// overlay board, at 0x100) besides the program's banks. The window's 64 KB pages that are only ROM
// are read straight (neoWindowPlain); the rest come here.
//
//   plain boards    a write to 0x2ffff0-0x2fffff picks the bank (MAME's rule: a bank past the end, the first)
//   battery RAM     8 KB at 0x200000-0x201fff; a 2001 gambling game's board, made for halls with a coin
//                   hopper and an operator, adds its cabinet's panel at 0x280000 and 0x2c0000
//   PRO-CT0         the whole window: a write loads its 32-bit shift register from the address and the
//                   data (A1 set) or shifts it (by A3, one way or the other); a read gives two of its
//                   nibbles, picked by A2 and A3 (the sprite serializer, ALPHA-8921, as a lock)
//   overlay board   a write of 0x0090 or 0x00f0 to 0x20aaaa puts one of two pairs of words over the
//                   program's at 0x100-0x103
//   challenge board writes to 0x2fffe0-0x2fffef make a command; reads there give a bit of the program's
//                   table at 0x0dedd2
//   NEO-SMA         its ID (0x9a37) at 0x2fe446, a random number generator at two addresses, and banks
//                   picked through a table by a scrambled number written to one address
//   NEO-PVC         8 KB of RAM at 0x2fe000; a colour written at 0x2fffe0 unpacked to 0x2fffe2-5, one
//                   written at 0x2fffe8-b packed to 0x2fffec; a write at 0x2ffff0 and up picks the bank
//                   from the bytes at 0x2ffff1-0x2ffff3, to any address
//
// and the bootleg boards' chips, as MAME has them (boot_*.cpp, prot_misc.cpp and the bootleg
// protection files): a table of banks; 8 KB of RAM whose words at 0x2ffff0 and 0x2ffff2 pick the bank as
// NEO-PVC's do, with a byte of them read back over the program at 0x58196; 0xa0 at 0x2ffff0 and banks
// by 1 MB; and the board with 128 KB more RAM over the program's last 128 KB, written through the
// window or, by a flag in its RAM, into the fix layer's tiles, and its program past 64 KB moved by 7
// or 8 MB.

#include "machine.h"

#include <stdio.h>

static struct NeoCartChips chips;
static uint16_t originalWords[2];  // the overlay board's program words at 0x100 and 0x102
uint16_t neoWindowPlain;          // bit n: page 0x20 + n is only the program's bank
static uint8_t ram2[0x20000];     // board 26's second RAM, host-order words (in a state): a 2005 bootleg
                                  // anniversary edition of a fighting series rewrites its program through it
static uint8_t* fixTiles;         // and the fix layer's tiles it writes (in a state)
static uint32_t fixSize;

static const uint32_t smaBanks[6][64] = {
	{
		0x000000, 0x100000, 0x200000, 0x300000, 0x3cc000, 0x4cc000, 0x3f2000, 0x4f2000,
		0x407800, 0x507800, 0x40d000, 0x50d000, 0x417800, 0x517800, 0x420800, 0x520800,
		0x424800, 0x524800, 0x429000, 0x529000, 0x42e800, 0x52e800, 0x431800, 0x531800,
		0x54d000, 0x551000, 0x567000, 0x592800, 0x588800, 0x581800, 0x599800, 0x594800,
		0x598000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000,
		0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000,
		0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000,
		0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000,
	},
	{
		0x000000, 0x100000, 0x200000, 0x300000, 0x280000, 0x380000, 0x2d0000, 0x3d0000,
		0x2f0000, 0x3f0000, 0x400000, 0x500000, 0x420000, 0x520000, 0x440000, 0x540000,
		0x498000, 0x598000, 0x4a0000, 0x5a0000, 0x4a8000, 0x5a8000, 0x4b0000, 0x5b0000,
		0x4b8000, 0x5b8000, 0x4c0000, 0x5c0000, 0x4c8000, 0x5c8000, 0x4d0000, 0x5d0000,
		0x458000, 0x558000, 0x460000, 0x560000, 0x468000, 0x568000, 0x470000, 0x570000,
		0x478000, 0x578000, 0x480000, 0x580000, 0x488000, 0x588000, 0x490000, 0x590000,
		0x5d0000, 0x5d8000, 0x5e0000, 0x5e8000, 0x5f0000, 0x5f8000, 0x600000, 0x000000,
		0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000,
	},
	{
		0x000000, 0x100000, 0x200000, 0x300000, 0x280000, 0x380000, 0x2d0000, 0x3d0000,
		0x2c8000, 0x3c8000, 0x400000, 0x500000, 0x420000, 0x520000, 0x440000, 0x540000,
		0x598000, 0x698000, 0x5a0000, 0x6a0000, 0x5a8000, 0x6a8000, 0x5b0000, 0x6b0000,
		0x5b8000, 0x6b8000, 0x5c0000, 0x6c0000, 0x5c8000, 0x6c8000, 0x5d0000, 0x6d0000,
		0x458000, 0x558000, 0x460000, 0x560000, 0x468000, 0x568000, 0x470000, 0x570000,
		0x478000, 0x578000, 0x480000, 0x580000, 0x488000, 0x588000, 0x490000, 0x590000,
		0x5d8000, 0x6d8000, 0x5e0000, 0x6e0000, 0x5e8000, 0x6e8000, 0x6e8000, 0x000000,
		0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000,
	},
	{
		0x000000, 0x020000, 0x040000, 0x060000, 0x070000, 0x090000, 0x0b0000, 0x0d0000,
		0x0e0000, 0x0f0000, 0x120000, 0x130000, 0x140000, 0x150000, 0x180000, 0x190000,
		0x1a0000, 0x1b0000, 0x1e0000, 0x1f0000, 0x200000, 0x210000, 0x240000, 0x250000,
		0x260000, 0x270000, 0x2a0000, 0x2b0000, 0x2c0000, 0x2d0000, 0x300000, 0x310000,
		0x320000, 0x330000, 0x360000, 0x370000, 0x380000, 0x390000, 0x3c0000, 0x3d0000,
		0x400000, 0x410000, 0x440000, 0x450000, 0x460000, 0x470000, 0x4a0000, 0x4b0000,
		0x4c0000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000,
		0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000,
	},
	{
		0x000000, 0x030000, 0x040000, 0x070000, 0x080000, 0x0a0000, 0x0c0000, 0x0e0000,
		0x0f0000, 0x100000, 0x130000, 0x140000, 0x150000, 0x160000, 0x190000, 0x1a0000,
		0x1b0000, 0x1c0000, 0x1f0000, 0x200000, 0x210000, 0x220000, 0x250000, 0x260000,
		0x270000, 0x280000, 0x2b0000, 0x2c0000, 0x2d0000, 0x2e0000, 0x310000, 0x320000,
		0x330000, 0x340000, 0x370000, 0x380000, 0x390000, 0x3a0000, 0x3d0000, 0x3e0000,
		0x400000, 0x410000, 0x440000, 0x450000, 0x460000, 0x470000, 0x4a0000, 0x4b0000,
		0x4c0000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000,
		0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000,
	},
	{
		0x000000, 0x100000, 0x200000, 0x300000, 0x3f7800, 0x4f7800, 0x3ff800, 0x4ff800,
		0x407800, 0x507800, 0x40f800, 0x50f800, 0x416800, 0x516800, 0x41d800, 0x51d800,
		0x424000, 0x524000, 0x523800, 0x623800, 0x526000, 0x626000, 0x528000, 0x628000,
		0x52a000, 0x62a000, 0x52b800, 0x62b800, 0x52d000, 0x62d000, 0x52e800, 0x62e800,
		0x618000, 0x619000, 0x61a000, 0x61a800, 0x000000, 0x000000, 0x000000, 0x000000,
		0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000,
		0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000,
		0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000,
	},
};
// The bank number's six bits, from the written word's (the first the number's bit 5).
static const uint8_t smaBankBits[6][6] = {
	{5, 12, 10, 8, 6, 14},
	{12, 14, 6, 7, 9, 5},
	{13, 11, 2, 14, 8, 4},
	{9, 3, 6, 15, 12, 14},
	{11, 12, 6, 1, 3, 15},
	{5, 10, 3, 7, 14, 15},
};
static const uint32_t smaBankAt[6] = {0x2ffff0, 0x2fffc0, 0x2fffc0, 0x2fffe4, 0x2fffe4, 0x2fffec};
static const uint32_t smaRandomAt[6][2] = {
	{0x2ffff8, 0x2ffffa}, {0x2fffcc, 0x2ffff0}, {0x2fffcc, 0x2ffff0}, {0, 0}, {0, 0}, {0x2fffd8, 0x2fffda},
};

static uint16_t ramWord(unsigned word) {
	uint16_t data;
	memcpy(&data, neo.cartRam[neo.slot] + 2 * word, 2);
	return data;
}

static void setRamWord(unsigned word, uint16_t data) {
	memcpy(neo.cartRam[neo.slot] + 2 * word, &data, 2);
}

static void writeRamWord(unsigned word, unsigned upper, unsigned lower, uint16_t data) {
	uint16_t const mask = (uint16_t) ((upper ? 0xff00 : 0) | (lower ? 0x00ff : 0));
	setRamWord(word, (uint16_t) ((ramWord(word) & ~mask) | (data & mask)));
}

static uint16_t bankWord(uint32_t address, uint16_t open) {
	return neoRomWord(neoRoms.p, neoRoms.pSize, neo.bankBase + (address & 0xfffff), open);
}

static unsigned programByte(uint32_t address) {
	uint16_t const word = neoRomWord(neoRoms.p, neoRoms.pSize, address & ~1u, 0xffff);
	return address & 1 ? word & 0xff : word >> 8;
}

// A bank past every ROM reads open bus wherever it is, so one held to 128 MB reads the same; and the
// window's reads (the bank plus up to 1 MB) then can't wrap past 4 GB back into the ROM. A bootleg's
// register gives up to 0xfff00000.
static void setBank(uint32_t base) {
	neo.bankBase = base > NEO_PART_MAX ? NEO_PART_MAX : base;
	neoMapBank();
}

// NEO-SMA

static uint16_t smaRandom(void) {
	uint16_t const old = neo.cart.rng;
	unsigned const r = neo.cart.rng;
	unsigned const bit = ((r >> 2) ^ (r >> 3) ^ (r >> 5) ^ (r >> 6) ^ (r >> 7) ^ (r >> 11) ^ (r >> 12) ^ (r >> 15)) & 1;
	neo.cart.rng = (uint16_t) (r << 1 | bit);
	return old;
}

static void smaBank(uint16_t data) {
	const uint8_t* const bits = smaBankBits[chips.kind];
	unsigned number = 0;
	for (int i = 0; i < 6; i++) {
		number = number << 1 | ((data >> bits[i]) & 1);
	}
	setBank(0x100000 + smaBanks[chips.kind][number]);
}

// NEO-PVC

static void pvcUnpack(void) {
	unsigned const pen = ramWord(0xff0);
	unsigned const b = (pen & 0x000f) << 1 | (pen & 0x1000) >> 12;
	unsigned const g = (pen & 0x00f0) >> 3 | (pen & 0x2000) >> 13;
	unsigned const r = (pen & 0x0f00) >> 7 | (pen & 0x4000) >> 14;
	unsigned const s = (pen & 0x8000) >> 15;
	setRamWord(0xff1, (uint16_t) (g << 8 | b));
	setRamWord(0xff2, (uint16_t) (s << 8 | r));
}

static void pvcPack(void) {
	unsigned const gb = ramWord(0xff4), sr = ramWord(0xff5);
	setRamWord(0xff6, (uint16_t) ((gb & 0x001e) >> 1 | (gb & 0x1e00) >> 5 | (sr & 0x001e) << 7 | (gb & 0x0001) << 12 |
		(gb & 0x0100) << 5 | (sr & 0x0001) << 14 | (sr & 0x0100) << 7));
}

static void pvcBank(void) {
	uint32_t const address = (uint32_t) (ramWord(0xff8) >> 8 | ramWord(0xff9) << 8);
	setRamWord(0xff8, (uint16_t) ((ramWord(0xff8) & 0xfe00) | 0x00a0));
	setRamWord(0xff9, (uint16_t) (ramWord(0xff9) & 0x7fff));
	setBank(address + 0x100000);
}

// The bootleg boards

static const uint8_t board1Banks[8] = {1, 0, 1, 0, 1, 0, 3, 2};

// The words at 0x2ffff0 and 0x2ffff2 make the bank (MAME's two handlers for boards 12 to 14); a byte of the
// second is read back at 0x58196.
static void board12Bank(void) {
	unsigned const lo = ramWord(0xff8), hi = ramWord(0xff9);
	if (chips.io == NEO_IO_BOOT12) {
		setRamWord(0xff8, (uint16_t) ((lo & 0xfe00) | 0x00a0));
		setRamWord(0xff9, (uint16_t) (hi & 0x7fff));
		neo.cart.overlay16 = (uint16_t) ((neo.cart.overlay16 & 0xff00) | (hi & 0xff));
		setBank(0x100000 + (hi << 8 | lo >> 8));
	} else {
		setRamWord(0xff8, (uint16_t) (lo & 0xfffe));
		setRamWord(0xff9, (uint16_t) (hi & 0x7fff));
		neo.cart.overlay16 = (uint16_t) ((neo.cart.overlay16 & 0xff00) | (hi & 0xff));
		setBank(0x100000 + (hi << 8 | (lo & 0xff)));
	}
}

static uint32_t board26Special(void) {
	return neo.cart.special;
}

// The overlay board

static void overlay(uint8_t state) {
	static const uint16_t words[3][2] = {{0, 0}, {0x00c2, 0x00fd}, {0x4e45, 0x4f2d}};
	neo.cart.overlay = state;
	for (int i = 0; i < 2; i++) {
		neoProgramPatch(0x100 + 2 * (uint32_t) i, state ? words[state][i] : originalWords[i]);
	}
}

// PRO-CT0: its pins as the board wires them. Its C inputs are the data lines and A4-A19, each 16 in
// the order C0 = D0, C1 = D4, C2 = D1, C3 = D5... (two nibbles interleaved a byte at a time); LOAD is
// A1, EVEN A2 and H A3; its clock is the board's write strobe, and it acts on the strobe's end.

static unsigned bits(uint32_t value, unsigned start, unsigned count) {
	return (value >> start) & ((1u << count) - 1);
}

static uint32_t ct0Lines(unsigned v) {
	static const uint8_t order[16] = {15, 11, 14, 10, 13, 9, 12, 8, 7, 3, 6, 2, 5, 1, 4, 0};
	uint32_t out = 0;
	for (int i = 0; i < 16; i++) {
		out |= ((v >> order[i]) & 1u) << (15 - i);
	}
	return out;
}

static uint16_t ct0Read(uint32_t address) {
	unsigned const word = (address >> 1) & 0x7ffff;
	unsigned const even = (word >> 1) & 1, h = (word >> 2) & 1;
	uint32_t const sr = neo.cart.ct0;
	neo.cart.ct0Pins = (uint8_t) (even << 1 | h << 2 | (neo.cart.ct0Pins & 1));
	unsigned gad, gbd;
	if (h) {
		gbd = (sr >> 30 & 1) << 3 | (sr >> 22 & 1) << 2 | (sr >> 14 & 1) << 1 | (sr >> 6 & 1);
		gad = (sr >> 31 & 1) << 3 | (sr >> 23 & 1) << 2 | (sr >> 15 & 1) << 1 | (sr >> 7 & 1);
	} else {
		gbd = (sr >> 25 & 1) << 3 | (sr >> 17 & 1) << 2 | (sr >> 9 & 1) << 1 | (sr >> 1 & 1);
		gad = (sr >> 24 & 1) << 3 | (sr >> 16 & 1) << 2 | (sr >> 8 & 1) << 1 | (sr >> 0 & 1);
	}
	if (even) {
		unsigned const t = gad;
		gad = gbd, gbd = t;
	}
	// D0-D7: GAD2 GAD3 GAD0 GAD1 GBD2 GBD3 GBD0 GBD1.
	return (uint16_t) (bits(gbd, 0, 2) << 6 | bits(gbd, 2, 2) << 4 | bits(gad, 0, 2) << 2 | bits(gad, 2, 2));
}

static void ct0Write(uint32_t address, uint16_t data) {
	unsigned const word = (address >> 1) & 0x7ffff;
	unsigned const load = word & 1, h = (word >> 2) & 1;
	neo.cart.ct0Pins = (uint8_t) (word & 7);
	uint32_t const sr = neo.cart.ct0;
	if (load) {
		neo.cart.ct0 = ct0Lines(bits(word, 3, 16)) << 16 | ct0Lines(data);
	} else if (h) {
		neo.cart.ct0 = bits(sr, 24, 6) << 26 | bits(sr, 16, 6) << 18 | bits(sr, 8, 6) << 10 | bits(sr, 0, 6) << 2;
	} else {
		neo.cart.ct0 = bits(sr, 26, 6) << 24 | bits(sr, 18, 6) << 16 | bits(sr, 10, 6) << 8 | bits(sr, 2, 6);
	}
}

// Loading and power

bool neoCartWritesFix(void) {
	return fixTiles != NULL;
}

void neoCartLoad(int cart, uint8_t* fix, uint32_t size) {
	chips = neoCartChips(cart);
	fixTiles = chips.io == NEO_IO_BOOT26 ? fix : NULL;
	fixSize = fixTiles ? size : 0;
	originalWords[0] = neoRomWord(neoRoms.p, neoRoms.pSize, 0x100, 0xffff);
	originalWords[1] = neoRomWord(neoRoms.p, neoRoms.pSize, 0x102, 0xffff);
	uint16_t pages = 0xffff;
	switch (chips.io) {
	case NEO_IO_RAM:
		pages &= (uint16_t) ~(1u << 0x0);
		break;
	case NEO_IO_RAM_PANEL:
		pages &= (uint16_t) ~(1u << 0x0 | 1u << 0x8 | 1u << 0xc);
		break;
	case NEO_IO_CT0:
		pages = 0;
		break;
	case NEO_IO_CHALLENGE: case NEO_IO_SMA: case NEO_IO_PVC: case NEO_IO_BOOT12: case NEO_IO_BOOT13: case NEO_IO_BOOT23:
	case NEO_IO_BOOT26:
		pages &= (uint16_t) ~(1u << 0xf);
		break;
	default:
		break;
	}
	neoWindowPlain = pages;
}

bool neoCartBattery(void) {
	return chips.battery;
}

void neoCartPower(void) {
	memset(&neo.cart, 0, sizeof(neo.cart));
	if (!chips.battery) {
		memset(neo.cartRam[neo.slot], 0, sizeof(neo.cartRam[0]));
	}
	neoCartReset();
	if (chips.io == NEO_IO_OVERLAY) {
		overlay(0);
	}
}

// The watchdog's reset: what the chips' own reset does (NEO-SMA's generator starts again; the
// bootleg boards' RAM clears, as MAME's do).
void neoCartReset(void) {
	neo.cart.rng = 0x2345;
	switch (chips.io) {
	case NEO_IO_BOOT12: case NEO_IO_BOOT13:
		memset(neo.cartRam[neo.slot], 0, sizeof(neo.cartRam[0]));
		neo.cart.overlay16 = 0;
		break;
	case NEO_IO_BOOT26:
		memset(neo.cartRam[neo.slot], 0, sizeof(neo.cartRam[0]));
		memset(ram2, 0, sizeof(ram2));
		neo.cart.special = 0;
		neoCartMapProgram();
		break;
	default:
		break;
	}
}

// The program's pages past the first that the board moves or puts its own memory over.
void neoCartMapProgram(void) {
	if (chips.io == NEO_IO_BOOT26) {
		for (unsigned p = 0x01; p < 0x0e; p++) {
			uint32_t const at = board26Special() + (p << 16);
			neoReadPage[p] = at + 0x10000 <= neoRoms.pSize ? neoRoms.p + at : NULL;
		}
		neoReadPage[0x0e] = ram2;
		neoReadPage[0x0f] = ram2 + 0x10000;
	} else if (chips.io == NEO_IO_BOOT12) {
		neoReadPage[0x05] = NULL;  // the word at 0x58196
	} else if (chips.io == NEO_IO_BOOT27) {
		neoReadPage[0x03] = NULL;  // the words its chip watches and answers
	}
}

size_t neoCartStateSize(void) {
	return chips.io == NEO_IO_BOOT26 ? sizeof(ram2) + fixSize : 0;
}

void neoCartStateSave(uint8_t* data) {
	if (chips.io == NEO_IO_BOOT26) {
		memcpy(data, ram2, sizeof(ram2));
		memcpy(data + sizeof(ram2), fixTiles, fixSize);
	}
}

void neoCartStateLoad(const uint8_t* data) {
	if (chips.io == NEO_IO_BOOT26) {
		memcpy(ram2, data, sizeof(ram2));
		memcpy(fixTiles, data + sizeof(ram2), fixSize);
	}
}

// After a state's loaded: what the chips put over the program.
void neoCartRestore(void) {
	if (chips.io == NEO_IO_OVERLAY) {
		overlay(neo.cart.overlay);
	}
}

// Board 27's chip. The program reads four words of its own (at 0x3ff08, 0x3ff06, 0x3ff0c and 0x3ff0a),
// writing each to 0x1080, then calls or reads the code at 0x3ff20, then reads the word at 0x3ff0e and
// writes that. All five words are the same (0x4e75), so it's where they're read that tells the chip which.
// Its self-test unlocks it so and compares the eight words at 0x3ff20 with a list of what they should be
// (at 0x3ada): that's what the chip answers there while unlocked, in place of the ROM's own (which
// halve, double or test a number where the chip's take one from it, add one to it or leave it).
// neo.cart.command is the last of those words read (its address's low byte), neo.cart.counter how many
// of the four have come in order, 4 being unlocked.

static uint16_t board27Read(uint32_t address, uint16_t open) {
	if (address >= 0x3ff06 && address < 0x3ff10) {
		neo.cart.command = (uint16_t) (address & 0xff);
	} else if (address >= 0x3ff20 && address < 0x3ff30 && neo.cart.counter == 4) {
		address = 0x3ada + (address - 0x3ff20);
	}
	return neoRomWord(neoRoms.p, neoRoms.pSize, address, open);
}

void neoCartProgramWrite(uint32_t address) {
	static const uint8_t order[4] = {0x08, 0x06, 0x0c, 0x0a};
	if (chips.io != NEO_IO_BOOT27 || address != 0x1080) {
		return;
	}
	unsigned const step = neo.cart.counter & 3;  // (from unlocked or locked, the first)
	neo.cart.counter = neo.cart.command == order[step] ? (uint16_t) (step + 1) : neo.cart.command == order[0];
}

// The window

uint16_t neoCartRead(unsigned upper, unsigned lower, uint32_t address, uint16_t open) {
	(void) upper, (void) lower;
	if (address < 0x100000) {
		// The program's pages the board answers in.
		if (chips.io == NEO_IO_BOOT12 && address == 0x58196) {
			return neo.cart.overlay16;
		}
		if (chips.io == NEO_IO_BOOT27) {
			return board27Read(address, open);
		}
		if (chips.io == NEO_IO_BOOT26 && address >= 0x10000) {
			return address >= 0xe0000 ? neoRomWord(ram2, sizeof(ram2), address - 0xe0000, open)
			                          : neoRomWord(neoRoms.p, neoRoms.pSize, address + board26Special(), open);
		}
		return neoRomWord(neoRoms.p, neoRoms.pSize, address, open);
	}
	switch (chips.io) {
	case NEO_IO_RAM_PANEL:
		if (address == 0x280000) {
			// Coins 1 and 2, the operator's menu, clear credit and hopper out (low).
			unsigned const panel = neoInput.panel;
			unsigned const bits = (neoInput.coin & 3) | (panel & NEO_PANEL_MENU ? 0x10 : 0) |
				(panel & NEO_PANEL_CLEAR ? 0x20 : 0) | (panel & NEO_PANEL_HOPPER ? 0x80 : 0);
			return (uint16_t) ~bits;
		}
		if (address == 0x2c0000) {
			return 0x0003;
		}
		// fall through
	case NEO_IO_RAM:
		if (address < 0x202000) {
			return ramWord((address >> 1) & 0xfff);
		}
		break;
	case NEO_IO_CT0:
		return ct0Read(address);
	case NEO_IO_CHALLENGE:
		if (address >= 0x2fffe0 && address < 0x2ffff0) {
			if (neo.cart.command == 0x0001) {
				unsigned const counter = neo.cart.counter++;
				return (uint16_t) ((programByte(0xdedd2 + ((counter >> 3) & 0xfff)) >> (~counter & 7)) & 1);
			}
			if (neo.cart.command == 0x0fff) {
				uint16_t word;
				memcpy(&word, neo.ram + 0xf00a, 2);
				int32_t const select = (int32_t) word - 1;
				return (uint16_t) ((programByte(0xdedd2 + (uint32_t) ((select >> 3) & 0xfff)) >> (~select & 7)) & 1);
			}
			return 0;
		}
		break;
	case NEO_IO_SMA:
		if (address == 0x2fe446) {
			return 0x9a37;
		}
		if (address == smaRandomAt[chips.kind][0] || address == smaRandomAt[chips.kind][1]) {
			return smaRandom();
		}
		break;
	case NEO_IO_PVC: case NEO_IO_BOOT12: case NEO_IO_BOOT13: case NEO_IO_BOOT26:
		if (address >= 0x2fe000) {
			return ramWord((address >> 1) & 0xfff);
		}
		break;
	case NEO_IO_BOOT23:
		if (address >= 0x2ffff0) {
			return 0x00a0;
		}
		break;
	default:
		break;
	}
	return bankWord(address, open);
}

void neoCartWrite(unsigned upper, unsigned lower, uint32_t address, uint16_t data) {
	switch (chips.io) {
	case NEO_IO_RAM: case NEO_IO_RAM_PANEL:
		if (address < 0x202000) {
			writeRamWord((address >> 1) & 0xfff, upper, lower, data);
			return;
		}
		break;
	case NEO_IO_CT0:
		ct0Write(address, data);
		return;
	case NEO_IO_OVERLAY:
		if (address == 0x20aaaa) {
			if (data == 0x0090) {
				overlay(1);
			} else if (data == 0x00f0) {
				overlay(2);
			}
			return;
		}
		break;
	case NEO_IO_CHALLENGE:
		if (address >= 0x2fffe0 && address < 0x2ffff0) {
			switch (address & 0xf) {
			case 0x0: neo.cart.command = 0; break;
			case 0x2: case 0x4: neo.cart.command |= data; break;
			case 0xa: neo.cart.counter = 0, neo.cart.command = 0; break;
			default: break;
			}
			return;
		}
		break;
	case NEO_IO_SMA:
		// The chip is the board's bank logic: there's no bank switch at 0x2ffff0 but its own.
		if (address == smaBankAt[chips.kind]) {
			smaBank(data);
		}
		return;
	case NEO_IO_PVC:
		if (address >= 0x2fe000) {
			unsigned const word = (address >> 1) & 0xfff;
			writeRamWord(word, upper, lower, data);
			if (word == 0xff0) {
				pvcUnpack();
			} else if (word == 0xff4 || word == 0xff5) {
				pvcPack();
			} else if (word >= 0xff8) {
				pvcBank();
			}
		}
		return;
	case NEO_IO_BOOT01:
		if (address == 0x2ffff0) {
			setBank((board1Banks[data & 7] + 1u) * 0x100000u);
			return;
		}
		break;
	case NEO_IO_BOOT12: case NEO_IO_BOOT13:
		if (address >= 0x2fe000) {
			unsigned const word = (address >> 1) & 0xfff;
			writeRamWord(word, upper, lower, data);
			if (word == 0xff8 || word == 0xff9) {
				board12Bank();
			}
		}
		return;
	case NEO_IO_BOOT23:
		if (address == 0x2ffff0 && data == 0x00a0) {
			setBank(0xa0);
		} else if (address == 0x2ffff4) {
			setBank((uint32_t) (data >> 4) * 0x100000u);
		}
		return;
	case NEO_IO_BOOT26:
		if (address < 0x240000) {
			unsigned const word = (address >> 1) & 0x1ffff;
			if (!ramWord(0xffe)) {
				uint16_t old;
				memcpy(&old, ram2 + 2 * (word & 0xffff), 2);
				uint16_t const mask = (uint16_t) ((upper ? 0xff00 : 0) | (lower ? 0x00ff : 0));
				uint16_t const now = (uint16_t) ((old & ~mask) | (data & mask));
				memcpy(ram2 + 2 * (word & 0xffff), &now, 2);
			} else if (word < fixSize) {
				neoPictureFence();  // the lines given drawn with the tiles as they were
				fixTiles[word] = (uint8_t) ((data & 0xde) | (data & 0x01) << 5 | (data & 0x20) >> 5);
			}
		} else if (address >= 0x2fe000) {
			unsigned const word = (address >> 1) & 0xfff;
			if (address == 0x2ffff8 && ramWord(0xffc) != data) {
				neo.cart.special = (data & 1) ? 0x800000 : 0x700000;
				neoCartMapProgram();
			}
			writeRamWord(word, upper, lower, data);
			if (address == 0x2ffff0) {
				uint32_t bank = 0x100000 + ((uint32_t) (data & 7) << 20);
				setBank(bank >= 0x700000 ? 0x100000 : bank);
			}
		}
		return;
	default:
		break;
	}
	if (address >= 0x2ffff0) {
		neoSelectBank(data);
	}
}
