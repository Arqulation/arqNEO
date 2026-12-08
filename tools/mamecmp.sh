#!/bin/sh
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later

# Runs a set in MAME (as installed) and in neorun for the same time, logging the 68000's I/O writes,
# the YM2610's writes with the sound commands and replies, and the Z80's memory writes in both, and
# compares them with tools/mamecmp.py. Both start from blank battery RAM, the calendar at the host's
# time (run it away from a minute's turn), on the Europe MVS BIOS; neorun with -mame, so that the board
# starts as MAME's does.
#
#   tools/mamecmp.sh set seconds sets-folder bios-folder neorun work-folder
#
# The work folder takes the logs (tens of MB for a few seconds). MAME isn't in perfect step between its
# processors: its 68000 sees a reply the Z80 has written late by up to its time slice, so the logs part
# at the first time the 68000 waits on the Z80; up to there they should be the same.

set -eu
name=$1 seconds=$2 sets=$3 bios=$4 neorun=$5 work=$6
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$work/mame"
rm -f "$work/mame/"*.nv "$work/mame/$name/"* 2>/dev/null || true
frames=$(python3 -c "print(int($seconds * 24000000 / (1536 * 264)))")
(cd "$work/mame" && env -u XDG_CONFIG_HOME -u XDG_DATA_HOME -u XDG_CACHE_HOME HOME=/nonexistent \
	IOLOG="$work/mame-io.log" YMLOG="$work/mame-ym.log" Z80LOG="$work/mame-z80.log" \
	mame "$name" -bios euro -rompath "$sets;$bios" -autoboot_script "$here/mamelog.lua" -video none -sound none \
	-nothrottle -skip_gameinfo -seconds_to_run "$seconds" -nomouse -noreadconfig -cfg_directory . \
	-nvram_directory . -diff_directory . -snapshot_directory . -homepath . > out.txt 2>&1)
env -u XDG_CONFIG_HOME -u XDG_DATA_HOME -u XDG_CACHE_HOME HOME=/nonexistent "$neorun" -q -mame -system "$bios" -rtc now \
	-f "$frames" -iolog "$work/io.log" -ymlog "$work/ym.log" -z80log "$work/z80.log" "$sets/$name.zip" > /dev/null
status=0
echo "68000:"; python3 "$here/mamecmp.py" "$work/mame-io.log" "$work/io.log" 0 || status=1
echo "Z80:"; python3 "$here/mamecmp.py" "$work/mame-z80.log" "$work/z80.log" 18 || status=1
exit $status
