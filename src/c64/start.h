/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef START_H
#define START_H

#include "disk.h"

#include <stdint.h>

// For a disk whose first program doesn't start by itself and isn't BASIC's: the smallest BASIC program on it, as one of a line or two
// often starts the rest. Gives how long its name is (0 without one), and the name as the directory has it.
unsigned c64Starter(struct ArqDisk* disk, uint8_t name[16]);

// 50 or 60 where the loader the disk starts with is known to work on that C64 only, else 0
unsigned c64LoaderHertz(struct ArqDisk* disk);

#endif
