# arqNEO

An emulator for SNK's Neo Geo, for ARM and x86 handhelds and desktops: the MVS arcade board (with one
slot or several), the AES console and the Neo Geo CD (the front loader, the top loader and the CDZ).
The MVS and the AES run their BIOSes and every cartridge board MAME knows, the protected and bootleg
boards included, with sound and every kind of controls; the CD runs its BIOSes and its discs, CD audio
included (`docs/PLAN.md` has the order of the work).

## Status

| Part | State |
|---|---|
| Set loading | MAME 0.289's 282 Neo Geo sets and the 33 cartridges of its software list that the driver doesn't have, as MAME names and lays them out: the set's zip, and a clone's parent zip beside it, searched by CRC first and by file name after. A plain cartridge whose files aren't MAME's is loaded by its files' names. |
| Cartridge decryption | Done once, at load, ported from MAME: the NEO-CMC42 and NEO-CMC50 sprite and fix layer encryption, NEO-CMC50's sound program, NEO-PCM2's samples, the program scrambling of NEO-SMA, NEO-PVC and the 2002 boards, the overlay board's, and the 27 bootleg boards' scrambles. Each region is checked against what MAME 0.285 holds after its own decryption (`tests/regions.c`). |
| Cartridge chips | What the boards do while the game runs: the bank switch, NEO-SMA (its banks, ID and random numbers), NEO-PVC (its RAM, colour packing and banks), PRO-CT0, the challenge and overlay boards, the battery-backed RAM boards and their own control panel, the fix layer's tile banks, and the bootleg boards' banks and RAM. |
| .neo files | Read (TerraOnion's format), for every cartridge board. Checked with files TerraOnion's NeoBuilder 1.06 made from MAME's sets, against the sets. |
| BIOS | neogeo.zip (MVS) or aes.zip (AES), beside the game, in the frontend's system folder or in its folder `fbneo`; any of the BIOSes MAME lists, by option. The CD's from neocd.zip or neocdz.zip, or loose in the system folder or its folder `neocd`. |
| The board | The 68000 and its memory map, the Z80 and its banks, the interrupts, the watchdog, the LSPC (sprites, shrinking, the fix layer, the timer, auto-animation), the palette, the memory card, the battery-backed RAM, the MVS's calendar and DIP switches. The display position timer, the watchdog and /RESET follow the chips' netlists (as the MiSTer core has them): /RESET held for 8 frames at power, the LSPC's counters started again when it lets go, the 68000's RESET instruction. With `neorun -mame`, which starts the board as MAME does, in step with MAME to the master clock through the BIOS's start-up (`docs/OPEN-QUESTIONS.md`). |
| Controls | Joysticks, the four-player board, the mahjong panel (on the MVS's 15-pin ports or the AES's port 1), the dial, the trackball and a board's own panel, each wired as MAME's cabinets have them; the sets that need them get them. |
| Multi-slot boards | The MVS with 2, 4 or 6 slots (MV-2F, MV-4F, MV-6F): a list of sets, one a slot; the BIOS finds them, cycles their attract modes and switches with the next and previous game buttons. |
| Sound | The YM2610: FM through Arqulators' shared OPN, the SSG, ADPCM-A and ADPCM-B, at the chip's 55.5 kHz. |
| Save states | Yes; a state saved, played on and loaded plays the same again (`neorun -state`). |
| Modes | Exact, Balanced and Fast. Exact and Balanced run the whole board on one thread; Fast draws the picture on a thread of its own. All three give the same pictures and sound, frame for frame (`neorun -mode` with `-hashes`). |
| Neo Geo CD | The front loader, the top loader and the CDZ (or the CDZ with the Universe BIOS's CD version), with their BIOSes: the drive and its commands, the CD controller, the DMA uploads to the program, sprite, fix, sample and Z80 RAMs, CD audio from the disc's tracks, the internal memory card, the region, and a faster drive by option. Discs as .cue, .chd, .iso, .ccd or .m3u, or in a zip or .7z (Arqulators' disc reader). `docs/OPEN-QUESTIONS.md` says where it follows Geolith and where not. |

## Sets

arqNEO knows MAME 0.289's sets, one zip per set: the driver's, and the cartridges of MAME's software
list (`hash/neogeo.xml`) that the driver doesn't have, home-made games mostly. A zip is known by the
files in it, so it can have any name; the name decides between sets with the same files, and which
version to play from a zip that holds several (the parent, if it says nothing). A clone needs its
parent's zip in the same folder, under MAME's name. A file found by its name but not its CRC is used, and the
core says how many there were; the files MAME marks as bad dumps are counted the same way. A file a set
shares with another set is also found in that set's zip, in the same folder.

A plain cartridge (no chip of its own) whose zip isn't one of those sets, or whose files are another
version's than MAME lists, is loaded by its files' names: the P, S, M, V and C ROMs (`p1`, `c1`, `c2`,
the part as the extension or the name's end), each part's files in order, and the C ROMs in pairs. A
known set loads so only if every part comes out the size MAME's set has. A zip with the name of a Neo
Geo set but none of its files, which is most likely another board's set of the same name, is said to
be so.

## Discs

A Neo Geo CD disc is played as its image: a .cue with its .bin files, a .chd, a .ccd, an .iso (a game
without CD audio), an .mds, an .ecm or an .m3u (its first disc: no game came on two), or a zip or .7z
holding one. A zip is read where it is and a .7z unpacked into memory, or as the Archives option says. A
zip is a disc when one of those images is in it, and a cartridge set otherwise. The BIOS is the model's: `front-sp1.bin` or
`top-sp1.bin` from MAME's neocd.zip, `neocd.bin` from neocdz.zip (the CDZ), and the Universe BIOS's CD
version from neocdz.zip; or the same files loose in the system folder or its folder `neocd`, under
MAME's names or other emulators' (`neocd_f.rom`, `neocd_t.rom`, `neocd_z.rom`, `uni-bioscd.rom`...),
in either byte order. `000-lo.lo` comes from any of those zips or neogeo.zip, or loose (`000-lo.lo` or
`ng-lo.rom`). The front and top loaders' BIOSes open their CD player first: Start there plays the game.

## The libretro core

`build/arq_neo_libretro.so`, with `libretro/arq_neo_libretro.info` beside it in the frontend's info
folder. The content is the set's zip as it is (or a .neo file), or a disc: the core reads the zip
itself (and its parent's), so the frontend must not unpack it.

A multi-slot MVS is a text file ending `.mvs` that lists the sets' zips (or .neo files), one a line, in
slot order: up to six, each path absolute or relative to the list's folder; blank lines and lines
starting with `#` are skipped. The board has the fewest slots that hold them (2, 4 or 6), the BIOS is
the MVS's whatever the system option says, and the controls are the first set's. A set that brings its
own BIOS can't share a board.

- **Options**: the mode (Fast by default, with its thread, which can be turned off), the system (MVS
  or AES), each one's BIOS, the memory card, and the MVS's DIP switches:
  the setting mode (1), the cabinet's (2) and mahjong panel's (3) switches (by default as the game's
  cabinet has them), free play (7) and freeze (8). For a disc: the Neo Geo CD's model (the CDZ by
  default, the front or top loader, or the CDZ with the Universe BIOS), its region (the USA by
  default, Japan or Europe), and the drive's read speed (the model's by default, or twice as fast).
  Besides: the 68000's clock (12 MHz by default, up to three times that, against slowdown), the
  borders cropped (the 8 blank columns at each side, and 8 lines top and bottom), the left stick as
  the D-pad (on by default), turbo buttons and their rate, button combos, high scores, and in Advanced
  the sprite limit (the hardware's 96 a line, or none), the sprites and fix layer each shown or
  hidden, and the sound's parts (FM, SSG, ADPCM-A, ADPCM-B, the CD's audio) each in the mix or left
  out.
- **Controls**: the RetroPad's B, A, Y and X are the Neo Geo's A, B, C and D; Select is a coin on the
  MVS and Select on the AES; the left stick presses the D-pad too, unless Left Stick as D-Pad is off;
  L2 is the MVS's service coin and R2 its test button. The four-player board takes four pads; the
  mahjong panel the keyboard (A-N, Left Alt Pon, Space Chi, Left Ctrl Kan, Z Ron, Left Shift Reach, 1
  Start); the dial and the trackball the mouse or the left stick, which for the dial presses the D-pad
  too (the game's own setting chooses the one it reads) and for the trackball doesn't; a board's own
  panel the pad, with L, R and R3 its operator's menu, clear credit and hopper out. On a
  multi-slot board R and L are its next and previous game buttons. With Button Combos on, L is A+B, R
  C+D, L3 A+B+C and R3 B+C+D (not on boards that use those buttons).
- **Saves**: the frontend's save file holds the MVS's battery-backed RAM, the memory card and the
  battery-backed RAM of the cartridges that have it, or the Neo Geo CD's 8 KB internal memory card. The
  MVS's calendar starts at the host's time.
- **High scores**: with hiscore.dat (MAME's) in the system folder, a cartridge game's high score table
  is put back when the game has written its own, and saved at exit as `<set>.hi` in the save folder, in
  MAME's format.
- **Cheats and achievements**: cheat codes of an address and a byte or word (`10FD82:01`,
  `10FD82:0101`, or with a space for the colon; several joined by `+`), written before each frame. The
  68000's 64 KB of work RAM (0x100000) is the system RAM, and in the memory map with the Neo Geo CD's
  2 MB program RAM, for RetroAchievements and the frontend's cheat search; a cartridge's
  words are in the host's byte order and a disc's work RAM in the 68000's, each as the core its
  achievement sets are made with has them. The app looks a disc up as a Neo Geo CD game, from any of the
  disc types and archives above, and a cartridge as an arcade game.
- **Not here**: the hacks and homebrew that only FinalBurn Neo's lists know (the core takes MAME's
  sets; any other cartridge loads by its files' names), and a debugger beyond the layer switches.

## Running without a frontend

`build/neorun [-f frames] [-aes] [-bios n] [-system folder] game.zip` (or a `.mvs` list, or a disc with
`-cd` for the model and `-region`) says which board the cartridge is on and which BIOS was loaded, lists
each memory region with its size and CRC-32, then runs the frames and prints the picture's and the
sound's hashes. It also holds inputs over frames, writes pictures and
the sound, tests save states and logs the processors' writes for `tools/mamecmp.sh`, which compares
them with MAME's (the list is at the top of `tools/neorun.c`).

## Building

```sh
git submodule update --init
cmake -S . -B build
cmake --build build
ctest --test-dir build
```

`-DARQ_NEO_SETS=<folder of MAME's Neo Geo sets>` adds the test that loads every set there and compares
its regions with MAME's. `-DARQ_NEO_APP=ON` adds the standalone app (it needs SDL2), which finds
cartridges in the Games folder's `neogeo` folder and discs in `neogeocd` (`app.cmake`). The `arqulators`
submodule is Arqulators, the code the Arqulation emulators share: here the libretro core's pieces, the
standalone app, `retrorun` (which runs any libretro core headless), the disc reader and miniz, which
reads the zips.

`src/sets.inc`, the table of sets, is made from MAME's driver and software list by `tools/mksets.py`:

```sh
python3 tools/mksets.py <MAME 0.289 source folder> > src/sets.inc
```

It holds no names: sets and files are known by the CRC-32 of their names. `tools/mameregions.sh` makes
`tests/ref/mame0285-regions.txt`, the regions' CRC-32s as an installed MAME holds them.

## Licence

GPL-2.0-or-later (`LICENSE`). The cartridge decryption is ported from MAME 0.289, and the table of sets
is made from MAME's driver and its software list; the driver files they come from are BSD-3-Clause
(`LICENSES/BSD-3-Clause-MAME.txt`), and the software list is CC0. The sound chip's SSG and ADPCM follow
ymfm (BSD-3-Clause, `LICENSES/BSD-3-Clause-ymfm.txt`) as Geolith's C port has it (BSD-3-Clause,
`LICENSES/BSD-3-Clause-Geolith.txt`), and the Neo Geo CD's hardware follows Geolith's (the same
licence). miniz, in Arqulators' `deps/libchdr/deps/miniz-3.1.1`, is MIT; Arqulators' disc reader brings
libchdr (BSD-3-Clause) and the decoders it lists.
