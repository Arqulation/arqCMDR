/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The C128's Z80, which has the bus when it's switched on and hands it to the 8502. Its clock is 4 MHz, but only in the half of each cycle that
// the VIC-II leaves, so it gets two of its own in one of the computer's. c64.c takes this in after the 8502

static struct C64* zBoard;

static void zTick(unsigned clocks) {
	struct C64* const o = zBoard;
	struct C64Machine* const m = &o->m;
	for (m->zPart = (uint8_t) (m->zPart + clocks); m->zPart >= 2; m->zPart = (uint8_t) (m->zPart - 2)) {
		do {
			tick(o);
		} while (m->vic.ba);
	}
}

// In bank 0 its first 4 KB are its own ROM, which is the part of the KERNAL's at D000, and the colors are at 1000 too while the chips are there
static bool zRom(const struct C64* o, unsigned a) { return a < 0x1000 && !(o->m.mmu.config & 0x40); }
static bool zColors(const struct C64* o, unsigned a) { return a >> 10 == 4 && !(o->m.mmu.config & 0x41); }

static uint8_t zRead(unsigned a) {
	struct C64* const o = zBoard;
	o->at = a;
	if (zRom(o, a)) {
		return o->roms.kernal128[0x1000 + a];
	}
	if (zColors(o, a)) {
		return (uint8_t) (o->colorCpu[a & 0x3FF] | (o->m.vic.bus & 0xF0));
	}
	if (a >> 12 == 13 && !(o->m.mmu.config & 1)) {
		return o->m.ram[mmuRam(&o->m.mmu, a)];  // (it has the chips by IN and OUT. What's here to read: assumed)
	}
	const uint8_t* const page = o->pages[a >> 8];
	return page ? page[a & 0xFF] : readRest(o, a);
}

static void zWrite(unsigned a, uint8_t v) {
	struct C64* const o = zBoard;
	o->at = 0x10000u | v;
	if (zRom(o, a)) {
		o->m.ram[0xD000 + a] = v;  // (the MMU has moved the address, and there's no ROM to write to)
	} else if (zColors(o, a)) {
		o->colorCpu[a & 0x3FF] = v & 15;
	} else if (a >> 12 == 13) {
		o->m.ram[mmuRam(&o->m.mmu, a)] = v;
	} else if (o->pagesTo[a >> 8]) {
		o->pagesTo[a >> 8][a & 0xFF] = v;
	} else {
		writeRest(o, a, v);
	}
}

// (The chips are there whatever the configuration says: assumed)
static uint8_t zIn(unsigned a) { return zBoard->at = a, a >> 12 == 13 ? readIo(zBoard, a) : zRead(a); }
static void zOut(unsigned a, uint8_t v) {
	if (a >> 12 == 13) {
		zBoard->at = 0x10000u | v;
		writeIo(zBoard, a, v);
	} else {
		zWrite(a, v);
	}
}

#define z80 (zBoard->m.second)
#define Z80_STEP(clocks) zTick(clocks)
#define Z80_READ(a) zRead(a)
#define Z80_FETCH(a) zRead(a)
#define Z80_WRITE(a, v) zWrite(a, v)
#define Z80_IN(a) zIn(a)
#define Z80_OUT(a, v) zOut(a, v)
#include "z80.inc"

// One instruction of whichever CPU has the bus
static void step(struct C64* o) {
	struct C64Machine* const m = &o->m;
	if (!(m->mmu.mode & MMU_8502)) {
		zBoard = o;
		if (!m->cpu.irq || !z80Irq(0xFF)) {
			z80Instruction();
		}
	} else if (m->waits) {
		// (It's been held since the reset, and starts with that)
		m->waits = 0;
		c6510Reset(o, &m->cpu);
	} else {
		c6510Step(o, &m->cpu);
	}
}
#undef z80
