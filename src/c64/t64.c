/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "t64.h"

#include <stdlib.h>
#include <string.h>

enum { HEAD = 64, ENTRY = 32, TYPE = 0, START = 2, END = 4, OFFSET = 8 };

static size_t word(const uint8_t* at) { return at[0] | (size_t) at[1] << 8; }

static size_t offset(const uint8_t* entry) { return word(entry + OFFSET) | word(entry + OFFSET + 2) << 16; }

uint8_t* t64Program(const uint8_t* data, size_t size, size_t* programSize) {
	if (size < HEAD + ENTRY || memcmp(data, "C64", 3)) {
		return NULL;
	}
	size_t entries = word(data + 34);
	entries = entries > (size - HEAD) / ENTRY ? (size - HEAD) / ENTRY : entries;
	const uint8_t* first = NULL;
	for (size_t n = 0; n < entries && !first; n++) {
		const uint8_t* const e = data + HEAD + n * ENTRY;
		first = e[TYPE] == 1 && offset(e) < size ? e : NULL;
	}
	if (!first) {
		return NULL;
	}
	// Many archives have the wrong end address, C3C6 whatever the program: it goes on to the next one's bytes at most
	size_t const from = offset(first), start = word(first + START), end = word(first + END);
	size_t next = size;
	for (size_t n = 0; n < entries; n++) {
		const uint8_t* const e = data + HEAD + n * ENTRY;
		next = e[TYPE] && offset(e) > from && offset(e) < next ? offset(e) : next;
	}
	size_t length = end > start && end != 0xC3C6 && end - start < next - from ? end - start : next - from;
	length = length > 0x10000 - start ? 0x10000 - start : length;
	uint8_t* const out = malloc(length + 2);
	if (out) {
		out[0] = (uint8_t) start, out[1] = (uint8_t) (start >> 8);
		memcpy(out + 2, data + from, length);
		*programSize = length + 2;
	}
	return out;
}
