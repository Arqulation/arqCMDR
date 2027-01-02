/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Commodore's 1581 disk drive, for 3.5-inch disks: a 6502 at 2 MHz with 8 KB of RAM and 32 KB of DOS, a CIA for the serial bus and the drive's lines, and
// a WD1772 that reads and writes the disk. After its service manual (the circuit diagrams).
//
// drive71.h has one and hands it the disks that are its own, so the computer only knows that one.

#ifndef CMDR_DRIVE81_H
#define CMDR_DRIVE81_H

#include "cia.h"
#include "disk.h"
#include "m6502.h"
#include "wd179x.h"

enum { DRIVE_1581_ROM_SIZE = 0x8000 };

// What a save state keeps
struct Drive81State {
	struct M6502 cpu;
	struct Cia cia;
	struct Wd179x wd;
	uint64_t clock;            // its cycles since power, half a microsecond each
	uint64_t ciaAt, ciaDue;    // how far the CIA has been run, and when it next does something
	uint64_t wdAt;             // how far the WD1772 has
	uint64_t part;             // what's left over of the computer's last cycle, in 2^-32 of a microsecond
	uint8_t lines;             // what the computer pulls low
	uint8_t motor, side;
	uint8_t changed;           // the disk has been changed and the head not moved since
	uint8_t head;              // the cylinder that was at, to see that
	uint8_t sends;             // the CIA's serial port drives the bus
	uint8_t bus;
	uint8_t edges[64], edgeCount;  // what that has sent and the computer has not yet seen
	uint8_t ram[0x2000];
};

struct Drive81 {
	struct Drive81State* s;
	const uint8_t* rom;        // DRIVE_1581_ROM_SIZE bytes, or NULL
	struct ArqDisk* disk;      // the caller's, NULL for none
	bool locked;
	uint64_t ratio;            // microseconds in one of the computer's cycles, times 2^32
	// Where its program was, to see it come round (as drive.c's DriveIdle)
	uint64_t idleCpu, idleClock, writes, writesWas;
	bool moved;
};

// Whether a disk is one of its own
bool drive81Takes(const struct ArqDisk* disk);
// (As drive.h has them)
void drive81Power(struct Drive81* d, double computerHz);
void drive81Reset(struct Drive81* d);
void drive81Disk(struct Drive81* d, struct ArqDisk* disk);
void drive81Run(struct Drive81* d, uint64_t cycles, bool looks);
void drive81Lines(struct Drive81* d, uint8_t low);
uint8_t drive81Pulls(const struct Drive81* d);
bool drive81Light(const struct Drive81* d);
void drive81Fast(struct Drive81* d, const uint8_t* edges, unsigned count);
unsigned drive81Edges(struct Drive81* d, uint8_t out[64]);
void drive81Flush(struct Drive81* d);
void drive81Loaded(struct Drive81* d);

#endif
