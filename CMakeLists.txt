# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later

cmake_minimum_required(VERSION 3.16)
project(arqNEO C)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
# Android: libraries aligned for 16 KB memory pages, which Android 15 devices with them need to load
# them; they load on 4 KB devices as before.
if(ANDROID)
	add_link_options(-Wl,-z,max-page-size=16384)
endif()

# Release builds are optimized across files when linked, the processors and chips of Arqulators with the
# board: up to 6% faster on ARM.
if(CMAKE_BUILD_TYPE STREQUAL "Release")
	include(CheckIPOSupported)
	check_ipo_supported(RESULT ARQ_NEO_IPO LANGUAGES C OUTPUT ARQ_NEO_IPO_WHY)
	if(ARQ_NEO_IPO)
		set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
	endif()
endif()

set(ARQULATORS_TOOLS ON)
add_subdirectory(arqulators)

# The machine: a cartridge's loading (src/sets.c, with the table tools/mksets.py makes in src/sets.inc;
# src/neofile.c for .neo files), its boards' decryption (src/carts.c, src/decrypt.c), the BIOS
# (src/bios.c), and the board (src/neo.c with the 68000 and Z80 of Arqulators, the LSPC, the YM2610,
# the calendar and the memory card), and the Neo Geo CD's own hardware (src/cd.c, with Arqulators' disc
# images). miniz reads the zips (Arqulators builds it with libchdr). Fast mode draws the picture on a
# thread (src/lspcthread.c).
add_library(arq_neo STATIC src/neo.c src/cpu68k.c src/cpuz80.c src/lspc.c src/ym2610.c src/ymsound.c src/rtc.c
	src/card.c src/cartio.c src/sets.c src/zip.c src/bios.c src/neofile.c src/carts.c src/decrypt.c src/bootleg.c
	src/cd.c src/cdquick.c src/lspcthread.c src/displays.c)
target_include_directories(arq_neo PUBLIC src arqulators/deps/libchdr/deps/miniz-3.1.1 PRIVATE arqulators/common)
find_package(Threads REQUIRED)
target_link_libraries(arq_neo PUBLIC miniz m arqulators-disc Threads::Threads ZLIB::ZLIB PRIVATE arqulators-m68k arqulators-z80 arqulators-opn)
target_compile_options(arq_neo PRIVATE -O2 -Wall -Wextra -Wno-unused-function)

# neorun runs a cartridge without a frontend.
add_executable(neorun tools/neorun.c)
target_link_libraries(neorun PRIVATE arq_neo)

# The libretro core, with Arqulators' libretro pieces.
add_library(arq_neo_libretro SHARED libretro/libretro.c libretro/hiscore.c)
target_link_libraries(arq_neo_libretro PRIVATE arq_neo arqulators-libretro)
set_target_properties(arq_neo_libretro PROPERTIES PREFIX "" C_VISIBILITY_PRESET hidden)
# RetroArch for Android lists cores by the _android ending.
if(ANDROID)
	set_target_properties(arq_neo_libretro PROPERTIES OUTPUT_NAME arq_neo_libretro_android)
endif()
if(APPLE)
	# Apple's linker has no version script; it exports by name and refuses undefined names by itself
	target_link_options(arq_neo_libretro PRIVATE -Wl,-exported_symbol,_retro_*)
else()
	target_link_options(arq_neo_libretro PRIVATE -Wl,--version-script=${ARQULATORS_LINK_SCRIPT} -Wl,--no-undefined)
endif()

# The tests: the set table and the decryption's properties; and, given a folder of MAME's sets
# (-DARQ_NEO_SETS=folder), every set there loaded and its regions compared with MAME 0.285's.
enable_testing()
add_executable(tables tests/tables.c)
target_link_libraries(tables PRIVATE arq_neo)
target_compile_options(tables PRIVATE -O2 -Wall -Wextra -Wno-unused-function)
add_test(NAME tables COMMAND tables)
add_executable(regions tests/regions.c)
target_link_libraries(regions PRIVATE arq_neo)
target_compile_options(regions PRIVATE -O2 -Wall -Wextra)
set(ARQ_NEO_SETS "" CACHE PATH "A folder of MAME's Neo Geo sets, for the regions test")
if(ARQ_NEO_SETS)
	add_test(NAME regions COMMAND regions ${CMAKE_CURRENT_SOURCE_DIR}/tests/ref/mame0285-regions.txt ${ARQ_NEO_SETS})
	set_tests_properties(regions PROPERTIES TIMEOUT 3600)
endif()

# arq_neo, the standalone app: Arqulators' (arqulators/app) with the core linked in, named by app.cmake.
option(ARQ_NEO_APP "Build arq_neo, the standalone SDL2 app" OFF)
if(ARQ_NEO_APP)
	arqulators_app(arq_neo-app DESCRIPTOR ${CMAKE_CURRENT_SOURCE_DIR}/app.cmake
		SOURCES libretro/libretro.c libretro/hiscore.c app/hooks.c arqulators/app/hooks/cdreader.c
		INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/libretro
		LIBS arq_neo arqulators-libretro)
endif()
