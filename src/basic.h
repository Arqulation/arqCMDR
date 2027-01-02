/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQCMDR_BASIC_H
#define ARQCMDR_BASIC_H

#include <stdint.h>

// As LOAD does with a BASIC program: each line's link to the next is made again, since some were saved on a computer that has BASIC elsewhere.
// ram is the whole memory, and the program goes from at to before end. Gives where the lines end, past the two zeros there, or end without those
static inline unsigned basicLinks(uint8_t* ram, unsigned at, unsigned end) {
	while (at + 4 < end && ram[at + 1]) {
		unsigned next = at + 4;
		while (next < end && ram[next]) {
			next++;
		}
		if (++next > end) {
			return end;
		}
		ram[at] = (uint8_t) next, ram[at + 1] = (uint8_t) (next >> 8);
		at = next;
	}
	return at + 2 <= end && !ram[at] && !ram[at + 1] ? at + 2 : end;
}

#endif
