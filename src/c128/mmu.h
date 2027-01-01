/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The C128's MMU (8722): which ROM, RAM or chips an address is, where in the 128 KB, and which CPU and mode the computer is in

#ifndef C128_MMU_H
#define C128_MMU_H

#include <stdbool.h>
#include <stdint.h>

enum MmuWhat {
	MMU_RAM, MMU_IO, MMU_ITSELF,     // (itself: FF00 to FF04, which are there whatever else is)
	MMU_BASIC_LOW, MMU_BASIC_HIGH, MMU_KERNAL, MMU_CHARS, MMU_INTERNAL, MMU_EXTERNAL,
};

// The mode register's bits
enum { MMU_8502 = 0x01, MMU_FAST_OUT = 0x08, MMU_GAME = 0x10, MMU_EXROM = 0x20, MMU_C64 = 0x40, MMU_40_COLUMNS = 0x80 };

struct Mmu {
	uint8_t config, ready[4];   // the configuration, and the four that can be put in its place
	uint8_t mode, sharing;
	uint8_t page[2], bank[2];   // where pages 0 and 1 are
	uint8_t bankNext[2];        // a pointer's high byte, which waits for the low one
};

void mmuReset(struct Mmu* u);
// D500 to D5FF. lines has what's outside on the mode register's GAME, EXROM and 40/80 lines, high where nothing pulls them down
uint8_t mmuRead(const struct Mmu* u, unsigned a, uint8_t lines);
void mmuWrite(struct Mmu* u, unsigned a, uint8_t v);
// FF00 to FF04
uint8_t mmuReadHigh(const struct Mmu* u, unsigned a);
void mmuWriteHigh(struct Mmu* u, unsigned a, uint8_t v);

// What the 8502 reads at an address in C128 mode. A write goes to the RAM beneath a ROM
enum MmuWhat mmuWhat(const struct Mmu* u, unsigned a);
// Where in the 128 KB an address is, where it's RAM
uint32_t mmuRam(const struct Mmu* u, unsigned a);
static inline uint32_t mmuVicBank(const struct Mmu* u) { return (uint32_t) (u->sharing & 0x40) << 10; }
// Call after it's put back from a save state
void mmuLoaded(struct Mmu* u);

#endif
