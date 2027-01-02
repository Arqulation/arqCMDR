/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Runs the C128 without a frontend: c128run ROMS [file] [-n] [-f frames] [-s every] [-o name] [-e] [-h] [-l] [-i] [-t TEXT] [-k FRAME:KEY[:FRAMES]] [-K FRAME:KEY[:FRAMES]]
// ROMS is a folder with basic64, kernal64, chargen, basiclo, basichi, kernal and maybe dos1541. A .prg is loaded, others go in the drive.
// -n: NTSC. -s: a picture every so many frames. -e ends with what a test program writes to D7FF; -h prints a hash of all pictures and sound.
// -w starts it with the 80-column screen.
// -d starts the program or disk no sooner than this frame.
// -4 gives the drive the 1541's DOS.
// -i lists the addresses it waits at.
// -t types a line at frame 250 (/ is Return). -k holds a key by its number in enum C64Key, -K one in enum C128Key. -l saves and loads the state before every frame.
// The text on its 40-column screen is printed at the end.

#include "../src/c128/c128.h"
#include "../src/palette.h"
#include "crc32.h"
#include "rom.h"
#include "t64.h"

#include <ctype.h>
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
	if (!data || got != size) {
		printf("no %s\n", path);
		return NULL;
	}
	return data;
}

static void picture(const struct C128* o, const char* name, unsigned frame) {
	char path[1024];
	snprintf(path, sizeof(path), "%s-%06u.ppm", name, frame);
	FILE* const f = fopen(path, "wb");
	if (!f) {
		return;
	}
	uint32_t colors[16];
	paletteVic2(colors);
	fprintf(f, "P6\n%d %u\n255\n", VIC2_DOTS, c128Rows(o));
	for (unsigned y = 0; y < c128Rows(o); y++) {
		for (unsigned x = 0; x < VIC2_DOTS; x++) {
			uint32_t const c = colors[o->picture[y][x] & 15];
			fputc((int) (c >> 16), f), fputc((int) (c >> 8 & 255), f), fputc((int) (c & 255), f);
		}
	}
	fclose(f);
}

// The 80-column chip's, each line twice
static void pictureWide(const struct C128* o, const char* name, unsigned frame) {
	char path[1024];
	snprintf(path, sizeof(path), "%s-w%06u.ppm", name, frame);
	FILE* const f = fopen(path, "wb");
	if (!f) {
		return;
	}
	fprintf(f, "P6\n%d %d\n255\n", VDC_DOTS, 2 * 320);
	for (unsigned y = 0; y < 2 * 320; y++) {
		for (unsigned x = 0; x < VDC_DOTS; x++) {
			unsigned const c = o->wide[y / 2][x], light = c & 1 ? 85 : 0;
			fputc((int) ((c & 8 ? 170 : 0) + light), f), fputc((int) ((c & 4 ? 170 : 0) + light), f), fputc((int) ((c & 2 ? 170 : 0) + light), f);
		}
	}
	fclose(f);
}

static void screen(const struct C128* o) {
	for (unsigned y = 0; y < 25; y++) {
		char line[41] = { 0 };
		for (unsigned x = 0; x < 40; x++) {
			uint8_t const c = o->m.ram[0x400 + 40 * y + x] & 0x7F;
			line[x] = (char) (c < 32 ? c + 64 : c < 64 ? c : '.');
		}
		for (unsigned x = 40; x && line[x - 1] == ' '; x--) {
			line[x - 1] = 0;
		}
		if (line[0]) {
			printf("|%s\n", line);
		}
	}
}

int main(int argc, char** argv) {
	static struct C128 o;
	static struct C128Machine kept;
	c128Init(&o);
	if (argc < 2) {
		return 2;
	}
	const char *name = "c128", *type = NULL;
	unsigned frames = 300, every = 0, later = 0, keys[32][4], keyCount = 0;
	bool ends = false, hashes = false, keeps = false, wide = false, old = false, idle = false;
	for (int i = 2; i < argc; i++) {
		const char* const a = argv[i];
		if (a[0] != '-') {
			size_t size = 0;
			uint8_t* const data = load(a, &size);
			if (!data) {
				printf("can't read %s\n", a);
				return 2;
			}
			if (strstr(a, ".prg")) {
				o.program = data, o.programSize = size;
			} else if (strstr(a, ".t64")) {
				o.program = t64Program(data, size, &o.programSize);
			} else if (strstr(a, ".tap")) {
				o.tape = arqTapeOpen(data, size);
			} else if (strstr(a, ".bin") || strstr(a, ".crt")) {
				static uint8_t rom[C128_ROM_SIZE];
				if (!c128RomOpen(data, size, rom)) {
					printf("no cartridge: %s\n", a);
					return 2;
				}
				o.roms.external = rom;
			} else {
				o.drive.disk = arqDiskOpenCommodore(data, size);
				o.drive.disk = o.drive.disk ? o.drive.disk : arqDiskOpenSectors(data, size > 819200 ? 819200 : size, 2, 10, 2);
			}
			continue;
		}
		switch (a[1]) {
		case 'n': o.video = C64_NTSC; break;
		case 'e': ends = true; break;
		case 'h': hashes = true; break;
		case 'l': keeps = true; break;
		case '4': old = true; break;
		case 'd': later = (unsigned) atoi(argv[++i]); break;
		case 'w': wide = true; break;
		case 'i': idle = true; break;
		case 'f': frames = (unsigned) atoi(argv[++i]); break;
		case 's': every = (unsigned) atoi(argv[++i]); break;
		case 'o': name = argv[++i]; break;
		case 't': type = argv[++i]; break;
		case 'k': case 'K':
			if (keyCount < 32) {
				keys[keyCount][2] = 10, keys[keyCount][3] = a[1] == 'K';
				keyCount += sscanf(argv[++i], "%u:%u:%u", &keys[keyCount][0], &keys[keyCount][1], &keys[keyCount][2]) >= 2;
			}
			break;
		}
	}
	o.roms.basic = rom(argv[1], "basic64", C64_BASIC_SIZE);
	o.roms.kernal = rom(argv[1], "kernal64", C64_KERNAL_SIZE);
	o.roms.chars = rom(argv[1], "chargen", C128_CHARS_SIZE);
	o.roms.basicLow = rom(argv[1], "basiclo", C128_BASIC_SIZE);
	o.roms.basicHigh = rom(argv[1], "basichi", C128_BASIC_SIZE);
	o.roms.kernal128 = rom(argv[1], "kernal", C128_KERNAL_SIZE);
	o.drive.rom = o.drive.disk && !old ? rom(argv[1], "dos1571", DRIVE_1571_ROM_SIZE) : NULL;
	if (o.drive.disk && !o.drive.rom) {
		static uint8_t twice[DRIVE_1571_ROM_SIZE];
		const uint8_t* const dos = rom(argv[1], "dos1541", DRIVE_ROM_SIZE);
		if (dos) {
			memcpy(twice, dos, DRIVE_ROM_SIZE), memcpy(twice + DRIVE_ROM_SIZE, dos, DRIVE_ROM_SIZE);
			o.drive.rom = twice;
		}
	}
	o.drive.small.rom = o.drive.disk && drive81Takes(o.drive.disk) ? rom(argv[1], "dos1581", DRIVE_1581_ROM_SIZE) : NULL;
	if (!c128Runs(&o)) {
		return 2;
	}
	c128More(&o, C128_KEY_80_COLUMNS, wide);
	c128Power(&o);
	uint32_t hash = 0;
	unsigned frame = 0;
	for (; frame < frames && !(ends && o.told >= 0); frame++) {
		for (unsigned n = 0; n < keyCount; n++) {
			if (frame == keys[n][0] || frame == keys[n][0] + keys[n][2]) {
				bool const down = frame == keys[n][0];
				if (keys[n][3]) {
					c128More(&o, (enum C128Key) keys[n][1], down);
				} else {
					c128Key(&o, (enum C64Key) keys[n][1], down);
				}
			}
		}
		if (type && frame >= 250 && !(frame % 20) && *type && (c128Ready(&o) || *type == '~')) {
			type += *type == '~';  // (a ~ types on without waiting)
			char part[11] = { 0 };
			for (unsigned n = 0; n < 10 && *type; n++, type++) {
				part[n] = (char) (*type == '/' ? '\r' : toupper((unsigned char) *type));
			}
			c128Type(&o, part);
		}
		o.autostart = frame >= later;
		if (keeps) {
			static struct Drive71State drive;
			if (o.drive.rom) {
				drive71Flush(&o.drive);
			}
			kept = o.m, drive = o.drive.s;
			memset(&o.m, 0xA5, sizeof(o.m));
			memset(&o.drive.s, 0xA5, sizeof(o.drive.s));
			o.m = kept, o.drive.s = drive;
			c128Loaded(&o);
		}
		o.drawWide = wide || every;  // (as in the core, which draws the screen that's shown)
		c128Frame(&o);
		if (hashes) {
			hash = hash * 31 + arqCrc32((const uint8_t*) o.picture, sizeof(o.picture)) + 7 * arqCrc32((const uint8_t*) o.sound, o.samples * 2);
			hash += wide ? 3 * arqCrc32(o.wide[0], sizeof(o.wide)) : 0;
		}
		if (every && !((frame + 1) % every)) {
			picture(&o, name, frame + 1);
			pictureWide(&o, name, frame + 1);
		}
	}
	screen(&o);
	if (idle) {
		// Where the 8502 is while nothing happens, for c128Ready
		static uint32_t at[0x10000];
		for (unsigned n = 0; n < 200000; n++) {
			c128Step(&o);
			at[o.m.cpu.pc]++;
		}
		for (unsigned a = 0; a < 0x10000; a++) {
			if (at[a] > 2000) {
				printf("%04X %u\n", a, at[a]);
			}
		}
	}
	if (ends) {
		printf("%s\n", o.told < 0 ? "no answer" : o.told ? "FAIL" : "PASS");
	}
	printf("%u frames, %s, mode %02X, config %02X, 8502 at %04X%s, Z80 at %04X, hash %08X\n", frame, c128Ready(&o) ? "ready" : "busy", o.m.mmu.mode, o.m.mmu.config,
		o.m.cpu.pc, o.m.cpu.jammed ? " (jammed)" : "", o.m.second.pc, hash);
	return 0;
}
