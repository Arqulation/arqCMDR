/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQCMDR_VIC20_H
#define ARQCMDR_VIC20_H

#include "c64.h"
#include "deck.h"
#include "vic.h"

// The VIC-20: a 6502 at about 1 MHz, a VIC for the picture and the sound, two 6522s, 5 KB of RAM and room for more, a cassette port and
// the serial bus. After Commodore's VIC-20 Programmer's Reference Guide and its memory map and schematic.
//
// The VIC has the bus in the first half of each cycle and the CPU in the second, so neither waits for the other.

enum Vic20Video { VIC20_PAL, VIC20_NTSC };

enum { VIC20_BASIC_SIZE = 0x2000, VIC20_KERNAL_SIZE = 0x2000, VIC20_CHARS_SIZE = 0x1000 };
struct Vic20Roms {
	const uint8_t *basic, *kernal, *chars;
};

// RAM beyond its own, a bit for each: 3 KB at 0400, and 8 KB at 2000, 4000, 6000 and A000
enum { VIC20_3K = 1, VIC20_BLOCK1 = 2, VIC20_BLOCK2 = 4, VIC20_BLOCK3 = 8, VIC20_BLOCK5 = 16, VIC20_8K = VIC20_BLOCK1,
	VIC20_24K = VIC20_BLOCK1 | VIC20_BLOCK2 | VIC20_BLOCK3, VIC20_ALL = 31 };

struct Vic20Machine {
	struct M6502 cpu;
	struct Vic vic;
	struct M6522 via[2];       // the one on the NMI, and the one on the IRQ
	struct DeckState deck;
	uint64_t clock;            // cycles since power
	uint64_t viaAt, viaDue;    // how far the 6522s have been run, and when one next does something
	uint64_t driveAt;
	uint32_t frame;
	uint8_t expansion;
	uint8_t nmiLine, restore;
	uint8_t bus;               // the byte the CPU's last access left on the data bus
	uint8_t serialLow;         // what anyone pulls low
	uint8_t keys[8];           // a byte for each of port B's lines: the lines of port A its keys join it to
	uint8_t pad, pots[2];      // the joystick (C64_UP and so on), and the paddles
	uint8_t started, asks;
	uint8_t potLooked, potLooks, potRests, paddles;  // how lately and how steadily the program has read the paddles, and whether it's a game for them
	uint8_t turned;            // the player uses the stick as one (the frontend's)
	uint8_t cartOut;           // the cartridge isn't in yet (cartLate)
	uint8_t color[0x400];
	uint8_t ram[0x8000];       // 0000 to 7FFF
	uint8_t high[0x2000];      // A000 to BFFF
};

struct Vic20 {
	struct Vic20Machine m;
	enum Vic20Video video;
	uint8_t expansion;         // for the next vic20Power
	struct Vic20Roms roms;
	struct Deck deck;
	struct Drive drive;
	const uint8_t* cart[64];   // the cartridge's ROM in each KB, NULL where it has none; the caller's
	bool cartLate;             // it goes in once BASIC is ready, and is started without a reset
	bool cartRam;              // it's in RAM at A000, as the program writes to it
	unsigned start;            // the address a cartridge that doesn't start by itself is started at with SYS, or 0
	bool autostart;
	const uint8_t* program;    // a .prg's bytes, the caller's
	size_t programSize;
	uint8_t picture[VIC_ROWS_MOST][VIC_DOTS_MOST];
	bool draw;
	int16_t sound[C64_SOUND_MOST];
	size_t samples;
	const uint8_t* reads[64];  // what the CPU reads and writes in each KB; NULL is not memory
	uint8_t* writes[64];
	const uint8_t* vicReads[16];
	uint8_t nothing[0x400];
	uint64_t due;
	int told;                  // what a test program last wrote to 910F, where they give their result, or -1
};

void vic20Init(struct Vic20* o);
double vic20Hz(const struct Vic20* o);
double vic20FrameHz(const struct Vic20* o);
double vic20SoundHz(const struct Vic20* o);
// Puts a cartridge's ROM in at an address. Less than a block (8 KB), at its start, repeats through it where nothing else is. False if it doesn't fit.
bool vic20Cart(struct Vic20* o, unsigned at, const uint8_t* rom, size_t size);
bool vic20Runs(const struct Vic20* o);
void vic20Power(struct Vic20* o);
void vic20Reset(struct Vic20* o);
void vic20Frame(struct Vic20* o);
void vic20Key(struct Vic20* o, enum C64Key key, bool held);  // (its keys have the C64's names)
void vic20Pad(struct Vic20* o, uint8_t pad);
void vic20Pots(struct Vic20* o, uint8_t x, uint8_t y);
// Whether it's a game for paddles and has read them in the last second
bool vic20UsesPaddles(const struct Vic20* o);
void vic20Tape(struct Vic20* o, const struct ArqTape* tape);
void vic20Play(struct Vic20* o, bool down);
void vic20Disk(struct Vic20* o, struct ArqDisk* disk);
bool vic20Ready(const struct Vic20* o);
void vic20Type(struct Vic20* o, const char* text);
// How much RAM a program that loads at an address wants: BASIC's start moves with it
unsigned vic20Wants(unsigned at);
void vic20Loaded(struct Vic20* o);

#endif
