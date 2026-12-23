/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The cabinet's displays drawn over the picture: the two credits displays (MV-LED boards, two 7-segment
// digits each, driven by BCD decoders) and, on a multi-slot board, the number of the marquee's lit panel.

#include "machine.h"
#include "neo.h"

enum { DIGIT_W = 7, DIGIT_H = 11, GAP = 2, PAD = 2, MARGIN = 4 };

static const uint32_t litColour = 0xffff3020, darkColour = 0xff301008, backColour = 0xff100404;

static void block(unsigned x, unsigned y, unsigned w, unsigned h, uint32_t colour) {
	for (unsigned j = y; j < y + h && j < NEO_VIDEO_HEIGHT; j++) {
		for (unsigned i = x; i < x + w && i < NEO_VIDEO_WIDTH; i++) {
			neoVideo[j * NEO_VIDEO_WIDTH + i] = colour;
		}
	}
}

static void digit(unsigned x, unsigned y, unsigned value) {
	// Segments a to g, bits 0 to 6; past 9 none.
	static const uint8_t segments[10] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};
	static const struct { uint8_t x, y, w, h; } at[7] = {
		{1, 0, 5, 1}, {6, 1, 1, 4}, {6, 6, 1, 4}, {1, 10, 5, 1}, {0, 6, 1, 4}, {0, 1, 1, 4}, {1, 5, 5, 1},
	};
	unsigned const on = value < 10 ? segments[value] : 0;
	for (unsigned s = 0; s < 7; s++) {
		block(x + at[s].x, y + at[s].y, at[s].w, at[s].h, (on >> s) & 1 ? litColour : darkColour);
	}
}

static void number(unsigned x, unsigned y, unsigned value, unsigned digits) {
	block(x, y, 2 * PAD + digits * DIGIT_W + (digits - 1) * GAP, 2 * PAD + DIGIT_H, backColour);
	for (unsigned d = 0; d < digits; d++) {
		digit(x + PAD + d * (DIGIT_W + GAP), y + PAD, (value >> (4 * (digits - 1 - d))) & 15);
	}
}

void neoDrawDisplays(unsigned sides, unsigned lines) {
	uint8_t v[NEO_DISPLAYS];
	if (!neoDisplays(v)) {
		return;
	}
	neoPictureFence();  // the picture's own lines first
	unsigned const wide = 2 * PAD + 2 * DIGIT_W + GAP, y = NEO_VIDEO_HEIGHT - lines - MARGIN - DIGIT_H - 2 * PAD;
	number(sides + MARGIN, y, v[NEO_DISPLAY_CREDITS1], 2);
	number(NEO_VIDEO_WIDTH - sides - MARGIN - wide, y, v[NEO_DISPLAY_CREDITS2], 2);
	if (neoSlots() > 1) {
		number((NEO_VIDEO_WIDTH - 2 * PAD - DIGIT_W) / 2, y, v[NEO_DISPLAY_MARQUEE] & 15, 1);
	}
}
