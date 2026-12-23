/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// TerraOnion's .neo files: one cartridge's ROMs, decrypted, after a 4 KB header.

#ifndef ARQ_NEO_NEOFILE_H
#define ARQ_NEO_NEOFILE_H

#include "sets.h"

#include <stdbool.h>

// Loads the .neo file at path into the regions a set's zip would fill, already decrypted, and works out its
// board. g->set is the MAME set whose program it has, NULL for none. False with the reason in g->problem.
bool neoFileLoad(struct NeoGame* g, const char* path);

#endif
