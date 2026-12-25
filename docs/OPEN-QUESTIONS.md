# Open questions

## How the base is read

The choice was "port from scratch, but leverage Geolith". Read here as: arqNEO's code and structure are
its own (Arqulators' CPUs, a flat state for save states, MAME's sets), written from the documents; Geolith
is the first place to look for how the hardware behaves, and where its logic is taken as it is, the file
names it and `LICENSES/BSD-3-Clause-Geolith.txt` carries its notice. So far that's the sound chip's SSG,
ADPCM-A and ADPCM-B (`src/ymsound.c`), which follow ymfm's model as Geolith's C port has it, and the Neo
Geo CD's own hardware (`src/cd.c`), which follows Geolith's geo_cd.c and geo_lc8951.c. To be corrected if
that's not what was meant.

## Sets and loading

- **MAME 0.289's table, MAME 0.285's regions.** The table comes from 0.289's source; the regions it's
  checked against come from the MAME installed here, 0.285. A set whose ROMs changed between the two
  would show as a difference that isn't arqNEO's.
- **Bootleg boards.** The 27 kinds of board (MAME's `boot_*` cartridges) load as MAME loads them,
  including the words their boards' chips put over the program. One of them is a licensed cartridge
  whose program MAME patches in two places instead (a text overlay kept, the joystick enabled). arqNEO
  has its chip: four words read in order, each written to 0x1080, unlock eight words at 0x3ff20, and a
  fifth locks them again. The program's own self-test lists what the chip answers there, and with those
  answers both patches are what the program does by itself. What the chip's logic really watches (the
  reads' addresses, as here, or the writes' timing) isn't known; no one has published it.
- **A set's own BIOS.** Two sets bring BIOSes of their own. MAME loads the first of a set's choices;
  arqNEO loads the first it finds in the zip, so a zip missing that one still plays with another.
- **.neo files.** The reader follows Geolith's (the header's layout, the P ROM's byte order, the ROMs
  decrypted and laid out as MAME's regions are). A program that's one of MAME's sets' names the
  board and the controls; any other's board comes from the cartridge number and Geolith's tests of the
  program. The format has no place for a BIOS, so a set that brings its own plays with the system's.
  TerraOnion's NeoBuilder 1.06's files of 254 sets were compared with the sets: it leaves out the blank end of a program (the
  reader puts it back, knowing the set by it) and pads the M ROM differently. Three play differently for what's in the
  file: one prototype's ADPCM-B samples aren't marked as such, one clone gets its parent's program, and one bootleg's
  C ROMs are after 4 MB of nothing.
- **The BIOS default.** MAME's first: Europe MVS Ver. 2 on the MVS, Asia on the AES; a Japanese one
  for the sets MAME starts on one (the mahjong games). The BIOS options pick any of MAME's.

## Sound

- **The output rate.** The YM2610's own, 55,555.6 Hz (8 MHz / 144), given to the frontend as it is.
- **The SSG's level.** The SSG follows ymfm (its 32-step volume table, as Yamaha's YM2608 manual
  describes the same block, the three channels summed and scaled by 2/3). The AES's schematic mixes the
  SSG's pin and each of the YM3016's outputs through equal resistors, and the datasheets' levels (the
  SSG's 1 V p-p for three channels at full, the YM3016's 2.5 V p-p) put one SSG channel at full level
  about 0.6 dB louder than one FM carrier at full level (−1.4 to +1.4 dB with the parts' spread). An
  MDFourier comparison of an AES's recording with the MiSTer core's mix, where the two are level, matches
  within half a dB. arqNEO makes them level: the SSG at 0.73 beside the DAC's 0.98. MAME has the SSG
  1.2 dB louder (its 2015 weight, matched by ear to an MV-2F). Every ratio against FM takes the YM2610's
  carrier to fill 13 bits of the DAC's 16, which is the emulators' reading, not Yamaha's. Boards differ:
  the same comparison with an MV-1FS has its FM 3 dB and ADPCM-B 1.7 dB quieter beside the SSG, and the
  MV-1FZ's mono mix puts it about 6 dB quieter.
- **ADPCM's level.** One ADPCM-A channel at full is 3.75 times an FM carrier (ymfm's), ADPCM-B 4 times.
  The MiSTer core has ADPCM-B the same, level with the AES's recording, and since 2024 ADPCM-A at 3.62,
  set by that recording: 0.3 dB below arqNEO's, about what the chart can show (the recording had it 1.9
  dB over the core's earlier 3.0, which is 3.75).
- **The timers' start.** A YM2610 timer counts samples, so on the chip a start takes effect at a
  sample's edge. arqNEO counts the period from the write, as ymfm and MAME do (timer B less the samples
  its free-running prescaler has counted), which keeps it in step with MAME; where the chip's edges
  fall can't be known.

## Timing against MAME

`tools/mamecmp.sh` runs a set in MAME and neorun and compares every 68000 I/O write, YM2610 write and
Z80 memory write. Every set tried is the same to the master clock through the BIOS's start-up (over a
million 68000 writes, 4.7 seconds), up to the first time the 68000 waits on the Z80's reply: MAME's
68000 sees the reply up to a time slice late, arqNEO's when it's written.

It runs neorun with `-mame` (src/neo.h's neoTimingLikeMame), which keeps MAME's ways where they part
from the board's (The board, below): the 68000 starts at once at power with no hold of /RESET, the
LSPC's counters don't start again when /RESET lets go, its count of lines reads as changing at a line's
start, the auto animation steps at the sync, and the RESET instruction does nothing. With those, four
things arqNEO can't know from the hardware are set as MAME has them:

- **Where the screen is at power**: the top of the vertical blank (line 240). (On the board this is
  the LSPC's state as /RESET lets go, 8 frames on, when its counters start again from known values.)
- **When the 68000 leaves reset**: 44 master clocks in (its reset takes the manual's 40 clocks here,
  62 in MAME).
- **The E clock's phase**: the interrupts are autovectored, so their acknowledge waits for the 68000's
  E clock (10 to 19 clocks); its edges are put where MAME's are.
- **IX and IY at power**: 0xffff (the Z80 doesn't define them; sound drivers push them before setting
  them).

After that point the two part for good, and what differs later follows from it: a random pick made a
little later (a team, a dealt hand, a demo's characters), an animation a frame out. Every set's work RAM
is the same as MAME's up to there; nudging arqNEO's own timing doesn't move it. arqNEO's 68000 sees the
reply when the Z80 writes it, as the board's latch gives it, so the difference is MAME's.

## Cartridges

- **NEO-SMA's bank switch.** On the NEO-SMA boards only the chip's own register picks the bank: a write
  to 0x2ffff0-0x2fffff, the plain boards' bank switch, does nothing there. MAME keeps the plain switch
  as well on the boards whose chip's register is elsewhere. Every NEO-SMA set tried matches MAME.
- **Byte writes to the chips.** The 68000 puts a written byte on both halves of the data bus; the chips'
  registers take the bus as it is (so a byte write to a bank register sets the bank from that byte),
  and their RAM takes only the strobed half.
- **The battery-backed RAM boards' window.** Outside their 8 KB of RAM (and the panel's two ports), the
  window at 0x200000 reads the program's bank, as MAME has it; Geolith reads 0xff there.
- **The board with its own panel.** 0x340000, which it doesn't use, reads 0xff (nothing drives the bus's
  pull-ups) where MAME reads 0, being unmapped there.

## Controls and the cabinet

- **The MVS's selects.** A one-slot board's selects come from its two 15-pin ports, where a joystick
  cabinet plugs nothing, so they read released; the mahjong panel puts its own there. On a multi-slot
  board they're the next and previous game buttons.
- **The cabinet's DIP switches.** A mahjong cabinet starts with switch 3 on and the four-player board's
  with switch 2 on, as MAME sets them; the options can turn either off ("auto" is the cabinet's).
- **The analog controls.** The dial counts up as it turns right; the trackball reads its counts
  inverted (0xff at rest), as MAME's ports read.

## Multi-slot boards

- **The slot count the BIOS reads.** The BIOS counts 2 slots unless 0x300081's bit 6 is set, then 4,
  or 6 with 0x320001's bit 5 set too. arqNEO sets them as the diagnostics BIOS's author found them on
  every kind of board: the one-slot boards bit 5 alone, the 2-slot boards neither, the 4-slot boards bit
  6 alone, the 6-slot boards both (Charles MacDonald's MV-2F reads bit 5 clear too). MAME's 2- and
  4-slot boards both set bit 6, so on its 2-slot board the BIOS looks for 4, and its one-slot boards
  leave bit 5 clear.
- **A switch doesn't reset the sound.** MAME resets the Z80, the YM2610 and the cartridge's banks when
  the slot changes (its source calls it a workaround); arqNEO leaves them, since the BIOS has the sound
  driver wait in its RAM before the switch (command 1) and start the new cartridge's afterwards
  (command 3), and each cartridge keeps its own bank registers. The board's only reset for the Z80 and
  the YM2610 is the system's /RESET (Charles MacDonald's notes), the slot register drives nothing but
  the slot's multiplexers (the neogeodev wiki's MV-2F page), and the diagnostics BIOS's sound program
  recovers from switches its Z80 ran through. With MAME's resets added, a scratch
  build of arqNEO matches MAME's 68000 writes through the BIOS's scan of the slots and each game's
  start-up.
- **A slot the board hasn't** is ignored, as MAME ignores it.
- **The cabinet's displays.** The credits' two and the marquee's lit panel take REG_LEDDATA, inverted, as
  their bits of REG_LEDLATCHES fall (the neogeodev wiki's register map). The Cabinet Displays option draws
  them. A state from 1.3 or before has them at 0 until the BIOS next writes them.

## The board

- **A palette byte write** stores the whole word (the byte on both halves), as MAME does.
- **The watchdog.** A 4-bit count of frames in NEO-B1, as the MiSTer core's netlist has it: each
  vertical blank's end (BNKB rising) steps it, a kick (a write to 0x300001: any write with the low,
  odd byte's strobe in 0x300000-0x31ffff) clears it, and at 8 it pulls /RESET and holds it until the
  count comes round to 0,
  8 frames later. Left alone, the board resets 7 to 8 frames after the last kick (8 frames is the
  3,244,032 master clocks MAME and Charles MacDonald give). While /RESET is held the 68000, the Z80 and
  the YM2610 stop; the latch, the cartridge's chips and the LSPC's mode bits are reset; when it lets go
  the LSPC's counter is cleared and it asks for the cold boot interrupt (its flop takes /RESET's rising
  edge, as MAME's reset raises it too).
  - 75 of the 280 sets here reset once in their first start (from blank battery RAM), in either
    timing. Those looked at go 8 frames and a few clocks without a kick there, in a wait timed by the
    vertical blank, so the processor's speed doesn't move it: the count's eighth step always comes in
    that, and the board resets once and starts again, and the game goes on without that wait. MAME's
    watchdog, 3,244,030 clocks from the kick, just misses it.
  - At power NEO-B1's count starts at 8 (the netlist's preset while the power-on reset is low, and the
    wiki's Reset page), so /RESET is held for 8 frames then too: the 68000 starts at the count's
    eighth step, 7.15 frames in here (the first step comes as line 0x110 does, 40 lines after the
    counters' start). MAME starts it at once (Timing against MAME).
  - **The LSPC's counters start again** whenever /RESET lets go (its rising edge makes the LSPC's
    nRESETP pulse, resetp.v): the count of lines at 0x000, which it never comes to otherwise, and the
    pixel counter at 0xf8 (videosync.v), so the count steps to 0x001 eight pixels on and runs up to
    0x1ff before it goes on round 0xf8-0x1ff. Those 256 extra lines are at the sync (its output is the
    count's bit 8 on an NTSC board), so nothing of them is seen, but they have a vertical blank of
    their own (0x010-0x0ef shown): the watchdog steps at 0x010 (and next at 0x110, 256 lines on rather
    than a frame), the vertical blank interrupt comes at 0x0f0 and the timer's frame load with it. The blank is forced on as the counters start, so the
    vertical blank interrupt comes then too if it was off, which it is when the watchdog lets go (at
    line 0x110). The auto animation's count is cleared (its counter's clear is nRESETP). So the 68000
    starts at a known place in the picture: its first vertical blank interrupt 240 lines on, the next
    256 lines after that. A frame here ends as each vertical blank starts, so the frame /RESET lets go
    in is longer (279 lines from the watchdog) and the next 256 lines. MAME doesn't start the counters
    again.
  - **The count of lines** (REG_LSPCMODE's bits 7-15) changes at the pixel counter's 0x100, where the
    vertical blank's edges come (videosync.v), 56 master clocks into a line here; MAME's changes at
    the line's start. The auto animation steps as the count's bit 8 rises (0x0ff to 0x100, line 0;
    autoanim.v), where MAME's steps at the sync (line 256): it only shows in REG_LSPCMODE's low bits
    read during the sync.
  - On the AES it runs as on the MVS, as in the MiSTer core. MAME has none there; the wiki says NEO-B1
    holds it, with a pull-up on its enable pin that a jumper can ground, and not what an AES does with
    the pin.
  - The 68000's RESET instruction pulls the same line for 124 of its clocks (Charles MacDonald's notes;
    NEO-B1's output is open collector so that it can, as the MiSTer core's watchdog.v says, though the
    core doesn't wire it): the Z80, the YM2610, the latch, the cartridge's chips and the LSPC's mode
    bits are reset as by the watchdog, the 68000 and the watchdog's count aren't (its steps to go come
    by the new count of lines), and as it lets go the
    LSPC's counters start again and the cold boot interrupt comes (its flop takes the line's rising
    edge). MAME's does nothing. None of the standard BIOSes has the instruction; the Universe BIOS 4.0,
    the Universe CD BIOS 3.2 and a test BIOS have its opcode somewhere. The instruction over and over
    keeps the count of lines from ever reaching the vertical blank (or the watchdog's step), so a frame
    here ends at the vertical blank or two frames after it started, whichever comes first.
- **The display position timer.** arqNEO follows the LSPC's netlist as the MiSTer core has it (from
  Furrtek's reading of the chip). The counter steps down at each falling edge of the pixel clock; the
  interrupt comes at the edge after it reaches 0, whether a count or a load put it there, and the
  68000 sees it half a pixel later: an interrupt every reload value + 1 pixels, as the wiki's example
  has it (767 for every two lines) and Charles MacDonald measured (0x17f for every line).
  - A write to REG_TIMERLOW that loads the counter does so at the second pixel edge after the write
    (the LSPC's synchroniser), 1 to 2 pixels later; MAME and the wiki load it at the write.
  - The vertical blank's load comes 1140 master clocks into line 0x1f0, so that the interrupt from a
    load of 0 is seen at 1146, where Charles MacDonald measured it (MAME loads at 1146).
  - A reload value of 0, reloaded at 0, keeps the counter at 0: its interrupt line goes up a pixel
    after it gets there and stays up, so the 68000 gets one interrupt, and another only when the line
    comes down and up again (the value or the mode changing) or its enable comes on again. The wiki and
    Charles MacDonald give 0 as an interrupt every pixel, and neither shows a measurement (the wiki warns
    of a flood of interrupts at 4 or less, which 1 to 4 give here too). A Neo Geo CD
    game that ships on disc loads 0 with the timer on and repeating, and sets the real period a few
    instructions later in its vertical blank's interrupt, below the timer's level on the CD: with an
    interrupt every pixel it would never get there, and the watchdog would reset the board.
  - A counter at 0 and not reloaded goes on down from 0xffffffff and comes back to 0 after 2^32 pixels
    (about 12 minutes), as the netlist's free-running counter does; MAME stops it there. Reset clears it
    (0xffffffff to go) and the mode's bits, and keeps the reload value.
  - Needs a test on the hardware: a load of 0 (and of 1 to 4) with the timer on and repeating.

## Neo Geo CD

The CD's registers, DMA modes, CD controller (LC8951) and drive follow Geolith; MAME's neogeocd.cpp
was read beside it. Neither source has a recording of the hardware, so where they part, or where
arqNEO parts from both, it's said here.

- **What a disc image can't do, done as Geolith does it.** The copy protection's file holds data that
  a pressed disc reads with its errors and a copy reads corrected (the neogeodev wiki's description):
  an image holds it corrected, so one byte of it is changed as the controller decodes it (once a
  reset), as the wiki's patch does. A DMA copy of nothing but zeros
  over the vectors is skipped (a game blanks them before it loads its own, and would take its next
  interrupt at 0). The CDZ's disc check (command 0x20, 7) answers a pressed disc's 0x02, the drive's
  protection commands answer with the status alone, and the index on the data track is made from the
  position, as the drive's subchannel has it. The drive is stopped with the disc in at power, as the
  CDZ's BIOS waits to see.
- **Geolith's options left out.** Its patch of the BIOSes' wait loops (STOP in place of busy loops), its
  limit on the BIOS's DMA lengths (for a game whose bonus stage loads samples with holes in them) and
  its skipping of frames while a game loads are changes to what the board does; arqNEO has none of
  them. The CD Read Speed option makes the drive read data twice as fast instead, which the BIOS copes
  with as it does with a fast drive; at its default the drive is the model's. It stops at twice: at four
  times the CDZ's speed (600 sectors a second) the BIOS loses sectors, and 11 of the 103 discs tried
  never get past its logo (at eight times, none of three did); at twice, every one plays.
- **0xd00000.** Geolith keeps the MVS's battery-backed RAM there on the CD; MAME has nothing, and
  neither does arqNEO (the CD keeps its saves in its 8 KB internal memory card at 0x800000).
- **The picture while 0xff0119 is 0.** Geolith stops drawing and leaves the last picture; arqNEO
  shows black, as the video output is off.
- **0xff0183, the Z80's reset.** Geolith resets the Z80 at every write of a non-zero value; arqNEO
  holds it (and the YM2610) in reset while the register is 0 and starts it when it's set, as a reset
  line does.
- **A byte read of a word register** (0xff011c, 0xff0004, the CD audio's 0xff0188) gives that byte
  of the word; Geolith's gives 0. The BIOSes read them as words.
- **The CD's interrupts.** Vectored, as Geolith has them (vertical blank 26, the timer and the cold
  boot 25 on level 3, the decoder 21 and the drive 22 on level 2), each taken once by its acknowledge.
  Every source agrees on the vectors; MAME 0.289 and the MiSTer core have the same levels, the wiki
  lists the timer on level 1 and the vertical blank on 2, and the CD's interrupt controller (an
  LC8953, which the BIOS sets up at start) may make them the BIOS's choice.
  The acknowledge is a read cycle of 4 clocks, so an interrupt takes 44 (the cartridge boards' wait for
  the E clock instead).
- **The watchdog.** NEO-GRC holds NEO-B1's watchdog, and 0xff016f's bit 0 drives its enable pin
  (DOGE): Furrtek's trace of NEO-MGA-T latches it there, cleared at reset. It counts while 0xff016f is
  0, as Geolith and the MiSTer core have it, and its count is held at 0 while it's 1; the BIOS writes 1
  before its long DMA copies and 0 after. So it's on from power. The trace's polarities aren't
  verified (its own note), and read literally they'd be the other way round, which the BIOSes rule out:
  run that way, the front loader's, the top loader's and the CDZ's are all reset every 15 frames, over and
  over, and never start; run this way none is reset, though the CDZ's holds it at 1 for longer than the
  watchdog's 8 frames at times (0.34 s). MAME has no watchdog on the CD and takes 0xff016f as the enable
  of writes to the transfer area, a gate that neither MAME nor the MiSTer core keeps.
- **CD audio.** The drive puts each sector's samples where its clock is, and the mixer plays them two
  sectors later, at the YM2610's rate through a 16-tap windowed sinc, added to the YM2610's samples.
  Geolith's mixer reads sectors as it needs them, at the output rate. The board has no volume for it
  (0xff0188 and 0xff018a only read back the samples, for the CD player's meters); the front loader's
  analog board (CD-ANA-2) mixes it through 13 kΩ beside the YM3016's and the SSG's 10 kΩ. The CD's DAC
  (an LC78815) swings 3.3 V peak to peak at full scale (Sanyo's datasheet EN3744C, at 5 V, its references
  tied to the rails as the board ties them), the YM3016 half its supply, 2.5 V (Yamaha's), so CD audio
  comes out 3.3 / 2.5 * 10 / 13 = 1.015 of the YM2610's DAC. (Up to 1.3 arqNEO took the two DACs to swing
  alike and had it at 0.77.) The MiSTer core adds the two 1:1, MAME at 0.5 with a note that the balance
  isn't known. The top loader's board has the same two DACs, a later one a second LC78815 in the YM3016's
  place; their resistors, and the CDZ's, aren't known.
- **The nationality.** 0xff011c's bits 8-11: Japan 0xf, the USA 0xe, Europe 0xd (Geolith's, from the
  top loader's jumpers; it gives Asia Europe's, unsure). The drive's mechanism bit is 0 for all three
  models, as Geolith has it, though its comment says the front loader's is 1. The lid bit is 1 on the
  front and top loaders and 0 on the CDZ (Geolith's); the BIOSes didn't change with it in the tests here.
- **The front and top loaders open their CD player** with a game's disc in, and the game starts with
  Start there; the CDZ starts the game itself. That's their BIOSes, not a setting.
- **The BIOS.** Known by what's in it (its first vector, its level 3 vector, the Universe BIOS's name),
  not its file's name, in either byte order; a copy that isn't one of MAME's dumps (a patched one)
  plays with a note. The Universe BIOS's CD version starts with its own settings for the CDZ and the
  region in the memory card (Geolith's), which a save file replaces.

