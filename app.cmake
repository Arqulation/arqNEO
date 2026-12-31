# What the standalone app (Arqulators' app/) is for this core: its names, Android package, look and the
# games it opens. CMake writes them into app-info.h for the C code.
set(APP_ID arq_neo)
set(APP_NAME arqNEO)
set(APP_WORDMARK ARQNEO)
set(APP_ACCENT Teal)
set(APP_JAVA_PACKAGE org.arq_neo.app)
set(APP_JAVA_CLASS Arq_neo)
# Its version, and how it's built: the CMake option that turns it on, and its target.
set(APP_VERSION 1.6)
set(APP_BUILD_OPTION ARQ_NEO_APP)
set(APP_BUILD_TARGET arq_neo-app)
# For the desktop: what it is, and the files it opens.
set(APP_COMMENT "SNK Neo Geo and Neo Geo CD emulator")
set(APP_MIME application/zip application/x-cue application/x-chd application/x-7z-compressed)
# The screen: the window is a multiple of it.
set(APP_WINDOW 320 224)
# The game list's files: each set is a zip, or a .neo or .mvs file; a disc is a cue, chd, ccd,
# iso, mds, ecm or m3u, or a zip or 7z holding one. The core opens archives itself, so none is looked inside here.
set(APP_EXTENSIONS zip neo mvs cue chd ccd iso mds ecm m3u 7z)
set(APP_ARCHIVED)
# The systems: each one's key (its folder setting is <key>_folder), name, and the folder names it's
# found by in the Games folder (its key and these, any case). The keys are ROCKNIX's and ES-DE's folders.
set(APP_SYSTEMS neogeo neogeocd)
set(APP_SYSTEM_neogeo "SNK Neo Geo" "neo geo" "neo-geo" "mvs" "aes")
set(APP_SYSTEM_neogeocd "SNK Neo Geo CD" "neogeocdjp" "neocd" "neo geo cd" "neo-geo cd" "neogeo cd" "neocdz")
# The keyboard's default keys, as SDL names them (NONE for none), in libretro's order: B, Y, Select,
# Start, Up, Down, Left, Right, A, X, L, R, L2, R2, L3, R3. APP_BUTTON_NAMES names them in the menus,
# and APP_BUTTON_ORDER lists them by libretro's numbers. The Neo Geo's A, B, C and D are the pad's B, A,
# Y and X, on the keyboard's Z, X, C and V; Select is the coin (the AES's Select), L2 the service coin and
# R2 the test button; L, R and R3 are the mahjong panel's and the multi-slot board's.
set(APP_KEYS Z C BACKSPACE RETURN UP DOWN LEFT RIGHT X V Q W A D E R)
set(APP_BUTTON_NAMES A C Coin Start "D-Pad Up" "D-Pad Down" "D-Pad Left" "D-Pad Right" B D L R "Service Coin" Test L3 R3)
# A, B, C, D, Start, Coin, the D-pad, then the rest.
set(APP_BUTTON_ORDER 0 8 1 9 3 2 4 5 6 7 10 11 12 13 14 15)
# Help texts that name the console's buttons.
set(APP_HELP_SWAP "Off: the bottom button is A and the right one B. On: they swap, and C and D.")
