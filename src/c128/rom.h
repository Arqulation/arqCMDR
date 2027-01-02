/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// A cartridge for the C128's own mode, or for the Plus/4 and C16: up to 32 KB of ROM at 8000

#ifndef C128_ROM_H
#define C128_ROM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { C128_ROM_SIZE = 0x8000 };

// Whether a file is one, as a .crt or as the bytes alone
bool c128RomIs(const uint8_t* data, size_t size);
// The same for the Plus/4 and C16, whose plain ones look just like the C128's
bool plus4RomIs(const uint8_t* data, size_t size);
// Puts it where the computer sees it, or says no for one that's cut short or banked
bool c128RomOpen(const uint8_t* data, size_t size, uint8_t out[C128_ROM_SIZE]);

#endif
