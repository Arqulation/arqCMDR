/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "plus4.h"
#include "basic.h"
#include "../c128/rom.h"
#include "start.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

// The 7501's port: the serial bus's outputs pull its lines low with a 1
enum { PORT_DATA_OUT = 1, PORT_CLOCK_OUT = 2, PORT_ATN_OUT = 4, PORT_MOTOR_OFF = 8, PORT_TAPE = 0x10, PORT_CLOCK = 0x40, PORT_DATA = 0x80 };
enum { USER_SENSE = 4 };
enum { LOW_KB = 32, HIGH_KB = 48, ROM_KB = 16 };
// The KERNAL's page that stays whichever ROM is in, and the chips'
enum { KEPT = 0xFC00, IO = 0xFD00, TED_AT = 0xFF00, IO_ENDS = 0xFF40 };

double plus4Hz(const struct Plus4* o) { return o->ntsc ? 14318180 / 8.0 : 17734475 / 10.0; }
double plus4FrameHz(const struct Plus4* o) { return plus4Hz(o) / (tedLines(o->ntsc) * (TED_LINE_DOTS / 4)); }
double plus4SoundHz(const struct Plus4* o) { return plus4Hz(o) / (2 * TED_SAMPLE_CYCLES); }

// --- Memory

static void map(struct Plus4* o) {
	struct Plus4Machine* const m = &o->m;
	o->mask = o->small ? 0x3FFF : 0xFFFF;
	for (unsigned n = 0; n < 64; n++) {
		o->reads[n] = m->ram + (n * 0x400 & o->mask);
	}
	if (m->ted.rom) {
		unsigned const low = m->banks & 3, high = m->banks >> 2 & 3;
		const uint8_t* const roms[2] = { low < 3 ? o->roms.low[low] : NULL, high < 3 ? o->roms.high[high] : NULL };
		for (unsigned n = 0; n < 2 * ROM_KB; n++) {
			const uint8_t* const r = roms[n / ROM_KB];
			o->reads[LOW_KB + n] = r ? r + n % ROM_KB * 0x400 : NULL;
		}
	}
}

// --- The TED

static inline uint8_t tedSees(struct Plus4* o, unsigned a, bool rom) {
	struct Plus4Machine* const m = &o->m;
	if (!rom) {
		return m->bus = m->ram[a & o->mask];
	}
	if (a < 0x8000) {
		return m->bus;  // (no ROM answers there, and the RAM isn't asked)
	}
	unsigned const high = a >= 0xC000, bank = high ? m->banks >> 2 & 3 : m->banks & 3;
	const uint8_t* const r = bank < 3 ? high ? o->roms.high[bank] : o->roms.low[bank] : NULL;
	return r ? m->bus = r[a & (PLUS4_ROM_SIZE - 1)] : m->bus;
}

// The keyboard's and the joysticks' lines are looked at when the latch is written. The joysticks are on the data bus's lines 1 and 2
static uint8_t keyLines(struct Plus4* o, uint8_t v) {
	struct Plus4Machine* const m = &o->m;
	unsigned low = 0;
	for (unsigned n = 0; n < 8; n++) {
		low |= m->row >> n & 1 ? m->keys[n] : 0;
	}
	enum { FIRST = 4, SECOND = 2, FIRE_FIRST = 0x40, FIRE_SECOND = 0x80 };
	if (!(v & FIRST)) {
		low |= (m->pads[0] & 15u) | (m->pads[0] & C64_FIRE ? FIRE_FIRST : 0);
	}
	if (!(v & SECOND)) {
		low |= (m->pads[1] & 15u) | (m->pads[1] & C64_FIRE ? FIRE_SECOND : 0);
	}
	if (!(v & FIRST) != !(v & SECOND)) {
		enum { MOST = 255 };
		m->stick = (uint8_t) (v & FIRST ? m->stick < MOST ? m->stick + 1 : MOST : m->stick ? m->stick - 1 : 0);
	}
	return (uint8_t) ~low;
}

static void sounds(struct Plus4* o, int16_t v) {
	if (o->samples < C64_SOUND_MOST) {
		o->sound[o->samples++] = v;
	}
}

#define TED_NAME(x) chip##x
#define TED_BUS struct Plus4
#define TED_RD(o, a, rom) ((a) < 0x8000 && !(rom) ? ((o)->m.bus = (o)->m.ram[(a) & (o)->mask]) : tedSees(o, a, rom))
#define TED_ROW(o, row) ((o)->draw ? (o)->picture[row] : NULL)
#define TED_KEYS(o, v) keyLines(o, v)
#define TED_SOUND(o, v) sounds(o, v)
#include "ted.inc"

// --- The processor's port

// The drive is run only as far as the computer has come each time that one looks at the lines or changes them
static void serialLines(struct Plus4* o, bool looks) {
	struct Plus4Machine* const m = &o->m;
	// (A line that's an input is let go)
	uint8_t const out = m->portOut & m->portWays;
	uint8_t low = (uint8_t) ((out & PORT_ATN_OUT ? SERIAL_ATN : 0) | (out & PORT_CLOCK_OUT ? SERIAL_CLOCK : 0) | (out & PORT_DATA_OUT ? SERIAL_DATA : 0));
	if (o->drive.rom) {
		driveRun(&o->drive, m->clock - m->driveAt, looks);
		m->driveAt = m->clock;
		driveLines(&o->drive, low);
		low |= drivePulls(&o->drive);
	}
	m->serialLow = low;
}

static __attribute__((noinline)) uint8_t portRead(struct Plus4* o, unsigned a) {
	struct Plus4Machine* const m = &o->m;
	if (!a) {
		return m->portWays;
	}
	if (o->drive.rom) {
		serialLines(o, true);
	}
	unsigned in = 0x2F;  // (what nothing drives reads high)
	in |= m->deck.level ? PORT_TAPE : 0;
	in |= (m->serialLow & SERIAL_CLOCK ? 0 : PORT_CLOCK) | (m->serialLow & SERIAL_DATA ? 0 : PORT_DATA);
	return (uint8_t) ((m->portOut & m->portWays) | (in & ~m->portWays));
}

static __attribute__((noinline)) void portWrite(struct Plus4* o, unsigned a, uint8_t v) {
	struct Plus4Machine* const m = &o->m;
	*(a ? &m->portOut : &m->portWays) = v;
	serialLines(o, false);
	bool const motor = m->portWays & PORT_MOTOR_OFF && !(m->portOut & PORT_MOTOR_OFF);
	if (motor != (m->deck.motor != 0)) {
		deckMotor(&o->deck, &m->deck, m->clock, motor);
	}
}

// --- The CPU's accesses

static __attribute__((noinline)) uint8_t readHigh(struct Plus4* o, unsigned a) {
	struct Plus4Machine* const m = &o->m;
	if (a < IO) {
		return m->ted.rom ? o->roms.high[0][a & (PLUS4_ROM_SIZE - 1)] : m->ram[a & o->mask];
	}
	if (a >= IO_ENDS) {
		const uint8_t* const kb = o->reads[63];
		return kb ? kb[a & 0x3FF] : m->bus;
	}
	if (a >= TED_AT) {
		return a < TED_AT + TED_REGS ? chipRead(&m->ted, a) : m->bus;
	}
	switch (a >> 4) {
	case 0xFD0:
		// (The 6551, which the C16 hasn't: nothing is on its line, and it has nothing to do)
		return o->small ? m->bus : (a & 3) == 1 ? 0x10 : 0;
	case 0xFD1: return (uint8_t) (m->user & ~(m->deck.play ? USER_SENSE : 0));
	case 0xFD3: return (uint8_t) ~m->row;
	default: return m->bus;
	}
}

static __attribute__((noinline)) void writeHigh(struct Plus4* o, unsigned a, uint8_t v) {
	struct Plus4Machine* const m = &o->m;
	enum { TO_ROM = 0xFF3E, TO_RAM = 0xFF3F, TELLS = 0xFDCF };
	if (a < IO || a >= IO_ENDS) {
		m->ram[a & o->mask] = v;
	} else if (a >= TED_AT) {
		if (a < TED_AT + TED_REGS) {
			chipWrite(o, &m->ted, a, v);
			m->cpu.irq = m->ted.irq;
		} else if (a == TO_ROM || a == TO_RAM) {
			m->ted.rom = a == TO_ROM;
			map(o);
		}
	} else if (a >> 4 == 0xFD1) {
		m->user = v;
	} else if (a >> 4 == 0xFD3) {
		m->row = (uint8_t) ~v;
	} else if (a >> 4 == 0xFDD) {
		m->banks = a & 15;
		map(o);
	}
	o->told = a == TELLS ? v : o->told;
}

static __attribute__((noinline)) void deckRuns(struct Plus4* o) {
	while (o->m.clock >= deckDue(&o->m.deck)) {
		deckRun(&o->deck, &o->m.deck, o->m.clock);
	}
}

// One cycle of the processor: four dots, or eight while the chip has each one's first half
static inline void tick(struct Plus4* o) {
	struct Plus4Machine* const m = &o->m;
	bool first;
	do {
		chipHalf(o, &m->ted);
		m->clock++;
		first = !(m->ted.dot & 4);
	} while (first && chipSingle(&m->ted));
	m->cpu.irq = m->ted.irq;
	if (__builtin_expect(m->clock >= deckDue(&m->deck), 0)) {
		deckRuns(o);
	}
}

static inline uint8_t cpuRead(struct Plus4* o, unsigned a) {
	tick(o);
	while (__builtin_expect(chipHolds(&o->m.ted), 0)) {
		o->m.cpu.held = true;
		tick(o);
	}
	if (__builtin_expect(a < 2, 0)) {
		return o->m.bus = portRead(o, a);
	}
	const uint8_t* const kb = o->reads[a >> 10];
	return o->m.bus = __builtin_expect(a >= KEPT, 0) ? readHigh(o, a) : kb ? kb[a & 0x3FF] : o->m.bus;
}

static inline void cpuWrite(struct Plus4* o, unsigned a, uint8_t v) {
	tick(o);
	o->m.bus = v;
	if (__builtin_expect(a < 2, 0)) {
		portWrite(o, a, v);
	} else if (__builtin_expect(a >= KEPT, 0)) {
		writeHigh(o, a, v);
	} else {
		o->m.ram[a & o->mask] = v;
	}
}

#define M6502_NAME(x) c7501##x
#define M6502_BUS struct Plus4
#define M6502_RD(o, a) cpuRead(o, a)
#define M6502_WR(o, a, v) cpuWrite(o, a, v)
#define M6502_CMOS 0
#include "m6502.inc"

// --- The machine

void plus4Init(struct Plus4* o) {
	memset(o, 0, sizeof(*o));
	o->told = -1;
	o->draw = o->autostart = true;
}

bool plus4Runs(const struct Plus4* o) { return o->roms.low[0] && o->roms.high[0]; }

static void restart(struct Plus4* o) {
	struct Plus4Machine* const m = &o->m;
	m->portOut = m->portWays = 0;
	m->banks = 0, m->ted.rom = 1, m->user = 0xFF, m->row = 0;
	m->driveAt = m->clock;
	driveReset(&o->drive);
	serialLines(o, false);
	deckMotor(&o->deck, &m->deck, m->clock, false);
	map(o);
	c7501Reset(o, &m->cpu);
}

void plus4Power(struct Plus4* o) {
	struct Plus4Machine* const m = &o->m;
	memset(m, 0, sizeof(*m));
	for (unsigned a = 0; a < sizeof(m->ram); a++) {
		m->ram[a] = a >> 1 & 1 ? 0xFF : 0;
	}
	chipPower(&m->ted);
	m->stick = 128;
	o->deck.hz = (uint32_t) plus4Hz(o);
	deckPower(&m->deck);
	o->samples = 0;
	drivePower(&o->drive, plus4Hz(o));
	restart(o);
}

void plus4Reset(struct Plus4* o) { restart(o); }

// The KERNAL's variables
enum { KEYS_WAITING = 0xEF, KEYS_AT = 0x527 };

bool plus4Ready(const struct Plus4* o) {
	// (It waits for a line with the hardware's cursor on)
	const struct Plus4Machine* const m = &o->m;
	enum { WAIT = 0xD800, WAIT_END = 0xDA00 };
	return !m->typed[m->typedTo] && !m->ram[KEYS_WAITING] && m->ted.rom && m->cpu.pc >= WAIT && m->cpu.pc < WAIT_END && (m->ted.reg[12] & 3) != 3;
}

// One key at a time, as from a person: a few programs start themselves with what the last one leaves where the KERNAL keeps them
void plus4Type(struct Plus4* o, const char* text) {
	struct Plus4Machine* const m = &o->m;
	snprintf(m->typed, sizeof(m->typed), "%s", text);
	m->typedTo = 0;
}

static void typeNext(struct Plus4Machine* m) {
	if (m->typed[m->typedTo] && !m->ram[KEYS_WAITING]) {
		m->ram[KEYS_AT] = (uint8_t) m->typed[m->typedTo++];
		m->ram[KEYS_WAITING] = 1;
	}
}

// Puts the program (its address first) in memory as LOAD would; one from another place BASIC starts at is moved to this one's
static bool program(struct Plus4* o) {
	enum { BASIC = 0x1001 };
	size_t const size = o->programSize;
	if (size < 3) {
		return false;
	}
	unsigned const at = o->program[0] | o->program[1] << 8, last = (unsigned) (at + size - 2);
	if (last > IO) {
		return false;
	}
	for (unsigned a = at; a < last; a++) {
		o->m.ram[a & o->mask] = o->program[2 + a - at];
	}
	// (Some copies have lost the link from their first line to the next, and BASIC takes them for empty. It's put back where that line is a SYS)
	enum { SYS = 0x9E, LINK = BASIC, TOKEN = BASIC + 4, LONGEST = 80 };
	uint8_t* const ram = o->m.ram;
	bool const basic = at == BASIC || (at == BASIC - 1 && !ram[at]);  // (some were saved with the 0 before it)
	if (basic && size > LONGEST && !ram[LINK] && !ram[LINK + 1] && ram[TOKEN] == SYS) {
		unsigned a = TOKEN;
		while (ram[a] && a < TOKEN + LONGEST) {
			a++;
		}
		ram[LINK] = (uint8_t) (a + 1), ram[LINK + 1] = (uint8_t) ((a + 1) >> 8);
	}
	// (One started at an address isn't BASIC's.) A byte or two more than the program are a slip of the copy's. They'd make BASIC lose its variables when it moves the program for a bitmap
	enum { SLIP = 2 };
	unsigned const lines = basic && !o->startsAt ? basicLinks(ram, BASIC, last) : last, end = last - lines <= SLIP ? lines : last;
	static const uint8_t ends[] = { 0x2D, 0x2F, 0x31, 0x9D };
	for (unsigned n = 0; basic && n < sizeof(ends); n++) {
		o->m.ram[ends[n]] = (uint8_t) end;
		o->m.ram[ends[n] + 1] = (uint8_t) (end >> 8);
	}
	return true;
}

bool plus4Cartridge(struct Plus4* o, const uint8_t* data, size_t size, uint8_t* copy) {
	enum { FIRST = 2 };  // (after BASIC and the built-in programs)
	if (!c128RomOpen(data, size, copy)) {
		return false;
	}
	// (Most have nothing in the upper half)
	bool upper = false;
	for (size_t n = PLUS4_ROM_SIZE; n < C128_ROM_SIZE && size > PLUS4_ROM_SIZE; n++) {
		upper |= copy[n] != 0xFF;
	}
	o->roms.low[FIRST] = copy, o->roms.high[FIRST] = upper ? copy + PLUS4_ROM_SIZE : NULL;
	return true;
}

unsigned plus4StartIn(const char* name) {
	for (const char* at = name ? strchr(name, '[') : NULL; at; at = strchr(at + 1, '[')) {
		bool const sys = !strncmp(at, "[SYS", 4);
		if (!sys && strncmp(at, "[G", 2)) {
			continue;
		}
		char* end;
		unsigned long const a = strtoul(at + (sys ? 4 : 2), &end, sys ? 10 : 16);
		if (*end == ']' && a && a < IO) {
			return (unsigned) a;
		}
	}
	return 0;
}

enum { FRESH, LOADED, STARTED };  // how far starting the game is

static void autostart(struct Plus4* o) {
	enum { DRIVE_STARTS = 2600000 };
	struct Plus4Machine* const m = &o->m;
	bool const disk = o->drive.rom && o->drive.disk && !o->program && !o->deck.tape;
	if (disk && m->clock < DRIVE_STARTS) {
		return;  // (the drive tests itself for a second, and doesn't listen before that)
	}
	if (m->started == STARTED || !(o->program || o->deck.tape || disk) || !plus4Ready(o)) {
		return;
	}
	// (A program that has started itself and asks something isn't to get a RUN for an answer: BASIC has FF for its line's number when it runs none)
	enum { LINE_HIGH = 0x3A };
	if (m->ram[LINE_HIGH] != 0xFF) {
		return;
	}
	if (o->program) {
		if (program(o)) {
			char sys[16];
			snprintf(sys, sizeof(sys), "SYS%u\r", o->startsAt & 0xFFFF);
			plus4Type(o, o->startsAt ? sys : "RUN\r");
		}
		m->started = STARTED;
	} else if (disk) {
		// (BASIC's own goes to where BASIC is here, wherever it was saved from)
		unsigned const at = m->started == FRESH ? diskLoadsAt(o->drive.disk) : 0;
		bool const basic = at == 0x0401 || at == 0x0801 || at == 0x1001 || at == 0x1201 || at == 0x1C01;
		plus4Type(o, m->started != FRESH ? "RUN\r" : basic ? "L\xCF\"*\",8\r" : "L\xCF\"*\",8,1\r");
		m->started++;
	} else {
		plus4Type(o, m->started == FRESH ? "LOAD\r" : "RUN\r");
		m->asks = 1;  // (and then for PLAY)
		m->started++;
	}
}

// PLAY goes down a second after LOAD, once the computer has asked for it
static void pressPlay(struct Plus4* o) {
	struct Plus4Machine* const m = &o->m;
	if (plus4Ready(o)) {
		m->asks = 1;
	} else if (m->asks && ++m->asks == 50) {
		plus4Play(o, true);
	}
}

void plus4Frame(struct Plus4* o) {
	struct Plus4Machine* const m = &o->m;
	o->samples = 0;
	uint64_t const latest = m->clock + 2 * 312 * (TED_LINE_DOTS / 4);
	// What's typed for the player comes when the KERNAL has just looked at the keyboard (from line 204 on), as a real key does: some programs
	// have only the time from there to the next interrupt
	enum { TYPES = 222 };
	bool types = (o->autostart && m->started < STARTED) || m->typed[m->typedTo];
	while (!m->ted.frame && m->clock < latest) {
#ifdef PLUS4_TRACE
		PLUS4_TRACE(o);
#endif
		c7501Step(o, &m->cpu);
		if (__builtin_expect(types, 0) && m->ted.line == TYPES) {
			types = false;
			if (o->autostart) {
				autostart(o);
			}
			typeNext(m);
		}
	}
	m->ted.frame = 0;
	m->frame++;
	if (o->drive.rom) {
		serialLines(o, false);
	}
	if (o->deck.tape && !m->deck.play && !m->deck.over) {
		pressPlay(o);
	}
}

// A key's place: FD30's line times 8, and the latch's
static void press(struct Plus4* o, unsigned at, bool held) {
	uint8_t const bit = (uint8_t) (1 << (at & 7));
	uint8_t* const line = &o->m.keys[at >> 3];
	*line = (uint8_t) (held ? *line | bit : *line & ~bit);
}

void plus4Key(struct Plus4* o, enum C64Key key, bool held) {
	// In the C64's order. Its left arrow is the Escape key here, its up arrow the cursor's up, and its F7 is HELP
	static const uint8_t at[C64_KEYS] = {
		000, 001, 063, 003, 004, 005, 006, 050,  010, 011, 012, 013, 014, 015, 016, 017,
		020, 021, 022, 023, 024, 025, 026, 027,  030, 031, 032, 033, 034, 035, 036, 037,
		040, 041, 042, 043, 044, 045, 046, 047,  066, 051, 052, 056, 054, 055, 007, 057,
		002, 061, 062, 071, 017, 065, 053, 067,  070, 064, 072, 073, 074, 075, 076, 077,
	};
	if (key < C64_KEYS) {
		press(o, at[key], held);
	}
}

void plus4Extra(struct Plus4* o, enum Plus4Extra key, bool held) {
	static const uint8_t at[] = { [PLUS4_ESCAPE] = 064, [PLUS4_UP] = 053, [PLUS4_DOWN] = 050, [PLUS4_LEFT] = 060, [PLUS4_RIGHT] = 063, [PLUS4_HELP] = 003 };
	press(o, at[key], held);
}

void plus4Pads(struct Plus4* o, uint8_t first, uint8_t second) { o->m.pads[0] = first & 31, o->m.pads[1] = second & 31; }

unsigned plus4StickPort(const struct Plus4* o) { return o->m.stick > 192; }

void plus4Tape(struct Plus4* o, const struct ArqTape* tape) { deckTape(&o->deck, &o->m.deck, o->m.clock, tape); }
void plus4Play(struct Plus4* o, bool down) { deckPlay(&o->deck, &o->m.deck, o->m.clock, down); }
void plus4Disk(struct Plus4* o, struct ArqDisk* disk) { driveDisk(&o->drive, disk); }

void plus4Loaded(struct Plus4* o) {
	o->m.typed[sizeof(o->m.typed) - 1] = 0;
	o->m.typedTo = o->m.typedTo < sizeof(o->m.typed) ? o->m.typedTo : 0;
	struct Plus4Machine* const m = &o->m;
	c7501Loaded(&m->cpu);
	chipLoaded(&m->ted);
	if (m->clock > UINT64_MAX / 2) {
		m->clock = 0;
	}
	if (o->drive.rom) {
		if (m->driveAt > m->clock || m->clock - m->driveAt > 0x20000) {
			m->driveAt = m->clock;
		}
		driveLoaded(&o->drive);
	}
	deckLoaded(&o->deck, &m->deck, m->clock);
	m->banks &= 15, m->pads[0] &= 31, m->pads[1] &= 31, m->turned = m->turned != 0;
	o->samples = 0;
	map(o);
}
