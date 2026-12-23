/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What each board's chips do to the ROMs, undone at load, as MAME 0.289's cartridge devices do it
// (src/devices/bus/neogeo/*.cpp, their decrypt_all): the constants are each board's, the algorithms
// src/decrypt.c's.

#include "carts.h"
#include "decrypt.h"
#include "sets.h"

#include <stdio.h>

enum Program { PROGRAM_NONE, PROGRAM_SMA, PROGRAM_BLOCKS, PROGRAM_PVC, PROGRAM_OVERLAY };

struct Board {
	const char* chip;  // for messages
	uint16_t number;   // the cartridge (NGH) number the board was made for, 0 for none
	uint8_t sprites;   // 42 or 50: NEO-CMC42 or NEO-CMC50 encrypted sprites; 0 for none
	uint8_t key;       // the sprites' key
	bool sound;        // the Z80's program scrambled (NEO-CMC50)
	bool fix;          // the fix layer kept at the end of the sprites
	uint8_t samples;   // NEO-PCM2: the samples' address lines swapped in blocks of this many bytes; 0 for none
	int8_t scramble;   // the samples scrambled further, this kind; -1 for none
	uint8_t program, programKind;
	bool bootleg;
	uint8_t pcb;       // a JAMMA PCB's scrambling on top: PCB_NONE, PCB_DUAL (games 268, 269, two BIOSes) or PCB_271
};

enum { PCB_NONE, PCB_DUAL, PCB_271 };

#define PLAIN(chip, number) {chip, number, 0, 0, false, false, 0, -1, PROGRAM_NONE, 0, false, PCB_NONE}
#define CMC42(number, key) {"NEO-CMC42", number, 42, key, false, true, 0, -1, PROGRAM_NONE, 0, false, PCB_NONE}
#define CMC50(number, key) {"NEO-CMC50", number, 50, key, true, true, 0, -1, PROGRAM_NONE, 0, false, PCB_NONE}
#define SMA(number, cmc, key, kind) {"NEO-SMA", number, cmc, key, cmc == 50, true, 0, -1, PROGRAM_SMA, kind, false, PCB_NONE}
#define PCM2(number, key, block, fix) {"NEO-PCM2", number, 50, key, true, fix, block, -1, PROGRAM_NONE, 0, false, PCB_NONE}
#define K2K2(number, key, kind, swap, fix) {"NEO-PCM2", number, 50, key, true, fix, 0, swap, PROGRAM_BLOCKS, kind, false, PCB_NONE}
#define PVC(number, key, kind, swap) {"NEO-PVC", number, 50, key, true, true, 0, swap, PROGRAM_PVC, kind, false, PCB_NONE}
#define PCB(number, key, kind, swap, pcb) {"NEO-PVC on a JAMMA PCB", number, 50, key, true, true, 0, swap, PROGRAM_PVC, kind, false, pcb}
#define BOOT {"a bootleg board", 0, 0, 0, false, false, 0, -1, PROGRAM_NONE, 0, true, PCB_NONE}

static const struct Board boards[NEO_CARTS] = {
	[NEO_CART_ROM] = PLAIN("plain ROMs", 0),
	[NEO_CART_ROM_RAM] = PLAIN("plain ROMs and battery RAM", 0),
	[NEO_CART_CT0] = PLAIN("PRO-CT0", 0),
	[NEO_CART_OVERLAY_242] = {"the overlay board", 242, 0, 0, false, false, 0, -1, PROGRAM_OVERLAY, 0, false, PCB_NONE},
	[NEO_CART_CHALLENGE_250] = PLAIN("the challenge board", 250),
	[NEO_CART_CMC42_070] = CMC42(70, 0xbd),
	[NEO_CART_CMC42_256] = CMC42(256, 0xad),
	[NEO_CART_CMC42_252] = CMC42(252, 0x07),
	[NEO_CART_CMC42_254] = CMC42(254, 0x05),
	[NEO_CART_CMC42_255] = CMC42(255, 0x9f),
	[NEO_CART_CMC42_259] = CMC42(259, 0xf8),
	[NEO_CART_CMC42_260] = CMC42(260, 0xff),
	[NEO_CART_CMC42_261] = CMC42(261, 0xfe),
	[NEO_CART_CMC42_152] = CMC42(152, 0x00),
	[NEO_CART_CMC50_262] = CMC50(262, 0x1e),
	[NEO_CART_CMC50_257] = CMC50(257, 0x00),
	[NEO_CART_CMC50_008] = CMC50(8, 0xac),
	[NEO_CART_SMA_251] = SMA(251, 42, 0x00, 0),
	[NEO_CART_SMA_253] = SMA(253, 42, 0x06, 1),
	[NEO_CART_SMA_253_AES] = SMA(253, 42, 0x06, 2),
	[NEO_CART_SMA_256] = SMA(256, 42, 0xad, 3),
	[NEO_CART_SMA_256_ALT] = SMA(256, 42, 0xad, 4),
	[NEO_CART_SMA_257] = SMA(257, 50, 0x00, 5),
	[NEO_CART_PCM2_263] = PCM2(263, 0x31, 8, true),
	[NEO_CART_PCM2_264] = PCM2(264, 0x3f, 16, true),
	[NEO_CART_PCM2_267] = PCM2(267, 0x2e, 4, true),
	[NEO_CART_PCM2_263_S1] = PCM2(263, 0x31, 8, false),
	[NEO_CART_K2K2_265] = K2K2(265, 0xec, 0, 0, true),
	[NEO_CART_K2K2_266] = K2K2(266, 0x6a, 0, 1, true),
	[NEO_CART_K2K2_270] = K2K2(270, 0x0f, 1, 4, true),
	[NEO_CART_K2K2_272] = K2K2(272, 0x0d, 2, 6, true),
	[NEO_CART_K2K2_265_S1] = K2K2(265, 0xec, 0, 0, false),
	[NEO_CART_PVC_268] = PVC(268, 0x19, 0, 2),
	[NEO_CART_PVC_269] = PVC(269, 0x57, 1, 3),
	[NEO_CART_PVC_271] = PVC(271, 0x9d, 2, 5),
	[NEO_CART_PVC_271_AES] = PVC(271, 0x9d, 3, 5),
	[NEO_CART_BOOT_01] = BOOT, [NEO_CART_BOOT_02] = BOOT, [NEO_CART_BOOT_03] = BOOT, [NEO_CART_BOOT_04] = BOOT,
	[NEO_CART_BOOT_05] = BOOT, [NEO_CART_BOOT_06] = BOOT, [NEO_CART_BOOT_07] = BOOT, [NEO_CART_BOOT_08] = BOOT,
	[NEO_CART_BOOT_09] = BOOT, [NEO_CART_BOOT_10] = BOOT, [NEO_CART_BOOT_11] = BOOT, [NEO_CART_BOOT_12] = BOOT,
	[NEO_CART_BOOT_13] = BOOT, [NEO_CART_BOOT_14] = BOOT, [NEO_CART_BOOT_15] = BOOT, [NEO_CART_BOOT_16] = BOOT,
	[NEO_CART_BOOT_17] = BOOT, [NEO_CART_BOOT_18] = BOOT, [NEO_CART_BOOT_19] = BOOT, [NEO_CART_BOOT_20] = BOOT,
	[NEO_CART_BOOT_21] = BOOT, [NEO_CART_BOOT_22] = BOOT, [NEO_CART_BOOT_23] = BOOT, [NEO_CART_BOOT_24] = BOOT,
	[NEO_CART_BOOT_25] = BOOT, [NEO_CART_BOOT_26] = BOOT, [NEO_CART_BOOT_27] = BOOT,
	[NEO_CART_PCB_268] = PCB(268, 0x19, 0, 2, PCB_DUAL),
	[NEO_CART_PCB_269] = PCB(269, 0x57, 1, 3, PCB_DUAL),
	[NEO_CART_PCB_271] = PCB(271, 0x9d, 4, 5, PCB_271),
};

struct NeoCartChips neoCartChips(int cart) {
	struct NeoCartChips c = {NEO_IO_BANK, 0, NEO_FIX_BANKS_NONE, false};
	if (cart < 0 || cart >= NEO_CARTS) {
		return c;
	}
	const struct Board* b = &boards[cart];
	if (b->program == PROGRAM_SMA) {
		c.io = NEO_IO_SMA;
		c.kind = b->programKind;
	} else if (b->program == PROGRAM_PVC) {
		c.io = NEO_IO_PVC;
		c.kind = b->programKind;
	}
	switch (cart) {
	case NEO_CART_ROM_RAM: c.io = NEO_IO_RAM_PANEL, c.battery = true; break;
	case NEO_CART_CMC50_008: c.io = NEO_IO_RAM, c.battery = true; break;
	case NEO_CART_CT0: c.io = NEO_IO_CT0; break;
	case NEO_CART_OVERLAY_242: c.io = NEO_IO_OVERLAY; break;
	case NEO_CART_CHALLENGE_250: c.io = NEO_IO_CHALLENGE; break;
	case NEO_CART_BOOT_01: case NEO_CART_BOOT_02: c.io = NEO_IO_BOOT01; break;
	case NEO_CART_BOOT_05: case NEO_CART_BOOT_08: c.io = NEO_IO_PVC; break;
	case NEO_CART_BOOT_12: case NEO_CART_BOOT_14: c.io = NEO_IO_BOOT12; break;
	case NEO_CART_BOOT_13: c.io = NEO_IO_BOOT13; break;
	case NEO_CART_BOOT_23: c.io = NEO_IO_BOOT23; break;
	case NEO_CART_BOOT_26: c.io = NEO_IO_BOOT26; break;
	case NEO_CART_BOOT_27: c.io = NEO_IO_BOOT27; break;
	default: break;
	}
	// The fix layer's banks: by rows of tiles (MAME's first kind), or by cells (its second).
	switch (cart) {
	case NEO_CART_CMC42_070: case NEO_CART_CMC42_256: case NEO_CART_CMC42_252: case NEO_CART_CMC42_254:
	case NEO_CART_CMC42_255: case NEO_CART_CMC42_259: case NEO_CART_CMC42_260: case NEO_CART_CMC42_261:
	case NEO_CART_CMC42_152: case NEO_CART_CMC50_262: case NEO_CART_CMC50_008:
	case NEO_CART_SMA_251: case NEO_CART_SMA_253: case NEO_CART_SMA_253_AES: case NEO_CART_SMA_256:
	case NEO_CART_SMA_256_ALT: case NEO_CART_PCM2_263: case NEO_CART_PCM2_264: case NEO_CART_PCM2_267:
	case NEO_CART_K2K2_270: case NEO_CART_K2K2_272: case NEO_CART_PVC_268: case NEO_CART_BOOT_23:
		c.fixBanks = NEO_FIX_BANKS_ROWS;
		break;
	case NEO_CART_CMC50_257: case NEO_CART_SMA_257: case NEO_CART_K2K2_266: case NEO_CART_PVC_269:
	case NEO_CART_PVC_271: case NEO_CART_PVC_271_AES: case NEO_CART_BOOT_04:
	case NEO_CART_PCB_268: case NEO_CART_PCB_269: case NEO_CART_PCB_271:
		c.fixBanks = NEO_FIX_BANKS_CELLS;
		break;
	default:
		break;
	}
	return c;
}

const char* neoCartName(int cart, char* text, size_t size) {
	if (cart < 0 || cart >= NEO_CARTS) {
		snprintf(text, size, "an unknown board");
	} else if (boards[cart].bootleg) {
		snprintf(text, size, "a bootleg board (BOOT_%02d)", cart - NEO_CART_BOOT_01 + 1);
	} else if (boards[cart].pcb) {
		snprintf(text, size, "%s (game %03u)", boards[cart].chip, boards[cart].number);
	} else if (boards[cart].number) {
		snprintf(text, size, "%s (cartridge %03u)", boards[cart].chip, boards[cart].number);
	} else {
		snprintf(text, size, "%s", boards[cart].chip);
	}
	return text;
}

static bool need(struct NeoGame* g, int region, uint32_t size, char* problem, size_t n) {
	if (g->region[region].data && g->region[region].size >= size) {
		return true;
	}
	snprintf(problem, n, "the board needs a %s region of %u KB or more, and the set's has %u KB", neoRegionNames[region], size / 1024,
		g->region[region].data ? g->region[region].size / 1024 : 0);
	return false;
}

bool neoCartPrepare(struct NeoGame* g, char* problem, size_t n) {
	*problem = 0;
	if (g->cart >= NEO_CARTS) {
		snprintf(problem, n, "the set's board isn't one arqNEO knows");
		return false;
	}
	const struct Board* b = &boards[g->cart];
	if (b->bootleg) {
		bool const ok = neoBootlegPrepare(g, (unsigned) (g->cart - NEO_CART_BOOT_01 + 1), problem, n);
		if (!ok && !*problem) {
			char name[64];
			snprintf(problem, n, "%s's ROMs couldn't be decrypted (out of memory)", neoCartName(g->cart, name, sizeof(name)));
		}
		return ok;
	}
	struct NeoRegionData* p = &g->region[NEO_R_P];
	bool ok = true;
	switch (b->program) {
	case PROGRAM_SMA: ok = need(g, NEO_R_P, 0x900000, problem, n) && neoSmaProgram(p->data, p->size, b->programKind); break;
	case PROGRAM_BLOCKS: ok = need(g, NEO_R_P, 0x100000, problem, n) && neoBlocksProgram(p->data, p->size, b->programKind); break;
	case PROGRAM_PVC: ok = need(g, NEO_R_P, 0x800000, problem, n) && neoPvcProgram(p->data, p->size, b->programKind); break;
	case PROGRAM_OVERLAY: ok = need(g, NEO_R_P, 0x600000, problem, n) && neoOverlayProgram(p->data, p->size); break;
	default: break;
	}
	struct NeoRegionData* c = &g->region[NEO_R_C];
	if (ok && b->pcb) {
		ok = need(g, NEO_R_C, 4, problem, n) && neoPcbSprites(c->data, c->size, b->pcb == PCB_271);
	}
	if (ok && b->pcb == PCB_271) {
		ok = need(g, NEO_R_SETBIOS, 0x80000, problem, n) && neoPcbBios(g->region[NEO_R_SETBIOS].data, g->region[NEO_R_SETBIOS].size);
	}
	if (ok && b->sprites) {
		ok = need(g, NEO_R_C, 4, problem, n) && neoCmcSprites(c->data, c->size, b->sprites == 50, b->key);
	}
	if (ok && b->sound) {
		ok = need(g, NEO_R_MCRYPT, 0x80000, problem, n) && need(g, NEO_R_M, 0x90000, problem, n) &&
			neoCmc50Sound(g->region[NEO_R_MCRYPT].data, g->region[NEO_R_M].data);
	}
	if (ok && b->pcb == PCB_271) {
		neoPcbSound(g->region[NEO_R_M].data, 0x90000);
	}
	if (ok && b->fix) {
		struct NeoRegionData* s = &g->region[NEO_R_S];
		ok = need(g, NEO_R_S, 1, problem, n) && need(g, NEO_R_C, s->size, problem, n);
		if (ok) {
			neoCmcFix(c->data, c->size, s->data, s->size);
			if (b->pcb) {
				neoPcbFix(s->data, s->size, c->data, c->size, b->pcb == PCB_271);
			}
		}
	}
	struct NeoRegionData* v = &g->region[NEO_R_V1];
	if (ok && b->samples) {
		ok = need(g, NEO_R_V1, b->samples, problem, n) && neoPcm2Samples(v->data, v->size, b->samples);
	}
	if (ok && b->scramble >= 0) {
		ok = need(g, NEO_R_V1, 0x1000000, problem, n) && neoPcm2Scramble(v->data, v->size, (unsigned) b->scramble);
	}
	if (!ok && !*problem) {
		char name[64];
		snprintf(problem, n, "%s's ROMs couldn't be decrypted (out of memory, or regions of sizes it doesn't have)",
			neoCartName(g->cart, name, sizeof(name)));
	}
	return ok;
}
