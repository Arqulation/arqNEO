-- Copyright (c) 2026 Magnominus
--
-- SPDX-License-Identifier: GPL-2.0-or-later

-- Has MAME save a cartridge's regions, as it left them once loaded and decrypted, for
-- tests/ref/mame0285-regions.txt. Run by tools/mameregions.sh, with MAME's debugger on (-debug -debugger
-- none) for its saver command, which writes a region's bytes as the host holds them (MAME's 16-bit
-- big-endian regions in the host's byte order: arqNEO's). ARQ_NEO_DUMP names the folder they go to, with
-- an index of them (index.txt: file, tag, size), for tools/mameregions.py to hash. Then the machine exits.

local folder = os.getenv("ARQ_NEO_DUMP")
local index = io.open(folder .. "/index.txt", "w")
local n = 0
for tag, region in pairs(manager.machine.memory.regions) do
	n = n + 1
	local file = string.format("%s/%d.bin", folder, n)
	manager.machine.debugger:command(string.format("saver %s,0,%x,%s", file, region.size, tag))
	index:write(string.format("%d.bin %s %d\n", n, tag, region.size))
end
index:close()
manager.machine:exit()
