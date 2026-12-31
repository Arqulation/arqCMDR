/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef CMDR_DRIVE_H
#define CMDR_DRIVE_H

// Commodore's 1541 disk drive, whole: its own 6502 at 1 MHz with 2 KB of RAM and its 16 KB of DOS, two 6522s, and the head over the
// disk's surface with the counters that make bits of what it hears, from the 1541's service manual ("The Serial Interface" to "Read/Write
// Control Logic").

#include "disk.h"
#include "m6502.h"
#include "m6522.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { DRIVE_ROM_SIZE = 0x4000 };

// The serial bus's lines that something pulls low
enum { SERIAL_ATN = 1, SERIAL_CLOCK = 2, SERIAL_DATA = 4 };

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
};

// Where the drive's program was, to see it come round (drive.c, skipRounds). A save state needs none of it.
struct DriveIdle {
	uint64_t cpu, clock, ram, ramWas;
	bool moved;
};

struct Drive {
	struct DriveState s;
	struct DriveIdle idle;
	const uint8_t* rom;        // DRIVE_ROM_SIZE bytes; NULL when there's no drive
	struct ArqDisk* disk;      // the caller's, NULL for none
	bool locked;               // the disk's notch is covered
	const struct ArqDiskTrack* track;
	uint64_t ratio;            // its cycles in one of the computer's, times 2^32
};

void drivePower(struct Drive* d, double computerHz);
void driveReset(struct Drive* d);
// Changes the disk, as a person would
void driveDisk(struct Drive* d, struct ArqDisk* disk);
// Runs it through so many of the computer's cycles, to where the computer looks at the bus or else changes it
void driveRun(struct Drive* d, uint64_t cycles, bool looks);
// What the computer pulls low from now on, and what the drive does
void driveLines(struct Drive* d, uint8_t low);
uint8_t drivePulls(const struct Drive* d);
bool driveLight(const struct Drive* d);
// Puts what has been written on the disk, before a save state is made of it
void driveFlush(struct Drive* d);
// Call after d->s, and then the disk's changes, are put back from a save state
void driveLoaded(struct Drive* d);

#endif
