# arqNEO

An emulator for SNK's Neo Geo, for ARM and x86 handhelds and desktops: the MVS arcade board, the AES
console and, later, the Neo Geo CD. It is at its start: it loads cartridges and the BIOS, and undoes the
later cartridges' encryption at load, but the console itself doesn't run yet (`docs/PLAN.md` has the
order).

## Status

| Part | State |
|---|---|
| Set loading | MAME 0.289's 282 Neo Geo sets, as MAME names and lays them out: the set's zip, and a clone's parent zip beside it, searched by CRC first and by file name after. |
| Cartridge decryption | Done once, at load, ported from MAME: the NEO-CMC42 and NEO-CMC50 sprite and fix layer encryption, NEO-CMC50's sound program, NEO-PCM2's samples, the program scrambling of NEO-SMA, NEO-PVC and the 2002 boards, and the overlay board's. Each region is checked against what MAME 0.285 holds after its own decryption (`tests/regions.c`). The bootleg boards aren't done: their sets are refused with a message. |
| .neo files | Read (TerraOnion's format), except for cartridges whose boards do more than bank their program. Not yet checked against a real file. |
| BIOS | neogeo.zip (MVS) or aes.zip (AES), beside the game or in the frontend's system folder. The MVS BIOS defaults to MAME's first, Europe MVS Ver. 2. |
| The console | Not started: the core shows a black screen, and says the console isn't emulated yet. |
| Neo Geo CD | Not started. |

## Sets

arqNEO knows the sets by their MAME 0.289 names, one zip per set. A clone needs its parent's zip in the
same folder. A file found by its name but not its CRC is used, and the core says how many there were;
the files MAME marks as bad dumps are counted the same way.

## The libretro core

`build/arq_neo_libretro.so`, with `libretro/arq_neo_libretro.info` beside it in the frontend's info
folder. The content is the set's zip as it is (or a .neo file): the core reads the zip itself (and its
parent's), so the frontend must not unpack it. There are no options or controls yet.

## Running without a frontend

`build/neorun [-f frames] [-aes] [-bios n] [-system folder] game.zip` says which board the cartridge is
on and which BIOS was loaded, lists each memory region with its size and CRC-32, then runs the frames
and prints the picture's and the sound's hashes.

## Building

```sh
git submodule update --init
cmake -S . -B build
cmake --build build
ctest --test-dir build
```

`-DARQ_NEO_SETS=<folder of MAME's Neo Geo sets>` adds the test that loads every set there and compares
its regions with MAME's. `-DARQ_NEO_APP=ON` adds the standalone app (it needs SDL2). The `arqulators`
submodule is Arqulators, the code the Arqulation emulators share: here the libretro core's pieces, the
standalone app, `retrorun` (which runs any libretro core headless) and miniz, which reads the zips.

`src/sets.inc`, the table of sets, is made from MAME's source by `tools/mksets.py`:

```sh
python3 tools/mksets.py <MAME 0.289 source folder> > src/sets.inc
```

It holds no names: sets and files are known by the CRC-32 of their names. `tools/mameregions.sh` makes
`tests/ref/mame0285-regions.txt`, the regions' CRC-32s as an installed MAME holds them.

## Licence

GPL-2.0-or-later (`LICENSE`). The cartridge decryption is ported from MAME 0.289, and the table of sets
is made from MAME's driver; the MAME files they come from are BSD-3-Clause
(`LICENSES/BSD-3-Clause-MAME.txt`). miniz, in Arqulators' `deps/libchdr/deps/miniz-3.1.1`, is MIT.
