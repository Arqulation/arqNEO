/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The kinds of cartridge board, each named by its chip and the cartridge number (NGH) it was made for,
// as MAME 0.289 tells them apart (src/devices/bus/neogeo/carts.cpp). src/carts.c does at load what each
// board's chips do to the ROMs' contents (decryption, descrambling), so that playing costs nothing; what
// they do while the game runs (bank switching, protection reads) is the board's, in the machine.

#ifndef ARQ_NEO_CARTS_H
#define ARQ_NEO_CARTS_H

#include <stdbool.h>
#include <stddef.h>

enum NeoCart {
	NEO_CART_ROM,            // plain ROMs, with the bank switch every board over 1 MB of program has
	NEO_CART_ROM_RAM,        // plain ROMs and battery RAM, with a control panel of the board's own
	NEO_CART_CT0,            // the PRO-CT0 protection chip (two boards)
	NEO_CART_OVERLAY_242,    // a 64-bit overlay on the program's first words
	NEO_CART_CHALLENGE_250,  // a challenge and response through the program's banks
	// NEO-CMC42: sprites encrypted, the fix layer at the end of the sprites
	NEO_CART_CMC42_070, NEO_CART_CMC42_256, NEO_CART_CMC42_252, NEO_CART_CMC42_254, NEO_CART_CMC42_255,
	NEO_CART_CMC42_259, NEO_CART_CMC42_260, NEO_CART_CMC42_261, NEO_CART_CMC42_152,
	// NEO-CMC50: as the CMC42, and the Z80's program scrambled by a key from its own checksum
	NEO_CART_CMC50_262, NEO_CART_CMC50_257, NEO_CART_CMC50_008,
	// NEO-SMA: the program scrambled, its banks switched through odd addresses, a random number generator
	NEO_CART_SMA_251, NEO_CART_SMA_253, NEO_CART_SMA_253_AES, NEO_CART_SMA_256, NEO_CART_SMA_256_ALT,
	NEO_CART_SMA_257,
	// NEO-PCM2: the ADPCM samples' address lines swapped (with CMC50 graphics and sound program)
	NEO_CART_PCM2_263, NEO_CART_PCM2_264, NEO_CART_PCM2_267, NEO_CART_PCM2_263_S1,
	// The 2002 boards: the program's 512 KB blocks reordered, the samples scrambled, CMC50
	NEO_CART_K2K2_265, NEO_CART_K2K2_266, NEO_CART_K2K2_270, NEO_CART_K2K2_272, NEO_CART_K2K2_265_S1,
	// NEO-PVC: the program encrypted, banks and a protection RAM; samples scrambled, CMC50
	NEO_CART_PVC_268, NEO_CART_PVC_269, NEO_CART_PVC_271, NEO_CART_PVC_271_AES,
	// Bootleg boards, in MAME's order
	NEO_CART_BOOT_01, NEO_CART_BOOT_02, NEO_CART_BOOT_03, NEO_CART_BOOT_04, NEO_CART_BOOT_05, NEO_CART_BOOT_06,
	NEO_CART_BOOT_07, NEO_CART_BOOT_08, NEO_CART_BOOT_09, NEO_CART_BOOT_10, NEO_CART_BOOT_11, NEO_CART_BOOT_12,
	NEO_CART_BOOT_13, NEO_CART_BOOT_14, NEO_CART_BOOT_15, NEO_CART_BOOT_16, NEO_CART_BOOT_17, NEO_CART_BOOT_18,
	NEO_CART_BOOT_19, NEO_CART_BOOT_20, NEO_CART_BOOT_21, NEO_CART_BOOT_22, NEO_CART_BOOT_23, NEO_CART_BOOT_24,
	NEO_CART_BOOT_25, NEO_CART_BOOT_26, NEO_CART_BOOT_27,
	NEO_CARTS
};

struct NeoGame;

// What the board's chips did to the ROMs, undone in place (regions resized where the board's layout
// differs from the files'). False with the reason in problem when it can't be (a board not done yet).
bool neoCartPrepare(struct NeoGame* g, char* problem, size_t size);
// A board's name for messages: "NEO-SMA (cartridge 251)", "a bootleg board (BOOT_04)".
const char* neoCartName(int cart, char* text, size_t size);

#endif
