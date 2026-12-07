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
