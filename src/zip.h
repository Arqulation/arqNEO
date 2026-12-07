/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Zips read in place (miniz), their members found by CRC or by name, as the set and BIOS loaders need.

#ifndef ARQ_NEO_ZIP_H
#define ARQ_NEO_ZIP_H

#include "miniz.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

struct NeoZip {
	FILE* file;
	mz_zip_archive zip;
	bool open;
};

bool neoZipOpen(struct NeoZip* z, const char* path);
void neoZipClose(struct NeoZip* z);
// The zip in folder whose name, without .zip and in any case, has this CRC (neoNameCrc), written to path.
bool neoZipFindIn(const char* folder, uint32_t nameCrc, char* path, size_t size);
// The same in the folder that holds `beside`.
bool neoZipFindBeside(const char* beside, uint32_t nameCrc, char* path, size_t size);
// The member of `size` bytes with this CRC in any of the zips; or, if none has it, the one named so
// (renamed set). Its index, and the zip it's in; -1 for none.
int neoZipFindFile(struct NeoZip* zips, int count, uint32_t crc, uint32_t nameCrc, uint32_t size, int* in, bool* renamed);
// A member's bytes, malloc'd; NULL when it couldn't be unpacked.
uint8_t* neoZipExtract(struct NeoZip* z, int index, uint32_t size);

#endif
