/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The Commodore 128: a C64's chips, with 128 KB, an MMU, a Z80 beside its CPU and an 80-column chip. It's the C64's code made again with more in it
// (board.inc), under names of its own, so that a C64 doesn't pay for any of that. Not with c64.h in the same file

#ifndef C128_C128_H
#define C128_C128_H
#ifdef ARQCMDR_C64_H
#error "c128.h goes before c64.h, or without it"
#endif

#define C64_IS_128 1
#define C64 C128
#define C64Machine C128Machine
#define C64Roms C128Roms
#define c64Init c128Init
#define c64SetVideo c128SetVideo
#define c64Hz c128Hz
#define c64FrameHz c128FrameHz
#define c64SoundHz c128SoundHz
#define c64Rows c128Rows
#define c64Runs c128Runs
#define c64Power c128Power
#define c64Reset c128Reset
#define c64Frame c128Frame
#define c64Step c128Step
#define c64Key c128Key
#define c64Pads c128Pads
#define c64StickPort c128StickPort
#define c64Pots c128Pots
#define c64UsesPaddles c128UsesPaddles
#define c64Tape c128Tape
#define c64Disk c128Disk
#define c64Play c128Play
#define c64TapeRuns c128TapeRuns
#define c64Ready c128Ready
#define c64Type c128Type
#define c64Loaded c128Loaded

#include "drive71.h"
#include "mmu.h"
#include "vdc.h"
#include "z80.h"
#include "c64.h"

enum { C128_BASIC_SIZE = 0x4000, C128_KERNAL_SIZE = 0x4000, C128_CHARS_SIZE = 0x2000, C128_FUNCTION_SIZE = 0x8000 };

// The keys that the C64 hasn't, in the lines K0 to K2 of its keyboard
enum C128Key {
	C128_KEY_HELP, C128_KEY_PAD_8, C128_KEY_PAD_5, C128_KEY_TAB, C128_KEY_PAD_2, C128_KEY_PAD_4, C128_KEY_PAD_7, C128_KEY_PAD_1,
	C128_KEY_ESCAPE, C128_KEY_PAD_PLUS, C128_KEY_PAD_MINUS, C128_KEY_LINE_FEED, C128_KEY_PAD_ENTER, C128_KEY_PAD_6, C128_KEY_PAD_9, C128_KEY_PAD_3,
	C128_KEY_ALT, C128_KEY_PAD_0, C128_KEY_PAD_PERIOD, C128_KEY_UP, C128_KEY_DOWN, C128_KEY_LEFT, C128_KEY_RIGHT, C128_KEY_NO_SCROLL,
	C128_KEYS,
	C128_KEY_CAPS = C128_KEYS,   // not in the matrix either: these two stay down
	C128_KEY_80_COLUMNS,
};
void c128More(struct C128* o, enum C128Key key, bool held);

#endif
