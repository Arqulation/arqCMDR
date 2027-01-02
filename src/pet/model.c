/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "model.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// cc65's start, and its screen is the 8032's in the games there are
static bool compiled(const uint8_t* p, size_t size) {
	static const uint8_t start[] = { 0x9E, '1', '0', '3', '7', 0, 0, 0, 0xA2, 0x19, 0xB5, 0x55, 0x9D };
	enum { LINE = 6 };
	return size > LINE + sizeof(start) && !memcmp(p + LINE, start, sizeof(start));
}

// A word that only BASIC 4 has
static bool usesBasic4(const uint8_t* p, size_t size) {
	enum { LINK = 4, FIRST = 0xCC, LAST = 0xDA, REM = 0x8F, DATA = 0x83 };
	for (size_t at = 2; at + LINK < size && p[at + 1];) {
		bool quoted = false, skip = false;
		for (at += LINK; at < size && p[at]; at++) {
			quoted ^= p[at] == '"';
			skip |= !quoted && (p[at] == REM || p[at] == DATA);
			if (!quoted && !skip && p[at] >= FIRST && p[at] <= LAST) {
				return true;
			}
		}
		at++;
	}
	return false;
}

// A jump to where BASIC 4's ROM goes on with an interrupt, or ends one. A program with its own for the 3032 too finds out which it's on
static bool callsBasic4(const uint8_t* p, size_t size) {
	enum { JMP = 0x4C };
	bool four = false;
	for (size_t at = 0; at + 2 < size; at++) {
		unsigned const to = p[at] == JMP ? p[at + 1] | p[at + 2] << 8 : 0;
		if (to == 0xE62E || to == 0xE631) {
			return false;
		}
		four |= to == 0xE455 || to == 0xE458;
	}
	return four;
}

// Whether machine code reads and writes, by its address, what a screen of 80 columns has and one of 40 hasn't. A few such bytes are chance
static bool drawsWide(const uint8_t* p, size_t size) {
	enum { LOW = 0x84, HIGH = 0x87, ENOUGH = 8 };
	unsigned found = 0;
	for (size_t at = 0; at + 2 < size; at++) {
		bool const plain = p[at] == 0x8D || p[at] == 0xAD, indexed = p[at] == 0x9D || p[at] == 0x99 || p[at] == 0xBD || p[at] == 0xB9;
		found += (plain || indexed) && p[at + 2] >= LOW && p[at + 2] <= HIGH;
	}
	return found >= ENOUGH;
}

enum PetModel petModelOf(const uint8_t* p, size_t size) {
	return compiled(p, size) || drawsWide(p, size) ? PET_8032 : usesBasic4(p, size) || callsBasic4(p, size) ? PET_4032 : PET_3032;
}

// --- A tape's bytes, as the ROM writes them: a long wave and a middling one, then for each bit a short and a middling one (0) or the other
// way round (1), the lowest first, and one more that makes the 1s odd. Nine bytes that count down come before a block, from 89h for the
// first copy of it and from 09h for the second

enum { BLOCK_MOST = 0x10000, COUNT_FROM = 0x89, COUNTS = 9, HEADER_SIZE = 192 };

struct Reader {
	const struct ArqTape* tape;
	struct ArqTapeAt at;
	uint32_t wave;    // how long the one under way has lasted
	uint32_t usual;   // a short one's length, from the tone before a block, in sixteenths of a clock
	uint8_t level;
	bool over;
};

enum Wave { SHORT, MIDDLING, LONG, NONE };

// From one fall of the level to the next
static enum Wave nextWave(struct Reader* r) {
	for (;;) {
		uint32_t clocks = 0;
		uint8_t level = 0;
		if (arqTapeNext(r->tape, &r->at, false, &clocks, &level) == ARQ_TAPE_END) {
			r->over = true;
			return NONE;
		}
		bool const falls = r->level && !level;
		uint32_t const length = r->wave;
		r->level = level;
		r->wave = (falls ? 0 : length) + clocks;
		if (falls) {
			// Their lengths are as 22, 32 and 42. Those near a short one's follow the tape's speed
			uint32_t const is = length < 1 << 20 ? length * 16 : UINT32_MAX;
			if (is > r->usual / 4 * 3 && is < r->usual / 9 * 11) {
				r->usual += (int32_t) (is - r->usual) / 32;
			}
			return is < r->usual / 2 ? NONE : is < r->usual / 22 * 27 ? SHORT : is < r->usual / 22 * 37 ? MIDDLING : is < r->usual / 22 * 60 ? LONG : NONE;
		}
	}
}

// The next byte, or -1 when what comes isn't one
static int nextByte(struct Reader* r) {
	enum { BITS = 9 };
	if (nextWave(r) != LONG || nextWave(r) != MIDDLING) {
		return -1;
	}
	unsigned byte = 0;
	for (unsigned bit = 0; bit < BITS; bit++) {
		enum Wave const first = nextWave(r), second = nextWave(r);
		if (first + second != SHORT + MIDDLING || first > MIDDLING) {
			return -1;
		}
		byte |= (unsigned) (first == MIDDLING) << bit;
	}
	return byte & 0xFF;
}

// The next block's first copy, without what counts down to it and its check: how many bytes, 0 at the tape's end
static size_t nextBlock(struct Reader* r, uint8_t* out) {
	while (!r->over) {
		unsigned counts = 0;
		for (int byte; counts < COUNTS && !r->over; ) {
			byte = nextByte(r);
			counts = byte == (int) (COUNT_FROM - counts) ? counts + 1 : byte == COUNT_FROM;
		}
		size_t size = 0;
		for (int byte; counts == COUNTS && size < BLOCK_MOST && (byte = nextByte(r)) >= 0;) {
			out[size++] = (uint8_t) byte;
		}
		if (size > 1) {
			return size - 1;
		}
	}
	return 0;
}

enum PetModel petModelOfTape(const struct ArqTape* tape) {
	enum { SHORT_WAVE = 352, MILLION = 1000000, ADDRESS = 2 };
	struct Reader r = { .tape = tape, .usual = (uint32_t) ((uint64_t) tape->hz * SHORT_WAVE * 16 / MILLION) };
	arqTapeSeek(&r.at, 0);
	uint8_t* const block = calloc(1, ADDRESS + BLOCK_MOST);
	enum PetModel model = PET_3032;
	while (block && model == PET_3032) {
		size_t const size = nextBlock(&r, block + ADDRESS);
		if (!size) {
			break;
		}
		model = size == HEADER_SIZE ? PET_3032 : petModelOf(block, ADDRESS + size);
	}
	free(block);
	return model;
}
