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

// Where bank 0 is asked for, its first 4 KB are its own ROM, the part of the KERNAL's at D000. The colors are at 1000 too while the chips are there, in
// either bank. This and what follows is as VICE's test programs found it on C128s
static bool zRom(const struct C64* o, unsigned a) { return a < 0x1000 && !(o->m.mmu.config & 0xC0); }
static bool zColors(const struct C64* o, unsigned a) { return a >> 10 == 4 && !(o->m.mmu.config & 1); }

// It has the chips by IN and OUT only, and then always, in C64 mode too. Without the MMU's I/O bit the MMU can't be read there, but it can be written
static bool zDark(const struct C64* o, unsigned a) { return !is64(o) && a >> 8 == 0xD5 && o->m.mmu.config & 1; }

static uint8_t zMemory(struct C64* o, unsigned a) {
	const uint8_t* const page = o->pages[a >> 8];
	if (page) {
		return page[a & 0xFF];
	}
	if (is64(o)) {
		return a >> 12 == 13 && o->io ? readIo(o, a) : o->m.vic.bus;
	}
	return a >> 12 == 13 ? o->m.ram[mmuRam(&o->m.mmu, a)] : readRest(o, a);
}

static void zMemoryWrite(struct C64* o, unsigned a, uint8_t v) {
	uint8_t* const page = o->pagesTo[a >> 8];
	if (page) {
		page[a & 0xFF] = v;
	} else if (is64(o)) {
		if (a >> 12 == 13 && o->io) {
			writeIo(o, a, v);
		}
	} else if (a >> 12 == 13) {
		o->m.ram[mmuRam(&o->m.mmu, a)] = v;
	} else {
		writeRest(o, a, v);
	}
}

// But for its ROM
static uint8_t zPlain(struct C64* o, unsigned a) {
	return zColors(o, a) ? (uint8_t) (o->colorCpu[a & 0x3FF] | (o->m.vic.bus & 0xF0)) : zMemory(o, a);
}

static void zPlainWrite(struct C64* o, unsigned a, uint8_t v) {
	if (zColors(o, a)) {
		// (The RAM there stays as it is: CP/M's table of the keys is in it. VICE's c128modez80-09 doesn't tell, as it writes what's there already)
		o->colorCpu[a & 0x3FF] = v & 15;
	} else {
		zMemoryWrite(o, a, v);
	}
}

static uint8_t zRead(unsigned a) {
	struct C64* const o = zBoard;
	o->at = a;
	if (!is64(o) && zRom(o, a)) {
		return o->roms.kernal128[0x1000 + a];
	}
	return zPlain(o, a);
}

static void zWrite(unsigned a, uint8_t v) {
	struct C64* const o = zBoard;
	o->at = 0x10000u | v;
	if (!is64(o) && zRom(o, a)) {
		o->m.ram[0xD000 + a] = v;  // (the MMU has moved the address, and there's no ROM to write to)
	} else {
		zPlainWrite(o, a, v);
	}
}

static uint8_t zIn(unsigned a) {
	struct C64* const o = zBoard;
	o->at = a;
	if (a >> 12 == 13) {
		return zDark(o, a) ? o->m.vic.bus : readIo(o, a);
	}
	// (Its ROM isn't there for these, but the address is still moved)
	return !is64(o) && zRom(o, a) ? o->m.ram[0xD000 + a] : zPlain(o, a);
}

static void zOut(unsigned a, uint8_t v) {
	struct C64* const o = zBoard;
	o->at = 0x10000u | v;
	if (a >> 12 == 13) {
		writeIo(o, a, v);
	} else if (!is64(o) && zRom(o, a)) {
		o->m.ram[0xD000 + a] = v;
	} else {
		zPlainWrite(o, a, v);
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
