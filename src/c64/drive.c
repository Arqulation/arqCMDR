/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "drive.h"

#include <string.h>

enum { TURN = 3200000, NS_NUMBER = 125, NS_OVER = 2 };  // a turn in 16ths of a microsecond, and a 16th in nanoseconds: 62.5
enum { OUT_MOST = 512 * 8, SWAP = 300000 };
// The second 6522's port B
enum { STEPS = 3, MOTOR = 4, LIGHT = 8, UNLOCKED = 0x10, SPEED_SHIFT = 5, NO_SYNC = 0x80 };
// Where the DOS formats a track
enum { FORMAT = 0xFAC7, FORMAT_ENDS = 0xFE00 };
#define NEVER UINT64_MAX

// --- The 6522s

static uint8_t serialIn(const struct Drive* d);
static uint8_t diskIn(const struct Drive* d);
static uint8_t headIn(const struct Drive* d) { return (uint8_t) d->s.shift; }
static void diskOut(struct Drive* d, uint8_t v);
static void writeLine(struct Drive* d, unsigned level);

#define M6522_NAME(x) viaSerial##x
#define M6522_BUS struct Drive
#define M6522_PORT_B_IN(d) serialIn(d)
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

#define M6522_NAME(x) viaDisk##x
#define M6522_BUS struct Drive
#define M6522_PORT_A_IN(d) headIn(d)
#define M6522_PORT_B_IN(d) diskIn(d)
#define M6522_PORT_B_OUT(d, v, at) diskOut(d, v)
#define M6522_CB2_OUT(d, l, at) writeLine(d, l)
#include "m6522.inc"

static void viaPlan(struct Drive* d) {
	struct DriveState* const s = &d->s;
	int const a = viaSerialNextEvent(&s->via[0]), b = viaDiskNextEvent(&s->via[1]);
	s->viaDue = s->viaAt + (uint64_t) (a < b ? a : b);
	s->cpu.irq = (uint8_t) (viaSerialIrq(&s->via[0]) | viaDiskIrq(&s->via[1]) << 1);
}

static void viaSync(struct Drive* d) {
	struct DriveState* const s = &d->s;
	int const n = (int) (s->clock - s->viaAt);
	s->viaAt = s->clock;
	if (n > 0) {
		viaSerialRun(d, &s->via[0], n);
		viaDiskRun(d, &s->via[1], n);
	}
}

// --- The serial bus. Every output goes through an inverter: a 1, or a line that's an input, pulls low.

uint8_t drivePulls(const struct Drive* d) {
	if (!d->rom) {
		return 0;
	}
	uint8_t const b = viaSerialOutB(&d->s.via[0]);
	// (ATN pulls DATA low by itself, until the drive's answer, bit 4, is the same as it)
	bool const atn = d->s.lines & SERIAL_ATN, answer = b >> 4 & 1;
	return (uint8_t) ((b & 8 ? SERIAL_CLOCK : 0) | (b & 2 || atn != answer ? SERIAL_DATA : 0));
}

static uint8_t serialIn(const struct Drive* d) {
	uint8_t const low = d->s.lines | drivePulls(d);
	return (uint8_t) (0x1A | (low & SERIAL_DATA ? 1 : 0) | (low & SERIAL_CLOCK ? 4 : 0) | (low & SERIAL_ATN ? 0x80 : 0));
}

void driveLines(struct Drive* d, uint8_t low) {
	struct DriveState* const s = &d->s;
	if (s->lines != low) {
		viaSync(d);
		d->idle.moved = true;
		s->lines = low;
		viaSerialInCa1(d, &s->via[0], low & SERIAL_ATN);
		viaPlan(d);
	}
}

// --- The disk

static uint32_t cellTicks(const struct DriveState* s) { return 4u * (16 - s->speed); }

static bool synced(const struct DriveState* s) { return !s->writes && (s->shift & 0x3FF) == 0x3FF; }

static uint8_t diskIn(const struct Drive* d) {
	// (The originals of many games have no notch, and one starts formatting its own to see that it can't. Others save on theirs, and an
	// image doesn't tell: so an original's is covered just for the DOS's format)
	bool const formats = d->s.cpu.pc >= FORMAT && d->s.cpu.pc < FORMAT_ENDS;
	bool const locked = d->s.clock < d->s.swapEnds || (d->disk && (d->locked || (formats && arqDiskSurface(d->disk))));
	return (uint8_t) (0x6F | (locked ? 0 : UNLOCKED) | (synced(&d->s) ? 0 : NO_SYNC));
}

// Finds when the surface next turns over
static void nextFlux(struct Drive* d) {
	struct DriveState* const s = &d->s;
	s->flux = 0;
	for (unsigned n = 0; n < 64 && !s->flux; n++) {
		uint32_t ends;
		uint32_t const cell = s->at.cell;
		s->flux = (uint8_t) arqDiskNext(d->track, &s->at, &ends);
		s->fluxAt = s->turnAt + (uint64_t) ends * NS_OVER / NS_NUMBER;
		// (Noise comes at any time in its cell, and what follows it is then read a cell sooner or later)
		if (s->flux && d->track->weak && d->track->weak[cell >> 3] >> (~cell & 7) & 1) {
			s->fluxAt -= (uint64_t) cellTicks(s) * (s->at.random >> 20 & 15) / 16;
		}
		if (ends == ARQ_DISK_TURN) {
			s->turnAt += TURN;
		}
	}
}

// Puts the head over what's passing now
static void seek(struct Drive* d) {
	struct DriveState* const s = &d->s;
	if (!d->disk) {
		s->fluxAt = NEVER;
		return;
	}
	d->track = arqDiskTrack(d->disk, s->half, 0);
	// (turnAt is the next turn's once its last cell has been read)
	uint64_t const into = (s->diskAt + TURN - s->turnAt % TURN) % TURN;
	s->turnAt = s->diskAt >= into ? s->diskAt - into : 0;
	arqDiskSeek(d->track, &s->at, (uint32_t) (into * NS_NUMBER / NS_OVER));
	nextFlux(d);
}

void driveFlush(struct Drive* d) {
	struct DriveState* const s = &d->s;
	if (s->outBits && d->disk && !d->locked) {
		uint32_t const from = (uint32_t) ((s->outFrom + TURN - s->turnAt % TURN) % TURN);
		uint32_t const length = s->outBits * cellTicks(s);
		arqDiskWrite(d->disk, s->half, 0, (uint32_t) ((uint64_t) from * NS_NUMBER / NS_OVER), s->out, s->outBits,
			(uint32_t) ((uint64_t) length * NS_NUMBER / NS_OVER));
		d->track = arqDiskTrack(d->disk, s->half, 0);
	}
	s->outBits = 0;
	memset(s->out, 0, sizeof(s->out));
	// The chips are left behind for as long as nothing comes of it. A state has them at the same time as the rest
	if (d->rom) {
		viaSync(d);
		viaPlan(d);
	}
}

// A byte is whole: the 6502's overflow flag is set through its SO pin while CA2 lets that through, and CA1 falls
static void byteReady(struct Drive* d) {
	struct DriveState* const s = &d->s;
	if (viaDiskOutCa2(&s->via[1])) {
		s->cpu.p |= FLAG_V;
	}
	viaSync(d);
	viaDiskInCa1(d, &s->via[1], 0);
	viaDiskInCa1(d, &s->via[1], 1);
	viaPlan(d);
}

// A counter that every flux sets back runs at four counts a cell. Each fourth, from the second on, takes a bit in: a 1 when that's
// the first since the flux, or the fourth, as the counter has gone round.
static void bitIn(struct Drive* d) {
	struct DriveState* const s = &d->s;
	s->shift = (uint16_t) ((s->shift << 1 | !s->since) & 0x3FF);
	s->since = (s->since + 1) & 3;
	if (synced(s)) {
		s->bits = 0;
	} else if (++s->bits >= 8) {
		s->bits = 0;
		byteReady(d);
	}
}

static void bitOut(struct Drive* d) {
	struct DriveState* const s = &d->s;
	if (!s->outBits) {
		s->outFrom = s->bitAt;
	}
	s->out[s->outBits >> 3] |= (uint8_t) ((s->going >> 7) << (~s->outBits & 7));
	s->going = (uint8_t) (s->going << 1);
	s->shift = (uint16_t) (s->shift << 1 & 0x3FF);
	if (++s->outBits == OUT_MOST) {
		driveFlush(d);
	}
	if (++s->bits >= 8) {
		s->bits = 0;
		s->going = viaDiskOutA(&s->via[1]);
		byteReady(d);
	}
}

static __attribute__((noinline)) void diskRun(struct Drive* d, uint64_t until) {
	struct DriveState* const s = &d->s;
	if (s->motor) {
		for (;;) {
			bool const flux = !s->writes && s->fluxAt <= s->bitAt;
			uint64_t const next = flux ? s->fluxAt : s->bitAt;
			if (next > until) {
				break;
			}
			s->diskAt = next;
			if (flux) {
				if (s->flux && s->fluxAt >= s->settles) {
					s->since = 0;
					s->bitAt = s->fluxAt + cellTicks(s) / 2;
				}
				nextFlux(d);
			} else {
				if (s->writes) {
					bitOut(d);
				} else {
					bitIn(d);
				}
				s->bitAt += cellTicks(s);
			}
		}
	} else {
		// (It stands still: all of its times go on with the clock)
		uint64_t const by = until - s->diskAt;
		s->turnAt += by;
		s->bitAt += by;
		s->outFrom += by;
		s->fluxAt = s->fluxAt == NEVER ? NEVER : s->fluxAt + by;
	}
	s->diskAt = until;
}

static uint64_t diskDue(const struct DriveState* s) {
	return !s->motor ? NEVER : !s->writes && s->fluxAt < s->bitAt ? s->fluxAt : s->bitAt;
}

// (Both are called with the disk run up to now: a write to the 6522 does that first)
static void diskOut(struct Drive* d, uint8_t v) {
	struct DriveState* const s = &d->s;
	uint8_t const speed = v >> SPEED_SHIFT & 3, motor = (v & MOTOR) != 0;
	if (speed != s->speed) {
		driveFlush(d);
		s->speed = speed;
	}
	s->motor = motor;
	// (The stepper motor's four coils hold the head at every fourth half track, and pull it there from one beside)
	uint8_t const coils = v & STEPS;
	if (motor && coils != s->coils) {
		// (The head has weight: coils that change again within half a millisecond haven't moved it, only shaken it, and it's late for the next
		// sector. The DOS holds each for 15, and games' loaders for 2 or more)
		enum { QUICK = 1000, LATE = 10000 };
		driveFlush(d);
		if (s->stepped && s->clock - s->stepped < QUICK) {
			s->half = (uint8_t) (s->half - s->moved);
			s->settles = (s->clock + LATE) << 4;
		}
		unsigned const by = (coils - s->half) & STEPS;
		s->moved = by == 1 && s->half < ARQ_DISK_CYLINDERS - 1 ? 1 : by == 3 && s->half > 0 ? -1 : 0;
		s->half = (uint8_t) (s->half + s->moved);
		s->stepped = s->clock;
		s->coils = coils;
		seek(d);
	}
}

static void writeLine(struct Drive* d, unsigned level) {
	struct DriveState* const s = &d->s;
	if (s->writes != !level) {
		driveFlush(d);
		s->writes = !level;
		if (s->writes) {
			s->going = viaDiskOutA(&s->via[1]);
		} else {
			seek(d);
		}
	}
}

// --- The CPU's bus

// Each byte of the RAM's part in a sum that tells whether it's all as it was
static inline uint64_t mixed(unsigned a) { return (a * 2 + 1) * UINT64_C(0x9E3779B97F4A7C15) ^ UINT64_C(0xC2B2AE3D27D4EB4F) << (a & 7); }

static inline void cycle(struct Drive* d) {
	struct DriveState* const s = &d->s;
	s->clock++;
	if (diskDue(s) <= s->clock << 4) {
		diskRun(d, s->clock << 4);
	}
	if (s->clock >= s->viaDue) {
		viaSync(d);
		viaPlan(d);
	}
}

static uint8_t driveRead(struct Drive* d, unsigned a) {
	struct DriveState* const s = &d->s;
	cycle(d);
	if (a & 0x8000) {
		return s->bus = d->rom[a & 0x3FFF];
	}
	if (!(a & 0x1800)) {
		return s->bus = s->ram[a & 0x7FF];
	}
	if ((a & 0x1800) == 0x1800) {
		// (A port with nothing to tell of the time reads the same again; anything else may not)
		d->idle.moved |= (a & 15) != 0 || (a & 0x400 && (s->motor || s->clock < s->swapEnds));
		viaSync(d);
		s->bus = a & 0x400 ? viaDiskRead(d, &s->via[1], a & 15) : viaSerialRead(d, &s->via[0], a & 15);
		viaPlan(d);
	}
	return s->bus;
}

static void driveWrite(struct Drive* d, unsigned a, uint8_t v) {
	struct DriveState* const s = &d->s;
	cycle(d);
	s->bus = v;
	if (a & 0x8000) {
		return;
	}
	if (!(a & 0x1800)) {
		uint8_t* const at = &s->ram[a & 0x7FF];
		d->idle.ram += (uint64_t) (v - *at) * mixed(a & 0x7FF);
		*at = v;
	} else if ((a & 0x1800) == 0x1800) {
		viaSync(d);
		struct M6522 const was = s->via[a >> 10 & 1];
		if (a & 0x400) {
			diskRun(d, s->clock << 4);
			viaDiskWrite(d, &s->via[1], a & 15, v);
		} else {
			viaSerialWrite(d, &s->via[0], a & 15, v);
		}
		// (DOS puts its light's port as it is time and again)
		d->idle.moved |= (a & 15) != 0 || memcmp(&was, &s->via[a >> 10 & 1], sizeof(was)) != 0;
		viaPlan(d);
	}
}

#define M6502_NAME(x) dos##x
#define M6502_BUS struct Drive
#define M6502_RD(d, a) driveRead(d, a)
#define M6502_WR(d, a, v) driveWrite(d, a, v)
#define M6502_CMOS 0
#include "m6502.inc"

// --- The drive

void driveReset(struct Drive* d) {
	struct DriveState* const s = &d->s;
	if (!d->rom) {
		return;
	}
	driveFlush(d);
	viaSerialReset(d, &s->via[0]);
	viaDiskReset(d, &s->via[1]);
	viaPlan(d);
	dosReset(d, &s->cpu);
}

void drivePower(struct Drive* d, double computerHz) {
	struct DriveState* const s = &d->s;
	memset(s, 0, sizeof(*s));
	d->idle = (struct DriveIdle) { .moved = true };
	d->ratio = (uint64_t) (1000000 / computerHz * 4294967296.0);
	s->at.random = 0x1541;
	// (Track 17, where the last disk may have left it. The reset turns the motor on for a moment, with other coils: from track 18 the head would
	// go to 19, and DOS takes the disk's ID from where it is. A disk can have another there)
	s->half = 32;
	s->coils = 32 & STEPS;
	s->bitAt = 32;
	s->bus = 0xFF;
	viaSerialPower(&s->via[0]);
	viaDiskPower(&s->via[1]);
	seek(d);
	driveReset(d);
}

void driveDisk(struct Drive* d, struct ArqDisk* disk) {
	struct DriveState* const s = &d->s;
	driveFlush(d);
	d->disk = disk;
	s->swapEnds = s->clock + SWAP;
	seek(d);
}

static uint8_t peek(const struct Drive* d, unsigned a) {
	return a & 0x8000 ? d->rom[a & 0x3FFF] : a & 0x1800 ? 0 : d->s.ram[a & 0x7FF];
}

// The next instruction's part on the serial bus, in its fourth cycle: none, a look at the lines, or a move of them
enum BusPart { NO_PART, LOOKS, MOVES };

static enum BusPart busPart(const struct Drive* d) {
	unsigned const pc = d->s.cpu.pc;
	if ((peek(d, pc + 2) & 0x9C) != 0x18) {
		return NO_PART;
	}
	uint8_t const op = peek(d, pc);
	return op == 0x8D || op == 0x8E || op == 0x8C ? MOVES : LOOKS;
}

// When that is, in halves of a cycle: a look is in the middle of the fourth, and lines move at its end. The computer's look is in the
// middle of its last cycle too. (With these times a program that measures the delay between the two computers, VICE's iec-bus-delay,
// says 2.94 microseconds where real drives gave its author 2.72 to 3.01.)
enum { DRIVE_LOOKS = 7, DRIVE_MOVES = 8, COMPUTER_LOOKED = 1 };

// The drive spends most of its time waiting. Where its program comes back to an instruction with the registers and the RAM as they were the
// last time, and in between has only looked at what stays the same, it goes round like that until a 6522 or the computer does something:
// all the whole rounds before that are taken at once. The cycles are the same ones, so nothing can tell.
#ifndef DRIVE_WHOLE  // (defined to check that they are the same)
static void skipRounds(struct Drive* d, int64_t* ahead) {
	enum { LONGEST = 4000, SHORTEST = 64 };
	struct DriveState* const s = &d->s;
	struct DriveIdle* const i = &d->idle;
	const struct M6502* const c = &s->cpu;
	uint64_t const now = (uint64_t) c->pc << 40 | (uint64_t) c->a << 32 | (uint32_t) c->x << 24 | (uint32_t) c->y << 16 | (uint32_t) c->s << 8 | c->p;
	uint64_t const round = s->clock - i->clock;
	// (An interrupt a 6522 has just asked for comes first)
	if (!i->moved && now == i->cpu && i->ram == i->ramWas && round && !s->motor && !c->irq && !c->intNow && !c->intPrev) {
		// (Not up to the end: what happens there is for the CPU to come to in its own time)
		uint64_t const due = s->viaDue > s->clock ? s->viaDue - s->clock : 0, mine = *ahead > 0 ? (uint64_t) *ahead >> 32 : 0;
		uint64_t const room = due < mine ? due : mine;
		if (room > round + SHORTEST) {
			uint64_t const by = (room - SHORTEST) / round * round;
			s->clock += by;
			i->clock = s->clock;
			*ahead -= (int64_t) (by << 32);
		}
	}
	// (The place to come back to is where it was when something last changed, or a later one when nothing has come of that)
	if (i->moved || s->clock - i->clock > LONGEST) {
		i->cpu = now, i->ramWas = i->ram, i->clock = s->clock, i->moved = false;
	}
}
#else
static void skipRounds(struct Drive* d, int64_t* ahead) { (void) d, (void) ahead; }
#endif

// The drive is run up to each time the computer looks at the bus or changes it. An instruction that would do its own part after that waits.
void driveRun(struct Drive* d, uint64_t cycles, bool looks) {
	struct DriveState* const s = &d->s;
	if (!d->rom) {
		return;
	}
	// (part is how far the computer is ahead of the drive's clock, so it can be a few of the drive's cycles below 0)
	int64_t ahead = (int64_t) s->part + (int64_t) (cycles * d->ratio);
	while (ahead > 0) {
		if (ahead < (int64_t) (DRIVE_MOVES + COMPUTER_LOOKED) << 31) {
			enum BusPart const part = busPart(d);
			if (part && ahead < (int64_t) (part == LOOKS ? DRIVE_LOOKS : looks ? DRIVE_MOVES + COMPUTER_LOOKED : DRIVE_MOVES) << 31) {
				break;
			}
		}
		uint64_t const before = s->clock;
#ifdef DRIVE_TRACE
		DRIVE_TRACE(d);
#endif
		dosStep(d, &s->cpu);
		ahead -= (int64_t) ((s->clock - before) << 32);
		if (!s->motor && ahead > (int64_t) 256 << 32) {
			skipRounds(d, &ahead);
		}
	}
	s->part = (uint64_t) ahead;
}

bool driveLight(const struct Drive* d) { return d->rom && viaDiskOutB(&d->s.via[1]) & LIGHT; }

void driveLoaded(struct Drive* d) {
	struct DriveState* const s = &d->s;
	dosLoaded(&s->cpu);
	d->idle.moved = true;
	viaSerialLoaded(&s->via[0]);
	viaDiskLoaded(&s->via[1]);
	s->half = s->half < ARQ_DISK_CYLINDERS ? s->half : ARQ_DISK_CYLINDERS - 1;
	s->speed &= 3, s->since &= 3, s->bits &= 7, s->shift &= 0x3FF;
	s->motor = s->motor != 0, s->writes = s->writes != 0, s->flux = s->flux != 0;
	s->outBits = s->outBits < OUT_MOST ? s->outBits : 0;
	// Times a crafted state has wrong
	if (s->clock > UINT64_MAX >> 8) {
		s->clock = 0;
	}
	uint64_t const now = s->clock << 4;
	// (The VIAs are left behind until one next does something, and as the drive tests its memory at power that's long)
	enum { OVER = 0x100 };
	int const serial = viaSerialNextEvent(&s->via[0]), disk = viaDiskNextEvent(&s->via[1]);
	if (s->viaAt > s->clock || s->clock - s->viaAt > (uint64_t) (serial < disk ? serial : disk) + OVER) {
		s->viaAt = s->clock;
	}
	if (s->diskAt > now || (s->motor && now - s->diskAt > TURN)) {
		s->diskAt = now;
	}
	if (s->bitAt > s->diskAt + 64 || s->bitAt + 64 < s->diskAt) {
		s->bitAt = s->diskAt + 64;
	}
	if (s->turnAt > s->diskAt + TURN + 64) {
		s->turnAt = s->diskAt;
	} else if (s->turnAt + 2 * TURN < s->diskAt) {
		s->turnAt += (s->diskAt - s->turnAt) / TURN * TURN;  // (a long write leaves it behind, and only where in a turn that was counts)
	}
	if (s->swapEnds > s->clock + SWAP) {
		s->swapEnds = 0;
	}
	if (s->stepped > s->clock) {
		s->stepped = 0;
	}
	s->coils &= STEPS;
	if (s->moved < -1 || s->moved > 1 || s->half < s->moved || s->half - s->moved >= ARQ_DISK_CYLINDERS) {
		s->moved = 0;
	}
	if (s->settles > now + 0x40000) {
		s->settles = 0;
	}
	int64_t const part = (int64_t) s->part;
	if (part > (int64_t) 8 << 32 || part < -((int64_t) 16 << 32)) {
		s->part = 0;
	}
	if (d->disk) {
		d->track = arqDiskTrack(d->disk, s->half, 0);
		arqDiskLoaded(d->track, &s->at);
		// (A write leaves the surface's next turn behind, and its end looks for that anew)
		if (!s->writes && (s->fluxAt > s->diskAt + 0x10000 || s->fluxAt + 64 < s->diskAt)) {
			seek(d);
		}
	} else {
		s->fluxAt = NEVER;
	}
	viaPlan(d);
}
