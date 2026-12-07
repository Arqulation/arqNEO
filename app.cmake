# What the standalone app (Arqulators' app/) is for this core: its names, Android package, look and the
# games it opens. CMake writes them into app-info.h for the C code.
set(APP_ID arq_neo)
set(APP_NAME arqNEO)
set(APP_WORDMARK ARQNEO)
set(APP_ACCENT Teal)
set(APP_JAVA_PACKAGE org.arq_neo.app)
set(APP_JAVA_CLASS Arq_neo)
# Its version, and how it's built: the CMake option that turns it on, and its target.
set(APP_VERSION 0.1)
set(APP_BUILD_OPTION ARQ_NEO_APP)
set(APP_BUILD_TARGET arq_neo-app)
# For the desktop: what it is, and the files it opens.
set(APP_COMMENT "SNK Neo Geo emulator")
set(APP_MIME application/zip)
# The screen: the window is a multiple of it.
set(APP_WINDOW 320 224)
# The game list's files: each set is a zip, or a .neo file.
set(APP_EXTENSIONS zip neo)
set(APP_ARCHIVED)
# The systems: each one's key (its folder setting is <key>_folder), name, and the folder names it's
# found by in the Games folder (its key and these, any case). neogeo is ROCKNIX's and ES-DE's folder.
set(APP_SYSTEMS neogeo)
set(APP_SYSTEM_neogeo "SNK Neo Geo" "neo geo" "neo-geo" "mvs" "aes")
# The keyboard's default keys, as SDL names them (NONE for none), in libretro's order: B, Y, Select,
# Start, Up, Down, Left, Right, A, X, L, R, L2, R2, L3, R3. APP_BUTTON_NAMES names them in the menus,
# and APP_BUTTON_ORDER lists them by libretro's numbers. The Neo Geo's controls aren't mapped yet:
# these are the libretro pad's own names.
set(APP_KEYS X Z BACKSPACE RETURN UP DOWN LEFT RIGHT C S Q W A D E R)
set(APP_BUTTON_NAMES B Y Coin Start "D-Pad Up" "D-Pad Down" "D-Pad Left" "D-Pad Right" A X L R L2 R2 L3 R3)
set(APP_BUTTON_ORDER 8 0 9 1 3 2 4 5 6 7 10 11 12 13 14 15)
