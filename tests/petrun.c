/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Runs the PET without a frontend: petrun ROMS [file] [-m MODEL] [-f frames] [-s every] [-o name] [-e] [-h] [-t] [-k FRAME:PLACE[:FRAMES]]
// ROMS is a folder with VICE's names for them. -m is 1, 2, 4 or 8: the BASIC, or the 8032. A .prg is loaded, a .tap or .wav played, a .d64 put in the 2031, whose ROM is dos2031. -s writes a picture every
// so many frames. -e ends with what a test program writes to 8BFF; -h prints a hash of all pictures and sound; -t prints the screen's text at
// the end. -k holds a key down for 6 or so many frames, by its line times 8 and its bit.

#include "../src/pet/pet.h"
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

static void rom(struct Pet* o, const char* folder, const char* name, unsigned at) {
	char path[1024];
	snprintf(path, sizeof(path), "%s/%s", folder, name);
	size_t size = 0;
	const uint8_t* const data = load(path, &size);
	for (size_t n = 0; data && n < size / 0x800; n++) {
		o->roms.at[(at - 0x9000) / 0x800 + n] = data + n * 0x800;
	}
}

static void picture(const struct Pet* o, const char* name, unsigned frame) {
	char path[1024];
	snprintf(path, sizeof(path), "%s-%06u.ppm", name, frame);
	FILE* const f = fopen(path, "wb");
	unsigned const w = petColumns(o) * 8 + 2 * PET_BORDER, h = petLines(o) + 2 * PET_BORDER;
	fprintf(f, "P6\n%u %u\n255\n", w, h);
	for (unsigned y = 0; y < h; y++) {
		for (unsigned x = 0; x < w; x++) {
			bool const on = o->picture[y][x];
			fputc(on ? 0x40 : 0, f), fputc(on ? 0xFF : 0, f), fputc(on ? 0x60 : 0, f);
		}
	}
	fclose(f);
}

int main(int argc, char** argv) {
	static struct Pet o;
	petInit(&o);
	if (argc < 2) {
		return 2;
	}
	const char *name = "pet", *file = NULL;
	unsigned frames = 600, every = 0, keys[64][3], keyCount = 0;
	bool ends = false, hashes = false, text = false;
	o.model = PET_4032;
	for (int i = 2; i < argc; i++) {
		const char* const a = argv[i];
		if (a[0] != '-') {
			file = a;
			continue;
		}
		switch (a[1]) {
		case 'm': i++; o.model = argv[i][0] == '1' ? PET_2001 : argv[i][0] == '2' ? PET_3032 : argv[i][0] == '8' ? PET_8032 : PET_4032; break;
		case 'f': frames = (unsigned) atoi(argv[++i]); break;
		case 's': every = (unsigned) atoi(argv[++i]); break;
		case 'o': name = argv[++i]; break;
		case 'e': ends = true; break;
		case 'h': hashes = true; break;
		case 't': text = true; break;
		case 'k': keyCount += keyCount < 64 && (keys[keyCount][2] = 6, sscanf(argv[++i], "%u:%u:%u", &keys[keyCount][0], &keys[keyCount][1], &keys[keyCount][2]) >= 2); break;
		default: return 2;
		}
	}
	static const struct { const char* name; unsigned at; } files[PET_MODELS][3] = {
		{ { "basic1", 0xC000 }, { "edit1g", 0xE000 }, { "kernal1", 0xF000 } }, { { "basic2", 0xC000 }, { "edit2g", 0xE000 }, { "kernal2", 0xF000 } },
		{ { "basic4", 0xB000 }, { "edit4g40", 0xE000 }, { "kernal4", 0xF000 } }, { { "basic4", 0xB000 }, { "edit4b80", 0xE000 }, { "kernal4", 0xF000 } },
	};
	for (unsigned n = 0; n < 3; n++) {
		rom(&o, argv[1], files[o.model][n].name, files[o.model][n].at);
	}
	char path[1024];
	size_t size = 0;
	snprintf(path, sizeof(path), "%s/chargen", argv[1]);
	o.roms.chars = load(path, &size);
	struct ArqTape* tape = NULL;
	if (file) {
		uint8_t* const data = load(file, &size);
		const char* const dot = strrchr(file, '.');
		if (data && dot && (!strcmp(dot, ".tap") || !strcmp(dot, ".wav"))) {
			tape = arqTapeOpen(data, size);
			if (tape && !arqTapeToPulses(tape)) {
				printf("nothing on the tape\n");
			}
		} else if (data && dot && (!strcmp(dot, ".d64") || !strcmp(dot, ".g64"))) {
			o.drive.disk = arqDiskOpenCommodore(data, size);
			snprintf(path, sizeof(path), "%s/dos2031", argv[1]);
			o.drive.rom = load(path, &size);
		} else {
			o.program = data, o.programSize = size;
		}
	}
	if (!petRuns(&o)) {
		printf("no ROMs\n");
		return 2;
	}
	petPower(&o);
	if (tape) {
		petTape(&o, tape);
	}
	uint32_t hash = 0;
	size_t samples = 0;
	unsigned frame = 0;
	for (; frame < frames && !(ends && o.told >= 0); frame++) {
		for (unsigned n = 0; n < keyCount; n++) {
			if (frame == keys[n][0] || frame == keys[n][0] + keys[n][2]) {
				petKey(&o, keys[n][1], frame == keys[n][0]);
			}
		}
		petFrame(&o);
		samples += o.samples;
		if (hashes) {
			hash = hash * 31 + arqCrc32(o.picture[0], sizeof(o.picture)) + 7 * arqCrc32((const uint8_t*) o.sound, o.samples * 2);
		}
		if (every && (frame + 1) % every == 0) {
			picture(&o, name, frame + 1);
		}
	}
	if (ends) {
		printf("%s\n", o.told < 0 ? "no answer" : o.told ? "FAIL" : "PASS");
	}
	for (unsigned y = 0; text && y < 25; y++) {
		char line[82];
		unsigned const w = petColumns(&o);
		for (unsigned x = 0; x < w; x++) {
			unsigned const c = o.m.screen[y * w + x] & 127;
			line[x] = (char) (c < 32 ? c + 64 : c < 64 ? c : c < 91 ? c + 32 : '#');
		}
		unsigned n = w;
		while (n && line[n - 1] == ' ') {
			n--;
		}
		line[n] = 0;
		if (n) {
			printf("|%s\n", line);
		}
	}
	printf("%u frames, %zu samples, pc %04X, clock %llu, hash %08X\n", frame, samples, o.m.cpu.pc, (unsigned long long) o.m.clock, hash);
	return ends && o.told != 0;
}
