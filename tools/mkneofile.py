#!/usr/bin/env python3
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later

"""Makes src/neofile.inc, the programs of MAME's sets by CRC-32, by which a .neo file's board is known.

    tools/mkneofile.py tests/ref/mame0285-regions.txt > src/neofile.inc

Each line: the CRC-32 of a set's P region once decrypted, its size, and the CRC-32 of the set's name.
"""

import sys

print("""/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Made by tools/mkneofile.py from tests/ref/mame0285-regions.txt.

static const struct { uint32_t program, size, set; } knownPrograms[] = {""")
for line in open(sys.argv[1]):
	fields = line.split()
	if line[0] != "#" and fields[1] == "P":
		print("\t{0x%s, 0x%s, 0x%s}," % (fields[3], fields[2], fields[0]))
print("};")
