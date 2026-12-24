/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// A set loaded as MAME loads it: each region made and filled, each file found in the set's zip or its
// parent's (a split set's clone holds only the files that differ), or in the zip of another set beside
// them that has the same file, and spread over its region; then what the cartridge's chips did to the
// ROMs undone (src/carts.c). A zip that isn't one of the sets, or a plain cartridge's whose files aren't
// the ones MAME lists, is loaded by its files' names as a plain cartridge (P, S, M, V and C ROMs).

#include "sets.h"
#include "crc32.h"
#include "zip.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

const char* const neoRegionNames[NEO_REGIONS] = {"P", "S", "M", "MCRYPT", "V1", "V2", "C", "BIOS", "MCU", "PLD", "HD64180"};

uint32_t neoNameCrc(const char* name, size_t n) {
	char lower[256];
	if (n > sizeof(lower)) {
		return 0;
	}
	for (size_t i = 0; i < n; i++) {
		lower[i] = (char) tolower((unsigned char) name[i]);
	}
	return arqCrc32(lower, n);
}

const struct NeoSet* neoSetByName(const char* path) {
	const char* slash = strrchr(path, '/');
	const char* base = slash ? slash + 1 : path;
	size_t n = strlen(base);
	if (n > 4 && !strcasecmp(base + n - 4, ".zip")) {
		n -= 4;
	}
	uint32_t const crc = neoNameCrc(base, n);
	for (size_t i = 0; i < NEO_SET_COUNT; i++) {
		if (neoSets[i].name == crc) {
			return &neoSets[i];
		}
	}
	return NULL;
}

struct Member {
	uint32_t crc, size;
	uint32_t name;
};

struct Members {
	struct Member* list;
	unsigned count;
};

static struct Members readMembers(const char* path) {
	struct Members m = {NULL, 0};
	struct NeoZip zip;
	memset(&zip, 0, sizeof(zip));
	if (!neoZipOpen(&zip, path)) {
		return m;
	}
	mz_uint const files = mz_zip_reader_get_num_files(&zip.zip);
	m.list = malloc((files ? files : 1) * sizeof(*m.list));
	for (mz_uint i = 0; m.list && i < files; i++) {
		mz_zip_archive_file_stat st;
		if (mz_zip_reader_file_stat(&zip.zip, i, &st) && !st.m_is_directory && st.m_uncomp_size && st.m_uncomp_size <= UINT32_MAX) {
			const char* const slash = strrchr(st.m_filename, '/');
			const char* const base = slash ? slash + 1 : st.m_filename;
			m.list[m.count++] = (struct Member) {(uint32_t) st.m_crc32, (uint32_t) st.m_uncomp_size, neoNameCrc(base, strlen(base))};
		}
	}
	neoZipClose(&zip);
	return m;
}

static bool hasFile(const struct Members* m, const struct NeoStep* s) {
	for (unsigned i = 0; i < m->count; i++) {
		if (m->list[i].crc == s->crc && m->list[i].size == s->fileSize) {
			return true;
		}
	}
	return false;
}

static bool hasNamed(const struct Members* m, const struct NeoStep* s) {
	for (unsigned i = 0; i < m->count; i++) {
		if (m->list[i].name == s->name && m->list[i].size == s->fileSize) {
			return true;
		}
	}
	return false;
}

static const struct NeoSet* setNamed(uint32_t name) {
	for (size_t i = 0; name && i < NEO_SET_COUNT; i++) {
		if (neoSets[i].name == name) {
			return &neoSets[i];
		}
	}
	return NULL;
}

static bool lists(const struct NeoSet* set, const struct NeoStep* file) {
	for (unsigned i = 0; set && i < set->count; i++) {
		const struct NeoStep* const s = &neoSteps[set->first + i];
		if (s->op == NEO_STEP_LOAD && s->crc == file->crc && s->fileSize == file->fileSize) {
			return true;
		}
	}
	return false;
}

// What a zip holds of a set's files.
struct Held {
	unsigned here;     // by their CRCs
	unsigned own;      // of those, the ones its parent hasn't
	unsigned program;  // of its own, P ROMs
	unsigned named;    // by their names alone
	unsigned lacking;  // in neither the zip nor its parent's
};

static struct Held heldOf(const struct NeoSet* set, const struct Members* zip, const char* path) {
	struct Held h = {0, 0, 0, 0, 0};
	const struct NeoSet* const parent = setNamed(set->parent);
	struct Members beside = {NULL, 0};
	bool looked = false;
	for (unsigned i = 0; i < set->count; i++) {
		const struct NeoStep* const s = &neoSteps[set->first + i];
		if (s->op != NEO_STEP_LOAD || (s->flags & NEO_ROM_NODUMP)) {
			continue;
		}
		if (hasFile(zip, s)) {
			bool const own = !lists(parent, s);
			h.here++;
			h.own += own;
			h.program += own && s->region == NEO_R_P;
			continue;
		}
		h.named += hasNamed(zip, s);
		if (set->parent && !looked) {
			char where[4096 + 256];
			looked = true;
			if (neoZipFindBeside(path, set->parent, where, sizeof(where))) {
				beside = readMembers(where);
			}
		}
		h.lacking += !hasFile(&beside, s);
	}
	free(beside.list);
	return h;
}

// The zip's files that are the set's.
static unsigned explained(const struct NeoSet* set, const struct Members* zip) {
	unsigned n = 0;
	for (unsigned i = 0; i < zip->count; i++) {
		struct NeoStep const file = {.crc = zip->list[i].crc, .fileSize = zip->list[i].size};
		n += lists(set, &file);
	}
	return n;
}

// neoSetIn; `some`: only some of the set's files are in the zip, with others that aren't the set's, and
// its name isn't the set's either.
static const struct NeoSet* setIn(const char* path, bool* some) {
	*some = false;
	struct Members zip = readMembers(path);
	const struct NeoSet* const named = neoSetByName(path);
	struct Held const of = named ? heldOf(named, &zip, path) : (struct Held) {0, 0, 0, 0, 0};
	if (of.here && (!of.lacking || of.program)) {
		free(zip.list);
		return named;
	}
	// `whole`: a set that's all there, one that every file in the zip is of before any other; then, for
	// a zip of several versions, a parent; then the one with the most files. `part`: one with files
	// missing, the most files first and then the fewest missing; its P ROM has to be there, the other
	// ROMs being the same in a hack.
	const struct NeoSet* whole = NULL;
	const struct NeoSet* part = NULL;
	struct Held wholeHeld = {0, 0, 0, 0, 0}, partHeld = {0, 0, 0, 0, 0};
	bool wholeAll = false, partAll = false;
	for (size_t i = 0; i < NEO_SET_COUNT; i++) {
		const struct NeoSet* const set = &neoSets[i];
		unsigned const files = explained(set, &zip);
		struct Held const h = files ? heldOf(set, &zip, path) : (struct Held) {0, 0, 0, 0, 0};
		if (!h.own) {
			continue;
		}
		if (!h.lacking) {
			bool const all = files == zip.count;
			bool const better = !whole || (all != wholeAll ? all : !set->parent != !whole->parent ? !set->parent : h.here > wholeHeld.here);
			if (better) {
				whole = set;
				wholeHeld = h;
				wholeAll = all;
			}
		} else if (h.program && (!part || h.here > partHeld.here || (h.here == partHeld.here && h.lacking < partHeld.lacking))) {
			part = set;
			partHeld = h;
			partAll = files == zip.count;
		}
	}
	free(zip.list);
	if (whole || of.here || of.named) {
		return whole ? whole : named;
	}
	*some = part && !partAll;
	return part;
}

const struct NeoSet* neoSetIn(const char* path) {
	bool some;
	return setIn(path, &some);
}

// A file's bytes spread over its region, `group` at a time with `skip` passed over after each.
static void spread(struct NeoRegionData* r, const struct NeoStep* s, const uint8_t* data) {
	uint32_t at = s->offset;
	uint32_t const group = s->group ? s->group : 1;
	uint32_t const stride = group + s->skip;
	if (at >= r->size) {
		return;
	}
	if (group == 1) {
		// A byte at a time (the C ROMs' halves): as many as land in the region.
		uint32_t n = s->length;
		uint32_t const fit = (r->size - at + stride - 1) / stride;
		if (n > fit) {
			n = fit;
		}
		uint8_t* const to = r->data + at;
		if (stride == 1) {
			memcpy(to, data, n);
		} else {
			for (uint32_t i = 0; i < n; i++) {
				to[(size_t) i * stride] = data[i];
			}
		}
		return;
	}
	if (!(s->flags & NEO_ROM_SWAP)) {
		// Groups in order: each copied whole, cut short at the file's end or the region's.
		for (uint32_t i = 0; i < s->length && at < r->size; i += group, at += stride) {
			uint32_t n = s->length - i < group ? s->length - i : group;
			if (n > r->size - at) {
				n = r->size - at;
			}
			memcpy(r->data + at, data + i, n);
		}
		return;
	}
	for (uint32_t i = 0; i < s->length; i += group) {
		for (uint32_t j = 0; j < group && i + j < s->length; j++) {
			uint32_t const from = i + ((s->flags & NEO_ROM_SWAP) ? group - 1 - j : j);
			if (at + j < r->size && from < s->length) {
				r->data[at + j] = data[from];
			}
		}
		at += group + s->skip;
	}
}

// MAME's 16-bit regions are big-endian and kept in the host's order; so are arqNEO's.
static void wordsToHost(struct NeoRegionData* r) {
	for (uint32_t i = 0; i + 1 < r->size; i += 2) {
		uint8_t const t = r->data[i];
		r->data[i] = r->data[i + 1];
		r->data[i + 1] = t;
	}
}

void neoGameFree(struct NeoGame* g) {
	for (int i = 0; i < NEO_REGIONS; i++) {
		free(g->region[i].data);
	}
	memset(g, 0, sizeof(*g));
}

static bool fail(struct NeoGame* g, const char* why) {
	struct NeoGame keep = *g;
	for (int i = 0; i < NEO_REGIONS; i++) {
		free(g->region[i].data);
	}
	memset(g, 0, sizeof(*g));
	g->set = keep.set;
	g->cart = keep.cart;
	if (why) {
		snprintf(g->problem, sizeof(g->problem), "%s", why);
	} else {
		memcpy(g->problem, keep.problem, sizeof(g->problem));
	}
	return false;
}

// A file that neither the set's zip nor its parent's has, from the zip of another set beside them that
// lists the same file (by its CRC and size): home-made cartridges' zips share files that way. `other`
// keeps the last such zip open, and `otherName` its set's name.
static int findElsewhere(const char* path, const struct NeoSet* set, uint32_t crc, uint32_t size, struct NeoZip* other,
	uint32_t* otherName) {
	for (size_t i = 0; i < NEO_SET_COUNT; i++) {
		const struct NeoSet* const o = &neoSets[i];
		if (o == set || o->name == set->parent) {
			continue;
		}
		bool listed = false;
		for (unsigned k = 0; k < o->count && !listed; k++) {
			const struct NeoStep* const t = &neoSteps[o->first + k];
			listed = t->op == NEO_STEP_LOAD && t->crc == crc && t->fileSize == size;
		}
		if (!listed) {
			continue;
		}
		if (*otherName != o->name) {
			neoZipClose(other);
			*otherName = 0;
			char where[4096 + 256];
			if (!neoZipFindBeside(path, o->name, where, sizeof(where)) || !neoZipOpen(other, where)) {
				continue;
			}
			*otherName = o->name;
		}
		int in = 0;
		bool renamed = false;
		int const at = neoZipFindFile(other, 1, crc, 0, size, &in, &renamed);
		if (at >= 0 && !renamed) {
			return at;
		}
	}
	return -1;
}

static bool loadListed(struct NeoGame* g, const char* path, const struct NeoSet* set) {
	memset(g, 0, sizeof(*g));
	g->set = set;
	if (!g->set) {
		snprintf(g->problem, sizeof(g->problem), "this zip isn't one of the Neo Geo sets arqNEO knows (MAME 0.289's)");
		return false;
	}
	g->cart = g->set->cart;
	// The set's zip, its parent's, and another set's with a file of theirs.
	struct NeoZip zip[3];
	memset(zip, 0, sizeof(zip));
	uint32_t otherName = 0;
	if (!neoZipOpen(&zip[0], path)) {
		return fail(g, "the zip couldn't be read");
	}
	char other[4096 + 256];
	if (g->set->parent && neoZipFindBeside(path, g->set->parent, other, sizeof(other))) {
		neoZipOpen(&zip[1], other);
	}
	int missing = 0;
	int loaded = 0;  // the set's files found, its own BIOSes aside
	char missingList[256] = "";
	bool failed = false;
	uint8_t* file = NULL;  // the last file found, which a continue or reload reads more of
	uint32_t fileSize = 0, position = 0;
	bool fileMissing = false, biosLoaded = false;
	struct NeoRegionData* region = NULL;
	for (unsigned i = 0; i < g->set->count && !failed; i++) {
		const struct NeoStep* s = &neoSteps[g->set->first + i];
		switch (s->op) {
		case NEO_STEP_REGION:
			region = &g->region[s->region];
			free(region->data);
			region->data = malloc(s->length ? s->length : 1);
			region->size = s->length;
			if (!region->data) {
				snprintf(g->problem, sizeof(g->problem), "out of memory");
				failed = true;
				break;
			}
			memset(region->data, s->flags, s->length);
			break;
		case NEO_STEP_FILL:
			if (region && s->offset <= region->size && s->length <= region->size - s->offset) {
				memset(region->data + s->offset, (int) s->crc, s->length);
			}
			break;
		case NEO_STEP_COPY: {
			const struct NeoRegionData* from = &g->region[s->flags < NEO_REGIONS ? s->flags : 0];
			if (region && from->data && s->crc <= from->size && s->length <= from->size - s->crc && s->offset <= region->size &&
				s->length <= region->size - s->offset) {
				memmove(region->data + s->offset, from->data + s->crc, s->length);
			}
			break;
		}
		case NEO_STEP_LOAD:
		case NEO_STEP_BIOS: {
			free(file);
			file = NULL;
			fileMissing = false;
			fileSize = s->fileSize;
			position = 0;
			// A set's own BIOS: MAME loads the first of its choices; arqNEO the first it finds.
			if (s->op == NEO_STEP_BIOS && biosLoaded) {
				break;
			}
			if (s->flags & NEO_ROM_NODUMP) {
				fileMissing = true;
				break;
			}
			bool renamed = false;
			int in = -1;
			int found = neoZipFindFile(zip, 2, s->crc, s->name, fileSize, &in, &renamed);
			if (found < 0) {
				found = findElsewhere(path, g->set, s->crc, fileSize, &zip[2], &otherName);
				in = 2;
			}
			if (found < 0) {
				fileMissing = true;
				if (s->op == NEO_STEP_BIOS) {
					break;
				}
				missing++;
				char one[32];
				snprintf(one, sizeof(one), "%s%08x (%u KB)", missing > 1 ? ", " : "", s->crc, fileSize / 1024);
				if (strlen(missingList) + strlen(one) < sizeof(missingList) - 4) {
					strcat(missingList, one);
				}
				break;
			}
			g->renamed += renamed;
			loaded += s->op == NEO_STEP_LOAD;
			file = neoZipExtract(&zip[in], found, fileSize);
			if (!file) {
				snprintf(g->problem, sizeof(g->problem), "a file in the zip couldn't be unpacked");
				failed = true;
				break;
			}
			if (s->flags & NEO_ROM_BADDUMP) {
				g->badDumps++;
			}
			biosLoaded |= s->op == NEO_STEP_BIOS || s->region == NEO_R_SETBIOS;
		}
			// The file's first bytes are spread as a continue spreads the next ones.
			__attribute__((fallthrough));
		case NEO_STEP_CONTINUE:
		case NEO_STEP_RELOAD:
			if (s->op == NEO_STEP_RELOAD) {
				position = 0;
			}
			if (!file || fileMissing || !region) {
				break;
			}
			if (position > fileSize || s->length > fileSize - position) {
				snprintf(g->problem, sizeof(g->problem), "the set's table reads more of a file than there is");
				failed = true;
				break;
			}
			if (s->op == NEO_STEP_BIOS) {
				// A BIOS step's offset names its choice; every choice loads at the region's start.
				struct NeoStep at = *s;
				at.offset = 0;
				spread(region, &at, file);
			} else {
				spread(region, s, file + position);
			}
			position += s->length;
			break;
		case NEO_STEP_IGNORE:
			position += s->length;
			break;
		default:
			break;
		}
	}
	free(file);
	if (!failed && g->region[NEO_R_SETBIOS].data && !biosLoaded) {
		missing++;
		snprintf(missingList + strlen(missingList), sizeof(missingList) - strlen(missingList), "%sany of the set's own BIOSes",
			missing > 1 ? ", " : "");
	}
	bool const parentFound = zip[1].open;
	neoZipClose(&zip[0]);
	neoZipClose(&zip[1]);
	neoZipClose(&zip[2]);
	if (failed) {
		return fail(g, NULL);
	}
	if (missing && !loaded && !g->renamed) {
		// Not one of its files: most likely another board's set of the same name.
		snprintf(g->problem, sizeof(g->problem),
			"none of the set's %d files are in the zip, so it may be another system's set with the same name (by CRC: %s)", missing,
			missingList);
		return fail(g, NULL);
	}
	if (missing) {
		snprintf(g->problem, sizeof(g->problem), "%d of the set's files %s missing (by CRC: %s)%s", missing, missing == 1 ? "is" : "are",
			missingList, g->set->parent && !parentFound ? "; its parent's zip wasn't found beside it" : "");
		return fail(g, NULL);
	}
	wordsToHost(&g->region[NEO_R_P]);
	wordsToHost(&g->region[NEO_R_SETBIOS]);
	char problem[256];
	if (!neoCartPrepare(g, problem, sizeof(problem))) {
		return fail(g, problem);
	}
	if (g->renamed) {
		snprintf(g->problem, sizeof(g->problem), "%d file%s found by name, with a CRC other than MAME 0.289's", g->renamed,
			g->renamed == 1 ? "" : "s");
	}
	return true;
}

// A file's part in a cartridge by its name: P, S, M, V or C and its number, as the extension has it
// (316-c1.c2 is C2) or the name's end before an extension that doesn't (game-p1.bin is P1). 0 for none.
static char filePart(const char* path, unsigned* number) {
	const char* slash = strrchr(path, '/');
	const char* name = slash ? slash + 1 : path;
	const char* dot = strrchr(name, '.');
	for (int pass = 0; pass < 2; pass++) {
		// First the extension; then the name without it.
		const char* start = pass == 0 ? (dot ? dot + 1 : NULL) : name;
		const char* end = pass == 0 ? (dot ? name + strlen(name) : NULL) : (dot ? dot : name + strlen(name));
		if (!start || end <= start) {
			continue;
		}
		const char* digits = end;
		while (digits > start && isdigit((unsigned char) digits[-1])) {
			digits--;
		}
		if (digits == end || digits - 1 < start || end - digits > 3) {
			continue;
		}
		char const part = (char) tolower((unsigned char) digits[-1]);
		bool const alone = digits - 1 == start || !isalnum((unsigned char) digits[-2]);
		if (strchr("pcsmv", part) && alone) {
			*number = (unsigned) strtoul(digits, NULL, 10);
			return part;
		}
	}
	return 0;
}

struct LooseFile {
	char part;
	unsigned number;
	int index;
	uint32_t size;
};

static int byPart(const void* a, const void* b) {
	const struct LooseFile* x = a;
	const struct LooseFile* y = b;
	if (x->part != y->part) {
		return x->part < y->part ? -1 : 1;
	}
	return x->number < y->number ? -1 : x->number > y->number;
}

// A plain cartridge's files by their names: the P ROMs one after another (as MAME's software list loads
// them, each word's bytes swapped), the S ROM, the M ROM (its first 64 KB again after itself, as MAME's
// slot lays it out), the V ROMs one after another, and the C ROMs in pairs, each pair's bytes taken in
// turn.
static bool loadLoose(struct NeoGame* g, const char* path) {
	memset(g, 0, sizeof(*g));
	g->cart = NEO_CART_ROM;
	struct NeoZip zip;
	memset(&zip, 0, sizeof(zip));
	if (!neoZipOpen(&zip, path)) {
		return fail(g, "the zip couldn't be read");
	}
	struct LooseFile files[64];
	int count = 0;
	mz_uint const members = mz_zip_reader_get_num_files(&zip.zip);
	for (mz_uint i = 0; i < members && count < 64; i++) {
		mz_zip_archive_file_stat st;
		unsigned number = 0;
		if (!mz_zip_reader_file_stat(&zip.zip, i, &st) || st.m_is_directory || !st.m_uncomp_size || st.m_uncomp_size > NEO_PART_MAX) {
			continue;
		}
		char const part = filePart(st.m_filename, &number);
		if (part) {
			files[count++] = (struct LooseFile) {part, number, (int) i, (uint32_t) st.m_uncomp_size};
		}
	}
	qsort(files, (size_t) count, sizeof(files[0]), byPart);
	// Each kind's files summed in 64 bits (64 files of up to 128 MB don't fit in 32), and no kind more
	// than 128 MB, the most any cartridge has (the C ROMs, a sprite's number being 20 bits): so every
	// size and place below fits in 32 bits.
	uint64_t sum[128] = {0};
	int cFiles = 0;
	for (int i = 0; i < count; i++) {
		sum[(unsigned char) files[i].part] += files[i].size;
		cFiles += files[i].part == 'c';
	}
	if (!sum['p'] || !sum['m'] || !sum['c'] || cFiles % 2) {
		neoZipClose(&zip);
		return fail(g, "its files aren't a Neo Geo cartridge's (by their names: P, M and pairs of C ROMs, with S and V)");
	}
	uint32_t total[128] = {0};
	for (int k = 0; k < 128; k++) {
		if (sum[k] > NEO_PART_MAX) {
			neoZipClose(&zip);
			return fail(g, "its files are more than a Neo Geo cartridge holds (over 128 MB of one kind)");
		}
		total[k] = (uint32_t) sum[k];
	}
	static const struct {
		char part;
		int region;
		uint32_t extra;
	} parts[] = {{'p', NEO_R_P, 0}, {'s', NEO_R_S, 0}, {'m', NEO_R_M, 0x10000}, {'v', NEO_R_V1, 0}, {'c', NEO_R_C, 0}};
	for (size_t k = 0; k < sizeof(parts) / sizeof(parts[0]); k++) {
		uint32_t const size = total[(unsigned char) parts[k].part] ? total[(unsigned char) parts[k].part] : 0x20000;  // no S ROM: an empty one
		struct NeoRegionData* r = &g->region[parts[k].region];
		r->data = calloc(1, size + parts[k].extra);
		r->size = size + parts[k].extra;
		if (!r->data) {
			neoZipClose(&zip);
			return fail(g, "out of memory");
		}
	}
	uint32_t at[128] = {0};
	int cTaken = 0;
	for (int i = 0; i < count; i++) {
		struct LooseFile const* f = &files[i];
		uint8_t* data = neoZipExtract(&zip, f->index, f->size);
		if (!data) {
			neoZipClose(&zip);
			return fail(g, "a file in the zip couldn't be unpacked");
		}
		unsigned char const part = (unsigned char) f->part;
		if (part == 'c') {
			// The C ROMs in pairs (C1 and C2, C3 and C4...): a pair's first file on the even bytes, its
			// second on the odd ones.
			bool const second = cTaken % 2;
			if (second && f->size != files[i - 1].size) {
				free(data);
				neoZipClose(&zip);
				return fail(g, "a pair of its C ROMs aren't the same size");
			}
			struct NeoRegionData* r = &g->region[NEO_R_C];
			for (uint32_t j = 0; j < f->size && at['c'] + 2 * j + second < r->size; j++) {
				r->data[at['c'] + 2 * j + second] = data[j];
			}
			if (second) {
				at['c'] += 2 * f->size;
			}
			cTaken++;
		} else {
			int const region = part == 'p' ? NEO_R_P : part == 's' ? NEO_R_S : part == 'm' ? NEO_R_M : NEO_R_V1;
			struct NeoRegionData* r = &g->region[region];
			if (at[part] + f->size <= r->size) {
				memcpy(r->data + at[part], data, f->size);
			}
			if (part == 'p') {
				for (uint32_t j = at[part]; j + 1 < at[part] + f->size && j + 1 < r->size; j += 2) {
					uint8_t const t = r->data[j];
					r->data[j] = r->data[j + 1];
					r->data[j + 1] = t;
				}
			}
			at[part] += f->size;
		}
		free(data);
	}
	neoZipClose(&zip);
	// The M ROM's first 64 KB again after itself.
	struct NeoRegionData* m = &g->region[NEO_R_M];
	memmove(m->data + 0x10000, m->data, m->size - 0x10000);
	wordsToHost(&g->region[NEO_R_P]);
	char problem[256];
	if (!neoCartPrepare(g, problem, sizeof(problem))) {
		return fail(g, problem);
	}
	return true;
}

// Whether a cartridge loaded by its files' names has the regions the set's table makes, each its size:
// the same cartridge in another version, not a set with files missing.
static bool sameShape(const struct NeoGame* g, const struct NeoSet* set) {
	static const int regions[] = {NEO_R_P, NEO_R_S, NEO_R_M, NEO_R_V1, NEO_R_C};
	for (size_t k = 0; k < sizeof(regions) / sizeof(regions[0]); k++) {
		uint32_t listed = 0;
		for (unsigned i = 0; i < set->count; i++) {
			const struct NeoStep* const t = &neoSteps[set->first + i];
			if (t->op == NEO_STEP_REGION && t->region == regions[k]) {
				listed = t->length;
			}
		}
		if (listed != g->region[regions[k]].size) {
			return false;
		}
	}
	return true;
}

bool neoGameLoad(struct NeoGame* g, const char* path) {
	// A zip with some of a set's files, others besides and a name that isn't the set's may be a hack of it: it
	// isn't loaded as the set, whose other files could be in the zips beside it.
	bool some;
	const struct NeoSet* const in = setIn(path, &some);
	const struct NeoSet* const set = in && !some ? in : neoSetByName(path);
	if (loadListed(g, path, set)) {
		return true;
	}
	// A set arqNEO doesn't know, or a plain cartridge's whose files aren't MAME's (another version of a
	// home-made one): its files by their names. A set with a board of its own isn't tried so.
	if (set && set->cart != NEO_CART_ROM) {
		return false;
	}
	char listed[sizeof(g->problem)];
	memcpy(listed, g->problem, sizeof(listed));
	if (loadLoose(g, path) && (!set || sameShape(g, set))) {
		g->set = set;
		snprintf(g->problem, sizeof(g->problem), "%s: loaded by its files' names as a plain cartridge",
			set ? "its files aren't the ones MAME 0.289 lists for the set" : "not one of MAME 0.289's sets");
		return true;
	}
	if (set) {
		neoGameFree(g);
		g->set = set;
		g->cart = set->cart;
		memcpy(g->problem, listed, sizeof(listed));
	} else {
		char why[sizeof(g->problem)];
		memcpy(why, g->problem, sizeof(why));
		snprintf(g->problem, sizeof(g->problem), "%s, and %.380s",
			some ? "this zip has only some of the files of a Neo Geo set arqNEO knows (MAME 0.289's)"
				 : "this zip isn't one of the Neo Geo sets arqNEO knows (MAME 0.289's)", why);
	}
	return false;
}
