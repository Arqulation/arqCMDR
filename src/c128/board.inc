/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What the C128's board has over the C64's: c64.c takes this in when it's made for a C128 (c128.c). In C64 mode it's the C64's code that
// runs, in C128 mode the accesses are these. After the C128 Programmer's Reference Guide, chapters 13 and 16; what it leaves open is marked as assumed

// What of a cycle the CPU has before it at 2 MHz: all of it, its second half, or the next one's without the first
enum { HALF_NONE, HALF_LEFT, HALF_LOST };
enum { FIRST_HALF = 1, SECOND_HALF = 2 };

static bool is64(const struct C64* o) { return o->m.mmu.mode & MMU_C64; }

// What's outside on the MMU's lines, high where nothing pulls them down
static uint8_t mmuLines(const struct C64Machine* m) {
	return (uint8_t) ((m->cart.lines & CART_GAME ? MMU_GAME : 0) | (m->cart.lines & CART_EXROM ? MMU_EXROM : 0) | (m->wide ? 0 : MMU_40_COLUMNS));
}

// What's in each 256 bytes; NULL is not memory, or some of it isn't
static void map128(struct C64* o) {
	struct C64Machine* const m = &o->m;
	const struct C64Roms* const r = &o->roms;
	for (unsigned n = 0; n < 256; n++) {
		unsigned const a = n << 8;
		uint8_t* const ram = m->ram + mmuRam(&m->mmu, a);
		const uint8_t* page = ram;
		uint8_t* to = ram;
		switch (mmuWhat(&m->mmu, a)) {
		case MMU_RAM: break;
		case MMU_IO: page = NULL, to = NULL; break;
		case MMU_ITSELF: break;
		case MMU_BASIC_LOW: page = r->basicLow + (a - 0x4000); break;
		case MMU_BASIC_HIGH: page = r->basicHigh + (a - 0x8000); break;
		case MMU_KERNAL: page = r->kernal128 + (a - 0xC000); break;
		case MMU_CHARS: page = r->chars + 0x1000 + (a & 0xFFF); break;
		case MMU_INTERNAL: page = r->internal ? r->internal + (a - 0x8000) : NULL; break;
		case MMU_EXTERNAL: page = r->external ? r->external + (a - 0x8000) : NULL; break;
		}
		o->pages[n] = page, o->pagesTo[n] = to;
	}
	// (The last page is the MMU's own at its start: what's behind that)
	enum MmuWhat const last = mmuWhat(&m->mmu, 0xFF05);
	o->lastPage = last == MMU_RAM ? m->ram + mmuRam(&m->mmu, 0xFF00) : last == MMU_KERNAL ? r->kernal128 + 0x3F00
		: last == MMU_INTERNAL && r->internal ? r->internal + 0x7F00 : last == MMU_EXTERNAL && r->external ? r->external + 0x7F00 : NULL;
	o->pages[0xFF] = NULL, o->lastTo = o->pagesTo[0xFF], o->pagesTo[0xFF] = NULL;
	// The VIC-II has one of the two banks, and the characters in any 16 KB of it
	unsigned const bank = ~ciaPortA(&m->cia[1]) & 3;
	const uint8_t* const sees = m->ram + mmuVicBank(&m->mmu) + 0x4000 * bank;
	for (unsigned n = 0; n < 4; n++) {
		o->vicReads[n] = sees + 0x1000 * n;
	}
	unsigned const port = portPins(o);
	if (!(port & 4)) {
		o->vicReads[1] = r->chars + 0x1000;
	}
	// And two lots of colors, one for the CPU and one for the VIC-II, by the lines that pick the ROMs in C64 mode
	o->colorCpu = m->color + (port & 1 ? 0x400 : 0), o->colorVic = m->color + (port & 2 ? 0x400 : 0);
}

// The same in C64 mode, where the MMU can't be reached but still moves the RAM: measured
static void mapMoved(struct C64* o) {
	struct C64Machine* const m = &o->m;
	for (unsigned n = 0; n < 256; n++) {
		const uint8_t* const plain = m->ram + (n & 0xF0) * 0x100;
		const uint8_t* const from = o->reads[n >> 4];
		uint8_t* const to = o->writes[n >> 4];
		uint8_t* const moved = m->ram + mmuRam(&m->mmu, n << 8);
		o->pages[n] = from == plain ? moved : from ? from + (n & 15) * 0x100 : NULL;
		o->pagesTo[n] = to == plain ? moved : to ? to + (n & 15) * 0x100 : NULL;
	}
	for (unsigned n = 0; n < 4; n++) {
		bool const ram = o->vicReads[n] >= m->ram && o->vicReads[n] < m->ram + 0x10000;
		o->vicReads[n] += ram ? mmuVicBank(&m->mmu) : 0;
	}
}

static void vdcSync(struct C64* o) {
	struct C64Machine* const m = &o->m;
	vdcRun(&m->vdc, (uint32_t) (m->clock - m->vdcAt), videos[o->video].hz, o->drawWide ? o->wide[0] : NULL);
	m->vdcAt = m->clock;
}

// The registers that only the C128 has. False where the address is one the C64 has too
static bool readMore(struct C64* o, unsigned a, uint8_t* v) {
	struct C64Machine* const m = &o->m;
	switch (a >> 8 & 15) {
	case 0: case 1: case 2: case 3:
		if ((a & 63) == 0x2F || (a & 63) == 0x30) {
			*v = a & 1 ? m->moreLines | 0xF8 : m->speed | 0xFC;
			return true;
		}
		return false;
	case 5: *v = is64(o) ? 0xFF : mmuRead(&m->mmu, a, mmuLines(m)); return true;
	case 6: vdcSync(o), *v = vdcRead(&m->vdc, a); return true;
	case 7: *v = m->vic.bus; return true;
	default: return false;
	}
}

static bool writeMore(struct C64* o, unsigned a, uint8_t v) {
	struct C64Machine* const m = &o->m;
	switch (a >> 8 & 15) {
	case 0: case 1: case 2: case 3:
		if ((a & 63) == 0x2F) {
			m->moreLines = v & 7;
			keysChanged(o);
			return true;
		}
		if ((a & 63) == 0x30) {
			m->half = (v & 1) > (m->speed & 1) ? HALF_LOST : m->half;
			m->speed = v & 3;
			return true;
		}
		return false;
	case 5:
		if (!is64(o)) {
			ciaSync(m, 0);  // (what its serial port has sent went where it was turned until now)
			mmuWrite(&m->mmu, a, v);
			map(o);
		}
		return true;
	case 6: vdcSync(o), vdcWrite(&m->vdc, a, v); return true;
	case 7: o->told = (a & 0xFFF) == 0x7FF ? v : o->told; return true;
	default: return false;
	}
}

// An access of the CPU's at 2 MHz, when it has the VIC-II's half of the cycle too. The chips go by the second half all the same, so an access to one
// that comes in the first takes the whole cycle; and the first is the VIC-II's own while it refreshes the memory, and in the cycle after 2 MHz is
// switched on. The answer is which halves it took
static inline unsigned tickFast(struct C64* o, bool chip) {
	struct C64Machine* const m = &o->m;
	enum { REFRESH = 11, REFRESHES = 5 };
	bool const lost = m->half == HALF_LOST, second = m->half == HALF_LEFT;
	m->half = HALF_NONE;
	if (second) {
		return SECOND_HALF;
	}
	tick(o);
	if (lost) {
		return SECOND_HALF;
	}
	if (chip || (unsigned) m->vic.cycle - REFRESH < REFRESHES) {
		return FIRST_HALF | SECOND_HALF;
	}
	m->half = HALF_LEFT;
	return FIRST_HALF;
}

// The VIC-II still shows its display then, but the memory is the CPU's in both halves, so what it gets are the CPU's bytes: those of the first half
// for the dots, and the second's low four bits for a character's color. (Of the character itself it gets nothing, as its eight lines are cut off)
static inline void fastShows(struct C64Machine* m, unsigned halves, uint8_t v) {
	struct Vic2* const vic = &m->vic;
	enum { DOTS = 16, CHARACTERS = 15, COLUMNS = 40 };
	if (halves & FIRST_HALF && (unsigned) vic->cycle - DOTS < COLUMNS) {
		vic->column.dots = v;
	}
	if (halves & SECOND_HALF && vic->badLine && (unsigned) vic->cycle - CHARACTERS < COLUMNS && vic->vmli < COLUMNS) {
		vic->matrix[vic->vmli] = 0xFF;
		vic->color[vic->vmli] = v & 15;
	}
}

static uint8_t readRest(struct C64* o, unsigned a) {
	struct C64Machine* const m = &o->m;
	if (a >> 12 == 13) {
		return readIo(o, a);
	}
	if (a >> 8 == 0xFF) {
		return a < 0xFF05 ? mmuReadHigh(&m->mmu, a) : o->lastPage ? o->lastPage[a & 0xFF] : m->vic.bus;
	}
	return m->vic.bus;
}

static void writeRest(struct C64* o, unsigned a, uint8_t v) {
	struct C64Machine* const m = &o->m;
	if (a >> 12 == 13) {
		writeIo(o, a, v);
	} else if (a < 0xFF05) {
		mmuWriteHigh(&m->mmu, a, v);
		map(o);
	} else if (o->lastTo) {
		o->lastTo[a & 0xFF] = v;
	}
}

static inline uint8_t read128(struct C64* o, unsigned a) {
	struct C64Machine* const m = &o->m;
	const uint8_t* const page = o->pages[a >> 8];
	unsigned halves = 0;
	o->at = a;
	if (m->speed & 1) {
		halves = tickFast(o, !page && a >> 12 == 13);
	} else {
		tick(o);
		while (__builtin_expect(m->vic.ba, 0)) {
			m->cpu.held = true;
			c6510Sample(&m->cpu);
			tick(o);
		}
	}
	uint8_t const v = __builtin_expect(a < 2, 0) ? readPort(o, a) : __builtin_expect(page != NULL, 1) ? page[a & 0xFF] : readRest(o, a);
	fastShows(m, halves, v);
	return m->cpuBus = v;
}

static inline void write128(struct C64* o, unsigned a, uint8_t v) {
	struct C64Machine* const m = &o->m;
	uint8_t* const page = o->pagesTo[a >> 8];
	o->at = 0x10000u | v;
	if (m->speed & 1) {
		fastShows(m, tickFast(o, !page && a >> 12 == 13), v);
	} else {
		tick(o);
	}
	m->cpuBus = v;
	if (__builtin_expect(a < 2, 0)) {
		writePort(o, a, v);
	} else if (__builtin_expect(page != NULL, 1)) {
		page[a & 0xFF] = v;
	} else {
		writeRest(o, a, v);
	}
}
