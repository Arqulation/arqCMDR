/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The VIC-20 as one of the machines

#include "machine.h"
#include "palette.h"
#include "start.h"
#include "vic20.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static struct Vic20 vic20;
static const uint8_t *kernals[2];  // PAL's and NTSC's
int vic20Memory = -1;

enum { BASIC, KERNAL, KERNAL_NTSC, CHARS, DOS, ROMS };
static const struct MachineRom roms[ROMS] = {
	{ "the VIC-20's BASIC (basic-901486-01.bin)", VIC20_BASIC_SIZE, true,
		{ { "basic-901486-01.bin", 0xDB4C43C1 }, { "basic.901486-01.bin", 0xDB4C43C1 }, { "901486-01.ue11", 0xDB4C43C1 }, { "basic", 0xDB4C43C1 }, { NULL, 0 } } },
	{ "the VIC-20's KERNAL (kernal-901486-07.bin)", VIC20_KERNAL_SIZE, true,
		{ { "kernal-901486-07.bin", 0x4BE07CB4 }, { "kernal.901486-07.bin", 0x4BE07CB4 }, { "901486-07.ue12", 0x4BE07CB4 }, { "kernal", 0x4BE07CB4 }, { NULL, 0 } } },
	// (either does for both, with the picture or the clock a little off)
	{ "the American VIC-20's KERNAL (kernal-901486-06.bin)", VIC20_KERNAL_SIZE, false,
		{ { "kernal-901486-06.bin", 0xE5E7C174 }, { "kernal.901486-06.bin", 0xE5E7C174 }, { "901486-06.ue12", 0xE5E7C174 }, { "kernal", 0xE5E7C174 }, { NULL, 0 } } },
	{ "the VIC-20's characters (chargen-901460-03.bin)", VIC20_CHARS_SIZE, true,
		{ { "chargen-901460-03.bin", 0x83E032A6 }, { "characters.901460-03.bin", 0x83E032A6 }, { "901460-03.ud7", 0x83E032A6 }, { "chargen", 0x83E032A6 }, { NULL, 0 } } },
	{ "the 1541's DOS (dos1541-325302-01+901229-05.bin)", DRIVE_ROM_SIZE, false,
		{ { "dos1541-325302-01+901229-05.bin", 0x57224CDE }, { "dos1541", 0x57224CDE }, { "1541", 0x57224CDE }, { NULL, 0 } } },
};

// Where a cartridge's file goes, by its ending (.a0 is A000), or 0
static unsigned address(const char* name) {
	const char* const dot = strrchr(name, '.');
	char* end = NULL;
	unsigned long const page = dot && strlen(dot) == 3 ? strtoul(dot + 1, &end, 16) : 0;
	return end && !*end && page >= 0x20 && page < 0xC0 ? (unsigned) page << 8 : 0;
}

static bool ends(const char* name, const char* ending) {
	const char* const dot = strrchr(name, '.');
	return dot && !strcasecmp(dot + 1, ending);
}

// What a cartridge that starts by itself has at A004
static bool starts(const uint8_t* rom, size_t size) { return size >= 9 && !memcmp(rom + 4, "A0\xC3\xC2\xCD", 5); }

static unsigned claims(const struct MachineGame* g) {
	const struct MachinePart* const p = &g->parts[0];
	if (address(p->name)) {
		return 2;
	}
	if (ends(p->name, "prg") && p->size > 2) {
		unsigned const at = p->data[0] | p->data[1] << 8;
		return at == 0x1001 || at == 0x1201 || at == 0x0401 ? 2 : 0;
	}
	return ends(p->name, "bin") && (starts(p->data, p->size) || (p->size == 0x4000 && starts(p->data + 0x2000, 0x2000))) ? 2 : 0;
}

static void closeGame(void) {
	memset(vic20.cart, 0, sizeof(vic20.cart));
	vic20.cartLate = vic20.cartRam = false;
	vic20.deck.tape = NULL, vic20.program = NULL;
	vic20.drive.disk = NULL, vic20.drive.rom = NULL;
	vic20.roms = (struct Vic20Roms) { 0 };
	kernals[0] = kernals[1] = NULL;
}

static bool openGame(const struct MachineGame* g, const char** wrong) {
	enum { HALF = 0x2000, LAST = 0xA000 };
	vic20Init(&vic20);
	kernals[0] = g->roms[KERNAL] ? g->roms[KERNAL] : g->roms[KERNAL_NTSC];
	kernals[1] = g->roms[KERNAL_NTSC] ? g->roms[KERNAL_NTSC] : g->roms[KERNAL];
	vic20.roms = (struct Vic20Roms) { .basic = g->roms[BASIC], .kernal = kernals[0], .chars = g->roms[CHARS] };
	bool itself = false;
	for (unsigned n = 0; n < g->partCount; n++) {
		const struct MachinePart* const p = &g->parts[n];
		unsigned const at = address(p->name) ? address(p->name) : LAST;
		if (ends(p->name, "prg")) {
			vic20.program = p->data, vic20.programSize = p->size;
			vic20.expansion = (uint8_t) (p->size > 2 ? vic20Wants(p->data[0] | p->data[1] << 8) : 0);
			itself = true;
			break;
		}
		// A file of 16 KB is two chips, and the second is at A000 if that's what starts it
		bool const two = p->size == 2 * HALF && at != LAST && starts(p->data + HALF, HALF);
		bool const alone = p->size == 2 * HALF && !address(p->name);  // (a .bin of both: 6000 is where the first is, on all but a few)
		if (two || alone ? !vic20Cart(&vic20, alone ? 0x6000 : at, p->data, HALF) || !vic20Cart(&vic20, LAST, p->data + HALF, HALF)
			: !vic20Cart(&vic20, at, p->data, p->size)) {
			*wrong = "a VIC-20 cartridge has 2 to 16 KB, and its file's ending says where it goes, as .a0 or .60";
			return false;
		}
		itself |= two || alone || (at == LAST && starts(p->data, p->size));
	}
	if (g->partCount && !itself && !vic20.start) {
		// It's started with a SYS, which No-Intro's name says; else it's where the cartridge begins
		const char* const sys = strstr(g->parts[0].name, "(SYS ");
		vic20.start = sys ? (unsigned) atoi(sys + 5) : address(g->parts[0].name) ? address(g->parts[0].name) : LAST;
	}
	if (g->disk) {
		vic20.drive.rom = g->roms[DOS];
		vic20.drive.disk = g->disk;
		vic20.expansion = (uint8_t) vic20Wants(diskLoadsAt(g->disk));
	}
	vic20.deck.tape = g->tape;
	vic20.expansion = vic20Memory >= 0 ? (uint8_t) vic20Memory : vic20.expansion;
	return true;
}

static bool runs(void) { return vic20Runs(&vic20); }

static void setVideo(enum C64Video video) {
	vic20.video = video == C64_PAL || video == C64_PAL_N ? VIC20_PAL : VIC20_NTSC;
	vic20.roms.kernal = kernals[vic20.video == VIC20_NTSC];
}

static bool pal(void) { return vic20.video == VIC20_PAL; }
static void setAutostart(bool on) { vic20.autostart = on; }
static void power(void) { vic20Power(&vic20); }

static void frame(bool draw) {
	vic20.draw = draw;
	vic20Frame(&vic20);
}

static double frameHz(void) { return vic20FrameHz(&vic20); }
static double soundHz(void) { return vic20SoundHz(&vic20); }

static const int16_t* sound(size_t* samples) {
	*samples = vic20.samples;
	return vic20.sound;
}

static void picture(struct MachinePicture* out) {
	enum VicModel const model = pal() ? VIC_6561 : VIC_6560;
	unsigned const width = vicDots(model), height = vicRows(model), left = pal() ? 28 : 16, top = pal() ? 48 : 22;
	// (As the KERNAL has it, with 22 columns of 23 rows. A dot is a quarter of a cycle)
	*out = (struct MachinePicture) { .dots = vic20.picture[0], .pitch = VIC_DOTS_MOST, .width = width, .height = height, .left = left, .right = width - left - 176,
		.top = top, .bottom = height - top - 184, .aspect = (pal() ? 7375000.0 : 135000000.0 / 22.0) / (4.0 * vic20Hz(&vic20)) };
}

static void palette(uint32_t out[256]) { paletteVic(out); }
static void press(enum C64Key key, bool held) { vic20Key(&vic20, key, held); }

static void pads(uint8_t first, uint8_t second) {
	(void) second;
	vic20Pad(&vic20, first);
}

static unsigned stickPort(void) { return 0; }

static void pots(unsigned port, uint8_t x, uint8_t y) {
	if (!port) {
		vic20Pots(&vic20, x, y);
	}
}

static bool usesPaddles(void) { return vic20UsesPaddles(&vic20); }
static void insertTape(const struct ArqTape* tape) { vic20Tape(&vic20, tape); }
static bool tapeRuns(void) { return vic20.m.deck.moves && !vic20.m.deck.over; }
static void flushDrive(void) { driveFlush(&vic20.drive); }
static void insertDisk(struct ArqDisk* disk) { vic20Disk(&vic20, disk); }
static void loaded(void) { vic20Loaded(&vic20); }

const struct Machine machineVic20 = {
	.name = "VIC-20", .key = "vic20", .roms = roms, .romCount = ROMS, .tape = ARQ_TAPE_VIC20, .driveRom = DOS, .driveRomOr = DOS, .claims = claims, .open = openGame,
	.close = closeGame, .runs = runs, .setVideo = setVideo, .pal = pal, .setAutostart = setAutostart, .power = power, .frame = frame, .frameHz = frameHz,
	.soundHz = soundHz, .sound = sound, .picture = picture, .palette = palette, .press = press, .pads = pads, .padCount = 1, .stickPort = stickPort, .pots = pots,
	.usesPaddles = usesPaddles, .turned = &vic20.m.turned, .insertTape = insertTape, .tapeRuns = tapeRuns, .insertDisk = insertDisk, .drive = &vic20.drive.s, .driveSize = sizeof(vic20.drive.s), .driveMotor = &vic20.drive.s.motor,
	.driveFlush = flushDrive, .state = &vic20.m,
	.stateSize = sizeof(vic20.m), .loaded = loaded, .ram = vic20.m.ram, .ramSize = sizeof(vic20.m.ram),
};
