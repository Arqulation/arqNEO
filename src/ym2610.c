/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * The register map, the timers' periods and the busy time follow Yamaha's OPN family as ymfm models
 * it (MAME's 3rdparty/ymfm, BSD-3-Clause; see LICENSES/BSD-3-Clause-MAME.txt). */

// The YM2610 (OPNB) as the Z80 sees it: its four ports, its registers, the two timers and their
// interrupt, the status and the busy flag. Its timers count FM samples, 144 of its 8 MHz clocks each:
// 432 master clocks. They're worked out from the Z80's clock when they're due (neoYmTimers).

#include "machine.h"

enum {
	SAMPLE = 144 * NEO_MCLK_YM,  // master clocks an FM sample
	BUSY = 32 * 6 * NEO_MCLK_YM, // master clocks the chip is busy after a write
	IO_CYCLE = 4 * NEO_MCLK_Z80, // a Z80 I/O cycle
};

static uint64_t periodA(void) {
	return (uint64_t) (1024 - neo.ym.timerA) * SAMPLE;
}

static void nextTimer(void) {
	uint64_t next = UINT64_MAX;
	if (neo.ym.runningA && neo.ym.timerADeadline < next) {
		next = neo.ym.timerADeadline;
	}
	if (neo.ym.runningB && neo.ym.timerBDeadline < next) {
		next = neo.ym.timerBDeadline;
	}
	neo.ym.nextTimer = next;
}

static void updateIrq(void) {
	neo.ym.irq = (neo.ym.status & 3) != 0;
}

void neoYmPower(void) {
	memset(&neo.ym, 0, sizeof(neo.ym));
	neo.ym.nextTimer = UINT64_MAX;
	neo.ym.flagMask = 0xbf;
	neoYmSoundPower();
}

void neoYmTimersDue(uint64_t now) {
	while (neo.ym.runningA && neo.ym.timerADeadline <= now) {
		uint64_t const at = neo.ym.timerADeadline;
		if (neo.ym.mode & 0x04) {
			neo.ym.status |= 1;
		}
		if ((neo.ym.mode & 0xc0) == 0x80) {
			neoYmCsm(at);  // timer A keys channel 3 on in its CSM mode
		}
		neo.ym.timerADeadline = at + periodA();
	}
	while (neo.ym.runningB && neo.ym.timerBDeadline <= now) {
		if (neo.ym.mode & 0x08) {
			neo.ym.status |= 2;
		}
		neo.ym.timerBDeadline += (uint64_t) 16 * (256 - neo.ym.timerB) * SAMPLE;
	}
	nextTimer();
	updateIrq();
}

// A timer started counts its period from the write, as ymfm has it. On the chip the timers count
// samples, so a start takes effect at a sample's edge, up to a sample later; where those edges fall
// against the Z80's clock is anyone's guess, and counting from the write keeps arqNEO in step with
// MAME. The write's moment is its I/O cycle's start, where MAME puts it (the Z80 here reaches the
// port at the cycle's end, 4 T states on).
static void mode(uint8_t data) {
	neoYmTimers(neo.z80Clock);
	uint64_t const now = neo.z80Clock - IO_CYCLE;
	neo.ym.mode = data;
	neo.ym.status &= (uint8_t) ~((data >> 4) & 3);  // bits 4 and 5 reset the flags
	if ((data & 1) && !neo.ym.runningA) {
		neo.ym.runningA = 1;
		neo.ym.timerADeadline = now + periodA();
	} else if (!(data & 1)) {
		neo.ym.runningA = 0;
	}
	if ((data & 2) && !neo.ym.runningB) {
		neo.ym.runningB = 1;
		// Its 16-sample prescaler runs free, so its first count comes sooner by the samples made since
		// the prescaler last turned over (ymfm's: the samples begun before the write).
		uint64_t const made = (now + SAMPLE - 1) / SAMPLE;
		neo.ym.timerBDeadline = now + ((uint64_t) 16 * (256 - neo.ym.timerB) - (made & 15)) * SAMPLE;
	} else if (!(data & 2)) {
		neo.ym.runningB = 0;
	}
	nextTimer();
	updateIrq();
}

uint8_t neoYmRead(unsigned port) {
	neoYmTimers(neo.z80Clock);
	switch (port & 3) {
	case 0: {
		uint8_t status = neo.ym.status & 3;
		if (neo.z80Clock < neo.ym.busyUntil) {
			status |= 0x80;
		}
		return status;
	}
	case 1:
		if (neo.ym.address < 0x0e) {
			return neoYmSsgRead(neo.ym.address);
		}
		if (neo.ym.address < 0x10) {
			return 0xff;  // the I/O ports the YM2610 lacks
		}
		return neo.ym.address == 0xff ? 1 : 0;  // 0xff: its ID
	case 2:
		neoYmRun(neo.z80Clock);
		return neo.ym.eos & neo.ym.flagMask;
	default:
		return 0;
	}
}

void (*neoYmTrace)(uint64_t clock, unsigned port, uint8_t data);

void neoYmWrite(unsigned port, uint8_t data) {
	if (neoYmTrace) {
		neoYmTrace(neo.z80Clock, port & 3, data);
	}
	switch (port & 3) {
	case 0:
		neo.ym.address = data;
		return;
	case 2:
		neo.ym.address = 0x100 | data;
		return;
	case 1:
		if (neo.ym.address & 0x100) {
			return;  // the address is the upper half's
		}
		break;
	case 3:
		if (!(neo.ym.address & 0x100)) {
			return;
		}
		break;
	}
	// Everything the chip makes up to now is made with the registers as they were.
	neoYmRun(neo.z80Clock);
	unsigned const address = neo.ym.address;
	neo.ym.regs[address >> 8][address & 0xff] = data;
	switch (address) {
	case 0x24:
		neo.ym.timerA = (uint16_t) ((neo.ym.timerA & 3) | data << 2);
		break;
	case 0x25:
		neo.ym.timerA = (uint16_t) ((neo.ym.timerA & 0x3fc) | (data & 3));
		break;
	case 0x26:
		neo.ym.timerB = data;
		break;
	case 0x27:
		mode(data);
		break;
	case 0x1c:
		// The ADPCM channels' end flags: those set here are cleared and masked.
		neo.ym.flagMask = (uint8_t) (~data & 0xbf);
		neo.ym.eos &= (uint8_t) ~(data & 0xbf);
		break;
	}
	neoYmRegister(address, data);
	neo.ym.busyUntil = neo.z80Clock + BUSY;
}
