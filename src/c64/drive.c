/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#if DRIVE_IS_1571
#include "drive71.h"
#elif DRIVE_IS_2031
#include "drive31.h"
#else
#include "drive.h"
#endif

#include <string.h>

enum { TURN = 3200000, NS_NUMBER = 125, NS_OVER = 2 };  // a turn in 16ths of a microsecond, and a 16th in nanoseconds: 62.5
enum { OUT_MOST = 512 * 8, SWAP = 300000 };
// The second 6522's port B
enum { STEPS = 3, MOTOR = 4, LIGHT = 8, UNLOCKED = 0x10, SPEED_SHIFT = 5, NO_SYNC = 0x80 };
// Where the DOS formats a track
enum { FORMAT = 0xFAC7, FORMAT_ENDS = 0xFE00 };
#define NEVER UINT64_MAX

// The time in microseconds and in 16ths of one, and how many 2^-32ths of one a cycle is, as a shift
#if DRIVE_IS_1571
enum { TWO_SIDES = 1, ROM_MASK = 0x7FFF, DIRECTION = 2, SIDE = 4, FAST = 0x20 };
enum { FIRST_TRACK = 1, NO_BYTE = 0x80, CIA_SERIAL_OUT = 0x40 };
#define MICROS(s) ((s)->time >> 1)
#define TICKS(s) ((s)->time << 3)
#define CYCLE_SHIFT(s) ((s)->fast ? 31 : 32)
#define HEAD(s) ((s)->side)
static uint8_t sensesIn(const struct Drive* d);
static void sensesOut(struct Drive* d, uint8_t v);
#else
enum { TWO_SIDES = 0, ROM_MASK = 0x3FFF };
#define MICROS(s) ((s)->clock)
#define TICKS(s) ((s)->clock << 4)
#define CYCLE_SHIFT(s) 32
#define HEAD(s) 0
#endif

// --- The 6522s

static uint8_t serialIn(const struct Drive* d);
#if DRIVE_IS_2031
static uint8_t dataIn(const struct Drive* d) { return (uint8_t) ~d->s.data; }
#endif
static uint8_t diskIn(const struct Drive* d);
static uint8_t headIn(const struct Drive* d) { return (uint8_t) d->s.shift; }
static void diskOut(struct Drive* d, uint8_t v);
static void writeLine(struct Drive* d, unsigned level);

#define M6522_NAME(x) viaSerial##x
#define M6522_BUS struct Drive
#define M6522_PORT_B_IN(d) serialIn(d)
#if DRIVE_IS_1571
#define M6522_PORT_A_IN(d) sensesIn(d)
#define M6522_PORT_A_OUT(d, v, at) sensesOut(d, v)
#elif DRIVE_IS_2031
#define M6522_PORT_A_IN(d) dataIn(d)
#endif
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

#if DRIVE_IS_1571
// While its serial port sends, each change of the clock's line is noted
static void ciaCatchUp(struct DriveState* s) {
	uint64_t left = s->clock - s->ciaAt;
	s->ciaAt = s->clock;
	if (!(s->sends && s->cia.cra & CIA_SERIAL_OUT)) {
		ciaRun(&s->cia, (uint32_t) left);
		return;
	}
	for (; left; left--) {
		uint8_t const was = s->cia.cntOut;
		ciaRun(&s->cia, 1);
		if (s->cia.cntOut != was && s->edgeCount < sizeof(s->edges)) {
			s->edges[s->edgeCount++] = (uint8_t) ((s->cia.cntOut ? FAST_CLOCK : 0) | (s->cia.spOut ? FAST_DATA : 0));
		}
	}
}
#endif

#if DRIVE_IS_1571
// The CIA is left behind until it's looked at or due
static void ciaPlan(struct Drive* d) {
	uint32_t const next = ciaNext(&d->s.cia);
	d->ciaDue = next == UINT32_MAX ? UINT64_MAX : d->s.ciaAt + next;
}

static void ciaSync(struct Drive* d) {
	ciaCatchUp(&d->s);
	ciaPlan(d);
}
#endif

static void viaPlan(struct Drive* d) {
	struct DriveState* const s = &d->s;
	int const a = viaSerialNextEvent(&s->via[0]), b = viaDiskNextEvent(&s->via[1]);
	s->viaDue = s->viaAt + (uint64_t) (a < b ? a : b);
	s->cpu.irq = (uint8_t) (viaSerialIrq(&s->via[0]) | viaDiskIrq(&s->via[1]) << 1);
#if DRIVE_IS_1571
	s->viaDue = d->ciaDue < s->viaDue ? d->ciaDue : s->viaDue;
	s->cpu.irq |= (uint8_t) (s->cia.irq << 2);
#endif
}

static void viaSync(struct Drive* d) {
	struct DriveState* const s = &d->s;
	int const n = (int) (s->clock - s->viaAt);
	s->viaAt = s->clock;
#if DRIVE_IS_1571
	if (s->sends || s->clock >= d->ciaDue) {
		ciaSync(d);
	}
#endif
	if (n > 0) {
		viaSerialRun(d, &s->via[0], n);
		viaDiskRun(d, &s->via[1], n);
	}
}

#if DRIVE_IS_2031
// --- The PET's bus. The lines go in and out as they are, but for ATN, which is turned over. Which bit is which is from how the DOS uses them: it drives
// 0, 1, 2 and 4 to listen, and 0, 3, 4 and 6 to talk. (Bit 4 turns the bus's amplifiers round, which the directions say as well.)

enum { B_ANSWER = 1, B_NRFD = 2, B_NDAC = 4, B_EOI = 8, B_DAV = 0x40, B_ATN = 0x80 };

uint8_t drivePulls(const struct Drive* d) {
	if (!d->rom) {
		return 0;
	}
	uint8_t const b = viaSerialOutB(&d->s.via[0]);
	// (As on the 1541, ATN is answered by itself, until the DOS's own answer is the same as it)
	bool const waits = ((d->s.lines & IEEE_ATN) != 0) != ((b & B_ANSWER) != 0);
	return (uint8_t) ((b & B_NRFD && !waits ? 0 : IEEE_NRFD) | (b & B_NDAC && !waits ? 0 : IEEE_NDAC) | (b & B_EOI ? 0 : IEEE_EOI) | (b & B_DAV ? 0 : IEEE_DAV));
}

uint8_t driveTalks(const struct Drive* d) { return d->rom ? (uint8_t) ~viaSerialOutA(&d->s.via[0]) : 0; }

static uint8_t serialIn(const struct Drive* d) {
	uint8_t const low = d->s.lines | drivePulls(d);
	// (Bit 0 is an output but as the DOS starts, which takes the drive's number from there: low is an even one, so it's 8)
	return (uint8_t) (0x30 | (low & IEEE_NRFD ? 0 : B_NRFD) | (low & IEEE_NDAC ? 0 : B_NDAC) | (low & IEEE_EOI ? 0 : B_EOI) | (low & IEEE_DAV ? 0 : B_DAV) |
		(low & IEEE_ATN ? B_ATN : 0));
}

void driveLines(struct Drive* d, uint8_t low, uint8_t data) {
	struct DriveState* const s = &d->s;
	if (s->lines != low || s->data != data) {
		viaSync(d);
		d->idle.moved = true;
		s->lines = low, s->data = data;
		viaSerialInCa1(d, &s->via[0], low & IEEE_ATN);
		viaPlan(d);
	}
}
#else
// --- The serial bus. Every output goes through an inverter: a 1, or a line that's an input, pulls low.

uint8_t drivePulls(const struct Drive* d) {
#if DRIVE_IS_1571
	if (d->s.isSmall) {
		return drive81Pulls(&d->small);
	}
#endif
	if (!d->rom) {
		return 0;
	}
	uint8_t const b = viaSerialOutB(&d->s.via[0]);
	// (ATN pulls DATA low by itself, until the drive's answer, bit 4, is the same as it)
	bool const atn = d->s.lines & SERIAL_ATN, answer = b >> 4 & 1;
	bool data = b & 2 || atn != answer;
#if DRIVE_IS_1571
	data |= d->s.sends && d->s.cia.cra & CIA_SERIAL_OUT && !d->s.cia.spOut;
#endif
	return (uint8_t) ((b & 8 ? SERIAL_CLOCK : 0) | (data ? SERIAL_DATA : 0));
}

static uint8_t serialIn(const struct Drive* d) {
	uint8_t const low = d->s.lines | drivePulls(d);
	return (uint8_t) (0x1A | (low & SERIAL_DATA ? 1 : 0) | (low & SERIAL_CLOCK ? 4 : 0) | (low & SERIAL_ATN ? 0x80 : 0));
}

void driveLines(struct Drive* d, uint8_t low) {
#if DRIVE_IS_1571
	if (d->s.isSmall) {
		drive81Lines(&d->small, low);
		return;
	}
#endif
	struct DriveState* const s = &d->s;
	if (s->lines != low) {
		viaSync(d);
		d->idle.moved = true;
		s->lines = low;
		viaSerialInCa1(d, &s->via[0], low & SERIAL_ATN);
		viaPlan(d);
	}
}
#endif

#if DRIVE_IS_1571
void driveFast(struct Drive* d, const uint8_t* edges, unsigned count) {
	if (d->s.isSmall) {
		drive81Fast(&d->small, edges, count);
		return;
	}
	struct DriveState* const s = &d->s;
	if (!d->rom || s->sends || !count) {
		return;
	}
	viaSync(d);
	ciaSync(d);
	for (unsigned n = 0; n < count; n++) {
		ciaSp(&s->cia, edges[n] & FAST_DATA);
		ciaCnt(&s->cia, edges[n] & FAST_CLOCK);
	}
	d->idle.moved = true;
	ciaPlan(d);
	viaPlan(d);
}

unsigned driveEdges(struct Drive* d, uint8_t out[64]) {
	if (d->s.isSmall) {
		return drive81Edges(&d->small, out);
	}
	struct DriveState* const s = &d->s;
	unsigned const count = s->edgeCount;
	memcpy(out, s->edges, count);
	s->edgeCount = 0;
	return count;
}

// Port A of the serial bus's 6522: the sensor of the first track, which pulls its line low there, and the line that a byte from the disk pulls low
static uint8_t sensesIn(const struct Drive* d) {
	return (uint8_t) (0xFF & ~(d->s.half ? 0 : FIRST_TRACK) & ~(d->s.byteWaits ? NO_BYTE : 0));
}
#endif

// --- The disk

static uint32_t cellTicks(const struct DriveState* s) { return 4u * (16 - s->speed); }

static bool synced(const struct DriveState* s) { return !s->writes && (s->shift & 0x3FF) == 0x3FF; }

static uint8_t diskIn(const struct Drive* d) {
	// (The originals of many games have no notch, and one starts formatting its own to see that it can't. Others save on theirs, and an
	// image doesn't tell: so an original's is covered just for the DOS's format)
	bool const formats = d->s.cpu.pc >= FORMAT && d->s.cpu.pc < FORMAT_ENDS;
	bool const locked = MICROS(&d->s) < d->s.swapEnds || (d->disk && (d->locked || (formats && !TWO_SIDES && arqDiskSurface(d->disk))));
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
	d->track = arqDiskTrack(d->disk, s->half, HEAD(s));
	// (turnAt is the next turn's once its last cell has been read)
	uint64_t const into = (s->diskAt + TURN - s->turnAt % TURN) % TURN;
	s->turnAt = s->diskAt >= into ? s->diskAt - into : 0;
	arqDiskSeek(d->track, &s->at, (uint32_t) (into * NS_NUMBER / NS_OVER));
	nextFlux(d);
}

void driveFlush(struct Drive* d) {
#if DRIVE_IS_1571
	if (d->s.isSmall) {
		drive81Flush(&d->small);
		return;
	}
#endif
	struct DriveState* const s = &d->s;
	if (s->outBits && d->disk && !d->locked) {
		uint32_t const from = (uint32_t) ((s->outFrom + TURN - s->turnAt % TURN) % TURN);
		uint32_t const length = s->outBits * cellTicks(s);
		arqDiskWrite(d->disk, s->half, HEAD(s), (uint32_t) ((uint64_t) from * NS_NUMBER / NS_OVER), s->out, s->outBits,
			(uint32_t) ((uint64_t) length * NS_NUMBER / NS_OVER));
		d->track = arqDiskTrack(d->disk, s->half, HEAD(s));
	}
	s->outBits = 0;
	memset(s->out, 0, sizeof(s->out));
	// The chips are left behind for as long as nothing comes of it. A state has them at the same time as the rest
	if (d->rom) {
		viaSync(d);
#if DRIVE_IS_1571
		ciaSync(d);
#endif
		viaPlan(d);
	}
}

// A byte is whole: the 6502's overflow flag is set through its SO pin while CA2 lets that through, and CA1 falls
static void byteReady(struct Drive* d) {
	struct DriveState* const s = &d->s;
#if DRIVE_IS_1571
	// (At 2 MHz the line stays low until the CPU comes to that 6522, and one more byte doesn't change it)
	if (s->byteWaits) {
		return;
	}
	s->byteWaits = s->fast;
#endif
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

#if DRIVE_IS_1571
// The WD1770 has what it reads and writes only from disks in its own code
static struct Wd179xDrives wdDrives(const struct Drive* d) {
	bool const its = d->disk && arqDiskKind(d->disk) != ARQ_DISK_GCR;
	return (struct Wd179xDrives) { .disk = { its ? d->disk : NULL }, .protect = { d->locked }, .heads = { 2 }, .cylinders = ARQ_DISK_CYLINDERS / 2, .kind = WD179X_1770 };
}
#endif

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
		if (s->stepped && MICROS(s) - s->stepped < QUICK) {
			s->half = (uint8_t) (s->half - s->moved);
			s->settles = TICKS(s) + (LATE << 4);
		}
		unsigned const by = (coils - s->half) & STEPS;
		s->moved = by == 1 && s->half < ARQ_DISK_CYLINDERS - 1 ? 1 : by == 3 && s->half > 0 ? -1 : 0;
		s->half = (uint8_t) (s->half + s->moved);
		s->stepped = MICROS(s);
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

#if DRIVE_IS_1571
static void wdSync(struct Drive* d) {
	struct DriveState* const s = &d->s;
	struct Wd179xDrives const drives = wdDrives(d);
	for (uint64_t left = (s->time - s->wdAt) * 500; left;) {
		uint32_t const part = left < 1000000000 ? (uint32_t) left : 1000000000;
		wd179xRun(&s->wd, &drives, part);
		left -= part;
	}
	s->wdAt = s->time;
	// (Nothing but the CPU moves its head, and the disk turns with the drive's own motor)
	s->wd.cylinder[0] = s->half / 2;
}

static void sensesOut(struct Drive* d, uint8_t v) {
	struct DriveState* const s = &d->s;
	// (An input's line goes high)
	uint8_t const side = v >> 2 & 1, fast = v >> 5 & 1;
	ciaSync(d);
	s->sends = (v & DIRECTION) != 0;
	if (fast != s->fast) {
		s->fast = fast;
		s->byteWaits = 0;
	}
	if (side != s->side) {
		diskRun(d, TICKS(s));
		driveFlush(d);
		wdSync(d);
		s->side = side;
		wd179xSelect(&s->wd, 0, side);
		seek(d);
	}
}
#endif

// --- The CPU's bus

// Each byte of the RAM's part in a sum that tells whether it's all as it was
static inline uint64_t mixed(unsigned a) { return (a * 2 + 1) * UINT64_C(0x9E3779B97F4A7C15) ^ UINT64_C(0xC2B2AE3D27D4EB4F) << (a & 7); }

static inline void cycle(struct Drive* d) {
	struct DriveState* const s = &d->s;
	s->clock++;
#if DRIVE_IS_1571
	s->time += s->fast ? 1 : 2;
#endif
	if (diskDue(s) <= TICKS(s)) {
		diskRun(d, TICKS(s));
	}
	if (s->clock >= s->viaDue) {
		viaSync(d);
		viaPlan(d);
	}
}

#if DRIVE_IS_1571
// The WD1770 from 2000 and the CIA from 4000
static uint8_t moreRead(struct Drive* d, unsigned a) {
	struct DriveState* const s = &d->s;
	d->idle.moved = true;
	if (!(a & 0x4000)) {
		struct Wd179xDrives const drives = wdDrives(d);
		wdSync(d);
		return wd179xRead(&s->wd, &drives, a & 3);
	}
	viaSync(d);
	ciaSync(d);
	uint8_t const v = ciaRead(&s->cia, a & 15);
	ciaPlan(d);
	viaPlan(d);
	return v;
}

static void moreWrite(struct Drive* d, unsigned a, uint8_t v) {
	struct DriveState* const s = &d->s;
	d->idle.moved = true;
	if (!(a & 0x4000)) {
		struct Wd179xDrives const drives = wdDrives(d);
		wdSync(d);
		wd179xWrite(&s->wd, &drives, a & 3, v);
		return;
	}
	viaSync(d);
	ciaSync(d);
	ciaWrite(&s->cia, a & 15, v);
	ciaPlan(d);
	viaPlan(d);
}
#endif

static uint8_t driveRead(struct Drive* d, unsigned a) {
	struct DriveState* const s = &d->s;
	cycle(d);
	if (a & 0x8000) {
		return s->bus = d->rom[a & ROM_MASK];
	}
#if DRIVE_IS_1571
	if (a & 0x6000) {
		return s->bus = moreRead(d, a);
	}
#endif
	if (!(a & 0x1800)) {
		return s->bus = s->ram[a & 0x7FF];
	}
	if ((a & 0x1800) == 0x1800) {
		// (A port with nothing to tell of the time reads the same again; anything else may not)
		d->idle.moved |= (a & 15) != 0 || (a & 0x400 && (s->motor || MICROS(s) < s->swapEnds));
		viaSync(d);
#if DRIVE_IS_1571
		d->idle.moved |= s->motor != 0;
		s->byteWaits = a & 0x400 ? 0 : s->byteWaits;
#endif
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
#if DRIVE_IS_1571
	if (a & 0x6000) {
		moreWrite(d, a, v);
		return;
	}
#endif
	if (!(a & 0x1800)) {
		uint8_t* const at = &s->ram[a & 0x7FF];
		d->idle.ram += (uint64_t) (v - *at) * mixed(a & 0x7FF);
		*at = v;
	} else if ((a & 0x1800) == 0x1800) {
		viaSync(d);
		struct M6522 const was = s->via[a >> 10 & 1];
		if (a & 0x400) {
			diskRun(d, TICKS(s));
#if DRIVE_IS_1571
			s->byteWaits = 0;
#endif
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
#if DRIVE_IS_1571
	if (d->s.isSmall) {
		drive81Reset(&d->small);
		return;
	}
#endif
	struct DriveState* const s = &d->s;
	if (!d->rom) {
		return;
	}
	driveFlush(d);
	viaSerialReset(d, &s->via[0]);
	viaDiskReset(d, &s->via[1]);
#if DRIVE_IS_1571
	struct Wd179xDrives const drives = wdDrives(d);
	ciaReset(&s->cia);
	wd179xReset(&s->wd, &drives);
	wd179xSelect(&s->wd, 0, s->side);
	sensesOut(d, 0xFF);
#endif
	viaPlan(d);
	dosReset(d, &s->cpu);
}

void drivePower(struct Drive* d, double computerHz) {
	struct DriveState* const s = &d->s;
	memset(s, 0, sizeof(*s));
	d->idle = (struct DriveIdle) { .moved = true };
#if DRIVE_IS_1571
	d->hz = computerHz;
	d->small.s = &s->small;
	d->small.disk = d->disk, d->small.locked = d->locked;
	if (d->small.rom && drive81Takes(d->disk)) {
		s->isSmall = 1;
		drive81Power(&d->small, computerHz);
		return;
	}
#endif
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
#if DRIVE_IS_1571
	ciaPower(&s->cia, CIA_6526);
	ciaPlan(d);
#endif
	seek(d);
	driveReset(d);
}

void driveDisk(struct Drive* d, struct ArqDisk* disk) {
	struct DriveState* const s = &d->s;
#if DRIVE_IS_1571
	// (Another kind of disk than the last needs the other drive, which is turned on with it in)
	if (d->small.rom && disk && drive81Takes(disk) != (s->isSmall != 0)) {
		driveFlush(d);
		d->disk = disk;
		drivePower(d, d->hz);
		return;
	}
	if (s->isSmall) {
		d->disk = disk;
		drive81Disk(&d->small, disk);
		return;
	}
#endif
	driveFlush(d);
	d->disk = disk;
	s->swapEnds = MICROS(s) + SWAP;
#if DRIVE_IS_1571
	wd179xChanged(&s->wd);
#endif
	seek(d);
}

static uint8_t peek(const struct Drive* d, unsigned a) {
	return a & 0x8000 ? d->rom[a & ROM_MASK] : a & 0x1800 ? 0 : d->s.ram[a & 0x7FF];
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
		uint64_t const due = s->viaDue > s->clock ? s->viaDue - s->clock : 0, mine = *ahead > 0 ? (uint64_t) *ahead >> CYCLE_SHIFT(s) : 0;
		uint64_t const room = due < mine ? due : mine;
		if (room > round + SHORTEST) {
			uint64_t const by = (room - SHORTEST) / round * round;
			s->clock += by;
			i->clock = s->clock;
			*ahead -= (int64_t) (by << CYCLE_SHIFT(s));
#if DRIVE_IS_1571
			s->time += s->fast ? by : 2 * by;
#endif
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
#if DRIVE_IS_1571
	if (d->s.isSmall) {
		drive81Run(&d->small, cycles, looks);
		d->s.motor = d->s.small.motor;
		return;
	}
#endif
	struct DriveState* const s = &d->s;
	if (!d->rom) {
		return;
	}
	// (part is how far the computer is ahead of the drive's clock, so it can be a few of the drive's cycles below 0)
	int64_t ahead = (int64_t) s->part + (int64_t) (cycles * d->ratio);
	while (ahead > 0) {
		unsigned const half = CYCLE_SHIFT(s) - 1;
		if (ahead < (int64_t) (DRIVE_MOVES + COMPUTER_LOOKED) << half) {
			enum BusPart const part = busPart(d);
			if (part && ahead < (int64_t) (part == LOOKS ? DRIVE_LOOKS : looks ? DRIVE_MOVES + COMPUTER_LOOKED : DRIVE_MOVES) << half) {
				break;
			}
		}
#if DRIVE_IS_1571
		uint64_t const before = s->time;
#else
		uint64_t const before = s->clock;
#endif
#ifdef DRIVE_TRACE
		DRIVE_TRACE(d);
#endif
		dosStep(d, &s->cpu);
#if DRIVE_IS_1571
		ahead -= (int64_t) ((s->time - before) << 31);
#else
		ahead -= (int64_t) ((s->clock - before) << 32);
#endif
		if (!s->motor && ahead > (int64_t) 256 << 32) {
			skipRounds(d, &ahead);
		}
	}
	s->part = (uint64_t) ahead;
}

#if DRIVE_IS_1571
bool driveLight(const struct Drive* d) { return d->s.isSmall ? drive81Light(&d->small) : d->rom && viaDiskOutB(&d->s.via[1]) & LIGHT; }
#else
bool driveLight(const struct Drive* d) { return d->rom && viaDiskOutB(&d->s.via[1]) & LIGHT; }
#endif

void driveLoaded(struct Drive* d) {
	struct DriveState* const s = &d->s;
#if DRIVE_IS_1571
	s->isSmall = s->isSmall && d->small.rom;
	d->small.disk = d->disk, d->small.locked = d->locked;
	if (s->isSmall) {
		drive81Loaded(&d->small);
		s->motor = s->small.motor;
		return;
	}
#endif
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
#if DRIVE_IS_1571
	s->fast = s->fast != 0, s->side &= 1, s->sends = s->sends != 0, s->byteWaits = s->byteWaits && s->fast;
	s->edgeCount = s->edgeCount <= sizeof(s->edges) ? s->edgeCount : 0;
	s->time = s->time > UINT64_MAX >> 8 ? 0 : s->time;
	s->ciaAt = s->ciaAt > s->clock || s->clock - s->ciaAt > 0x1000000 ? s->clock : s->ciaAt;
	s->wdAt = s->wdAt > s->time ? s->time : s->wdAt;
	struct Wd179xDrives const drives = wdDrives(d);
	wd179xLoaded(&s->wd, &drives);
#endif
	uint64_t const now = TICKS(s);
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
	if (s->swapEnds > MICROS(s) + SWAP) {
		s->swapEnds = 0;
	}
	if (s->stepped > MICROS(s)) {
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
		d->track = arqDiskTrack(d->disk, s->half, HEAD(s));
		arqDiskLoaded(d->track, &s->at);
		// (A write leaves the surface's next turn behind, and its end looks for that anew)
		if (!s->writes && (s->fluxAt > s->diskAt + 0x10000 || s->fluxAt + 64 < s->diskAt)) {
			seek(d);
		}
	} else {
		s->fluxAt = NEVER;
	}
#if DRIVE_IS_1571
	ciaPlan(d);
#endif
	viaPlan(d);
}
