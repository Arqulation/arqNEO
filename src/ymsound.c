/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * The SSG, ADPCM-A and ADPCM-B follow ymfm's model of them (Aaron Giles, BSD-3-Clause; see
 * LICENSES/BSD-3-Clause-ymfm.txt) as Geolith's C port has it (Rupert Carmichael, BSD-3-Clause; see
 * LICENSES/BSD-3-Clause-Geolith.txt); the FM and ADPCM's weight in the mix follows MAME's neogeo.cpp
 * (BSD-3-Clause; see LICENSES/BSD-3-Clause-MAME.txt). */

// The YM2610's sound. Every 144 of its clocks (432 master clocks) it makes a sample: the four FM
// channels (Arqulators' OPN, snd/opn, in its YM2610 form), the six ADPCM-A channels (every third
// sample, 18.5 kHz) and the ADPCM-B channel, mixed at full precision and clamped to 16 bits, as the
// chip sends them to its DAC (the YM3016). The SSG, its three square waves, noise and envelope, runs at
// 250 kHz (every 96 master clocks) and comes out apart, on the chip's analog pin; each sample here takes
// its average over the sample's time. The board mixes the two through equal resistors (the AES's
// schematic): the DAC's at 0.98 (MAME's weight), the SSG's at 0.73, which makes one SSG channel at full
// level as loud, peak to peak, as one FM carrier at full level. An MDFourier comparison of an AES's
// recording with the MiSTer core's mix, which has them so, matches within half a dB; Yamaha's
// datasheets put the SSG 0.6 dB louder, MAME 1.2 dB (docs/OPEN-QUESTIONS.md).
//
// The samples are made when something needs them: before a register changes, before the Z80 reads the
// ADPCM flags, and at the end of a frame, from the Z80's clock. A frame's are put in neoAudio.

#include "opn.h"
#include "machine.h"

#define OPN_NAME(x) neoOpn##x
#define OPN_OPNB 1
#define OPN_CHANNELS 0x36  // channels 2, 3, 5 and 6 of the OPN's six
#define OPN_DAC 0
#include "opn.inc"

enum {
	SAMPLE = 144 * NEO_MCLK_YM,  // master clocks a sample
	SSG_TICK = 32 * NEO_MCLK_YM, // master clocks an SSG step
	BUFFER = 4096,               // stereo pairs held between frames
};

enum { B_EOS = 1, B_READY = 2, B_PLAYING = 4 };

static struct {
	struct Opn fm;
	uint64_t next;              // the number of the next sample to make; sample k is at master clock k * SAMPLE
	// The SSG
	uint8_t ssg[16];
	uint32_t toneCount[3], toneState[3], envelopeCount, envelopeState, noiseCount, noiseState;
	uint64_t ssgNext;           // the master clock of its next step
	int32_t ssgValue;           // its output since its last step
	// ADPCM-A
	uint8_t a[0x30];
	struct {
		uint8_t playing, nibble, byte;
		uint32_t address;
		int32_t accumulator, step;
	} aChannel[6];
	// ADPCM-B
	uint8_t b[16];
	struct {
		uint8_t status, nibble, byte;
		uint16_t position;
		uint32_t address;
		int32_t accumulator, previous, step;
	} bChannel;
	// Samples made and not yet given out: the first is sample number bufferFirst.
	uint64_t bufferFirst;
	uint32_t bufferCount;
	int16_t buffer[BUFFER * 2];
} ym;

// The SSG

static uint32_t tonePeriod(int c) {
	return ym.ssg[2 * c] | (uint32_t) (ym.ssg[2 * c + 1] & 15) << 8;
}

static void ssgStep(void) {
	// Tone periods count in steps of the clock over 16; this runs at the clock over 8, so a square wave
	// turns over at the period itself.
	for (int c = 0; c < 3; c++) {
		if (++ym.toneCount[c] >= tonePeriod(c)) {
			ym.toneState[c] ^= 1;
			ym.toneCount[c] = 0;
		}
	}
	// Noise: the same, its count halved; a period of 0 is a period of 1.
	ym.noiseCount++;
	if ((ym.noiseCount >> 1) >= (uint32_t) (ym.ssg[6] & 0x1f) && ym.noiseCount != 1) {
		ym.noiseState ^= ((ym.noiseState & 1) ^ ((ym.noiseState >> 3) & 1)) << 17;
		ym.noiseState >>= 1;
		ym.noiseCount = 0;
	}
	if (++ym.envelopeCount >= (uint32_t) (ym.ssg[11] | ym.ssg[12] << 8)) {
		ym.envelopeState++;
		ym.envelopeCount = 0;
	}
}

// The three channels' levels summed (and scaled by 2/3, as they're mixed to one).
static int32_t ssgOutput(void) {
	static const int16_t amplitudes[32] = {
		0, 32, 78, 141, 178, 222, 262, 306, 369, 441, 509, 585, 701, 836, 965, 1112,
		1334, 1595, 1853, 2146, 2576, 3081, 3576, 4135, 5000, 6006, 7023, 8155, 9963, 11976, 14132, 16382,
	};
	uint8_t const shape = ym.ssg[13];
	unsigned const hold = shape & 1, alternate = (shape >> 1) & 1, attack = (shape >> 2) & 1, cont = (shape >> 3) & 1;
	uint32_t envelope;
	if ((hold | (cont ^ 1)) && ym.envelopeState >= 32) {
		ym.envelopeState = 32;
		envelope = ((attack ^ alternate) & cont) ? 31 : 0;
	} else {
		unsigned const up = alternate ? attack ^ ((ym.envelopeState >> 5) & 1) : attack;
		envelope = (ym.envelopeState & 31) ^ (up ? 0 : 31);
	}
	int32_t sum = 0;
	for (int c = 0; c < 3; c++) {
		unsigned const noise = ((ym.ssg[7] >> (3 + c)) & 1) | (ym.noiseState & 1);
		unsigned const tone = ((ym.ssg[7] >> c) & 1) | ym.toneState[c];
		uint32_t volume;
		if (!(noise & tone)) {
			volume = 0;
		} else if (ym.ssg[8 + c] & 0x10) {
			volume = envelope;
		} else {
			// A fixed level 15 is the envelope's 31.
			volume = (ym.ssg[8 + c] & 15) * 2u;
			if (volume) {
				volume |= 1;
			}
		}
		sum += amplitudes[volume];
	}
	return sum * 2 / 3;
}

// While all three channels are at a fixed level of 0 and the output has gone to 0, the steps are only
// counted (not in a state: ssgCatchUp makes them before anything reads the counters); nothing changes
// that but a register's write.
static uint64_t ssgPending;

// A counter's n steps at once, as ssgStep makes them one by one: counting up, and back to 0 with a turn
// when it reaches period (at least 1); the turns made.
static uint64_t countSteps(uint32_t* count, uint32_t period, uint64_t n) {
	uint64_t const first = *count + 1 >= period ? 1 : period - *count;  // the steps to the first turn
	if (n < first) {
		*count += (uint32_t) n;
		return 0;
	}
	*count = (uint32_t) ((n - first) % period);
	return 1 + (n - first) / period;
}

static void ssgCatchUp(void) {
	uint64_t const n = ssgPending;
	if (!n) {
		return;
	}
	ssgPending = 0;
	for (int c = 0; c < 3; c++) {
		uint32_t const period = tonePeriod(c);
		ym.toneState[c] ^= (uint32_t) (countSteps(&ym.toneCount[c], period ? period : 1, n) & 1);
	}
	// Noise turns at a count of twice its period, and at 2 for a period of 0 or 1; its shift register
	// comes round every 131071 turns.
	uint32_t const noisePeriod = (uint32_t) (ym.ssg[6] & 0x1f) * 2;
	for (uint64_t turns = countSteps(&ym.noiseCount, noisePeriod < 2 ? 2 : noisePeriod, n) % 131071; turns; turns--) {
		ym.noiseState ^= ((ym.noiseState & 1) ^ ((ym.noiseState >> 3) & 1)) << 17;
		ym.noiseState >>= 1;
	}
	uint32_t const envelopePeriod = (uint32_t) (ym.ssg[11] | ym.ssg[12] << 8);
	uint64_t const steps = countSteps(&ym.envelopeCount, envelopePeriod ? envelopePeriod : 1, n);
	if ((ym.ssg[13] & 1) | (~ym.ssg[13] >> 3 & 1)) {
		ym.envelopeState = ym.envelopeState + steps > 32 ? 32 : (uint32_t) (ym.envelopeState + steps);  // held at its end
	} else {
		ym.envelopeState += (uint32_t) steps;
	}
}

// The SSG's average over [from, to).
static int32_t ssgAverage(uint64_t from, uint64_t to) {
	int64_t area = 0;
	uint64_t t = from;
	while (ym.ssgNext <= to) {
		if (!ym.ssgValue && !((ym.ssg[8] | ym.ssg[9] | ym.ssg[10]) & 0x1f)) {
			// Silent from here to the next write: the steps counted, the output 0.
			uint64_t const n = (to - ym.ssgNext) / SSG_TICK + 1;
			ssgPending += n;
			ym.ssgNext += n * SSG_TICK;
			return (int32_t) (area / (int64_t) (to - from));
		}
		area += (int64_t) ym.ssgValue * (int64_t) (ym.ssgNext - t);
		t = ym.ssgNext;
		ssgStep();
		if ((ym.ssg[8] | ym.ssg[9] | ym.ssg[10]) & 0x1f) {
			ym.ssgValue = ssgOutput();
		} else {
			// All three at a fixed level of 0: silence, without working it out; the envelope held at its
			// end as ssgOutput holds it.
			ym.ssgValue = 0;
			if (((ym.ssg[13] & 1) | (~ym.ssg[13] >> 3 & 1)) && ym.envelopeState > 32) {
				ym.envelopeState = 32;
			}
		}
		ym.ssgNext += SSG_TICK;
	}
	area += (int64_t) ym.ssgValue * (int64_t) (to - t);
	return (int32_t) (area / (int64_t) (to - from));
}

// ADPCM-A

static uint8_t vromA(uint32_t address) {
	return address < neoRoms.v1Size ? neoRoms.v1[address] : 0;
}

static uint8_t vromB(uint32_t address) {
	if (neoRoms.v2) {
		return address < neoRoms.v2Size ? neoRoms.v2[address] : 0;
	}
	return vromA(address);  // one set of V ROMs for both
}

static void aKey(int c, bool on) {
	ym.aChannel[c].playing = on;
	if (on) {
		ym.aChannel[c].address = (uint32_t) (ym.a[0x10 + c] | ym.a[0x18 + c] << 8) << 8;
		ym.aChannel[c].nibble = 0;
		ym.aChannel[c].byte = 0;
		ym.aChannel[c].accumulator = 0;
		ym.aChannel[c].step = 0;
	}
}

// A channel's next step; true when it has reached its end.
static bool aStep(int c) {
	static const uint16_t steps[49] = {
		16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157,
		173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060,
		1166, 1282, 1411, 1552,
	};
	static const int8_t moves[8] = {-1, -1, -1, -1, 2, 5, 7, 9};
	if (!ym.aChannel[c].playing) {
		ym.aChannel[c].accumulator = 0;
		return false;
	}
	unsigned data;
	if (ym.aChannel[c].nibble == 0) {
		// The end address is the last 256 bytes played; only its low 20 bits are compared.
		uint32_t const end = (uint32_t) ((ym.a[0x20 + c] | ym.a[0x28 + c] << 8) + 1) << 8;
		if (((ym.aChannel[c].address ^ end) & 0xfffff) == 0) {
			ym.aChannel[c].playing = 0;
			ym.aChannel[c].accumulator = 0;
			return true;
		}
		ym.aChannel[c].byte = vromA(ym.aChannel[c].address++);
		data = ym.aChannel[c].byte >> 4;
		ym.aChannel[c].nibble = 1;
	} else {
		data = ym.aChannel[c].byte & 15;
		ym.aChannel[c].nibble = 0;
	}
	int32_t delta = (int32_t) (2 * (data & 7) + 1) * steps[ym.aChannel[c].step] / 8;
	if (data & 8) {
		delta = -delta;
	}
	ym.aChannel[c].accumulator = (ym.aChannel[c].accumulator + delta) & 0xfff;  // 12 bits, wrapping
	int32_t const step = ym.aChannel[c].step + moves[data & 7];
	ym.aChannel[c].step = step < 0 ? 0 : step > 48 ? 48 : step;
	return false;
}

static void aOutput(int c, int32_t out[2]) {
	if (!ym.aChannel[c].accumulator) {
		return;  // silent, whatever the level
	}
	int const volume = ((ym.a[0x08 + c] & 0x1f) ^ 0x1f) + ((ym.a[0x01] & 0x3f) ^ 0x3f);
	if (volume >= 63) {
		return;
	}
	int const multiply = 15 - (volume & 7), shift = 4 + 1 + (volume >> 3);
	int16_t const sample = (int16_t) (ym.aChannel[c].accumulator << 4);
	int32_t const value = ((sample * multiply) >> shift) & ~3;
	if (ym.a[0x08 + c] & 0x80) {
		out[0] += value;
	}
	if (ym.a[0x08 + c] & 0x40) {
		out[1] += value;
	}
}

// ADPCM-B (the YM2610's always plays from its ROMs, in 256-byte units)

static uint32_t bStart(void) {
	return (uint32_t) (ym.b[2] | ym.b[3] << 8) << 8;
}

static uint32_t bEnd(void) {
	return (((uint32_t) (ym.b[4] | ym.b[5] << 8) + 1) << 8) - 1;
}

static uint32_t bLimit(void) {
	return (((uint32_t) (ym.b[12] | ym.b[13] << 8) + 1) << 8) - 1;
}

static void bStartPlaying(void) {
	ym.bChannel.status = (uint8_t) ((ym.bChannel.status & ~B_EOS) | B_PLAYING);
	ym.bChannel.address = bStart();
	ym.bChannel.nibble = 0;
	ym.bChannel.byte = 0;
	ym.bChannel.position = 0;
	ym.bChannel.accumulator = 0;
	ym.bChannel.previous = 0;
	ym.bChannel.step = 127;
}

static void bReset(void) {
	memset(&ym.bChannel, 0, sizeof(ym.bChannel));
	ym.bChannel.status = B_READY;
	ym.bChannel.step = 127;
}

static void bStep(void) {
	if (!(ym.b[0] & 0x80) || !(ym.bChannel.status & B_PLAYING)) {
		ym.bChannel.status &= (uint8_t) ~B_PLAYING;
		return;
	}
	uint32_t const position = ym.bChannel.position + (uint32_t) (ym.b[9] | ym.b[10] << 8);
	ym.bChannel.position = (uint16_t) position;
	if (position < 0x10000) {
		return;
	}
	if (ym.bChannel.nibble == 0) {
		ym.bChannel.byte = vromB(ym.bChannel.address);
	}
	unsigned const data = (uint8_t) (ym.bChannel.byte << (4 * ym.bChannel.nibble)) >> 4;
	ym.bChannel.nibble ^= 1;
	if (ym.bChannel.nibble == 0) {
		if (ym.bChannel.address == bEnd()) {
			if (ym.b[0] & 0x10) {
				bStartPlaying();  // repeating
			} else {
				ym.bChannel.accumulator = 0;
				ym.bChannel.previous = 0;
				ym.bChannel.status = (uint8_t) ((ym.bChannel.status & ~B_PLAYING) | B_EOS);
				return;
			}
		} else if (ym.bChannel.address == bLimit()) {
			ym.bChannel.address = 0;
		} else {
			ym.bChannel.address = (ym.bChannel.address + 1) & 0xffffff;
		}
	}
	ym.bChannel.previous = ym.bChannel.accumulator;
	int32_t delta = (int32_t) (2 * (data & 7) + 1) * ym.bChannel.step / 8;
	if (data & 8) {
		delta = -delta;
	}
	int32_t const sum = ym.bChannel.accumulator + delta;
	ym.bChannel.accumulator = sum < -32768 ? -32768 : sum > 32767 ? 32767 : sum;
	static const uint8_t scales[8] = {57, 57, 57, 57, 77, 102, 128, 153};
	int32_t const step = ym.bChannel.step * scales[data & 7] / 64;
	ym.bChannel.step = step < 127 ? 127 : step > 24576 ? 24576 : step;
}

static void bOutput(int32_t out[2]) {
	if (!(ym.bChannel.previous | ym.bChannel.accumulator)) {
		return;  // silent
	}
	// Between its last two values, by how far it is to the next.
	int32_t value = (int32_t) (((int64_t) ym.bChannel.previous * (0x10000 - ym.bChannel.position) +
		(int64_t) ym.bChannel.accumulator * ym.bChannel.position) >> 16);
	value = (value * (int32_t) ym.b[11]) >> (8 + 1);
	if (ym.b[1] & 0x80) {
		out[0] += value;
	}
	if (ym.b[1] & 0x40) {
		out[1] += value;
	}
}

// Samples

static inline int32_t clamp16(int32_t x) {
	return x < -32768 ? -32768 : x > 32767 ? 32767 : x;
}

static void put(int32_t left, int32_t right) {
	if (ym.bufferCount == BUFFER) {
		// A frontend that stopped asking: the oldest goes.
		memmove(ym.buffer, ym.buffer + 2, (BUFFER - 1) * 2 * sizeof(int16_t));
		ym.bufferCount--;
		ym.bufferFirst++;
	}
	ym.buffer[ym.bufferCount * 2] = (int16_t) left;
	ym.buffer[ym.bufferCount * 2 + 1] = (int16_t) right;
	ym.bufferCount++;
}

// The parts left out of the mix (neoSoundMute); the CD's is read by neoCdMixAudio.
unsigned neoMuted;

void neoSoundMute(unsigned mask) {
	neoMuted = mask;
}

static void sample(void) {
	int32_t out[2];
	neoOpnClockWide(&ym.fm, out);
	if (__builtin_expect(neoMuted & NEO_MUTE_FM, 0)) {
		out[0] = out[1] = 0;
	}
	// ADPCM-A steps with the FM envelope, every third sample.
	if (ym.fm.envelope.divider == 0) {
		for (int c = 0; c < 6; c++) {
			if (aStep(c)) {
				neo.ym.eos |= (uint8_t) (1 << c);
			}
		}
	}
	bStep();
	// ADPCM-B's end flag: bit 6 follows it, hidden; bit 7 shows its changes.
	uint8_t const live = (ym.bChannel.status & B_EOS) ? 0x40 : 0x00;
	if ((live ^ neo.ym.eos) & 0x40) {
		neo.ym.eos = (uint8_t) ((neo.ym.eos & ~0xc0) | live | live << 1);
	}
	for (int c = 0; c < 6 && !(neoMuted & NEO_MUTE_ADPCM_A); c++) {
		aOutput(c, out);
	}
	if (!(neoMuted & NEO_MUTE_ADPCM_B)) {
		bOutput(out);
	}
	int32_t const left = clamp16(out[0]), right = clamp16(out[1]);
	uint64_t const at = ym.next * SAMPLE;
	int32_t const ssg = neoMuted & NEO_MUTE_SSG ? (ssgAverage(at - SAMPLE, at), 0) : ssgAverage(at - SAMPLE, at);
	put(clamp16((left * 98 + ssg * 73) / 100), clamp16((right * 98 + ssg * 73) / 100));
	ym.next++;
}

void neoYmRun(uint64_t until) {
	while (ym.next * SAMPLE <= until) {
		sample();
	}
}

void neoYmCsm(uint64_t at) {
	neoYmRun(at);
	neoOpnCsm(&ym.fm);
}

void neoYmFrame(uint64_t end) {
	neoYmRun(end);
	// The samples up to the frame's end.
	uint64_t const last = end / SAMPLE;
	uint64_t count = last + 1 > ym.bufferFirst ? last + 1 - ym.bufferFirst : 0;
	if (count > ym.bufferCount) {
		count = ym.bufferCount;
	}
	if (count > NEO_AUDIO_MAX) {
		count = NEO_AUDIO_MAX;
	}
	memcpy(neoAudio, ym.buffer, (size_t) count * 2 * sizeof(int16_t));
	neoAudioCount = (unsigned) count;
	if (neoRoms.cd) {
		neoCdMixAudio(neoAudio, (unsigned) count, ym.bufferFirst);
	}
	memmove(ym.buffer, ym.buffer + count * 2, (size_t) (ym.bufferCount - count) * 2 * sizeof(int16_t));
	ym.bufferCount -= (uint32_t) count;
	ym.bufferFirst += count;
}

// Registers

// At the board's power and reset: the registers and channels cleared (ADPCM-A's pans on and its levels
// full, ADPCM-B's limit open, as ymfm has them). The samples go on from where they were.
void neoYmSoundPower(void) {
	if (ym.next == 0) {
		// The very first: the samples start at the board's power.
		ym.next = 1;
		ym.bufferFirst = 1;
		ym.ssgNext = SSG_TICK;
	}
	neoOpnPower(&ym.fm);
	memset(ym.ssg, 0, sizeof(ym.ssg));
	for (int c = 0; c < 3; c++) {
		ym.toneCount[c] = ym.toneState[c] = 0;
	}
	ym.envelopeCount = ym.envelopeState = 0;
	ym.noiseCount = 0;
	ym.noiseState = 1;
	ssgPending = 0;
	memset(ym.a, 0, sizeof(ym.a));
	memset(ym.a + 0x08, 0xdf, 6);
	memset(ym.aChannel, 0, sizeof(ym.aChannel));
	memset(ym.b, 0, sizeof(ym.b));
	ym.b[12] = ym.b[13] = 0xff;
	bReset();
}

// The board's power: the samples from nothing.
void neoYmSoundStart(void) {
	memset(&ym, 0, sizeof(ym));
}

uint8_t neoYmSsgRead(unsigned address) {
	return ym.ssg[address & 15];
}

void neoYmRegister(unsigned address, uint8_t data) {
	if (address < 0x0e) {
		ssgCatchUp();
		ym.ssg[address] = data;
		if (address == 0x0d) {
			ym.envelopeState = 0;  // a new shape starts the envelope again
		}
	} else if (address < 0x10) {
		// The I/O ports the YM2610 lacks.
	} else if (address < 0x1c) {
		unsigned const r = address & 15;
		if (r == 0) {
			data = (uint8_t) ((data | 0x20) & ~0x40);  // always from its ROMs, never recording
		}
		ym.b[r] = data;
		if (r == 0) {
			if (data & 0x80) {
				bStartPlaying();
			} else {
				ym.bChannel.status &= (uint8_t) ~B_EOS;
			}
			if (data & 1) {
				bReset();
			}
		}
	} else if (address == 0x1c) {
		if (data & 0x80) {
			ym.bChannel.status &= (uint8_t) ~B_EOS;
		}
	} else if (address < 0x100 || address >= 0x130) {
		neoOpnWriteAddress(&ym.fm, (uint16_t) address);
		neoOpnWriteData(&ym.fm, data);
	} else {
		unsigned const r = address & 0x3f;
		ym.a[r] = data;
		if (r == 0) {
			for (int c = 0; c < 6; c++) {
				if (data >> c & 1) {
					aKey(c, !(data & 0x80));
				}
			}
		}
	}
}

size_t neoYmStateSize(void) {
	return sizeof(ym);
}

void neoYmStateSave(uint8_t* data) {
	ssgCatchUp();
	memcpy(data, &ym, sizeof(ym));
}

void neoYmStateLoad(const uint8_t* data) {
	memcpy(&ym, data, sizeof(ym));
	neoOpnLoaded(&ym.fm);  // a crafted state's indices and counters brought into range; a saved one unchanged
	// And the ADPCM channels' and the samples' the same way: what indexes a table or the buffer, or
	// would overflow a sum, kept to what decoding makes.
	for (int c = 0; c < 6; c++) {
		ym.aChannel[c].nibble &= 1;
		ym.aChannel[c].accumulator &= 0xfff;
		if (ym.aChannel[c].step < 0 || ym.aChannel[c].step > 48) {
			ym.aChannel[c].step = 0;
		}
	}
	ym.bChannel.nibble &= 1;
	ym.bChannel.accumulator = clamp16(ym.bChannel.accumulator);
	ym.bChannel.previous = clamp16(ym.bChannel.previous);
	if (ym.bChannel.step < 0 || ym.bChannel.step > 24576) {
		ym.bChannel.step = 127;
	}
	if (ym.bufferCount > BUFFER) {
		ym.bufferCount = BUFFER;
	}
	// The next sample and SSG step near the clock, and the samples waiting the ones before the next.
	uint64_t const at = ym.next > UINT64_MAX / SAMPLE ? UINT64_MAX : ym.next * SAMPLE;
	if (neoTimeLoaded(at) != at) {
		ym.next = neo.clock / SAMPLE + 1;
	}
	ym.ssgNext = neoTimeLoaded(ym.ssgNext);
	if (ym.bufferCount >= ym.next) {
		ym.bufferCount = 0;
	}
	ym.bufferFirst = ym.next - ym.bufferCount;
	ssgPending = 0;
}
