# Notes from FinalBurn Neo's Neo Geo renderer

FinalBurn Neo's code is not used here. These notes describe the speed ideas found when reading its
sprite and fix layer drawing, in our own words, and what arqNEO does with each. arqNEO's picture
stays bit-exact to its own Exact mode, and keeps its per-line design.

| Idea | What FinalBurn Neo does | arqNEO |
|---|---|---|
| Clear tiles known ahead | A table, built at load, of the sprite and fix tiles with no pixels, so drawing skips them without reading the graphics | For the fix layer, a byte per tile (a bit per row), built at load for cartridge and BIOS ROMs; none for the Neo Geo CD's fix RAM or the bootleg board that rewrites its fix tiles, since those change while they run. For sprites a bit per tile was tried and measured no faster on the Pi 5 (a clear row is already skipped after its one 8-byte read), so it isn't kept |
| Graphics rearranged at load | Sprite and fix tiles turned into packed pixels | Sprites already packed at load (`neoLspcPrepare`); the fix ROM kept as it is |
| One routine per shrink size | Unrolled drawing for each of the 16 horizontal sizes | A table of the pixels shown at each size, and a straight run (no wrap test per pixel) when the sprite doesn't cross the line's end |
| Tile data kept from line to line | Fetched once a tile, kept for its 16 lines | Not used: arqNEO draws a line at a time from video RAM as it is then |
| Final colours | Written straight to the picture from a palette made when it changes | The same through the pen table, after the line's layers are done |
| Lines a call | The whole picture, or a slice between raster effects | One line, as the LSPC does |
| Sprite limit | Not kept | Kept (an option lifts it) |

## RetroAchievements

Read for how achievements see the machine's memory; again nothing is taken from its code.

| | What FinalBurn Neo gives the frontend | arqNEO |
|---|---|---|
| Cartridge systems (MVS, AES, the PCBs) | The 64 KB of work RAM (0x100000-0x10ffff) as `RETRO_MEMORY_SYSTEM_RAM`, and no memory map. rcheevos has no regions for its Arcade console, so it reads that buffer as it is | The same 64 KB as `RETRO_MEMORY_SYSTEM_RAM`. Its memory map (one entry at 0x100000) is passed over by rcheevos for Arcade |
| Byte order | 16-bit words in the host's order, as its 68000 interface keeps all mapped memory: the byte at an even address is the second byte of its word on a little-endian host | The same. Checked by running both cores on one set for 600 and 1800 frames: their buffers agree in layout (of the bytes either core had set, 28496 of 28934 equal as they are, against 19109 if one were byte-swapped), and the BIOS's variables at 0x10fd80, 0x10fd82 and 0x10fd83 are equal |
| Neo Geo CD | No `SYSTEM_RAM`; a memory map with the 2 MB program RAM at 0 and the memory card at 0x800000 | A map with the 64 KB of work RAM at 0x100000 first and the 2 MB of program RAM at 0. rcheevos's Neo Geo CD console reads 0x100000-0x10ffff through the map. Its bytes are in the 68000's order, not FinalBurn Neo's: see below |
| Saying achievements work | Doesn't call `RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS`; RetroArch assumes a core can | Calls it with true at load |

The Neo Geo CD's sets are made with NeoCD, the one core RetroAchievements lists for it (FinalBurn Neo is
listed for arcade only), and rcheevos's regions for it are written from what that core gives. Run beside it
as it is (its source wasn't read), its `SYSTEM_RAM` is the 2 MB from 0 with each word's high byte first. On
one disc at 1200 and 2400 frames, of the work RAM's words whose two bytes differ in either core, 1549 of
5599 and 6205 of 8236 were arqNEO's up to 1.4 byte-swapped, and none the same: a set's conditions read the
wrong byte of each word. So for a disc the work RAM the frontend sees is a copy in the 68000's order.
