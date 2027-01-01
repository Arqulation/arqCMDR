/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Runs the VIC-20 without a frontend: vicrun ROMS [file[@address]...] [-n] [-m expansion] [-f frames] [-s every] [-o name] [-e] [-h] [-S address] [-p FRAME:HEX]
// [-k FRAME:KEY[:FRAMES]] [-x FRAME:VALUE] [-d FILE]
// ROMS is a folder with basic, kernal, chargen and maybe dos1541. A .prg is loaded, .tap played, .d64 and the like put in the drive, others are
// cartridges. -e ends with what a test program writes to 910F; -h prints a hash of all pictures and sound. -k presses a key for 10
// or so many frames, by its number in enum C64Key, and -x turns both paddles. -d writes the RAM at the end.

#include "../src/vic20/vic20.h"
#include "../src/palette.h"
#include "crc32.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t* load(const char* path, size_t* size) {
	FILE* const f = fopen(path, "rb");
	if (!f) {
		return NULL;
	}
	uint8_t* const data = malloc(1 << 22);
	*size = fread(data, 1, 1 << 22, f);
	fclose(f);
	return data;
}

static uint8_t* rom(const char* folder, const char* name, size_t size) {
	char path[1024];
	snprintf(path, sizeof(path), "%s/%s", folder, name);
	size_t got = 0;
	uint8_t* const data = load(path, &got);
	return got == size ? data : NULL;
}

static void picture(const struct Vic20* o, const char* name, unsigned frame) {
	char path[1024];
	snprintf(path, sizeof(path), "%s-%06u.ppm", name, frame);
	FILE* const f = fopen(path, "wb");
	uint32_t colors[16];
	paletteVic(colors);
	enum VicModel const model = o->video == VIC20_NTSC ? VIC_6560 : VIC_6561;
	fprintf(f, "P6\n%u %u\n255\n", vicDots(model), vicRows(model));
	for (unsigned y = 0; y < vicRows(model); y++) {
		for (unsigned x = 0; x < vicDots(model); x++) {
			uint32_t const c = colors[o->picture[y][x] & 15];
			fputc(c >> 16, f), fputc(c >> 8 & 255, f), fputc(c & 255, f);
		}
	}
	fclose(f);
}

int main(int argc, char** argv) {
	static struct Vic20 o;
	vic20Init(&o);
	if (argc < 2) {
		return 2;
	}
	o.roms.basic = rom(argv[1], "basic", VIC20_BASIC_SIZE);
	o.roms.chars = rom(argv[1], "chargen", VIC20_CHARS_SIZE);
	const char* name = "vic";
	unsigned frames = 300, every = 0, pads[64][2], padCount = 0;
	int memory = -1;
	const char* dump = NULL;
	unsigned keys[64][3], keyCount = 0, potFrom = ~0u, potX = 255;
	bool ends = false, hashes = false;
	struct ArqTape* tape = NULL;
	for (int i = 2; i < argc; i++) {
		const char* const a = argv[i];
		if (a[0] == '-') {
			switch (a[1]) {
			case 'n': o.video = VIC20_NTSC; break;
			case 'e': ends = true; break;
			case 'h': hashes = true; break;
			case 'm': memory = atoi(argv[++i]); break;
			case 'f': frames = (unsigned) atoi(argv[++i]); break;
			case 's': every = (unsigned) atoi(argv[++i]); break;
			case 'k': keyCount += keyCount < 64 && (keys[keyCount][2] = 10, sscanf(argv[++i], "%u:%u:%u", &keys[keyCount][0], &keys[keyCount][1], &keys[keyCount][2]) >= 2); break;
			case 'x': potFrom = 0, potX = 255, sscanf(argv[++i], "%u:%u", &potFrom, &potX); break;
			case 'd': dump = argv[++i]; break;
			case 'S': o.start = (unsigned) atoi(argv[++i]); break;
			case 'o': name = argv[++i]; break;
			case 'p': padCount += padCount < 64 && sscanf(argv[++i], "%u:%x", &pads[padCount][0], &pads[padCount][1]) == 2; break;
			}
			continue;
		}
		char path[1024];
		snprintf(path, sizeof(path), "%s", a);
		char* const at = strrchr(path, '@');
		if (at) {
			*at = 0;
		}
		size_t size = 0;
		uint8_t* const data = load(path, &size);
		const char* const dot = strrchr(path, '.');
		if (!data || !dot) {
			printf("can't read %s\n", path);
			return 2;
		}
		if (!strcmp(dot, ".prg")) {
			o.program = data, o.programSize = size;
			o.expansion = (uint8_t) vic20Wants(data[0] | data[1] << 8);
		} else if (!strcmp(dot, ".tap")) {
			tape = arqTapeOpen(data, size);
		} else if (!strcmp(dot, ".d64") || !strcmp(dot, ".g64") || !strcmp(dot, ".nib")) {
			o.drive.disk = arqDiskOpenCommodore(data, size);
		} else if (!vic20Cart(&o, (unsigned) strtoul(at ? at + 1 : "a000", NULL, 16), data, size)) {
			printf("%s doesn't fit\n", path);
			return 2;
		}
	}
	o.roms.kernal = rom(argv[1], o.video == VIC20_NTSC ? "kernal-ntsc" : "kernal", VIC20_KERNAL_SIZE);
	o.drive.rom = o.drive.disk ? rom(argv[1], "dos1541", DRIVE_ROM_SIZE) : NULL;
	o.expansion = memory >= 0 ? (uint8_t) memory : o.expansion;
	if (!vic20Runs(&o)) {
		printf("no ROMs\n");
		return 2;
	}
	vic20Power(&o);
	if (tape) {
		vic20Tape(&o, tape);
	}
	uint32_t hash = 0;
	size_t samples = 0;
	unsigned frame = 0;
	for (; frame < frames && !(ends && o.told >= 0); frame++) {
		for (unsigned n = 0; n < padCount; n++) {
			if (pads[n][0] == frame) {
				vic20Pad(&o, (uint8_t) pads[n][1]);
			}
		}
		for (unsigned n = 0; n < keyCount; n++) {
			if (frame == keys[n][0] || frame == keys[n][0] + keys[n][2]) {
				vic20Key(&o, (enum C64Key) keys[n][1], frame == keys[n][0]);
			}
		}
		if (frame == potFrom) {
			vic20Pots(&o, (uint8_t) potX, (uint8_t) potX);
		}
		vic20Frame(&o);
		samples += o.samples;
		if (hashes) {
			hash = hash * 31 + arqCrc32((const uint8_t*) o.picture, sizeof(o.picture)) + 7 * arqCrc32((const uint8_t*) o.sound, o.samples * 2);
		}
		if (every && !((frame + 1) % every)) {
			picture(&o, name, frame + 1);
		}
	}
	if (ends) {
		printf("%s\n", o.told < 0 ? "no answer" : o.told ? "FAIL" : "PASS");
	}
	FILE* const f = dump ? fopen(dump, "wb") : NULL;
	if (f) {
		for (unsigned n = 0; n < 0x10000; n++) {
			fputc(o.m.ram[n & (sizeof(o.m.ram) - 1)], f);
		}
		fclose(f);
	}
	if (vic20UsesPaddles(&o)) {
		printf("it reads the paddles all the time\n");
	}
	printf("%u frames, %zu samples, pc %04X, hash %08X\n", frame, samples, o.m.cpu.pc, hash);
	return 0;
}
