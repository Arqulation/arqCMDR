/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The C128's MMU against what the Programmer's Reference Guide says of it

#include "../src/c128/mmu.h"

#include <stdio.h>

static int checks, failures;

static void same(const char* what, unsigned is, unsigned should) {
	checks++;
	if (is != should) {
		failures++;
		printf("%s: %X, should be %X\n", what, is, should);
	}
}

int main(void) {
	struct Mmu u;
	mmuReset(&u);
	same("BASIC low after a reset", mmuWhat(&u, 0x4000), MMU_BASIC_LOW);
	same("BASIC high", mmuWhat(&u, 0xBFFF), MMU_BASIC_HIGH);
	same("the chips", mmuWhat(&u, 0xD500), MMU_IO);
	same("the KERNAL", mmuWhat(&u, 0xFFFC), MMU_KERNAL);
	same("its own", mmuWhat(&u, 0xFF04), MMU_ITSELF);
	same("the KERNAL after its own", mmuWhat(&u, 0xFF05), MMU_KERNAL);
	same("the version", mmuRead(&u, 0xD50B, 0xFF), 0x20);
	same("the Z80 starts", mmuRead(&u, 0xD505, 0xFF) & MMU_8502, 0);
	same("the 40/80 key", mmuRead(&u, 0xD505, 0x7F) & MMU_40_COLUMNS, 0);
	// The guide's example: 0E waits in A until FF01 is written, with anything
	mmuWrite(&u, 0xD501, 0x0E);
	same("nothing yet", mmuWhat(&u, 0x4000), MMU_BASIC_LOW);
	same("FF01 reads it", mmuReadHigh(&u, 0xFF01), 0x0E);
	mmuWriteHigh(&u, 0xFF01, 0x55);
	same("now it's in", mmuReadHigh(&u, 0xFF00), 0x0E);
	same("RAM low", mmuWhat(&u, 0x7FFF), MMU_RAM);
	same("RAM high", mmuWhat(&u, 0x8000), MMU_RAM);
	same("still the chips", mmuWhat(&u, 0xDFFF), MMU_IO);
	mmuWriteHigh(&u, 0xFF00, 0x01);
	same("the characters", mmuWhat(&u, 0xD000), MMU_CHARS);
	mmuWriteHigh(&u, 0xFF00, 0x15);
	same("the inner ROM", mmuWhat(&u, 0x8000), MMU_INTERNAL);
	same("and at D000", mmuWhat(&u, 0xD000), MMU_INTERNAL);
	mmuWriteHigh(&u, 0xFF00, 0x2A);
	same("the outer ROM", mmuWhat(&u, 0xC000), MMU_EXTERNAL);
	same("the chips before it", mmuWhat(&u, 0xD000), MMU_IO);
	// Shared memory
	static const unsigned sizes[4] = { 0x400, 0x1000, 0x2000, 0x4000 };
	mmuWriteHigh(&u, 0xFF00, 0x7F);
	mmuWrite(&u, 0xD508, 1), mmuWrite(&u, 0xD507, 0);
	same("bank 1", mmuRam(&u, 0x0300), 0x10300);
	same("page 0 in bank 1", mmuRam(&u, 0x0012), 0x10012);
	same("page 1 in bank 0", mmuRam(&u, 0x0112), 0x00112);
	for (unsigned n = 0; n < 4; n++) {
		mmuWrite(&u, 0xD506, (uint8_t) (4 | n));
		same("shared low", mmuRam(&u, sizes[n] - 1), sizes[n] - 1);
		same("not after it", mmuRam(&u, sizes[n]), 0x10000 | sizes[n]);
		same("nor at the top", mmuRam(&u, 0xFFFF), 0x1FFFF);
		same("page 0 too", mmuRam(&u, 0x0012), 0x0012);
		mmuWrite(&u, 0xD506, (uint8_t) (8 | n));
		same("shared high", mmuRam(&u, 0x10000 - sizes[n]), 0x10000 - sizes[n]);
		same("not before it", mmuRam(&u, 0xFFFF - sizes[n]), 0x1FFFF - sizes[n]);
		same("nor at the bottom", mmuRam(&u, 0x0200), 0x10200);
	}
	// The pages move when the low byte is written, and change places
	mmuReset(&u);
	mmuWriteHigh(&u, 0xFF00, 0x3F);
	mmuWrite(&u, 0xD508, 1);
	same("the high byte waits", mmuRam(&u, 0x0012), 0x0012);
	mmuWrite(&u, 0xD508, 0), mmuWrite(&u, 0xD507, 0x30), mmuWrite(&u, 0xD509, 0x31);
	same("page 0 at 3000", mmuRam(&u, 0x0012), 0x3012);
	same("3000 at page 0", mmuRam(&u, 0x3012), 0x0012);
	same("page 1 at 3100", mmuRam(&u, 0x01FF), 0x31FF);
	same("3100 at page 1", mmuRam(&u, 0x31FF), 0x01FF);
	same("others stay", mmuRam(&u, 0x3200), 0x3200);
	// Whatever the registers hold, every address of a bank is a place of its own, unless memory is shared
	for (unsigned seed = 1; seed < 2000; seed++) {
		static unsigned seen[0x200];
		mmuReset(&u);
		u.config = (uint8_t) (seed * 37), u.page[0] = (uint8_t) (seed * 101), u.page[1] = (uint8_t) (seed * 59 + 7);
		u.bank[0] = u.bank[1] = u.config >> 6 & 1;
		if (u.page[0] == u.page[1] || u.page[0] < 2 || u.page[1] < 2) {
			continue;
		}
		unsigned twice = 0;
		for (unsigned page = 0; page < 256; page++) {
			unsigned const at = mmuRam(&u, page << 8) >> 8;
			twice += seen[at] == seed;
			seen[at] = seed;
		}
		same("pages met twice", twice, 0);
	}
	same("the VIC's bank", (mmuWrite(&u, 0xD506, 0x40), mmuVicBank(&u)), 0x10000);
	printf("%d checks, %d failed\n", checks, failures);
	return failures != 0;
}
