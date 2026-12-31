/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// neorun runs a cartridge or a disc without a frontend:
//
//   neorun [-f frames] [-aes] [-bios n] [-cd front|top|cdz|uni] [-region jp|us|eu] [-cdspeed n] [-clock n]
//          [-mode exact|balanced|fast|fast1] [-system folder] [-q] [-time] [-ppm prefix] [-every n]
//          [-shots list] [-wav file] [-hashes file] [-ymlog file] [-iolog file] [-z80log file] [-cdlog file]
//          [-state frame] [-rtc now|YYYY-MM-DD-hh:mm:ss] [-dip switches] [-mame] [-press keys@from-to]...
//          [-displays] [-neo file.neo] game.zip|game.neo|slots.mvs|disc
//
// It loads the cartridge as the core does (a set's zip with its parent's beside it, or a .neo file; or a
// multi-slot board's list of them, src/neo.h's neoLoad) and the BIOS (beside it, or in the system
// folder), prints the board and each region with its size and CRC-32 (not with -q; the first slot's),
// runs the frames asked for (none by default) and prints a hash of the last frame's picture and of all
// the sound, and how many times the watchdog reset the board if it did. A disc (a .cue, .chd, .iso, .ccd or .m3u, or a zip or .7z holding one) plays on the Neo Geo
// CD, from a memory card with nothing on it.
//
//   -aes            plays it on the AES
//   -cd model       the Neo Geo CD's model: the front loader, the top loader, the CDZ (the default) or
//                   the CDZ with the Universe BIOS
//   -region r       the Neo Geo CD's nationality: Japan, the USA (the default) or Europe
//   -cdspeed n      the Neo Geo CD's drive reads data n times faster than its own
//   -clock n        the 68000 at n percent of its 12 MHz (25 to 400)
//   -mode m         how the board runs: exact (the default), balanced, fast (the picture on a thread of
//                   its own) or fast1 (Fast on one thread)
//   -time           prints how long the frames took and how many that is a second
//   -bios n         picks the BIOS by its index in neoBiosFiles (src/sets.inc)
//   -ppm prefix     writes the last frame to prefix.ppm, or with -every n every nth frame, or with
//                   -shots the frames listed (joined by commas), to prefix-FRAME.ppm
//   -wav file       writes all the sound to a WAV file at the chip's rate
//   -hashes file    writes each frame's number and the hashes of its picture and its sound
//   -ymlog file     logs every write to the YM2610's ports (the master clock, the port and the byte),
//                   every sound command the 68000 sends (the clock, C and the command) and every reply
//                   the Z80 sets (R)
//   -iolog file     logs the 68000's writes to 0x300000-0x3fffff (the clock, the address and the data)
//   -z80log file    logs the Z80's memory writes (the clock, the address and the byte)
//   -cdlog file     logs each command the Neo Geo CD's drive takes (the clock, the command's 5 bytes and
//                   its answer's)
//   -state n        saves a state after frame n, plays on, then loads it, saves it again (the same bytes,
//                   or it's wrong) and plays the same frames
//                   again: their pictures and sound must be the same
//   -rtc when       sets the calendar: now (the host's local time, as MAME sets its own) or
//                   YYYY-MM-DD-hh:mm:ss
//   -press keys@from-to  holds inputs over frames from-to (counted from 1): keys is a list joined by +
//                   of coin1-coin4, service, test, start1-start4, select1-select4, up, down, left,
//                   right, a, b, c, d with the player after them (a1, left2, d4), the mahjong panel's
//                   mja-mjn, pon, chi, kan, ron, reach, a board's own panel's menu, clear, hopper, and
//                   dial1=n, dial2=n, trackx=n, tracky=n, which turn the dials or roll the trackball by n
//                   counts a frame. On a multi-slot board select1 and select2 are its next and
//                   previous game buttons.
//   -displays       draws the cabinet's displays over the last frame's picture and prints them
//   -neo file       writes the set as a .neo file, its ROMs as the board's chips leave them, and stops
//   -dip switches   the MVS's DIP switches on, a bit each (bit 0 switch 1); without it, the cabinet's
//                   (a mahjong cabinet's switch 3, the four-player board's switch 2)
//   -mame           starts and runs the board as MAME does where MAME's timing parts from the board's
//                   (src/neo.h's neoTimingLikeMame), for tools/mamecmp.sh
//
// The logs' times are master clocks since power. The Z80's are where it reaches the bus here, a bus
// cycle's end; MAME's logs (tools/mamelog.lua) put its start, 3 T states sooner for memory and 4 for
// I/O. tools/mamecmp.sh compares the two.

#include "neo.h"
#include "decrypt.h"
#include "machine.h"
#include "miniz.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct Press {
	long from, to;
	struct NeoInput input;
	int dial[2], trackball[2];  // counts a frame
};

static bool parsePress(const char* text, struct Press* press) {
	char keys[256];
	if (sscanf(text, "%255[^@]@%ld-%ld", keys, &press->from, &press->to) != 3) {
		return false;
	}
	memset(&press->input, 0, sizeof(press->input));
	memset(press->dial, 0, sizeof(press->dial));
	memset(press->trackball, 0, sizeof(press->trackball));
	static const char* const directions[8] = {"up", "down", "left", "right", "a", "b", "c", "d"};
	static const struct {
		const char* name;
		uint32_t bit;
	} mahjong[] = {
		{"mja", NEO_MJ_A}, {"mjb", NEO_MJ_B}, {"mjc", NEO_MJ_C}, {"mjd", NEO_MJ_D}, {"mje", NEO_MJ_E},
		{"mjf", NEO_MJ_F}, {"mjg", NEO_MJ_G}, {"mjh", NEO_MJ_H}, {"mji", NEO_MJ_I}, {"mjj", NEO_MJ_J},
		{"mjk", NEO_MJ_K}, {"mjl", NEO_MJ_L}, {"mjm", NEO_MJ_M}, {"mjn", NEO_MJ_N}, {"pon", NEO_MJ_PON},
		{"chi", NEO_MJ_CHI}, {"kan", NEO_MJ_KAN}, {"ron", NEO_MJ_RON}, {"reach", NEO_MJ_REACH},
	};
	for (char* key = strtok(keys, "+"); key; key = strtok(NULL, "+")) {
		struct NeoInput* const in = &press->input;
		int n, v;
		bool found = false;
		for (size_t m = 0; m < sizeof(mahjong) / sizeof(mahjong[0]) && !found; m++) {
			if (!strcmp(key, mahjong[m].name)) {
				in->mahjong |= mahjong[m].bit;
				found = true;
			}
		}
		if (found) {
			continue;
		}
		if (sscanf(key, "coin%d", &n) == 1 && n >= 1 && n <= 4) {
			in->coin |= (uint8_t) (1 << (n - 1));
		} else if (!strcmp(key, "service")) {
			in->service = 1;
		} else if (!strcmp(key, "test")) {
			in->test = 1;
		} else if (!strcmp(key, "menu")) {
			in->panel |= NEO_PANEL_MENU;
		} else if (!strcmp(key, "clear")) {
			in->panel |= NEO_PANEL_CLEAR;
		} else if (!strcmp(key, "hopper")) {
			in->panel |= NEO_PANEL_HOPPER;
		} else if (sscanf(key, "dial%d=%d", &n, &v) == 2 && (n == 1 || n == 2)) {
			press->dial[n - 1] = v;
		} else if (sscanf(key, "trackx=%d", &v) == 1) {
			press->trackball[0] = v;
		} else if (sscanf(key, "tracky=%d", &v) == 1) {
			press->trackball[1] = v;
		} else if (sscanf(key, "start%d", &n) == 1 && n >= 1 && n <= 4) {
			in->start |= (uint8_t) (1 << (n - 1));
		} else if (sscanf(key, "select%d", &n) == 1 && n >= 1 && n <= 4) {
			in->select |= (uint8_t) (1 << (n - 1));
		} else {
			size_t const length = strlen(key);
			int k = 0;
			for (; k < 8; k++) {
				size_t const l = strlen(directions[k]);
				if (length == l + 1 && !strncmp(key, directions[k], l) && key[l] >= '1' && key[l] <= '4') {
					in->joypad[key[l] - '1'] |= (uint8_t) (1 << k);
					break;
				}
			}
			if (k == 8) {
				return false;
			}
		}
	}
	return true;
}

// Whether frame f is in list, frames joined by commas.
static bool listed(const char* list, long f) {
	for (const char* p = list; p && *p;) {
		char* end;
		if (strtol(p, &end, 10) == f) {
			return true;
		}
		p = *end == ',' ? end + 1 : NULL;
	}
	return false;
}

static int dips = -1;
static uint8_t dialCount[2], trackballCount[2];

// The inputs held at frame f, and the dials and trackball turned on by a frame's counts.
static void setInput(const struct Press* presses, int count, long f) {
	memset(&neoInput, 0, sizeof(neoInput));
	for (int p = 0; p < count; p++) {
		if (f >= presses[p].from && f <= presses[p].to) {
			const struct NeoInput* const in = &presses[p].input;
			for (int j = 0; j < 4; j++) {
				neoInput.joypad[j] |= in->joypad[j];
			}
			neoInput.start |= in->start, neoInput.select |= in->select, neoInput.coin |= in->coin;
			neoInput.service |= in->service, neoInput.test |= in->test;
			neoInput.mahjong |= in->mahjong, neoInput.panel |= in->panel;
			for (int j = 0; j < 2; j++) {
				dialCount[j] = (uint8_t) (dialCount[j] + presses[p].dial[j]);
				trackballCount[j] = (uint8_t) (trackballCount[j] + presses[p].trackball[j]);
			}
		}
	}
	neoInput.dip = (uint8_t) (dips >= 0 ? dips : neoCabinetSwitches());
	memcpy(neoInput.dial, dialCount, sizeof(dialCount));
	memcpy(neoInput.trackball, trackballCount, sizeof(trackballCount));
}

static FILE* ymLog;

static void logYm(uint64_t clock, unsigned port, uint8_t data) {
	fprintf(ymLog, "%llu %u %02x\n", (unsigned long long) clock, port, data);
}

static void logCommand(uint64_t clock, uint8_t command) {
	fprintf(ymLog, "%llu C %02x\n", (unsigned long long) clock, command);
}

static void logReply(uint64_t clock, uint8_t reply) {
	fprintf(ymLog, "%llu R %02x\n", (unsigned long long) clock, reply);
}

static FILE* ioLog;

static void logIo(uint64_t clock, uint32_t address, uint16_t data, unsigned size) {
	fprintf(ioLog, "%llu %06x %04x\n", (unsigned long long) clock, (unsigned) address, size == 2 ? data : (address & 1 ? data & 0xff : data >> 8));
}

static FILE* cdLog;
static FILE* hashLog;  // -hashes

static void logCd(uint64_t clock, const uint8_t* command, const uint8_t* response) {
	fprintf(cdLog, "%llu %02x%02x%02x%02x%02x %02x%02x%02x%02x%02x\n", (unsigned long long) clock, command[0], command[1],
		command[2], command[3], command[4], response[0], response[1], response[2], response[3], response[4]);
}

static FILE* z80Log;

static void logZ80(uint64_t clock, uint16_t address, uint8_t data) {
	fprintf(z80Log, "%llu %04x %02x\n", (unsigned long long) clock, address, data);
}

static void put32(uint8_t* p, uint32_t v) {
	p[0] = (uint8_t) v, p[1] = (uint8_t) (v >> 8), p[2] = (uint8_t) (v >> 16), p[3] = (uint8_t) (v >> 24);
}

// A 16-bit stereo WAV's header at the chip's rate, rounded (55,556 Hz).
static void writeWavHeader(FILE* f, uint32_t samples) {
	uint8_t h[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 2, 0};
	uint32_t const rate = (uint32_t) (NEO_AUDIO_RATE + 0.5);
	put32(h + 4, 36 + samples * 4);
	put32(h + 24, rate);
	put32(h + 28, rate * 4);
	h[32] = 4, h[34] = 16;
	memcpy(h + 36, "data", 4);
	put32(h + 40, samples * 4);
	fseek(f, 0, SEEK_SET);
	fwrite(h, 1, sizeof(h), f);
}

static void writePpm(const char* path) {
	FILE* f = fopen(path, "wb");
	if (!f) {
		fprintf(stderr, "neorun: can't write %s\n", path);
		return;
	}
	fprintf(f, "P6\n%d %d\n255\n", NEO_VIDEO_WIDTH, NEO_VIDEO_HEIGHT);
	for (int i = 0; i < NEO_VIDEO_WIDTH * NEO_VIDEO_HEIGHT; i++) {
		uint8_t const rgb[3] = {(uint8_t) (neoVideo[i] >> 16), (uint8_t) (neoVideo[i] >> 8), (uint8_t) neoVideo[i]};
		fwrite(rgb, 1, 3, f);
	}
	fclose(f);
}

// The set at path as a .neo file (src/neofile.c has the format), its number from the program's header.
static int writeNeo(const char* path, const char* out) {
	static struct NeoGame g;
	if (!neoGameLoad(&g, path)) {
		fprintf(stderr, "neorun: %s\n", g.problem);
		return 1;
	}
	neoBootlegFold(&g);
	static const int regions[6] = {NEO_R_P, NEO_R_S, NEO_R_M, NEO_R_V1, NEO_R_V2, NEO_R_C};
	uint8_t header[4096] = {'N', 'E', 'O', 1};
	for (int i = 0; i < 6; i++) {
		put32(header + 4 + 4 * i, g.region[regions[i]].size - (regions[i] == NEO_R_M ? 0x10000 : 0));
	}
	const uint8_t* const p = g.region[NEO_R_P].data;
	put32(header + 40, (uint32_t) p[0x108] | (uint32_t) p[0x109] << 8);
	FILE* const f = fopen(out, "wb");
	bool ok = f && fwrite(header, 1, sizeof(header), f) == sizeof(header);
	for (int i = 0; i < 6 && ok; i++) {
		uint32_t const from = regions[i] == NEO_R_M ? 0x10000 : 0, size = g.region[regions[i]].size - from;
		ok = !g.region[regions[i]].size || fwrite(g.region[regions[i]].data + from, 1, size, f) == size;
	}
	ok = f && !fclose(f) && ok;
	if (!ok) {
		fprintf(stderr, "neorun: can't write %s\n", out);
	}
	neoGameFree(&g);
	return ok ? 0 : 1;
}

int main(int argc, char** argv) {
	bool displays = false;
	const char* neoOut = NULL;
	static const char usage[] = "usage: neorun [-f frames] [-aes] [-bios n] [-cd front|top|cdz|uni] [-region jp|us|eu] [-cdspeed n] [-clock n] [-mode exact|balanced|fast|fast1] [-system folder] [-q] [-time] "
		"[-ppm prefix] [-every n] [-shots list] [-wav file] [-hashes file] [-ymlog file] [-iolog file] [-z80log file] [-cdlog file] [-displays] [-neo file] [-state frame] "
		"[-rtc now|YYYY-MM-DD-hh:mm:ss] [-dip switches] [-mame] [-press keys@from-to]... game.zip|game.neo|slots.mvs|disc\n";
	long frames = 0, every = 0, stateAt = 0;
	const char* shots = NULL;
	const char* path = NULL;
	const char* ppm = NULL;
	const char* wav = NULL;
	bool quiet = false, timed = false;
	static struct Press presses[512];
	int pressCount = 0;
	struct NeoConfig config = {NEO_SYSTEM_MVS, -1, NULL, NEO_CD_Z, NEO_REGION_USA, false, NULL};
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-f") && i + 1 < argc) {
			frames = strtol(argv[++i], NULL, 0);
		} else if (!strcmp(argv[i], "-aes")) {
			config.system = NEO_SYSTEM_AES;
		} else if (!strcmp(argv[i], "-bios") && i + 1 < argc) {
			config.bios = (int) strtol(argv[++i], NULL, 0);
		} else if (!strcmp(argv[i], "-cd") && i + 1 < argc) {
			const char* const model = argv[++i];
			config.cdUniverse = !strcmp(model, "uni");
			config.cdModel = !strcmp(model, "front") ? NEO_CD_FRONT : !strcmp(model, "top") ? NEO_CD_TOP : NEO_CD_Z;
			if (strcmp(model, "front") && strcmp(model, "top") && strcmp(model, "cdz") && strcmp(model, "uni")) {
				fprintf(stderr, "%s", usage);
				return 2;
			}
		} else if (!strcmp(argv[i], "-region") && i + 1 < argc) {
			const char* const region = argv[++i];
			config.cdRegion = !strcmp(region, "jp") ? NEO_REGION_JAPAN : !strcmp(region, "eu") ? NEO_REGION_EUROPE : NEO_REGION_USA;
			if (strcmp(region, "jp") && strcmp(region, "us") && strcmp(region, "eu")) {
				fprintf(stderr, "%s", usage);
				return 2;
			}
		} else if (!strcmp(argv[i], "-mode") && i + 1 < argc) {
			const char* const m = argv[++i];
			if (strcmp(m, "exact") && strcmp(m, "balanced") && strcmp(m, "fast") && strcmp(m, "fast1")) {
				fprintf(stderr, "%s", usage);
				return 2;
			}
			neoSetMode(!strcmp(m, "exact") ? NEO_MODE_EXACT : !strcmp(m, "balanced") ? NEO_MODE_BALANCED : NEO_MODE_FAST, strcmp(m, "fast1") != 0);
		} else if (!strcmp(argv[i], "-cdspeed") && i + 1 < argc) {
			neoCdSpeed((unsigned) strtoul(argv[++i], NULL, 0));
		} else if (!strcmp(argv[i], "-clock") && i + 1 < argc) {
			neoCpuSpeed((unsigned) strtoul(argv[++i], NULL, 0));
		} else if (!strcmp(argv[i], "-system") && i + 1 < argc) {
			config.systemFolder = argv[++i];
		} else if (!strcmp(argv[i], "-q")) {
			quiet = true;
		} else if (!strcmp(argv[i], "-mame")) {
			neoTimingLikeMame(true);
		} else if (!strcmp(argv[i], "-time")) {
			timed = true;
		} else if (!strcmp(argv[i], "-ppm") && i + 1 < argc) {
			ppm = argv[++i];
		} else if (!strcmp(argv[i], "-ymlog") && i + 1 < argc) {
			ymLog = fopen(argv[++i], "w");
			neoYmTrace = ymLog ? logYm : NULL;
			neoCommandTrace = ymLog ? logCommand : NULL;
			neoReplyTrace = ymLog ? logReply : NULL;
		} else if (!strcmp(argv[i], "-rtc") && i + 1 < argc) {
			// The calendar: now (the host's local time, as MAME sets it) or YYYY-MM-DD-hh:mm:ss.
			const char* const when = argv[++i];
			struct tm t = {0};
			time_t now = time(NULL);
			if (!strcmp(when, "now")) {
				localtime_r(&now, &t);
			} else if (sscanf(when, "%d-%d-%d-%d:%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) == 6) {
				t.tm_year -= 1900, t.tm_mon -= 1;
				now = mktime(&t);  // works out the weekday
				localtime_r(&now, &t);
			} else {
				fprintf(stderr, "%s", usage);
				return 1;
			}
			neoRtcSet(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_wday, t.tm_hour, t.tm_min, t.tm_sec);
		} else if (!strcmp(argv[i], "-z80log") && i + 1 < argc) {
			z80Log = fopen(argv[++i], "w");
			neoZ80WriteTrace = z80Log ? logZ80 : NULL;
		} else if (!strcmp(argv[i], "-cdlog") && i + 1 < argc) {
			cdLog = fopen(argv[++i], "w");
			neoCdTrace = cdLog ? logCd : NULL;
		} else if (!strcmp(argv[i], "-iolog") && i + 1 < argc) {
			ioLog = fopen(argv[++i], "w");
			neoIoTrace = ioLog ? logIo : NULL;
		} else if (!strcmp(argv[i], "-state") && i + 1 < argc) {
			stateAt = strtol(argv[++i], NULL, 0);
		} else if (!strcmp(argv[i], "-wav") && i + 1 < argc) {
			wav = argv[++i];
		} else if (!strcmp(argv[i], "-hashes") && i + 1 < argc) {
			hashLog = fopen(argv[++i], "w");
		} else if (!strcmp(argv[i], "-every") && i + 1 < argc) {
			every = strtol(argv[++i], NULL, 0);
		} else if (!strcmp(argv[i], "-shots") && i + 1 < argc) {
			shots = argv[++i];
		} else if (!strcmp(argv[i], "-displays")) {
			displays = true;
		} else if (!strcmp(argv[i], "-neo") && i + 1 < argc) {
			neoOut = argv[++i];
		} else if (!strcmp(argv[i], "-dip") && i + 1 < argc) {
			dips = (int) strtol(argv[++i], NULL, 0) & 0xff;
		} else if (!strcmp(argv[i], "-press") && i + 1 < argc && pressCount < 512) {
			if (!parsePress(argv[++i], &presses[pressCount++])) {
				fprintf(stderr, "neorun: can't read the keys %s\n", argv[i]);
				return 2;
			}
		} else if (argv[i][0] != '-' && !path) {
			path = argv[i];
		} else {
			fprintf(stderr, "%s", usage);
			return 2;
		}
	}
	if (!path) {
		fprintf(stderr, "%s", usage);
		return 2;
	}
	if (neoOut) {
		return writeNeo(path, neoOut);
	}
	char problem[1024];
	if (!neoLoad(path, &config, problem, sizeof(problem))) {
		fprintf(stderr, "neorun: %s\n", problem);
		return 1;
	}
	char board[64];
	if (neoIsCd()) {
		printf("board: Neo Geo CD\n");
		printf("BIOS: %s (crc %08x)\n", neoBios.universe ? "the Universe BIOS's CD version" : "SNK's",
			(uint32_t) mz_crc32(MZ_CRC32_INIT, neoBios.rom, neoBios.romSize));
	} else {
		printf("board: %s%s\n", neoCartName(neoGame.cart, board, sizeof(board)), neoGame.set && neoGame.set->parent ? ", a clone" : "");
		printf("BIOS: %s\n", neoBios.main ? neoBios.main->label : "the set's own");
	}
	if (neoSlots() > 1) {
		printf("slots: %d\n", neoSlots());
	}
	if (problem[0]) {
		printf("note: %s\n", problem);
	}
	if (neoGame.badDumps) {
		printf("note: %d of its files are dumps MAME marks as bad\n", neoGame.badDumps);
	}
	for (int r = 0; r < NEO_REGIONS && !quiet; r++) {
		if (neoGame.region[r].data) {
			printf("region %-12s 0x%07x bytes, crc %08x\n", neoRegionNames[r], neoGame.region[r].size,
				(uint32_t) mz_crc32(MZ_CRC32_INIT, neoGame.region[r].data, neoGame.region[r].size));
		}
	}
	uint32_t sound = 0;
	FILE* wavFile = NULL;
	uint32_t wavSamples = 0;
	if (wav) {
		wavFile = fopen(wav, "wb");
		if (!wavFile) {
			fprintf(stderr, "neorun: can't write %s\n", wav);
			return 1;
		}
		uint8_t header[44] = {0};
		fwrite(header, 1, sizeof(header), wavFile);  // filled in at the end
	}
	uint8_t* state = NULL;
	uint32_t tail = 0;  // the picture and sound after the state's frame, hashed
	struct timespec started, ended;
	clock_gettime(CLOCK_MONOTONIC, &started);
	for (long f = 1; f <= frames; f++) {
		setInput(presses, pressCount, f);
		neoRunFrame();
		if (stateAt > 0 && f >= stateAt) {
			if (f == stateAt) {
				state = malloc(neoStateSize());
				neoStateSave(state);
			} else {
				tail = (uint32_t) mz_crc32(tail, (const uint8_t*) neoVideo, sizeof(neoVideo));
				tail = (uint32_t) mz_crc32(tail, (const uint8_t*) neoAudio, neoAudioCount * 2 * sizeof(int16_t));
			}
		}
		sound = (uint32_t) mz_crc32(sound, (const uint8_t*) neoAudio, neoAudioCount * 2 * sizeof(int16_t));
		if (hashLog) {
			fprintf(hashLog, "%ld %08x %08x\n", f, (uint32_t) mz_crc32(MZ_CRC32_INIT, (const uint8_t*) neoVideo, sizeof(neoVideo)),
				(uint32_t) mz_crc32(MZ_CRC32_INIT, (const uint8_t*) neoAudio, neoAudioCount * 2 * sizeof(int16_t)));
		}
		if (wavFile) {
			fwrite(neoAudio, 2 * sizeof(int16_t), neoAudioCount, wavFile);  // little-endian hosts
			wavSamples += (uint32_t) neoAudioCount;
		}
		if (ppm && ((every > 0 && f % every == 0) || listed(shots, f))) {
			char name[1024];
			snprintf(name, sizeof(name), "%s-%05ld.ppm", ppm, f);
			writePpm(name);
		}
	}
	clock_gettime(CLOCK_MONOTONIC, &ended);
	if (timed && frames > 0) {
		double const seconds = (double) (ended.tv_sec - started.tv_sec) + (double) (ended.tv_nsec - started.tv_nsec) / 1e9;
		printf("%ld frames in %.3f s: %.1f a second\n", frames, seconds, (double) frames / seconds);
	}
	uint8_t shown[NEO_DISPLAYS];
	if (displays && neoDisplays(shown)) {
		printf("displays: credits %02x %02x, marquee %02x\n", shown[0], shown[1], shown[2]);
		neoDrawDisplays(0, 0);
	}
	if (ppm && every <= 0 && !shots && frames > 0) {
		char name[1024];
		snprintf(name, sizeof(name), "%s.ppm", ppm);
		writePpm(name);
	}
	if (wavFile) {
		writeWavHeader(wavFile, wavSamples);
		fclose(wavFile);
	}
	if (state) {
		// The state loaded and the same frames played again: the same picture and sound, or it's wrong.
		uint32_t again = 0;
		bool const ok = neoStateLoad(state, neoStateSize());
		// Saved again at once, the state must be the same bytes: nothing lost or changed by loading it.
		uint8_t* const resaved = malloc(neoStateSize());
		neoStateSave(resaved);
		printf("save, load, save: %s\n", !memcmp(state, resaved, neoStateSize()) ? "the same bytes" : "DIFFERENT bytes");
		free(resaved);
		for (long f = stateAt + 1; ok && f <= frames; f++) {
			setInput(presses, pressCount, f);
			neoRunFrame();
			again = (uint32_t) mz_crc32(again, (const uint8_t*) neoVideo, sizeof(neoVideo));
			again = (uint32_t) mz_crc32(again, (const uint8_t*) neoAudio, neoAudioCount * 2 * sizeof(int16_t));
		}
		printf("state at frame %ld: %s (%08x, %08x)\n", stateAt, ok && again == tail ? "the same again" : "DIFFERENT", tail, again);
		free(state);
	}
	if (frames > 0) {
		printf("%ld frames: picture %08x, sound %08x", frames, (uint32_t) mz_crc32(MZ_CRC32_INIT, (const uint8_t*) neoVideo, sizeof(neoVideo)), sound);
		if (neoWatchdogResets) {
			printf(", %u watchdog reset%s", neoWatchdogResets, neoWatchdogResets == 1 ? "" : "s");
		}
		printf("\n");
	}
	neoUnload();
	return 0;
}
