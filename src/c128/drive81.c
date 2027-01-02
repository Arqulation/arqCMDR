/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "drive71.h"

#include <string.h>

// Port A of the CIA: the drive's own lines. (The side's is 0 for the first, whatever the circuit diagram's name for it, SIDE0, says: with it at 0 DOS
// reads the sectors a .d81 begins with)
enum { SIDE = 0x01, NOT_READY = 0x02, MOTOR_OFF = 0x04, DEVICE = 0x18, LIGHT = 0x40, NOT_CHANGED = 0x80 };
// Port B: the serial bus. (It reads a line as 1 where that is low, and pulls it low with a 1)
enum { DATA_IN = 0x01, DATA_OUT = 0x02, CLOCK_IN = 0x04, CLOCK_OUT = 0x08, ATN_ANSWER = 0x10, FAST_OUT = 0x20, NOT_LOCKED = 0x40, ATN_IN = 0x80 };
enum { SERIAL_OUT = 0x40 };  // control register A's bit
enum { NS_CYCLE = 500, FULL_SPEED = 3 * (ARQ_DISK_TURN / 2) };

bool drive81Takes(const struct ArqDisk* disk) { return disk && arqDiskKind(disk) == ARQ_DISK_SECTORS; }

static struct Wd179xDrives drives(const struct Drive81* d) {
	return (struct Wd179xDrives) { .disk = { d->disk }, .protect = { d->locked }, .heads = { 2 }, .cylinders = ARQ_DISK_CYLINDERS, .kind = WD179X_1772 };
}

// --- The CIA

static void ciaCatchUp(struct Drive81State* s) {
	uint64_t left = s->clock - s->ciaAt;
	s->ciaAt = s->clock;
	if (!(s->sends && s->cia.cra & SERIAL_OUT)) {
		ciaRun(&s->cia, (uint32_t) left);
		return;
	}
	// (While its serial port sends, each change of the clock's line is noted)
	for (; left; left--) {
		uint8_t const was = s->cia.cntOut;
		ciaRun(&s->cia, 1);
		if (s->cia.cntOut != was && s->edgeCount < sizeof(s->edges)) {
			s->edges[s->edgeCount++] = (uint8_t) ((s->cia.cntOut ? FAST_CLOCK : 0) | (s->cia.spOut ? FAST_DATA : 0));
		}
	}
}

static void ciaPlan(struct Drive81State* s) {
	uint32_t const next = ciaNext(&s->cia);
	s->ciaDue = next == UINT32_MAX ? UINT64_MAX : s->ciaAt + next;
	s->cpu.irq = s->cia.irq;
}

uint8_t drive81Pulls(const struct Drive81* d) {
	const struct Drive81State* const s = d->s;
	// (Without what comes in: its outputs, and high where it has none)
	uint8_t const b = (uint8_t) (s->cia.prb | ~s->cia.ddrb);
	bool const data = b & DATA_OUT || (b & ATN_ANSWER && s->lines & SERIAL_ATN) || (s->sends && s->cia.cra & SERIAL_OUT && !s->cia.spOut);
	return (uint8_t) ((b & CLOCK_OUT ? SERIAL_CLOCK : 0) | (data ? SERIAL_DATA : 0));
}

// The line that says the disk was changed is let go by the head's next step with one in
static void moves(struct Drive81* d) {
	struct Drive81State* const s = d->s;
	s->changed = s->changed && (!d->disk || s->wd.cylinder[0] == s->head);
	s->head = s->wd.cylinder[0];
}

static void wdSync(struct Drive81* d) {
	struct Drive81State* const s = d->s;
	struct Wd179xDrives const has = drives(d);
	for (uint64_t left = (s->clock - s->wdAt) * NS_CYCLE; left;) {
		uint32_t const part = left < ARQ_DISK_TURN / 2 ? (uint32_t) left : ARQ_DISK_TURN / 2;
		// (The CIA turns the disk, and the chip's own motor pin goes nowhere)
		if (s->motor && !s->wd.motor) {
			uint32_t const faster = s->wd.spinning + 2 * part;
			s->wd.spinning = faster < FULL_SPEED + part ? faster : FULL_SPEED + part;
		}
		wd179xRun(&s->wd, &has, part);
		left -= part;
	}
	s->wdAt = s->clock;
	moves(d);
}

// What's on the ports' pins from outside
static void pins(struct Drive81* d) {
	struct Drive81State* const s = d->s;
	uint8_t const low = s->lines | drive81Pulls(d);
	// (Both switches are up, which is device 8)
	s->cia.inA = (uint8_t) (0xFF & ~DEVICE & ~(s->motor && d->disk ? NOT_READY : 0) & ~(s->changed ? NOT_CHANGED : 0));
	s->cia.inB = (uint8_t) (DATA_OUT | CLOCK_OUT | ATN_ANSWER | FAST_OUT | (low & SERIAL_DATA ? DATA_IN : 0) | (low & SERIAL_CLOCK ? CLOCK_IN : 0)
		| (low & SERIAL_ATN ? ATN_IN : 0) | (d->disk && d->locked ? 0 : NOT_LOCKED));
}

static void ports(struct Drive81* d) {
	struct Drive81State* const s = d->s;
	uint8_t const a = (uint8_t) (s->cia.pra | ~s->cia.ddra), b = (uint8_t) (s->cia.prb | ~s->cia.ddrb);
	uint8_t const motor = !(a & MOTOR_OFF), side = a & SIDE;
	if (motor != s->motor || side != s->side) {
		wdSync(d);
		s->motor = motor, s->side = side;
		wd179xSelect(&s->wd, 0, side);
	}
	s->sends = (b & FAST_OUT) != 0;
}

// --- The CPU's bus

static uint8_t read81(struct Drive81* d, unsigned a) {
	struct Drive81State* const s = d->s;
	s->clock++;
	if (s->clock >= s->ciaDue) {
		ciaCatchUp(s);
		ciaPlan(s);
	}
	if (a & 0x8000) {
		return s->bus = d->rom[a & 0x7FFF];
	}
	switch (a >> 13) {
	case 0:
		return s->bus = s->ram[a];
	case 2:
		// (A port reads the same again until something else changes)
		d->moved |= (a & 15) > CIA_PRB;
		ciaCatchUp(s);
		if ((a & 15) == CIA_PRA) {
			wdSync(d);
		}
		pins(d);
		s->bus = ciaRead(&s->cia, a & 15);
		ciaPlan(s);
		break;
	case 3: {
		struct Wd179xDrives const has = drives(d);
		d->moved = true;
		wdSync(d);
		s->bus = wd179xRead(&s->wd, &has, a & 3);
#ifdef DRIVE81_TRACE
		DRIVE81_TRACE("read", a & 3, s->bus);
#endif
		break;
	}
	}
	return s->bus;
}

static void write81(struct Drive81* d, unsigned a, uint8_t v) {
	struct Drive81State* const s = d->s;
	s->clock++;
	if (s->clock >= s->ciaDue) {
		ciaCatchUp(s);
		ciaPlan(s);
	}
	s->bus = v;
	switch (a >> 13) {
	case 0:
		// (A sum that is the same again when every byte is)
		d->writes += (uint64_t) (v - s->ram[a]) * (a * UINT64_C(0x9E3779B97F4A7C15) | 1);
		s->ram[a] = v;
		break;
	case 2:
		d->moved = true;
		ciaCatchUp(s);
		pins(d);
		ciaWrite(&s->cia, a & 15, v);
		ports(d);
		ciaPlan(s);
		break;
	case 3: {
		struct Wd179xDrives const has = drives(d);
		d->moved = true;
		wdSync(d);
#ifdef DRIVE81_TRACE
		DRIVE81_TRACE("write", a & 3, v);
#endif
		wd179xWrite(&s->wd, &has, a & 3, v);
		moves(d);  // (a step's command begins with it)
		break;
	}
	}
}

#define M6502_NAME(x) small##x
#define M6502_BUS struct Drive81
#define M6502_RD(d, a) read81(d, a)
#define M6502_WR(d, a, v) write81(d, a, v)
#define M6502_CMOS 0
#include "m6502.inc"

// --- The drive

void drive81Reset(struct Drive81* d) {
	struct Drive81State* const s = d->s;
	struct Wd179xDrives const has = drives(d);
	wdSync(d);
	ciaCatchUp(s);
	ciaReset(&s->cia);
	wd179xReset(&s->wd, &has);
	wd179xSelect(&s->wd, 0, s->side);
	pins(d);
	ports(d);
	ciaPlan(s);
	d->moved = true;
	smallReset(d, &s->cpu);
}

void drive81Power(struct Drive81* d, double computerHz) {
	enum { SOMEWHERE = 20 };
	struct Drive81State* const s = d->s;
	memset(s, 0, sizeof(*s));
	d->ratio = (uint64_t) (1000000 / computerHz * 4294967296.0);
	s->bus = 0xFF;
	s->changed = 1;
	s->wd.cylinder[0] = s->head = SOMEWHERE;
	ciaPower(&s->cia, CIA_8520);
	drive81Reset(d);
}

void drive81Disk(struct Drive81* d, struct ArqDisk* disk) {
	wdSync(d);
	d->disk = disk;
	d->s->changed = 1;
	d->moved = true;
	wd179xChanged(&d->s->wd);
}

void drive81Lines(struct Drive81* d, uint8_t low) {
	struct Drive81State* const s = d->s;
	if (s->lines != low) {
		ciaCatchUp(s);
		if (low & ~s->lines & SERIAL_ATN) {
			ciaFlag(&s->cia);
		}
		s->lines = low;
		d->moved = true;
		ciaPlan(s);
	}
}

void drive81Fast(struct Drive81* d, const uint8_t* edges, unsigned count) {
	struct Drive81State* const s = d->s;
	if (s->sends || !count) {
		return;
	}
	ciaCatchUp(s);
	for (unsigned n = 0; n < count; n++) {
		ciaSp(&s->cia, edges[n] & FAST_DATA);
		ciaCnt(&s->cia, edges[n] & FAST_CLOCK);
	}
	d->moved = true;
	ciaPlan(s);
}

unsigned drive81Edges(struct Drive81* d, uint8_t out[64]) {
	unsigned const count = d->s->edgeCount;
	memcpy(out, d->s->edges, count);
	d->s->edgeCount = 0;
	return count;
}

bool drive81Light(const struct Drive81* d) { return d->s->cia.pra & d->s->cia.ddra & LIGHT; }

static uint8_t peek(const struct Drive81* d, unsigned a) {
	a &= 0xFFFF;
	return a & 0x8000 ? d->rom[a & 0x7FFF] : a < 0x2000 ? d->s->ram[a] : 0;
}

// The next instruction's part on the serial bus, as drive.c has it
enum BusPart { NO_PART, LOOKS, MOVES };

static enum BusPart busPart(const struct Drive81* d) {
	unsigned const pc = d->s->cpu.pc;
	if ((peek(d, pc + 2) & 0xE0) != 0x40) {
		return NO_PART;
	}
	uint8_t const op = peek(d, pc);
	return op == 0x8D || op == 0x8E || op == 0x8C ? MOVES : LOOKS;
}

// Takes all the whole rounds of a wait at once, as drive.c does
static void skipRounds(struct Drive81* d, int64_t* ahead) {
	enum { LONGEST = 4000, SHORTEST = 64 };
	struct Drive81State* const s = d->s;
	const struct M6502* const c = &s->cpu;
	uint64_t const now = (uint64_t) c->pc << 40 | (uint64_t) c->a << 32 | (uint32_t) c->x << 24 | (uint32_t) c->y << 16 | (uint32_t) c->s << 8 | c->p;
	uint64_t const round = s->clock - d->idleClock;
	if (!d->moved && now == d->idleCpu && d->writes == d->writesWas && round && !c->irq && !c->intNow && !c->intPrev) {
		uint64_t const due = s->ciaDue > s->clock ? s->ciaDue - s->clock : 0, mine = *ahead > 0 ? (uint64_t) *ahead >> 31 : 0;
		uint64_t const room = due < mine ? due : mine;
		if (room > round + SHORTEST) {
			uint64_t const by = (room - SHORTEST) / round * round;
			s->clock += by;
			d->idleClock = s->clock;
			*ahead -= (int64_t) (by << 31);
		}
	}
	if (d->moved || s->clock - d->idleClock > LONGEST) {
		d->idleCpu = now, d->writesWas = d->writes, d->idleClock = s->clock, d->moved = false;
	}
}

void drive81Run(struct Drive81* d, uint64_t cycles, bool looks) {
	// (When a look and a move are, in halves of a cycle: drive.c)
	enum { DRIVE_LOOKS = 7, DRIVE_MOVES = 8, COMPUTER_LOOKED = 1, HALF = 30 };
	struct Drive81State* const s = d->s;
	int64_t ahead = (int64_t) s->part + (int64_t) (cycles * d->ratio);
	while (ahead > 0) {
		if (ahead < (int64_t) (DRIVE_MOVES + COMPUTER_LOOKED) << HALF) {
			enum BusPart const part = busPart(d);
			if (part && ahead < (int64_t) (part == LOOKS ? DRIVE_LOOKS : looks ? DRIVE_MOVES + COMPUTER_LOOKED : DRIVE_MOVES) << HALF) {
				break;
			}
		}
		uint64_t const before = s->clock;
		smallStep(d, &s->cpu);
		ahead -= (int64_t) ((s->clock - before) << 31);
		if (ahead > (int64_t) 256 << 31) {
			skipRounds(d, &ahead);
		}
	}
	s->part = (uint64_t) ahead;
	// (What it has sent is the computer's to see now)
	ciaCatchUp(s);
	ciaPlan(s);
}

void drive81Flush(struct Drive81* d) {
	wdSync(d);
	ciaCatchUp(d->s);
	ciaPlan(d->s);
}

void drive81Loaded(struct Drive81* d) {
	struct Drive81State* const s = d->s;
	struct Wd179xDrives const has = drives(d);
	smallLoaded(&s->cpu);
	s->motor = s->motor != 0, s->side &= 1, s->changed = s->changed != 0, s->sends = s->sends != 0;
	s->edgeCount = s->edgeCount <= sizeof(s->edges) ? s->edgeCount : 0;
	// Times a crafted state has wrong
	s->clock = s->clock > UINT64_MAX >> 12 ? 0 : s->clock;
	s->ciaAt = s->ciaAt > s->clock || s->clock - s->ciaAt > 0x1000000 ? s->clock : s->ciaAt;
	s->wdAt = s->wdAt > s->clock || s->clock - s->wdAt > 0x1000000 ? s->clock : s->wdAt;
	int64_t const part = (int64_t) s->part;
	s->part = part > (int64_t) 64 << 32 || part < -((int64_t) 64 << 32) ? 0 : s->part;
	wd179xLoaded(&s->wd, &has);
	ciaPlan(s);
	d->moved = true;
}
