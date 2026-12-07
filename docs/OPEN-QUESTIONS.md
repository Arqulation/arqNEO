# Open questions

## How the base is read

The choice was "port from scratch, but leverage Geolith". Read here as: arqNEO's code and structure are
its own (Arqulators' CPUs, a flat state for save states, MAME's sets), written from the documents; Geolith
is the first place to look for how the hardware behaves, and where its logic is taken as it is, the file
names it and `LICENSES/BSD-3-Clause-Geolith.txt` carries its notice. Nothing has been taken from Geolith
yet. To be corrected if that's not what was meant.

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
- **The BIOS default.** MAME's first MVS BIOS, Europe MVS Ver. 2. The option comes with milestone 3.

## Sound

- **The output rate.** 44.1 kHz for now (silence). The YM2610's own rate is 55.5 kHz (8 MHz / 144);
  whether the core outputs that or resamples is for milestone 3.
