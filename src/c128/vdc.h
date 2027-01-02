/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The C128's 80-column chip (8563), which has 16 or 64 KB of memory to itself: the CPU reaches that through its registers only.
// So far its registers and memory, which the KERNAL fills as it starts; it shows nothing yet

#ifndef C128_VDC_H
#define C128_VDC_H

#include <stdbool.h>
#include <stdint.h>

enum { VDC_REGS = 37 };
struct Vdc {
	uint8_t reg[VDC_REGS], at;
	uint8_t ram[0x10000];
};

void vdcPower(struct Vdc* v);
// D600 and D601. blank: it's between two pictures
uint8_t vdcRead(struct Vdc* v, unsigned a, bool blank);
void vdcWrite(struct Vdc* v, unsigned a, uint8_t value);
void vdcLoaded(struct Vdc* v);

#endif
