/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The C64 as one of the machines

#include "machine.h"
#include "palette.h"
#include "start.h"
#include "t64.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

struct C64 c64;
static uint8_t* unpacked;  // a .t64's program

enum { BASIC, KERNAL, CHARS, GAME_SYSTEM, DOS, ROMS };
static const struct MachineRom roms[ROMS] = {
	{ "the C64's BASIC (basic-901226-01.bin)", C64_BASIC_SIZE, true,
		{ { "basic-901226-01.bin", 0xF833D117 }, { "basic.901226-01.bin", 0xF833D117 }, { "901226-01.u3", 0xF833D117 }, { "basic", 0xF833D117 }, { NULL, 0 } } },
	{ "the KERNAL (kernal-901227-03.bin)", C64_KERNAL_SIZE, true,
		{ { "kernal-901227-03.bin", 0xDBE3E7C7 }, { "kernal.901227-03.bin", 0xDBE3E7C7 }, { "901227-03.u4", 0xDBE3E7C7 }, { "kernal", 0xDBE3E7C7 }, { NULL, 0 } } },
	{ "the characters (chargen-901225-01.bin)", C64_CHARS_SIZE, true,
		{ { "chargen-901225-01.bin", 0xEC4272EE }, { "characters.901225-01.bin", 0xEC4272EE }, { "901225-01.u5", 0xEC4272EE }, { "chargen", 0xEC4272EE }, { NULL, 0 } } },
	// (its cartridges run on it where it's there: one won't start on a C64)
	{ "the C64GS's KERNAL (kernal-390852-01.bin)", C64_KERNAL_SIZE, false,
		{ { "kernal-390852-01.bin", 0x505365D4 }, { "kernal.390852-01.bin", 0x505365D4 }, { "390852-01.u4", 0x505365D4 }, { NULL, 0 } } },
	{ "the 1541's DOS (dos1541-325302-01+901229-05.bin)", DRIVE_ROM_SIZE, false,
		{ { "dos1541-325302-01+901229-05.bin", 0x57224CDE }, { "dos1541", 0x57224CDE }, { "1541", 0x57224CDE }, { NULL, 0 } } },
};

static bool ends(const char* name, const char* ending) {
	const char* const dot = strrchr(name, '.');
	return dot && !strcasecmp(dot + 1, ending);
}

static unsigned claims(const struct MachineGame* g) {
	const struct MachinePart* const p = &g->parts[0];
	if (ends(p->name, "crt")) {
		return p->size >= 16 && (!memcmp(p->data, "C128 CART", 9) || !memcmp(p->data, "PLUS4 CART", 10) || !memcmp(p->data, "C16 CART", 8)) ? 0 : 2;
	}
	if (ends(p->name, "t64")) {
		return 2;
	}
	if (ends(p->name, "prg")) {
		return p->size > 2 && (p->data[0] | p->data[1] << 8) == 0x0801 ? 2 : 1;
	}
	return ends(p->name, "bin") ? 1 : 0;
}

static void closeGame(void) {
	free(unpacked);
	unpacked = NULL;
	cartClose(&c64.cart);
	c64.tape = NULL, c64.program = NULL;
	c64.drive.disk = NULL, c64.drive.rom = NULL;
	c64.roms = (struct C64Roms) { 0 };
}

static bool openGame(const struct MachineGame* g, const char** wrong) {
	c64Init(&c64);
	c64.roms = (struct C64Roms) { .basic = g->roms[BASIC], .kernal = g->roms[KERNAL], .chars = g->roms[CHARS] };
	if (g->disk) {
		c64.drive.rom = g->roms[DOS];
		c64.drive.disk = g->disk;
		c64.laterCias = c64LoaderLaterCias(g->disk);
	} else if (g->partCount) {
		const struct MachinePart* const p = &g->parts[0];
		if (ends(p->name, "prg") && p->size > 2) {
			c64.program = p->data, c64.programSize = p->size;
		} else if (ends(p->name, "t64") && (unpacked = t64Program(p->data, p->size, &c64.programSize))) {
			c64.program = unpacked;
		} else if (!cartOpen(&c64.cart, p->data, p->size, wrong)) {
			return false;
		}
	}
	c64.tape = g->tape;
	if (c64.cart.type == CART_GAME_SYSTEM && g->roms[GAME_SYSTEM]) {
		c64.roms.kernal = g->roms[GAME_SYSTEM];
	}
	return true;
}

static bool runs(void) { return c64Runs(&c64); }
static void setVideo(enum C64Video video) { c64SetVideo(&c64, video); }
static bool pal(void) { return c64.video == C64_PAL || c64.video == C64_PAL_N; }
static void setAutostart(bool on) { c64.autostart = on; }
static void power(void) { c64Power(&c64); }

static void frame(bool draw) {
	c64.draw = draw;
	c64Frame(&c64);
}

static double frameHz(void) { return c64FrameHz(&c64); }
static double soundHz(void) { return c64SoundHz(&c64); }

static const int16_t* sound(size_t* samples) {
	*samples = c64.samples;
	return c64.sound;
}

static void picture(struct MachinePicture* out) {
	unsigned const rows = c64Rows(&c64), top = vic2Top((enum Vic2Model) c64.m.vic.model);
	// (A dot is an eighth of a cycle; 7.375 and 6.136 MHz are square ones on 50 and 60 Hz televisions)
	*out = (struct MachinePicture) { .dots = c64.picture[0], .pitch = VIC2_DOTS, .width = VIC2_LEFT + 320 + 32, .height = rows, .left = VIC2_LEFT, .right = 32,
		.top = top, .bottom = rows - top - 200, .aspect = (pal() ? 7375000.0 : 135000000.0 / 22.0) / (8.0 * c64Hz(&c64)) };
}

static void palette(uint32_t out[256]) { paletteVic2(out); }
static void press(enum C64Key key, bool held) { c64Key(&c64, key, held); }
static void pads(uint8_t first, uint8_t second) { c64Pads(&c64, first, second); }
static unsigned stickPort(void) { return c64StickPort(&c64); }
static void pots(unsigned port, uint8_t x, uint8_t y) { c64Pots(&c64, port, x, y); }
static bool usesPaddles(void) { return c64UsesPaddles(&c64); }
static void insertTape(const struct ArqTape* tape) { c64Tape(&c64, tape); }
static bool tapeRuns(void) { return c64TapeRuns(&c64); }
static void flushDrive(void) { driveFlush(&c64.drive); }
static void insertDisk(struct ArqDisk* disk) { c64Disk(&c64, disk); }
static void loaded(void) { c64Loaded(&c64); }

const struct Machine machineC64 = {
	.name = "C64", .key = "c64", .roms = roms, .romCount = ROMS, .tape = ARQ_TAPE_C64, .driveRom = DOS, .driveRomOr = DOS, .claims = claims, .open = openGame,
	.close = closeGame, .runs = runs, .setVideo = setVideo, .pal = pal, .setAutostart = setAutostart, .power = power, .frame = frame, .frameHz = frameHz,
	.soundHz = soundHz, .sound = sound, .picture = picture, .palette = palette, .press = press, .pads = pads, .padCount = 2, .stickPort = stickPort, .pots = pots,
	.usesPaddles = usesPaddles, .sid = &c64.m.sid, .turned = &c64.m.turned, .potPorts = &c64.m.potPorts, .insertTape = insertTape, .tapeRuns = tapeRuns, .insertDisk = insertDisk, .drive = &c64.drive.s, .driveSize = sizeof(c64.drive.s), .driveMotor = &c64.drive.s.motor,
	.driveFlush = flushDrive, .state = &c64.m,
	.stateSize = sizeof(c64.m), .loaded = loaded, .ram = c64.m.ram, .ramSize = sizeof(c64.m.ram),
};
