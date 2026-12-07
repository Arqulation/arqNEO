-- Copyright (c) 2026 Magnominus
--
-- SPDX-License-Identifier: GPL-2.0-or-later

-- Has MAME log what neorun's -iolog, -ymlog and -z80log log, in the same form, for tools/mamecmp.py to
-- compare: run by tools/mamecmp.sh with the files named in IOLOG, YMLOG and Z80LOG (each optional).
-- Times are master clocks (24 MHz) since power, where MAME puts the access: its bus cycle's start.

-- MAME runs the script again after a reset (the watchdog's): the first run's taps go on logging.
if arqneo_logging then
	return
end
arqneo_logging = true

local function now()
	local t = manager.machine.time
	return t.seconds * 24000000 + math.floor(t.attoseconds / 41666666667 + 0.5)
end

local files = {}
local function open(variable)
	local path = os.getenv(variable)
	if path then
		local f = io.open(path, "w")
		table.insert(files, f)
		return f
	end
end

local io_log, ym_log, z80_log = open("IOLOG"), open("YMLOG"), open("Z80LOG")
local main = manager.machine.devices[":maincpu"].spaces["program"]
local sound_io = manager.machine.devices[":audiocpu"].spaces["io"]
local sound_program = manager.machine.devices[":audiocpu"].spaces["program"]
taps = {}

if io_log or ym_log then
	table.insert(taps, main:install_write_tap(0x300000, 0x3fffff, "arqneo_io", function(offset, data, mask)
		local a, d = offset, data
		if mask == 0xff00 then
			d = (data >> 8) & 0xff
		elseif mask == 0x00ff then
			a, d = offset | 1, data & 0xff
		end
		if io_log then
			io_log:write(string.format("%d %06x %04x\n", now(), a, d))
		end
		if ym_log and offset & 0xfffffe == 0x320000 and (mask & 0xff00) ~= 0 then
			ym_log:write(string.format("%d C %02x\n", now(), (data >> 8) & 0xff))
		end
		return data
	end))
end

if ym_log then
	table.insert(taps, sound_io:install_write_tap(0x0000, 0xffff, "arqneo_ym", function(offset, data, mask)
		local port = offset & 0xff
		if port == 0x0c then
			ym_log:write(string.format("%d R %02x\n", now(), data & 0xff))
		elseif port >= 4 and port <= 7 then
			ym_log:write(string.format("%d %d %02x\n", now(), port - 4, data & 0xff))
		end
		return data
	end))
end

if z80_log then
	table.insert(taps, sound_program:install_write_tap(0x0000, 0xffff, "arqneo_z80", function(offset, data, mask)
		z80_log:write(string.format("%d %04x %02x\n", now(), offset, data & 0xff))
		return data
	end))
end

emu.add_machine_stop_notifier(function()
	for _, f in ipairs(files) do
		f:close()
	end
end)
