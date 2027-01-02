/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "rom.h"

#include <string.h>

static size_t big(const uint8_t* p, unsigned bytes) {
	size_t v = 0;
	while (bytes--) {
		v = v << 8 | *p++;
	}
	return v;
}

static bool is128(const uint8_t* data, size_t size) { return size >= 0x40 && !memcmp(data, "C128 CARTRIDGE  ", 16); }
static bool isPlus4(const uint8_t* data, size_t size) {
	return size >= 0x40 && (!memcmp(data, "PLUS4 CARTRIDGE ", 16) || !memcmp(data, "C16 CARTRIDGE   ", 16));
}

// The KERNAL looks for these letters at 8007 and C007
static bool starts(const uint8_t* data, size_t size, size_t at) { return size >= at + 10 && !memcmp(data + at + 7, "CBM", 3); }

static bool isPlain(const uint8_t* data, size_t size) {
	return size >= 0x1000 && size <= C128_ROM_SIZE && (starts(data, size, 0) || starts(data, size, 0x4000));
}

bool c128RomIs(const uint8_t* data, size_t size) { return is128(data, size) || isPlain(data, size); }
bool plus4RomIs(const uint8_t* data, size_t size) { return isPlus4(data, size) || isPlain(data, size); }

// A chip that's smaller than its socket is seen there again and again
static void fill(uint8_t* out, size_t room, const uint8_t* data, size_t size) {
	for (size_t n = 0; n < room; n++) {
		out[n] = data[n % size];
	}
}

bool c128RomOpen(const uint8_t* data, size_t size, uint8_t out[C128_ROM_SIZE]) {
	memset(out, 0xFF, C128_ROM_SIZE);
	if (!is128(data, size) && !isPlus4(data, size)) {
		if (!size || size > C128_ROM_SIZE) {
			return false;
		}
		fill(out, C128_ROM_SIZE, data, size);
		return true;
	}
	if (big(data + 0x16, 2)) {
		return false;  // (a board of another kind)
	}
	bool any = false;
	for (size_t at = big(data + 0x10, 4); at <= size && size - at > 16 && !memcmp(data + at, "CHIP", 4);) {
		size_t const whole = big(data + at + 4, 4), bank = big(data + at + 10, 2), to = big(data + at + 12, 2), bytes = big(data + at + 14, 2);
		if (bank || to < 0x8000 || !bytes || bytes > 0x10000 - to || bytes > size - at - 16 || whole < bytes + 16) {
			return false;
		}
		// (Up to the end of its 16 KB)
		size_t const room = 0x4000 - (to & 0x3FFF);
		fill(out + (to - 0x8000), bytes > room ? bytes : room, data + at + 16, bytes);
		any = true;
		if (whole > size - at) {
			break;
		}
		at += whole;
	}
	return any;
}
