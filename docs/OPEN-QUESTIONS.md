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
  whose MAME type also patches its program to get round an emulation gap (a text overlay cleared, the
  joystick enabled); arqNEO patches it the same way for now, so what the patches hide isn't emulated.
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
  or 6 with 0x320001's bit 5 set too. arqNEO sets them by the board's slots (a 2-slot board leaves both
  clear). MAME's 2- and 4-slot boards both set bit 6, so on its 2-slot board the BIOS looks for 4.
- **A switch doesn't reset the sound.** MAME resets the Z80, the YM2610 and the cartridge's banks when
  the slot changes (its source calls it a workaround); arqNEO leaves them, since the BIOS has the sound
  driver wait in its RAM before the switch (command 1) and start the new cartridge's afterwards
  (command 3), and each cartridge keeps its own bank registers. With MAME's resets added, a scratch
  build of arqNEO matches MAME's 68000 writes through the BIOS's scan of the slots and each game's
  start-up.
- **A slot the board hasn't** is ignored, as MAME ignores it. The LED and EL displays (credits, the slot)
  aren't shown.

## The board

- **A palette byte write** stores the whole word (the byte on both halves), as MAME does.
- **The watchdog on the AES.** It runs as on the MVS.
- **The display position timer at 0.** A count takes the counter to 0 and brings the interrupt, and a
  load puts the reload value in it at the next pixel: an interrupt every reload value + 1 pixels, as
  MAME has it and as the neogeodev wiki's example has it (767 for every two lines). The wiki gives 0 as
  "1 pixel", which an interrupt every pixel would make. arqNEO gives 0 no interrupt instead: loaded
  with 0, the counter is at 0 without having counted to it, and reloading it there keeps it at 0
  (parked) until the reload value or the mode changes. Geolith's counter fires at the count that takes
  it to 0 too, so 0 brings none (though its period is the reload value, not one more). A Neo Geo CD
  game that ships on disc loads 0 with the timer on and repeating, and sets the real period a few
  instructions later, in its vertical blank's interrupt. On the CD the timer's level is above the
  vertical blank's, so an interrupt every pixel would never let it get there: the watchdog would reset
  the board. A counter
  at 0 and not reloaded goes on down from 0xffffffff and comes back to 0 after 2^32 pixels (about 12
  minutes), as a 32-bit down counter does and as Geolith's does; MAME stops it there. Needs a test on
  the hardware: a load of 0 (and of 1 to 4) with the timer on and repeating.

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
  The acknowledge is a read cycle of 4 clocks, so an interrupt takes 44 (the cartridge boards' wait for
  the E clock instead).
- **The watchdog.** On while 0xff016f is 0 (Geolith's): the BIOS writes 1 there before it loads files
  and 0 after, so it's on while a game runs, which a game's kicks keep quiet. MAME has no watchdog on
  the CD and takes 0xff016f as the enable of writes to the transfer area. arqNEO follows Geolith, as
  every disc here runs with it.
- **CD audio.** The drive puts each sector's samples where its clock is, and the mixer plays them two
  sectors later, at the YM2610's rate through a 16-tap windowed sinc, added to the YM2610's samples at
  full scale. Geolith's mixer reads sectors as it needs them, at the output rate. The level against the
  YM2610 is a guess either way: the board's mix needs a recording.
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

