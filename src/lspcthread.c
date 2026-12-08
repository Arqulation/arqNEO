/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Fast's picture drawn on a thread of its own, as arqGEN's is: fed in order through a ring of the board's
// writes to video RAM and the palette and the lines to draw, each line drawn with its copies as they were
// when the line started, so the picture is the same as one drawn on the board's thread. The thread finds
// each line's sprites on its copy of video RAM as the board's thread does on its own (where the 68000 can
// read them). The memory the lines read besides (the sprites' and fix tiles', which the Neo Geo CD and
// one bootleg board write while a game runs) is changed only after a fence.

#include "machine.h"

#include <pthread.h>
#include <sched.h>
#include <string.h>

enum { RING = 1 << 16, POOL = 1024 };
enum { CMD_VRAM, CMD_PALETTE, CMD_LINE };

static uint16_t vram[0x8800];
static uint32_t pens[2][0x2000];
static struct NeoPainter painter = { vram, pens, .chainsStale = true };
static uint64_t ring[RING];
static struct NeoLine pool[POOL];
// The thread's and the board's counters on cache lines of their own.
static _Alignas(64) uint32_t ringHead;  // written by the board's thread
static _Alignas(64) uint32_t ringTail;  // by the picture's
static _Alignas(64) uint32_t headLocal, tailSeen, linesGiven;
static _Alignas(64) uint32_t linesDone;

static pthread_t thread;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static bool wanted, sleeping, stopping;
bool neoPictureThreaded;

static void* pictureThread(void* unused) {
	(void) unused;
	for (;;) {
		uint32_t tail = ringTail;
		while (tail != __atomic_load_n(&ringHead, __ATOMIC_ACQUIRE)) {
			uint64_t const c = ring[tail & (RING - 1)];
			unsigned const kind = (unsigned) (c >> 56);
			if (kind == CMD_VRAM) {
				uint16_t const address = (uint16_t) (c >> 16);
				vram[address] = (uint16_t) c;
				if ((address & 0xfe00) == 0x8200) {
					painter.chainsStale = true;
				}
			} else if (kind == CMD_PALETTE) {
				neoLspcPen(pens, (unsigned) (c >> 16) & 0x1fff, (uint16_t) c);
			} else {
				neoLspcLine(&painter, &pool[(uint32_t) c & (POOL - 1)]);
				__atomic_store_n(&linesDone, linesDone + 1, __ATOMIC_RELEASE);
			}
			tail++;
			__atomic_store_n(&ringTail, tail, __ATOMIC_RELEASE);
		}
		for (int spin = 0; spin < 20 && tail == __atomic_load_n(&ringHead, __ATOMIC_ACQUIRE); spin++) {
			sched_yield();
		}
		// Sleeping is set before the ring is looked at again, and publish looks at it after adding to the
		// ring, both in one order: one of the two sees the other.
		pthread_mutex_lock(&lock);
		__atomic_store_n(&sleeping, true, __ATOMIC_SEQ_CST);
		while (tail == __atomic_load_n(&ringHead, __ATOMIC_SEQ_CST) && !stopping) {
			pthread_cond_wait(&wake, &lock);
		}
		__atomic_store_n(&sleeping, false, __ATOMIC_SEQ_CST);
		bool const stop = stopping && tail == __atomic_load_n(&ringHead, __ATOMIC_SEQ_CST);
		pthread_mutex_unlock(&lock);
		if (stop) {
			return NULL;
		}
	}
}

static void wakeIfSleeping(void) {
	if (__atomic_load_n(&sleeping, __ATOMIC_SEQ_CST)) {
		pthread_mutex_lock(&lock);
		pthread_cond_broadcast(&wake);
		pthread_mutex_unlock(&lock);
	}
}

static void publish(void) {
	__atomic_store_n(&ringHead, headLocal, __ATOMIC_SEQ_CST);
	wakeIfSleeping();
}

static void push(uint64_t c) {
	if (headLocal - tailSeen >= RING) {
		tailSeen = __atomic_load_n(&ringTail, __ATOMIC_ACQUIRE);
		if (headLocal - tailSeen >= RING) {
			publish();
		}
		while (headLocal - tailSeen >= RING) {
			sched_yield();
			wakeIfSleeping();
			tailSeen = __atomic_load_n(&ringTail, __ATOMIC_ACQUIRE);
		}
	}
	ring[headLocal++ & (RING - 1)] = c;
}

// The copies made the board's.
static void copyBoard(void) {
	memcpy(vram, neo.lspc.vram, sizeof(vram));
	for (unsigned i = 0; i < 0x2000; i++) {
		neoLspcPen(pens, i, neo.lspc.palette[i]);
	}
	painter.chainsStale = true;
}

static void start(void) {
	copyBoard();
	headLocal = tailSeen = linesGiven = 0;
	ringHead = ringTail = linesDone = 0;
	stopping = false;
	neoPictureThreaded = pthread_create(&thread, NULL, pictureThread, NULL) == 0;
}

bool neoPictureLine(const struct NeoLine* l) {
	if (wanted && !neoPictureThreaded) {
		start();
	}
	if (!neoPictureThreaded) {
		return false;
	}
	while (linesGiven - __atomic_load_n(&linesDone, __ATOMIC_ACQUIRE) >= POOL) {
		publish();
		sched_yield();
	}
	pool[linesGiven & (POOL - 1)] = *l;
	push((uint64_t) CMD_LINE << 56 | (linesGiven++ & (POOL - 1)));
	// (Given sixteen lines at a time, so the thread isn't woken for each; a fence gives the rest.)
	if (!(linesGiven & 15)) {
		publish();
	}
	return true;
}

void neoPictureVram(uint16_t address, uint16_t data) {
	push((uint64_t) CMD_VRAM << 56 | (uint64_t) address << 16 | data);
}

void neoPicturePalette(unsigned index, uint16_t data) {
	push((uint64_t) CMD_PALETTE << 56 | (uint64_t) (index & 0x1fff) << 16 | data);
}

void neoPictureFence(void) {
	if (!neoPictureThreaded || __atomic_load_n(&ringTail, __ATOMIC_ACQUIRE) == headLocal) {
		return;
	}
	publish();
	while (__atomic_load_n(&ringTail, __ATOMIC_ACQUIRE) != headLocal) {
		wakeIfSleeping();
		sched_yield();
	}
	tailSeen = headLocal;
}

void neoPictureSync(void) {
	if (!neoPictureThreaded) {
		return;
	}
	neoPictureFence();
	copyBoard();
}

void neoPictureStop(void) {
	if (!neoPictureThreaded) {
		return;
	}
	neoPictureFence();
	pthread_mutex_lock(&lock);
	stopping = true;
	pthread_cond_broadcast(&wake);
	pthread_mutex_unlock(&lock);
	pthread_join(thread, NULL);
	neoPictureThreaded = false;
}

void neoPictureWanted(bool on) {
	if (!on) {
		neoPictureStop();
	}
	wanted = on;
}
