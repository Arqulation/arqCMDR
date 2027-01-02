/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vic20.h"
#include "basic.h"
#include "crc32.h"
#include "start.h"

#include <stdio.h>
#include <string.h>

static const struct {
	enum VicModel vic;
	uint32_t hz;
} videos[] = {
	[VIC20_PAL] = { VIC_6561, 1108404 },
	[VIC20_NTSC] = { VIC_6560, 1022727 },
};

// The first 6522's port A, and the second's port B
enum { A_CLOCK = 1, A_DATA = 2, A_UP = 4, A_DOWN = 8, A_LEFT = 0x10, A_FIRE = 0x20, A_SENSE = 0x40, A_ATN = 0x80, B_RIGHT = 0x80 };
enum { IRQ_VIA = 2 };
enum { NMI_VIA = 1 };
enum { LAST_BLOCK = 0xA000 };

double vic20Hz(const struct Vic20* o) { return videos[o->video].hz; }
double vic20FrameHz(const struct Vic20* o) { return vic20Hz(o) / (vicLines(videos[o->video].vic) * vicCycles(videos[o->video].vic)); }
double vic20SoundHz(const struct Vic20* o) { return vic20Hz(o) / VIC_SAMPLE_CYCLES; }

// --- The keyboard, between the second 6522's ports: either can be the one that picks

static void keyLines(const struct Vic20Machine* m, uint8_t a, uint8_t b, uint8_t* outA, uint8_t* outB) {
	unsigned lowA = (uint8_t) ~a, lowB = (uint8_t) ~b | (m->pad & C64_RIGHT ? B_RIGHT : 0);
	for (unsigned was = ~0u; was != (lowA << 8 | lowB);) {
		was = lowA << 8 | lowB;
		for (unsigned n = 0; n < 8; n++) {
			if (m->keys[n] && (lowB >> n & 1 || lowA & m->keys[n])) {
				lowB |= 1u << n;
				lowA |= m->keys[n];
			}
		}
	}
	*outA = (uint8_t) ~lowA, *outB = (uint8_t) ~lowB;
}

static uint8_t keysA(struct Vic20* o);
static uint8_t keysB(struct Vic20* o);

static uint8_t joystick(const struct Vic20* o) {
	const struct Vic20Machine* const m = &o->m;
	unsigned low = (m->serialLow & SERIAL_CLOCK ? A_CLOCK : 0) | (m->serialLow & SERIAL_DATA ? A_DATA : 0) | (m->deck.play ? A_SENSE : 0);
	low |= (m->pad & C64_UP ? A_UP : 0) | (m->pad & C64_DOWN ? A_DOWN : 0) | (m->pad & C64_LEFT ? A_LEFT : 0) | (m->pad & C64_FIRE ? A_FIRE : 0);
	return (uint8_t) ~low;
}

#define M6522_NAME(x) viaJoy##x
#define M6522_BUS struct Vic20
#define M6522_PORT_A_IN(o) joystick(o)
#include "m6522.inc"
#undef M6522_NAME
#undef M6522_BUS
#undef M6522_PORT_A_IN
#undef M6522_PORT_B_IN
#undef M6522_PORT_A_OUT
#undef M6522_PORT_B_OUT
#undef M6522_CA2_OUT
#undef M6522_CB1_OUT
#undef M6522_CB2_OUT
#define M6522_NAME(x) viaKeys##x
#define M6522_BUS struct Vic20
#define M6522_PORT_A_IN(o) keysA(o)
#define M6522_PORT_B_IN(o) keysB(o)
#include "m6522.inc"

static uint8_t keysA(struct Vic20* o) {
	uint8_t a, b;
	keyLines(&o->m, viaKeysOutA(&o->m.via[1]), viaKeysOutB(&o->m.via[1]), &a, &b);
	return a;
}

static uint8_t keysB(struct Vic20* o) {
	uint8_t a, b;
	keyLines(&o->m, viaKeysOutA(&o->m.via[1]), viaKeysOutB(&o->m.via[1]), &a, &b);
	return b;
}

// --- The 6522s' time, and what's behind their pins

static void setNmi(struct Vic20Machine* m, bool via) {
	uint8_t const was = m->nmiLine;
	m->nmiLine = via ? NMI_VIA : 0;
	if (!was && m->nmiLine) {
		m->cpu.nmi = true;
	}
}

static void viaPlan(struct Vic20* o) {
	struct Vic20Machine* const m = &o->m;
	int const a = viaJoyNextEvent(&m->via[0]), b = viaKeysNextEvent(&m->via[1]);
	m->viaDue = m->viaAt + (uint64_t) (a < b ? a : b);
	m->cpu.irq = viaKeysIrq(&m->via[1]) ? IRQ_VIA : 0;
	setNmi(m, viaJoyIrq(&m->via[0]));
	uint64_t const deck = deckDue(&m->deck);
	o->due = m->viaDue < deck ? m->viaDue : deck;
}

static void viaSync(struct Vic20* o) {
	struct Vic20Machine* const m = &o->m;
	int const n = (int) (m->clock - m->viaAt);
	m->viaAt = m->clock;
	if (n > 0) {
		viaJoyRun(o, &m->via[0], n);
		viaKeysRun(o, &m->via[1], n);
	}
}

static __attribute__((noinline)) void happen(struct Vic20* o) {
	struct Vic20Machine* const m = &o->m;
	viaSync(o);
	while (m->clock >= deckDue(&m->deck)) {
		if (deckRun(&o->deck, &m->deck, m->clock)) {
			viaKeysInCa1(o, &m->via[1], m->deck.level);
		}
	}
	viaPlan(o);
}

// The serial bus: the computer pulls attention low with a 1 in the first 6522's port A, and the clock and the data with its second's control
// lines. The drive is run only as far as the computer has come each time that one looks at the lines or changes them.
static void serialLines(struct Vic20* o, bool looks) {
	struct Vic20Machine* const m = &o->m;
	uint8_t const atn = viaJoyOutA(&m->via[0]) & m->via[0].ddra & A_ATN ? SERIAL_ATN : 0;
	uint8_t low = (uint8_t) (atn | (viaKeysOutCa2(&m->via[1]) ? SERIAL_CLOCK : 0) | (viaKeysOutCb2(&m->via[1]) ? SERIAL_DATA : 0));
	if (o->drive.rom) {
		driveRun(&o->drive, m->clock - m->driveAt, looks);
		m->driveAt = m->clock;
		driveLines(&o->drive, low);
		low |= drivePulls(&o->drive);
	}
	m->serialLow = low;
}

// --- Memory

static void map(struct Vic20* o) {
	struct Vic20Machine* const m = &o->m;
	static const struct { uint8_t first, last, needs; } parts[] = {
		{ 0, 1, 0 }, { 1, 4, VIC20_3K }, { 4, 8, 0 }, { 8, 16, VIC20_BLOCK1 }, { 16, 24, VIC20_BLOCK2 }, { 24, 32, VIC20_BLOCK3 },
	};
	memset(o->reads, 0, sizeof(o->reads));
	memset(o->writes, 0, sizeof(o->writes));
	for (unsigned p = 0; p < sizeof(parts) / sizeof(parts[0]); p++) {
		for (unsigned n = parts[p].first; n < parts[p].last && (m->expansion & parts[p].needs) == parts[p].needs; n++) {
			o->reads[n] = o->writes[n] = m->ram + 0x400 * n;
		}
	}
	for (unsigned n = 0; n < 8; n++) {
		if (m->expansion & VIC20_BLOCK5) {
			o->reads[40 + n] = o->writes[40 + n] = m->high + 0x400 * n;
		}
		o->reads[48 + n] = o->roms.basic ? o->roms.basic + 0x400 * n : NULL;
		o->reads[56 + n] = o->roms.kernal ? o->roms.kernal + 0x400 * n : NULL;
	}
	for (unsigned n = 0; n < 4; n++) {
		o->reads[32 + n] = o->roms.chars ? o->roms.chars + 0x400 * n : NULL;
	}
	for (unsigned n = 0; n < 64; n++) {
		if (o->cart[n] && !m->cartOut) {
			o->reads[n] = o->cart[n], o->writes[n] = NULL;
			if (o->cartRam && n >= 40 && n < 48) {
				o->reads[n] = o->writes[n] = m->high + 0x400 * (n - 40);
			}
		}
	}
	// The VIC has the characters first and the computer's own RAM in its second half, as its A13 is the CPU's A15 turned over. What's on the
	// expansion port is out of its reach
	for (unsigned n = 0; n < 16; n++) {
		o->vicReads[n] = n < 4 ? o->reads[32 + n] : n == 8 || n >= 12 ? m->ram + 0x400 * (n - 8) : NULL;
	}
}

bool vic20Cart(struct Vic20* o, unsigned at, const uint8_t* rom, size_t size) {
	enum { KB = 0x400, BLOCK = 0x2000 };
	if (at % KB || !size || size % KB || at < BLOCK || at + size > 0xC000 || (at < 0xA000 && at + size > 0x8000)) {
		return false;
	}
	for (size_t n = 0; n < size / KB; n++) {
		o->cart[at / KB + n] = rom + n * KB;
	}
	// Three dumps take the screen's editor or the keyboard's 6522 as set up, which the KERNAL does only without a cartridge: they're for a
	// VIC-20 that has shown READY, with no reset after it
	uint32_t const crc = arqCrc32(rom, size);
	o->cartLate |= crc == 0xC238527C || crc == 0x24D08856 || crc == 0x24C56B66;
	// One dump is a program for RAM there: it keeps a counter in itself
	o->cartRam |= crc == 0xEEBD9D68;
	// One says SYS 32692 in its name, a byte ahead of where its code starts
	o->start = crc == 0x16954B5E ? 32693 : o->start;
	// One copies itself to 1200 to 2CFF and loads programs for a PET behind that, so there's RAM for both
	o->expansion |= crc == 0x47014455 ? VIC20_24K : 0;
	// (One that's in a block's second half answers only there)
	if (size < BLOCK && at % BLOCK == 0) {
		unsigned const block = at / BLOCK * (BLOCK / KB);
		for (unsigned n = 0; n < BLOCK / KB; n++) {
			if (!o->cart[block + n]) {
				o->cart[block + n] = rom + n * KB % size;
			}
		}
	}
	return true;
}

// --- The VIC

static inline uint8_t vicSees(struct Vic20* o, unsigned a) {
	const uint8_t* const kb = o->vicReads[a >> 10 & 15];
	// (Where there's nothing it gets what the CPU left on the bus)
	return kb ? kb[a & 0x3FF] : o->m.bus;
}

static void sounds(struct Vic20* o, int16_t v) {
	if (o->samples < C64_SOUND_MOST) {
		o->sound[o->samples++] = v;
	}
}

#define VIC_NAME(x) chip##x
#define VIC_BUS struct Vic20
#define VIC_RD(o, a) vicSees(o, a)
#define VIC_COLOR(o, a) ((o)->m.color[a])
#define VIC_ROW(o, row) ((o)->draw ? (o)->picture[row] : NULL)
#define VIC_SOUND(o, v) sounds(o, v)
#include "vic.inc"

// --- The CPU's accesses

// From 9000 to 93FF the VIC answers in the first page, and each 6522 wherever its address line is high, both where both are
static __attribute__((noinline)) uint8_t readIo(struct Vic20* o, unsigned a) {
	struct Vic20Machine* const m = &o->m;
	if (a >> 10 == 0x9400 >> 10) {
		return (uint8_t) (m->color[a & 0x3FF] | (m->vic.bus & 0xF0));
	}
	if (a >= 0x9800) {
		return m->vic.bus;
	}
	uint8_t v = 0xFF;
	bool anyone = false;
	if (!(a & 0x300) && !(a & 0xF0)) {
		v = chipRead(&m->vic, a), anyone = true;
		m->potLooked = (a & 14) == 8 ? 4 : m->potLooked;
	}
	if (a & 0x30) {
		viaSync(o);
		if (o->drive.rom && a & 0x10 && ((a & 15) == 1 || (a & 15) == 15)) {
			serialLines(o, true);
		}
		if (a & 0x10) {
			v &= viaJoyRead(o, &m->via[0], a & 15);
		}
		if (a & 0x20) {
			v &= viaKeysRead(o, &m->via[1], a & 15);
		}
		anyone = true;
		viaPlan(o);
	}
	return anyone ? v : m->vic.bus;
}

static __attribute__((noinline)) void writeIo(struct Vic20* o, unsigned a, uint8_t v) {
	struct Vic20Machine* const m = &o->m;
	if (a >> 10 == 0x9400 >> 10) {
		m->color[a & 0x3FF] = v & 15;
		return;
	}
	if (a >= 0x9800) {
		return;
	}
	o->told = a == 0x910F ? v : o->told;
	if (!(a & 0x300) && !(a & 0xF0)) {
		chipWrite(&m->vic, a, v);
	}
	if (a & 0x30) {
		viaSync(o);
		if (a & 0x10) {
			viaJoyWrite(o, &m->via[0], a & 15, v);
		}
		if (a & 0x20) {
			viaKeysWrite(o, &m->via[1], a & 15, v);
		}
		serialLines(o, false);
		bool const motor = !viaJoyOutCa2(&m->via[0]);
		if (motor != (m->deck.motor != 0)) {
			deckMotor(&o->deck, &m->deck, m->clock, motor);
		}
		viaPlan(o);
	}
}

static inline void tick(struct Vic20* o) {
	o->m.clock++;
	chipCycle(o, &o->m.vic);
	if (__builtin_expect(o->m.clock >= o->due, 0)) {
		happen(o);
	}
}

static inline uint8_t cpuRead(struct Vic20* o, unsigned a) {
	tick(o);
	const uint8_t* const kb = o->reads[a >> 10];
	uint8_t const v = __builtin_expect(kb != NULL, 1) ? kb[a & 0x3FF] : a >> 12 == 9 ? readIo(o, a) : o->m.vic.bus;
	return o->m.bus = v;
}

static inline void cpuWrite(struct Vic20* o, unsigned a, uint8_t v) {
	tick(o);
	o->m.bus = v;
	uint8_t* const kb = o->writes[a >> 10];
	if (__builtin_expect(kb != NULL, 1)) {
		kb[a & 0x3FF] = v;
	} else if (a >> 12 == 9) {
		writeIo(o, a, v);
	}
}

#define M6502_NAME(x) c6502##x
#define M6502_BUS struct Vic20
#define M6502_RD(o, a) cpuRead(o, a)
#define M6502_WR(o, a, v) cpuWrite(o, a, v)
#define M6502_CMOS 0
#define M6502_NMI_HELD 1
#include "m6502.inc"

// --- The machine

void vic20Init(struct Vic20* o) {
	memset(o, 0, sizeof(*o));
	o->told = -1;
	o->draw = o->autostart = true;
}

bool vic20Runs(const struct Vic20* o) { return o->roms.basic && o->roms.kernal && o->roms.chars; }

static void restart(struct Vic20* o) {
	struct Vic20Machine* const m = &o->m;
	viaJoyReset(o, &m->via[0]);
	viaKeysReset(o, &m->via[1]);
	m->viaAt = m->driveAt = m->clock;
	m->nmiLine = 0;
	driveReset(&o->drive);
	serialLines(o, false);
	deckMotor(&o->deck, &m->deck, m->clock, false);
	map(o);
	viaPlan(o);
	c6502Reset(o, &m->cpu);
}

void vic20Power(struct Vic20* o) {
	struct Vic20Machine* const m = &o->m;
	memset(m, 0, sizeof(*m));
	m->expansion = o->expansion;
	m->cartOut = o->cartLate;
	for (unsigned n = 40; n < 48 && o->cartRam; n++) {
		if (o->cart[n]) {
			memcpy(m->high + 0x400 * (n - 40), o->cart[n], 0x400);
		}
	}
	// The RAM comes up with more ones than zeros where programs look, going by what real ones were found with
	for (unsigned a = 0; a < sizeof(m->ram); a++) {
		m->ram[a] = (a >> 1 ^ a >> 2) & 1 ? 0xFF : 0;
	}
	enum { SCREEN_PAGE = 0x288, TABLE = 0x1046 };
	m->ram[SCREEN_PAGE] = m->ram[TABLE] = 0xFF;  // (two cartridges want these, by testprogs' VIC20/raminitpattern)
	chipPower(&m->vic, videos[o->video].vic);
	// (The chip has no reset, so a game that's reset into has the picture as the KERNAL left it, and a few cartridges that never
	// set its size need that. These are the KERNAL's own 16 values)
	enum { VIC_VALUES = 0xDE4 };
	for (unsigned n = 0; n < 16 && o->roms.kernal; n++) {
		chipWrite(&m->vic, 0x9000 + n, o->roms.kernal[VIC_VALUES + n]);
	}
	viaJoyPower(&m->via[0]);
	viaKeysPower(&m->via[1]);
	m->pots[0] = m->pots[1] = 0xFF;
	o->deck.hz = videos[o->video].hz;
	deckPower(&m->deck);
	o->samples = 0;
	drivePower(&o->drive, vic20Hz(o));
	restart(o);
}

void vic20Reset(struct Vic20* o) {
	o->m.cartOut = o->cartLate;
	restart(o);
}

// The KERNAL's variables, as on the C64
enum { KEYS_WAITING = 0xC6, CURSOR_OFF = 0xCC, KEYS_AT = 0x277 };

bool vic20Ready(const struct Vic20* o) {
	enum { WAIT = 0xE5E5, WAIT_END = 0xE5F0 };
	const struct Vic20Machine* const m = &o->m;
	return !m->ram[CURSOR_OFF] && !m->ram[KEYS_WAITING] && m->cpu.pc >= WAIT && m->cpu.pc < WAIT_END;
}

void vic20Type(struct Vic20* o, const char* text) {
	unsigned n = 0;
	for (; text[n] && n < 10; n++) {
		o->m.ram[KEYS_AT + n] = (uint8_t) text[n];
	}
	o->m.ram[KEYS_WAITING] = (uint8_t) n;
}

unsigned vic20Wants(unsigned at) {
	enum { WITH_3K = 0x0401, C64_BASIC = 0x0801, ALONE = 0x1001 };
	// (One from a C64's BASIC is moved to where this one's is)
	return at == ALONE || at == C64_BASIC ? 0 : at < 0x1000 && at >= WITH_3K ? VIC20_3K : at >= 0xA000 ? VIC20_BLOCK5 : at > ALONE ? VIC20_24K : 0;
}

// Puts the program (its address first) in memory as LOAD would
static bool program(struct Vic20* o) {
	size_t const size = o->programSize;
	if (size < 3) {
		return false;
	}
	unsigned const at = o->program[0] | o->program[1] << 8, end = (unsigned) (at + size - 2);
	if (end > 0x10000) {
		return false;
	}
	for (unsigned a = at; a < end; a++) {
		uint8_t* const kb = o->writes[a >> 10];
		if (kb) {
			kb[a & 0x3FF] = o->program[2 + a - at];
		}
	}
	enum { STARTS = 0x2B, LAST = 0x8000 };  // where BASIC keeps where its program is
	if (!o->start && at == (o->m.ram[STARTS] | (unsigned) o->m.ram[STARTS + 1] << 8) && end <= LAST) {
		basicLinks(o->m.ram, at, end);
	}
	static const uint8_t ends[] = { 0x2D, 0x2F, 0x31, 0xAE };
	for (unsigned n = 0; n < sizeof(ends); n++) {
		o->m.ram[ends[n]] = (uint8_t) end;
		o->m.ram[ends[n] + 1] = (uint8_t) (end >> 8);
	}
	return true;
}

static void autostart(struct Vic20* o) {
	enum { FRESH, LOADED, DONE, DRIVE_STARTS = 1400000 };
	struct Vic20Machine* const m = &o->m;
	bool const disk = o->drive.rom && o->drive.disk && !o->program && !o->deck.tape && !o->start;
	if (disk && m->clock < DRIVE_STARTS) {
		return;  // (the drive tests itself for a second, and doesn't listen before that)
	}
	if (m->started == DONE || !(o->start || o->program || o->deck.tape || disk) || !vic20Ready(o)) {
		return;
	}
	if (o->start) {
		char line[16];
		snprintf(line, sizeof(line), "SYS%u\r", o->start);
		vic20Type(o, line);
		m->started = DONE;
	} else if (o->program) {
		if (program(o)) {
			vic20Type(o, "RUN\r");
		}
		m->started = DONE;
	} else if (disk) {
		// (BASIC's own goes to where BASIC is with the memory there is, and another where it was saved from)
		unsigned const at = m->started == FRESH ? diskLoadsAt(o->drive.disk) : 0;
		bool const basic = at == 0x0401 || at == 0x0801 || at == 0x1001 || at == 0x1201;
		vic20Type(o, m->started != FRESH ? "RUN\r" : basic ? "L\xCF\"*\",8\r" : "L\xCF\"*\",8,1\r");
		m->started++;
	} else {
		vic20Type(o, "LOAD\rRUN\r");
		m->started = DONE;
	}
}

// PLAY goes down a second after LOAD, once the computer has asked for it
static void pressPlay(struct Vic20* o) {
	struct Vic20Machine* const m = &o->m;
	if (vic20Ready(o)) {
		m->asks = 1;
	} else if (m->asks && ++m->asks == 50) {
		vic20Play(o, true);
	}
}

// A game for paddles reads them every few frames, but may leave them alone for seconds at a time, between two balls: it's taken for one for
// some 20 seconds more
static void judgePaddles(struct Vic20Machine* m) {
	enum { SURE = 100, MOST = 120 };
	if (m->potLooked) {
		m->potLooks = (uint8_t) (m->potLooks < MOST ? m->potLooks + 1 : MOST);
		m->potLooked--;
	} else if (m->potLooks && (!m->paddles || !(m->frame & 7))) {
		m->potLooks--;
	}
	m->potRests = (uint8_t) (m->potLooked ? 0 : m->potRests < 255 ? m->potRests + 1 : 255);
	m->paddles = m->potLooks >= SURE || (m->potLooks && m->paddles);
}

void vic20Frame(struct Vic20* o) {
	struct Vic20Machine* const m = &o->m;
	o->samples = 0;
	uint64_t const latest = m->clock + 2 * 312 * 71;
	while (!m->vic.frame && m->clock < latest) {
#ifdef VIC20_TRACE
		VIC20_TRACE(o);
#endif
		c6502Step(o, &m->cpu);
	}
	m->vic.frame = 0;
	m->frame++;
	judgePaddles(m);
	m->vic.potX = m->pots[0], m->vic.potY = m->pots[1];
	if (o->drive.rom) {
		viaSync(o);
		serialLines(o, false);
		viaPlan(o);
	}
	if (o->deck.tape && !m->deck.play && !m->deck.over) {
		pressPlay(o);
	}
	if (m->cartOut) {
		if (o->cart[40] && vic20Ready(o)) {
			m->cartOut = 0;
			map(o);
			// (As the KERNAL does it when it finds one)
			m->cpu.s = 0xFF, m->cpu.p = (m->cpu.p | 4) & ~8;
			m->cpu.pc = (uint16_t) (o->cart[40][0] | o->cart[40][1] << 8);
		}
	} else if (o->autostart) {
		autostart(o);
	}
}

void vic20Key(struct Vic20* o, enum C64Key key, bool held) {
	struct Vic20Machine* const m = &o->m;
	// Port B's line times 8 and port A's for each of the C64's, in its order
	static const uint8_t at[C64_KEYS] = {
		007, 017, 027, 077, 047, 057, 067, 037,  001, 011, 021, 071, 041, 051, 061, 031,
		002, 012, 022, 072, 042, 052, 062, 032,  003, 013, 023, 073, 043, 053, 063, 033,
		004, 014, 024, 074, 044, 054, 064, 034,  005, 015, 025, 075, 045, 055, 065, 035,
		006, 016, 026, 076, 046, 056, 066, 036,  000, 010, 020, 070, 040, 050, 060, 030,
	};
	if (key == C64_KEY_RESTORE) {
		m->restore = held;
		viaSync(o);
		viaJoyInCa1(o, &m->via[0], !held);
		viaPlan(o);
	} else if (key < C64_KEYS) {
		uint8_t const bit = (uint8_t) (1 << (at[key] & 7));
		uint8_t* const line = &m->keys[at[key] >> 3];
		*line = (uint8_t) (held ? *line | bit : *line & ~bit);
	}
}

void vic20Pad(struct Vic20* o, uint8_t pad) {
	if (pad & C64_FIRE && !(o->m.pad & C64_FIRE)) {
		chipPen(&o->m.vic);  // (the button is on the light pen's line)
	}
	o->m.pad = pad & 31;
}

// (One that asks for a joystick or a paddle first leaves the paddles alone once a joystick is chosen, and the stick has to be one at once)
bool vic20UsesPaddles(const struct Vic20* o) { return o->m.paddles && o->m.potRests < 50; }

void vic20Pots(struct Vic20* o, uint8_t x, uint8_t y) { o->m.pots[0] = x, o->m.pots[1] = y; }

void vic20Tape(struct Vic20* o, const struct ArqTape* tape) {
	deckTape(&o->deck, &o->m.deck, o->m.clock, tape);
	viaPlan(o);
}

void vic20Play(struct Vic20* o, bool down) {
	deckPlay(&o->deck, &o->m.deck, o->m.clock, down);
	viaPlan(o);
}

void vic20Disk(struct Vic20* o, struct ArqDisk* disk) { driveDisk(&o->drive, disk); }

void vic20Loaded(struct Vic20* o) {
	struct Vic20Machine* const m = &o->m;
	c6502Loaded(&m->cpu);
	chipLoaded(&m->vic, videos[o->video].vic);
	viaJoyLoaded(&m->via[0]);
	viaKeysLoaded(&m->via[1]);
	if (m->clock > UINT64_MAX / 2) {
		m->clock = 0;
	}
	if (m->viaAt > m->clock || m->clock - m->viaAt > 0x20000) {
		m->viaAt = m->clock;
	}
	if (o->drive.rom && (m->driveAt > m->clock || m->clock - m->driveAt > 0x10000)) {
		m->driveAt = m->clock;
	}
	if (o->drive.rom) {
		driveLoaded(&o->drive);
	}
	deckLoaded(&o->deck, &m->deck, m->clock);
	m->expansion &= VIC20_ALL;
	m->nmiLine = m->nmiLine != 0, m->restore = m->restore != 0, m->pad &= 31;
	m->cartOut = m->cartOut != 0, m->turned = m->turned != 0, m->paddles = m->paddles != 0, m->potLooked = m->potLooked > 4 ? 4 : m->potLooked;
	for (unsigned n = 0; n < sizeof(m->color); n++) {
		m->color[n] &= 15;
	}
	o->samples = 0;
	map(o);
	viaPlan(o);
}
