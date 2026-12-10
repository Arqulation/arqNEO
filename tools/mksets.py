#!/usr/bin/env python3
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later

"""Makes src/sets.inc, arqNEO's table of the cartridge sets and BIOSes it knows, from MAME's ROM lists.

    tools/mksets.py MAME_SOURCE > src/sets.inc

MAME_SOURCE is a MAME source tree (0.289, the version the table was made from), of which only
src/mame/snk/neogeo.cpp and hash/neogeo.xml are read. From the driver: each set's ROM_START block, its
GAME line and its machine configuration (which names the set's cartridge type and its controls), and
the BIOSes' list. From the software list (CC0): the cartridges the driver doesn't have, home-made ones
mostly, each laid out as MAME's cartridge slot loads a software list's cartridge
(src/devices/bus/neogeo/slot.cpp), with a joystick.

The table holds no names. A set is known by the CRC-32 of its name (the name of its zip, without .zip,
in lower case), and its parent by the CRC-32 of the parent's name, so that a clone's zip can find its
parent's in the same folder. Each ROM is kept as MAME lists it, but with the CRC-32 of its file's name
(lower case) in place of the name: its CRC, size and where it goes, as steps for src/sets.c to follow.
A cartridge type is kept as the name src/carts.h gives it (by chip and cartridge number), found here by
the CRC-32 of MAME's name for it.

The BIOS regions MAME repeats in every set (the 68000's BIOS, the Z80's, the fix layer's and the zoom
table) are left out: src/bios.c takes them from neogeo.zip or aes.zip. A set that brings its own BIOSes
(or names the few of neogeo.zip's it works with) lists them as NEO_STEP_BIOS steps, in the region
NEO_R_SETBIOS.

It stops on any ROM macro or machine configuration it doesn't know, so a new one is seen at once.
"""

import os
import re
import sys
import xml.etree.ElementTree as ET
import zlib

DRIVER = "src/mame/snk/neogeo.cpp"
PCB_DRIVER = "src/mame/snk/neopcb.cpp"  # the JAMMA PCB sets: no slot, their board's chips on it
SOFTWARE = "hash/neogeo.xml"

# MAME's cartridge types by the CRC-32 of their names, with the name src/carts.h gives each: the chip and
# the cartridge's number, or BOOT_nn for the bootleg boards in MAME's order (src/devices/bus/neogeo/carts.cpp).
CARTS = {
	0x79520fa1: "ROM", 0x2fc0fa53: "ROM_RAM", 0x723a2905: "CT0", 0xc155f952: "OVERLAY_242", 0x512f3f67: "CHALLENGE_250",
	0x480a28f0: "CMC42_070", 0xb3318fe6: "CMC42_256", 0x079c5a46: "CMC42_252", 0xa9a3e7ef: "CMC42_254", 0x9dec1bc2: "CMC42_255",
	0x21a3dfd5: "CMC42_259", 0x18bc007f: "CMC42_260", 0x46a82ca6: "CMC42_261", 0x7c631cf4: "CMC42_152",
	0x79dbc107: "CMC50_262", 0xff0edcf1: "CMC50_257", 0xda075f49: "CMC50_008",
	0x24acb08e: "SMA_251", 0x8927d679: "SMA_253", 0xb83be8a9: "SMA_253_AES", 0x26baf188: "SMA_256", 0x0bf20fa0: "SMA_256_ALT",
	0x423d599d: "SMA_257",
	0x32f69a8f: "PCM2_263", 0xd26f5e03: "PCM2_264", 0xc6bfd3b4: "PCM2_267", 0x258ad8a6: "PCM2_263_S1",
	0xb61a457a: "K2K2_265", 0x9c1b2435: "K2K2_266", 0xf5bfdd7b: "K2K2_270", 0x65151ac7: "K2K2_272", 0x6fa36c60: "K2K2_265_S1",
	0x485e346f: "PVC_268", 0x1aeacb7b: "PVC_269", 0xd58aaf31: "PVC_271", 0xc0608c72: "PVC_271_AES",
	0x54e8ddbb: "BOOT_01", 0x1224f8c3: "BOOT_02", 0x7894d831: "BOOT_03", 0xca18d9ba: "BOOT_04", 0xc4f52267: "BOOT_05",
	0x12ea6c52: "BOOT_06", 0x6dc064f7: "BOOT_07", 0x86bbb831: "BOOT_08", 0x19a3b433: "BOOT_09", 0xba5640dc: "BOOT_10",
	0x950a76b2: "BOOT_11", 0x280d6a6b: "BOOT_12", 0x50f91ab8: "BOOT_13", 0xb3509fec: "BOOT_14", 0x512e0ecb: "BOOT_15",
	0xc6e88ebc: "BOOT_16", 0x4b8ef964: "BOOT_17", 0x32100b60: "BOOT_18", 0x0747e75a: "BOOT_19", 0x0cca0239: "BOOT_20",
	0x13ead5df: "BOOT_21", 0x6abfc4d8: "BOOT_22", 0xc2952019: "BOOT_23", 0x56d4fd87: "BOOT_24", 0x99bd0785: "BOOT_25",
	0x2d09db11: "BOOT_26", 0xbdf50ec7: "BOOT_27",
}

# The JAMMA PCB sets' boards, by the CRC-32 of the init function neopcb.cpp gives each.
PCB_INITS = {0xf607c211: "PCB_268", 0xe95d7ef4: "PCB_269", 0xa715081d: "PCB_271"}

# MAME's region tags, and arqNEO's (src/sets.h). None: a BIOS region, loaded from the BIOS's zip instead.
REGIONS = {
	"cslot1:maincpu": "NEO_R_P", "cslot1:fixed": "NEO_R_S", "cslot1:audiocpu": "NEO_R_M", "cslot1:audiocrypt": "NEO_R_MCRYPT",
	"cslot1:ymsnd:adpcma": "NEO_R_V1", "cslot1:ymsnd:adpcmb": "NEO_R_V2", "cslot1:sprites": "NEO_R_C",
	"mainbios": "NEO_R_SETBIOS", "mcu": "NEO_R_MCU", "cslot1:pld": "NEO_R_PLD", "cslot1:hd64180": "NEO_R_HD64180",
	"audiobios": None, "fixedbios": None, "spritegen:zoomy": None,
	# The PCB sets' (neopcb.cpp), whose memories are the board's own
	"maincpu": "NEO_R_P", "fixed": "NEO_R_S", "audiocpu": "NEO_R_M", "audiocrypt": "NEO_R_MCRYPT",
	"ymsnd:adpcma": "NEO_R_V1", "sprites": "NEO_R_C",
}

# How each load macro spreads a file: bytes at a time, reversed or not, bytes passed over after each group.
LOADS = {
	"ROM_LOAD": (1, False, 0),
	"ROM_LOAD16_BYTE": (1, False, 1),
	"ROM_LOAD16_WORD_SWAP": (2, True, 0),
	"ROM_LOAD32_BYTE": (1, False, 3),
	"ROM_LOAD32_WORD_SWAP": (2, True, 2),
	"ROM_LOAD32_WORD": (2, False, 2),
}


def crc(text):
	return zlib.crc32(text.lower().encode())


def strip_comments(text):
	text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
	return re.sub(r"//[^\n]*", "", text)


def split_args(s):
	"""A macro call's arguments, split at the commas outside parentheses and quotes."""
	args, depth, cur, quoted = [], 0, "", False
	for ch in s:
		if ch == '"':
			quoted = not quoted
		if not quoted and ch == "(":
			depth += 1
		elif not quoted and ch == ")":
			depth -= 1
		if ch == "," and depth == 0 and not quoted:
			args.append(cur.strip())
			cur = ""
		else:
			cur += ch
	if cur.strip():
		args.append(cur.strip())
	return args


def calls(body):
	"""The macro calls in a block, in order: (name, arguments)."""
	out = []
	i = 0
	for m in re.finditer(r"\b([A-Z][A-Z0-9_]*)\s*\(", body):
		if m.start() < i:
			continue
		depth, j = 1, m.end()
		while depth and j < len(body):
			depth += {"(": 1, ")": -1}.get(body[j], 0)
			j += 1
		out.append((m.group(1), split_args(body[m.end():j - 1])))
		i = j
	return out


def parse_defines(text):
	"""The driver's ROM macros with arguments: name -> (parameters, body)."""
	defines = {}
	for m in re.finditer(r"#define\s+(\w+)\(([^)]*)\)\s*((?:[^\n]*\\\n)*[^\n]*)", text):
		params = [p.strip() for p in m.group(2).split(",") if p.strip()]
		defines[m.group(1)] = (params, m.group(3).replace("\\\n", "\n"))
	return defines


def flat_calls(body, defines):
	"""A block's macro calls with the driver's own ROM macros expanded in place (NEO_SFIX_128K,
	NEO_BIOS_AUDIO_128K...). NEOGEO_BIOS and ROM_Y_ZOOM only list the BIOS's files, which are left out."""
	out = []
	for name, args in calls(body):
		if name in ("NEOGEO_BIOS", "ROM_Y_ZOOM"):
			continue
		if name in defines and name != "ROM_LOAD16_WORD_SWAP_BIOS":
			params, text = defines[name]
			for p, a in zip(params, args):
				text = re.sub(r"\b%s\b" % re.escape(p), lambda _m, a=a: a, text)
			out += flat_calls(text, defines)
		else:
			out.append((name, args))
	return out


def number(s):
	return int(s, 0)


def hash_of(arg):
	m = re.search(r"CRC\(\s*([0-9a-fA-F]+)\s*\)", arg)
	flags = []
	if "BAD_DUMP" in arg:
		flags.append("NEO_ROM_BADDUMP")
	if "NO_DUMP" in arg:
		flags.append("NEO_ROM_NODUMP")
	return (int(m.group(1), 16) if m else 0), flags


LABELS = []  # the set's own BIOSes' names, as MAME gives them


def steps_of(name, body):
	"""A set's ROM_START block as steps: (op, region, name, crc, offset, length, group, skip, flags, file size)."""
	steps = []
	label = None
	japan = False
	region = None  # None: the region is a BIOS's, skipped
	skipping = False
	last = None  # the last file loaded: (name, crc, group, reverse, skip, flags) and its step's index
	file_used = 0
	for macro, args in body:
		if macro in ("ROM_REGION", "ROM_REGION16_BE"):
			tag = args[1].strip('"')
			if tag not in REGIONS:
				sys.exit("mksets: set %08x: unknown region %s" % (crc(name), tag))
			region = REGIONS[tag]
			skipping = region is None
			if not skipping:
				fill = 0xFF if "ERASEFF" in args[2] else 0
				steps.append(["NEO_STEP_REGION", region, 0, 0, 0, number(args[0]), 1, 0, [str(fill)]])
			last = None
			continue
		if skipping:
			continue
		if macro in LOADS:
			group, reverse, skip = LOADS[macro]
			file_crc, flags = hash_of(args[3])
			fname = args[0].strip('"')
			length = number(args[2])
			f = (["NEO_ROM_SWAP"] if reverse else []) + flags
			steps.append(["NEO_STEP_LOAD", region, crc(fname), file_crc, number(args[1]), length, group, skip, f, length])
			last = (len(steps) - 1, group, skip, f)
			file_used = length
		elif macro in ("ROM_CONTINUE", "ROM_RELOAD", "ROM_IGNORE"):
			if last is None:
				sys.exit("mksets: set %08x: %s with no file before it" % (crc(name), macro))
			index, group, skip, f = last
			first = steps[index]
			if macro == "ROM_IGNORE":
				file_used += number(args[0])
				steps.append(["NEO_STEP_IGNORE", region, first[2], first[3], 0, number(args[0]), group, skip, list(f)])
			elif macro == "ROM_CONTINUE":
				file_used += number(args[1])
				steps.append(["NEO_STEP_CONTINUE", region, first[2], first[3], number(args[0]), number(args[1]), group, skip, list(f)])
			else:
				steps.append(["NEO_STEP_RELOAD", region, first[2], first[3], number(args[0]), number(args[1]), group, skip, list(f)])
			# The file's whole size is what its first step finds it by.
			steps[index][9] = max(steps[index][9], file_used)
		elif macro == "ROM_DEFAULT_BIOS":
			# Only ever "japan" here (for the mahjong panel in the BIOS's own menus): a flag of the set's.
			if args[0].strip('"') != "japan":
				sys.exit("mksets: set %08x: default BIOS %s" % (crc(name), args[0]))
			japan = True
		elif macro == "ROM_SYSTEM_BIOS":
			label = args[2].strip('"')
		elif macro == "ROM_LOAD16_WORD_SWAP_BIOS":
			# One of the BIOSes the set offers in place of neogeo.zip's (offset: its name in neoBiosLabels).
			if region != "NEO_R_SETBIOS":
				sys.exit("mksets: set %08x: a BIOS outside the BIOS region" % crc(name))
			LABELS.append(label)
			file_crc, flags = hash_of(args[4])
			size = number(args[3])
			steps.append(["NEO_STEP_BIOS", region, crc(args[1].strip('"')), file_crc, len(LABELS) - 1, size, 2, 0, ["NEO_ROM_SWAP"], size])
			last = None
		elif macro == "ROM_FILL":
			steps.append(["NEO_STEP_FILL", region, 0, number(args[2]), number(args[0]), number(args[1]), 1, 0, []])
			last = None
		elif macro == "ROM_COPY":
			source = REGIONS.get(args[0].strip('"'))
			if source is None:
				sys.exit("mksets: set %08x: a copy from region %s" % (crc(name), args[0]))
			steps.append(["NEO_STEP_COPY", region, 0, number(args[1]), number(args[2]), number(args[3]), 1, 0, [source]])
			last = None
		else:
			sys.exit("mksets: set %08x: unknown ROM macro %s" % (crc(name), macro))
	return steps, japan


# The software list's data areas, and arqNEO's regions.
AREAS = {
	"maincpu": "NEO_R_P", "fixed": "NEO_R_S", "audiocpu": "NEO_R_M", "audiocrypt": "NEO_R_MCRYPT",
	"ymsnd:adpcma": "NEO_R_V1", "ymsnd:adpcmb": "NEO_R_V2", "sprites": "NEO_R_C",
}

# Its load flags as the driver's macros: bytes at a time, reversed or not, bytes passed over after each.
SOFTWARE_LOADS = {
	None: LOADS["ROM_LOAD"], "load16_byte": LOADS["ROM_LOAD16_BYTE"], "load16_word_swap": LOADS["ROM_LOAD16_WORD_SWAP"],
	"load32_byte": LOADS["ROM_LOAD32_BYTE"], "load32_word_swap": LOADS["ROM_LOAD32_WORD_SWAP"],
}


def software_steps(name, part):
	"""A software list cartridge as steps, as MAME's slot loads one: each data area a region, and the Z80's
	program again at 0x10000 after itself."""
	steps = []
	for area in part.findall("dataarea"):
		tag = area.get("name")
		if tag not in AREAS:
			sys.exit("mksets: software %08x: unknown data area %s" % (crc(name), tag))
		region = AREAS[tag]
		size = number(area.get("size"))
		fill = number(area.get("value")) if area.get("value") else 0
		if tag == "audiocrypt":
			# Decrypted into a Z80 region of its own size and 64 KB more.
			steps.append(["NEO_STEP_REGION", "NEO_R_M", 0, 0, 0, size + 0x10000, 1, 0, ["0"]])
		steps.append(["NEO_STEP_REGION", region, 0, 0, 0, size + (0x10000 if tag == "audiocpu" else 0), 1, 0, [str(fill)]])
		last = None
		file_used = 0
		for rom in area.findall("rom"):
			flag = rom.get("loadflag")
			status = rom.get("status")
			flags = (["NEO_ROM_BADDUMP"] if status == "baddump" else []) + (["NEO_ROM_NODUMP"] if status == "nodump" else [])
			offset = number(rom.get("offset", "0"))
			length = number(rom.get("size"))
			if flag in SOFTWARE_LOADS and rom.get("name"):
				group, reverse, skip = SOFTWARE_LOADS[flag]
				f = (["NEO_ROM_SWAP"] if reverse else []) + flags
				file_crc = int(rom.get("crc", "0"), 16)
				steps.append(["NEO_STEP_LOAD", region, crc(rom.get("name")), file_crc, offset, length, group, skip, f, length])
				last = (len(steps) - 1, group, skip, f)
				file_used = length
			elif flag in ("continue", "reload", "ignore"):
				if last is None:
					sys.exit("mksets: software %08x: %s with no file before it" % (crc(name), flag))
				index, group, skip, f = last
				first = steps[index]
				op = {"continue": "NEO_STEP_CONTINUE", "reload": "NEO_STEP_RELOAD", "ignore": "NEO_STEP_IGNORE"}[flag]
				if flag != "reload":
					file_used += length
				steps.append([op, region, first[2], first[3], offset, length, group, skip, list(f)])
				steps[index][9] = max(steps[index][9], file_used)
			elif flag == "fill":
				steps.append(["NEO_STEP_FILL", region, 0, number(rom.get("value", "0")), offset, length, 1, 0, []])
				last = None
			else:
				sys.exit("mksets: software %08x: unknown load flag %s" % (crc(name), flag))
		if tag == "audiocpu":
			steps.append(["NEO_STEP_COPY", region, 0, 0, 0x10000, size, 1, 0, [region]])
	return steps


def machine_configs(text):
	"""Each machine configuration's body, by name."""
	configs = {}
	for m in re.finditer(r"void\s+\w+::(\w+)\(machine_config &config(?:, char const \*\w+)?\)\s*\{(.*?)\n\}", text, re.S):
		configs[m.group(1)] = m.group(2)
	return configs


def describe(config, configs, seen=()):
	"""A machine configuration's cartridge type and controls, following the configurations it builds on."""
	body = configs[config]
	cart, controls, flags = None, None, set()
	for m in re.finditer(r"\b(\w+)\(config\)", body):
		if m.group(1) in configs and m.group(1) not in seen:
			c, k, f = describe(m.group(1), configs, seen + (config,))
			cart = c or cart
			controls = k or controls
			flags |= f
	m = re.search(r'cartslot_fixed\(config, "(\w+)"\)', body)
	if m:
		if crc(m.group(1)) not in CARTS:
			sys.exit("mksets: configuration %08x: unknown cartridge type %08x" % (crc(config), crc(m.group(1))))
		cart = CARTS[crc(m.group(1))]
	if "neogeo_memcard(config)" in body:
		flags.add("NEO_SET_MEMCARD")
	if "neogeo_mono(config)" in body:
		flags.add("NEO_SET_MONO")
	if 'set_default_bios_tag("japan")' in body:
		flags.add("NEO_SET_JAPAN_BIOS")
	if re.search(r'set_default_option\("mahjong"\)', body):
		controls = "NEO_CONTROLS_MAHJONG"
	if '"kiz4p"' in body:
		controls = "NEO_CONTROLS_FOUR_PLAYERS"
	if '"dial"' in body:
		controls = "NEO_CONTROLS_DIAL"
	# The trackball's option is named after the one game that has it, so it's kept as a CRC.
	if any(crc(option) == 0x2eeb434f for option in re.findall(r'"(\w+)"', body)):
		controls = "NEO_CONTROLS_TRACKBALL"
	if 'device_remove("edge")' in body:
		controls = "NEO_CONTROLS_PANEL"
	if '"joy"' in body and controls is None:
		controls = "NEO_CONTROLS_JOYSTICK"
	return cart, controls, flags


def bios_list(text, defines):
	"""The BIOSes MAME lists for the MVS (neogeo.zip) and the AES (aes.zip): (system, key, label, file name, crc, size)."""
	out = []

	def take(system, body):
		key = label = None
		for macro, args in flat_calls(body, {k: v for k, v in defines.items() if k.startswith("NEOGEO_UNIBIOS")}):
			if macro == "ROM_SYSTEM_BIOS":
				key, label = args[1].strip('"'), args[2].strip('"')
			elif macro == "ROM_LOAD16_WORD_SWAP_BIOS":
				out.append((system, key, label, args[1].strip('"'), hash_of(args[4])[0], number(args[3])))

	m = re.search(r"#define NEOGEO_BIOS\s*\\\n((?:[^\n]*\\\n)*[^\n]*)", text)
	take("NEO_SYSTEM_MVS", m.group(1).replace("\\\n", "\n"))
	m = re.search(r"ROM_START\( aes \)(.*?)ROM_END", text, re.S)
	take("NEO_SYSTEM_AES", m.group(1))
	return out


def c_string(s):
	return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
	if len(sys.argv) != 2:
		sys.exit("usage: tools/mksets.py MAME_SOURCE > src/sets.inc")
	text = strip_comments(open(os.path.join(sys.argv[1], DRIVER), encoding="utf-8").read())
	pcb_text = strip_comments(open(os.path.join(sys.argv[1], PCB_DRIVER), encoding="utf-8").read())
	defines = parse_defines(text)
	pcb_defines = {**defines, **parse_defines(pcb_text)}
	configs = machine_configs(text)
	configs.update(machine_configs(pcb_text))
	roms = {m.group(1): m.group(2) for m in re.finditer(r"ROM_START\(\s*(\w+)\s*\)(.*?)ROM_END", text, re.S)}
	pcb_roms = {m.group(1): m.group(2) for m in re.finditer(r"ROM_START\(\s*(\w+)\s*\)(.*?)ROM_END", pcb_text, re.S)}
	game_line = r"^GAME\(\s*[0-9?]+\s*,\s*(\w+)\s*,\s*(\w+)\s*,\s*(\w+)\s*,\s*\w+\s*,\s*\w+\s*,\s*(\w+)\s*,[^\n]*?,\s*(MACHINE_[A-Z_| ]+|0)\s*\)\s*$"
	games = re.findall(game_line, text, re.M)
	pcb_games = re.findall(game_line, pcb_text, re.M)
	if len(games) != len(re.findall(r"^GAME\(", text, re.M)) or len(pcb_games) != len(re.findall(r"^GAME\(", pcb_text, re.M)):
		sys.exit("mksets: a GAME line wasn't understood")

	print("// Made by tools/mksets.py from MAME 0.289's neogeo.cpp, neopcb.cpp and hash/neogeo.xml; edit the tool, not this.")
	print()
	all_steps, sets = [], []
	for name, parent, config, init, flags in games:
		if config not in configs:
			sys.exit("mksets: set %08x: unknown machine configuration" % crc(name))
		cart, controls, set_flags = describe(config, configs)
		if cart is None or controls is None:
			sys.exit("mksets: set %08x: no cartridge type or controls" % crc(name))
		if "MACHINE_NOT_WORKING" in flags:
			set_flags.add("NEO_SET_NOT_WORKING")
		steps, japan = steps_of(name, flat_calls(roms[name], defines))
		if japan:
			set_flags.add("NEO_SET_JAPAN_BIOS")
		first = len(all_steps)
		all_steps += steps
		sets.append((crc(name), 0 if parent == "neogeo" else crc(parent), cart, controls, sorted(set_flags), first, len(steps)))

	# The JAMMA PCB sets: their board by their init function, their BIOS and controls their own.
	for name, parent, config, init, flags in pcb_games:
		if crc(init) not in PCB_INITS:
			sys.exit("mksets: set %08x: unknown PCB init %08x" % (crc(name), crc(init)))
		_, controls, set_flags = describe(config, configs)
		if controls is None:
			sys.exit("mksets: set %08x: no controls" % crc(name))
		if "MACHINE_NOT_WORKING" in flags:
			set_flags.add("NEO_SET_NOT_WORKING")
		steps, _ = steps_of(name, flat_calls(pcb_roms[name], pcb_defines))
		first = len(all_steps)
		all_steps += steps
		sets.append((crc(name), 0 if parent == "0" else crc(parent), PCB_INITS[crc(init)], controls, sorted(set_flags), first, len(steps)))

	# The software list's cartridges the drivers don't have.
	driver_sets = {g[0] for g in games} | {g[0] for g in pcb_games}
	for software in ET.parse(os.path.join(sys.argv[1], SOFTWARE)).getroot().findall("software"):
		name = software.get("name")
		if name in driver_sets:
			continue
		part = software.find("part")
		cart = "ROM"
		for feature in part.findall("feature"):
			if feature.get("name") == "slot":
				if crc(feature.get("value")) not in CARTS:
					sys.exit("mksets: software %08x: unknown cartridge type %08x" % (crc(name), crc(feature.get("value"))))
				cart = CARTS[crc(feature.get("value"))]
		set_flags = {"NEO_SET_MEMCARD"} | ({"NEO_SET_NOT_WORKING"} if software.get("supported") == "no" else set())
		steps = software_steps(name, part)
		first = len(all_steps)
		all_steps += steps
		parent = software.get("cloneof")
		sets.append((crc(name), crc(parent) if parent else 0, cart, "NEO_CONTROLS_JOYSTICK", sorted(set_flags), first, len(steps)))

	print("static const struct NeoStep neoSteps[] = {")
	for s in all_steps:
		op, region, name, file_crc, offset, length, group, skip, f = s[:9]
		size = s[9] if len(s) > 9 else length
		if op == "NEO_STEP_REGION":
			flags = f[0]
		elif op == "NEO_STEP_COPY":
			flags = f[0]
		else:
			flags = "|".join(f) or "0"
		print("\t{%s, %s, 0x%08x, 0x%08x, 0x%08x, 0x%08x, 0x%08x, %d, %d, %s}," % (
			op, region, name, file_crc, offset, length, size, group, skip, flags))
	print("};")
	print()
	print("static const struct NeoSet neoSets[] = {")
	for name, parent, cart, controls, flags, first, count in sets:
		print("\t{0x%08x, 0x%08x, NEO_CART_%s, %s, %s, %d, %d}," % (name, parent, cart, controls, "|".join(flags) or "0", first, count))
	print("};")
	print()
	print("static const char* const neoBiosLabels[] = {")
	for label in LABELS:
		print("\t%s," % c_string(label))
	print("};")
	print()
	print("static const struct NeoBiosFile neoBiosFiles[] = {")
	for system, key, label, fname, file_crc, size in bios_list(text, defines):
		print("\t{%s, %s, %s, 0x%08x, 0x%08x, 0x%x}," % (system, c_string(key), c_string(label), crc(fname), file_crc, size))
	print("};")


main()
