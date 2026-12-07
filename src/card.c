/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * The card's size, its lines and their sense follow MAME's ng_memcard.cpp and neogeo.cpp
 * (BSD-3-Clause; see LICENSES/BSD-3-Clause-MAME.txt). */

// The memory card: 2 KB, a byte to each word at 0x800000, its bank (REG_CARDBANK) on A21-A23. The
// latch's Q2 locks it, Q3 unlocks it (both must say so for a write), and Q4 selects its data: while
// Q4 is clear it reads as 0xffff. It answers /UDS: a read or write without the upper byte reaches nothing.

#include "machine.h"

bool neoCardPresent(void) {
	return neo.cardInserted;
}

uint16_t neoCardRead(unsigned upper, uint32_t address) {
	if (!upper || !neo.cardInserted || !(neo.latch & NEO_LATCH_CARD_REGSEL)) {
		return 0xffff;
	}
	uint32_t const offset = ((uint32_t) neo.cardBank << 21) | ((address & 0x3fffff) >> 1);
	return (uint16_t) (0xff00 | neo.card[offset & 0x7ff]);
}

void neoCardWrite(unsigned upper, uint32_t address, uint16_t data) {
	if (!upper || !neo.cardInserted) {
		return;
	}
	if (!(neo.latch & NEO_LATCH_CARD_LOCK1) && (neo.latch & NEO_LATCH_CARD_UNLOCK2)) {
		uint32_t const offset = ((uint32_t) neo.cardBank << 21) | ((address & 0x3fffff) >> 1);
		neo.card[offset & 0x7ff] = (uint8_t) data;
	}
}
