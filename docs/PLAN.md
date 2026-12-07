# Plan

What arqNEO is built from and in what order. The longer plan, with the licences checked and the
estimates, was approved on 2026-12-07.

## What it's built from

- **Our own code**, written from the Neo Geo Development Wiki, Yamaha's, NEC's and Sanyo's manuals and
  the chips' behaviour, with **Geolith** (BSD-3-Clause, C, AES, MVS, CD and CDZ) as the main reference
  (`docs/OPEN-QUESTIONS.md` has how that's read). Where Geolith's logic is used as it is, the file says
  so and `LICENSES/` keeps its notice.
- **MAME** (BSD-3-Clause) for the sets' ROM lists and the cartridges' encryption, ported into
  `src/decrypt.c` and `src/carts.c`.
- **Arqulators**: the 68000 (cpu/m68k), the Z80 (cpu/z80, from arqGEN's), the disc reader for the CD,
  the libretro pieces and the app.
- **The YM2610**: arqGEN's YM2612 generalised into Arqulators' snd/opn with an OPNB switch; the SSG,
  ADPCM-A and ADPCM-B written new; all checked against ymfm in tests only. arqGEN moves onto the shared
  chip only when it measures no slower.
- Never read or copied: FinalBurn Neo, MAME 2003-Plus and the older MAMEs (non-commercial licences),
  NeoCD-libretro (LGPL-3), gngeo (mixed).

## Milestones

1. **Skeleton and sets** (under way): CMake, the core, `neorun`, the set table, the zip, .neo and BIOS
   loading, and the load-time decryption, every region checked against MAME 0.285's. Left: the bootleg
   boards' scrambles, and a check of the .neo reader against real files.
2. **The board boots**: the 68000's memory map, the Z80 and its banks, interrupts, the watchdog, the
   LSPC (fix layer, sprites, shrinking, timer), the palette, inputs. Test: the MVS and AES BIOSes reach
   their start-up screens, and sets reach their titles.
3. **Sound and the cabinet**: the YM2610, memory cards, battery RAM, the clock, DIPs and coins, save
   states, the options (Arqulators' docs/OPTIONS.md). Test: every set boots without hangs or CPU
   exceptions; the sound chip in lockstep with ymfm.
4. **Protection at run time and the rest**: the registers of NEO-SMA, NEO-PVC and the small chips, fix
   bank switching, the bootleg boards, the other controllers, the multi-slot boards.
5. **Neo Geo CD**: the drive, the LC8951, uploads, CD audio, the front and top loaders and the CDZ, a CD
   speed option, backup RAM.
6. **Modes and ARM**: Exact, Balanced and Fast with lockstep checks, measured on the Pi 5 and the
   RG353M; a recompiler or threads only if they're needed.

One core and one app for MVS, AES and CD: the file picks the system (a disc is CD; a cartridge is MVS or
AES by an option, MVS by default).
