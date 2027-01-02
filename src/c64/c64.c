/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "c64.h"
#include "start.h"

#include <stdio.h>
#include <string.h>

// The clocks: the CPU's cycles a second are the crystal's by 18 (PAL) or 14 (NTSC), times the chip's own ratios
static const struct {
	enum Vic2Model vic;
	uint32_t hz;
	uint8_t mains;
} videos[] = {
	[C64_PAL] = { VIC2_6569, 985248, 50 },
	[C64_NTSC] = { VIC2_6567R8, 1022727, 60 },
	[C64_NTSC_OLD] = { VIC2_6567R56A, 1022727, 60 },
	[C64_PAL_N] = { VIC2_6572, 1023440, 50 },
};

// How long the 6510's unconnected lines hold a level: about a third of a second
enum { PORT_HOLDS = 350000 };
enum { SENSE = 0x10, MOTOR = 0x20 };
enum { IRQ_VIC = 1, IRQ_CIA = 2 };
enum { NMI_CIA = 1, NMI_CART = 2, NMI_RESTORE = 4 };

double c64Hz(const struct C64* o) { return videos[o->video].hz; }
double c64FrameHz(const struct C64* o) {
	return c64Hz(o) / (vic2Lines(videos[o->video].vic) * vic2Cycles(videos[o->video].vic));
}
double c64SoundHz(const struct C64* o) { return c64Hz(o) / SID_SAMPLE_CYCLES; }
unsigned c64Rows(const struct C64* o) { return vic2Rows(videos[o->video].vic); }

// --- Memory

// The 6510's port as its pins are: the first three lines are pulled up, the sense line is the cassette's, the motor's
// is pulled down
static uint8_t portPins(const struct C64* o) {
	const struct C64Machine* const m = &o->m;
#if C64_IS_128
	uint8_t const outside = (uint8_t) (0x07 | (m->play ? 0 : SENSE) | (m->portHeld & 0x88) | (m->caps ? 0 : 0x40));
#else
	uint8_t const outside = (uint8_t) (0x07 | (m->play ? 0 : SENSE) | (m->portHeld & 0xC8));
#endif
	return (uint8_t) ((m->portOut & m->portWays) | (outside & ~m->portWays));
}

// (The motor runs while its line is low, which it is too as an input)
static bool motorRuns(const struct C64Machine* m) { return !(m->portOut & m->portWays & MOTOR); }

bool c64TapeRuns(const struct C64* o) { return o->tape && o->m.play && !o->m.tapeOver && motorRuns(&o->m); }

#if C64_IS_128
static void map128(struct C64* o);
static void mapMoved(struct C64* o);
#endif

// What's in each 4 KB, as the PLA has it
static void map(struct C64* o) {
	struct C64Machine* const m = &o->m;
#if C64_IS_128
	if (!(m->mmu.mode & MMU_C64)) {
		map128(o);
		return;
	}
	o->colorCpu = o->colorVic = m->color + 0x400;
#endif
	unsigned const port = portPins(o);
	bool const loram = port & 1, hiram = port & 2, charen = port & 4;
	bool const game = m->cart.lines & CART_GAME, exrom = m->cart.lines & CART_EXROM;
	const uint8_t* const low = o->cart.rom ? (m->cart.ramLow ? cartRam(&m->cart) : cartLow(&o->cart, &m->cart)) : NULL;
	const uint8_t* const high = o->cart.rom ? (m->cart.ramHigh ? cartRam(&m->cart) : cartHigh(&o->cart, &m->cart)) : NULL;
	for (unsigned n = 0; n < 16; n++) {
		o->reads[n] = o->writes[n] = m->ram + 0x1000 * n;
	}
	if (!game && exrom) {
		for (unsigned n = 1; n < 16; n++) {
			o->reads[n] = NULL, o->writes[n] = NULL;
		}
		o->io = true;
		if (low) {
			o->reads[8] = low, o->reads[9] = low + 0x1000;
			if (m->cart.ramLow) {
				o->writes[8] = cartRam(&m->cart), o->writes[9] = o->writes[8] + 0x1000;
			}
		}
		if (high) {
			o->reads[14] = high, o->reads[15] = high + 0x1000;
		}
	} else {
		if (low && !exrom && loram && hiram) {
			o->reads[8] = low, o->reads[9] = low + 0x1000;
		}
		if (!game && hiram) {
			o->reads[10] = high, o->reads[11] = high ? high + 0x1000 : NULL;
			if (m->cart.ramHigh) {
				o->writes[10] = cartRam(&m->cart), o->writes[11] = o->writes[10] + 0x1000;
			}
		} else if (game && hiram && loram) {
			o->reads[10] = o->roms.basic, o->reads[11] = o->roms.basic ? o->roms.basic + 0x1000 : NULL;
		}
		if (hiram) {
			o->reads[14] = o->roms.kernal, o->reads[15] = o->roms.kernal ? o->roms.kernal + 0x1000 : NULL;
		}
		o->io = charen && (loram || hiram);
		if (o->io) {
			o->reads[13] = NULL, o->writes[13] = NULL;
		} else if (hiram || (loram && game)) {
			o->reads[13] = o->roms.chars;
		}
		if (m->cart.atKernal && high) {
			o->reads[14] = high, o->reads[15] = high + 0x1000;
			if (m->cart.ramHigh) {
				// (the Expert's, which is at 8000 too)
				uint8_t* const ram = cartRam(&m->cart);
				o->reads[8] = ram, o->reads[9] = ram + 0x1000;
				o->writes[8] = o->writes[14] = ram, o->writes[9] = o->writes[15] = ram + 0x1000;
			}
		}
	}
	// (While the CPU is on its way to a freezer's NMI, its reads of the last 4 KB are watched)
	o->last = o->reads[15];
	if (m->cart.freezing) {
		o->reads[15] = NULL;
	}
	// The VIC-II's 16 KB, with the characters in two of the four
	unsigned const bank = ~ciaPortA(&m->cia[1]) & 3;
	for (unsigned n = 0; n < 4; n++) {
		o->vicReads[n] = m->ram + 0x4000 * bank + 0x1000 * n;
	}
	if (!game && exrom) {
		o->vicReads[3] = high ? high + 0x1000 : o->vicReads[3];
	} else if (!(bank & 1) && o->roms.chars) {
		o->vicReads[1] = o->roms.chars;
	}
#if C64_IS_128
	mapMoved(o);
#endif
}

// --- The chips' own times

static void findDue(struct C64* o) {
	const struct C64Machine* const m = &o->m;
	uint64_t due = m->ciaDue[0] < m->ciaDue[1] ? m->ciaDue[0] : m->ciaDue[1];
	due = m->todDue < due ? m->todDue : due;
	due = m->tapeStops < due ? m->tapeStops : due;
	o->due = m->tapeDue < due ? m->tapeDue : due;
}

static void setNmi(struct C64Machine* m, unsigned which, bool on) {
	uint8_t const was = m->nmiLine;
	m->nmiLine = (uint8_t) (on ? was | which : was & ~which);
	if (!was && m->nmiLine) {
		m->cpu.nmi = true;
	}
}

static void ciaLines(struct C64Machine* m, unsigned n) {
	if (n) {
		setNmi(m, NMI_CIA, m->cia[1].irq);
	} else {
		m->cpu.irq = (uint8_t) ((m->cpu.irq & ~IRQ_CIA) | (m->cia[0].irq ? IRQ_CIA : 0));
	}
}

#if C64_IS_128
// The first CIA's serial port is on the serial bus while the MMU has that turned outwards
static bool sendsFast(const struct C64Machine* m) { return m->mmu.mode & MMU_FAST_OUT && !(m->mmu.mode & MMU_C64) && m->cia[0].cra & 0x40; }

static void ciaSending(struct C64Machine* m) {
	for (; m->ciaAt[0] < m->clock; m->ciaAt[0]++) {
		uint8_t const was = m->cia[0].cntOut;
		ciaRun(&m->cia[0], 1);
		if (m->cia[0].cntOut != was && m->edgeCount < sizeof(m->edges)) {
			m->edges[m->edgeCount++] = (uint8_t) ((m->cia[0].cntOut ? FAST_CLOCK : 0) | (m->cia[0].spOut ? FAST_DATA : 0));
		}
	}
}
#endif

static void ciaSync(struct C64Machine* m, unsigned n) {
#if C64_IS_128
	if (!n && sendsFast(m)) {
		ciaSending(m);
	}
#endif
	if (m->clock > m->ciaAt[n]) {
		ciaRun(&m->cia[n], (uint32_t) (m->clock - m->ciaAt[n]));
		m->ciaAt[n] = m->clock;
	}
}

static void ciaPlan(struct C64Machine* m, unsigned n) {
	ciaLines(m, n);
	uint32_t const next = ciaNext(&m->cia[n]);
	m->ciaDue[n] = m->ciaAt[n] + (next < C64_NEVER ? next : C64_NEVER);
}

// (Past the end of what's on it too)
static bool tapeMoves(const struct C64* o) { return o->tape && o->m.play && motorRuns(&o->m); }

// How long the cassette's motor goes on turning once it's switched off, in cycles. A game whose music plays as it loads can have it off for
// a thousandth of a second each frame, and a tape that stood still for that would have its waves too long
enum { COASTS = 20000 };

// The cassette's next change of level is planned, or put off while it stands still
static void tapePlan(struct C64* o) {
	struct C64Machine* const m = &o->m;
	bool moves = tapeMoves(o);
	if (!moves && m->tapeMoves && m->play && o->tape) {
		m->tapeStops = m->tapeStops == UINT64_MAX ? m->clock + COASTS : m->tapeStops;
		moves = m->clock < m->tapeStops;
	}
	if (moves == tapeMoves(o)) {
		m->tapeStops = UINT64_MAX;
	}
	if (moves && !m->tapeMoves) {
		m->tapeDue = m->clock + m->tapeLeft + 1;
	} else if (!moves && m->tapeMoves) {
		m->tapeLeft = m->tapeDue > m->clock ? (uint32_t) (m->tapeDue - m->clock) : 0;
	}
	if (!moves) {
		m->tapeDue = UINT64_MAX;
	}
	m->tapeMoves = moves;
}

static void tapeEdge(struct C64* o) {
	struct C64Machine* const m = &o->m;
	enum { BLANK = 10 * 985248 };
	if (m->tapeOver) {
		m->play = 0;
		tapePlan(o);
		map(o);
		return;
	}
	uint32_t clocks = 0;
	uint8_t level = 0;
	if (arqTapeNext(o->tape, &m->tape, false, &clocks, &level) != ARQ_TAPE_PULSE) {
		// What's left of the tape is blank, and at its end the deck lets its keys up. Some games ask for STOP to be pressed and wait for
		// that, and take it for a copy when it comes in the first 5 seconds or not in 20
		m->tapeOver = 1;
		m->tapeDue += BLANK;
		return;
	}
	if (m->tapeLevel && !level) {
		ciaSync(m, 0);
		ciaFlag(&m->cia[0]);
		ciaPlan(m, 0);
	}
	m->tapeLevel = level;
	uint32_t const hz = videos[o->video].hz;
	if (o->tape->hz != hz) {
		uint64_t const part = (uint64_t) clocks * hz + m->tapePart;
		clocks = (uint32_t) (part / o->tape->hz);
		m->tapePart = (uint32_t) (part % o->tape->hz);
	}
	m->tapeDue += clocks ? clocks : 1;
}

static __attribute__((noinline)) void happen(struct C64* o) {
	struct C64Machine* const m = &o->m;
	for (unsigned n = 0; n < 2; n++) {
		if (m->clock >= m->ciaDue[n]) {
			ciaSync(m, n);
			ciaPlan(m, n);
		}
	}
	if (m->clock >= m->todDue) {
		for (unsigned n = 0; n < 2; n++) {
			ciaSync(m, n);
			ciaTod(&m->cia[n]);
			ciaPlan(m, n);
		}
		uint32_t const part = m->todPart + videos[o->video].hz;
		m->todDue += part / videos[o->video].mains;
		m->todPart = part % videos[o->video].mains;
	}
	if (m->clock >= m->tapeStops) {
		tapePlan(o);
	}
	while (m->clock >= m->tapeDue) {
		tapeEdge(o);
	}
	findDue(o);
}

static void sidSync(struct C64* o) {
	struct C64Machine* const m = &o->m;
	o->samples += sidRun(&m->sid, (uint32_t) (m->clock - m->sidAt), o->sound + o->samples, C64_SOUND_MOST - o->samples);
	m->sidAt = m->clock;
}

// --- The VIC-II

// What the CPU has on the bus as the chip runs: the byte it writes, or waits to read
static uint8_t cpuShows(const struct C64* o) {
#if C64_IS_128
	const uint8_t* const part = o->pages[o->at >> 8 & 255];
	return o->at & 0x10000 ? (uint8_t) o->at : part ? part[o->at & 0xFF] : o->m.cpuBus;
#endif
	const uint8_t* const page = o->reads[o->at >> 12 & 15];
	return o->at & 0x10000 ? (uint8_t) o->at : page ? page[o->at & 0xFFF] : o->m.cpuBus;
}

#define VIC2_NAME(x) vic##x
#define VIC2_BUS struct C64
#define VIC2_RD(o, a) ((o)->vicReads[(a) >> 12 & 3][(a) & 0xFFF])
#if C64_IS_128
#define VIC2_COLOR(o, a) ((o)->colorVic[a])
#else
#define VIC2_COLOR(o, a) ((o)->m.color[a])
#endif
#define VIC2_CPU(o) cpuShows(o)
#define VIC2_ROW(o, row) ((o)->draw ? (o)->picture[row] : NULL)
#if C64_IS_128
#define VIC2_TEST(o) ((o)->m.speed & 2)
#endif
#include "vic2.inc"

// --- The keyboard and the joysticks, which share the first CIA's ports

// The lines of its ports that something pulls low: the other port's through a key that's down, or a joystick
static void keyLines(const struct C64Machine* m, uint8_t* a, uint8_t* b) {
	struct Cia free = m->cia[0];
	free.inA = free.inB = 0xFF;
	unsigned lowA = (uint8_t) ~ciaPortA(&free) | m->pads[1], lowB = (uint8_t) ~ciaPortB(&free) | m->pads[0];
	// (Three keys at the corners of a square join four lines, so it's gone over until nothing changes)
	for (unsigned was = ~0u; was != (lowA << 8 | lowB);) {
		was = lowA << 8 | lowB;
		for (unsigned n = 0; n < 8; n++) {
			if (m->keys[n] && (lowA >> n & 1 || lowB & m->keys[n])) {
				lowA |= 1u << n;
				lowB |= m->keys[n];
			}
		}
#if C64_IS_128
		for (unsigned n = 0; n < 3; n++) {
			lowB |= m->moreLines >> n & 1 ? 0 : m->moreKeys[n];
		}
#endif
	}
	*a = (uint8_t) ~lowA, *b = (uint8_t) ~lowB;
}

static void keysChanged(struct C64* o) {
	struct C64Machine* const m = &o->m;
	uint8_t a, b;
	keyLines(m, &a, &b);
	m->cia[0].inA = a, m->cia[0].inB = b;
	// Port B's line 4, a joystick's button, is also the light pen's
	bool const pen = !(b & 0x10);
	if (pen && !m->penLine) {
		vicPen(&m->vic);
	}
	m->penLine = pen;
}

// The serial bus: anyone can pull its lines low. The drive is run only as far as the computer has come each time that one looks at
// them or changes them.
#if C64_IS_128
// What the drive has sent over the fast lines. (It comes a few cycles late, as the drive is only run when the computer looks; and each waits for the
// other's answer after a byte)
static void fastComes(struct C64* o) {
	struct C64Machine* const m = &o->m;
	uint8_t edges[64];
	unsigned const count = driveEdges(&o->drive, edges);
	if (!count || m->mmu.mode & (MMU_FAST_OUT | MMU_C64)) {
		return;
	}
	for (unsigned n = 0; n < count; n++) {
		ciaSp(&m->cia[0], edges[n] & FAST_DATA);
		ciaCnt(&m->cia[0], edges[n] & FAST_CLOCK);
	}
	ciaPlan(m, 0);
	findDue(o);
}
#endif

static void serialLines(struct C64* o, bool looks) {
	struct C64Machine* const m = &o->m;
	uint8_t const out = (uint8_t) (m->cia[1].pra & m->cia[1].ddra);
	uint8_t low = (uint8_t) ((out & 8 ? SERIAL_ATN : 0) | (out & 0x10 ? SERIAL_CLOCK : 0) | (out & 0x20 ? SERIAL_DATA : 0));
	if (o->drive.rom) {
#if C64_IS_128
		ciaSync(m, 0);
		low |= sendsFast(m) && !m->cia[0].spOut ? SERIAL_DATA : 0;
#endif
		driveRun(&o->drive, m->clock - m->driveAt, looks);
		m->driveAt = m->clock;
#if C64_IS_128
		driveFast(&o->drive, m->edges, m->edgeCount);
		m->edgeCount = 0;
		fastComes(o);
#endif
		driveLines(&o->drive, low);
		low |= drivePulls(&o->drive);
	}
	m->cia[1].inA = (uint8_t) (0x3F | (low & SERIAL_CLOCK ? 0 : 0x40) | (low & SERIAL_DATA ? 0 : 0x80));
}

// Which joystick a program reads: port A's lines are the one in port 2, and port B's the one in port 1, but for a read
// that's after the keyboard, which picks a column with port A first. (Some have it pick one column or the other for a few keys of their
// own, and read the joystick with that: a keyboard takes eight)
static void noteLook(struct C64* o, unsigned reg) {
	struct C64Machine* const m = &o->m;
	if (m->cpu.pc >= 0xE000 && o->roms.kernal && o->reads[14] == o->roms.kernal) {
		return;
	}
	uint8_t const with = (uint8_t) (m->cia[0].pra | ~m->cia[0].ddra);
	if (reg == CIA_PRA) {
		m->looked |= 2;
	} else {
		m->looked |= with == 0xFF || with == m->lookedWith || with == m->lookedBefore;
		m->lookedBefore = with != m->lookedWith ? m->lookedWith : m->lookedBefore;
		m->lookedWith = with;
	}
}

// Once a frame. A few reads as a program starts don't count, and the answer stays until there's a good reason for the other
static void judgeLooks(struct C64Machine* m) {
	bool const first = m->looked & 1;
	uint8_t* const l = m->looks;
	// (Port 1's may be read every tenth frame only, while the other isn't at all: it's forgotten slowly, and counts where it's read again)
	l[0] = (uint8_t) (first ? (l[0] < 116 ? l[0] + 4 : 120) : l[0] && !(m->frame & 7) ? l[0] - 1 : l[0]);
	l[1] = (uint8_t) (m->looked & 2 ? (l[1] < 118 ? l[1] + 2 : 120) : l[1] ? l[1] - 1 : 0);
	m->looked = 0;
	// (One read of port 2 now and then doesn't make it the one, and the first after a pause leaves 2 here)
	m->firstStick = l[1] >= 20 ? 0 : first && l[1] < 2 && l[0] >= 60 ? 1 : m->firstStick;
	// (Some look at them every few frames. A game for paddles leaves them alone for seconds at a time, between two balls: it's taken for one for some 20 seconds more)
	if (m->potLooked) {
		m->potLooks = (uint8_t) (m->potLooks < 120 ? m->potLooks + 1 : 120);
	} else if (m->potLooks && (!m->paddles || !(m->frame & 7))) {
		m->potLooks--;
	}
	m->potLooked -= m->potLooked > 0;
	m->paddles = m->potLooks >= 100 || (m->potLooks && m->paddles);
}

unsigned c64StickPort(const struct C64* o) { return o->m.firstStick || o->cart.firstStick ? 0 : 1; }

// The SID measures the paddles every 512 cycles, those of the ports CIA 1's lines 6 and 7 let through. Called before either that
// or a look at the result.
static void measurePots(struct C64Machine* m) {
	if (m->clock >> 9 != m->potAt >> 9) {
		unsigned const ports = (m->cia[0].pra | ~m->cia[0].ddra) >> 6 & 3;
		uint8_t least[2] = { 0xFF, 0xFF };
		for (unsigned n = 0; n < 4; n++) {
			uint8_t const pot = m->pots[n >> 1][n & 1];
			least[n & 1] = ports >> (n >> 1) & 1 && pot < least[n & 1] ? pot : least[n & 1];
		}
		m->sid.potX = least[0], m->sid.potY = least[1];
	}
	m->potAt = m->clock;
}

// --- The CPU's accesses

#if C64_IS_128
static inline void tick(struct C64* o);
static __attribute__((noinline)) uint8_t readIo(struct C64* o, unsigned a);
static __attribute__((noinline)) void writeIo(struct C64* o, unsigned a, uint8_t v);
static __attribute__((noinline)) void writePort(struct C64* o, unsigned a, uint8_t v);
static __attribute__((noinline)) uint8_t readPort(struct C64* o, unsigned a);
static inline void c6510Sample(struct M6502* c);
#include "../c128/board.inc"
#define COLORS(o) ((o)->colorCpu)
#else
#define COLORS(o) ((o)->m.color)
#endif

static __attribute__((noinline)) uint8_t readIo(struct C64* o, unsigned a) {
	struct C64Machine* const m = &o->m;
#if C64_IS_128
	uint8_t more;
	if (readMore(o, a, &more)) {
		return more;
	}
#endif
	switch (a >> 8 & 15) {
	case 0: case 1: case 2: case 3: return vicRead(&m->vic, a);
	case 4: case 5: case 6: case 7:
		sidSync(o);
		if ((a & 0x1F) == SID_POT_X || (a & 0x1F) == SID_POT_Y) {
			measurePots(m);
			m->potPorts = (m->cia[0].pra | ~m->cia[0].ddra) >> 6 & 3;
			m->potLooked = 4;
		}
		return sidRead(&m->sid, a);
	case 8: case 9: case 10: case 11: return (uint8_t) (COLORS(o)[a & 0x3FF] | (m->vic.bus & 0xF0));
	case 12: case 13: {
		unsigned const n = a >> 8 & 1, reg = a & 15;
		ciaSync(m, n);
		if (!n && reg <= CIA_PRB) {
			keysChanged(o);
			noteLook(o, reg);
		} else if (n && reg == CIA_PRA && o->drive.rom) {
			serialLines(o, true);
		}
#if C64_IS_128
		if (!n && (reg == CIA_ICR || reg == CIA_SDR) && o->drive.rom && !is64(o)) {
			serialLines(o, true);
		}
#endif
		uint8_t v = ciaRead(&m->cia[n], reg);
		if (!n && reg <= CIA_PRB) {
			v &= reg ? m->cia[0].inB : m->cia[0].inA;  // (a line pulled low is low, though the chip drives it high)
		}
		if (reg == CIA_ICR) {
			// (The CPU looks at the lines as the read lets go of them: it sees that a cycle later)
			m->ciaDue[n] = m->clock + 1;
		} else {
			ciaPlan(m, n);
		}
		findDue(o);
		return v;
	}
	default: {
		uint8_t const shown = m->cart.atKernal, lines = m->cart.lines, low = m->cart.low, high = m->cart.high;
		uint8_t const v = cartReadIo(&o->cart, &m->cart, a & 0x1FF, m->vic.bus, m->clock);
		if (lines != m->cart.lines || shown != m->cart.atKernal || low != m->cart.low || high != m->cart.high) {
			map(o);
		}
		return v;
	}
	}
}

static __attribute__((noinline)) void writeIo(struct C64* o, unsigned a, uint8_t v) {
	struct C64Machine* const m = &o->m;
#if C64_IS_128
	if (writeMore(o, a, v)) {
		return;
	}
#endif
	switch (a >> 8 & 15) {
	case 0: case 1: case 2: case 3: vicWrite(&m->vic, a, v); return;
	case 4: case 5: case 6: case 7:
		sidSync(o);
		sidWrite(&m->sid, a, v);
		o->told = (a & 0xFFF) == 0x7FF ? v : o->told;
		return;
	case 8: case 9: case 10: case 11: COLORS(o)[a & 0x3FF] = v & 15; return;
	case 12: case 13: {
		unsigned const n = a >> 8 & 1, reg = a & 15;
		ciaSync(m, n);
		if (!n && (reg == CIA_PRA || reg == CIA_DDRA)) {
			measurePots(m);
		}
		ciaWrite(&m->cia[n], reg, v);
		if (reg <= CIA_DDRB) {
			if (!n) {
				keysChanged(o);
			} else {
				serialLines(o, false);
				map(o);
			}
		}
		ciaPlan(m, n);
		findDue(o);
		return;
	}
	default:
		cartWriteIo(&o->cart, &m->cart, a & 0x1FF, v, m->clock);
		setNmi(m, NMI_CART, m->cart.nmi);
		map(o);
	}
}

// The CPU's own port, at 0 and 1; the RAM beneath gets what the VIC-II left on the bus
static __attribute__((noinline)) void writePort(struct C64* o, unsigned a, uint8_t v) {
	struct C64Machine* const m = &o->m;
	uint8_t const pins = portPins(o);
	m->portHeld = pins;
	if (a) {
		m->portOut = v;
	} else {
		m->portWays = v;
	}
	m->portHeld = (uint8_t) ((m->portOut & m->portWays) | (pins & ~m->portWays));
	m->portFades = m->clock + PORT_HOLDS;
#if C64_IS_128
	m->ram[mmuRam(&m->mmu, a)] = m->vic.bus;
#else
	m->ram[a] = m->vic.bus;
#endif
	tapePlan(o);
	findDue(o);
	map(o);
}

static __attribute__((noinline)) uint8_t readPort(struct C64* o, unsigned a) {
	if (o->m.clock >= o->m.portFades) {
		o->m.portHeld = 0;
	}
	return a ? portPins(o) : o->m.portWays;
}

static inline void tick(struct C64* o) {
	struct C64Machine* const m = &o->m;
	m->clock++;
	vicCycle(o, &m->vic);
	if (__builtin_expect(m->clock >= o->due, 0)) {
		happen(o);
	}
	m->cpu.irq = (uint8_t) ((m->cpu.irq & ~IRQ_VIC) | (m->vic.irq ? IRQ_VIC : 0));
}

static inline void c6510Sample(struct M6502* c);

static __attribute__((noinline)) uint8_t readLast(struct C64* o, unsigned a) {
	if (o->m.cart.freezing && a == 0xFFFA) {
		cartFreeze(&o->cart, &o->m.cart);
		setNmi(&o->m, NMI_CART, o->m.cart.nmi);
		map(o);
	}
	return o->last ? o->last[a & 0xFFF] : o->m.vic.bus;
}

// Some games on disk came with a dongle for the cassette port, which holds the line that says a button is down. They look at that line
// alone, over and over, and with no tape there's no other use in it. So the dongle goes in when a program does that: it isn't
// there before, as the KERNAL runs the motor with that line low, and the port reads differently. The KERNAL looks at it as well,
// and a program that runs a copy of it in RAM isn't one that looks.
static bool wantsDongle(const struct C64* o) {
	if (!o->drive.rom || !o->drive.disk || o->tape) {
		return false;
	}
	enum { KEYS = 0xEA61, PLAY = 0xF830, STILL = 0xF834 };
	const struct M6502* const c = &o->m.cpu;
	unsigned const from = c->pc - 2u;
	if (from == KEYS || from == PLAY || from == STILL) {
		return false;
	}
	uint8_t op[4];
	for (unsigned n = 0; n < 4; n++) {
		uint16_t const at = (uint16_t) (c->pc - 2 + n);
		if (at < 0x200 || o->reads[at >> 12] != o->m.ram + (at & 0xF000)) {
			return false;
		}
		op[n] = o->m.ram[at];
	}
	enum { LDA_ZERO = 0xA5, BIT_ZERO = 0x24, AND_NEXT = 0x29 };
	return op[1] == 1 && ((op[0] == LDA_ZERO && op[2] == AND_NEXT && op[3] == SENSE) || (op[0] == BIT_ZERO && c->a == SENSE));
}

static inline uint8_t cpuRead(struct C64* o, unsigned a) {
	struct C64Machine* const m = &o->m;
#if C64_IS_128
	if (!is64(o)) {
		return read128(o, a);
	}
	o->at = a;
	unsigned halves = 0;
	if (m->speed & 1) {
		halves = tickFast(o, a >> 12 == 13 && o->io);
	} else {
		tick(o);
	}
	while (__builtin_expect(m->vic.ba && !(m->speed & 1), 0)) {
#else
	o->at = a;
	tick(o);
	while (__builtin_expect(m->vic.ba, 0)) {
#endif
		m->cpu.held = true;
		c6510Sample(&m->cpu);  // (it goes on looking at the interrupts while it's held)
		tick(o);
	}
	uint8_t v;
#if C64_IS_128
	const uint8_t* const part = o->pages[a >> 8];
	const uint8_t* const page = part ? part - (a & 0xF00) : NULL;
#else
	const uint8_t* const page = o->reads[a >> 12];
#endif
	if (__builtin_expect(a < 2, 0)) {
		if (a == 1 && !o->m.play && wantsDongle(o)) {
			o->m.play = true;
		}
		v = readPort(o, a);
	} else if (__builtin_expect(page != NULL, 1)) {
		v = page[a & 0xFFF];
		if (__builtin_expect(o->cart.watchesLow, 0) && a >> 13 == 4) {
			cartReadLow(&o->cart, &m->cart, a, m->clock);
			map(o);
		}
	} else {
		v = a >> 12 == 13 && o->io ? readIo(o, a) : a >> 12 == 15 ? readLast(o, a) : m->vic.bus;
	}
#if C64_IS_128
	fastShows(m, halves, v);
#endif
	return m->cpuBus = v;
}

static inline void cpuWrite(struct C64* o, unsigned a, uint8_t v) {
	struct C64Machine* const m = &o->m;
#if C64_IS_128
	if (!is64(o)) {
		write128(o, a, v);
		return;
	}
	o->at = 0x10000u | v;
	if (m->speed & 1) {
		fastShows(m, tickFast(o, a >> 12 == 13 && o->io), v);
	} else {
		tick(o);
	}
#else
	o->at = 0x10000u | v;
	tick(o);
#endif
	m->cpuBus = v;
#if C64_IS_128
	uint8_t* const part = o->pagesTo[a >> 8];
	uint8_t* const page = part ? part - (a & 0xF00) : NULL;
#else
	uint8_t* const page = o->writes[a >> 12];
#endif
	if (__builtin_expect(a < 2, 0)) {
		writePort(o, a, v);
	} else if (__builtin_expect(page != NULL, 1)) {
		page[a & 0xFFF] = v;
		if (__builtin_expect(m->cart.ramLow, 0) && a >> 13 == 4 && !o->cart.ramShut) {
			cartRam(&m->cart)[a & 0x1FFF] = v;
		}
	} else if (a >> 12 == 13 && o->io) {
		writeIo(o, a, v);
	} else if (o->cart.keep && cartWriteRom(&o->cart, &m->cart, a, v)) {
		map(o);
	}
}

#define M6502_NAME(x) c6510##x
#define M6502_BUS struct C64
#define M6502_RD(o, a) cpuRead(o, a)
#define M6502_WR(o, a, v) cpuWrite(o, a, v)
#define M6502_CMOS 0
#define M6502_NMI_HELD 1
// A tape loader of the 1980s counts on the lowest bit, which most C64s give it (measured: testprogs' CPU/ane)
#define M6502_ANE 0xEF
#include "m6502.inc"

#if C64_IS_128
#include "../c128/second.inc"
#else
#define step(o) c6510Step(o, &(o)->m.cpu)
#endif

// --- The machine

void c64Init(struct C64* o) {
	memset(o, 0, sizeof(*o));
	o->cart.type = CART_NONE;
	o->cart.start = CART_OFF;
	o->told = -1;
	o->draw = o->autostart = true;
#if C64_IS_128
	o->drawWide = true;
#endif
}

void c64SetVideo(struct C64* o, enum C64Video video) { o->video = video; }

bool c64Runs(const struct C64* o) {
#if C64_IS_128
	return o->roms.basic && o->roms.kernal && o->roms.chars && o->roms.basicLow && o->roms.basicHigh && o->roms.kernal128;
#else
	return (o->roms.basic && o->roms.kernal && o->roms.chars) || (o->cart.rom && o->cart.ultimax);
#endif
}

static void restart(struct C64* o) {
	struct C64Machine* const m = &o->m;
	ciaReset(&m->cia[0]);
	ciaReset(&m->cia[1]);
	sidReset(&m->sid);
	cartReset(&o->cart, &m->cart);
#if C64_IS_128
	mmuReset(&m->mmu);
	zBoard = o;
	z80Reset();
	m->zPart = m->speed = m->half = 0;
	m->moreLines = 7;
	m->waits = 1;
#endif
	m->portOut = 0x3F, m->portWays = 0;  // (a cartridge that makes them outputs before it writes them still sees itself)
	m->nmiLine = 0;
	m->cpu.irq = 0;
	m->driveAt = m->clock;
	driveReset(&o->drive);
	serialLines(o, false);
	keysChanged(o);
	for (unsigned n = 0; n < 2; n++) {
		m->ciaAt[n] = m->clock;
		ciaPlan(m, n);
	}
	tapePlan(o);
	findDue(o);
	map(o);
#if !C64_IS_128
	c6510Reset(o, &m->cpu);
#endif
}

void c64Power(struct C64* o) {
	struct C64Machine* const m = &o->m;
	enum SidModel const sid = m->sid.model == SID_8580 ? SID_8580 : SID_6581;
	uint8_t const muted = m->sid.muted;
#if C64_IS_128
	uint8_t const caps = m->caps, wide = m->wide;
	memset(m, 0, sizeof(*m));
	m->caps = caps, m->wide = wide;
#else
	memset(m, 0, sizeof(*m));
#endif
	// The RAM comes up with 64 bytes of 0 and 64 of FF in turn, the other way round in every other 16 KB: a loader that looks for
	// cartridges by what's left of it wants FF first at D000
	for (unsigned a = 0; a < sizeof(m->ram); a++) {
		m->ram[a] = ((a >> 6 ^ a >> 14) & 1) ? 0xFF : 0;
	}
	vicPower(&m->vic, videos[o->video].vic);
	if (o->cart.lucky) {
		m->ram[0x2A6] = 0xFF, m->vic.raster = 120;
	}
	enum CiaKind const kind = o->laterCias ? CIA_6526A : CIA_6526;
	ciaPower(&m->cia[0], kind);
	ciaPower(&m->cia[1], kind);
	sidPower(&m->sid, sid);
	m->sid.muted = muted;
	memset(m->pots, 0xFF, sizeof(m->pots));
	arqTapeSeek(&m->tape, 0);
	m->tapeLevel = 1;
	m->tapeDue = m->tapeStops = UINT64_MAX;
	m->todDue = videos[o->video].hz / videos[o->video].mains;
	o->samples = 0;
	drivePower(&o->drive, c64Hz(o));
#if C64_IS_128
	vdcPower(&m->vdc, true);
	zBoard = o;
	z80Power(MOSFET_NMOS);
#endif
	restart(o);
}

void c64Reset(struct C64* o) {
	sidSync(o);
	restart(o);
}

// The KERNAL's variables: the keys waiting, the cursor blinking (0), and where they wait
enum { KEYS_WAITING = 0xC6, CURSOR_OFF = 0xCC, KEYS_AT = 0x277 };

bool c64Ready(const struct C64* o) {
	const struct C64Machine* const m = &o->m;
#if C64_IS_128
	if (!is64(o)) {
		// (Where the KERNAL looks at how many keys wait: seen)
		enum { NDX = 0xD0, LOOKS = 0xC25E, LOOKS_END = 0xC264 };
		return m->mmu.mode & MMU_8502 && o->pages[0xC2] == o->roms.kernal128 + 0x200 && !m->ram[NDX] && m->cpu.pc >= LOOKS && m->cpu.pc < LOOKS_END;
	}
#endif
	enum { WAIT = 0xE5CD, WAIT_END = 0xE5D6 };
	unsigned const first = o->roms.readyWaitEnd ? o->roms.readyWait : WAIT;
	unsigned const end = o->roms.readyWaitEnd ? o->roms.readyWaitEnd : WAIT_END;
	return o->reads[14] == o->roms.kernal && !m->ram[CURSOR_OFF] && !m->ram[KEYS_WAITING] && m->cpu.pc >= first && m->cpu.pc < end;
}

void c64Type(struct C64* o, const char* text) {
#if C64_IS_128
	if (!is64(o)) {
		enum { NDX = 0xD0, KEYD = 0x34A };
		unsigned length = 0;
		for (; text[length] && length < 10; length++) {
			o->m.ram[KEYD + length] = (uint8_t) text[length];
		}
		o->m.ram[NDX] = (uint8_t) length;
		return;
	}
#endif
	unsigned n = 0;
	for (; text[n] && n < 10; n++) {
		o->m.ram[KEYS_AT + n] = (uint8_t) text[n];
	}
	o->m.ram[KEYS_WAITING] = (uint8_t) n;
}

// Puts the program (its address first) in memory as LOAD would
static bool program(struct C64* o) {
	const uint8_t* const data = o->program;
	size_t size = o->programSize;
	if (size < 3) {
		return false;
	}
	unsigned at = data[0] | data[1] << 8;
	size -= 2;
	if (at + size > 0x10000) {
		return false;
	}
#if C64_IS_128
	// (One made while there was a bitmap. As LOAD does it goes where BASIC's programs are now, and its lines say anew where the next is)
	enum { WITH_BITMAP = 0x4001, TEXT = 0x2D };
	if (!is64(o) && at == WITH_BITMAP) {
		uint8_t* const ram = o->m.ram;
		at = ram[TEXT] | ram[TEXT + 1] << 8;
		if (at + size > 0xFF00) {
			return false;
		}
		memcpy(ram + at, data + 2, size);
		for (unsigned line = at; line + 4 < at + size && (ram[line] || ram[line + 1]);) {
			unsigned next = line + 4;
			while (next < at + size && ram[next]) {
				next++;
			}
			next++;
			ram[line] = (uint8_t) next, ram[line + 1] = (uint8_t) (next >> 8);
			line = next;
		}
	} else
#endif
	memcpy(o->m.ram + at, data + 2, size);
	unsigned const end = (unsigned) (at + size);
#if C64_IS_128
	if (!is64(o)) {
		enum { TEXT_TOP = 0x1210 };  // where the BASIC program ends; its variables are in the other bank
		o->m.ram[TEXT_TOP] = (uint8_t) end, o->m.ram[TEXT_TOP + 1] = (uint8_t) (end >> 8);
		return true;
	}
#endif
	// BASIC's variables start after it, and LOAD's end address
	static const uint8_t ends[] = { 0x2D, 0x2F, 0x31, 0xAE };
	for (unsigned n = 0; n < sizeof(ends); n++) {
		o->m.ram[ends[n]] = (uint8_t) end;
		o->m.ram[ends[n] + 1] = (uint8_t) (end >> 8);
	}
	return true;
}

// PLAY goes down a second after LOAD, once the computer has asked for it. With it down before, the KERNAL prints two lines less, and some
// programs that load over the screen are placed so that its READY. comes where it does after those.
static void pressPlay(struct C64* o) {
	struct C64Machine* const m = &o->m;
	if (c64Ready(o)) {
		m->asks = 1;
	} else if (m->asks && ++m->asks == 50) {
		c64Play(o, true);
	}
}

// Whether BASIC has a program: the first line says where the second is
static bool basicProgram(const struct C64* o) {
	const uint8_t* const ram = o->m.ram;
	unsigned const first = ram[0x2B] | ram[0x2C] << 8;
	return ram[(first + 1) & 0xFFFF] != 0;
}

// Types what loads a disk's first program, and RUN. Some disks have another first, that neither starts by itself nor is BASIC's, and
// something after it that starts the rest (c64Starter finds it): then it's that one. Its name comes in parts, as ten characters are all that wait.
// So it is where the first ran, loaded nothing and ended: one that clears the scores, say.
static void startDisk(struct C64* o) {
	enum { FRESH, LOADED, DONE, TYPING, FOUND, PART = 10, LOAD_END = 0xAE };
	struct C64Machine* const m = &o->m;
#if C64_IS_128
	if (!is64(o)) {
		enum { RUNMOD = 0x7F };
		if (m->started == FRESH && m->ram[RUNMOD] & 0x80) {
			// A disk that starts by itself has done so, and now its program asks for something
			m->started = DONE, m->again = 1;
			return;
		}
		// Else its first program is BASIC's, or a C64's, or one that's started where it loads
		uint8_t its[17] = { 0 };
		unsigned size = 0;
		unsigned const from = c128Starter(o->drive.disk, its, &size);
		if (from == 0x0801) {
			c64Type(o, "GO64\rY\r");
		} else if (m->started == FRESH || m->started == TYPING) {
			// (In parts, as ten characters are all that wait)
			char text[28];
			its[size ? size : 1] = 0;
			its[0] = size ? its[0] : '*';
			int const all = snprintf(text, sizeof(text), "%s\"%s\"\r", !from || from == 0x1C01 || from == 0x4001 ? "RUN" : "BOOT", (const char*) its);
			m->typed = m->started == TYPING && m->typed < all ? m->typed : 0;
			c64Type(o, text + m->typed);
			m->typed += PART;
			m->started = m->typed < all ? TYPING : DONE;
			m->again = m->started == DONE;
		}
		return;
	}
#endif
	uint8_t name[16];
	char line[36] = "NEW\rLOAD\"";  // (NEW, as LOAD left BASIC too little memory if the first went high up)
	enum { NAME = 9 };
	unsigned length = 0;
	bool away = false;
	unsigned const at = m->started == LOADED ? c64StartsAt(o->drive.disk) : 0;
	if (at) {
		char start[12];
		snprintf(start, sizeof(start), "SYS%u\r", at);
		c64Type(o, start);
		m->started = DONE, m->again = 1;
		return;
	}
	if (m->started == DONE) {
		if (m->again || memcmp(m->loadedTo, m->ram + LOAD_END, 2)) {
			return;
		}
		m->again = 1;
		length = c64Starter(o->drive.disk, name, true, &away);
		if (!length) {
			return;
		}
	} else if (m->started == TYPING || (m->started == LOADED && !basicProgram(o))) {
		length = c64Starter(o->drive.disk, name, m->again, &away);
	}
	if (m->started == FRESH && c64NamesDrive(o->drive.disk)) {
		// (More than ten characters, so in two parts)
		c64Type(o, m->typed ? "1\r" : "L\xCF\"0:*\",8,");
		m->started = m->typed ? LOADED : FRESH;
		m->typed = !m->typed;
	} else if (m->started == FRESH) {
		c64Type(o, c64Moves(o->drive.disk) ? "L\xCF\"*\",8\r" : "L\xCF\"*\",8,1\r");  // (LOAD is short for itself, as it can be typed)
		m->started = LOADED;
	} else if (length) {
		memcpy(line + NAME, name, length);
		strcpy(line + NAME + length, away ? "\",8\r" : "\",8,1\r");
		unsigned const all = (unsigned) strlen(line);
		m->typed = m->started == TYPING ? m->typed : 0;
		c64Type(o, line + (m->typed < all ? m->typed : all));
		m->typed += PART;
		m->started = m->typed < all ? TYPING : FOUND;
	} else {
		c64Type(o, "RUN\r");
		m->started = DONE;
		memcpy(m->loadedTo, m->ram + LOAD_END, 2);
	}
}

static void autostart(struct C64* o) {
	enum { DONE = 2, DRIVE_STARTS = 1200000 };
	bool const disk = o->drive.rom && o->drive.disk && !o->program && !o->tape;
	if (disk && o->m.clock < DRIVE_STARTS) {
		return;  // (the drive tests itself for a second, and doesn't listen before that; Commodore's KERNAL takes two)
	}
	if ((o->m.started == DONE && (!disk || o->m.again)) || !(o->tape || o->program || disk) || !c64Ready(o)) {
		return;
	}
	if (disk) {
		startDisk(o);
		return;
	}
#if C64_IS_128
	if (!is64(o) && o->program && o->programSize > 2 && (o->program[0] | o->program[1] << 8) == 0x0801) {
		c64Type(o, "GO64\rY\r");  // (it's for a C64: it goes in when that is ready)
		return;
	}
#endif
	o->m.started = DONE;
	if (!o->program) {
		c64Type(o, "LOAD\rRUN\r");  // (what Shift and RUN/STOP type)
	} else if (program(o)) {
		c64Type(o, "RUN\r");
	}
}

void c64Step(struct C64* o) { step(o); }

void c64Frame(struct C64* o) {
	struct C64Machine* const m = &o->m;
	o->samples = 0;
	// (Never more than two frames' worth, whatever a save state holds)
	uint64_t const latest = m->clock + 2 * 312 * 65;
	while (!m->vic.frame && m->clock < latest) {
		step(o);
	}
	m->vic.frame = 0;
	m->frame++;
#if C64_IS_128
	vdcSync(o);
#endif
	judgeLooks(m);
	sidSync(o);
	if (o->drive.rom) {
		serialLines(o, false);
	}
	if (o->tape && !m->play && !m->tapeOver) {
		pressPlay(o);
	}
	if (o->autostart) {
		autostart(o);
	}
}

void c64Key(struct C64* o, enum C64Key key, bool held) {
	struct C64Machine* const m = &o->m;
	if (key == C64_KEY_RESTORE) {
		m->restore = held;
		setNmi(m, NMI_RESTORE, held);
	} else if (key == C64_KEY_FREEZE) {
		if (held && !m->freeze && cartPress(&o->cart, &m->cart)) {
			setNmi(m, NMI_CART, true);
			map(o);
		}
		m->freeze = held;
	} else if (key < C64_KEYS) {
		uint8_t const bit = (uint8_t) (1 << (key & 7));
		m->keys[key >> 3] = (uint8_t) (held ? m->keys[key >> 3] | bit : m->keys[key >> 3] & ~bit);
		keysChanged(o);
	}
}

void c64Pads(struct C64* o, uint8_t first, uint8_t second) {
	o->m.pads[0] = first & 31;
	o->m.pads[1] = second & 31;
	keysChanged(o);
}

bool c64UsesPaddles(const struct C64* o) { return o->m.paddles; }

void c64Pots(struct C64* o, unsigned port, uint8_t x, uint8_t y) {
	o->m.pots[port & 1][0] = x;
	o->m.pots[port & 1][1] = y;
}

void c64Tape(struct C64* o, const struct ArqTape* tape) {
	struct C64Machine* const m = &o->m;
	o->tape = NULL;
	tapePlan(o);
	o->tape = tape;
	arqTapeSeek(&m->tape, 0);
	m->tapeLevel = 1;
	m->tapeLeft = m->tapePart = 0;
	m->tapeOver = 0;
	tapePlan(o);
	findDue(o);
}

void c64Disk(struct C64* o, struct ArqDisk* disk) {
	driveDisk(&o->drive, disk);
}

void c64Play(struct C64* o, bool down) {
	o->m.play = down;
	tapePlan(o);
	findDue(o);
	map(o);
}

void c64Loaded(struct C64* o) {
	struct C64Machine* const m = &o->m;
	c6510Loaded(&m->cpu);
#if C64_IS_128
	mmuLoaded(&m->mmu);
	vdcLoaded(&m->vdc);
	m->edgeCount = m->edgeCount <= sizeof(m->edges) ? m->edgeCount : 0;
	m->vdcAt = m->vdcAt > m->clock || m->clock - m->vdcAt > 0x10000 ? m->clock : m->vdcAt;
	zBoard = o;
	z80Loaded();
	m->zPart &= 1, m->speed &= 3, m->half %= 3, m->moreLines &= 7, m->waits = m->waits != 0, m->caps = m->caps != 0, m->wide = m->wide != 0;
#endif
	vicLoaded(&m->vic, videos[o->video].vic);
	sidLoaded(&m->sid);
	cartLoaded(&o->cart, &m->cart);
	// Times a crafted state has wrong: no chip is ever behind by more than a frame or two
	if (m->clock > UINT64_MAX / 2) {
		m->clock = 0;
	}
	// With no drive its time stands still and is left as it was, so that the same state is saved again
	if (o->drive.rom && (m->driveAt > m->clock || m->clock - m->driveAt > 0x10000)) {
		m->driveAt = m->clock;
	}
	if (o->drive.rom) {
		driveLoaded(&o->drive);
	}
	uint64_t* const past[] = { &m->ciaAt[0], &m->ciaAt[1], &m->sidAt };
	for (unsigned n = 0; n < 3; n++) {
		uint64_t const most = n < 2 ? C64_NEVER : 0x10000;
		if (*past[n] > m->clock || m->clock - *past[n] > most) {
			*past[n] = m->clock;
		}
	}
	for (unsigned n = 0; n < 2; n++) {
		m->cia[n].kind = o->laterCias ? CIA_6526A : CIA_6526;
		if (m->ciaDue[n] > m->clock + C64_NEVER) {
			m->ciaDue[n] = m->clock;
		}
	}
	if (m->todDue + 1000000 < m->clock || m->todDue > m->clock + 1000000) {
		m->todDue = m->clock;
	}
	m->todPart %= videos[o->video].mains;
	m->play = m->play != 0, m->restore = m->restore != 0, m->freeze = m->freeze != 0, m->potPorts &= 3, m->turned = m->turned != 0, m->potLooked = m->potLooked > 4 ? 4 : m->potLooked, m->paddles = m->paddles != 0, m->firstStick = m->firstStick != 0;
	m->tapeOver = m->tapeOver != 0, m->tapeLevel = m->tapeLevel != 0;
	if (o->tape) {
		arqTapeLoaded(o->tape, &m->tape);
		m->tapePart %= o->tape->hz;
	}
	if (!o->tape || !m->play || motorRuns(m) || m->tapeStops > m->clock + COASTS) {
		m->tapeStops = UINT64_MAX;
	}
	m->tapeMoves = m->tapeStops != UINT64_MAX || tapeMoves(o);
	if (!m->tapeMoves) {
		m->tapeDue = UINT64_MAX;
	} else if (m->tapeDue + 1000 < m->clock) {
		m->tapeDue = m->clock;
	}
	for (unsigned n = 0; n < sizeof(m->color); n++) {
		m->color[n] &= 15;
	}
	o->samples = 0;
	findDue(o);
	map(o);
}
