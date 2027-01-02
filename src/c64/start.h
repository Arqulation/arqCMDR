/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef START_H
#define START_H

#include "disk.h"

#include <stdbool.h>
#include <stdint.h>

// For a disk whose first program doesn't start by itself and isn't BASIC's: the smallest BASIC program on it, as one of a line or
// two often starts the rest, or if that loads nothing, one that starts by itself. Gives how long its name is (0 without one), and the name as the directory has it.
// again: for one whose first program has run and loaded nothing. *away: whether it was saved where another computer has BASIC (c64Moves).
unsigned c64Starter(struct ArqDisk* disk, uint8_t name[16], bool again, bool* away);

// Where the disk's first program was saved from, or 0 without one
unsigned diskLoadsAt(struct ArqDisk* disk);

// For a C128: the disk's first program if it's BASIC's (of the C128 or the C64), or the first one further on that's the C128 BASIC's, or else the
// first. Gives where it was saved from, 0 with none, and its name, whose length is 0 when it's the directory's first entry ("*" is enough) or can't be typed
unsigned c128Starter(struct ArqDisk* disk, uint8_t name[16], unsigned* length);

// Whether there's a program on the disk at all, among its first files
bool c64Starts(struct ArqDisk* disk);

// Whether the disk's first program is BASIC's but was saved where another computer has BASIC (or the same one, moved): then LOAD has to put it
// where BASIC is here, not where it was
bool c64Moves(struct ArqDisk* disk);

// 50 or 60 where the loader the disk starts with is known to work on that C64 only, else 0
unsigned c64LoaderHertz(struct ArqDisk* disk);

// Where the disk's first program is started with a SYS that the player had to know, or 0
unsigned c64StartsAt(struct ArqDisk* disk);

// Whether the disk's first program has to be loaded with the drive's number in its name, as 0:*
bool c64NamesDrive(struct ArqDisk* disk);

// Whether that loader only works with the CIAs of later C64s, the 6526A
bool c64LoaderLaterCias(struct ArqDisk* disk);

#endif
