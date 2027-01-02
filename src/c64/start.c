/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "start.h"

#include "crc32.h"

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
	enum { SYNC = 10, HEADER = 8, DATA = 7, SMALL_SECTORS = 40 };
	// (A 1581's has the same sectors, 40 a track, in order)
	if (arqDiskKind(disk) == ARQ_DISK_SECTORS) {
		size_t size = 0, at = ((size_t) track * SMALL_SECTORS + number - SMALL_SECTORS) * 256;
		const uint8_t* const file = arqDiskFile(disk, &size);
		if (!track || number >= SMALL_SECTORS || at + 256 > size) {
			return false;
		}
		memcpy(out, file + at, 256);
		return true;
	}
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

// Where the directory is, and how many tracks there are
struct Layout { uint8_t directory, first, tracks; };
static struct Layout layout(const struct ArqDisk* disk) {
	return disk && arqDiskKind(disk) == ARQ_DISK_SECTORS ? (struct Layout) { 40, 3, 80 } : (struct Layout) { 18, 1, 35 };
}

// Loaders that count cycles, by the CRC of the first sector of the disk's first program: each works on one kind of C64 only. The first
// eleven are versions of one maker's: one for 50 Hz waits a cycle less for each byte than the same for 60 Hz.
static const struct { uint32_t crc; uint8_t hertz; } loaders[] = {
	{ 0x65CC0D0C, 60 }, { 0x7930A370, 60 }, { 0x75046974, 60 },
	{ 0x22B4CD56, 60 }, { 0x05D18457, 60 }, { 0xD9922560, 60 },
	{ 0x83021E82, 60 }, { 0xB276EAFF, 60 },
	{ 0x6761A41E, 50 }, { 0x828B8068, 50 }, { 0x347DF325, 50 },
	{ 0xFBD694A1, 60 },  // (another's, with one for 50 Hz further down the disk)
	{ 0xFE5E0BD6, 60 },  // (another's, which stops at 50 Hz)
	{ 0x7216EBBC, 50 },  // (another's, which makes its code from a timer's counts)
	{ 0x5786B86B, 50 },  // (another's, whose loop is as long as the drive's takes at 50 Hz)
};

// Where the program with this first sector ends in memory, or near it: only the last sector says how much of it is used
static unsigned programEnd(const uint8_t first[256], unsigned blocks) {
	enum { HEAD = 4, EACH = 254 };
	return (first[2] | first[3] << 8) + (first[0] ? blocks * EACH - 2 : first[1] + 1u - HEAD);
}

// Whether loading it is enough to start it: it goes over the stack, or over the KERNAL's vectors for what LOAD does next
static bool startsItself(const uint8_t first[256], unsigned blocks) {
	enum { STACK = 0x0100, STACK_END = 0x0200, VECTORS = 0x0300, VECTORS_END = 0x0334 };
	unsigned const at = first[2] | first[3] << 8;
	return at >= STACK && at < VECTORS_END && (at < STACK_END || programEnd(first, blocks) > VECTORS);
}

// Where a program of BASIC's goes with a SYS that's the first thing in it, 0 for another
static unsigned sysTo(const uint8_t first[256]) {
	enum { LINE = 8, SYS = 0x9E };
	unsigned n = LINE, to = 0;
	if (first[n++] != SYS) {
		return 0;
	}
	while (first[n] == ' ') {
		n++;
	}
	for (; first[n] >= '0' && first[n] <= '9' && to < 0x10000; n++) {
		to = to * 10 + first[n] - '0';
	}
	return first[n] ? 0 : to;
}

// Whether BASIC's program has a LOAD in one of the lines of its first sector
static bool loadsMore(const uint8_t first[256]) {
	enum { HEAD = 4, LINE = 4, LOAD = 0x93 };
	bool quoted = false;
	for (unsigned n = HEAD; n + LINE < 256 && first[n + 1];) {  // (a line that says there's none after it is the end)
		for (n += LINE, quoted = false; n < 256 && first[n]; n++) {
			quoted ^= first[n] == '"';
			if (first[n] == LOAD && !quoted) {
				return true;
			}
		}
		n++;
	}
	return false;
}

// Whether a program is BASIC's but was saved from another place. All computers but one kept BASIC a byte after a page's start, and some
// programs were saved with that page as their address. The first line says where the second is, right after the 0 that ends it
static bool moved(const uint8_t first[256]) {
	enum { HEAD = 4, SHORTEST = 6, LINES = 64000, BASIC = 0x0801, LEAST = 0x0400, PAGE = 0xFF };
	unsigned const at = first[2] | first[3] << 8, next = first[4] | first[5] << 8, line = first[6] | first[7] << 8;
	if (at == BASIC || at < LEAST || (at & PAGE) > 1 || next < at + SHORTEST || next - at > 256 - HEAD || line >= LINES) {
		return false;
	}
	unsigned const end = HEAD + next - at - 1;
	return !first[end] || (!(at & PAGE) && !first[end - 1]);
}

// The program that starts the rest of a disk whose first doesn't: the shortest that loads where BASIC is, unless it loads nothing more
// and there's one that starts itself. Where there's neither, it's the shortest of BASIC's that was saved from another place (*away). Gives its
// name and its first sector. After the first has run and done nothing (again), it's another of BASIC's that loads more.
static unsigned starter(struct ArqDisk* disk, uint8_t name[16], uint8_t itsFirst[256], bool again, bool* away) {
	enum { MOST = 64, PROGRAM = 0x82, BASIC = 0x0801 };
	uint8_t list[256], first[256];
	unsigned length = 0, least = 0x10000, files = 0, loaded = 0, loadedEnd = 0, itselfLength = 0, awayLength = 0, awayLeast = 0x10000;
	uint8_t itself[16], itselfFirst[256], awayName[16], awayFirst[256];
	struct Layout const l = layout(disk);
	enum { SECTORS = 40 };  // (at most in the directory's track)
	*away = false;
	for (unsigned at = l.first, n = 0; n < SECTORS && at < SECTORS && sector(disk, l.directory, at, list); n++) {
		for (unsigned e = 0; e < 256 && files < MOST; e += 32) {
			const uint8_t* const entry = list + e;
			unsigned const blocks = entry[30] | entry[31] << 8;
			// (Whole programs; whether one is locked is no matter)
			if ((entry[2] & 0x8F) != PROGRAM || !blocks) {
				continue;
			}
			files++;
			if (entry[3] > l.tracks || !sector(disk, entry[3], entry[4], first)) {
				continue;
			}
			// (A quote would end the name where it's typed)
			unsigned size = 0;
			while (size < 16 && entry[5 + size] != 0xA0 && entry[5 + size] != '"' && entry[5 + size] != '\r') {
				size++;
			}
			bool const typed = size && (size == 16 || entry[5 + size] == 0xA0);
			unsigned const start = first[2] | first[3] << 8, end = programEnd(first, blocks);
			if (!n && !e) {
				loaded = start, loadedEnd = end;  // (the first, which is in memory by now)
			} else if (typed && !itselfLength && startsItself(first, blocks)) {
				memcpy(itself, entry + 5, size);
				memcpy(itselfFirst, first, sizeof(first));
				itselfLength = size;
			}
			// (One that only goes to what isn't there yet is for a player who has loaded that by hand)
			unsigned const to = sysTo(first);
			bool const there = !to || (to >= start && to < end) || (to >= loaded && to < loadedEnd) || (to >= 0xA000 && to < 0xC000) || to >= 0xE000;
			bool const tried = again && ((!n && !e) || !loadsMore(first));
			if (typed && start == BASIC && blocks < least && there && !tried) {
				memcpy(name, entry + 5, size);
				memcpy(itsFirst, first, sizeof(first));
				length = size, least = blocks;
			}
			// (Its SYS is for where BASIC is, which is where it goes)
			bool const inside = !to || (to >= BASIC && to < BASIC + end - start);
			if (typed && (n || e) && blocks < awayLeast && inside && !tried && moved(first)) {
				memcpy(awayName, entry + 5, size);
				memcpy(awayFirst, first, sizeof(first));
				awayLength = size, awayLeast = blocks;
			}
		}
		if (list[0] != l.directory) {
			break;
		}
		at = list[1];
	}
	if (itselfLength && !again && !(length && loadsMore(itsFirst))) {
		memcpy(name, itself, itselfLength);
		memcpy(itsFirst, itselfFirst, sizeof(itselfFirst));
		length = itselfLength;
	}
	if (!length && awayLength) {
		memcpy(name, awayName, awayLength);
		memcpy(itsFirst, awayFirst, sizeof(awayFirst));
		length = awayLength, *away = true;
	}
	return length;
}

// The first sector of the disk's first file, and its name as the directory has it
static bool firstSector(struct ArqDisk* disk, uint8_t first[256], uint8_t name[16]) {
	struct Layout const l = layout(disk);
	uint8_t list[256];
	if (!disk || !sector(disk, l.directory, l.first, list)) {
		return false;
	}
	memcpy(name, list + 5, 16);
	return list[3] <= l.tracks && sector(disk, list[3], list[4], first);
}

unsigned diskLoadsAt(struct ArqDisk* disk) {
	uint8_t first[256], name[16];
	return firstSector(disk, first, name) ? first[2] | (unsigned) first[3] << 8 : 0;
}

unsigned c128Starter(struct ArqDisk* disk, uint8_t name[16], unsigned* length) {
	enum { PROGRAM = 0x82, SECTORS = 40, BASIC_64 = 0x0801, BASIC = 0x1C01, BASIC_BITMAP = 0x4001 };
	struct Layout const l = layout(disk);
	uint8_t list[256], first[256];
	unsigned from = 0;
	*length = 0;
	for (unsigned at = l.first, n = 0; disk && n < SECTORS && at < SECTORS && sector(disk, l.directory, at, list); n++) {
		for (unsigned e = 0; e < 256; e += 32) {
			const uint8_t* const entry = list + e;
			if ((entry[2] & 0x8F) != PROGRAM || !entry[3] || entry[3] > l.tracks || !sector(disk, entry[3], entry[4], first)) {
				continue;
			}
			unsigned const start = first[2] | (unsigned) first[3] << 8;
			bool const its = start == BASIC || start == BASIC_BITMAP;
			if (from && !its) {
				continue;
			}
			unsigned size = 0;
			while (size < 16 && entry[5 + size] != 0xA0 && entry[5 + size] != '"' && entry[5 + size] != '\r') {
				size++;
			}
			memcpy(name, entry + 5, 16);
			*length = n || e ? size : 0;
			from = start;
			if (its || start == BASIC_64) {
				return from;
			}
		}
		if (list[0] != l.directory) {
			break;
		}
		at = list[1];
	}
	return from;
}

bool c64Starts(struct ArqDisk* disk) {
	enum { CLOSED = 0x80, PROGRAM = 2 };
	struct Layout const l = layout(disk);
	uint8_t list[256], first[256];
	if (!disk || !sector(disk, l.directory, l.first, list)) {
		return false;
	}
	for (unsigned e = 0; e < 256; e += 32) {
		const uint8_t* const entry = list + e;
		if ((entry[2] & 0x87) == (CLOSED | PROGRAM) && entry[3] && entry[3] <= l.tracks && sector(disk, entry[3], entry[4], first)) {
			return true;
		}
	}
	return false;
}

bool c64Moves(struct ArqDisk* disk) {
	enum { HEAD = 4 };
	uint8_t first[256], name[16], other[16], itsFirst[256];
	if (!firstSector(disk, first, name) || !moved(first)) {
		return false;
	}
	// (Unless another is there to move BASIC and load it, by its name)
	unsigned size = 0;
	while (size < sizeof(name) && name[size] != 0xA0) {
		size++;
	}
	bool loaded = false, away = false;
	if (size && starter(disk, other, itsFirst, false, &away) && !away) {
		for (unsigned n = HEAD; n + size + 2 <= sizeof(itsFirst) && !loaded; n++) {
			loaded = itsFirst[n] == '"' && itsFirst[n + 1 + size] == '"' && !memcmp(itsFirst + n + 1, name, size);
		}
	}
	return !loaded;
}

// The CRC of the first sector of the disk's first program, or 0
static uint32_t firstCrc(struct ArqDisk* disk) {
	uint8_t first[256], name[16];
	return firstSector(disk, first, name) ? arqCrc32(first, sizeof(first)) : 0;
}

bool c64LoaderLaterCias(struct ArqDisk* disk) {
	// It waits for timer B in a loop of 9 cycles while the timer takes 126, so it always looks at the same moment of it: with the older
	// chip that's where the timer's flag gets lost, every time
	return firstCrc(disk) == 0xB998E73C;
}

unsigned c64StartsAt(struct ArqDisk* disk) {
	switch (firstCrc(disk)) {
	case 0xC5E06AC5: return 0x0812;  // (it's where BASIC's programs are, but its first line is empty: the code after it is what starts it)
	case 0x3BD64CE7: return 0x7400;  // (the only file on its disk, pictures and code: that's what calls all the rest)
	default: return 0;
	}
}

bool c64NamesDrive(struct ArqDisk* disk) {
	// It runs code in the drive from the buffer where the directory's first sector goes. Without the number, DOS has looked for a second
	// drive by then, and keeps that buffer for its map
	return firstCrc(disk) == 0xC2EAFE22;
}

unsigned c64LoaderHertz(struct ArqDisk* disk) {
	uint32_t const crc = firstCrc(disk);
	for (unsigned n = 0; n < sizeof(loaders) / sizeof(*loaders); n++) {
		if (loaders[n].crc == crc) {
			return loaders[n].hertz;
		}
	}
	return 0;
}

unsigned c64Starter(struct ArqDisk* disk, uint8_t name[16], bool again, bool* away) {
	uint8_t first[256];
	return starter(disk, name, first, again, away);
}
