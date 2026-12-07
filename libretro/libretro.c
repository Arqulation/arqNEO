/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// arqNEO as a libretro core: a set's zip (MAME's split sets, with the parent's zip beside a clone's) or
// a .neo file, with the BIOS zip beside it or in the frontend's system folder.

#include "neo.h"
#include "files.h"
#include "libretro.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static retro_environment_t environ_cb;
static retro_video_refresh_t video_cb;
static retro_audio_sample_batch_t audio_batch_cb;
static retro_input_poll_t input_poll_cb;
static retro_input_state_t input_state_cb;
static retro_log_printf_t log_cb;

static bool loaded;

void retro_set_environment(retro_environment_t cb) {
	environ_cb = cb;
	struct retro_log_callback log;
	if (cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &log)) {
		log_cb = log.log;
	}
	bool noGame = false;
	cb(RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME, &noGame);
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

void retro_reset(void) {
	if (loaded) {
		neoPower();
	}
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
	struct NeoConfig const config = {NEO_SYSTEM_MVS, -1, systemFolder};
	char problem[1024];
	if (!neoLoad(game->path, &config, problem, sizeof(problem))) {
		arqLoadError(environ_cb, log_cb, "arqNEO", "%s", problem);
		return false;
	}
	loaded = true;
	if (log_cb) {
		char board[64];
		log_cb(RETRO_LOG_INFO, "arqNEO: %s%s, BIOS %s%s%s\n", neoCartName(neoGame.cart, board, sizeof(board)),
			neoGame.set && neoGame.set->parent ? " (a clone)" : "", neoBios.main ? neoBios.main->label : "the set's own",
			problem[0] ? "; " : "", problem);
		if (neoGame.badDumps) {
			log_cb(RETRO_LOG_WARN, "arqNEO: %d of its files are dumps MAME marks as bad\n", neoGame.badDumps);
		}
	}
	struct retro_message m = {"arqNEO: the cartridge is loaded, but the Neo Geo isn't emulated yet", 300};
	environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &m);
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

void retro_run(void) {
	input_poll_cb();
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
	(void) id;
	return NULL;
}

size_t retro_get_memory_size(unsigned id) {
	(void) id;
	return 0;
}
