# Open questions

## How the base is read

The choice was "port from scratch, but leverage Geolith". Read here as: arqNEO's code and structure are
its own (Arqulators' CPUs, a flat state for save states, MAME's sets), written from the documents; Geolith
is the first place to look for how the hardware behaves, and where its logic is taken as it is, the file
names it and `LICENSES/BSD-3-Clause-Geolith.txt` carries its notice. So far that's the sound chip's SSG,
ADPCM-A and ADPCM-B (`src/ymsound.c`), which follow ymfm's model as Geolith's C port has it. To be
corrected if that's not what was meant.

## Sets and loading

- **MAME 0.289's table, MAME 0.285's regions.** The table comes from 0.289's source; the regions it's
  checked against come from the MAME installed here, 0.285. A set whose ROMs changed between the two
  would show as a difference that isn't arqNEO's.
- **Bootleg boards.** 27 kinds of board (MAME's `boot_*` cartridges) aren't loaded yet. One of them is a
  licensed cartridge whose MAME type patches its program at load to get round an emulation gap (a text
  overlay cleared, the joystick enabled), not a bootleg's scramble. Whether arqNEO patches it the same
  way or emulates what the patch hides is to be decided when the board runs.
- **A set's own BIOS.** Two sets bring BIOSes of their own. MAME loads the first of a set's choices;
  arqNEO loads the first it finds in the zip, so a zip missing that one still plays with another.
- **.neo files.** The reader follows Geolith's (the header's layout, the P ROM's byte order) and hasn't
  seen a real file: there are none here. It refuses cartridges whose boards do more than bank their
  program, since what a .neo holds for those (decrypted or not) isn't settled.
- **The BIOS default.** MAME's first: Europe MVS Ver. 2 on the MVS, Asia on the AES; a Japanese one
  for the sets MAME starts on one (the mahjong games). The BIOS options pick any of MAME's.

## Sound

- **The output rate.** The YM2610's own, 55,555.6 Hz (8 MHz / 144), given to the frontend as it is.
- **The SSG's level.** The SSG follows ymfm (its 32-step volume table, the three channels summed and
  scaled by 2/3), mixed with the FM and ADPCM at MAME's weights (0.84 and 0.98). MAME plays the SSG
  through its own AY-8910 instead, and comes out about 1.7 dB quieter on SSG noise; overall the two
  match within 0.2 dB. Which is the board's needs a recording.
- **The timers' start.** A YM2610 timer counts samples, so on the chip a start takes effect at a
  sample's edge. arqNEO counts the period from the write, as ymfm and MAME do (timer B less the samples
  its free-running prescaler has counted), which keeps it in step with MAME; where the chip's edges
  fall can't be known.

## Timing against MAME

`tools/mamecmp.sh` runs a set in MAME and neorun and compares every 68000 I/O write, YM2610 write and
Z80 memory write. Every set tried is the same to the master clock through the BIOS's start-up (over a
million 68000 writes, 4.7 seconds), up to the first time the 68000 waits on the Z80's reply: MAME's
68000 sees the reply up to a time slice late, arqNEO's when it's written. To get there, four things
arqNEO can't know from the hardware are set as MAME has them:

- **Where the screen is at power**: the top of the vertical blank (line 240).
- **When the 68000 leaves reset**: 44 master clocks in (its reset takes the manual's 40 clocks here,
  62 in MAME).
- **The E clock's phase**: the interrupts are autovectored, so their acknowledge waits for the 68000's
  E clock (10 to 19 clocks); its edges are put where MAME's are.
- **IX and IY at power**: 0xffff (the Z80 doesn't define them; sound drivers push them before setting
  them).

## The board

- **A palette byte write** stores the whole word (the byte on both halves), as MAME does.
- **The watchdog on the AES.** It runs as on the MVS.
