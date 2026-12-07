/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * The command set and what each does follow MAME's upd1990a.cpp (BSD-3-Clause; see
 * LICENSES/BSD-3-Clause-MAME.txt). */

// The MVS's NEC uPD4990A calendar. Its CS, OE and C0-C2 pins are tied high, so it takes its commands
// serially: REG_RTCCTRL (0x380051) drives its data in (bit 0), clock (bit 1) and strobe (bit 2), and
// REG_STATUS_A (0x320001) reads its TP pulse (bit 6) and data out (bit 7). Its 32768 Hz crystal's
// timing is worked out from the board's clock when it's read, so between reads it costs nothing, and a
// state saved and loaded runs on the same.

#include "machine.h"

enum {
	MODE_REGISTER_HOLD, MODE_SHIFT, MODE_TIME_SET, MODE_TIME_READ, MODE_TP_64HZ, MODE_TP_256HZ, MODE_TP_2048HZ,
	MODE_TP_4096HZ, MODE_TP_1S, MODE_TP_10S, MODE_TP_30S, MODE_TP_60S, MODE_INT_RESET, MODE_INT_RUN, MODE_INT_STOP, MODE_TEST,
};

#define SECOND 24000000ull  // master clocks

static uint8_t bcd(unsigned n) {
	return (uint8_t) ((n / 10) << 4 | n % 10);
}

static unsigned binary(uint8_t b) {
	return (unsigned) (b >> 4) * 10 + (b & 15);
}

static unsigned daysIn(unsigned month, unsigned year) {
	static const uint8_t days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
	if (month < 1 || month > 12) {
		return 31;
	}
	return days[month - 1] + (month == 2 && year % 4 == 0);
}

// A second on, the calendar's carries as the chip makes them (the year two BCD digits, leap every 4).
static void addSecond(void) {
	uint8_t* t = neo.rtc.time;
	unsigned s = binary(t[0]) + 1, m = binary(t[1]), h = binary(t[2]), d = binary(t[3]);
	unsigned weekday = t[4] & 15, month = t[4] >> 4, year = binary(t[5]);
	if (s >= 60) {
		s = 0;
		if (++m >= 60) {
			m = 0;
			if (++h >= 24) {
				h = 0;
				weekday = (weekday + 1) % 7;
				if (++d > daysIn(month, year)) {
					d = 1;
					if (++month > 12) {
						month = 1;
						year = (year + 1) % 100;
					}
				}
			}
		}
	}
	t[0] = bcd(s), t[1] = bcd(m), t[2] = bcd(h), t[3] = bcd(d), t[4] = (uint8_t) (month << 4 | weekday), t[5] = bcd(year);
}

// The seconds counted up to now.
static void catchUp(void) {
	if (!neo.rtc.counting) {
		neo.rtc.secondStart = neo.clock;
		return;
	}
	while (neo.clock - neo.rtc.secondStart >= SECOND) {
		neo.rtc.secondStart += SECOND;
		addSecond();
	}
}

static unsigned toggled(uint64_t start, uint32_t rate, uint32_t per) {
	if (!rate) {
		return 0;
	}
	// The first toggle at start, then one every per/rate seconds.
	return (unsigned) (((neo.clock - start) * rate / (SECOND * per) + 1) & 1);
}

void neoRtcPower(void) {
	uint8_t time[6];
	memcpy(time, neo.rtc.time, sizeof(time));
	memset(&neo.rtc, 0, sizeof(neo.rtc));
	memcpy(neo.rtc.time, time, sizeof(time));
	neo.rtc.secondStart = neo.clock;
	neo.rtc.counting = 1;
}

// Sets the calendar (at load, from the frontend's clock).
void neoRtcSet(int year, int month, int day, int weekday, int hour, int minute, int second) {
	neo.rtc.time[0] = bcd((unsigned) second);
	neo.rtc.time[1] = bcd((unsigned) minute);
	neo.rtc.time[2] = bcd((unsigned) hour);
	neo.rtc.time[3] = bcd((unsigned) day);
	neo.rtc.time[4] = (uint8_t) (month << 4 | weekday);
	neo.rtc.time[5] = bcd((unsigned) (year % 100));
}

static void strobe(void) {
	catchUp();
	neo.rtc.mode = neo.rtc.command & 15;
	uint8_t const c = neo.rtc.mode;
	if (c == MODE_REGISTER_HOLD || (c >= MODE_TP_64HZ && c < MODE_TEST)) {
		neo.rtc.counting = 1;
	}
	switch (c) {
	case MODE_REGISTER_HOLD:
		neo.rtc.data0 = neo.rtc.dataOut, neo.rtc.dataStart = neo.clock, neo.rtc.dataRate = 2;  // 1 Hz
		neo.rtc.tp0 = (uint8_t) neoRtcTp(), neo.rtc.tpStart = neo.clock, neo.rtc.tpRate = 128, neo.rtc.tpPer = 1;  // 64 Hz
		break;
	case MODE_SHIFT:
		neo.rtc.counting = 1;
		neo.rtc.dataRate = 0;
		neo.rtc.dataOut = neo.rtc.shift[0] & 1;
		break;
	case MODE_TIME_SET:
		neo.rtc.counting = 0;
		neo.rtc.dataRate = 0;
		neo.rtc.dataOut = neo.rtc.shift[0] & 1;
		memcpy(neo.rtc.time, neo.rtc.shift, 6);
		// The divider's stages 10 to 15 reset: the next second a whole one away, less what the lower stages held.
		neo.rtc.secondStart = neo.clock - (neo.clock - neo.rtc.secondStart) % (SECOND / 64);
		break;
	case MODE_TIME_READ:
		neo.rtc.counting = 1;
		memcpy(neo.rtc.shift, neo.rtc.time, 6);
		neo.rtc.data0 = neo.rtc.dataOut, neo.rtc.dataStart = neo.clock, neo.rtc.dataRate = 2;
		break;
	case MODE_TP_64HZ:
	case MODE_TP_256HZ:
	case MODE_TP_2048HZ:
	case MODE_TP_4096HZ: {
		static const uint32_t rates[4] = {128, 512, 4096, 8192};
		neo.rtc.tp0 = (uint8_t) neoRtcTp(), neo.rtc.tpStart = neo.clock, neo.rtc.tpRate = rates[c - MODE_TP_64HZ], neo.rtc.tpPer = 1;
		break;
	}
	case MODE_TP_1S:
	case MODE_TP_10S:
	case MODE_TP_30S:
	case MODE_TP_60S: {
		static const uint32_t pers[4] = {1, 10, 30, 60};
		neo.rtc.tp0 = (uint8_t) neoRtcTp(), neo.rtc.tpStart = neo.clock, neo.rtc.tpRate = 2, neo.rtc.tpPer = pers[c - MODE_TP_1S];
		break;
	}
	default:
		// The interrupt modes and the test mode: nothing the board uses.
		break;
	}
}

void neoRtcWrite(uint8_t data) {
	unsigned const dataIn = data & 1, clk = (data >> 1) & 1, stb = (data >> 2) & 1;
	neo.rtc.dataIn = (uint8_t) dataIn;
	if (!neo.rtc.clk && clk) {
		// The command register always shifts; the bit leaving it goes on into the shift register.
		unsigned const in = neo.rtc.command & 1;
		neo.rtc.command = (uint8_t) ((neo.rtc.command >> 1) | (dataIn << 3));
		if (neo.rtc.mode == MODE_SHIFT) {
			for (int i = 0; i < 6; i++) {
				neo.rtc.shift[i] = (uint8_t) ((neo.rtc.shift[i] >> 1) | (i == 5 ? in << 7 : (neo.rtc.shift[i + 1] << 7) & 0x80));
			}
			neo.rtc.dataOut = neo.rtc.shift[0] & 1;
		}
	}
	neo.rtc.clk = (uint8_t) clk;
	if (!neo.rtc.stb && stb) {
		strobe();
	}
	neo.rtc.stb = (uint8_t) stb;
}

unsigned neoRtcTp(void) {
	return neo.rtc.tpRate ? (neo.rtc.tp0 ^ toggled(neo.rtc.tpStart, neo.rtc.tpRate, neo.rtc.tpPer)) : neo.rtc.tp0;
}

unsigned neoRtcData(void) {
	catchUp();
	if (neo.rtc.dataRate) {
		return neo.rtc.data0 ^ toggled(neo.rtc.dataStart, neo.rtc.dataRate, 1);
	}
	return neo.rtc.dataOut;
}
