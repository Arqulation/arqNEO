/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// High scores kept from one session to the next, as MAME's hiscore plugin keeps them: hiscore.dat in the
// system folder says where a game keeps its table in the 68000's memory, and the table is written to
// <game>.hi in the save folder, in MAME's own format.

#pragma once

#include <stdbool.h>
#include <stdint.h>

// Reads hiscore.dat for a set (by neoNameCrc of its name) and remembers where its .hi file goes. Without
// an entry for the set, or one in memory the core does not reach, high scores stay off.
void hiscoreStart(const char* systemFolder, const char* saveFolder, const char* gamePath, uint32_t setName);
// After each frame: once the game has written its own table, puts back the one saved.
void hiscoreFrame(void);
// At a reset: waits for the game's own table again.
void hiscoreReset(void);
// Writes the table, if the game got as far as writing its own, and forgets the set.
void hiscoreStop(void);
