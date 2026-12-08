#!/usr/bin/env python3
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later

"""Compares a log of MAME's (tools/mamelog.lua) with neorun's of the same run, entry by entry:

    tools/mamecmp.py mame.log neorun.log [offset]
    tools/mamecmp.py -sequence mame.log neorun.log [skip...]

Each line is "time what value". It prints where the time between the two moves by more than 1 master
clock (MAME rounds to the nearest), and the first entry that differs, with two either side; the longer
log's tail is left out (the two runs end apart). offset is
what neorun's times are expected to be later by: 0 for the 68000's writes, 18 for the Z80's memory
writes and 24 for its I/O (neorun logs a bus cycle's end, MAME its start). The watchdog's kicks
(300001) are compared without their data: any write kicks it, and the byte is whatever the program had
at hand (the BIOS's is often a read of 0x320001, whose bit 5 MAME's board has clear and a one-slot
board set). Exits 1 on a difference.

With -sequence the times are left out: what was written where, in order, past the point where MAME's
coarse step between its processors puts the two out of time; the addresses after it (hex, such as
300001 for the watchdog's kicks, which a wait loop makes as many of as it waits) are passed over."""

import sys


def sequence(args):
    skip = set(args[2:])
    def entries(path):
        out = []
        for line in open(path):
            f = line.split()
            if len(f) == 3 and f[1] not in skip:
                out.append((f[0], f[1], f[2]))
        return out
    mame, ours = entries(args[0]), entries(args[1])
    n = min(len(mame), len(ours))
    for k in range(n):
        if mame[k][1:] != ours[k][1:]:
            show = lambda e: ["%s %s %s" % x for x in e[max(0, k - 2):k + 3]]
            print("entry %d differs: MAME %s, neorun %s" % (k, show(mame), show(ours)))
            return 1
    print("%d entries the same in order (of %d and %d)" % (n, len(mame), len(ours)))
    return 0


def main():
    if sys.argv[1] == "-sequence":
        return sequence(sys.argv[2:])
    mame = open(sys.argv[1]).read().split("\n")
    ours = open(sys.argv[2]).read().split("\n")
    offset = int(sys.argv[3]) if len(sys.argv) > 3 else 0
    n = min(len(mame), len(ours)) - 1
    drift, shown = 0, 0
    for k in range(n):
        a, b = mame[k].split(), ours[k].split()
        if a[1:] != b[1:] and not (a[1] == b[1] == "300001"):
            print("entry %d differs: MAME %s, neorun %s" % (k, mame[max(0, k - 2):k + 3], ours[max(0, k - 2):k + 3]))
            return 1
        d = int(b[0]) - int(a[0]) - offset
        if abs(d - drift) > 1 and shown < 20:
            print("entry %d (%s %s %s): neorun %+d master clocks" % (k, a[0], a[1], a[2], d))
            shown += 1
        drift = d
    print("%d entries the same (of %d and %d), neorun %+d at the end" % (n, len(mame) - 1, len(ours) - 1, drift))
    return 0


if __name__ == "__main__":
    sys.exit(main())
