/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Runs the Plus/4 or the C16 without a frontend: p4run ROMS [file] [-n] [-6] [-f frames] [-s every] [-o name] [-e] [-h] [-p FRAME:HEX] [-q FRAME:HEX]
// [-k FRAME:KEY[:FRAMES]] [-d FILE]
// ROMS is a folder with basic, kernal, maybe kernal.005 (NTSC's), 3plus1lo, 3plus1hi and dos1541. A .prg is loaded, .tap played, .d64 and the
// like put in the drive. -6 is a C16. -p and -q are the joysticks. -e ends with what a test program writes to FDCF; -h prints a hash of all
// pictures and sound. -k presses a key for 10 or so many frames, by its number in enum C64Key. -d writes the RAM at the end.

#include "../src/plus4/plus4.h"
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
	uint8_t* const data = malloc(1 << 27);
	*size = fread(data, 1, 1 << 27, f);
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

static void picture(const struct Plus4* o, const char* name, unsigned frame) {
	char path[1024];
	snprintf(path, sizeof(path), "%s-%06u.ppm", name, frame);
	FILE* const f = fopen(path, "wb");
	uint32_t colors[128];
	paletteTed(colors);
	fprintf(f, "P6\n%u %u\n255\n", TED_DOTS, tedRows(o->ntsc));
	for (unsigned y = 0; y < tedRows(o->ntsc); y++) {
		for (unsigned x = 0; x < TED_DOTS; x++) {
			uint32_t const c = colors[o->picture[y][x] & 127];
			fputc(c >> 16, f), fputc(c >> 8 & 255, f), fputc(c & 255, f);
		}
	}
	fclose(f);
}

int main(int argc, char** argv) {
	static struct Plus4 o;
	plus4Init(&o);
	if (argc < 2) {
		return 2;
	}
	const char *name = "p4", *dump = NULL;
	unsigned frames = 300, every = 0, pads[64][3], padCount = 0, keys[64][3], keyCount = 0;
	bool ends = false, hashes = false;
	struct ArqTape* tape = NULL;
	for (int i = 2; i < argc; i++) {
		const char* const a = argv[i];
		if (a[0] == '-') {
			switch (a[1]) {
			case 'n': o.ntsc = true; break;
			case '6': o.small = true; break;
			case 'e': ends = true; break;
			case 'h': hashes = true; break;
			case 'f': frames = (unsigned) atoi(argv[++i]); break;
			case 's': every = (unsigned) atoi(argv[++i]); break;
			case 'k': keyCount += keyCount < 64 && (keys[keyCount][2] = 10, sscanf(argv[++i], "%u:%u:%u", &keys[keyCount][0], &keys[keyCount][1], &keys[keyCount][2]) >= 2); break;
			case 'd': dump = argv[++i]; break;
			case 'o': name = argv[++i]; break;
			case 'p': case 'q':
				pads[padCount & 63][2] = a[1] == 'q';
				padCount += padCount < 63 && sscanf(argv[++i], "%u:%x", &pads[padCount][0], &pads[padCount][1]) == 2;
				break;
			}
			continue;
		}
		size_t size = 0;
		uint8_t* const data = load(a, &size);
		const char* const dot = strrchr(a, '.');
		if (!data || !dot) {
			printf("can't read %s\n", a);
			return 2;
		}
		if (!strcmp(dot, ".prg")) {
			o.program = data, o.programSize = size;
		} else if (!strcmp(dot, ".crt") || !strcmp(dot, ".bin")) {
			static uint8_t cartridge[0x8000];
			if (!plus4Cartridge(&o, data, size, cartridge)) {
				printf("not a cartridge\n");
				return 2;
			}
		} else if (!strcmp(dot, ".tap") || !strcmp(dot, ".wav")) {
			tape = arqTapeOpen(data, size);
			if (tape && !arqTapeToPulses(tape)) {
				printf("nothing on the tape\n");
			}
			arqTapeEvenHalves(tape);
		} else {
			o.drive.disk = arqDiskOpenCommodore(data, size);
		}
	}
	o.startsAt = argc > 2 ? plus4StartIn(argv[2]) : 0;
	o.roms.low[0] = rom(argv[1], "basic", PLUS4_ROM_SIZE);
	o.roms.high[0] = rom(argv[1], o.ntsc ? "kernal.005" : "kernal", PLUS4_ROM_SIZE);
	if (!o.small) {
		o.roms.low[1] = rom(argv[1], "3plus1lo", PLUS4_ROM_SIZE), o.roms.high[1] = rom(argv[1], "3plus1hi", PLUS4_ROM_SIZE);
	}
	o.drive.rom = o.drive.disk ? rom(argv[1], "dos1541", DRIVE_ROM_SIZE) : NULL;
	if (!plus4Runs(&o)) {
		printf("no ROMs\n");
		return 2;
	}
	plus4Power(&o);
	if (tape) {
		plus4Tape(&o, tape);
	}
	uint32_t hash = 0;
	size_t samples = 0;
	unsigned frame = 0;
	uint8_t held[2] = { 0, 0 };
	for (; frame < frames && !(ends && o.told >= 0); frame++) {
		for (unsigned n = 0; n < padCount; n++) {
			if (pads[n][0] == frame) {
				held[pads[n][2]] = (uint8_t) pads[n][1];
				plus4Pads(&o, held[0], held[1]);
			}
		}
		for (unsigned n = 0; n < keyCount; n++) {
			if (frame == keys[n][0] || frame == keys[n][0] + keys[n][2]) {
				plus4Key(&o, (enum C64Key) keys[n][1], frame == keys[n][0]);
			}
		}
		plus4Frame(&o);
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
		fwrite(o.m.ram, 1, sizeof(o.m.ram), f);
		fclose(f);
	}
	printf("%u frames, %zu samples, pc %04X, hash %08X\n", frame, samples, o.m.cpu.pc, hash);
	return 0;
}
