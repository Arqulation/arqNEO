/* Copyright (c) 2026 Magnominus
 * Copyright (c) 2026 Romain Tisserand
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * The CD system's registers, its DMA modes, the LC8951, the drive's link and commands, and their timing
 * follow Geolith's geo_cd.c and geo_lc8951.c (Romain Tisserand, BSD-3-Clause; see
 * LICENSES/BSD-3-Clause-Geolith.txt). Where MAME's neogeocd.cpp (BSD-3-Clause; see
 * LICENSES/BSD-3-Clause-MAME.txt) has it otherwise, docs/OPEN-QUESTIONS.md says which is followed. */

// The Neo Geo CD: an AES's board (the 68000, the Z80, the LSPC, the YM2610) with RAM where the
// cartridge was, loaded from the disc. The 68000's map:
//   0x000000 2 MB of program RAM (its first 128 bytes the BIOS's vectors until the latch picks RAM's)
//   0x200000 nothing
//   0x300000 the AES's ports, the system latch, the LSPC (src/neo.c)
//   0x400000 the palette
//   0x800000 8 KB of battery-backed RAM on the odd bytes (the internal memory card), mirrored
//   0xc00000 the BIOS (512 KB)
//   0xe00000 a window onto the sprites' RAM (4 MB, 16-bit), the samples' (1 MB), the Z80's (64 KB) or the
//            fix layer's (128 KB) (the last three on the odd bytes), picked by REG_TRANSAREA; the 68000
//            reaches each only while it holds that RAM's bus
//   0xff0000 the CD system's registers (repeated every 512 bytes from 0xf00000)
//
// The BIOS loads the disc's files through the CD controller, an LC8951: the drive's sectors go into its
// 64 KB buffer, and the DMA controller moves each to its RAM. It talks to the drive (its own
// microcontroller) by 5-byte packets sent and answered a nibble at a time. The drive's clock: a sector
// every 1/75 s while it plays (1/150 s reading data on the CDZ), and a tick every 1/64 s when it doesn't;
// each tick brings the communication interrupt, each data sector the decoder's. CD audio goes from the
// drive to the mixer through a ring here, at 44.1 kHz on the board's own clock, and is added to the
// YM2610's samples at its weight in the board's mix (neoCdMixAudio).
//
// Interrupts are vectored, not autovectored as on the cartridge boards: the vertical blank comes on
// level 1 through vector 26, the timer (and the cold boot's) on level 3 through vector 25, and the CD's
// two on level 2 through vectors 21 (the decoder) and 22 (the drive). Each comes once: the 68000's
// acknowledge takes it, and it doesn't come again until it happens again.

#include "disc.h"
#include "machine.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

struct NeoCd neoCd;
void (*neoCdTrace)(uint64_t clock, const uint8_t* command, const uint8_t* response);

// What the board is (set at load, not saved), and how much faster than its drive data is read (the
// frontend's choice, not saved)
static int model = NEO_CD_Z;
static int region = NEO_REGION_USA;
static unsigned speed = 1;

// The disc: its tracks (1-based), from its table of contents
static struct Disc* disc;
static int firstTrack, lastTrack;
static uint32_t trackStart[101];
static bool trackAudio[101];
static uint32_t leadout;

enum {
	STATUS_IDLE = 0x00, STATUS_PLAY = 0x10, STATUS_SEEK = 0x20, STATUS_SCAN = 0x30, STATUS_PAUSE = 0x40,
	STATUS_STOP = 0x90, STATUS_END = 0xc0,
};
// The LC8951's bits (IFSTAT's are active low)
enum { IFSTAT_DECI = 0x20, IFSTAT_DTEI = 0x40, IFSTAT_DTBSY = 0x08 };
enum { IFCTRL_DECIEN = 0x20, IFCTRL_DOUTEN = 0x02 };
enum { CTRL0_DECEN = 0x80, CTRL0_AUTORQ = 0x10 };
enum { CTRL1_MODRQ = 0x08, CTRL1_FORMRQ = 0x04, CTRL1_SHDREN = 0x01 };
enum { SOURCE_DECODER = 1, SOURCE_DRIVE = 2 };

enum {
	TICK_IDLE = 24000000 / 64,
	TICK_1X = 24000000 / 75,
	TICK_2X = 24000000 / 150,
	SECTOR_SAMPLES = 588,
	// CD audio's samples (44.1 kHz) are master clock * 441 / 240000; the mixer plays sample k this many
	// after the drive put it in, two sectors, so every sample it needs is in
	AUDIO_LATENCY = 2 * SECTOR_SAMPLES,
	TAPS = 16,
	PHASES = 256,
	// CD audio's weight, of 1024: the YM2610's DAC's 0.98, by the front loader's mix (CD-ANA-2: 10 kΩ from
	// the YM3016, 13 kΩ from the CD's DAC, an LC78815) and the DACs' swings at full scale in their
	// datasheets: 3.3 V peak to peak from the LC78815 at 5 V, 2.5 V (half its supply) from the YM3016.
	// 0.98 * 3.3 / 2.5 * 10 / 13 = 0.995.
	CD_LEVEL = 1019,
};

static inline uint8_t toBcd(unsigned v) {
	return (uint8_t) ((v / 10) << 4 | (v % 10));
}

static inline unsigned fromBcd(uint8_t v) {
	return (v >> 4) * 10 + (v & 15);
}

// A disc sector as minutes, seconds and frames (BCD), the 2 seconds before track 1 counted.
static void toMsf(uint32_t lba, uint8_t msf[3]) {
	uint32_t const a = lba + 150;
	msf[0] = toBcd(a / 4500);
	msf[1] = toBcd((a / 75) % 60);
	msf[2] = toBcd(a % 75);
}

static uint32_t fromMsf(const uint8_t* msf) {
	uint32_t const a = fromBcd(msf[0]) * 4500 + fromBcd(msf[1]) * 75 + fromBcd(msf[2]);
	return a >= 150 ? a - 150 : a;
}

// The track a sector is in: the last that starts at or before it.
static int trackOf(uint32_t lba) {
	for (int t = lastTrack; t > firstTrack; t--) {
		if (lba >= trackStart[t]) {
			return t;
		}
	}
	return firstTrack;
}

static bool isAudio(int track) {
	return track >= firstTrack && track <= lastTrack && trackAudio[track];
}

// Loading

bool neoCdOpen(const char* path, char* problem, size_t size) {
	neoCdClose();
	disc = discOpen(path);
	if (!disc) {
		snprintf(problem, size, "the disc image couldn't be read");
		return false;
	}
	struct Toc toc;
	memset(&toc, 0, sizeof(toc));
	discToc(disc, &toc);
	if (!toc.first_track || toc.last_track < toc.first_track || toc.last_track > 99) {
		snprintf(problem, size, "the disc image has no tracks");
		neoCdClose();
		return false;
	}
	firstTrack = toc.first_track;
	lastTrack = toc.last_track;
	for (int t = firstTrack; t <= lastTrack; t++) {
		trackStart[t] = toc.tracks[t].lba;
		trackAudio[t] = !(toc.tracks[t].control & SUBQ_CTRLF_DATA);
	}
	leadout = toc.tracks[100].lba;
	if (trackAudio[firstTrack]) {
		snprintf(problem, size, "the disc's first track is audio: it isn't a Neo Geo CD's");
		neoCdClose();
		return false;
	}
	return true;
}

void neoCdClose(void) {
	if (disc) {
		discClose(disc);
		disc = NULL;
	}
	firstTrack = lastTrack = 0;
}

void neoCdConfigure(int cdModel, int cdRegion) {
	model = cdModel;
	region = cdRegion;
}


// The RAMs as the 68000 and the DMA controller see them

// The program RAM's bytes (host-order words).
static inline uint8_t programByte(uint32_t a) {
	return neoCd.program[(a & 0x1fffff) ^ 1];
}

static inline void setProgramByte(uint32_t a, uint8_t v) {
	uint8_t* const at = &neoCd.program[(a & 0x1fffff) ^ 1];
	neoCdTouch(at);
	*at = v;
}

static inline uint16_t programWord(uint32_t a) {
	return (uint16_t) (programByte(a) << 8 | programByte(a + 1));
}

// The sprites' RAM as the 68000 writes it: a tile's 128 bytes are 16 rows of its right half (pixels
// 8-15) then 16 of its left, 4 bytes a row, bit n of each byte pixel n of the half; a row's bytes hold
// bit planes 1, 0, 3 and 2. It's kept as the renderer has the cartridges' (4 bits a pixel, src/lspc.c).
static const uint8_t spritePlane[4] = {1, 0, 3, 2};

static inline uint8_t* spritePixels(uint32_t o) {
	uint32_t const pixel = (o >> 7) << 8 | ((o >> 2) & 15) << 4 | ((o & 0x40) ? 0 : 8);
	return neoCd.sprites + (pixel >> 1);
}

static void setSpriteByte(uint32_t o, uint8_t v) {
	o &= 0x3fffff;
	unsigned const plane = spritePlane[o & 3];
	uint8_t* const at = spritePixels(o);
	neoCdTouch(at);
	uint8_t const keep = (uint8_t) ~(1u << plane | 1u << (plane + 4));
	for (unsigned x = 0; x < 8; x += 2) {
		at[x >> 1] = (uint8_t) ((at[x >> 1] & keep) | ((v >> x) & 1) << plane | ((v >> (x + 1)) & 1) << (plane + 4));
	}
}

static uint8_t spriteByte(uint32_t o) {
	o &= 0x3fffff;
	unsigned const plane = spritePlane[o & 3];
	const uint8_t* const at = spritePixels(o);
	uint8_t v = 0;
	for (unsigned x = 0; x < 8; x += 2) {
		v |= (uint8_t) (((at[x >> 1] >> plane) & 1) << x | ((at[x >> 1] >> (plane + 4)) & 1) << (x + 1));
	}
	return v;
}

// A byte of the fix tiles' or the samples'.
static inline void setRamByte(uint8_t* at, uint8_t v) {
	neoCdTouch(at);
	*at = v;
}

// The YM2610 reads the samples' RAM as it plays: it catches up before they change.
static void soundCatchUp(void) {
	neoZ80Sync();
	neoYmRun(neo.z80Clock);
}

enum { AREA_SPRITES = 0, AREA_PCM = 1, AREA_Z80 = 4, AREA_FIX = 5 };

// The window at 0xe00000. The 8-bit RAMs are on the odd bytes: an even byte reads 0xff and isn't written.
static uint16_t windowRead(uint32_t address) {
	switch (neoCd.area) {
	case AREA_SPRITES:
		if (neoCd.busSprites) {
			uint32_t const o = (uint32_t) neoCd.spriteBank << 20 | (address & 0xffffe);
			return (uint16_t) (spriteByte(o) << 8 | spriteByte(o + 1));
		}
		break;
	case AREA_PCM:
		if (neoCd.busPcm) {
			return 0xff00 | neoCd.pcm[(uint32_t) neoCd.pcmBank << 19 | ((address >> 1) & 0x7ffff)];
		}
		break;
	case AREA_Z80:
		if (neoCd.busZ80) {
			return 0xff00 | neoCd.z80[(address >> 1) & 0xffff];
		}
		break;
	case AREA_FIX:
		if (neoCd.busFix) {
			return 0xff00 | neoCd.fix[(address >> 1) & 0x1ffff];
		}
		break;
	}
	return 0xffff;
}

static void windowWrite(unsigned upper, unsigned lower, uint32_t address, uint16_t data) {
	if (neoCd.area == AREA_SPRITES || neoCd.area == AREA_FIX) {
		neoPictureFence();  // the lines given drawn with the tiles as they were
	}
	switch (neoCd.area) {
	case AREA_SPRITES:
		if (neoCd.busSprites) {
			uint32_t const o = (uint32_t) neoCd.spriteBank << 20 | (address & 0xffffe);
			if (upper) {
				setSpriteByte(o, (uint8_t) (data >> 8));
			}
			if (lower) {
				setSpriteByte(o + 1, (uint8_t) data);
			}
		}
		break;
	case AREA_PCM:
		if (neoCd.busPcm && lower) {
			soundCatchUp();
			setRamByte(&neoCd.pcm[(uint32_t) neoCd.pcmBank << 19 | ((address >> 1) & 0x7ffff)], (uint8_t) data);
		}
		break;
	case AREA_Z80:
		if (neoCd.busZ80 && lower) {
			neoCd.z80[(address >> 1) & 0xffff] = (uint8_t) data;
		}
		break;
	case AREA_FIX:
		if (neoCd.busFix && lower) {
			setRamByte(&neoCd.fix[(address >> 1) & 0x1ffff], (uint8_t) data);
		}
		break;
	}
}

// The DMA controller. Its program (the words at 0xff0080) isn't run: the BIOS's few are known by their
// mode word, and each is done at once. Address 1 is the destination, but for the copies from RAM, whose
// source it is and address 2 the destination. The sources are the CD controller's buffer or program RAM.

enum { DEST_NONE, DEST_PROGRAM, DEST_PALETTE, DEST_SPRITES, DEST_PCM, DEST_Z80, DEST_FIX };

static int destination(uint32_t address) {
	address &= 0xffffff;
	if (address < 0x200000) {
		return DEST_PROGRAM;
	}
	if (address >= 0x400000 && address < 0x800000) {
		return DEST_PALETTE;
	}
	if (address >= 0xe00000 && address < 0xf00000) {
		switch (neoCd.area) {
		case AREA_SPRITES: neoPictureFence(); return DEST_SPRITES;
		case AREA_PCM: soundCatchUp(); return DEST_PCM;
		case AREA_Z80: neoZ80Sync(); return DEST_Z80;
		case AREA_FIX: neoPictureFence(); return DEST_FIX;
		}
	}
	return DEST_NONE;
}

static void dmaWord(int dest, uint32_t* at, uint16_t data) {
	uint32_t const a = *at;
	switch (dest) {
	case DEST_PROGRAM:
		setProgramByte(a, (uint8_t) (data >> 8));
		setProgramByte(a + 1, (uint8_t) data);
		break;
	case DEST_PALETTE:
		neoPaletteWrite(a & 0xfffffe, data, 1, 1);
		break;
	case DEST_SPRITES: {
		uint32_t const o = (uint32_t) neoCd.spriteBank << 20 | (a & 0xffffe);
		setSpriteByte(o, (uint8_t) (data >> 8));
		setSpriteByte(o + 1, (uint8_t) data);
		break;
	}
	case DEST_PCM:
		setRamByte(&neoCd.pcm[(uint32_t) neoCd.pcmBank << 19 | ((a >> 1) & 0x7ffff)], (uint8_t) data);
		break;
	case DEST_Z80:
		neoCd.z80[(a >> 1) & 0xffff] = (uint8_t) data;
		break;
	case DEST_FIX:
		setRamByte(&neoCd.fix[(a >> 1) & 0x1ffff], (uint8_t) data);
		break;
	}
	*at = a + 2;
}

// The CD controller's transfer done: its buffer's address moved on past it.
static void transferEnd(void) {
	neoCd.cdc.ifstat |= IFSTAT_DTBSY;
	neoCd.cdc.dac = (uint16_t) (neoCd.cdc.dac + neoCd.cdc.dbc + 1);
	neoCd.cdc.dbc = 0;
	neoCd.cdc.ifstat &= (uint8_t) ~IFSTAT_DTEI;
}

static void dmaRun(void) {
	uint32_t const count = neoCd.dmaCount;
	if (!count) {
		return;
	}
	uint16_t const mode = neoCd.dmaMode;
	bool const fromRam = mode == 0xfe3d || mode == 0xfe6d || mode == 0xe2dd || mode == 0xf2dd;
	uint32_t at = fromRam ? neoCd.dmaAddress2 : neoCd.dmaAddress1;
	int const dest = destination(at);
	if (dest == DEST_NONE) {
		return;  // somewhere it can't write: nothing
	}
	switch (mode) {
	case 0xffc5:
	case 0xff89:
	case 0xfc2d: {
		// The CD controller's buffer from its DAC on: the sector it was told to send (DTRG), and no more.
		if (neoCd.cdc.ifstat & IFSTAT_DTBSY) {
			break;
		}
		uint32_t n = count;
		uint32_t const words = (neoCd.cdc.dbc + 1u) / 2;
		if (words && n > words) {
			n = words;
		}
		uint16_t dac = neoCd.cdc.dac;
		for (uint32_t i = 0; i < n; i++) {
			uint16_t const w = (uint16_t) (neoCd.cdc.buffer[dac] << 8 | neoCd.cdc.buffer[(uint16_t) (dac + 1)]);
			if (mode == 0xfc2d) {
				// Each word to a byte-wide RAM: its high byte, then its low.
				dmaWord(dest, &at, w >> 8);
			}
			dmaWord(dest, &at, w);
			dac = (uint16_t) (dac + 2);
		}
		transferEnd();
		break;
	}
	case 0xfe3d:
	case 0xfe6d: {
		uint32_t src = neoCd.dmaAddress1;
		// A copy of nothing but zeros over the vectors isn't done (Geolith's: a game that blanks them before
		// it loads its own would take its next interrupt at 0).
		if ((at & 0xffffff) < 0x80) {
			bool blank = true;
			for (uint32_t i = 0; i < count && blank; i++) {
				blank = !programWord(src + i * 2);
			}
			if (blank) {
				break;
			}
		}
		for (uint32_t i = 0; i < count; i++, src += 2) {
			dmaWord(dest, &at, programWord(src));
		}
		break;
	}
	case 0xe2dd:
	case 0xf2dd: {
		// Each word to a byte-wide RAM (or two words of a 16-bit one): byte-swapped, then as it is.
		uint32_t src = neoCd.dmaAddress1;
		for (uint32_t i = 0; i < count; i++, src += 2) {
			uint16_t const w = programWord(src);
			dmaWord(dest, &at, (uint16_t) (w >> 8 | w << 8));
			dmaWord(dest, &at, w);
		}
		break;
	}
	case 0xfef5: {
		// Each long its own address (the BIOS's RAM test).
		uint32_t a = at;
		for (uint32_t i = 0; i < count; i++, a += 4) {
			dmaWord(dest, &at, (uint16_t) (a >> 16));
			dmaWord(dest, &at, (uint16_t) a);
		}
		break;
	}
	case 0xffcd:
	case 0xffdd:
		for (uint32_t i = 0; i < count; i++) {
			dmaWord(dest, &at, neoCd.dmaValue);
		}
		break;
	case 0xcffd: {
		// A byte-wide RAM's every 4 bytes their own address.
		uint32_t a = at;
		for (uint32_t i = 0; i < count; i++, a += 8) {
			dmaWord(dest, &at, (uint16_t) (a >> 24));
			dmaWord(dest, &at, (uint16_t) (a >> 16));
			dmaWord(dest, &at, (uint16_t) (a >> 8));
			dmaWord(dest, &at, (uint16_t) a);
		}
		break;
	}
	default:
		break;  // a program the BIOS doesn't use
	}
}

// The LC8951

static void cdcReset(void) {
	neoCd.cdc.pointer = neoCd.cdc.ifctrl = neoCd.cdc.ctrl0 = neoCd.cdc.ctrl1 = neoCd.cdc.bypassed = 0;
	memset(neoCd.cdc.stat, 0, sizeof(neoCd.cdc.stat));
	memset(neoCd.cdc.head, 0, sizeof(neoCd.cdc.head));
	neoCd.cdc.dbc = neoCd.cdc.dac = neoCd.cdc.pt = 0;
	neoCd.cdc.ifstat = 0xff;
	neoCd.cdc.wa = 0x0930;
}

// Its register pointer moves on after each access, but from register 0; from 15 to 1.
static unsigned cdcNext(void) {
	unsigned const r = neoCd.cdc.pointer;
	if (r) {
		neoCd.cdc.pointer = (uint8_t) (r == 15 ? 1 : r + 1);
	}
	return r;
}

static uint8_t cdcRead(void) {
	unsigned const r = cdcNext();
	switch (r) {
	case 0x1: return neoCd.cdc.ifstat;
	case 0x2: return (uint8_t) neoCd.cdc.dbc;
	case 0x3: return (neoCd.cdc.dbc >> 8) & 15;
	case 0x4: case 0x5: case 0x6: case 0x7:
		return (neoCd.cdc.ctrl1 & CTRL1_SHDREN) ? 0 : neoCd.cdc.head[r - 4];
	case 0x8: return (uint8_t) neoCd.cdc.pt;
	case 0x9: return (uint8_t) (neoCd.cdc.pt >> 8);
	case 0xa: return (uint8_t) neoCd.cdc.wa;
	case 0xb: return (uint8_t) (neoCd.cdc.wa >> 8);
	case 0xc: case 0xd: case 0xe: return neoCd.cdc.stat[r - 0xc];
	case 0xf:
		// STAT3: its read acknowledges the decoder's interrupt
		neoCd.cdc.ifstat |= IFSTAT_DECI;
		return neoCd.cdc.stat[3];
	default: return 0;  // COMIN: no command interface
	}
}

static void cdcWrite(uint8_t v) {
	switch (cdcNext()) {
	case 0x1: neoCd.cdc.ifctrl = v; break;
	case 0x2: neoCd.cdc.dbc = (uint16_t) ((neoCd.cdc.dbc & 0xf00) | v); break;
	case 0x3: neoCd.cdc.dbc = (uint16_t) ((neoCd.cdc.dbc & 0x0ff) | (v & 15) << 8); break;
	case 0x4: neoCd.cdc.dac = (uint16_t) ((neoCd.cdc.dac & 0xff00) | v); break;
	case 0x5: neoCd.cdc.dac = (uint16_t) ((neoCd.cdc.dac & 0x00ff) | v << 8); break;
	case 0x6:
		// DTRG: the transfer may go
		if (neoCd.cdc.ifctrl & IFCTRL_DOUTEN) {
			neoCd.cdc.ifstat &= (uint8_t) ~IFSTAT_DTBSY;
		}
		break;
	case 0x7: neoCd.cdc.ifstat |= IFSTAT_DTEI; break;  // DTACK
	case 0x8: neoCd.cdc.wa = (uint16_t) ((neoCd.cdc.wa & 0xff00) | v); break;
	case 0x9: neoCd.cdc.wa = (uint16_t) ((neoCd.cdc.wa & 0x00ff) | v << 8); break;
	case 0xa: neoCd.cdc.ctrl0 = v; break;
	case 0xb: neoCd.cdc.ctrl1 = v; break;
	case 0xc: neoCd.cdc.pt = (uint16_t) ((neoCd.cdc.pt & 0xff00) | v); break;
	case 0xd: neoCd.cdc.pt = (uint16_t) ((neoCd.cdc.pt & 0x00ff) | v << 8); break;
	case 0xf: cdcReset(); break;
	default: break;  // SBOUT, CTRL2
	}
}

static void bufferWrite(uint16_t at, const uint8_t* data, unsigned n) {
	for (unsigned i = 0; i < n; i++) {
		neoCd.cdc.buffer[(uint16_t) (at + i)] = data[i];
	}
}

// A data sector decoded into the buffer at WA: its header (its address and mode), then its 2048 bytes.
static void decode(uint32_t lba) {
	if (!(neoCd.cdc.ctrl0 & CTRL0_DECEN)) {
		return;
	}
	toMsf(lba, neoCd.cdc.head);
	neoCd.cdc.head[3] = 0x01;
	bufferWrite(neoCd.cdc.wa, neoCd.cdc.head, 4);
	uint8_t raw[2352 + 96];
	discReadRaw(disc, (int32_t) lba, raw);
	uint8_t* const data = raw + (raw[15] == 2 ? 24 : 16);  // Mode 1's user data, or Mode 2 Form 1's
	// The copy protection: the discs' checks of their own pressing, which an image can't pass, made to
	// pass as Geolith does it (by one byte of the file the check reads; the neogeodev wiki's "Copy
	// protection" page has the checks).
	if (!neoCd.cdc.bypassed && data[64] == 'g' && !memcmp(data, "Copyright by SNK", 16)) {
		data[64] = 'f';
		neoCd.cdc.bypassed = 1;
	}
	bufferWrite((uint16_t) (neoCd.cdc.wa + 4), data, 2048);
	neoCd.cdc.pt = neoCd.cdc.wa;
	neoCd.cdc.wa = (uint16_t) (neoCd.cdc.wa + 2352);
	neoCd.cdc.stat[0] = 0x80;  // CRCOK
	neoCd.cdc.stat[1] = 0;
	neoCd.cdc.stat[2] = (neoCd.cdc.ctrl0 & CTRL0_AUTORQ) ? (neoCd.cdc.ctrl1 & CTRL1_MODRQ) : (neoCd.cdc.ctrl1 & (CTRL1_MODRQ | CTRL1_FORMRQ));
	neoCd.cdc.stat[3] = 0;
	neoCd.cdc.ifstat &= (uint8_t) ~IFSTAT_DECI;
}

// CD audio

static inline uint64_t audioIndex(uint64_t clock) {
	return clock * 441 / 240000;
}

// An audio sector's 588 samples into the ring, where the drive is at `clock`.
static void audioSector(uint32_t lba, uint64_t clock) {
	uint8_t raw[2352 + 96];
	if (lba < leadout) {
		discReadRaw(disc, (int32_t) lba, raw);
	} else {
		memset(raw, 0, sizeof(raw));
	}
	uint64_t const first = audioIndex(clock);
	for (unsigned k = 0; k < SECTOR_SAMPLES; k++) {
		int16_t* const at = &neoCd.audio[((first + k) & (NEO_CD_AUDIO_RING - 1)) * 2];
		at[0] = (int16_t) (raw[4 * k] | raw[4 * k + 1] << 8);
		at[1] = (int16_t) (raw[4 * k + 2] | raw[4 * k + 3] << 8);
	}
}

// The mixer's interpolation from 44.1 kHz to the YM2610's rate: a windowed sinc (Kaiser, beta 8),
// 16 taps, in 256 phases; each phase's taps add up to 1 (in Q15).
static int16_t kernel[PHASES][TAPS];

static double besselI0(double x) {
	double sum = 1, term = 1;
	for (int k = 1; k < 32; k++) {
		term *= (x / (2 * k)) * (x / (2 * k));
		sum += term;
	}
	return sum;
}

static void makeKernel(void) {
	if (kernel[0][TAPS / 2 - 1]) {
		return;
	}
	double const beta = 8.0, half = TAPS / 2;
	for (int p = 0; p < PHASES; p++) {
		double const frac = (double) p / PHASES;
		double taps[TAPS], sum = 0;
		for (int k = 0; k < TAPS; k++) {
			double const d = (double) (k - (TAPS / 2 - 1)) - frac;  // tap k is sample floor(x) + k - 7
			double const sinc = fabs(d) < 1e-12 ? 1.0 : sin(M_PI * d) / (M_PI * d);
			double const r = d / half;
			double const window = fabs(r) >= 1 ? 0 : besselI0(beta * sqrt(1 - r * r)) / besselI0(beta);
			taps[k] = sinc * window;
			sum += taps[k];
		}
		int total = 0, peak = 0;
		for (int k = 0; k < TAPS; k++) {
			kernel[p][k] = (int16_t) lrint(taps[k] / sum * 32768.0 * 0.999);
			total += kernel[p][k];
			if (abs(kernel[p][k]) > abs(kernel[p][peak])) {
				peak = k;
			}
		}
		kernel[p][peak] = (int16_t) (kernel[p][peak] + (32767 - total));  // exactly 1 (as near as Q15 goes)
	}
}

// A phase's 16 taps over the 16 stereo samples at s (left and right apart), several at a time: NEON on ARM,
// SSE2 on x86-64. The sums are the same as one at a time (whole numbers).
#if defined(__ARM_NEON)
#include <arm_neon.h>
static inline int32_t sumFour(int32x4_t v) {
	int32x2_t const t = vadd_s32(vget_low_s32(v), vget_high_s32(v));
	return vget_lane_s32(vpadd_s32(t, t), 0);
}
static inline void filterStereo(const int16_t* s, const int16_t* h, int32_t* left, int32_t* right) {
	int16x8x2_t const a = vld2q_s16(s), b = vld2q_s16(s + 16);  // samples 0-7 and 8-15
	int16x8_t const h0 = vld1q_s16(h), h1 = vld1q_s16(h + 8);
	int32x4_t l = vmull_s16(vget_low_s16(a.val[0]), vget_low_s16(h0));
	l = vmlal_s16(l, vget_high_s16(a.val[0]), vget_high_s16(h0));
	l = vmlal_s16(l, vget_low_s16(b.val[0]), vget_low_s16(h1));
	l = vmlal_s16(l, vget_high_s16(b.val[0]), vget_high_s16(h1));
	int32x4_t r = vmull_s16(vget_low_s16(a.val[1]), vget_low_s16(h0));
	r = vmlal_s16(r, vget_high_s16(a.val[1]), vget_high_s16(h0));
	r = vmlal_s16(r, vget_low_s16(b.val[1]), vget_low_s16(h1));
	r = vmlal_s16(r, vget_high_s16(b.val[1]), vget_high_s16(h1));
	*left = sumFour(l);
	*right = sumFour(r);
}
#define FILTER_STEREO 1
#elif defined(__SSE2__)
#include <emmintrin.h>
static inline int32_t sumFour(__m128i v) {
	v = _mm_add_epi32(v, _mm_shuffle_epi32(v, 0x4e));
	v = _mm_add_epi32(v, _mm_shuffle_epi32(v, 0xb1));
	return _mm_cvtsi128_si32(v);
}
// Eight samples' lefts (low halves) or rights, from two loads of four stereo samples.
static inline __m128i lefts(__m128i a, __m128i b) {
	return _mm_packs_epi32(_mm_srai_epi32(_mm_slli_epi32(a, 16), 16), _mm_srai_epi32(_mm_slli_epi32(b, 16), 16));
}
static inline __m128i rights(__m128i a, __m128i b) {
	return _mm_packs_epi32(_mm_srai_epi32(a, 16), _mm_srai_epi32(b, 16));
}
static inline void filterStereo(const int16_t* s, const int16_t* h, int32_t* left, int32_t* right) {
	__m128i const v0 = _mm_loadu_si128((const __m128i*) s), v1 = _mm_loadu_si128((const __m128i*) (s + 8));
	__m128i const v2 = _mm_loadu_si128((const __m128i*) (s + 16)), v3 = _mm_loadu_si128((const __m128i*) (s + 24));
	__m128i const h0 = _mm_loadu_si128((const __m128i*) h), h1 = _mm_loadu_si128((const __m128i*) (h + 8));
	*left = sumFour(_mm_add_epi32(_mm_madd_epi16(lefts(v0, v1), h0), _mm_madd_epi16(lefts(v2, v3), h1)));
	*right = sumFour(_mm_add_epi32(_mm_madd_epi16(rights(v0, v1), h0), _mm_madd_epi16(rights(v2, v3), h1)));
}
#define FILTER_STEREO 1
#endif

static inline int16_t ringSample(uint64_t k, int channel) {
	return neoCd.audio[(k & (NEO_CD_AUDIO_RING - 1)) * 2 + (unsigned) channel];
}

// Sample n of the YM2610's is at master clock n * 432 (src/ymsound.c).
void neoCdMixAudio(int16_t* out, unsigned count, uint64_t first) {
	if (!neoRoms.cd) {
		return;
	}
	uint64_t last = 0;
	for (unsigned i = 0; i < count; i++) {
		uint64_t const scaled = (first + i) * 432 * 441;  // the time in CD samples, * 240000
		uint64_t const whole = scaled / 240000;
		if (whole < AUDIO_LATENCY + TAPS) {
			continue;
		}
		unsigned const phase = (unsigned) ((scaled % 240000) * PHASES / 240000);
		uint64_t const base = whole - AUDIO_LATENCY - (TAPS / 2 - 1);
		const int16_t* const h = kernel[phase];
		int32_t left = 0, right = 0;
#ifdef FILTER_STEREO
		unsigned const at = (unsigned) (base & (NEO_CD_AUDIO_RING - 1));
		if (TAPS == 16 && at + TAPS <= NEO_CD_AUDIO_RING) {
			filterStereo(&neoCd.audio[at * 2], h, &left, &right);  // (not across the ring's end)
		} else
#endif
		for (int k = 0; k < TAPS; k++) {
			left += ringSample(base + (uint64_t) k, 0) * h[k];
			right += ringSample(base + (uint64_t) k, 1) * h[k];
		}
		for (int c = 0; c < 2; c++) {
			int32_t const level = neoMuted & NEO_MUTE_CD ? 0 : CD_LEVEL;
			int32_t const v = out[2 * i + (unsigned) c] + (int32_t) (((int64_t) (c ? right : left) * level + (1 << 24)) >> 25);
			out[2 * i + (unsigned) c] = (int16_t) (v < -32768 ? -32768 : v > 32767 ? 32767 : v);
		}
		last = base;
	}
	// What's been played is silence now, so the ring holds only what the drive put in since.
	if (last > neoCd.audioCleared) {
		if (last - neoCd.audioCleared > NEO_CD_AUDIO_RING) {
			neoCd.audioCleared = last - NEO_CD_AUDIO_RING;
		}
		for (; neoCd.audioCleared < last; neoCd.audioCleared++) {
			int16_t* const at = &neoCd.audio[(neoCd.audioCleared & (NEO_CD_AUDIO_RING - 1)) * 2];
			at[0] = at[1] = 0;
		}
	}
}

// The drive

static uint8_t checksum(const uint8_t* packet) {
	unsigned sum = 5;
	for (int i = 0; i < 4; i++) {
		sum += (packet[i] >> 4) + (packet[i] & 15u);
	}
	sum += packet[4] >> 4;
	return (uint8_t) (~sum & 15);
}

static void respond(uint8_t b0, uint8_t b1, uint8_t b2, uint8_t b3, uint8_t b4) {
	uint8_t* const r = neoCd.drive.response;
	r[0] = b0, r[1] = b1, r[2] = b2, r[3] = b3, r[4] = b4;
}

static uint32_t tickPeriod(void) {
	if (neoCd.drive.status == STATUS_PLAY && neoCd.drive.data) {
		return (model == NEO_CD_Z ? TICK_2X : TICK_1X) / speed;  // the CDZ reads data at double speed
	}
	return neoCd.drive.status == STATUS_PLAY && neoCd.drive.audio ? TICK_1X : TICK_IDLE;
}

// The sector clock's next tick from its last at the rate it has now.
static void reschedule(void) {
	neoCd.drive.nextTick = neoCd.drive.lastTick + tickPeriod();
	neoScheduleEvent(neoCd.drive.nextTick);
}

void neoCdSpeed(unsigned times) {
	times = times ? times : 1;
	if (times != speed) {
		speed = times;
		if (neoRoms.cd) {
			reschedule();
		}
	}
}

static void play(uint32_t lba) {
	neoCd.drive.lba = lba;
	bool const audio = isAudio(trackOf(lba));
	neoCd.drive.audio = audio;
	neoCd.drive.data = !audio;
	neoCd.drive.status = STATUS_PLAY;
}

static void command(void) {
	uint8_t* const c = neoCd.drive.command;
	uint8_t* const r = neoCd.drive.response;
	uint8_t const status = neoCd.drive.status;
	if ((c[4] & 15) != checksum(c)) {
		respond(status, 0, 0, 0, 0);  // a garbled command: the status, no more
	} else {
		uint8_t msf[3];
		switch (c[0]) {
		case 0x00:  // status: the response as it was, the status in it
			r[0] = (uint8_t) ((r[0] & 15) | status);
			break;
		case 0x10:  // stop
			neoCd.drive.data = neoCd.drive.audio = 0;
			neoCd.drive.status = STATUS_IDLE;
			respond(STATUS_IDLE, 0, 0, 0, 0);
			break;
		case 0x20: {  // what the drive knows: nibble 3 says what
			if (neoCd.drive.status == STATUS_IDLE) {
				neoCd.drive.status = STATUS_STOP;  // a disc in it
			}
			uint8_t const s = neoCd.drive.status;
			int const track = trackOf(neoCd.drive.lba);
			uint8_t const dataFlag = isAudio(track) ? 0x00 : 0x40;
			switch (c[1] & 15) {
			case 0:  // where it is
			case 1:  // where it is in the track (Geolith's: the same)
				toMsf(neoCd.drive.lba, msf);
				respond((uint8_t) (s | (c[1] & 15)), msf[0], msf[1], msf[2], dataFlag);
				break;
			case 2: {  // the track and index; a data track's index made from where it is, as the drive's
			           // subchannel has it (which games check)
				unsigned index = 1;
				if (dataFlag) {
					uint32_t const lba = neoCd.drive.lba;
					index = ((lba / 4500) * 60 + (lba / 75) % 60 + 4) / 4;
					if (index > 99) {
						index = 99;
					}
				}
				respond(s | 2, toBcd((unsigned) track), toBcd(index), 0, dataFlag);
				break;
			}
			case 3:  // the lead-out
				toMsf(leadout, msf);
				respond(s | 3, msf[0], msf[1], msf[2], 0);
				break;
			case 4:  // the first and last tracks
				respond(s | 4, toBcd((unsigned) firstTrack), toBcd((unsigned) lastTrack), 0, 0);
				break;
			case 5: {  // track N's start, a data track's frames' bit 7 set
				int const n = (int) fromBcd(c[2]);
				uint32_t const start = n >= firstTrack && n <= lastTrack ? trackStart[n] : 0;
				toMsf(start, msf);
				respond(s | 5, msf[0], msf[1], (uint8_t) (msf[2] | (isAudio(n) ? 0 : 0x80)), (uint8_t) (c[2] << 4));
				break;
			}
			case 6:  // past the disc's end?
				if (neoCd.drive.lba >= leadout) {
					neoCd.drive.status = STATUS_END;
				}
				respond((uint8_t) (neoCd.drive.status | 6), 0, 0, 0, dataFlag);
				break;
			case 7:  // the CDZ's check of the disc: a pressed one
				respond(s | 7, 0x02, 0, 0, 0);
				break;
			default:
				respond(s, 0, 0, 0, 0);
				break;
			}
			break;
		}
		case 0x30: {  // play from an address
			play(fromMsf(&c[1]));
			respond(STATUS_PLAY | 2, toBcd((unsigned) trackOf(neoCd.drive.lba)), 0, 0, 0);
			break;
		}
		case 0x40:  // seek: there, paused
			neoCd.drive.lba = fromMsf(&c[1]);
			neoCd.drive.data = neoCd.drive.audio = 0;
			neoCd.drive.status = STATUS_PAUSE;
			respond(STATUS_SEEK, 0, 0, 0, 0);
			break;
		case 0x50:  // the CDZ's, unknown
			r[0] = status;
			break;
		case 0x60:  // pause
			neoCd.drive.status = STATUS_PAUSE;
			r[0] = STATUS_PAUSE;
			break;
		case 0x70:  // resume
			if (neoCd.drive.data || neoCd.drive.audio) {
				neoCd.drive.status = STATUS_PLAY;
			}
			r[0] = neoCd.drive.status;
			break;
		case 0x80:  // a second forward
			neoCd.drive.lba += 75;
			if (neoCd.drive.lba >= leadout) {
				neoCd.drive.lba = leadout ? leadout - 1 : 0;
				neoCd.drive.status = STATUS_END;
			} else {
				neoCd.drive.status = STATUS_PLAY;
			}
			r[0] = STATUS_SCAN;
			break;
		case 0x90:  // a second back
			neoCd.drive.lba = neoCd.drive.lba >= 75 ? neoCd.drive.lba - 75 : 0;
			neoCd.drive.status = STATUS_PLAY;
			r[0] = STATUS_SCAN;
			break;
		case 0xb0: {  // play a track
			int const track = (int) fromBcd(c[1]);
			if (track >= firstTrack && track <= lastTrack) {
				neoCd.drive.lba = trackStart[track];
			}
			bool const audio = isAudio(track);
			neoCd.drive.audio = audio;
			neoCd.drive.data = !audio;
			neoCd.drive.status = STATUS_PLAY;
			respond(STATUS_PLAY | 2, toBcd((unsigned) track), 0, 0, 0);
			break;
		}
		default:
			// The copy protection's (0x02, 0x13, 0x23... 0xe2) and the unknown: the status alone.
			respond(status, 0, 0, 0, 0);
			break;
		}
	}
	r[4] = (uint8_t) ((r[4] & 0xf0) | checksum(r));
	if (neoCdTrace) {
		neoCdTrace(neo.clock, c, r);
	}
	reschedule();
}

static void linkReset(void) {
	neoCd.drive.commandAt = 0;
	neoCd.drive.responseAt = 9;
	neoCd.drive.strobe = 1;
}

// What a state's neoCd indexes with kept inside what it indexes, as the registers' writes keep it; a
// saved state is unchanged. A sector past 2^30 (thousands of hours past any disc's end) would be
// negative to the disc's reader: the lead-out instead.
void neoCdLoaded(void) {
	neoCd.area &= 7;
	neoCd.spriteBank &= 3;
	neoCd.pcmBank &= 1;
	neoCd.cdc.pointer &= 15;
	if (neoCd.drive.commandAt >= 10) {
		neoCd.drive.commandAt = 0;
	}
	if (neoCd.drive.responseAt >= 10) {
		neoCd.drive.responseAt = 9;
	}
	if (neoCd.drive.lba >= 0x40000000u) {
		neoCd.drive.lba = leadout;
	}
	neoCd.drive.lastTick = neoTimeLoaded(neoCd.drive.lastTick);
	neoCd.drive.nextTick = neoTimeLoaded(neoCd.drive.nextTick);
}

void neoCdTick(void) {
	neoCd.drive.lastTick = neoCd.drive.nextTick;
	if (neoCd.drive.status == STATUS_PLAY && (neoCd.drive.data || neoCd.drive.audio)) {
		uint32_t const lba = neoCd.drive.lba;
		bool const audio = isAudio(trackOf(lba));
		neoCd.drive.audio = audio;
		neoCd.drive.data = !audio;
		if (audio) {
			audioSector(lba, neoCd.drive.lastTick);
		} else {
			decode(lba);
		}
		// The decoder's interrupt, while its last isn't acknowledged at the controller (STAT3's read).
		if ((neoCd.cdc.ctrl0 & CTRL0_DECEN) && (neoCd.irqMask1 & 0x500) == 0x500 && (neoCd.cdc.ifctrl & IFCTRL_DECIEN) &&
			!(neoCd.cdc.ifstat & IFSTAT_DECI)) {
			neoCd.irqFlags |= 0x20;
			neoCd.irqSources |= SOURCE_DECODER;
		}
		neoCd.drive.lba = lba + 1;
	}
	if ((neoCd.irqMask1 & 0x50) == 0x50 && neoCd.irqEnabled) {
		neoCd.irqFlags |= 0x10;
		neoCd.irqSources |= SOURCE_DRIVE;
	}
	neoIrqUpdate();
	neoCd.drive.nextTick = neoCd.drive.lastTick + tickPeriod();
}

// Interrupts

uint32_t neoCdIack(int level) {
	uint32_t vector;
	switch (level) {
	case 1:
		neoCd.irqTaken |= NEO_IRQ_VBLANK;
		vector = 26;
		break;
	case 2:
		if (neoCd.irqSources & SOURCE_DECODER) {
			neoCd.irqSources &= (uint8_t) ~SOURCE_DECODER;
			vector = 21;
		} else {
			neoCd.irqSources &= (uint8_t) ~SOURCE_DRIVE;
			vector = 22;
		}
		break;
	default:
		neoCd.irqTaken |= NEO_IRQ_COLD | NEO_IRQ_TIMER;
		vector = 25;
		break;
	}
	neoIrqUpdate();
	return vector;
}

void neoCdIrqRaise(uint8_t irq) {
	if (irq == NEO_IRQ_VBLANK && (neoCd.irqMask2 & 0x30) != 0x30) {
		neoCd.vblankHeld = 1;  // until 0xff0004 lets it through
		return;
	}
	neo.irqPending |= irq;
	neoCd.irqTaken &= (uint8_t) ~irq;
	neoIrqUpdate();
}

// The registers at 0xff0000

static uint16_t config(void) {
	// 11CLNNNN 00000000: C the drive's mechanism (Geolith's 0 for all), L the lid (the front and top
	// loaders' 1), N the nationality (the top loader's jumpers: Japan's all open, the USA's JN1 closed,
	// Europe's JN2).
	unsigned const nationality = region == NEO_REGION_JAPAN ? 0xf : region == NEO_REGION_USA ? 0xe : 0xd;
	unsigned const lid = model == NEO_CD_Z ? 0 : 1;
	return (uint16_t) (0xc000 | lid << 12 | nationality << 8);
}

static uint16_t audioLevel(int channel) {
	// The sample CD audio is at, its bits reversed (the NEO-MGA's).
	uint64_t const k = audioIndex(neo.clock);
	if (k < AUDIO_LATENCY) {
		return 0;
	}
	uint16_t const v = (uint16_t) ringSample(k - AUDIO_LATENCY, channel);
	uint16_t r = 0;
	for (int b = 0; b < 16; b++) {
		r |= (uint16_t) (((v >> b) & 1) << (15 - b));
	}
	return r;
}

static uint8_t regRead8(unsigned a) {
	switch (a) {
	case 0x00f: return neoCd.irqFlags;
	case 0x103: return cdcRead();
	case 0x161: {
		uint8_t const b = neoCd.drive.response[neoCd.drive.responseAt >> 1];
		return (uint8_t) (((neoCd.drive.responseAt & 1) ? b & 15 : b >> 4) | neoCd.drive.strobe << 4);
	}
	default:
		// 0x017 (the front loader's BIOS reads it), 0x061 (the DMA's busy bit: it's always done), 0x167:
		// nothing known
		return 0;
	}
}

static uint16_t regRead(unsigned upper, unsigned lower, unsigned a) {
	switch (a) {
	case 0x004: return neoCd.irqMask2;
	case 0x11c: return config();
	case 0x188: return audioLevel(0);
	case 0x18a: return audioLevel(1);
	}
	return (uint16_t) ((upper ? regRead8(a) : 0) << 8 | (lower ? regRead8(a + 1) : 0));
}

static void busRequest(uint8_t* bus, uint8_t on) {
	*bus = on;
}

static void z80Bus(uint8_t on) {
	neoZ80Sync();
	neoCd.busZ80 = on;
}

static void regWrite8(unsigned a, uint8_t v) {
	switch (a) {
	case 0x00f:  // the CD's interrupts acknowledged
		if (v & 0x20) {
			neoCd.irqFlags &= (uint8_t) ~0x20;
			neoCd.irqSources &= (uint8_t) ~SOURCE_DECODER;
		}
		if (v & 0x10) {
			neoCd.irqFlags &= (uint8_t) ~0x10;
			neoCd.irqSources &= (uint8_t) ~SOURCE_DRIVE;
		}
		neoIrqUpdate();
		break;
	case 0x061:
		if (v == 0x40) {
			dmaRun();
		} else if (v == 0x00) {
			neoCd.dmaAddress1 = neoCd.dmaAddress2 = neoCd.dmaCount = 0;
			neoCd.dmaValue = neoCd.dmaMode = 0;
		}
		break;
	case 0x101: neoCd.cdc.pointer = v & 15; break;
	case 0x103: cdcWrite(v); break;
	case 0x105: neoCd.area = v & 7; break;
	case 0x111: neoCd.hideSprites = v; break;
	case 0x115: neoCd.hideFix = v; break;
	case 0x119: neoCd.video = v; break;
	case 0x121: busRequest(&neoCd.busSprites, 1); break;
	case 0x123: soundCatchUp(); busRequest(&neoCd.busPcm, 1); break;
	case 0x127: z80Bus(1); break;
	case 0x129: busRequest(&neoCd.busFix, 1); break;
	case 0x131: case 0x141: busRequest(&neoCd.busSprites, 0); break;
	case 0x133: case 0x143: busRequest(&neoCd.busPcm, 0); break;
	case 0x147: z80Bus(0); break;
	case 0x149: busRequest(&neoCd.busFix, 0); break;
	case 0x163: {  // a nibble of the command
		if (neoCd.drive.commandAt >= 10) {
			neoCd.drive.commandAt = 0;
		}
		uint8_t* const b = &neoCd.drive.command[neoCd.drive.commandAt >> 1];
		*b = (neoCd.drive.commandAt & 1) ? (uint8_t) ((*b & 0xf0) | (v & 15)) : (uint8_t) ((*b & 0x0f) | (v & 15) << 4);
		break;
	}
	case 0x165:
		switch (v) {
		case 1:  // the next nibble of the command; after the tenth, the drive answers
			neoCd.drive.commandAt = (uint8_t) ((neoCd.drive.commandAt + 1) % 10);
			if (!neoCd.drive.commandAt) {
				command();
			}
			break;
		case 2:  // the next of the response
			neoCd.drive.strobe = 0;
			neoCd.drive.responseAt = (uint8_t) ((neoCd.drive.responseAt + 1) % 10);
			break;
		case 3:
			neoCd.drive.strobe = 1;
			break;
		}
		break;
	case 0x16f:  // the watchdog: on at 0, its count held at 0 while off
		neoCd.watchdogOn = v == 0;
		neoWatchdogKick();
		break;
	case 0x181:  // the drive's interrupt on, and its link from the start
		neoCd.irqEnabled = v != 0;
		linkReset();
		break;
	case 0x183:  // the Z80 and the YM2610 held in reset at 0
		if (!v != !neoCd.z80Released) {
			soundCatchUp();
			if (v) {
				neoZ80CpuReset();
			} else {
				neoYmPower();
			}
			neoCd.z80Released = v != 0;
		}
		break;
	case 0x1a1: neoCd.spriteBank = v & 3; break;
	case 0x1a3: neoCd.pcmBank = v & 1; break;
	default:
		break;  // 0x00d, 0x00e, 0x011, 0x015, 0x017, 0x167, 0x16d: nothing known
	}
}

// The registers that take words alone: the drive's reset, the interrupt masks, the DMA controller's.
static bool wordRegister(unsigned a) {
	return a <= 0x00a || (a >= 0x064 && a < 0x090);
}

static void regWrite(unsigned upper, unsigned lower, unsigned a, uint16_t data) {
	if (wordRegister(a)) {
		if (!upper || !lower) {
			return;  // a byte: nothing
		}
		switch (a) {
		case 0x000:  // the drive reset: stopped
			neoCd.drive.data = neoCd.drive.audio = 0;
			neoCd.drive.status = STATUS_IDLE;
			reschedule();
			return;
		case 0x002: neoCd.irqMask1 = data; return;
		case 0x004:
			neoCd.irqMask2 = data;
			if (neoCd.vblankHeld && (data & 0x30) == 0x30) {
				neoCd.vblankHeld = 0;
				neoCdIrqRaise(NEO_IRQ_VBLANK);
			}
			return;
		case 0x064: neoCd.dmaAddress1 = (neoCd.dmaAddress1 & 0xffff) | (uint32_t) data << 16; return;
		case 0x066: neoCd.dmaAddress1 = (neoCd.dmaAddress1 & 0xffff0000) | data; return;
		case 0x068: neoCd.dmaAddress2 = (neoCd.dmaAddress2 & 0xffff) | (uint32_t) data << 16; return;
		case 0x06a: neoCd.dmaAddress2 = (neoCd.dmaAddress2 & 0xffff0000) | data; return;
		case 0x06c: neoCd.dmaValue = data; return;
		case 0x070: neoCd.dmaCount = (neoCd.dmaCount & 0xffff) | (uint32_t) data << 16; return;
		case 0x072: neoCd.dmaCount = (neoCd.dmaCount & 0xffff0000) | data; return;
		case 0x07e: neoCd.dmaMode = data; return;
		default:
			return;  // 0x006-0x00a unknown, 0x074-0x07c unknown, 0x080-0x08e the DMA's program
		}
	}
	if (upper) {
		regWrite8(a, (uint8_t) (data >> 8));
	}
	if (lower) {
		regWrite8(a + 1, (uint8_t) data);
	}
}

// The 68000's bus

void neoCdMapProgram(void) {
	neoReadPage[0x00] = (neo.latch & NEO_LATCH_CART_VECTORS) ? neoCd.program : NULL;
	for (unsigned p = 0; p < 0x20; p++) {
		uint8_t* const page = neoCd.program + (p << 16);
		if (p) {
			neoReadPage[p] = page;
		}
		// One to be kept first (for a quick state) is written through neoCdWrite.
		neoWritePage[p] = neoCdUnkept[(size_t) (page - neoCd.fix) >> 16] ? NULL : page;
	}
}

uint16_t neoCdRead(unsigned upper, unsigned lower, uint32_t address, uint16_t open) {
	if (address < 0x200000) {
		// Page 0 while the BIOS's vectors are picked
		if (address < 0x80) {
			return neoRomWord(neoRoms.bios, neoRoms.biosSize, address, open);
		}
		uint16_t w;
		memcpy(&w, neoCd.program + (address & 0x1ffffe), 2);
		return w;
	}
	if (address < 0x300000) {
		return 0xffff;
	}
	if (address >= 0x800000 && address < 0xc00000) {
		return 0xff00 | neoCd.backup[(address >> 1) & 0x1fff];
	}
	if (address >= 0xe00000 && address < 0xf00000) {
		return windowRead(address);
	}
	if (address >= 0xf00000) {
		return regRead(upper, lower, address & 0x1fe);
	}
	return open;  // 0xd00000
}

bool neoCdWrite(unsigned upper, unsigned lower, uint32_t address, uint16_t data) {
	if (address < 0x300000) {
		if (address < 0x200000) {
			uint8_t* const at = neoCd.program + (address & 0x1ffffe);
			neoCdTouch(at);
			if (upper) {
				at[1] = (uint8_t) (data >> 8);
			}
			if (lower) {
				at[0] = (uint8_t) data;
			}
		}
		return true;
	}
	if (address >= 0x800000 && address < 0xc00000) {
		// Either byte of a word: the RAM's byte
		neoCd.backup[(address >> 1) & 0x1fff] = lower ? (uint8_t) data : (uint8_t) (data >> 8);
		return true;
	}
	if (address >= 0xd00000 && address < 0xe00000) {
		return true;
	}
	if (address >= 0xe00000 && address < 0xf00000) {
		windowWrite(upper, lower, address, data);
		return true;
	}
	if (address >= 0xf00000) {
		regWrite(upper, lower, address & 0x1fe, data);
		return true;
	}
	return false;
}

bool neoCdSoundCommand(uint8_t command) {
	if (neoCd.z80Released) {
		return false;
	}
	neo.soundCommand = command;  // latched, but no NMI for a Z80 in reset
	return true;
}

bool neoCdZ80Held(void) {
	return !neoCd.z80Released || neoCd.busZ80;
}

// Power and reset

void neoCdPower(void) {
	makeKernel();
	neoCdKeepAll();
	memset(&neoCd, 0, offsetof(struct NeoCd, backup));
	memset(neoCd.z80, 0, sizeof(neoCd) - offsetof(struct NeoCd, z80));
	neoCd.busZ80 = 1;  // the Z80 waits for the BIOS
	neoCd.drive.nextTick = TICK_IDLE;
	neoCd.cdc.buffer[0] = 0;
}

void neoCdReset(void) {
	neoCd.area = neoCd.spriteBank = neoCd.pcmBank = 0;
	neoCd.hideSprites = neoCd.hideFix = neoCd.video = 0;
	neoCd.busSprites = neoCd.busPcm = neoCd.busFix = 0;
	neoCd.z80Released = 0;
	neoCd.irqFlags = neoCd.irqSources = neoCd.irqEnabled = 0;
	neoCd.irqMask1 = neoCd.irqMask2 = 0;
	neoCd.vblankHeld = 0;
	neoCd.watchdogOn = 1;  // 0xff016f at 0
	neoCd.dmaAddress1 = neoCd.dmaAddress2 = neoCd.dmaCount = 0;
	neoCd.dmaValue = neoCd.dmaMode = 0;
	cdcReset();
	memset(neoCd.drive.command, 0, sizeof(neoCd.drive.command));
	linkReset();
	// The drive has spun up with the disc in: stopped (the CDZ's BIOS waits to see it so).
	neoCd.drive.data = neoCd.drive.audio = 0;
	neoCd.drive.lba = 0;
	neoCd.drive.status = STATUS_STOP;
	respond(STATUS_STOP, 0, 0, 0, 0);
	neoCd.drive.response[4] |= checksum(neoCd.drive.response);
	reschedule();
}
