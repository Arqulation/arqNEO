#!/bin/sh
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later

# Writes tests/ref/mame0285-regions.txt: every set in a folder that arqNEO's table has, run in MAME
# (0.285, as installed) just long enough for tools/mameregions.lua to save its regions, which
# tools/mameregions.py hashes and deletes.
#
#   tools/mameregions.sh sets-folder bios-folder dump-folder reference [set...]
#
# The dump folder takes a set's regions for a moment (up to about 200 MB): put it on a disk, not in RAM.
# MAME runs in a folder of its own under $TMPDIR (its cfg and nvram go there), with HOME unset, one set at
# a time. With sets named, only those are run, and appended to the reference.

set -u
sets=$1 bios=$2 dump=$3 reference=$4
shift 4
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/mameregions.XXXXXX")
mkdir -p "$dump"
if [ $# -eq 0 ]; then
	: > "$reference"
	set -- $(python3 "$here/mksetnames.py" "$here/../src/sets.inc" "$sets")
fi
for name in "$@"; do
	if (cd "$work" && env -u XDG_CONFIG_HOME -u XDG_DATA_HOME -u XDG_CACHE_HOME HOME=/nonexistent ARQ_NEO_DUMP="$dump" \
		mame "$name" -debug -debugger none -rompath "$sets;$bios" -autoboot_script "$here/mameregions.lua" \
		-video none -sound none -nothrottle -skip_gameinfo -seconds_to_run 5 -nomouse -noreadconfig \
		-cfg_directory "$work" -nvram_directory "$work" -diff_directory "$work" -snapshot_directory "$work" \
		-homepath "$work" > "$work/out.txt" 2>&1) && [ -f "$dump/index.txt" ]; then
		python3 "$here/mameregions.py" "$name" "$dump" "$reference" 2> /dev/null
	else
		echo "$name: MAME failed: $(tail -2 "$work/out.txt" | tr '\n' ' ')" >&2
		rm -f "$dump"/*.bin "$dump/index.txt"
	fi
done
rm -f "$work/out.txt"
rmdir "$work" 2>/dev/null || true
