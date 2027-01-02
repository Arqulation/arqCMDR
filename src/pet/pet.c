/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "pet.h"

#include <stdio.h>
#include <string.h>

enum { KEYBOARD, IEEE };      // the two 6520s
enum { IRQ_KEYBOARD = 1, IRQ_IEEE = 2, IRQ_VIA = 4 };
enum { A_SENSE = 0x10, A_EOI = 0x40 };
// The 6522's port B
enum { B_NDAC = 1, B_NRFD_OUT = 2, B_ATN_OUT = 4, B_RETRACE = 0x20, B_NRFD = 0x40, B_DAV = 0x80 };
enum { LINE_CYCLES = 64, LINES = 260, SHOWN_LINES = 200, SHOWN_COLUMNS = 40 };
enum { SCREEN = 0x8000, SCREEN_ENDS = 0x9000, IO = 0xE800, IO_ENDS = 0xF000, TELLS = 0x8BFF, BANKS = 0xFFF0 };
// The 8096's register: the other memory is in, with the inputs and outputs or the screen still in front of it, and which of its four parts of 16 KB
// are at C000 and at 8000. The last two keep those two from being written
enum { BANKS_IN = 0x80, IO_SHOWS = 0x40, SCREEN_SHOWS = 0x20, HIGH_PART = 8, LOW_PART = 4, HIGH_KEPT = 2, LOW_KEPT = 1 };

unsigned petLines(const struct Pet* o) {
	unsigned const lines = o->m.model == PET_8032 ? o->m.crtc.regs[6] * ((o->m.crtc.regs[9] & 31) + 1u) : SHOWN_LINES;
	return lines < SHOWN_LINES ? SHOWN_LINES : lines > PET_LINES_MOST ? PET_LINES_MOST : lines;
}

double petFrameHz(const struct Pet* o) {
	const uint8_t* const r = o->m.crtc.regs;
	unsigned const cycles = o->m.model == PET_8032 ? (r[0] + 1u) * (((r[4] & 127) + 1u) * ((r[9] & 31) + 1u) + (r[5] & 31)) : LINE_CYCLES * LINES;
	return (double) PET_HZ / (cycles > 10000 && cycles < 30000 ? cycles : LINE_CYCLES * LINES);
}

// --- The speaker, on the 6522's CB2

static void soundTo(struct Pet* o, uint64_t to) {
	struct PetMachine* const m = &o->m;
	while (m->soundAt < to) {
		uint64_t const end = m->sampleAt < to ? m->sampleAt : to;
		m->soundHigh += m->speaker ? (uint32_t) (end - m->soundAt) : 0;
		m->soundAt = end;
		if (end == m->sampleAt) {
			enum { LOUD = 12000, SLOW = 9 };
			int32_t const v = (int32_t) (m->soundHigh * LOUD / PET_SAMPLE_CYCLES);
			m->soundRest += (v * 256 - m->soundRest) >> SLOW;
			if (o->samples < C64_SOUND_MOST) {
				o->sound[o->samples++] = (int16_t) (v - m->soundRest / 256);
			}
			m->soundHigh = 0;
			m->sampleAt += PET_SAMPLE_CYCLES;
		}
	}
}

static void speaks(struct Pet* o, bool level, int at) {
	// (at counts from where the 6522 had been run to)
	soundTo(o, o->m.viaAt + (uint64_t) at);
	o->m.speaker = level;
}

// --- The 6522, and the bus to the disk drive

static uint8_t viaB(struct Pet* o);

static inline uint8_t viaA(struct Pet* o) { return o->m.stick; }

#define M6522_NAME(x) via##x
#define M6522_BUS struct Pet
#define M6522_PORT_A_IN(o) viaA(o)
#define M6522_PORT_B_IN(o) viaB(o)
#define M6522_CB2_OUT(o, l, at) speaks(o, l, at)
#include "m6522.inc"

// What the computer pulls low
static uint8_t ours(const struct PetMachine* m) {
	uint8_t const b = viaOutB(&m->via);
	return (uint8_t) ((b & B_ATN_OUT ? 0 : IEEE_ATN) | (b & B_NRFD_OUT ? 0 : IEEE_NRFD) | (m->pia[IEEE][M6520_A].c2 ? 0 : IEEE_NDAC) |
		(m->pia[IEEE][M6520_B].c2 ? 0 : IEEE_DAV) | (m->pia[KEYBOARD][M6520_A].c2 ? 0 : IEEE_EOI));
}

static uint8_t viaB(struct Pet* o) {
	struct PetMachine* const m = &o->m;
	bool const shows = m->model == PET_8032 ? !m->crtc.vsync : m->line < SHOWN_LINES;
	uint8_t const low = ours(m) | drive31Pulls(&o->drive);
	return (uint8_t) ((0xFF & ~(B_NDAC | B_RETRACE | B_NRFD | B_DAV)) | (low & IEEE_NDAC ? 0 : B_NDAC) | (shows ? B_RETRACE : 0) | (low & IEEE_NRFD ? 0 : B_NRFD) |
		(low & IEEE_DAV ? 0 : B_DAV));
}

// Runs the drive up to now, before the computer looks at the bus or moves it, and then tells it how the lines are
static void driveSync(struct Pet* o, bool looks) {
	struct PetMachine* const m = &o->m;
	drive31Run(&o->drive, m->clock - m->driveAt, looks);
	m->driveAt = m->clock;
}

static void busMoves(struct Pet* o) {
	drive31Lines(&o->drive, ours(&o->m), (uint8_t) ~m6520Out(&o->m.pia[IEEE][M6520_B]));
}

static void plan(struct Pet* o) {
	struct PetMachine* const m = &o->m;
	m->viaDue = m->viaAt + (uint64_t) viaNextEvent(&m->via);
	m->cpu.irq = (uint8_t) ((m6520Irq(&m->pia[KEYBOARD][0]) || m6520Irq(&m->pia[KEYBOARD][1]) ? IRQ_KEYBOARD : 0) |
		(m6520Irq(&m->pia[IEEE][0]) || m6520Irq(&m->pia[IEEE][1]) ? IRQ_IEEE : 0) | (viaIrq(&m->via) ? IRQ_VIA : 0));
	uint64_t const deck = deckDue(&m->deck);
	o->due = m->viaDue < deck ? m->viaDue : deck;
}

static void viaSync(struct Pet* o) {
	struct PetMachine* const m = &o->m;
	int const n = (int) (m->clock - m->viaAt);
	if (n > 0) {
		viaRun(o, &m->via, n);
	}
	m->viaAt = m->clock;
}

static __attribute__((noinline)) void happen(struct Pet* o) {
	struct PetMachine* const m = &o->m;
	viaSync(o);
	while (m->clock >= deckDue(&m->deck)) {
		if (deckRun(&o->deck, &m->deck, m->clock)) {
			m6520In1(&m->pia[KEYBOARD][M6520_A], m->deck.level);
		}
	}
	plan(o);
}

// --- The picture

static void retrace(struct Pet* o, bool shows) {
	m6520In1(&o->m.pia[KEYBOARD][M6520_B], shows);
	plan(o);
}

static inline void character(struct Pet* o, uint8_t* to, uint8_t c, unsigned line, bool set, bool turned) {
	// (Lines after a character's eighth are dark, also where it's turned)
	uint8_t bits = line < 8 ? o->roms.chars[(set ? 0x400 : 0) + (c & 127) * 8 + line] : 0;
	bits ^= line >= 8 ? 0 : (c & 0x80 ? 0xFF : 0) ^ (turned ? 0xFF : 0);
	for (unsigned n = 0; n < 8; n++) {
		to[n] = bits >> (7 - n) & 1;
	}
}

static inline void counters(struct Pet* o) {
	struct PetMachine* const m = &o->m;
	if (m->line < SHOWN_LINES && m->column < SHOWN_COLUMNS && o->draw) {
		// (The first ones are dark while this line is low: programs do it with 52 at 59409, and end it with 60, which is what the KERNAL leaves there)
		bool const dark = m->model == PET_2001 && !m->pia[KEYBOARD][M6520_A].c2;
		uint8_t* const to = o->picture[PET_BORDER + m->line] + PET_BORDER + m->column * 8;
		if (dark) {
			memset(to, 0, 8);
		} else {
			character(o, to, m->screen[m->line / 8u * SHOWN_COLUMNS + m->column], m->line & 7, viaOutCa2(&m->via), false);
		}
	}
	if (++m->column == LINE_CYCLES) {
		m->column = 0;
		if (++m->line == SHOWN_LINES) {
			m->over = 1;
			retrace(o, false);
		} else if (m->line >= LINES) {
			m->line = 0;
			retrace(o, true);
		}
	}
}

// The 6845 counts pairs of characters
static inline void crtc(struct Pet* o) {
	struct PetMachine* const m = &o->m;
	struct Mc6845* const c = &m->crtc;
	bool const was = c->vsync;
	mc6845Step(c);
	// (Counted, since a program can change a row's height on the way)
	if (!c->column) {
		m->line = c->row || c->line ? (uint16_t) (m->line + (m->line < PET_LINES_MOST)) : 0;
	}
	if (c->de && o->draw) {
		enum { NOT_TURNED = 0x1000 };
		unsigned const y = m->line, x = c->column;
		if (y < PET_LINES_MOST && x < SHOWN_COLUMNS) {
			unsigned const at = (c->ma & 0x3FF) * 2;
			bool const set = viaOutCa2(&m->via);
			uint8_t* const to = o->picture[PET_BORDER + y] + PET_BORDER + x * 16;
			character(o, to, m->screen[at], c->line, set, !(c->ma & NOT_TURNED));
			character(o, to + 8, m->screen[at + 1], c->line, set, !(c->ma & NOT_TURNED));
		}
	}
	if (was != (c->vsync != 0)) {
		m->over |= !was;
		retrace(o, was);
	}
}

// --- The CPU's accesses

static uint8_t keyLines(const struct PetMachine* m) {
	unsigned const row = m6520Out(&m->pia[KEYBOARD][M6520_A]) & 15;
	return (uint8_t) ~(row < PET_ROWS ? m->keys[row] : 0);
}

static __attribute__((noinline)) uint8_t readIo(struct Pet* o, unsigned a) {
	struct PetMachine* const m = &o->m;
	enum { AT_KEYBOARD = 0x10, AT_IEEE = 0x20, AT_VIA = 0x40, AT_CRTC = 0x80 };
	if (a < IO || a >= IO + 0x100) {
		return m->bus;
	}
	uint8_t v = 0xFF;
	bool anyone = false;
	unsigned const half = a >> 1 & 1;
	viaSync(o);
	driveSync(o, true);
	if (a & AT_KEYBOARD) {
		uint8_t const pins = half ? keyLines(m) : (uint8_t) (0xFF & ~(m->deck.play ? A_SENSE : 0) & ~((ours(m) | drive31Pulls(&o->drive)) & IEEE_EOI ? A_EOI : 0));
		v &= m6520Read(&m->pia[KEYBOARD][half], half, a & 1, pins), anyone = true;
	}
	if (a & AT_IEEE) {
		v &= m6520Read(&m->pia[IEEE][half], half, a & 1, half ? 0xFF : m6520Out(&m->pia[IEEE][M6520_B]) & ~drive31Talks(&o->drive)), anyone = true;
	}
	if (a & AT_VIA) {
		enum { PORT_A = 1, PORT_A_TOO = 15 };
		m->stickReads = (a & 15) == PORT_A || (a & 15) == PORT_A_TOO ? 0 : m->stickReads;
		v &= viaRead(o, &m->via, a & 15), anyone = true;
	}
	if (a & AT_CRTC && m->model == PET_8032) {
		v &= a & 1 ? mc6845Read(&m->crtc) : mc6845Status(&m->crtc), anyone = true;
	}
	plan(o);
	return anyone ? v : m->bus;
}

static __attribute__((noinline)) void writeIo(struct Pet* o, unsigned a, uint8_t v) {
	struct PetMachine* const m = &o->m;
	if (a < IO || a >= IO + 0x100) {
		return;
	}
	unsigned const half = a >> 1 & 1;
	viaSync(o);
	driveSync(o, false);
	if (a & 0x10) {
		m6520Write(&m->pia[KEYBOARD][half], half, a & 1, v);
		bool const motor = !m->pia[KEYBOARD][M6520_B].c2;
		if (motor != (m->deck.motor != 0)) {
			deckMotor(&o->deck, &m->deck, m->clock, motor);
		}
	}
	if (a & 0x20) {
		m6520Write(&m->pia[IEEE][half], half, a & 1, v);
	}
	if (a & 0x40) {
		viaWrite(o, &m->via, a & 15, v);
	}
	if (a & 0x80 && m->model == PET_8032) {
		if (a & 1) {
			mc6845Write(&m->crtc, v);
		} else {
			mc6845Address(&m->crtc, v);
		}
	}
	busMoves(o);
	plan(o);
}

static void map(struct Pet* o);

// Where the other memory has an address, or NULL where it isn't in
static inline uint8_t* banked(struct PetMachine* m, unsigned a) {
	if (!(m->banks & BANKS_IN) || a < SCREEN || (a < SCREEN_ENDS && m->banks & SCREEN_SHOWS) || (a >= IO && a < IO_ENDS && m->banks & IO_SHOWS)) {
		return NULL;
	}
	bool const high = a >= 0xC000;
	return m->more + (high ? 0x8000 + (m->banks & HIGH_PART ? 0x4000 : 0) : m->banks & LOW_PART ? 0x4000 : 0) + (a & 0x3FFF);
}

static __attribute__((noinline)) void writeBanks(struct Pet* o, unsigned a, uint8_t v) {
	struct PetMachine* const m = &o->m;
	uint8_t* const to = banked(m, a);
	if (to && !(m->banks & (a >= 0xC000 ? HIGH_KEPT : LOW_KEPT))) {
		*to = v;
	}
	if (a == BANKS) {
		m->banks = v;
		map(o);
	}
}

static inline void tick(struct Pet* o) {
	o->m.clock++;
	if (o->m.model == PET_8032) {
		crtc(o);
	} else {
		counters(o);
	}
	if (__builtin_expect(o->m.clock >= o->due, 0)) {
		happen(o);
	}
}

static inline uint8_t cpuRead(struct Pet* o, unsigned a) {
	tick(o);
	const uint8_t* const at = o->reads[a >> 11];
	return o->m.bus = __builtin_expect(at != NULL, 1) ? at[a & 0x7FF] : readIo(o, a);
}

static inline void cpuWrite(struct Pet* o, unsigned a, uint8_t v) {
	tick(o);
	o->m.bus = v;
	if (__builtin_expect(a < SCREEN, 1)) {
		o->m.ram[a] = v;
	} else if (o->m.model == PET_8032 && (a == BANKS || banked(&o->m, a))) {
		writeBanks(o, a, v);
	} else if (a < SCREEN_ENDS) {
		o->told = a == TELLS ? v : o->told;
		o->m.screen[a & (o->m.model == PET_8032 ? 0x7FF : 0x3FF)] = v;
		o->m.screen[0x400 | (a & 0x3FF)] = o->m.model == PET_8032 ? o->m.screen[0x400 | (a & 0x3FF)] : v;
	} else {
		writeIo(o, a, v);
	}
}

#define M6502_NAME(x) c6502##x
#define M6502_BUS struct Pet
#define M6502_RD(o, a) cpuRead(o, a)
#define M6502_WR(o, a, v) cpuWrite(o, a, v)
#define M6502_CMOS 0
#define M6502_NMI_HELD 1
#include "m6502.inc"

// --- The machine

static void map(struct Pet* o) {
	for (unsigned n = 0; n < 32; n++) {
		unsigned const a = n << 11;
		const uint8_t* const other = banked(&o->m, a);
		o->reads[n] = other ? other : a < SCREEN ? o->m.ram + a : a < SCREEN_ENDS ? o->m.screen : a >= IO && a < IO_ENDS ? NULL : o->roms.at[(a - SCREEN_ENDS) >> 11];
	}
}

void petInit(struct Pet* o) {
	memset(o, 0, sizeof(*o));
	o->told = -1;
	o->draw = o->autostart = true;
}

// (BASIC from C000, its editor at E000, and the KERNAL)
bool petRuns(const struct Pet* o) {
	enum { BASIC = 6, EDITOR = 10, KERNAL = 12 };
	return o->roms.at[BASIC] && o->roms.at[EDITOR] && o->roms.at[KERNAL] && o->roms.at[KERNAL + 1] && o->roms.chars;
}

static void restart(struct Pet* o) {
	struct PetMachine* const m = &o->m;
	for (unsigned n = 0; n < 4; n++) {
		m6520Reset(&m->pia[n >> 1][n & 1]);
	}
	viaReset(o, &m->via);
	m->viaAt = m->driveAt = m->clock;
	drive31Reset(&o->drive);
	busMoves(o);
	deckMotor(&o->deck, &m->deck, m->clock, false);
	m->banks = 0;
	map(o);
	plan(o);
	c6502Reset(o, &m->cpu);
}

void petPower(struct Pet* o) {
	struct PetMachine* const m = &o->m;
	memset(m, 0, sizeof(*m));
	m->model = (uint8_t) o->model;
	for (unsigned a = 0; a < sizeof(m->ram); a++) {
		m->ram[a] = a >> 7 & 1 ? 0xFF : 0;
	}
	memset(m->screen, ' ', sizeof(m->screen));
	memset(o->picture, 0, sizeof(o->picture));
	m->sampleAt = PET_SAMPLE_CYCLES;
	m->stick = m->stickReads = 255;
	viaPower(&m->via);
	mc6845Power(&m->crtc, MC6845_UM6845R);
	o->deck.hz = PET_HZ;
	deckPower(&m->deck);
	o->samples = 0;
	drive31Power(&o->drive, PET_HZ);
	restart(o);
}

void petReset(struct Pet* o) { restart(o); }

// --- What's typed for the player

// Where the KERNAL keeps the keys and whether the cursor blinks, and BASIC the program's end: in the first ROMs, and in the others
static const struct Places { uint16_t waiting, keys, still, ends; } places[2] = { { 0x20D, 0x20F, 0x224, 0x7C }, { 0x9E, 0x26F, 0xA7, 0x2A } };
static const struct Places* placesOf(const struct Pet* o) { return &places[o->m.model != PET_2001]; }

bool petReady(const struct Pet* o) {
	const struct PetMachine* const m = &o->m;
	const struct Places* const p = placesOf(o);
	enum { STARTS = 1000000 };  // (before that it's still counting its memory)
	return m->clock > STARTS && !m->typed[m->typedTo] && !m->ram[p->waiting] && !m->ram[p->still];
}

void petType(struct Pet* o, const char* text) {
	snprintf(o->m.typed, sizeof(o->m.typed), "%s", text);
	o->m.typedTo = 0;
}

static void typeNext(struct Pet* o) {
	struct PetMachine* const m = &o->m;
	const struct Places* const p = placesOf(o);
	if (m->typed[m->typedTo] && !m->ram[p->waiting]) {
		m->ram[p->keys] = (uint8_t) m->typed[m->typedTo++];
		m->ram[p->waiting] = 1;
	}
}

// As LOAD does: each line's link is made again, since some programs were saved on a computer that has BASIC elsewhere
static void relink(uint8_t* ram, unsigned at, unsigned end) {
	while (at + 4 < end && ram[at + 1]) {
		unsigned next = at + 4;
		while (next < end && ram[next]) {
			next++;
		}
		if (++next > end) {
			return;
		}
		ram[at] = (uint8_t) next, ram[at + 1] = (uint8_t) (next >> 8);
		at = next;
	}
}

static bool program(struct Pet* o) {
	enum { BASIC = 0x401 };
	size_t const size = o->programSize;
	unsigned const at = size > 2 ? o->program[0] | o->program[1] << 8 : 0, end = (unsigned) (at + size - 2);
	if (size < 3 || end > SCREEN) {
		return false;
	}
	memcpy(o->m.ram + at, o->program + 2, size - 2);
	for (unsigned n = 0; end > BASIC && n < 3; n++) {
		o->m.ram[placesOf(o)->ends + n * 2] = (uint8_t) end;
		o->m.ram[placesOf(o)->ends + n * 2 + 1] = (uint8_t) (end >> 8);
	}
	if (at <= BASIC && end > BASIC) {  // (some were saved with the 0 before it)
		relink(o->m.ram, BASIC, end);
	}
	if (o->m.model != PET_2001) {
		o->m.ram[0xC9] = (uint8_t) end, o->m.ram[0xCA] = (uint8_t) (end >> 8);  // (a packed one looks where LOAD has come to)
	}
	return true;
}

enum { FRESH, LOADED, STARTED };

static void autostart(struct Pet* o) {
	struct PetMachine* const m = &o->m;
	if (m->started == STARTED || !(o->program || o->deck.tape || (o->drive.disk && o->drive.rom)) || !petReady(o)) {
		return;
	}
	if (o->program) {
		if (program(o)) {
			char sys[16];
			snprintf(sys, sizeof(sys), "SYS%u\r", o->startsAt & 0xFFFF);
			petType(o, o->startsAt ? sys : "RUN\r");
		}
		m->started = STARTED;
	} else {
		petType(o, m->started != FRESH ? "RUN\r" : o->deck.tape ? "LOAD\r" : "LOAD\"*\",8\r");
		m->asks = o->deck.tape != NULL;
		m->started++;
	}
}

void petFrame(struct Pet* o) {
	struct PetMachine* const m = &o->m;
	enum { LATEST = 40000 };
	uint64_t const latest = m->clock + LATEST;
	o->samples = 0;
	m->over = 0;
	m->stickReads += m->stickReads < 255;
	if (m->model == PET_8032 && o->draw) {
		memset(o->picture, 0, sizeof(o->picture));
	}
	while (!m->over && m->clock < latest) {
#ifdef PET_TRACE
		PET_TRACE(o);
#endif
		c6502Step(o, &m->cpu);
	}
	m->frame++;
	viaSync(o);
	driveSync(o, false);
	plan(o);
	soundTo(o, m->clock);
	if (o->autostart) {
		autostart(o);
	}
	typeNext(o);
	if (o->deck.tape && !m->deck.play && !m->deck.over && m->asks && ++m->asks == 60) {
		petPlay(o, true);
	}
}

void petKey(struct Pet* o, unsigned at, bool held) {
	if (at < PET_ROWS * 8) {
		uint8_t const bit = (uint8_t) (1 << (at & 7));
		uint8_t* const line = &o->m.keys[at >> 3];
		*line = (uint8_t) (held ? *line | bit : *line & ~bit);
	}
}

// Up, down, left and right are a joystick's four lines, and its button pulls up and down low at once, going by what the games look for
void petPads(struct Pet* o, uint8_t first, uint8_t second) {
	uint8_t const a = first & C64_FIRE ? first | C64_UP | C64_DOWN : first, b = second & C64_FIRE ? second | C64_UP | C64_DOWN : second;
	viaSync(o);
	o->m.stick = (uint8_t) ~((a & 15) | (b & 15) << 4);
	plan(o);
}

void petTape(struct Pet* o, const struct ArqTape* tape) {
	deckTape(&o->deck, &o->m.deck, o->m.clock, tape);
	plan(o);
}

void petDisk(struct Pet* o, struct ArqDisk* disk) { drive31Disk(&o->drive, disk); }

void petPlay(struct Pet* o, bool down) {
	deckPlay(&o->deck, &o->m.deck, o->m.clock, down);
	plan(o);
}

void petLoaded(struct Pet* o) {
	struct PetMachine* const m = &o->m;
	c6502Loaded(&m->cpu);
	viaLoaded(&m->via);
	mc6845Loaded(&m->crtc);
	m->model = m->model < PET_MODELS ? m->model : (uint8_t) o->model;
	if (m->clock > UINT64_MAX / 2) {
		m->clock = 0;
	}
	enum { LONG = 0x20000 };
	m->driveAt = m->driveAt > m->clock || m->clock - m->driveAt > LONG ? m->clock : m->driveAt;
	m->viaAt = m->viaAt > m->clock || m->clock - m->viaAt > LONG ? m->clock : m->viaAt;
	m->soundAt = m->soundAt > m->clock || m->clock - m->soundAt > LONG ? m->clock : m->soundAt;
	m->sampleAt = m->sampleAt <= m->soundAt || m->sampleAt - m->soundAt > PET_SAMPLE_CYCLES ? m->soundAt + PET_SAMPLE_CYCLES : m->sampleAt;
	m->soundHigh = m->soundHigh <= PET_SAMPLE_CYCLES ? m->soundHigh : 0;
	m->soundRest = m->soundRest > -(1 << 22) && m->soundRest < 1 << 22 ? m->soundRest : 0;
	m->column = m->column < LINE_CYCLES ? m->column : 0, m->line = m->line < (m->model == PET_8032 ? PET_LINES_MOST + 1 : LINES) ? m->line : 0;
	m->banks = m->model == PET_8032 ? m->banks : 0;
	m->speaker = m->speaker != 0, m->turned = m->turned != 0;
	m->started = m->started <= STARTED ? m->started : STARTED;
	m->typed[sizeof(m->typed) - 1] = 0;
	m->typedTo = m->typedTo < sizeof(m->typed) ? m->typedTo : 0;
	deckLoaded(&o->deck, &m->deck, m->clock);
	drive31Loaded(&o->drive);
	map(o);
	plan(o);
}
