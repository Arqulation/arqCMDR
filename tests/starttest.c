/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// Checks which program of a disk is found to start it. The disks are made here.
#include "start.h"

#include "crc32.h"

#include <stdio.h>
#include <string.h>

enum { SIZE = 683 * 256 };

static uint8_t image[SIZE];
static unsigned checks, failures;

static uint8_t* sectorAt(unsigned track, unsigned number) {
	unsigned at = number;
	for (unsigned t = 1; t < track; t++) {
		at += t < 18 ? 21 : t < 25 ? 19 : t < 31 ? 18 : 17;
	}
	return image + at * 256;
}

// A file whose first sector is the one with its place in the directory for a number, on track 17
static void add(unsigned place, unsigned type, const char* name, unsigned address, unsigned blocks) {
	uint8_t* const list = sectorAt(18, 1 + place / 8 * 3);
	uint8_t* const entry = list + place % 8 * 32;
	if (place && place % 8 == 0) {
		uint8_t* const before = sectorAt(18, 1 + (place / 8 - 1) * 3);
		before[0] = 18, before[1] = (uint8_t) (1 + place / 8 * 3);
	}
	list[0] = 0, list[1] = 0xFF;
	entry[2] = (uint8_t) type, entry[3] = 17, entry[4] = (uint8_t) place;
	memset(entry + 5, 0xA0, 16);
	memcpy(entry + 5, name, strlen(name));
	entry[30] = (uint8_t) blocks, entry[31] = (uint8_t) (blocks >> 8);
	uint8_t* const first = sectorAt(17, place);
	first[0] = blocks > 1 ? 17 : 0, first[1] = 0xFF, first[2] = (uint8_t) address, first[3] = (uint8_t) (address >> 8);
}

// Makes a program's first line SYS and this
static void sys(unsigned place, const char* to) {
	uint8_t* const first = sectorAt(17, place);
	first[8] = 0x9E;
	memcpy(first + 9, to, strlen(to) + 1);
}

static bool elsewhere;  // whether what was found last was saved from another place

static void checkAll(const char* what, const char* wanted, bool again) {
	uint8_t name[16];
	struct ArqDisk* const disk = arqDiskOpenCommodore(image, SIZE);
	unsigned const length = disk ? c64Starter(disk, name, again, &elsewhere) : 99;
	checks++;
	if (length != strlen(wanted) || (length <= 16 && memcmp(name, wanted, length))) {
		failures++;
		printf("%s: %.*s, not %s\n", what, length <= 16 ? (int) length : 0, (const char*) name, wanted);
	}
	if (disk) {
		arqDiskClose(disk);
	}
	memset(image, 0, SIZE);
}

static void check(const char* what, const char* wanted) { checkAll(what, wanted, false); }

// Whether a set of disks would start from this one
static void starts(const char* what, bool wanted) {
	struct ArqDisk* const disk = arqDiskOpenCommodore(image, SIZE);
	checks++;
	if (c64Starts(disk) != wanted) {
		failures++;
		printf("%s\n", what);
	}
	if (disk) {
		arqDiskClose(disk);
	}
	memset(image, 0, SIZE);
}

// A disk whose first program begins with a sector of this CRC (or one off it): its last four bytes are made to fit
static void loader(uint32_t crc, uint32_t off, unsigned wanted) {
	add(0, 0x82, "MAIN", 0x02ED, 1);
	uint8_t* const first = sectorAt(17, 0);
	uint32_t const was = arqCrc32(first, 256);
	uint32_t changes[32], bits[32];  // what each bit there changes in the CRC, which never depends on the rest: 32 equations
	for (unsigned b = 0; b < 32; b++) {
		first[252 + b / 8] = (uint8_t) (1u << b % 8);
		changes[b] = arqCrc32(first, 256) ^ was, bits[b] = 1u << b;
		first[252 + b / 8] = 0;
	}
	uint32_t last = 0;
	for (unsigned c = 0; c < 32; c++) {
		unsigned p = c;
		while (!(changes[p] >> c & 1)) {
			p++;
		}
		uint32_t const change = changes[p], bit = bits[p];
		changes[p] = changes[c], bits[p] = bits[c], changes[c] = change, bits[c] = bit;
		for (unsigned r = 0; r < 32; r++) {
			if (r != c && changes[r] >> c & 1) {
				changes[r] ^= change, bits[r] ^= bit;
			}
		}
	}
	for (unsigned c = 0; c < 32; c++) {
		last ^= (was ^ crc ^ off) >> c & 1 ? bits[c] : 0;
	}
	for (unsigned i = 0; i < 4; i++) {
		first[252 + i] = (uint8_t) (last >> i * 8);
	}
	struct ArqDisk* const disk = arqDiskOpenCommodore(image, SIZE);
	unsigned const hertz = disk ? c64LoaderHertz(disk) : 99;
	checks++;
	if (disk && c64LoaderLaterCias(disk) != ((crc ^ off) == 0xB998E73C)) {
		failures++;
		printf("a loader of CRC %08X: which CIAs\n", crc ^ off);
	}
	if (disk && c64StartsAt(disk) != ((crc ^ off) == 0xC5E06AC5 ? 0x812 : (crc ^ off) == 0x3BD64CE7 ? 0x7400 : 0)) {
		failures++;
		printf("a loader of CRC %08X: where it starts\n", crc ^ off);
	}
	if (disk && c64NamesDrive(disk) != ((crc ^ off) == 0xC2EAFE22)) {
		failures++;
		printf("a loader of CRC %08X: whether the drive is named\n", crc ^ off);
	}
	if (hertz != wanted) {
		failures++;
		printf("a loader of CRC %08X: %u Hz, not %u\n", crc ^ off, hertz, wanted);
	}
	if (disk) {
		arqDiskClose(disk);
	}
	memset(image, 0, SIZE);
}

// A disk whose first program has a first line of so many bytes, from its address on
static void movesWith(unsigned blocks, const char* other, unsigned address, unsigned next, unsigned line, bool ended, bool wanted) {
	add(0, 0x82, "MAIN", address, blocks);
	if (other) {
		add(1, 0x82, "OTHER", 0x0801, 1);
		memcpy(sectorAt(17, 1) + 100, other, strlen(other));
	}
	uint8_t* const first = sectorAt(17, 0);
	memset(first + 4, 0x99, 252);
	first[4] = (uint8_t) next, first[5] = (uint8_t) (next >> 8), first[6] = (uint8_t) line, first[7] = (uint8_t) (line >> 8);
	if (ended && next > address && next - address <= 252) {
		first[4 + next - address - 1] = 0;
	}
	struct ArqDisk* const disk = arqDiskOpenCommodore(image, SIZE);
	checks++;
	if (!disk || c64Moves(disk) != wanted) {
		failures++;
		printf("a program at %04X, next line at %04X: should%s move\n", address, next, wanted ? "" : "n't");
	}
	if (disk) {
		arqDiskClose(disk);
	}
	memset(image, 0, SIZE);
}

static void moves(unsigned address, unsigned next, unsigned line, bool ended, bool wanted) {
	movesWith(1, NULL, address, next, line, ended, wanted);
}

int main(void) {
	movesWith(121, "\"MAIN\",8", 0x1001, 0x100D, 1, true, false);
	movesWith(5, "\"MAINS\",8 MAIN", 0x0401, 0x040C, 1, true, true);
	movesWith(1, "", 0x7001, 0x700C, 1, true, true);
	moves(0x0401, 0x040C, 100, true, true);
	moves(0x1C01, 0x1CFD, 10, true, true);
	moves(0x0801, 0x080C, 10, true, false);
	moves(0x0401, 0x040C, 100, false, false);
	moves(0x0401, 0x040C, 64000, true, false);
	moves(0x0401, 0x04FF, 10, true, false);
	moves(0x0301, 0x030C, 10, true, false);
	moves(0x4000, 0x400C, 10, true, true);
	moves(0x0800, 0x080C, 10, false, false);
	moves(0x4001, 0x3000, 10, true, false);
	loader(0x7930A370, 0, 60);
	loader(0x6761A41E, 0, 50);
	loader(0x6761A41E, 1, 0);
	loader(0xB998E73C, 0, 0);
	loader(0xB998E73C, 1, 0);
	loader(0xC2EAFE22, 0, 0);
	loader(0xC5E06AC5, 0, 0);
	loader(0xC5E06AC5, 1, 0);
	loader(0x3BD64CE7, 0, 0);
	loader(0xC2EAFE22, 1, 0);
	starts("nothing to start on an empty disk", false);
	add(0, 0x81, "TEXT", 0x0801, 1), add(1, 0x02, "OPEN", 0x0801, 1), add(2, 0x83, "OTHER", 0x0801, 1);
	starts("nor on one without programs", false);
	add(0, 0x81, "TEXT", 0x0801, 1), add(3, 0xC2, "MAIN", 0x7000, 81);
	starts("but on one with a program", true);
	check("an empty disk", "");
	add(0, 0x82, "MAIN", 0x7000, 81);
	check("no BASIC", "");
	add(0, 0x82, "MAIN", 0x7000, 81), add(1, 0x82, "LOADER", 0x0801, 1);
	check("the one after", "LOADER");
	add(0, 0x82, "MAIN", 0x7000, 81), add(1, 0x82, "LEVELS", 0x0801, 300), add(2, 0xC2, "A NAME OF SIXTEEN"+1, 0x0801, 2), add(3, 0x82, "LATER", 0x0801, 2);
	check("the smallest, and the first of those", " NAME OF SIXTEEN");
	add(0, 0x82, "MAIN", 0x7000, 81), add(1, 0x02, "OPEN", 0x0801, 1), add(2, 0x81, "TEXT", 0x0801, 1), add(3, 0x80, "GONE", 0x0801, 1), add(4, 0x82, "A\"B", 0x0801, 1), add(5, 0x82, "GOOD", 0x0801, 9);
	check("only whole programs that can be typed", "GOOD");
	for (unsigned n = 0; n < 12; n++) {
		add(n, 0x82, "DATA", 0x4000, 5);
	}
	add(12, 0x82, "START", 0x0801, 1);
	check("in the directory's second sector", "START");
	add(0, 0x82, "MAIN", 0x7000, 81), add(1, 0x82, "SHORT", 0x0801, 1), add(2, 0x82, "STACK", 0x0100, 2), add(3, 0x82, "LATER", 0x02A7, 1);
	check("the first that starts itself", "STACK");
	static const uint8_t load[] = { 0x0C, 0x08, 10, 0, 0x99, '"', 0x93, '"', 0, 0x20, 0x08, 20, 0, 0x93, '"', 'A', '"', 0 };
	add(0, 0x82, "MAIN", 0x7000, 81), add(1, 0x82, "STACK", 0x0100, 2), add(2, 0x82, "LOADS", 0x0801, 3);
	memcpy(sectorAt(17, 2) + 4, load, sizeof(load));
	check("BASIC that loads the rest before it", "LOADS");
	add(0, 0x82, "MAIN", 0x7000, 81), add(1, 0x82, "STACK", 0x0100, 2), add(2, 0x82, "PRINTS", 0x0801, 3);
	memcpy(sectorAt(17, 2) + 4, load, 9);
	check("but not BASIC that only clears the screen", "STACK");
	add(0, 0x82, "SCORES", 0x0801, 1), add(1, 0x82, "PRINTS", 0x0801, 1), add(2, 0x82, "LOADS", 0x0801, 3);
	memcpy(sectorAt(17, 0) + 4, load, 9), memcpy(sectorAt(17, 1) + 4, load, 9), memcpy(sectorAt(17, 2) + 4, load, sizeof(load));
	checkAll("another that loads more, after the first did nothing", "LOADS", true);
	add(0, 0x82, "ONLY", 0x0801, 3), memcpy(sectorAt(17, 0) + 4, load, sizeof(load));
	checkAll("not the first again", "", true);
	add(0, 0x82, "MAIN", 0x7000, 81), add(1, 0x82, "LINE", 0x0801, 3), add(2, 0x82, "VECTORS", 0x032C, 3);
	check("one over a vector", "VECTORS");
	add(0, 0x82, "MAIN", 0x7000, 81), add(1, 0x82, "BUFFER", 0x0334, 1), add(2, 0x82, "LINE", 0x0801, 3), add(3, 0x82, "ZERO", 0x00FF, 1);
	check("not one beside the vectors or the stack", "LINE");
	add(0, 0x82, "MAIN", 0x7000, 81), add(1, 0x82, "LOW", 0x0202, 1), add(2, 0x82, "LINE", 0x0801, 3);
	sectorAt(17, 1)[1] = 0x80;
	check("not one that ends before the vectors", "LINE");
	add(0, 0x82, "MAIN", 0x0200, 2), add(1, 0x82, "LINE", 0x0801, 3);
	check("not the first again", "LINE");
	add(0, 0x82, "MAIN", 0x09E0, 5), add(1, 0x82, "START", 0x0801, 1), add(2, 0x82, "ALL", 0x0801, 8);
	sys(1, "9728");
	check("not a SYS to what isn't there", "ALL");
	add(0, 0x82, "MAIN", 0x2500, 5), add(1, 0x82, "START", 0x0801, 1), add(2, 0x82, "ALL", 0x0801, 8);
	sys(1, " 9728");
	check("a SYS to the first program", "START");
	add(0, 0x82, "MAIN", 0x7000, 5), add(1, 0x82, "START", 0x0801, 1), add(2, 0x82, "ALL", 0x0801, 8);
	sys(1, "2061");
	check("a SYS to itself", "START");
	static const uint8_t vic[] = { 0x0D, 0x10, 10, 0, 0x97, ' ', '1', ',', '2', 0, 0, 0, 0 };
	add(0, 0x82, "MAIN", 0x2500, 178), add(1, 0x82, "AWAY", 0x1001, 1), add(2, 0x82, "CODE", 0x0428, 1);
	memcpy(sectorAt(17, 1) + 4, vic, sizeof(vic)), sectorAt(17, 1)[4] = 0x0B;
	check("BASIC saved from another place", "AWAY");
	checks++, failures += !elsewhere;
	add(0, 0x82, "MAIN", 0x2500, 178), add(1, 0x82, "AWAY", 0x1001, 1), add(2, 0x82, "HERE", 0x0801, 9);
	memcpy(sectorAt(17, 1) + 4, vic, sizeof(vic)), sectorAt(17, 1)[4] = 0x0B;
	check("but not where some is at its place", "HERE");
	checks++, failures += elsewhere;
	add(0, 0x82, "MAIN", 0x2500, 178), add(1, 0x82, "AWAY", 0x1001, 1), add(2, 0x82, "STACK", 0x0100, 2);
	memcpy(sectorAt(17, 1) + 4, vic, sizeof(vic)), sectorAt(17, 1)[4] = 0x0B;
	check("nor where one starts itself", "STACK");
	add(0, 0x82, "AWAY", 0x1001, 1), memcpy(sectorAt(17, 0) + 4, vic, sizeof(vic)), sectorAt(17, 0)[4] = 0x0B;
	check("nor the first itself", "");
	printf("%u checks, %u failures\n", checks, failures);
	return failures != 0;
}
