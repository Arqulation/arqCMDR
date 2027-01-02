/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// From the C128 Programmer's Reference Guide, chapter 10

#include "vdc.h"

#include <string.h>

enum { AT_HIGH = 18, AT_LOW = 19, MODE = 24, MEMORY = 28, COUNT = 30, DATA = 31, FROM_HIGH = 32, FROM_LOW = 33 };
enum { READY = 0x80, BLANK = 0x20, VERSION = 1, COPIES = 0x80, IS_64K = 0x10 };

void vdcPower(struct Vdc* v) { memset(v, 0, sizeof(*v)); }

// Where a byte is: with the 16 KB that it has, its addresses repeat
static unsigned place(unsigned a) { return a & 0x3FFF; }

static unsigned pair(const struct Vdc* v, unsigned high) { return (unsigned) v->reg[high] << 8 | v->reg[high + 1]; }
static void setPair(struct Vdc* v, unsigned high, unsigned a) { v->reg[high] = (uint8_t) (a >> 8), v->reg[high + 1] = (uint8_t) a; }

uint8_t vdcRead(struct Vdc* v, unsigned a, bool blank) {
	if (!(a & 1)) {
		return (uint8_t) (READY | (blank ? BLANK : 0) | VERSION);
	}
	if (v->at == DATA) {
		unsigned const at = pair(v, AT_HIGH);
		setPair(v, AT_HIGH, at + 1);
		return v->ram[place(at)];
	}
	return v->at < VDC_REGS ? v->reg[v->at] : 0xFF;
}

void vdcWrite(struct Vdc* v, unsigned a, uint8_t value) {
	if (!(a & 1)) {
		v->at = value & 63;
		return;
	}
	if (v->at >= VDC_REGS) {
		return;
	}
	v->reg[v->at] = value;
	if (v->at == DATA) {
		unsigned const at = pair(v, AT_HIGH);
		v->ram[place(at)] = value;
		setPair(v, AT_HIGH, at + 1);
	} else if (v->at == COUNT) {
		// As many bytes more, from elsewhere in its memory or all the one that was written last
		unsigned to = pair(v, AT_HIGH), from = pair(v, FROM_HIGH);
		for (unsigned n = value ? value : 256; n; n--) {
			v->reg[DATA] = v->reg[MODE] & COPIES ? v->ram[place(from++)] : v->reg[DATA];
			v->ram[place(to++)] = v->reg[DATA];
		}
		setPair(v, AT_HIGH, to);
		if (v->reg[MODE] & COPIES) {
			setPair(v, FROM_HIGH, from);
		}
	}
}

void vdcLoaded(struct Vdc* v) { v->at &= 63; }
