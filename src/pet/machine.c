/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The PET as one of the machines

#include "pet.h"
#include "machine.h"
#include "t64.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

int petModel = -1;
static struct Pet pet;
static uint8_t* unpacked;  // a .t64's program

enum { BASIC_1, EDITOR_1, KERNAL_1, BASIC_2, EDITOR_2, KERNAL_2, BASIC_4, EDITOR_4, EDITOR_80, KERNAL_4, CHARACTERS, DOS, ROMS };
// (One of the three sets is enough. The second is the one that's asked for if there's none.)
static const struct MachineRom roms[ROMS] = {
	{ "the PET 2001's BASIC (basic-1.901439-09-05-02-06.bin)", 0x2000, false, { { "basic-1.901439-09-05-02-06.bin", 0xAFF78300 }, { "basic1", 0xAFF78300 }, { NULL, 0 } } },
	{ "the PET 2001's editor (edit-1-n.901439-03.bin)", 0x800, false, { { "edit-1-n.901439-03.bin", 0x9E1C5CEA }, { "edit1g", 0x9E1C5CEA }, { NULL, 0 } } },
	{ "the PET 2001's KERNAL (kernal-1.901439-04-07.bin)", 0x1000, false, { { "kernal-1.901439-04-07.bin", 0xF0186492 }, { "kernal1", 0xF0186492 }, { NULL, 0 } } },
	{ "the PET's BASIC 2 (basic-2.901465-01-02.bin)", 0x2000, true, { { "basic-2.901465-01-02.bin", 0xCF35E68B }, { "basic2", 0xCF35E68B }, { NULL, 0 } } },
	{ "the PET's BASIC 2 editor (edit-2-n.901447-24.bin)", 0x800, true, { { "edit-2-n.901447-24.bin", 0xE459AB32 }, { "edit2g", 0xE459AB32 }, { NULL, 0 } } },
	{ "the PET's BASIC 2 KERNAL (kernal-2.901465-03.bin)", 0x1000, true, { { "kernal-2.901465-03.bin", 0xF02238E2 }, { "kernal2", 0xF02238E2 }, { NULL, 0 } } },
	{ "the PET's BASIC 4 (basic-4.901465-23-20-21.bin)", 0x3000, false, { { "basic-4.901465-23-20-21.bin", 0x2A940F0A }, { "basic4", 0x2A940F0A }, { NULL, 0 } } },
	{ "the PET's BASIC 4 editor (edit-4-40-n-60Hz.901499-01.bin)", 0x800, false,
		{ { "edit-4-40-n-60Hz.901499-01.bin", 0x3370E359 }, { "edit4g40", 0x3370E359 }, { NULL, 0 } } },
	{ "the CBM 8032's editor (edit-4-80-b-60Hz.901474-03.bin)", 0x800, false,
		{ { "edit-4-80-b-60Hz.901474-03.bin", 0x845A44E6 }, { "edit4b80", 0x845A44E6 }, { NULL, 0 } } },
	{ "the PET's BASIC 4 KERNAL (kernal-4.901465-22.bin)", 0x1000, false, { { "kernal-4.901465-22.bin", 0xCC5298A1 }, { "kernal4", 0xCC5298A1 }, { NULL, 0 } } },
	{ "the PET's characters (characters-2.901447-10.bin)", 0x800, true, { { "characters-2.901447-10.bin", 0xD8408674 }, { "chargen", 0xD8408674 }, { NULL, 0 } } },
	{ "the 2031 disk drive's DOS (dos2031-901484-03+05.bin)", DRIVE_ROM_SIZE, false, { { "dos2031-901484-03+05.bin", 0x21B80FDF }, { "dos2031", 0x21B80FDF }, { NULL, 0 } } },
};
static const uint8_t sets[PET_MODELS][3] = { { BASIC_1, EDITOR_1, KERNAL_1 }, { BASIC_2, EDITOR_2, KERNAL_2 }, { BASIC_4, EDITOR_4, KERNAL_4 }, { BASIC_4, EDITOR_80, KERNAL_4 } };

static bool ends(const char* name, const char* ending) {
	const char* const dot = strrchr(name, '.');
	return dot && !strcasecmp(dot + 1, ending);
}

enum { BASIC_AT = 0x401 };

// A VIC-20 with 3 KB more has BASIC at the same place, but its ends at 1E00
static unsigned itsProgram(const uint8_t* data, size_t size) {
	enum { VIC20_ENDS = 0x1E00 };
	unsigned const at = size < 3 ? 0 : data[0] | data[1] << 8;
	return at != BASIC_AT && at != BASIC_AT - 1 ? 0 : BASIC_AT + size - 2 > VIC20_ENDS ? 3 : 1;
}

static unsigned claims(const struct MachineGame* g) {
	const struct MachinePart* const p = &g->parts[0];
	if (ends(p->name, "t64")) {
		size_t size = 0;
		uint8_t* const first = t64Program(p->data, p->size, &size);
		unsigned const its = first ? itsProgram(first, size) : 0;
		free(first);
		return its;
	}
	return ends(p->name, "prg") ? itsProgram(p->data, p->size) : 0;
}

// --- The model a program is for

// cc65's start, and its screen is the 8032's in the games there are
static bool compiled(const uint8_t* p, size_t size) {
	static const uint8_t start[] = { 0x9E, '1', '0', '3', '7', 0, 0, 0, 0xA2, 0x19, 0xB5, 0x55, 0x9D };
	enum { LINE = 6 };
	return size > LINE + sizeof(start) && !memcmp(p + LINE, start, sizeof(start));
}

// A word that only BASIC 4 has
static bool usesBasic4(const uint8_t* p, size_t size) {
	enum { LINK = 4, FIRST = 0xCC, LAST = 0xDA, REM = 0x8F, DATA = 0x83 };
	for (size_t at = 2; at + LINK < size && p[at + 1];) {
		bool quoted = false, skip = false;
		for (at += LINK; at < size && p[at]; at++) {
			quoted ^= p[at] == '"';
			skip |= !quoted && (p[at] == REM || p[at] == DATA);
			if (!quoted && !skip && p[at] >= FIRST && p[at] <= LAST) {
				return true;
			}
		}
		at++;
	}
	return false;
}

static bool has(const struct MachineGame* g, unsigned model) { return g->roms[sets[model][0]] && g->roms[sets[model][1]] && g->roms[sets[model][2]]; }

static void part(const uint8_t* rom, unsigned at, unsigned size) {
	for (unsigned n = 0; rom && n < size / 0x800; n++) {
		pet.roms.at[(at - 0x9000) / 0x800 + n] = rom + n * 0x800;
	}
}

static void closeGame(void) {
	free(unpacked);
	unpacked = NULL;
	pet.deck.tape = NULL, pet.program = NULL;
	pet.drive.disk = NULL, pet.drive.rom = NULL;
	pet.roms = (struct PetRoms) { 0 };
}

static bool openGame(const struct MachineGame* g, const char** wrong) {
	petInit(&pet);
	if (g->disk) {
		pet.drive.rom = g->roms[DOS];
		pet.drive.disk = g->disk;
	} else if (g->partCount) {
		const struct MachinePart* const p = &g->parts[0];
		if (ends(p->name, "prg") && p->size > 2) {
			pet.program = p->data, pet.programSize = p->size;
		} else if (ends(p->name, "t64") && (unpacked = t64Program(p->data, p->size, &pet.programSize))) {
			pet.program = unpacked;
		} else {
			*wrong = "this isn't a program for the PET";
			return false;
		}
	}
	unsigned model = petModel >= 0 && petModel < PET_MODELS ? (unsigned) petModel : !pet.program ? PET_3032 : compiled(pet.program, pet.programSize) ? PET_8032 :
		usesBasic4(pet.program, pet.programSize) ? PET_4032 : PET_3032;
	static const uint8_t others[] = { PET_3032, PET_4032, PET_2001, PET_8032 };
	for (unsigned n = 0; n < sizeof(others) && !has(g, model); n++) {
		model = has(g, others[n]) ? others[n] : model;
	}
	pet.model = (enum PetModel) model;
	part(g->roms[sets[model][0]], model >= PET_4032 ? 0xB000 : 0xC000, model >= PET_4032 ? 0x3000 : 0x2000);
	part(g->roms[sets[model][1]], 0xE000, 0x800);
	part(g->roms[sets[model][2]], 0xF000, 0x1000);
	pet.roms.chars = g->roms[CHARACTERS];
	pet.deck.tape = g->tape;
	return true;
}

static bool runs(void) { return petRuns(&pet); }
static void setVideo(enum C64Video video) { (void) video; }
static bool pal(void) { return false; }
static void setAutostart(bool on) { pet.autostart = on; }

static void frame(bool draw) {
	pet.draw = draw;
	petFrame(&pet);
}

static double frameHz(void) { return petFrameHz(&pet); }
static double soundHz(void) { return petSoundHz(); }

static const int16_t* sound(size_t* samples) {
	*samples = pet.samples;
	return pet.sound;
}

static void picture(struct MachinePicture* out) {
	unsigned const lines = petLines(&pet), dots = petColumns(&pet) * 8;
	// (The text fills a screen of 4:3)
	*out = (struct MachinePicture) { .dots = pet.picture[0], .pitch = PET_DOTS + 2 * PET_BORDER, .width = dots + 2 * PET_BORDER, .height = lines + 2 * PET_BORDER,
		.left = PET_BORDER, .right = PET_BORDER, .top = PET_BORDER, .bottom = PET_BORDER, .aspect = 4.0 / 3 * lines / dots, .colors = pet.m.model == PET_2001 ? 2 : 0 };
}

// Green, and the first ones' blue-white
static void palette(uint32_t out[256]) { out[1] = 0x41FF6B, out[3] = 0xD8ECFF; }

// --- The keyboard. A key gives the character it gives on a C64, wherever that is here: the first PETs have most signs on a key of their own

enum { NONE = 1, HOME, RIGHT, DOWN, DELETE, RETURN, STOP, REVERSE, SHIFT, SHIFT_2, ESCAPE, TAB };
#define C(x) [C64_KEY_##x]
static const char plain[C64_KEYS] = { C(DELETE) = DELETE, C(RETURN) = RETURN, C(RIGHT) = RIGHT, C(DOWN) = DOWN, C(3) = '3', C(W) = 'W', C(A) = 'A', C(4) = '4', C(Z) = 'Z',
	C(S) = 'S', C(E) = 'E', C(5) = '5', C(R) = 'R', C(D) = 'D', C(6) = '6', C(C) = 'C', C(F) = 'F', C(T) = 'T', C(X) = 'X', C(7) = '7', C(Y) = 'Y', C(G) = 'G', C(8) = '8',
	C(B) = 'B', C(H) = 'H', C(U) = 'U', C(V) = 'V', C(9) = '9', C(I) = 'I', C(J) = 'J', C(0) = '0', C(M) = 'M', C(K) = 'K', C(O) = 'O', C(N) = 'N', C(PLUS) = '+', C(P) = 'P',
	C(L) = 'L', C(MINUS) = '-', C(PERIOD) = '.', C(COLON) = ':', C(AT) = '@', C(COMMA) = ',', C(POUND) = '\\', C(ASTERISK) = '*', C(SEMICOLON) = ';', C(HOME) = HOME,
	C(EQUALS) = '=', C(UP_ARROW) = '^', C(SLASH) = '/', C(1) = '1', C(LEFT_ARROW) = '_', C(CONTROL) = REVERSE, C(2) = '2', C(SPACE) = ' ', C(Q) = 'Q', C(STOP) = STOP };
// What SHIFT makes of some
static const char shifted[C64_KEYS] = { C(1) = '!', C(2) = '"', C(3) = '#', C(4) = '$', C(5) = '%', C(6) = '&', C(7) = '\'', C(8) = '(', C(9) = ')', C(COMMA) = '<', C(PERIOD) = '>',
	C(COLON) = '[', C(SEMICOLON) = ']', C(SLASH) = '?' };
#undef C
// The keys by their place, for the two keyboards
static const char places[2][PET_ROWS * 8] = {
	{ '!', '#', '%', '&', '(', '_', HOME, RIGHT, '"', '$', '\'', '\\', ')', NONE, DOWN, DELETE, 'Q', 'E', 'T', 'U', 'O', '^', '7', '9', 'W', 'R', 'Y', 'I', 'P', NONE, '8', '/',
		'A', 'D', 'G', 'J', 'L', NONE, '4', '6', 'S', 'F', 'H', 'K', ':', NONE, '5', '*', 'Z', 'C', 'B', 'M', ';', RETURN, '1', '3', 'X', 'V', 'N', ',', '?', NONE, '2', '+',
		SHIFT, '@', ']', NONE, '>', SHIFT_2, '0', '-', REVERSE, '[', ' ', '<', STOP, NONE, '.', '=' },
	{ '2', '5', '8', '-', NONE, RIGHT, NONE, NONE, '1', '4', '7', '0', NONE, '^', NONE, NONE, ESCAPE, 'S', 'F', 'H', ']', 'K', ';', NONE, 'A', 'D', 'G', 'J', RETURN, 'L', '@', NONE,
		TAB, 'W', 'R', 'Y', '\\', 'I', 'P', DELETE, 'Q', 'E', 'T', 'U', DOWN, 'O', '[', NONE, SHIFT, 'C', 'B', '.', NONE, NONE, SHIFT_2, NONE, 'Z', 'V', 'N', ',', NONE, NONE, NONE, NONE,
		REVERSE, 'X', ' ', 'M', HOME, NONE, '/', NONE, '_', '3', '6', '9', STOP, ':', NONE, NONE },
};
// The signs on the second that need SHIFT, and the keys they're on
static const char upper[] = "!1\"2#3$4%5&6'7(8)9+;*:=-<,>.?/";
// The number pad's keys from 0 to 9 and its point
static const uint8_t numbers[2][11] = { { 70, 54, 62, 55, 38, 46, 39, 22, 30, 23, 78 }, { 60, 71, 63, 55, 47, 23, 31, 12, 4, 15, 52 } };

static bool held[C64_KEYS_ALL], heldNumbers[11], heldEscape, heldTab, heldArrows[4];
static uint8_t padKeys[PET_ROWS];

static unsigned placeOf(unsigned board, char c) {
	const char* const at = memchr(places[board], c, sizeof(places[board]));
	return at ? (unsigned) (at - places[board]) : PET_ROWS * 8;
}

static void hold(uint8_t* rows, unsigned at) {
	if (at < PET_ROWS * 8) {
		rows[at >> 3] |= (uint8_t) (1 << (at & 7));
	}
}

static void keys(void) {
	unsigned const board = pet.m.model == PET_8032;
	bool const shift = held[C64_KEY_LEFT_SHIFT] || held[C64_KEY_RIGHT_SHIFT];
	uint8_t rows[PET_ROWS];
	memcpy(rows, padKeys, sizeof(rows));
	int sign = -1;  // a sign's own SHIFT: up or down
	for (unsigned n = 0; n < C64_KEYS; n++) {
		if (!held[n] || !plain[n]) {
			continue;
		}
		char c = shift && shifted[n] ? shifted[n] : plain[n];
		bool const own = c != plain[n];
		const char* const up = board && c > TAB ? strchr(upper, c) : NULL;
		if (up && !((up - upper) & 1)) {
			c = up[1], sign = 1;
		} else if (own) {
			sign = 0;
		}
		hold(rows, placeOf(board, c));
	}
	for (unsigned n = 0; n < 11; n++) {
		if (heldNumbers[n]) {
			hold(rows, numbers[board][n]);
		}
	}
	if (heldEscape) {
		hold(rows, placeOf(board, board ? ESCAPE : STOP));
	}
	if (heldTab) {
		hold(rows, placeOf(board, TAB));
	}
	for (unsigned n = 0; n < 4; n++) {  // up, down, left, right
		if (heldArrows[n]) {
			hold(rows, placeOf(board, n < 2 ? DOWN : RIGHT));
			sign = !(n & 1);
		}
	}
	if (sign < 0 ? shift : sign) {
		hold(rows, placeOf(board, SHIFT));
	}
	memcpy(pet.m.keys, rows, sizeof(rows));
}

#define X(name) AT_##name,
enum { C128_KEY_NUMBERS(X) KEYS_MORE };
#undef X

static void press(enum C64Key key, bool down) {
	static const uint8_t pad[11] = { AT_PAD_0, AT_PAD_1, AT_PAD_2, AT_PAD_3, AT_PAD_4, AT_PAD_5, AT_PAD_6, AT_PAD_7, AT_PAD_8, AT_PAD_9, AT_PAD_PERIOD };
	static const uint8_t arrows[4] = { AT_UP, AT_DOWN, AT_LEFT, AT_RIGHT };
	if ((unsigned) key < C64_KEYS_ALL) {
		held[key] = down;
	} else {
		unsigned const more = (unsigned) key - C64_KEYS_ALL;
		for (unsigned n = 0; n < 11; n++) {
			heldNumbers[n] = more == pad[n] ? down : heldNumbers[n];
		}
		for (unsigned n = 0; n < 4; n++) {
			heldArrows[n] = more == arrows[n] ? down : heldArrows[n];
		}
		heldEscape = more == AT_ESCAPE ? down : heldEscape;
		heldTab = more == AT_TAB ? down : heldTab;
	}
	keys();
}

// A program that looks for a joystick gets one. The others are played with the number keys, which go round the 5 as a stick does, and
// most fire with SPACE
static void pads(uint8_t first, uint8_t second) {
	bool const stick = petWantsStick(&pet);
	petPads(&pet, stick ? first : 0, stick ? second : 0);
	memset(padKeys, 0, sizeof(padKeys));
	if (!stick) {
		unsigned const board = pet.m.model == PET_8032;
		int const across = ((first & C64_RIGHT) != 0) - ((first & C64_LEFT) != 0), up = ((first & C64_UP) != 0) - ((first & C64_DOWN) != 0);
		if (across || up) {
			hold(padKeys, numbers[board][5 + across + 3 * up]);
		}
		if (first & C64_FIRE) {
			hold(padKeys, placeOf(board, ' '));
		}
	}
	keys();
}

static void power(void) {
	memset(held, 0, sizeof(held)), memset(heldNumbers, 0, sizeof(heldNumbers)), memset(heldArrows, 0, sizeof(heldArrows)), memset(padKeys, 0, sizeof(padKeys));
	heldEscape = heldTab = false;
	petPower(&pet);
}

static unsigned stickPort(void) { return 0; }
static void pots(unsigned port, uint8_t x, uint8_t y) { (void) port, (void) x, (void) y; }
static bool usesPaddles(void) { return false; }
static void insertTape(const struct ArqTape* tape) { petTape(&pet, tape); }
static bool tapeRuns(void) { return pet.m.deck.moves && !pet.m.deck.over; }
static void insertDisk(struct ArqDisk* disk) { petDisk(&pet, disk); }
static void flushDrive(void) { drive31Flush(&pet.drive); }
static void loaded(void) { petLoaded(&pet); }

const struct Machine machinePet = {
	.name = "PET", .key = "pet", .roms = roms, .romCount = ROMS, .tape = ARQ_TAPE_PET, .driveRom = DOS, .driveRomOr = DOS, .claims = claims, .open = openGame,
	.close = closeGame, .runs = runs, .setVideo = setVideo, .pal = pal, .setAutostart = setAutostart, .power = power, .frame = frame, .frameHz = frameHz,
	.soundHz = soundHz, .sound = sound, .picture = picture, .palette = palette, .press = press, .pads = pads, .padCount = 2, .stickPort = stickPort, .pots = pots,
	.usesPaddles = usesPaddles, .turned = &pet.m.turned, .insertTape = insertTape, .tapeRuns = tapeRuns, .insertDisk = insertDisk, .drive = &pet.drive.s, .driveSize = sizeof(pet.drive.s),
	.driveMotor = &pet.drive.s.motor,
	.driveFlush = flushDrive, .state = &pet.m, .stateSize = sizeof(pet.m), .loaded = loaded, .ram = pet.m.ram, .ramSize = sizeof(pet.m.ram),
};
