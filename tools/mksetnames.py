#!/usr/bin/env python3
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later

"""Prints the names of the zips in a folder that are sets in arqNEO's table (src/sets.inc knows them
only by their names' CRC-32), parents first.

    mksetnames.py src/sets.inc sets-folder"""

import os
import re
import sys
import zlib

table = open(sys.argv[1]).read()
parents = {}
for m in re.finditer(r"\{(0x[0-9a-f]+), (0x[0-9a-f]+), NEO_CART_", table):
	parents[int(m.group(1), 16)] = int(m.group(2), 16)
names = []
for f in sorted(os.listdir(sys.argv[2])):
	if f.lower().endswith(".zip"):
		crc = zlib.crc32(f[:-4].lower().encode())
		if crc in parents:
			names.append((parents[crc] != 0, f[:-4]))
for _, name in sorted(names):
	print(name)
