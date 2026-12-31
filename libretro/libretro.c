/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// arqNEO as a libretro core: a set's zip (MAME's split sets, with the parent's zip beside a clone's) or
// a .neo file, with the BIOS zip beside it or in the frontend's system folder; or a disc (a .cue, .chd,
// .ccd, .iso, .mds, .ecm or .m3u, or a zip or .7z holding one) on the Neo Geo CD, with its BIOS in the
// system folder.
//
// The save file is the MVS's battery-backed RAM and the memory card together (neoSaveData), or the Neo
// Geo CD's internal memory card, which the frontend reads and writes in place. The MVS's calendar starts
// at the host's local time.

#include "neo.h"
#include "archive.h"
#include "files.h"
#include "hiscore.h"
#include "libretro.h"
#include "options.h"
#include "stickdpad.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static retro_environment_t environ_cb;
static retro_video_refresh_t video_cb;
static retro_audio_sample_batch_t audio_batch_cb;
static retro_input_poll_t input_poll_cb;
static retro_input_state_t input_state_cb;
static retro_log_printf_t log_cb;

static bool loaded;
static int system_;  // enum NeoSystem, the one loaded (the AES for a disc: its controls are the AES's)
static bool disc;    // a disc loaded

// Options (Arqulators' docs/OPTIONS.md). The BIOS lists are filled from neoBiosFiles, by MAME's names.

static struct retro_core_option_v2_definition optionDefinitions[] = {
	{ "arq_neo_mode", "Mode", NULL,
		"Exact and Balanced run the whole board on one thread. Fast draws the picture on a thread of its own "
		"(Fast Mode Threads), faster on a device with a core to spare. All three give the same pictures and "
		"sound, frame for frame. Saved states load in any mode.",
		NULL, "system", { { "fast", "Fast" }, { "balanced", "Balanced" }, { "exact", "Exact" }, { NULL, NULL } }, "fast" },
	{ "arq_neo_cpu_clock", "CPU Clock", NULL,
		"The 68000 run slower or faster than the hardware's 12 MHz, from 25% to 400%. Faster takes away "
		"slowdown, slower adds it; some games then run too fast or too slow, or go wrong.",
		NULL, "system", { { "25", "3 MHz (25%)" }, { "50", "6 MHz (50%)" }, { "75", "9 MHz (75%)" },
			{ "100", "12 MHz (Hardware)" }, { "125", "15 MHz (125%)" }, { "150", "18 MHz (150%)" },
			{ "175", "21 MHz (175%)" }, { "200", "24 MHz (200%)" }, { "225", "27 MHz (225%)" },
			{ "250", "30 MHz (250%)" }, { "275", "33 MHz (275%)" }, { "300", "36 MHz (300%)" },
			{ "325", "39 MHz (325%)" }, { "350", "42 MHz (350%)" }, { "375", "45 MHz (375%)" },
			{ "400", "48 MHz (400%)" }, { NULL, NULL } }, "100" },
	{ "arq_neo_system", "System", NULL,
		"The arcade board, with coins and its BIOS's settings, or the home console. A disc always plays on the "
		"Neo Geo CD. Applies on Restart.",
		NULL, "system", { { "mvs", "MVS (Arcade)" }, { "aes", "AES (Home)" }, { NULL, NULL } }, "mvs" },
	{ "arq_neo_cd_model", "Neo Geo CD Model", NULL,
		"The Neo Geo CD a disc plays on, with its BIOS from neocdz.zip or neocd.zip: the CDZ, which reads at "
		"double speed, the front or top loader, whose BIOS opens its CD player (Start plays the game), or the CDZ "
		"with the Universe BIOS's CD version. Applies on Restart.",
		NULL, "system", { { "cdz", "CDZ" }, { "front", "Front Loader" }, { "top", "Top Loader" },
			{ "universe", "CDZ with Universe BIOS" }, { NULL, NULL } }, "cdz" },
	{ "arq_neo_cd_region", "Neo Geo CD Region", NULL,
		"The Neo Geo CD's nationality, which games read for their language and content. Applies on Restart.",
		NULL, "system", { { "usa", "USA" }, { "japan", "Japan" }, { "europe", "Europe" }, { NULL, NULL } }, "usa" },
	{ "arq_neo_bios_mvs", "MVS BIOS", NULL,
		"The arcade board's BIOS, from neogeo.zip: its region, language and menus. Automatic plays Europe's, or "
		"Japan's for the games with a mahjong panel. Applies on Restart.",
		NULL, "system", { { NULL, NULL } }, "auto" },
	{ "arq_neo_bios_aes", "AES BIOS", NULL,
		"The console's BIOS, from aes.zip (or neogeo.zip): its region and language. Automatic plays Asia's, or "
		"Japan's for the games with a mahjong panel. Applies on Restart.",
		NULL, "system", { { NULL, NULL } }, "auto" },
	{ "arq_neo_free_play", "Free Play", NULL,
		"The MVS's DIP switch 7: games start without coins.",
		NULL, "system", { { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } }, "disabled" },
	{ "arq_neo_dip_setting", "Setting Mode Switch", NULL,
		"The MVS's DIP switch 1: the BIOS opens its settings at power on.",
		NULL, "system", { { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } }, "disabled" },
	{ "arq_neo_dip_cabinet", "Cabinet Switch", NULL,
		"The MVS's DIP switch 2: a cabinet with two screens, or four players on the four-player board. "
		"Automatic sets it for the four-player game.",
		NULL, "system", { { "auto", "Automatic" }, { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } }, "auto" },
	{ "arq_neo_dip_mahjong", "Mahjong Panel Switch", NULL,
		"The MVS's DIP switch 3: tells the BIOS the cabinet has a mahjong panel. Automatic sets it for the "
		"mahjong games. On the JAMMA PCBs with two BIOSes it picks the BIOS instead: on (as Automatic sets it) "
		"Asia's, off Japan's.",
		NULL, "system", { { "auto", "Automatic" }, { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } }, "auto" },
	{ "arq_neo_dip_freeze", "Freeze Switch", NULL,
		"The MVS's DIP switch 8: holds the game still while on.",
		NULL, "system", { { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } }, "disabled" },
	{ "arq_neo_threads", "Fast Mode Threads", NULL,
		"Fast mode's picture drawn on a thread of its own, as the device's cores allow. Off keeps it on the "
		"main thread, for devices whose cores are busy.",
		NULL, "system_performance", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_neo_crop", "Crop Borders", NULL,
		"Cuts off the 8 columns at each side that games leave blank (304 wide, as the screen showed it), and "
		"8 lines top and bottom too.",
		NULL, "video", { { "disabled", "Off" }, { "sides", "Sides" }, { "all", "Sides, Top and Bottom" }, { NULL, NULL } }, "disabled" },
	{ "arq_neo_displays", "Cabinet Displays", NULL,
		"Shows what an MVS cabinet's own displays do, over the bottom of the picture: each player's credits, and on "
		"a multi-slot board the slot the marquee lights.",
		NULL, "video", { { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } }, "disabled" },
	{ "arq_neo_left_stick_dpad", "Left Stick as D-Pad", NULL,
		"The left stick presses the D-pad too. Off: the game ignores the left stick.", NULL, "input",
		{ { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } }, "enabled" },
	{ "arq_neo_turbo", "Turbo Buttons", NULL,
		"The buttons that fire again and again while held.",
		NULL, "input", { { "disabled", "Off" }, { "a", "A" }, { "b", "B" }, { "c", "C" }, { "d", "D" }, { "ab", "A and B" },
			{ "all", "A, B, C and D" }, { NULL, NULL } }, "disabled" },
	{ "arq_neo_turbo_rate", "Turbo Rate", NULL,
		"How fast a turbo button fires: presses a second.",
		NULL, "input", { { "2", "15 a Second" }, { "3", "10 a Second" }, { "4", "7.5 a Second" }, { "6", "5 a Second" },
			{ NULL, NULL } }, "2" },
	{ "arq_neo_macros", "Button Combos", NULL,
		"L presses A and B together, R C and D, L3 A, B and C, and R3 B, C and D. Not on boards that use L and R.",
		NULL, "input", { { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } }, "disabled" },
	{ "arq_neo_cd_speed", "CD Read Speed", NULL,
		"At 2x the Neo Geo CD's drive reads a game's data twice as fast as the model's own (the CDZ's double "
		"speed, the others' single), so it loads sooner; CD audio plays as it does.",
		NULL, "media", { { "1x", "The Model's" }, { "2x", "2x Faster" }, { NULL, NULL } }, "1x" },
	{ "arq_neo_archives", "Archives", NULL,
		"How a disc in a .zip or .7z is read. In Place reads it from the archive as it is (a .7z, or a CHD "
		"inside, goes to RAM). RAM refuses a disc it has no room for; Compressed RAM needs about a quarter "
		"less. Applies when a game next starts.",
		NULL, "media", { { "in_place", "In Place" }, { "ram", "RAM" }, { "ram_compressed", "Compressed RAM" },
			{ "storage", "Storage" }, { NULL, NULL } }, "in_place" },
	{ "arq_neo_memory_card", "Memory Card", NULL,
		"A memory card in the slot, kept in the game's save file. Home games save to it; on the MVS it carries "
		"a player's progress.",
		NULL, "media", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_neo_hiscores", "High Scores", NULL,
		"Keeps a cartridge game's high score table from one session to the next, as MAME does, where "
		"hiscore.dat in the system folder lists the game. Applies on Restart.",
		NULL, "media", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_neo_sprite_limit", "Sprite Limit", NULL,
		"The hardware draws at most 96 sprites on a line, so crowded scenes lose some. None draws them all, "
		"against the hardware.",
		NULL, "advanced", { { "96", "96 a Line (Hardware)" }, { "none", "None" }, { NULL, NULL } }, "96" },
	{ "arq_neo_layer_sprites", "Show Sprites", NULL,
		"Off hides the sprites, which draw the backgrounds and characters.",
		NULL, "advanced", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_neo_layer_fix", "Show Fix Layer", NULL,
		"Off hides the fix layer, the text and scores in front.",
		NULL, "advanced", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_neo_sound_fm", "FM Channels", NULL,
		"Off leaves the YM2610's four FM channels out of the mix: the music's synthesised parts.",
		NULL, "advanced", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_neo_sound_ssg", "SSG Channels", NULL,
		"Off leaves the YM2610's three square wave channels out of the mix.",
		NULL, "advanced", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_neo_sound_adpcm_a", "ADPCM-A Channels", NULL,
		"Off leaves the six sample channels out of the mix: most voices and sound effects.",
		NULL, "advanced", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_neo_sound_adpcm_b", "ADPCM-B Channel", NULL,
		"Off leaves the sample channel some games play music on out of the mix.",
		NULL, "advanced", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_neo_sound_cd", "CD Audio", NULL,
		"Off leaves the Neo Geo CD's disc audio out of the mix.",
		NULL, "advanced", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ NULL, NULL, NULL, NULL, NULL, NULL, { { NULL, NULL } }, NULL },
};

static struct retro_core_option_v2_category categories[] = {
	{ "system", "System", "The mode, the MVS, the AES or the Neo Geo CD, its BIOS, and the MVS's DIP switches." },
	{ "system_performance", "System: Performance", "Fast mode's thread." },
	{ "video", "Video", "The picture's borders." },
	{ "input", "Input", "Turbo buttons and button combos." },
	{ "media", "Media and Saves", "The Neo Geo CD's drive and archived discs, the memory card and high scores." },
	{ "advanced", "Advanced", "The sprite limit, and the picture's layers and the sound's channels each on or off." },
	{ NULL, NULL, NULL },
};

static struct retro_core_options_v2 options = { categories, optionDefinitions };

// The BIOS option's values for a system: Automatic, then each BIOS MAME lists for it.
static void fillBiosValues(struct retro_core_option_v2_definition* d, int system) {
	int n = 0;
	d->values[n++] = (struct retro_core_option_value) { "auto", "Automatic" };
	for (int i = 0; i < NEO_BIOS_COUNT && n < RETRO_NUM_CORE_OPTION_VALUES_MAX - 1; i++) {
		if (neoBiosFiles[i].system == system) {
			d->values[n++] = (struct retro_core_option_value) { neoBiosFiles[i].key, neoBiosFiles[i].label };
		}
	}
	d->values[n] = (struct retro_core_option_value) { NULL, NULL };
}

// The BIOS chosen for a system: its index in neoBiosFiles, -1 for Automatic.
static int chosenBios(int system) {
	const char* const value = optionValue(environ_cb, system == NEO_SYSTEM_AES ? "arq_neo_bios_aes" : "arq_neo_bios_mvs");
	for (int i = 0; value && i < NEO_BIOS_COUNT; i++) {
		if (neoBiosFiles[i].system == system && !strcmp(neoBiosFiles[i].key, value)) {
			return i;
		}
	}
	return -1;
}

// What reading the controls keeps from frame to frame: the dials' and the trackball's counts, and the
// frames counted for the turbo buttons. A state carries it after the machine's, so frames run ahead and
// then taken back leave no trace in it.
static const char inputTag[4] = "INP1";
static struct {
	char tag[4];
	uint32_t turboFrame;
	uint8_t dial[2], trackball[2];
} inputKept;

static void inputReset(void) {
	memset(&inputKept, 0, sizeof(inputKept));
}

// Whether the left stick may press the D-pad: not where it's the trackball. Where it's the dial it does
// both, as the dial's cabinet has a joystick too and the game's own setting chooses which one it reads.
static bool stickFree(void) {
	return disc || neoControls() != NEO_CONTROLS_TRACKBALL;
}

// Only the options for the system played, or all of them without a game (the system's and the Neo Geo
// CD's).
static bool showOptions(void) {
	bool const aes = loaded ? system_ == NEO_SYSTEM_AES : optionIs(environ_cb, "arq_neo_system", "aes");
	for (const struct retro_core_option_v2_definition* d = optionDefinitions; d->key; d++) {
		bool show = true;
		if (!strcmp(d->key, "arq_neo_mode")) {
			show = true;
		} else if (!strcmp(d->key, "arq_neo_threads")) {
			show = optionIs(environ_cb, "arq_neo_mode", "fast");
		} else if (!strncmp(d->key, "arq_neo_cd_", 11) || !strcmp(d->key, "arq_neo_archives")) {
			show = !loaded || disc;
		} else if (!strcmp(d->key, "arq_neo_memory_card") || !strcmp(d->key, "arq_neo_hiscores")) {
			show = !loaded || !disc;
		} else if (!strcmp(d->key, "arq_neo_left_stick_dpad")) {
			show = !loaded || stickFree();
		} else if (!strcmp(d->key, "arq_neo_turbo_rate")) {
			show = !optionIs(environ_cb, "arq_neo_turbo", "disabled");
		} else if (!strcmp(d->key, "arq_neo_cpu_clock") || !strcmp(d->key, "arq_neo_crop") || !strcmp(d->key, "arq_neo_turbo")
			|| !strcmp(d->key, "arq_neo_macros") || !strncmp(d->key, "arq_neo_layer_", 14) || !strcmp(d->key, "arq_neo_sprite_limit")
			|| (strncmp(d->key, "arq_neo_sound_", 14) == 0 && strcmp(d->key, "arq_neo_sound_cd"))) {
			show = true;
		} else if (!strcmp(d->key, "arq_neo_sound_cd")) {
			show = !loaded || disc;
		} else if (loaded && disc) {
			show = false;  // the cartridge systems'
		} else if (!strcmp(d->key, "arq_neo_bios_mvs") || !strcmp(d->key, "arq_neo_displays") || !strcmp(d->key, "arq_neo_free_play") || !strncmp(d->key, "arq_neo_dip_", 12)) {
			show = !aes;
		} else if (!strcmp(d->key, "arq_neo_bios_aes")) {
			show = aes;
		}
		struct retro_core_option_display display = { d->key, show };
		environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &display);
	}
	return true;
}

void retro_set_environment(retro_environment_t cb) {
	environ_cb = cb;
	struct retro_log_callback log;
	if (cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &log)) {
		log_cb = log.log;
	}
	for (struct retro_core_option_v2_definition* d = optionDefinitions; d->key; d++) {
		if (!strcmp(d->key, "arq_neo_bios_mvs")) {
			fillBiosValues(d, NEO_SYSTEM_MVS);
		} else if (!strcmp(d->key, "arq_neo_bios_aes")) {
			fillBiosValues(d, NEO_SYSTEM_AES);
		}
	}
	bool noGame = false;
	cb(RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME, &noGame);
	static const struct retro_controller_description pads[] = {
		{ "Joystick", RETRO_DEVICE_JOYPAD },
	};
	static const struct retro_controller_info info[] = {
		{ pads, 1 }, { pads, 1 }, { pads, 1 }, { pads, 1 }, { NULL, 0 },
	};
	cb(RETRO_ENVIRONMENT_SET_CONTROLLER_INFO, (void*) info);
	optionsGive(cb, &options);
	static struct retro_core_options_update_display_callback update = { showOptions };
	cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK, &update);
}

void retro_set_video_refresh(retro_video_refresh_t cb) {
	video_cb = cb;
}

void retro_set_audio_sample(retro_audio_sample_t cb) {
	(void) cb;
}

void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) {
	audio_batch_cb = cb;
}

void retro_set_input_poll(retro_input_poll_t cb) {
	input_poll_cb = cb;
}

void retro_set_input_state(retro_input_state_t cb) {
	input_state_cb = cb;
}

void retro_init(void) {
}

// A disc's archive, open while the disc is, as the Archives option says.
static struct Archive* archive;

// The image of the disc whose archive is open, for the app's achievements to read the disc through it too
// rather than open the archive again; NULL when there's none.
const char* arqNeoDiscImage(void);
const char* arqNeoDiscImage(void) {
	return archive ? archiveImage(archive) : NULL;
}

static void archiveDone(void) {
	archiveClose(archive);
	archive = NULL;
}

static bool archiveStart(const char* path) {
	archiveDone();
	enum ArchiveMode const mode = optionIs(environ_cb, "arq_neo_archives", "ram") ? ARCHIVE_RAM
		: optionIs(environ_cb, "arq_neo_archives", "ram_compressed") ? ARCHIVE_RAM_COMPRESSED
		: optionIs(environ_cb, "arq_neo_archives", "storage") ? ARCHIVE_STORAGE : ARCHIVE_IN_PLACE;
	const char* folder = NULL;
	if (mode == ARCHIVE_STORAGE && !environ_cb(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &folder)) {
		folder = NULL;
	}
	char text[512];
	archive = archiveOpen(path, mode, folder, text, sizeof(text));
	if (!archive) {
		arqLoadError(environ_cb, log_cb, "arqNEO", "%s", text);
		return false;
	}
	archiveDescribe(archive, text, sizeof(text));
	if (log_cb) {
		log_cb(RETRO_LOG_INFO, "arqNEO: %s\n", text);
	}
	if (archiveMode(archive) != ARCHIVE_IN_PLACE) {
		struct retro_message message = { text, 600 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
	}
	return true;
}

void retro_deinit(void) {
	neoUnload();
	archiveDone();
}

unsigned retro_api_version(void) {
	return RETRO_API_VERSION;
}

void retro_get_system_info(struct retro_system_info* info) {
	memset(info, 0, sizeof(*info));
	info->library_name = "arqNEO";
	info->library_version = ARQ_NEO_VERSION;
	info->valid_extensions = "zip|neo|mvs|cue|chd|ccd|iso|mds|ecm|m3u|7z";
	info->need_fullpath = true;
	info->block_extract = true;
}

// The picture's crop: the columns cut at each side and the lines at the top and bottom.
static unsigned cropSides, cropLines;

static void readCrop(void) {
	cropSides = optionIs(environ_cb, "arq_neo_crop", "disabled") || !optionValue(environ_cb, "arq_neo_crop") ? 0 : 8;
	cropLines = optionIs(environ_cb, "arq_neo_crop", "all") ? 8 : 0;
}

static struct retro_game_geometry geometry(void) {
	unsigned const w = NEO_VIDEO_WIDTH - 2 * cropSides, h = NEO_VIDEO_HEIGHT - 2 * cropLines;
	// The full picture is 4:3; a crop keeps the pixels' shape.
	return (struct retro_game_geometry) { w, h, NEO_VIDEO_WIDTH, NEO_VIDEO_HEIGHT,
		4.0f / 3.0f * ((float) w / NEO_VIDEO_WIDTH) * ((float) NEO_VIDEO_HEIGHT / h) };
}

void retro_get_system_av_info(struct retro_system_av_info* info) {
	memset(info, 0, sizeof(*info));
	readCrop();
	info->geometry = geometry();
	info->timing.fps = NEO_FRAME_RATE;
	info->timing.sample_rate = NEO_AUDIO_RATE;
}

void retro_set_controller_port_device(unsigned port, unsigned device) {
	(void) port;
	(void) device;
}

// The calendar from the host's clock, as the MVS's battery kept it running while the board was off.
static void setClock(void) {
	time_t const now = time(NULL);
	struct tm t;
	if (localtime_r(&now, &t)) {
		neoClockSet(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_wday, t.tm_hour, t.tm_min, t.tm_sec);
	}
}

// A disc's work RAM as the frontend has it: bytes in the 68000's order (a word's high byte first), as the
// core the Neo Geo CD's achievement sets are made with gives them (docs/notes/fbneo.md). A copy, made
// after each frame and each load; what the frontend writes to it goes to the machine before the next.
static uint8_t discRam[0x10000];

static void discRamOut(void) {
	if (!disc) {
		return;
	}
	const uint16_t* const ram = (const uint16_t*) neoWorkRam();
	for (size_t i = 0; i < sizeof(discRam) / 2; i++) {
		discRam[i * 2] = (uint8_t) (ram[i] >> 8);
		discRam[i * 2 + 1] = (uint8_t) ram[i];
	}
}

static void discRamIn(void) {
	if (!disc) {
		return;
	}
	// All of it: what the frontend left alone is what the machine has.
	uint16_t* const ram = (uint16_t*) neoWorkRam();
	for (size_t i = 0; i < sizeof(discRam) / 2; i++) {
		ram[i] = (uint16_t) (discRam[i * 2] << 8 | discRam[i * 2 + 1]);
	}
}

void retro_reset(void) {
	if (loaded) {
		hiscoreReset();
		neoPower();
		discRamOut();
	}
}

#define PLAYER(p) \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT, "Left" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP, "Up" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN, "Down" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT, "Right" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B, "A" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A, "B" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_Y, "C" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_X, "D" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START, "Start" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "Coin (MVS) or Select (AES)" },
#define PLAYER_HOME(p) \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT, "Left" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP, "Up" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN, "Down" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT, "Right" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B, "A" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A, "B" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_Y, "C" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_X, "D" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START, "Start" }, \
	{ p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "Select" },
#define CABINET \
	{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2, "Service Coin (MVS)" }, \
	{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2, "Test Button (MVS)" },

// Whether the left stick presses the D-pad.
static bool stickDpad(void) {
	return stickFree() && !optionIs(environ_cb, "arq_neo_left_stick_dpad", "disabled");
}

// Whether the Button Combos option is on and the board leaves L, R, L3 and R3 free.
static bool combos(void) {
	return optionIs(environ_cb, "arq_neo_macros", "enabled")
		&& (disc || (neoSlots() <= 1 && neoControls() != NEO_CONTROLS_PANEL && neoControls() != NEO_CONTROLS_MAHJONG));
}

// The buttons each kind of cabinet uses. The mahjong panel's keys are the keyboard's, as MAME has them:
// A-N, Left Alt Pon, Space Chi, Left Ctrl Kan, Z Ron, Left Shift Reach, 1 Start.
static void setDescriptors(void) {
	static const struct retro_input_descriptor joysticks[] = {
		PLAYER(0) PLAYER(1) CABINET { 0, 0, 0, 0, NULL },
	};
	static const struct retro_input_descriptor four[] = {
		PLAYER(0) PLAYER(1) PLAYER(2) PLAYER(3) CABINET { 0, 0, 0, 0, NULL },
	};
	static const struct retro_input_descriptor mahjong[] = {
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START, "Start" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "Coin (MVS) or Select (AES)" },
		PLAYER(1) CABINET { 0, 0, 0, 0, NULL },
	};
	static const struct retro_input_descriptor dial[] = {
		PLAYER(0) PLAYER(1)
		{ 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, "Dial (or the mouse)" },
		{ 1, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, "Dial" },
		CABINET { 0, 0, 0, 0, NULL },
	};
	static const struct retro_input_descriptor trackball[] = {
		{ 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, "Trackball X (or the mouse)" },
		{ 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y, "Trackball Y (or the mouse)" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B, "Button 1" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A, "Button 2" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START, "Start" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "Coin" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B, "Button 1" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A, "Button 2" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "Coin" },
		CABINET { 0, 0, 0, 0, NULL },
	};
	static const struct retro_input_descriptor panel[] = {
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT, "Left" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP, "Up" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN, "Down" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT, "Right" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B, "Payout Table / Big" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A, "Bet / Small" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_Y, "Stop / Double Up" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_X, "Start / Collect" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "Coin 1" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "Coin 2" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L, "Operator Menu" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R, "Clear Credit" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R3, "Hopper Out" },
		CABINET { 0, 0, 0, 0, NULL },
	};
	// A multi-slot board's next and previous game buttons, on player 1's R and L.
	static const struct retro_input_descriptor slots[] = {
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R, "Next Game" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L, "Previous Game" },
	};
	// The Neo Geo CD's two pads.
	static const struct retro_input_descriptor home[] = {
		PLAYER_HOME(0) PLAYER_HOME(1) { 0, 0, 0, 0, NULL },
	};
	const struct retro_input_descriptor* list = joysticks;
	switch (disc ? -1 : neoControls()) {
	case -1:
		list = home;
		break;
	case NEO_CONTROLS_FOUR_PLAYERS:
		list = four;
		break;
	case NEO_CONTROLS_MAHJONG:
		list = mahjong;
		break;
	case NEO_CONTROLS_DIAL:
		list = dial;
		break;
	case NEO_CONTROLS_TRACKBALL:
		list = trackball;
		break;
	case NEO_CONTROLS_PANEL:
		list = panel;
		break;
	}
	static const struct {
		unsigned id;
		const char* description;
	} comboButtons[] = {
		{ RETRO_DEVICE_ID_JOYPAD_L, "A+B" }, { RETRO_DEVICE_ID_JOYPAD_R, "C+D" },
		{ RETRO_DEVICE_ID_JOYPAD_L3, "A+B+C" }, { RETRO_DEVICE_ID_JOYPAD_R3, "B+C+D" },
	};
	bool const slotButtons = !disc && neoSlots() > 1 && neoControls() != NEO_CONTROLS_PANEL;
	if (slotButtons || combos() || stickDpad()) {
		static struct retro_input_descriptor more[96];
		size_t const most = sizeof(more) / sizeof(more[0]) - 1;
		size_t n = 0;
		while (list[n].description && n < most) {
			more[n] = list[n];
			n++;
		}
		for (unsigned i = 0; slotButtons && i < 2 && n < most; i++) {
			more[n++] = slots[i];
		}
		unsigned const players = !disc && neoControls() == NEO_CONTROLS_FOUR_PLAYERS ? 4 : 2;
		for (unsigned p = 0; combos() && p < players; p++) {
			for (size_t i = 0; i < sizeof(comboButtons) / sizeof(comboButtons[0]) && n < most; i++) {
				more[n++] = (struct retro_input_descriptor) { p, RETRO_DEVICE_JOYPAD, 0, comboButtons[i].id, comboButtons[i].description };
			}
		}
		// The left stick, for each player with a joystick. The dial's list has its left and right already.
		bool const dials = !disc && neoControls() == NEO_CONTROLS_DIAL;
		size_t const listed = n;
		for (size_t i = 0; stickDpad() && dials && i < listed; i++) {
			if (more[i].device == RETRO_DEVICE_ANALOG) {
				more[i].description = more[i].port ? "Dial, Left / Right" : "Dial (or the mouse), Left / Right";
			}
		}
		for (size_t i = 0; stickDpad() && i < listed && n + 2 <= most; i++) {
			if (more[i].device == RETRO_DEVICE_JOYPAD && more[i].id == RETRO_DEVICE_ID_JOYPAD_LEFT) {
				if (!dials) {
					more[n++] = (struct retro_input_descriptor) { more[i].port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT,
						RETRO_DEVICE_ID_ANALOG_X, "Left / Right" };
				}
				more[n++] = (struct retro_input_descriptor) { more[i].port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT,
					RETRO_DEVICE_ID_ANALOG_Y, "Up / Down" };
			}
		}
		more[n] = (struct retro_input_descriptor) {0, 0, 0, 0, NULL};
		list = more;
	}
	environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, (void*) list);
}
#undef PLAYER
#undef PLAYER_HOME
#undef CABINET

// The drive's speed: the option's number.
static void setCdSpeed(void) {
	const char* const value = optionValue(environ_cb, "arq_neo_cd_speed");
	neoCdSpeed(value ? (unsigned) atoi(value) : 1);
}

// The mode, and whether Fast's picture has its thread.
static void setMode(void) {
	int const mode = optionIs(environ_cb, "arq_neo_mode", "exact") ? NEO_MODE_EXACT
		: optionIs(environ_cb, "arq_neo_mode", "balanced") ? NEO_MODE_BALANCED : NEO_MODE_FAST;
	neoSetMode(mode, !optionIs(environ_cb, "arq_neo_threads", "disabled"));
}

// The CPU clock, the sprite limit, the layers and the sound's channels.
static void setSpeedAndLayers(void) {
	const char* const clock = optionValue(environ_cb, "arq_neo_cpu_clock");
	neoCpuSpeed(clock ? (unsigned) atoi(clock) : 100);
	neoVideoOptions(optionIs(environ_cb, "arq_neo_sprite_limit", "none"), optionIs(environ_cb, "arq_neo_layer_sprites", "disabled"),
		optionIs(environ_cb, "arq_neo_layer_fix", "disabled"));
	static const struct {
		const char* key;
		unsigned bit;
	} channels[] = {
		{"arq_neo_sound_fm", NEO_MUTE_FM}, {"arq_neo_sound_ssg", NEO_MUTE_SSG}, {"arq_neo_sound_adpcm_a", NEO_MUTE_ADPCM_A},
		{"arq_neo_sound_adpcm_b", NEO_MUTE_ADPCM_B}, {"arq_neo_sound_cd", NEO_MUTE_CD},
	};
	unsigned mute = 0;
	for (size_t i = 0; i < sizeof(channels) / sizeof(channels[0]); i++) {
		if (optionIs(environ_cb, channels[i].key, "disabled")) {
			mute |= channels[i].bit;
		}
	}
	neoSoundMute(mute);
}

// The work RAM for achievements and cheat search: 64 KB at 0x100000, and on the Neo Geo CD the 2 MB of
// program RAM around it. A cartridge's words are in the host's order, as the core its achievement sets
// were made with gives them, and so is the program RAM; a disc's work RAM is discRam. For the Neo Geo CD
// rcheevos looks up 0x100000-0x10ffff in the map, and takes the first part that has it.
static void setMemoryMap(void) {
	static struct retro_memory_descriptor descriptors[2];
	static struct retro_memory_map map = { descriptors, 0 };
	memset(descriptors, 0, sizeof(descriptors));
	if (disc) {
		descriptors[0] = (struct retro_memory_descriptor) { RETRO_MEMDESC_SYSTEM_RAM | RETRO_MEMDESC_BIGENDIAN, discRam, 0, 0x100000, 0, 0, 0x10000, "W" };
		descriptors[1] = (struct retro_memory_descriptor) { 0, neoProgramRam(), 0, 0x000000, 0, 0, 0x200000, "P" };
		map.num_descriptors = 2;
	} else {
		descriptors[0] = (struct retro_memory_descriptor) { RETRO_MEMDESC_SYSTEM_RAM, neoWorkRam(), 0, 0x100000, 0, 0, 0x10000, NULL };
		map.num_descriptors = 1;
	}
	environ_cb(RETRO_ENVIRONMENT_SET_MEMORY_MAPS, &map);
}

bool retro_load_game(const struct retro_game_info* game) {
	if (!game || !game->path) {
		return false;
	}
	enum retro_pixel_format format = RETRO_PIXEL_FORMAT_XRGB8888;
	if (!environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format)) {
		return false;
	}
	const char* systemFolder = NULL;
	environ_cb(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &systemFolder);
	// A multi-slot board's list is an MVS's whatever the option says; a disc the Neo Geo CD's.
	bool const isDisc = neoIsDisc(game->path);
	int const system = isDisc || (!neoIsSlotList(game->path) && optionIs(environ_cb, "arq_neo_system", "aes")) ? NEO_SYSTEM_AES
		: NEO_SYSTEM_MVS;
	if (isDisc && archiveIs(game->path) && !archiveStart(game->path)) {
		return false;
	}
	const char* const model = optionValue(environ_cb, "arq_neo_cd_model");
	const char* const region = optionValue(environ_cb, "arq_neo_cd_region");
	struct NeoConfig const config = {
		system, chosenBios(system), systemFolder,
		model && !strcmp(model, "front") ? NEO_CD_FRONT : model && !strcmp(model, "top") ? NEO_CD_TOP : NEO_CD_Z,
		region && !strcmp(region, "japan") ? NEO_REGION_JAPAN : region && !strcmp(region, "europe") ? NEO_REGION_EUROPE : NEO_REGION_USA,
		model && !strcmp(model, "universe"),
		archive ? archiveImage(archive) : NULL,
	};
	setClock();
	setCdSpeed();
	setMode();
	setSpeedAndLayers();
	char problem[1024];
	if (!neoLoad(game->path, &config, problem, sizeof(problem))) {
		arqLoadError(environ_cb, log_cb, "arqNEO", "%s", problem);
		archiveDone();
		return false;
	}
	loaded = true;
	system_ = system;
	inputReset();
	disc = isDisc;
	neoCardInsert(!optionIs(environ_cb, "arq_neo_memory_card", "disabled"));
	setDescriptors();
	showOptions();
	discRamOut();
	setMemoryMap();
	bool achievements = true;
	environ_cb(RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS, &achievements);
	readCrop();
	if (!disc && neoGame.set && !optionIs(environ_cb, "arq_neo_hiscores", "disabled")) {
		const char* saveFolder = NULL;
		environ_cb(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &saveFolder);
		hiscoreStart(systemFolder, saveFolder, game->path, neoGame.set->name);
	}
	if (log_cb && disc) {
		log_cb(RETRO_LOG_INFO, "arqNEO: a disc on the Neo Geo CD, %s%s%s\n",
			neoBios.universe ? "the Universe BIOS" : "SNK's BIOS", problem[0] ? "; " : "", problem);
	} else if (log_cb) {
		char board[64];
		log_cb(RETRO_LOG_INFO, "arqNEO: %s%s, %s, BIOS %s%s%s\n", neoCartName(neoGame.cart, board, sizeof(board)),
			neoGame.set && neoGame.set->parent ? " (a clone)" : "", system == NEO_SYSTEM_AES ? "AES" : "MVS",
			neoBios.main ? neoBios.main->label : "the set's own", problem[0] ? "; " : "", problem);
		if (neoGame.badDumps) {
			log_cb(RETRO_LOG_WARN, "arqNEO: %d of its files are dumps MAME marks as bad\n", neoGame.badDumps);
		}
	}
	return true;
}

bool retro_load_game_special(unsigned type, const struct retro_game_info* info, size_t num) {
	(void) type;
	(void) info;
	(void) num;
	return false;
}

void retro_unload_game(void) {
	hiscoreStop();
	loaded = disc = false;
	neoUnload();
	archiveDone();
}

unsigned retro_get_region(void) {
	return RETRO_REGION_NTSC;
}

// An analog stick's push as a count a frame, up to most either way.
static int stickCount(unsigned port, unsigned axis, int most) {
	int const v = input_state_cb(port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, axis);
	if (v > -4096 && v < 4096) {
		return 0;  // the dead zone
	}
	return v * most / 32768;
}

static void readMahjong(void) {
	static const struct {
		unsigned key;
		uint32_t bit;
	} keys[] = {
		{RETROK_a, NEO_MJ_A}, {RETROK_b, NEO_MJ_B}, {RETROK_c, NEO_MJ_C}, {RETROK_d, NEO_MJ_D},
		{RETROK_e, NEO_MJ_E}, {RETROK_f, NEO_MJ_F}, {RETROK_g, NEO_MJ_G}, {RETROK_h, NEO_MJ_H},
		{RETROK_i, NEO_MJ_I}, {RETROK_j, NEO_MJ_J}, {RETROK_k, NEO_MJ_K}, {RETROK_l, NEO_MJ_L},
		{RETROK_m, NEO_MJ_M}, {RETROK_n, NEO_MJ_N}, {RETROK_LALT, NEO_MJ_PON}, {RETROK_SPACE, NEO_MJ_CHI},
		{RETROK_LCTRL, NEO_MJ_KAN}, {RETROK_z, NEO_MJ_RON}, {RETROK_LSHIFT, NEO_MJ_REACH},
	};
	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
		if (input_state_cb(0, RETRO_DEVICE_KEYBOARD, 0, keys[i].key)) {
			neoInput.mahjong |= keys[i].bit;
		}
	}
	if (input_state_cb(0, RETRO_DEVICE_KEYBOARD, 0, RETROK_1)) {
		neoInput.start |= 1;
	}
}

// The buttons the Turbo Buttons option names.
static uint8_t turboButtons(void) {
	static const struct {
		const char* value;
		uint8_t bits;
	} choices[] = {
		{"a", NEO_A}, {"b", NEO_B}, {"c", NEO_C}, {"d", NEO_D}, {"ab", NEO_A | NEO_B}, {"all", NEO_A | NEO_B | NEO_C | NEO_D},
	};
	for (size_t i = 0; i < sizeof(choices) / sizeof(choices[0]); i++) {
		if (optionIs(environ_cb, "arq_neo_turbo", choices[i].value)) {
			return choices[i].bits;
		}
	}
	return 0;
}

static void readInput(void) {
	memset(&neoInput, 0, sizeof(neoInput));
	bool const aes = system_ == NEO_SYSTEM_AES;
	int const controls = neoControls();
	unsigned const players = controls == NEO_CONTROLS_FOUR_PLAYERS ? 4 : 2;
	// A turbo button is held for the rate's frames, then let go for as many.
	const char* const rate = optionValue(environ_cb, "arq_neo_turbo_rate");
	unsigned const frames = rate && atoi(rate) > 0 ? (unsigned) atoi(rate) : 2;
	uint8_t const released = (inputKept.turboFrame++ / frames) & 1 ? turboButtons() : 0;
	bool const useCombos = combos(), useStick = stickDpad();
	for (unsigned p = 0; p < players; p++) {
		static const struct {
			unsigned id;
			uint8_t bit;
		} map[] = {
			{RETRO_DEVICE_ID_JOYPAD_UP, NEO_UP}, {RETRO_DEVICE_ID_JOYPAD_DOWN, NEO_DOWN},
			{RETRO_DEVICE_ID_JOYPAD_LEFT, NEO_LEFT}, {RETRO_DEVICE_ID_JOYPAD_RIGHT, NEO_RIGHT},
			{RETRO_DEVICE_ID_JOYPAD_B, NEO_A}, {RETRO_DEVICE_ID_JOYPAD_A, NEO_B},
			{RETRO_DEVICE_ID_JOYPAD_Y, NEO_C}, {RETRO_DEVICE_ID_JOYPAD_X, NEO_D},
		};
		unsigned const stick = useStick ? stickDpadHeld(input_state_cb, p) : 0;
		for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
			if (input_state_cb(p, RETRO_DEVICE_JOYPAD, 0, map[i].id) || (stick >> map[i].id & 1)) {
				neoInput.joypad[p] |= map[i].bit;
			}
		}
		neoInput.joypad[p] &= (uint8_t) ~released;
		static const struct {
			unsigned id;
			uint8_t bits;
		} comboMap[] = {
			{RETRO_DEVICE_ID_JOYPAD_L, NEO_A | NEO_B}, {RETRO_DEVICE_ID_JOYPAD_R, NEO_C | NEO_D},
			{RETRO_DEVICE_ID_JOYPAD_L3, NEO_A | NEO_B | NEO_C}, {RETRO_DEVICE_ID_JOYPAD_R3, NEO_B | NEO_C | NEO_D},
		};
		for (size_t i = 0; useCombos && i < sizeof(comboMap) / sizeof(comboMap[0]); i++) {
			if (input_state_cb(p, RETRO_DEVICE_JOYPAD, 0, comboMap[i].id)) {
				neoInput.joypad[p] |= comboMap[i].bits;
			}
		}
		if (input_state_cb(p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START)) {
			neoInput.start |= (uint8_t) (1 << p);
		}
		if (input_state_cb(p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT)) {
			if (aes) {
				neoInput.select |= (uint8_t) (1 << p);
			} else {
				neoInput.coin |= (uint8_t) (1 << p);
			}
		}
	}
	switch (controls) {
	case NEO_CONTROLS_MAHJONG:
		readMahjong();
		break;
	case NEO_CONTROLS_DIAL:
		inputKept.dial[0] = (uint8_t) (inputKept.dial[0] + input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_X));
		for (unsigned p = 0; p < 2; p++) {
			inputKept.dial[p] = (uint8_t) (inputKept.dial[p] + stickCount(p, RETRO_DEVICE_ID_ANALOG_X, 6));
			neoInput.dial[p] = inputKept.dial[p];
		}
		break;
	case NEO_CONTROLS_TRACKBALL:
		inputKept.trackball[0] = (uint8_t) (inputKept.trackball[0] + input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_X) +
			stickCount(0, RETRO_DEVICE_ID_ANALOG_X, 8));
		inputKept.trackball[1] = (uint8_t) (inputKept.trackball[1] + input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_Y) +
			stickCount(0, RETRO_DEVICE_ID_ANALOG_Y, 8));
		neoInput.trackball[0] = inputKept.trackball[0];
		neoInput.trackball[1] = inputKept.trackball[1];
		break;
	case NEO_CONTROLS_PANEL:
		if (input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L)) {
			neoInput.panel |= NEO_PANEL_MENU;
		}
		if (input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R)) {
			neoInput.panel |= NEO_PANEL_CLEAR;
		}
		if (input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R3)) {
			neoInput.panel |= NEO_PANEL_HOPPER;
		}
		break;
	}
	if (neoSlots() > 1 && controls != NEO_CONTROLS_PANEL) {
		// The multi-slot board's next and previous game buttons (selects 1 and 2 there).
		if (input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R)) {
			neoInput.select |= 1;
		}
		if (input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L)) {
			neoInput.select |= 2;
		}
	}
	if (!aes) {
		neoInput.service = (uint8_t) !!input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2);
		neoInput.test = (uint8_t) !!input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2);
		static const struct {
			const char* key;
			uint8_t bit;
		} switches[] = {
			{"arq_neo_dip_setting", 1 << 0}, {"arq_neo_dip_cabinet", 1 << 1}, {"arq_neo_dip_mahjong", 1 << 2},
			{"arq_neo_free_play", 1 << 6}, {"arq_neo_dip_freeze", 1 << 7},
		};
		for (size_t i = 0; i < sizeof(switches) / sizeof(switches[0]); i++) {
			if (optionIs(environ_cb, switches[i].key, "enabled") ||
				(optionIs(environ_cb, switches[i].key, "auto") && (neoCabinetSwitches() & switches[i].bit))) {
				neoInput.dip |= switches[i].bit;
			}
		}
	}
}

// Cheats: codes of an address and a byte or a word, "AAAAAA:VV", "AAAAAA:VVVV" or with a space for the
// colon, joined by '+', written into memory before each frame.
#define MOST_CHEATS 256
static struct {
	uint32_t address;
	uint8_t value;
} cheats[MOST_CHEATS];
static unsigned cheatCount;

static void applyCheats(void) {
	for (unsigned i = 0; i < cheatCount; i++) {
		neoPoke(cheats[i].address, cheats[i].value);
	}
}

void retro_cheat_reset(void) {
	cheatCount = 0;
}

void retro_cheat_set(unsigned index, bool enabled, const char* code) {
	(void) index;
	if (!enabled || !code) {
		return;
	}
	while (*code) {
		char* end;
		unsigned long const address = strtoul(code, &end, 16);
		if (end == code || (*end != ':' && *end != ' ' && *end != '-')) {
			break;
		}
		const char* const valueAt = end + 1;
		unsigned long const value = strtoul(valueAt, &end, 16);
		size_t const digits = (size_t) (end - valueAt);
		if (!digits || digits > 4) {
			break;
		}
		// A word's high byte first, as the 68000 keeps it.
		for (size_t b = digits > 2 ? 2 : 1; b-- > 0 && cheatCount < MOST_CHEATS;) {
			cheats[cheatCount].address = (uint32_t) (address + (digits > 2 ? 1 - b : 0));
			cheats[cheatCount++].value = (uint8_t) (value >> (8 * b));
		}
		while (*end && (*end == '+' || isspace((unsigned char) *end))) {
			end++;
		}
		code = end;
	}
	if (log_cb && cheatCount) {
		log_cb(RETRO_LOG_INFO, "arqNEO: %u cheat writes a frame\n", cheatCount);
	}
}

void retro_run(void) {
	optionsRefresh(environ_cb);
	neoCardInsert(!optionIs(environ_cb, "arq_neo_memory_card", "disabled"));
	setCdSpeed();
	setMode();
	setSpeedAndLayers();
	static bool combosWere, stickWas;
	if (combos() != combosWere || stickDpad() != stickWas) {
		combosWere = combos();
		stickWas = stickDpad();
		setDescriptors();
	}
	unsigned const sides = cropSides, lines = cropLines;
	readCrop();
	if (sides != cropSides || lines != cropLines) {
		struct retro_game_geometry g = geometry();
		environ_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &g);
	}
	input_poll_cb();
	readInput();
	discRamIn();
	applyCheats();
	// A frame the frontend won't show (run-ahead's, or netplay catching up) isn't drawn.
	int shown = RETRO_AV_ENABLE_VIDEO;
	bool dupe = false;
	neoPictureSkipped = (environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &shown) && !(shown & RETRO_AV_ENABLE_VIDEO) &&
		environ_cb(RETRO_ENVIRONMENT_GET_CAN_DUPE, &dupe) && dupe);
	neoRunFrame();
	hiscoreFrame();
	discRamOut();
	if (!neoPictureSkipped && optionIs(environ_cb, "arq_neo_displays", "enabled")) {
		neoDrawDisplays(cropSides, cropLines);
	}
	video_cb(neoPictureSkipped ? NULL : neoVideo + cropLines * NEO_VIDEO_WIDTH + cropSides, NEO_VIDEO_WIDTH - 2 * cropSides, NEO_VIDEO_HEIGHT - 2 * cropLines,
		NEO_VIDEO_WIDTH * sizeof(uint32_t));
	if (neoAudioCount) {
		audio_batch_cb(neoAudio, neoAudioCount);
	}
}

size_t retro_serialize_size(void) {
	return neoStateSize() + sizeof(inputKept);
}

// What a state is for, from a newer libretro.h than the one here: enum retro_savestate_context's.
enum { GET_SAVESTATE_CONTEXT = 72 | RETRO_ENVIRONMENT_EXPERIMENTAL, RUNAHEAD_SAME_INSTANCE = 1 };

bool retro_serialize(void* data, size_t size) {
	if (!loaded || size < retro_serialize_size()) {
		return false;
	}
	// Run-ahead's states (and preemptive frames') are only for this core as it runs, and made every frame.
	int context = 0;
	if (environ_cb(GET_SAVESTATE_CONTEXT, &context) && context == RUNAHEAD_SAME_INSTANCE) {
		neoStateSaveQuick(data);
	} else {
		neoStateSave(data);
	}
	memcpy(inputKept.tag, inputTag, sizeof(inputTag));
	memcpy((uint8_t*) data + neoStateSize(), &inputKept, sizeof(inputKept));
	return true;
}

bool retro_unserialize(const void* data, size_t size) {
	if (!loaded || !neoStateLoad(data, size)) {
		return false;
	}
	// A state from 1.5 or before ends with the machine's: the counts then go on from where they are.
	const uint8_t* const kept = (const uint8_t*) data + neoStateSize();
	if (size >= retro_serialize_size() && !memcmp(kept, inputTag, sizeof(inputTag))) {
		memcpy(&inputKept, kept, sizeof(inputKept));
	}
	discRamOut();
	return true;
}

void* retro_get_memory_data(unsigned id) {
	if (id == RETRO_MEMORY_SAVE_RAM && loaded) {
		return neoSaveData();
	}
	if (id == RETRO_MEMORY_SYSTEM_RAM && loaded) {
		return disc ? discRam : neoWorkRam();
	}
	return NULL;
}

size_t retro_get_memory_size(unsigned id) {
	if (id == RETRO_MEMORY_SAVE_RAM && loaded) {
		return neoSaveSize();
	}
	if (id == RETRO_MEMORY_SYSTEM_RAM && loaded) {
		return 0x10000;
	}
	return 0;
}
