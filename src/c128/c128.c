/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "c128.h"

#include "../c64/c64.c"

void c128More(struct C128* o, enum C128Key key, bool held) {
	struct C128Machine* const m = &o->m;
	if (key < C128_KEYS) {
		uint8_t const bit = (uint8_t) (1 << (key & 7));
		uint8_t* const line = &m->moreKeys[key >> 3];
		*line = (uint8_t) (held ? *line | bit : *line & ~bit);
		keysChanged(o);
	} else if (key == C128_KEY_CAPS) {
		m->caps = held;
	} else if (key == C128_KEY_80_COLUMNS) {
		m->wide = held;
	}
}
