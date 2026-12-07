/* Copyright (c) 2026 Magnominus
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What arqNEO adds to the shared app (app-hooks.h has what each hook is for).

#include "app-hooks.h"
#include "rc_consoles.h"

// RetroAchievements files the Neo Geo's cartridges under Arcade.
static uint32_t cheevosConsole(const uint8_t* data, size_t size) {
	(void) data;
	(void) size;
	return RC_CONSOLE_ARCADE;
}

const struct AppHooks appHooks = {
	.cheevosConsole = cheevosConsole,
};
