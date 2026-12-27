/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "start.h"

#include <stdbool.h>
#include <string.h>

static unsigned cell(const struct ArqDiskTrack* t, uint32_t n) {
	n %= t->count;
	return t->cells[n >> 3] >> (~n & 7) & 1;
}

// A byte from ten cells, or more than FF where they aren't one
static unsigned byteAt(const struct ArqDiskTrack* t, uint32_t at) {
	static const uint8_t values[32] = { 16, 16, 16, 16, 16, 16, 16, 16, 16, 8, 0, 1, 16, 12, 4, 5, 16, 16, 2, 3, 16, 15, 6, 7, 16, 9, 10, 11, 16, 13, 14, 16 };
	unsigned code = 0;
	for (unsigned n = 0; n < 10; n++) {
		code = code << 1 | cell(t, at + n);
	}
	unsigned const high = values[code >> 5], low = values[code & 31];
	return high > 15 || low > 15 ? 0x100 : high << 4 | low;
}

// Reads one of DOS's sectors
static bool sector(struct ArqDisk* disk, unsigned track, unsigned number, uint8_t out[256]) {
	enum { SYNC = 10, HEADER = 8, DATA = 7 };
	const struct ArqDiskTrack* const t = track ? arqDiskTrack(disk, (track - 1) * 2, 0) : NULL;
	bool found = false;
	// (Twice around, for the one that goes on over the end)
	for (uint32_t n = 0, ones = 0; t && n < t->count * 2; n++) {
		if (cell(t, n)) {
			ones++;
			continue;
		}
		bool const sync = ones >= SYNC;
		ones = 0;
		unsigned const kind = sync ? byteAt(t, n) : 0;
		if (kind == HEADER) {
			found = byteAt(t, n + 20) == number && byteAt(t, n + 30) == track;
		} else if (kind == DATA && found) {
			unsigned sum = 0;
			for (unsigned i = 0; i < 257; i++) {
				unsigned const v = byteAt(t, n + 10 + i * 10);
				sum ^= v;
				if (i < 256) {
					out[i] = (uint8_t) v;
				}
			}
			if (!sum) {
				return true;
			}
			found = false;
		}
	}
	return false;
}

unsigned c64Starter(struct ArqDisk* disk, uint8_t name[16]) {
	enum { DIRECTORY = 18, SECTORS = 19, MOST = 64, PROGRAM = 0x82, BASIC = 0x0801 };
	uint8_t list[256], first[256];
	unsigned length = 0, least = 0x10000, files = 0;
	for (unsigned at = 1, n = 0; n < SECTORS && at < SECTORS && sector(disk, DIRECTORY, at, list); n++) {
		for (unsigned e = 0; e < 256 && files < MOST; e += 32) {
			const uint8_t* const entry = list + e;
			unsigned const blocks = entry[30] | entry[31] << 8;
			// (Whole programs; whether one is locked is no matter)
			if ((entry[2] & 0x8F) != PROGRAM || !blocks || blocks >= least) {
				continue;
			}
			files++;
			if (entry[3] > 35 || !sector(disk, entry[3], entry[4], first) || (first[2] | first[3] << 8) != BASIC) {
				continue;
			}
			// (A quote would end the name where it's typed)
			unsigned size = 0;
			while (size < 16 && entry[5 + size] != 0xA0 && entry[5 + size] != '"' && entry[5 + size] != '\r') {
				size++;
			}
			if (size && (size == 16 || entry[5 + size] == 0xA0)) {
				memcpy(name, entry + 5, size);
				length = size, least = blocks;
			}
		}
		if (list[0] != DIRECTORY) {
			break;
		}
		at = list[1];
	}
	return length;
}
