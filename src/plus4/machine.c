/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The Plus/4 and the C16 as two of the machines

#include "machine.h"
#include "palette.h"
#include "plus4.h"
#include "../c128/rom.h"
#include "t64.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

static struct Plus4 plus4;
static uint8_t cartridge[C128_ROM_SIZE];
static uint8_t* unpacked;          // a .t64's program
static const uint8_t* kernals[2];  // PAL's and NTSC's

// (The C16 hasn't the last two)
enum { BASIC, KERNAL, KERNAL_NTSC, DOS, PROGRAMS_LOW, PROGRAMS_HIGH, ROMS, ROMS_C16 = PROGRAMS_LOW };
static const struct MachineRom roms[ROMS] = {
	{ "the Plus/4's and C16's BASIC (basic-318006-01.bin)", PLUS4_ROM_SIZE, true,
		{ { "basic-318006-01.bin", 0x74EAAE87 }, { "basic.318006-01.bin", 0x74EAAE87 }, { "318006-01.u3", 0x74EAAE87 }, { "basic", 0x74EAAE87 }, { NULL, 0 } } },
	{ "the Plus/4's and C16's KERNAL (kernal-318004-05.bin)", PLUS4_ROM_SIZE, true,
		{ { "kernal-318004-05.bin", 0x71C07BD4 }, { "kernal.318004-05.bin", 0x71C07BD4 }, { "318004-05.u4", 0x71C07BD4 }, { "kernal", 0x71C07BD4 }, { NULL, 0 } } },
	// (either does for both, with the picture's height or the clock a little off)
	{ "the American Plus/4's KERNAL (kernal-318005-05.bin)", PLUS4_ROM_SIZE, false,
		{ { "kernal-318005-05.bin", 0x70295038 }, { "kernal.318005-05.bin", 0x70295038 }, { "318005-05.u4", 0x70295038 }, { "kernal.005", 0x70295038 }, { NULL, 0 } } },
	{ "the 1541's DOS (dos1541-325302-01+901229-05.bin)", DRIVE_ROM_SIZE, false,
		{ { "dos1541-325302-01+901229-05.bin", 0x57224CDE }, { "dos1541", 0x57224CDE }, { "1541", 0x57224CDE }, { NULL, 0 } } },
	{ "the Plus/4's own programs, first half (3plus1-317053-01.bin)", PLUS4_ROM_SIZE, false,
		{ { "3plus1-317053-01.bin", 0x4FD1D8CB }, { "3-plus-1.317053-01.bin", 0x4FD1D8CB }, { "317053-01.u25", 0x4FD1D8CB }, { "3plus1lo", 0x4FD1D8CB }, { NULL, 0 } } },
	{ "the Plus/4's own programs, second half (3plus1-317054-01.bin)", PLUS4_ROM_SIZE, false,
		{ { "3plus1-317054-01.bin", 0x109DE2FC }, { "3-plus-1.317054-01.bin", 0x109DE2FC }, { "317054-01.u26", 0x109DE2FC }, { "3plus1hi", 0x109DE2FC }, { NULL, 0 } } },
};

static bool ends(const char* name, const char* ending) {
	const char* const dot = strrchr(name, '.');
	return dot && !strcasecmp(dot + 1, ending);
}

// BASIC is at 1001, as it is on a VIC-20 without more memory: a program that's too long for that one is for this
static unsigned itsProgram(const uint8_t* data, size_t size) {
	enum { BASIC_AT = 0x1001, VIC20_ENDS = 0x1E00 };
	return size < 3 || (data[0] | data[1] << 8) != BASIC_AT ? 0 : BASIC_AT + size - 2 > VIC20_ENDS ? 3 : 1;
}

static unsigned claims(const struct MachineGame* g) {
	const struct MachinePart* const p = &g->parts[0];
	if (ends(p->name, "crt") || ends(p->name, "bin")) {
		return plus4RomIs(p->data, p->size) ? 3 : 0;
	}
	if (ends(p->name, "t64")) {
		size_t size = 0;
		uint8_t* const first = t64Program(p->data, p->size, &size);
		unsigned const its = first ? itsProgram(first, size) : 0;
		free(first);
		return its;
	}
	return ends(p->name, "prg") ? itsProgram(p->data, p->size) : 0;
}

static void closeGame(void) {
	free(unpacked);
	unpacked = NULL;
	plus4.deck.tape = NULL, plus4.program = NULL;
	plus4.drive.disk = NULL, plus4.drive.rom = NULL;
	plus4.roms = (struct Plus4Roms) { 0 };
	kernals[0] = kernals[1] = NULL;
}

static bool openEither(const struct MachineGame* g, const char** wrong, bool small, bool programs) {
	bool const ntsc = plus4.ntsc;
	plus4Init(&plus4);
	plus4.ntsc = ntsc, plus4.small = small;
	kernals[0] = g->roms[KERNAL] ? g->roms[KERNAL] : g->roms[KERNAL_NTSC];
	kernals[1] = g->roms[KERNAL_NTSC] ? g->roms[KERNAL_NTSC] : g->roms[KERNAL];
	plus4.roms.low[0] = g->roms[BASIC], plus4.roms.high[0] = kernals[ntsc];
	if (programs) {
		plus4.roms.low[1] = g->roms[PROGRAMS_LOW], plus4.roms.high[1] = g->roms[PROGRAMS_HIGH];
	}
	if (g->disk) {
		plus4.drive.rom = g->roms[DOS];
		plus4.drive.disk = g->disk;
	} else if (g->partCount) {
		const struct MachinePart* const p = &g->parts[0];
		unsigned const at = plus4StartIn(p->name);
		plus4.startsAt = at ? at : plus4StartIn(g->name);
		if (ends(p->name, "prg") && p->size > 2) {
			plus4.program = p->data, plus4.programSize = p->size;
		} else if (ends(p->name, "t64") && (unpacked = t64Program(p->data, p->size, &plus4.programSize))) {
			plus4.program = unpacked;
		} else if ((ends(p->name, "crt") || ends(p->name, "bin")) && plus4RomIs(p->data, p->size)) {
			if (!plus4Cartridge(&plus4, p->data, p->size, cartridge)) {
				*wrong = "the cartridge's file is damaged, or of a kind that isn't known";
				return false;
			}
		} else {
			*wrong = "this isn't a program for the Plus/4 or the C16";
			return false;
		}
	}
	plus4.deck.tape = g->tape;
	return true;
}

static bool openPlus4(const struct MachineGame* g, const char** wrong) { return openEither(g, wrong, false, true); }
// (Many of its games want the 64 KB that owners put in, and hardly one minds them: those it came with are for who asks for them)
static bool openC16(const struct MachineGame* g, const char** wrong) { return openEither(g, wrong, g->chosen, false); }
static bool runs(void) { return plus4Runs(&plus4); }

static void setVideo(enum C64Video video) {
	plus4.ntsc = video != C64_PAL && video != C64_PAL_N;
	plus4.roms.high[0] = kernals[plus4.ntsc];
}

static bool pal(void) { return !plus4.ntsc; }
static void setAutostart(bool on) { plus4.autostart = on; }
static void power(void) { plus4Power(&plus4); }

static void frame(bool draw) {
	plus4.draw = draw;
	plus4Frame(&plus4);
}

static double frameHz(void) { return plus4FrameHz(&plus4); }
static double soundHz(void) { return plus4SoundHz(&plus4); }

static const int16_t* sound(size_t* samples) {
	*samples = plus4.samples;
	return plus4.sound;
}

static void picture(struct MachinePicture* out) {
	unsigned const rows = tedRows(plus4.ntsc), top = tedLines(plus4.ntsc) - tedFirstLine(plus4.ntsc) + 4, left = TED_TEXT - TED_FIRST_DOT;
	// (A dot is a quarter of half a cycle)
	*out = (struct MachinePicture) { .dots = plus4.picture[0], .pitch = TED_DOTS, .width = TED_DOTS, .height = rows, .left = left, .right = TED_DOTS - left - 320,
		.top = top, .bottom = rows - top - 200, .aspect = (pal() ? 7375000.0 : 135000000.0 / 22.0) / (4.0 * plus4Hz(&plus4)) };
}

static void palette(uint32_t out[256]) { paletteTed(out); }

#define X(name) AT_##name,
enum { C128_KEY_NUMBERS(X) KEYS_MORE };
#undef X

// (The keys it has beyond the C64's are on the C128 too)
static void press(enum C64Key key, bool held) {
	static const struct { uint8_t from, to; } more[] = { { AT_ESCAPE, PLUS4_ESCAPE }, { AT_UP, PLUS4_UP }, { AT_DOWN, PLUS4_DOWN }, { AT_LEFT, PLUS4_LEFT },
		{ AT_RIGHT, PLUS4_RIGHT }, { AT_HELP, PLUS4_HELP } };
	// A key that's reached by two names is down while either is
	static bool held1[C64_KEYS_ALL], held2[sizeof(more) / sizeof(more[0])];
	static const uint8_t twins[] = { [PLUS4_ESCAPE] = C64_KEY_LEFT_ARROW, [PLUS4_UP] = C64_KEY_UP_ARROW, [PLUS4_DOWN] = C64_KEY_DOWN, [PLUS4_LEFT] = C64_KEYS,
		[PLUS4_RIGHT] = C64_KEY_RIGHT, [PLUS4_HELP] = C64_KEY_F7 };
	if ((unsigned) key < C64_KEYS_ALL) {
		held1[key] = held;
		plus4Key(&plus4, key, held);
		return;
	}
	for (unsigned n = 0; n < sizeof(more) / sizeof(more[0]); n++) {
		if ((unsigned) key == (unsigned) C64_KEYS_ALL + more[n].from) {
			held2[n] = held;
			plus4Extra(&plus4, (enum Plus4Extra) more[n].to, held2[n] || held1[twins[more[n].to]]);
		}
	}
}

static void pads(uint8_t first, uint8_t second) { plus4Pads(&plus4, first, second); }
static unsigned stickPort(void) { return plus4StickPort(&plus4); }

static void pots(unsigned port, uint8_t x, uint8_t y) { (void) port, (void) x, (void) y; }
static bool usesPaddles(void) { return false; }
static void insertTape(const struct ArqTape* tape) { plus4Tape(&plus4, tape); }
static bool tapeRuns(void) { return plus4.m.deck.moves && !plus4.m.deck.over; }
static void flushDrive(void) { driveFlush(&plus4.drive); }
static void insertDisk(struct ArqDisk* disk) { plus4Disk(&plus4, disk); }
static void loaded(void) { plus4Loaded(&plus4); }

#define MACHINE(called, folder, count, opens) { \
	.name = called, .key = folder, .roms = roms, .romCount = count, .tape = ARQ_TAPE_C16, .driveRom = DOS, .driveRomOr = DOS, .claims = claims, .open = opens, \
	.close = closeGame, .runs = runs, .setVideo = setVideo, .pal = pal, .setAutostart = setAutostart, .power = power, .frame = frame, .frameHz = frameHz, \
	.soundHz = soundHz, .sound = sound, .picture = picture, .palette = palette, .press = press, .pads = pads, .padCount = 2, .stickPort = stickPort, .pots = pots, \
	.usesPaddles = usesPaddles, .turned = &plus4.m.turned, .insertTape = insertTape, .tapeRuns = tapeRuns, .insertDisk = insertDisk, .drive = &plus4.drive.s, \
	.driveSize = sizeof(plus4.drive.s), .driveMotor = &plus4.drive.s.motor, .driveFlush = flushDrive, .state = &plus4.m, .stateSize = sizeof(plus4.m), \
	.loaded = loaded, .ram = plus4.m.ram, .ramSize = sizeof(plus4.m.ram), \
}
const struct Machine machinePlus4 = MACHINE("Plus/4", "plus4", ROMS, openPlus4);
const struct Machine machineC16 = MACHINE("C16", "c16", ROMS_C16, openC16);
