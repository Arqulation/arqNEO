/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What the later cartridges' chips do to the ROMs, undone at load: a port of MAME 0.289's
// (src/devices/bus/neogeo/prot_*.cpp). src/carts.c says which board needs which.

#ifndef ARQ_NEO_DECRYPT_H
#define ARQ_NEO_DECRYPT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// NEO-CMC42 (cmc50 false) or NEO-CMC50: the sprites' data and address scrambling, with the board's key.
// false when out of memory.
bool neoCmcSprites(uint8_t* c, uint32_t size, bool cmc50, unsigned key);
// The fix layer, which those boards keep at the end of the sprites' ROMs.
void neoCmcFix(const uint8_t* c, uint32_t cSize, uint8_t* s, uint32_t sSize);
// NEO-CMC50: the Z80's program, scrambled by a key made from its first 64 KB. crypt is the 512 KB as
// loaded, m the region the Z80 reads (its first 64 KB, then all of it again: 576 KB).
bool neoCmc50Sound(uint8_t* crypt, uint8_t* m);

// NEO-PCM2: the samples' address lines swapped within each `block` bytes (4, 8 or 16).
bool neoPcm2Samples(uint8_t* v, uint32_t size, unsigned block);
// The later boards' samples, scrambled further (kind 0-6); needs 16 MB.
bool neoPcm2Scramble(uint8_t* v, uint32_t size, unsigned kind);

// NEO-SMA's program, for its six boards (src/carts.c numbers them); needs 9 MB.
bool neoSmaProgram(uint8_t* p, uint32_t size, unsigned kind);
// The 2002 boards' program: its 512 KB blocks put back in order (kind 0-2).
bool neoBlocksProgram(uint8_t* p, uint32_t size, unsigned kind);
// NEO-PVC's program (kind 0-3; 4 the 2003 JAMMA PCB of game 271's).
bool neoPvcProgram(uint8_t* p, uint32_t size, unsigned kind);
// The JAMMA PCBs' scrambling on top of their chips' (MAME's neopcb.cpp): the sprites before NEO-CMC50's
// decryption, the fix layer after it, the Z80's program (game 271's) after NEO-CMC50's, and game 271's
// BIOS (host-order words). board271: game 271's PCB, else games 268 and 269's.
bool neoPcbSprites(uint8_t* c, uint32_t size, bool board271);
void neoPcbFix(uint8_t* s, uint32_t sSize, const uint8_t* c, uint32_t cSize, bool board271);
void neoPcbSound(uint8_t* m, uint32_t size);
bool neoPcbBios(uint8_t* bios, uint32_t size);
// The overlay board's program: its first 1 MB's words shuffled with the second's, and the rest moved
// down over the second; needs 6 MB.
bool neoOverlayProgram(uint8_t* p, uint32_t size);

// A bootleg board's ROMs (board 1-27, MAME's order: src/carts.h's NEO_CART_BOOT_01 on), in src/bootleg.c.
// False with the reason in problem.
struct NeoGame;
bool neoBootlegPrepare(struct NeoGame* g, unsigned board, char* problem, size_t size);

// What a bootleg board's chips answer in place of its program, put into the program once the set is
// prepared: MAME reads them through handlers, so the regions MAME's left (tests/regions.c) have none of it.
void neoBootlegFold(struct NeoGame* g);

#endif
