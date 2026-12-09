/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// zlib itself inflates (inflateMember), so miniz's stand-ins for its names are left out.
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "zip.h"
#include "sets.h"

#include <dirent.h>
#include <stdlib.h>
#include <zlib.h>
#include <string.h>
#include <strings.h>

static size_t zipRead(void* opaque, mz_uint64 offset, void* buffer, size_t n) {
	FILE* f = opaque;
	if (fseeko(f, (off_t) offset, SEEK_SET)) {
		return 0;
	}
	return fread(buffer, 1, n, f);
}

bool neoZipOpen(struct NeoZip* z, const char* path) {
	memset(z, 0, sizeof(*z));
	z->file = fopen(path, "rb");
	if (!z->file) {
		return false;
	}
	fseeko(z->file, 0, SEEK_END);
	off_t const size = ftello(z->file);
	z->zip.m_pRead = zipRead;
	z->zip.m_pIO_opaque = z->file;
	if (size <= 0 || !mz_zip_reader_init(&z->zip, (mz_uint64) size, 0)) {
		fclose(z->file);
		z->file = NULL;
		return false;
	}
	z->open = true;
	return true;
}

void neoZipClose(struct NeoZip* z) {
	if (z->open) {
		mz_zip_reader_end(&z->zip);
	}
	if (z->file) {
		fclose(z->file);
	}
	memset(z, 0, sizeof(*z));
}

bool neoZipFindIn(const char* folder, uint32_t nameCrc, char* path, size_t size) {
	DIR* d = opendir(folder);
	if (!d) {
		return false;
	}
	bool found = false;
	struct dirent* e;
	while (!found && (e = readdir(d))) {
		size_t const n = strlen(e->d_name);
		if (n > 4 && !strcasecmp(e->d_name + n - 4, ".zip") && neoNameCrc(e->d_name, n - 4) == nameCrc) {
			snprintf(path, size, "%s/%s", folder, e->d_name);
			found = true;
		}
	}
	closedir(d);
	return found;
}

bool neoZipFindBeside(const char* beside, uint32_t nameCrc, char* path, size_t size) {
	char folder[4096];
	snprintf(folder, sizeof(folder), "%s", beside);
	char* slash = strrchr(folder, '/');
	if (slash) {
		*slash = 0;
	} else {
		snprintf(folder, sizeof(folder), ".");
	}
	return neoZipFindIn(*folder ? folder : "/", nameCrc, path, size);
}

// The member with this CRC (byName false) or this name, of this size, -1 for none.
static int findOne(struct NeoZip* z, uint32_t crc, uint32_t nameCrc, uint32_t size, bool byName) {
	if (!z->open) {
		return -1;
	}
	mz_uint const count = mz_zip_reader_get_num_files(&z->zip);
	for (mz_uint i = 0; i < count; i++) {
		mz_zip_archive_file_stat st;
		if (!mz_zip_reader_file_stat(&z->zip, i, &st) || st.m_is_directory || st.m_uncomp_size != size) {
			continue;
		}
		if (!byName && st.m_crc32 == crc) {
			return (int) i;
		}
		if (byName) {
			const char* slash = strrchr(st.m_filename, '/');
			const char* base = slash ? slash + 1 : st.m_filename;
			if (neoNameCrc(base, strlen(base)) == nameCrc) {
				return (int) i;
			}
		}
	}
	return -1;
}

int neoZipFindFile(struct NeoZip* zips, int count, uint32_t crc, uint32_t nameCrc, uint32_t size, int* in, bool* renamed) {
	for (int pass = 0; pass < 2; pass++) {
		for (int z = 0; z < count; z++) {
			int const at = findOne(&zips[z], crc, nameCrc, size, pass == 1);
			if (at >= 0) {
				*in = z;
				*renamed = pass == 1;
				return at;
			}
		}
	}
	return -1;
}

// A deflated member through zlib, which inflates and checks the CRC faster than miniz: its data read
// from the file a piece at a time, after its local header. False when it couldn't be, or isn't right.
static bool inflateMember(struct NeoZip* z, const mz_zip_archive_file_stat* st, uint8_t* data, uint32_t size) {
	uint8_t header[30];
	if (zipRead(z->file, st->m_local_header_ofs, header, sizeof(header)) != sizeof(header) ||
		(header[0] | header[1] << 8 | header[2] << 16 | (uint32_t) header[3] << 24) != 0x04034b50) {
		return false;
	}
	mz_uint64 offset = st->m_local_header_ofs + sizeof(header) + (header[26] | header[27] << 8) + (header[28] | header[29] << 8);
	mz_uint64 left = st->m_comp_size;
	z_stream stream;
	memset(&stream, 0, sizeof(stream));
	if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) {
		return false;
	}
	enum { PIECE = 1 << 18 };
	uint8_t* const piece = malloc(PIECE);
	stream.next_out = data;
	stream.avail_out = size;
	int result = piece ? Z_OK : Z_MEM_ERROR;
	while (result == Z_OK && left) {
		size_t const n = left < PIECE ? (size_t) left : PIECE;
		if (zipRead(z->file, offset, piece, n) != n) {
			result = Z_DATA_ERROR;
			break;
		}
		offset += n;
		left -= n;
		stream.next_in = piece;
		stream.avail_in = (uInt) n;
		while (result == Z_OK && stream.avail_in) {
			result = inflate(&stream, Z_NO_FLUSH);
			if (result == Z_OK && !stream.avail_out && stream.avail_in) {
				result = Z_DATA_ERROR;  // more than the member's size
			}
		}
	}
	bool const ok = result == Z_STREAM_END && stream.total_out == size && crc32(0, data, size) == st->m_crc32;
	inflateEnd(&stream);
	free(piece);
	return ok;
}

uint8_t* neoZipExtract(struct NeoZip* z, int index, uint32_t size) {
	uint8_t* data = malloc(size ? size : 1);
	if (!data) {
		return NULL;
	}
	mz_zip_archive_file_stat st;
	bool const deflated = mz_zip_reader_file_stat(&z->zip, (mz_uint) index, &st) && st.m_method == MZ_DEFLATED &&
		st.m_uncomp_size == size && !st.m_is_encrypted;
	if (deflated ? !inflateMember(z, &st, data, size) : !mz_zip_reader_extract_to_mem(&z->zip, (mz_uint) index, data, size, 0)) {
		free(data);
		data = NULL;
	}
	return data;
}
