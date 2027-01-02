/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The C128 as one of the machines

#include "c128.h"
#include "machine.h"
#include "palette.h"
#include "rom.h"
#include "t64.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

static struct C128 c128;
static uint8_t* unpacked;  // a .t64's program
static uint8_t cartridge[C128_ROM_SIZE];
bool c128Wide;

enum { BASIC, KERNAL, CHARS, BASIC_LOW, BASIC_HIGH, KERNAL_128, DOS, DOS_1541, DOS_1581, ROMS };
static const struct MachineRom roms[ROMS] = {
	// (A C128's BASIC and KERNAL for C64 mode are the C64's own)
	{ "the C64's BASIC (basic-901226-01.bin)", C64_BASIC_SIZE, true,
		{ { "basic-901226-01.bin", 0xF833D117 }, { "basic.901226-01.bin", 0xF833D117 }, { "901226-01.u3", 0xF833D117 }, { "basic64", 0xF833D117 }, { "basic", 0xF833D117 }, { NULL, 0 } } },
	{ "the C64's KERNAL (kernal-901227-03.bin)", C64_KERNAL_SIZE, true,
		{ { "kernal-901227-03.bin", 0xDBE3E7C7 }, { "kernal.901227-03.bin", 0xDBE3E7C7 }, { "901227-03.u4", 0xDBE3E7C7 }, { "kernal64", 0xDBE3E7C7 }, { "kernal", 0xDBE3E7C7 }, { NULL, 0 } } },
	{ "the C128's characters (characters.390059-01.bin)", C128_CHARS_SIZE, true,
		{ { "characters.390059-01.bin", 0x6AAAAFE6 }, { "chargen-390059-01.bin", 0x6AAAAFE6 }, { "390059-01.u18", 0x6AAAAFE6 }, { "chargen", 0x6AAAAFE6 }, { NULL, 0 } } },
	{ "the C128's BASIC, first half (basiclo-318018-04.bin)", C128_BASIC_SIZE, true,
		{ { "basiclo-318018-04.bin", 0x9F9C355B }, { "basic.318018-04.bin", 0x9F9C355B }, { "318018-04.u33", 0x9F9C355B }, { "basiclo", 0x9F9C355B }, { NULL, 0 } } },
	{ "the C128's BASIC, second half (basichi-318019-04.bin)", C128_BASIC_SIZE, true,
		{ { "basichi-318019-04.bin", 0x6E2C91A7 }, { "basic.318019-04.bin", 0x6E2C91A7 }, { "318019-04.u34", 0x6E2C91A7 }, { "basichi", 0x6E2C91A7 }, { NULL, 0 } } },
	{ "the C128's KERNAL (kernal-318020-05.bin)", C128_KERNAL_SIZE, true,
		{ { "kernal-318020-05.bin", 0xBA456B8E }, { "kernal.318020-05.bin", 0xBA456B8E }, { "318020-05.u35", 0xBA456B8E }, { "kernal", 0xBA456B8E }, { NULL, 0 } } },
	{ "the 1571's DOS (dos1571-310654-05.bin)", DRIVE_1571_ROM_SIZE, false,
		{ { "dos1571-310654-05.bin", 0x5755BAE3 }, { "1571-rom.310654-05.bin", 0x5755BAE3 }, { "310654-05.u2", 0x5755BAE3 }, { "dos1571", 0x5755BAE3 }, { "1571", 0x5755BAE3 }, { NULL, 0 } } },
	{ "the 1541's DOS (dos1541-325302-01+901229-05.bin)", DRIVE_ROM_SIZE, false,
		{ { "dos1541-325302-01+901229-05.bin", 0x57224CDE }, { "dos1541", 0x57224CDE }, { "1541", 0x57224CDE }, { NULL, 0 } } },
	{ "the 1581's DOS (dos1581-318045-02.bin)", DRIVE_1581_ROM_SIZE, false,
		{ { "dos1581-318045-02.bin", 0xA9011B84 }, { "1581-rom.318045-02.bin", 0xA9011B84 }, { "318045-02.u2", 0xA9011B84 }, { "dos1581", 0xA9011B84 }, { "1581", 0xA9011B84 }, { NULL, 0 } } },
};

static bool ends(const char* name, const char* ending) {
	const char* const dot = strrchr(name, '.');
	return dot && !strcasecmp(dot + 1, ending);
}

// A BASIC program of its own is at 1C01, or at 4001 once there's a bitmap
static bool itsProgram(const uint8_t* data, size_t size) {
	unsigned const at = size < 3 ? 0 : data[0] | data[1] << 8;
	return at == 0x1C01 || at == 0x4001;
}

static unsigned claims(const struct MachineGame* g) {
	const struct MachinePart* const p = &g->parts[0];
	if (ends(p->name, "crt") || ends(p->name, "bin")) {
		return c128RomIs(p->data, p->size) ? 3 : 0;  // (here too)
	}
	if (ends(p->name, "t64")) {
		size_t size = 0;
		uint8_t* const first = t64Program(p->data, p->size, &size);
		bool const its = first && itsProgram(first, size);
		free(first);
		return its ? 3 : 0;  // (the C64 says it's sure of any)
	}
	return ends(p->name, "prg") && itsProgram(p->data, p->size) ? 2 : 0;
}

static void closeGame(void) {
	free(unpacked);
	unpacked = NULL;
	c128.tape = NULL, c128.program = NULL;
	c128.drive.disk = NULL, c128.drive.rom = NULL, c128.drive.small.rom = NULL;
	c128.roms = (struct C128Roms) { 0 };
}

static bool openGame(const struct MachineGame* g, const char** wrong) {
	c128Init(&c128);
	c128.roms = (struct C128Roms) { .basic = g->roms[BASIC], .kernal = g->roms[KERNAL], .chars = g->roms[CHARS], .basicLow = g->roms[BASIC_LOW],
		.basicHigh = g->roms[BASIC_HIGH], .kernal128 = g->roms[KERNAL_128] };
	if (g->disk) {
		// (Without its own DOS the 1571 takes the 1541's, which is in the upper half of where it has that)
		static uint8_t twice[DRIVE_1571_ROM_SIZE];
		if (!g->roms[DOS] && g->roms[DOS_1541]) {
			memcpy(twice, g->roms[DOS_1541], DRIVE_ROM_SIZE);
			memcpy(twice + DRIVE_ROM_SIZE, g->roms[DOS_1541], DRIVE_ROM_SIZE);
		}
		c128.drive.rom = g->roms[DOS] ? g->roms[DOS] : twice;
		c128.drive.small.rom = g->roms[DOS_1581];
		if (drive81Takes(g->disk) && !g->roms[DOS_1581]) {
			*wrong = "the 1581's DOS (dos1581-318045-02.bin) isn't in the system folder, and this disk needs it";
			return false;
		}
		c128.drive.disk = g->disk;
	} else if (g->partCount) {
		const struct MachinePart* const p = &g->parts[0];
		if (ends(p->name, "prg") && p->size > 2) {
			c128.program = p->data, c128.programSize = p->size;
		} else if (ends(p->name, "t64") && (unpacked = t64Program(p->data, p->size, &c128.programSize))) {
			c128.program = unpacked;
		} else if ((ends(p->name, "crt") || ends(p->name, "bin")) && c128RomIs(p->data, p->size)) {
			if (!c128RomOpen(p->data, p->size, cartridge)) {
				*wrong = "this C128 cartridge is damaged, or of a kind that isn't known";
				return false;
			}
			c128.roms.external = cartridge;
		} else {
			*wrong = "this isn't a program or a cartridge for the C128";
			return false;
		}
	}
	c128.tape = g->tape;
	return true;
}

static bool runs(void) { return c128Runs(&c128); }
static void setVideo(enum C64Video video) { c128SetVideo(&c128, video); }
static bool pal(void) { return c128.video == C64_PAL || c128.video == C64_PAL_N; }
static void setAutostart(bool on) { c128.autostart = on; }
static void power(void) {
	c128More(&c128, C128_KEY_80_COLUMNS, c128Wide);
	c128Power(&c128);
}

// Whether the KERNAL's text goes to the 80-column screen (its flag at D7)
static bool wide(void) { return !(c128.m.mmu.mode & MMU_C64) && c128.m.ram[0xD7] & 0x80; }

static void frame(bool draw) {
	// (Only the screen that's shown)
	c128.draw = draw && !wide();
	c128.drawWide = draw && wide();
	c128Frame(&c128);
}

static double frameHz(void) { return c128FrameHz(&c128); }
static double soundHz(void) { return c128SoundHz(&c128); }

static const int16_t* sound(size_t* samples) {
	*samples = c128.samples;
	return c128.sound;
}

static void pictureWide(struct MachinePicture* out) {
	struct VdcShown s = vdcShown(&c128.m.vdc);
	// (What can't be a picture, as while a program sets it up, is the usual one)
	if (s.width < 320 || s.height < 100 || s.x < 32 || s.x + s.width + 32 > VDC_DOTS || s.y < 16 || s.y + s.height + 16 > VDC_LINES) {
		s = (struct VdcShown) { .x = 200, .y = 64, .width = 640, .height = 200, .lines = s.lines };
	}
	// (Its dots are 16 MHz. Half a line is one of the two that a television has)
	*out = (struct MachinePicture) { .dots = c128.wide[0], .pitch = VDC_DOTS, .width = s.x + s.width + 32, .height = s.y + s.height + 16, .left = s.x, .right = 32,
		.top = s.y, .bottom = 16, .aspect = (s.lines > 288 ? 7375000.0 : 135000000.0 / 22.0) * 2 / VDC_HZ, .colors = 16 };
}

static void picture(struct MachinePicture* out) {
	if (wide()) {
		pictureWide(out);
		return;
	}
	unsigned const rows = c128Rows(&c128), top = vic2Top((enum Vic2Model) c128.m.vic.model);
	// (A dot is an eighth of a cycle; 7.375 and 6.136 MHz are square ones on 50 and 60 Hz televisions)
	*out = (struct MachinePicture) { .dots = c128.picture[0], .pitch = VIC2_DOTS, .width = VIC2_LEFT + 320 + 32, .height = rows, .left = VIC2_LEFT, .right = 32,
		.top = top, .bottom = rows - top - 200, .aspect = (pal() ? 7375000.0 : 135000000.0 / 22.0) / (8.0 * c128Hz(&c128)) };
}

// (The 80-column chip's are after the others)
static void palette(uint32_t out[256]) {
	paletteVic2(out);
	paletteVdc(out + 16);
}
// The order of the keys as both sides have it
#define X(name) AT_##name,
enum { C128_KEY_NUMBERS(X) KEYS_MORE };
#undef X
#define X(name) _Static_assert((int) AT_##name == (int) C128_KEY_##name, "the C128's keys");
C128_KEY_NUMBERS(X)
#undef X

static void press(enum C64Key key, bool held) {
	static bool capsHeld;
	if ((unsigned) key < C64_KEYS_ALL) {
		c128Key(&c128, key, held);
	} else if (key == C64_KEYS_ALL + C128_KEY_CAPS) {
		// (It locks: down with one press and up with the next)
		if (held && !capsHeld) {
			c128More(&c128, C128_KEY_CAPS, !c128.m.caps);
		}
		capsHeld = held;
	} else {
		c128More(&c128, (enum C128Key) (key - C64_KEYS_ALL), held);
	}
}
static void pads(uint8_t first, uint8_t second) { c128Pads(&c128, first, second); }
static unsigned stickPort(void) { return c128StickPort(&c128); }
static void pots(unsigned port, uint8_t x, uint8_t y) { c128Pots(&c128, port, x, y); }
static bool usesPaddles(void) { return c128UsesPaddles(&c128); }
static void insertTape(const struct ArqTape* tape) { c128Tape(&c128, tape); }
static bool tapeRuns(void) { return c128TapeRuns(&c128); }
static void flushDrive(void) { driveFlush(&c128.drive); }
static void insertDisk(struct ArqDisk* disk) { c128Disk(&c128, disk); }
static void loaded(void) { c128Loaded(&c128); }

const struct Machine machineC128 = {
	.name = "C128", .key = "c128", .roms = roms, .romCount = ROMS, .tape = ARQ_TAPE_C64, .driveRom = DOS, .driveRomOr = DOS_1541, .claims = claims, .open = openGame,
	.close = closeGame, .runs = runs, .setVideo = setVideo, .pal = pal, .setAutostart = setAutostart, .power = power, .frame = frame, .frameHz = frameHz,
	.soundHz = soundHz, .sound = sound, .picture = picture, .palette = palette, .press = press, .pads = pads, .padCount = 2, .stickPort = stickPort, .pots = pots,
	.usesPaddles = usesPaddles, .sid = &c128.m.sid, .turned = &c128.m.turned, .potPorts = &c128.m.potPorts, .insertTape = insertTape, .tapeRuns = tapeRuns, .insertDisk = insertDisk, .drive = &c128.drive.s, .driveSize = sizeof(c128.drive.s), .driveMotor = &c128.drive.s.motor,
	.driveFlush = flushDrive, .state = &c128.m,
	.stateSize = sizeof(c128.m), .loaded = loaded, .ram = c128.m.ram, .ramSize = sizeof(c128.m.ram),
};
