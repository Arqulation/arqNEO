/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// TerraOnion's .neo files: one cartridge's ROMs, decrypted, after a 4 KB header.

#ifndef ARQ_NEO_NEOFILE_H
#define ARQ_NEO_NEOFILE_H

#include "sets.h"

#include <stdbool.h>

// Loads the .neo file at path into the regions a set's zip would fill. A cartridge whose board does more
// than bank its program (by the cartridge number in the header) isn't taken yet. False with the reason
// in g->problem.
bool neoFileLoad(struct NeoGame* g, const char* path);

#endif
