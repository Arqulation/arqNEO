/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// arqNEO as a libretro core: a set's zip (MAME's split sets, with the parent's zip beside a clone's) or
// a .neo file, with the BIOS zip beside it or in the frontend's system folder.
//
// The save file is the MVS's battery-backed RAM and the memory card together (neoSaveData), which the
// frontend reads and writes in place. The MVS's calendar starts at the host's local time.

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
static int system_;  // enum NeoSystem, the one loaded

// Options (Arqulators' docs/OPTIONS.md). The BIOS lists are filled from neoBiosFiles, by MAME's names.

static struct retro_core_option_v2_definition optionDefinitions[] = {
	{ "arq_neo_system", "System", NULL,
		"The arcade board, with coins and its BIOS's settings, or the home console. A disc always plays on the "
		"Neo Geo CD. Applies on Restart.",
		NULL, "system", { { "mvs", "MVS (Arcade)" }, { "aes", "AES (Home)" }, { NULL, NULL } }, "mvs" },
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
	{ "arq_neo_memory_card", "Memory Card", NULL,
		"A memory card in the slot, kept in the game's save file. Home games save to it; on the MVS it carries "
		"a player's progress.",
		NULL, "media", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ NULL, NULL, NULL, NULL, NULL, NULL, { { NULL, NULL } }, NULL },
};

static struct retro_core_option_v2_category categories[] = {
	{ "system", "System", "The MVS or the AES, its BIOS, and free play." },
	{ "media", "Media and Saves", "The memory card." },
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

// Only the options for the system played, or all of them without a game.
static bool showOptions(void) {
	bool const aes = loaded ? system_ == NEO_SYSTEM_AES : optionIs(environ_cb, "arq_neo_system", "aes");
	for (const struct retro_core_option_v2_definition* d = optionDefinitions; d->key; d++) {
		bool show = true;
		if (!strcmp(d->key, "arq_neo_bios_mvs") || !strcmp(d->key, "arq_neo_free_play")) {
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
		{ pads, 1 }, { pads, 1 }, { NULL, 0 },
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
	info->valid_extensions = "zip|neo";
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

static void setDescriptors(void) {
	static const struct retro_input_descriptor descriptors[] = {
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
		PLAYER(0)
		PLAYER(1)
#undef PLAYER
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2, "Service Coin (MVS)" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2, "Test Button (MVS)" },
		{ 0, 0, 0, 0, NULL },
	};
	environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, (void*) descriptors);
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
	int const system = optionIs(environ_cb, "arq_neo_system", "aes") ? NEO_SYSTEM_AES : NEO_SYSTEM_MVS;
	struct NeoConfig const config = {system, chosenBios(system), systemFolder};
	setClock();
	char problem[1024];
	if (!neoLoad(game->path, &config, problem, sizeof(problem))) {
		arqLoadError(environ_cb, log_cb, "arqNEO", "%s", problem);
		return false;
	}
	loaded = true;
	system_ = system;
	neoCardInsert(!optionIs(environ_cb, "arq_neo_memory_card", "disabled"));
	setDescriptors();
	showOptions();
	if (log_cb) {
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
	loaded = false;
	neoUnload();
}

unsigned retro_get_region(void) {
	return RETRO_REGION_NTSC;
}

static void readInput(void) {
	memset(&neoInput, 0, sizeof(neoInput));
	bool const aes = system_ == NEO_SYSTEM_AES;
	for (unsigned p = 0; p < 2; p++) {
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
	if (!aes) {
		neoInput.service = (uint8_t) !!input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2);
		neoInput.test = (uint8_t) !!input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2);
		if (optionIs(environ_cb, "arq_neo_free_play", "enabled")) {
			neoInput.dip |= 1 << 6;  // switch 7
		}
	}
}

void retro_run(void) {
	optionsRefresh(environ_cb);
	neoCardInsert(!optionIs(environ_cb, "arq_neo_memory_card", "disabled"));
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
		return NEO_SAVE_SIZE;
	}
	return 0;
}
