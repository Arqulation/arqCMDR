/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef CMDR_DRIVE_H
#define CMDR_DRIVE_H

// Commodore's 1541 disk drive, whole: its own 6502 at 1 MHz with 2 KB of RAM and its 16 KB of DOS, two 6522s, and the head over the
// disk's surface with the counters that make bits of what it hears, from the 1541's service manual ("The Serial Interface" to "Read/Write
// Control Logic").
//
// With DRIVE_IS_1571 it's the 1571 (src/c128/drive71.h): the same with a head on each side, 32 KB of DOS, a clock of 1 or 2 MHz, and a CIA that sends and
// takes whole bytes over the serial bus. That one's from its own service manual.

// With DRIVE_IS_2031 it's the 2031 (src/pet/drive31.h), the same on the PET's IEEE-488 bus: lines are enum Ieee's there, and the data is beside them.

#include "disk.h"
#include "m6502.h"
#include "m6522.h"
#if DRIVE_IS_1571
#include "cia.h"
#include "drive81.h"
#include "wd179x.h"
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef DRIVE_SERIAL
#define DRIVE_SERIAL
enum { DRIVE_ROM_SIZE = 0x4000, DRIVE_1571_ROM_SIZE = 0x8000 };

// The serial bus's lines that something pulls low
enum { SERIAL_ATN = 1, SERIAL_CLOCK = 2, SERIAL_DATA = 4 };
// The same of the PET's bus
enum Ieee { IEEE_ATN = 1, IEEE_DAV = 2, IEEE_NRFD = 4, IEEE_NDAC = 8, IEEE_EOI = 16 };
// The fast clock's line as it was after each time it changed, and what DATA had then
enum { FAST_CLOCK = 1, FAST_DATA = 2 };
#endif

// What a save state keeps: plain bytes, with no pointers. (The disk's changed tracks are kept apart: arqDiskChangesSave.)
struct DriveState {
	struct M6502 cpu;
	struct M6522 via[2];       // the serial bus's, and the disk's
	uint64_t clock;            // its cycles since power
	uint64_t viaAt, viaDue;    // how far they have been run, and when one next does something
	uint64_t diskAt;           // how far the disk has, in 16ths of a cycle, as are all times below
	uint64_t turnAt;           // when the turn it's on began
	uint64_t fluxAt, bitAt;    // when the surface next turns over, and the next bit is made of that
	struct ArqDiskAt at;       // where the head is, past that
	uint64_t part;             // what's left over of the computer's last cycle, in 2^-32 of one of the drive's
	uint64_t swapEnds;         // a disk is on its way past the write protect sensor until then, in cycles
	uint64_t outFrom;          // when the first bit in out began
	uint64_t stepped, settles; // the head's last step, in cycles, and when it hears again after steps too quick for it
	uint32_t outBits;
	uint8_t lines;             // what the computer pulls low
#if DRIVE_IS_2031
	uint8_t data;              // of the data, a 1 for each line it pulls
#endif
	uint8_t half;              // the head's half track
	uint8_t coils;             // the stepper motor's coils, 0 to 3
	int8_t moved;              // the half track the last change of them moved it, -1, 0 or 1
	uint8_t motor, speed, writes;
	uint8_t flux;              // whether there's one at fluxAt, or only more silence
	uint8_t since;             // bits since the last flux, 0 to 3
	uint8_t bits;              // of the byte that comes in or goes out
	uint8_t going;             // the byte that goes out
	uint16_t shift;            // the last ten bits
	uint8_t bus;
	uint8_t out[512];          // bits written and not yet on the disk
	uint8_t ram[0x800];
#if DRIVE_IS_1571
	struct Cia cia;
	struct Wd179x wd;
	uint64_t time;             // in half microseconds since power: clock counts cycles, of which it has one or two in a microsecond
	uint64_t ciaAt;            // how far the CIA has been run, in cycles
	uint64_t wdAt;             // the same for the WD1770, in time
	uint8_t fast;              // it runs at 2 MHz
	uint8_t side;
	uint8_t sends;             // the CIA's serial port drives the bus
	uint8_t byteWaits;         // at 2 MHz: the last byte's line is still low
	uint8_t edges[64], edgeCount;  // what the CIA has sent and the computer has not yet seen (driveEdges)
	uint8_t isSmall;           // a 1581 is connected in its place, for a disk of that one's
	struct Drive81State small;
#endif
};

// Where the drive's program was, to see it come round (drive.c, skipRounds). A save state needs none of it.
struct DriveIdle {
	uint64_t cpu, clock, ram, ramWas;
	bool moved;
};

struct Drive {
	struct DriveState s;
	struct DriveIdle idle;
#if DRIVE_IS_1571
	uint64_t ciaDue;           // when the CIA may ask for an interrupt next, in its cycles
#endif
	const uint8_t* rom;        // DRIVE_ROM_SIZE bytes, or DRIVE_1571_ROM_SIZE; NULL when there's no drive
	struct ArqDisk* disk;      // the caller's, NULL for none
	bool locked;               // the disk's notch is covered
	const struct ArqDiskTrack* track;
#if DRIVE_IS_1571
	struct Drive81 small;      // (with a ROM only if the caller has given it one)
	double hz;
#endif
	uint64_t ratio;            // its microseconds in one of the computer's cycles, times 2^32
};

void drivePower(struct Drive* d, double computerHz);
void driveReset(struct Drive* d);
// Changes the disk, as a person would
void driveDisk(struct Drive* d, struct ArqDisk* disk);
// Runs it through so many of the computer's cycles, to where the computer looks at the bus or else changes it
void driveRun(struct Drive* d, uint64_t cycles, bool looks);
// What the computer pulls low from now on, and what the drive does
#if DRIVE_IS_2031
void driveLines(struct Drive* d, uint8_t low, uint8_t data);
// The data lines the drive pulls low
uint8_t driveTalks(const struct Drive* d);
#else
void driveLines(struct Drive* d, uint8_t low);
#endif
uint8_t drivePulls(const struct Drive* d);
bool driveLight(const struct Drive* d);
#if DRIVE_IS_1571
// The computer's fast serial port has sent this
void driveFast(struct Drive* d, const uint8_t* edges, unsigned count);
// What the drive's has since the last time
unsigned driveEdges(struct Drive* d, uint8_t out[64]);
#endif
// Puts what has been written on the disk, before a save state is made of it
void driveFlush(struct Drive* d);
// Call after d->s, and then the disk's changes, are put back from a save state
void driveLoaded(struct Drive* d);

#endif
