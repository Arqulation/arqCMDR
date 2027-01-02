/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQCMDR_PLUS4_H
#define ARQCMDR_PLUS4_H

#include "c64.h"
#include "deck.h"
#include "ted.h"

// The Plus/4, and the C16 and C116, which are the same with 16 KB and without its built-in programs: a 7501 (a 6502 with a port), a TED, a
// cassette port and the serial bus. After Commodore's hardware manual for the 264 series and the Plus/4 Programmer's Reference Guide.

enum { PLUS4_ROM_SIZE = 0x4000 };
// Each fills half of 8000 to FFFF; BASIC and the KERNAL, the built-in programs, and a cartridge's
struct Plus4Roms {
	const uint8_t *low[3], *high[3];
};

struct Plus4Machine {
	struct M6502 cpu;
	struct Ted ted;
	struct DeckState deck;
	uint64_t clock;            // half cycles of the TED since power
	uint64_t driveAt;
	uint32_t frame;
	uint8_t portOut, portWays; // the 7501's port: what's written, and which lines are outputs
	uint8_t banks;             // which ROMs are in: the low half's in bits 0 and 1, the high half's in 2 and 3
	uint8_t row;               // the keyboard's lines that are driven low (FD30)
	uint8_t user;              // the user port's (FD10)
	uint8_t bus;               // the last byte on the data bus
	uint8_t serialLow;
	uint8_t keys[8];           // a byte for each of FD30's lines: the keys on it
	uint8_t pads[2];
	uint8_t started, asks, turned;
	char typed[16];            // what's typed for the player, and how much of it has been
	uint8_t typedTo;
	uint8_t stick;             // how much more the program has read joystick 2 than 1
	uint8_t ram[0x10000];
};

struct Plus4 {
	struct Plus4Machine m;
	bool ntsc;
	bool small;                // a C16: 16 KB, seen four times over
	struct Plus4Roms roms;
	struct Deck deck;
	struct Drive drive;
	bool autostart;
	const uint8_t* program;    // a .prg's bytes, the caller's
	size_t programSize;
	unsigned startsAt;         // the address it's started at with SYS; 0 for RUN
	uint8_t picture[TED_ROWS_MOST][TED_DOTS];
	bool draw;
	int16_t sound[C64_SOUND_MOST];
	size_t samples;
	const uint8_t* reads[64];  // what the CPU reads in each KB; NULL is not memory
	unsigned mask;
	int told;                  // what a test program last wrote to FDCF, where they give their result, or -1
};

void plus4Init(struct Plus4* o);
double plus4Hz(const struct Plus4* o);  // of the clock in its state
double plus4FrameHz(const struct Plus4* o);
double plus4SoundHz(const struct Plus4* o);
bool plus4Runs(const struct Plus4* o);
void plus4Power(struct Plus4* o);
void plus4Reset(struct Plus4* o);
void plus4Frame(struct Plus4* o);
// Its keys have the C64's names where they're on both; the others have those of plus4Extra
void plus4Key(struct Plus4* o, enum C64Key key, bool held);
enum Plus4Extra { PLUS4_ESCAPE, PLUS4_UP, PLUS4_DOWN, PLUS4_LEFT, PLUS4_RIGHT, PLUS4_HELP };
void plus4Extra(struct Plus4* o, enum Plus4Extra key, bool held);
void plus4Pads(struct Plus4* o, uint8_t first, uint8_t second);
// Puts a cartridge in (struct Plus4Roms has the caller's copy, of 32 KB), or says no for one that's cut short or banked
bool plus4Cartridge(struct Plus4* o, const uint8_t* data, size_t size, uint8_t* copy);
// The address a program's file name says it starts at, as in [SYS4109] or [G3000] (in hexadecimal), or 0
unsigned plus4StartIn(const char* name);
// The port of the joystick the program uses, from 0: the first, until it's seen to read the second more
unsigned plus4StickPort(const struct Plus4* o);
void plus4Tape(struct Plus4* o, const struct ArqTape* tape);
void plus4Play(struct Plus4* o, bool down);
void plus4Disk(struct Plus4* o, struct ArqDisk* disk);
bool plus4Ready(const struct Plus4* o);
void plus4Type(struct Plus4* o, const char* text);
void plus4Loaded(struct Plus4* o);

#endif
