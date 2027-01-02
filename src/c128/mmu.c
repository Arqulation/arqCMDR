/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// From the C128 Programmer's Reference Guide, chapters 13 and 16. What it leaves open is marked as assumed

#include "mmu.h"

#include <string.h>

enum { VERSION = 0x20 };  // two banks of 64 KB, and the chip's first version

void mmuReset(struct Mmu* u) {
	memset(u, 0, sizeof(*u));
	u->page[1] = 1;  // (the guide has both pointers at 0, but the pages in their usual places, which takes this)
}

uint8_t mmuRead(const struct Mmu* u, unsigned a, uint8_t lines) {
	a &= 0xFF;
	switch (a) {
	case 0: return u->config;
	case 1: case 2: case 3: case 4: return u->ready[a - 1];
	case 5: {
		// (The lines can be pulled down from outside, not up. Bits 1 and 2 have nothing, assumed to read 1)
		enum { PORTS = MMU_GAME | MMU_EXROM | MMU_40_COLUMNS };
		return (uint8_t) ((u->mode & ~PORTS) | (lines & PORTS) | 6);
	}
	case 6: return u->sharing;
	case 7: case 9: return u->page[(a - 7) / 2];
	case 8: case 10: return u->bank[(a - 8) / 2] | 0xF0;  // (the one that counts, not one that waits: measured. The unused bits: assumed)
	case 11: return VERSION;
	default: return 0xFF;  // assumed
	}
}

void mmuWrite(struct Mmu* u, unsigned a, uint8_t v) {
	a &= 0xFF;
	switch (a) {
	case 0: u->config = v; break;
	case 1: case 2: case 3: case 4: u->ready[a - 1] = v; break;
	case 5: u->mode = v; break;
	case 6: u->sharing = v; break;
	case 7: case 9:
		u->page[(a - 7) / 2] = v;
		u->bank[(a - 7) / 2] = u->bankNext[(a - 7) / 2] & 1;
		break;
	case 8: case 10: u->bankNext[(a - 8) / 2] = v & 15; break;
	}
}

uint8_t mmuReadHigh(const struct Mmu* u, unsigned a) { return a & 7 ? u->ready[((a & 7) - 1) & 3] : u->config; }

void mmuWriteHigh(struct Mmu* u, unsigned a, uint8_t v) { u->config = a & 7 ? u->ready[((a & 7) - 1) & 3] : v; }

enum MmuWhat mmuWhat(const struct Mmu* u, unsigned a) {
	static const uint8_t middle[4] = { MMU_BASIC_HIGH, MMU_INTERNAL, MMU_EXTERNAL, MMU_RAM };
	static const uint8_t high[4] = { MMU_KERNAL, MMU_INTERNAL, MMU_EXTERNAL, MMU_RAM };
	if (a < 0x4000) {
		return MMU_RAM;
	}
	if (a < 0x8000) {
		return u->config & 2 ? MMU_RAM : MMU_BASIC_LOW;
	}
	if (a < 0xC000) {
		return (enum MmuWhat) middle[u->config >> 2 & 3];
	}
	if (a >= 0xFF00 && a < 0xFF05) {
		return MMU_ITSELF;
	}
	enum MmuWhat const what = (enum MmuWhat) high[u->config >> 4 & 3];
	if (a >= 0xD000 && a < 0xE000) {
		return !(u->config & 1) ? MMU_IO : what == MMU_KERNAL ? MMU_CHARS : what;
	}
	return what;
}

uint32_t mmuRam(const struct Mmu* u, unsigned a) {
	static const uint16_t sizes[4] = { 0x400, 0x1000, 0x2000, 0x4000 };
	unsigned const size = sizes[u->sharing & 3];
	bool const shared = (u->sharing & 4 && a < size) || (u->sharing & 8 && a >= 0x10000 - size);
	unsigned page = a >> 8, bank = shared ? 0 : u->config >> 6 & 1;
	if (page < 2 && !(u->mode & MMU_C64)) {
		// (Shared memory goes before a pointer's bank, not before its page)
		bank = shared ? 0 : u->bank[page];
		page = u->page[page];
	} else {
		// In C64 mode only this half of it works, for pages 0 and 1 too: measured. The page that one of the two is at is where that one was, the second's first if both are there (measured). Only in its own bank: assumed
		for (unsigned n = 2; n--;) {
			if (page == u->page[n] && bank == u->bank[n]) {
				page = n;
				break;
			}
		}
	}
	return bank << 16 | page << 8 | (a & 0xFF);
}

void mmuLoaded(struct Mmu* u) {
	for (unsigned n = 0; n < 2; n++) {
		u->bank[n] &= 1;
		u->bankNext[n] &= 15;
	}
}
