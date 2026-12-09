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
