#!/usr/bin/env python3
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later

"""Hashes the regions tools/mameregions.lua saved (the files its index.txt lists), deletes them, and
appends a line for each of the cartridge's regions to the reference: the set's name's CRC-32 (lower
case), the region's name as arqNEO has it (src/sets.c, neoRegionNames), its size and its contents'
CRC-32.

    mameregions.py set-name dump-folder reference"""

import os
import sys
import zlib

# MAME's region tags (0.285), and arqNEO's names. The system's own (the Z80's and the fix layer's BIOS,
# the zoom table) aren't the cartridge's. The main BIOS is written for every set: tests/regions.c
# compares it only for a set that brings its own.
REGIONS = {
	":cslot1:maincpu": "P", ":cslot1:fixed": "S", ":cslot1:audiocpu": "M", ":cslot1:audiocrypt": "MCRYPT",
	":cslot1:ymsnd:adpcma": "V1", ":cslot1:ymsnd:adpcmb": "V2", ":cslot1:sprites": "C", ":mainbios": "BIOS",
	":mcu": "MCU", ":cslot1:pld": "PLD", ":cslot1:hd64180": "HD64180",
	# The JAMMA PCB sets' (neopcb.cpp), whose memories are the board's own
	":maincpu": "P", ":fixed": "S", ":audiocpu": "M", ":audiocrypt": "MCRYPT", ":ymsnd:adpcma": "V1", ":sprites": "C",
}


def main():
	name, folder, reference = sys.argv[1:4]
	lines = []
	index = os.path.join(folder, "index.txt")
	with open(index) as f:
		entries = [line.split() for line in f if line.strip()]
	for file, tag, size in entries:
		path = os.path.join(folder, file)
		crc = 0
		with open(path, "rb") as f:
			while True:
				data = f.read(1 << 20)
				if not data:
					break
				crc = zlib.crc32(data, crc)
		if os.path.getsize(path) != int(size):
			raise SystemExit("mameregions: %s holds %d bytes, not %s" % (tag, os.path.getsize(path), size))
		os.remove(path)
		region = REGIONS.get(tag)
		if region:
			lines.append("%08x %s %08x %08x\n" % (zlib.crc32(name.lower().encode()), region, int(size), crc))
		else:
			sys.stderr.write("(not the cartridge's: %s, %s bytes)\n" % (tag, size))
	os.remove(index)
	with open(reference, "a") as f:
		f.writelines(sorted(lines, key=lambda l: l.split()[1]))


main()
