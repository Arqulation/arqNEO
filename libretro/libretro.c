/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// arqNEO as a libretro core: a set's zip (MAME's split sets, with the parent's zip beside a clone's) or
// a .neo file, with the BIOS zip beside it or in the frontend's system folder; or a disc (a .cue, .chd,
// .iso, .ccd or .m3u, or a zip or .7z holding one) on the Neo Geo CD, with its BIOS in the system folder.
//
// The save file is the MVS's battery-backed RAM and the memory card together (neoSaveData), or the Neo
// Geo CD's internal memory card, which the frontend reads and writes in place. The MVS's calendar starts
// at the host's local time.

#include "neo.h"
#include "files.h"
#include "libretro.h"
#include "options.h"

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
		"mahjong games.",
		NULL, "system", { { "auto", "Automatic" }, { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } }, "auto" },
	{ "arq_neo_dip_freeze", "Freeze Switch", NULL,
		"The MVS's DIP switch 8: holds the game still while on.",
		NULL, "system", { { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } }, "disabled" },
	{ "arq_neo_threads", "Fast Mode Threads", NULL,
		"Fast mode's picture drawn on a thread of its own, as the device's cores allow. Off keeps it on the "
		"main thread, for devices whose cores are busy.",
		NULL, "system_performance", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_neo_cd_speed", "CD Read Speed", NULL,
		"At 2x the Neo Geo CD's drive reads a game's data twice as fast as the model's own (the CDZ's double "
		"speed, the others' single), so it loads sooner; CD audio plays as it does.",
		NULL, "media", { { "1x", "The Model's" }, { "2x", "2x Faster" }, { NULL, NULL } }, "1x" },
	{ "arq_neo_memory_card", "Memory Card", NULL,
		"A memory card in the slot, kept in the game's save file. Home games save to it; on the MVS it carries "
		"a player's progress.",
		NULL, "media", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ NULL, NULL, NULL, NULL, NULL, NULL, { { NULL, NULL } }, NULL },
};

static struct retro_core_option_v2_category categories[] = {
	{ "system", "System", "The mode, the MVS, the AES or the Neo Geo CD, its BIOS, and the MVS's DIP switches." },
	{ "system_performance", "System: Performance", "Fast mode's thread." },
	{ "media", "Media and Saves", "The Neo Geo CD's drive, and the memory card." },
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
		} else if (!strncmp(d->key, "arq_neo_cd_", 11)) {
			show = !loaded || disc;
		} else if (!strcmp(d->key, "arq_neo_memory_card")) {
			show = !loaded || !disc;
		} else if (loaded && disc) {
			show = false;  // the cartridge systems'
		} else if (!strcmp(d->key, "arq_neo_bios_mvs") || !strcmp(d->key, "arq_neo_free_play") || !strncmp(d->key, "arq_neo_dip_", 12)) {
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

void retro_deinit(void) {
	neoUnload();
}

unsigned retro_api_version(void) {
	return RETRO_API_VERSION;
}

void retro_get_system_info(struct retro_system_info* info) {
	memset(info, 0, sizeof(*info));
	info->library_name = "arqNEO";
	info->library_version = ARQ_NEO_VERSION;
	info->valid_extensions = "zip|neo|mvs|cue|chd|iso|ccd|m3u|7z";
	info->need_fullpath = true;
	info->block_extract = true;
}

void retro_get_system_av_info(struct retro_system_av_info* info) {
	memset(info, 0, sizeof(*info));
	info->geometry.base_width = NEO_VIDEO_WIDTH;
	info->geometry.base_height = NEO_VIDEO_HEIGHT;
	info->geometry.max_width = NEO_VIDEO_WIDTH;
	info->geometry.max_height = NEO_VIDEO_HEIGHT;
	info->geometry.aspect_ratio = 4.0f / 3.0f;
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

void retro_reset(void) {
	if (loaded) {
		neoPower();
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
	if (disc) {
		environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, (void*) home);
		return;
	}
	const struct retro_input_descriptor* list = joysticks;
	switch (neoControls()) {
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
	static struct retro_input_descriptor withSlots[64];
	if (neoSlots() > 1 && neoControls() != NEO_CONTROLS_PANEL) {
		size_t n = 0;
		while (list[n].description && n + 3 < sizeof(withSlots) / sizeof(withSlots[0])) {
			withSlots[n] = list[n];
			n++;
		}
		withSlots[n++] = slots[0];
		withSlots[n++] = slots[1];
		withSlots[n] = (struct retro_input_descriptor) {0, 0, 0, 0, NULL};
		list = withSlots;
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
	const char* const model = optionValue(environ_cb, "arq_neo_cd_model");
	const char* const region = optionValue(environ_cb, "arq_neo_cd_region");
	struct NeoConfig const config = {
		system, chosenBios(system), systemFolder,
		model && !strcmp(model, "front") ? NEO_CD_FRONT : model && !strcmp(model, "top") ? NEO_CD_TOP : NEO_CD_Z,
		region && !strcmp(region, "japan") ? NEO_REGION_JAPAN : region && !strcmp(region, "europe") ? NEO_REGION_EUROPE : NEO_REGION_USA,
		model && !strcmp(model, "universe"),
	};
	setClock();
	setCdSpeed();
	setMode();
	char problem[1024];
	if (!neoLoad(game->path, &config, problem, sizeof(problem))) {
		arqLoadError(environ_cb, log_cb, "arqNEO", "%s", problem);
		return false;
	}
	loaded = true;
	system_ = system;
	disc = isDisc;
	neoCardInsert(!optionIs(environ_cb, "arq_neo_memory_card", "disabled"));
	setDescriptors();
	showOptions();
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
	loaded = disc = false;
	neoUnload();
}

unsigned retro_get_region(void) {
	return RETRO_REGION_NTSC;
}

// The dials' and the trackball's counts, kept from frame to frame.
static uint8_t dialCount[2], trackballCount[2];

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

static void readInput(void) {
	memset(&neoInput, 0, sizeof(neoInput));
	bool const aes = system_ == NEO_SYSTEM_AES;
	int const controls = neoControls();
	unsigned const players = controls == NEO_CONTROLS_FOUR_PLAYERS ? 4 : 2;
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
		for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
			if (input_state_cb(p, RETRO_DEVICE_JOYPAD, 0, map[i].id)) {
				neoInput.joypad[p] |= map[i].bit;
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
		dialCount[0] = (uint8_t) (dialCount[0] + input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_X));
		for (unsigned p = 0; p < 2; p++) {
			dialCount[p] = (uint8_t) (dialCount[p] + stickCount(p, RETRO_DEVICE_ID_ANALOG_X, 6));
			neoInput.dial[p] = dialCount[p];
		}
		break;
	case NEO_CONTROLS_TRACKBALL:
		trackballCount[0] = (uint8_t) (trackballCount[0] + input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_X) +
			stickCount(0, RETRO_DEVICE_ID_ANALOG_X, 8));
		trackballCount[1] = (uint8_t) (trackballCount[1] + input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_Y) +
			stickCount(0, RETRO_DEVICE_ID_ANALOG_Y, 8));
		neoInput.trackball[0] = trackballCount[0];
		neoInput.trackball[1] = trackballCount[1];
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

void retro_run(void) {
	optionsRefresh(environ_cb);
	neoCardInsert(!optionIs(environ_cb, "arq_neo_memory_card", "disabled"));
	setCdSpeed();
	setMode();
	input_poll_cb();
	readInput();
	neoRunFrame();
	video_cb(neoVideo, NEO_VIDEO_WIDTH, NEO_VIDEO_HEIGHT, NEO_VIDEO_WIDTH * sizeof(uint32_t));
	if (neoAudioCount) {
		audio_batch_cb(neoAudio, neoAudioCount);
	}
}

size_t retro_serialize_size(void) {
	return neoStateSize();
}

bool retro_serialize(void* data, size_t size) {
	if (!loaded || size < neoStateSize()) {
		return false;
	}
	neoStateSave(data);
	return true;
}

bool retro_unserialize(const void* data, size_t size) {
	return loaded && neoStateLoad(data, size);
}

void retro_cheat_reset(void) {
}

void retro_cheat_set(unsigned index, bool enabled, const char* code) {
	(void) index;
	(void) enabled;
	(void) code;
}

void* retro_get_memory_data(unsigned id) {
	if (id == RETRO_MEMORY_SAVE_RAM && loaded) {
		return neoSaveData();
	}
	return NULL;
}

size_t retro_get_memory_size(unsigned id) {
	if (id == RETRO_MEMORY_SAVE_RAM && loaded) {
		return neoSaveSize();
	}
	return 0;
}
