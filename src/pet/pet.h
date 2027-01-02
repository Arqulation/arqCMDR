/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQCMDR_PET_H
#define ARQCMDR_PET_H

#include "drive31.h"
#include "c64.h"
#include "deck.h"
#include "m6520.h"
#include "m6522.h"
#include "mc6845.h"

// The PET and the CBM 8032: a 6502 at 1 MHz, two 6520s, a 6522, and a picture of characters that a few counters make, or in the later ones a
// 6845. After the PET's circuit diagrams, and what Commodore's and Jim Butterfield's memory maps say of its ROMs.

// The KERNALs, by their BASIC
enum PetModel { PET_2001, PET_3032, PET_4032, PET_8032, PET_MODELS };

enum { PET_ROM_KB = 2, PET_COLUMNS_MOST = 80, PET_LINES_MOST = 280, PET_BORDER = 16, PET_DOTS = PET_COLUMNS_MOST * 8 };
enum { PET_ROWS = 10 };                     // the keyboard's
enum { PET_HZ = 1000000, PET_SAMPLE_CYCLES = 22 };

struct PetRoms {
	const uint8_t* at[14];     // each 2 KB from 9000 on, NULL where there's nothing
	const uint8_t* chars;      // 2 KB: the characters of graphics, and those with small letters
};

struct PetMachine {
	struct M6502 cpu;
	struct M6520Half pia[2][2];
	struct M6522 via;
	struct Mc6845 crtc;
	struct DeckState deck;
	uint64_t clock, viaAt, viaDue;
	uint64_t driveAt;
	uint64_t soundAt, sampleAt;  // how far the speaker's line has been added up, and when the next sample is due
	uint32_t soundHigh;        // the cycles it was high of this sample's
	int32_t soundRest;         // what the line has been at for long, which the speaker doesn't give
	uint32_t frame;
	uint16_t column, line;     // the counters' place in the picture, where there's no 6845
	uint8_t over;              // the picture is done
	uint8_t model;
	uint8_t bus;
	uint8_t speaker;           // the line's level
	uint8_t stick;             // the 6522's port A, where owners wired joysticks: a 0 is held
	uint8_t stickReads;        // frames since that was read, up to 255
	uint8_t keys[PET_ROWS];
	uint8_t started, asks, turned;
	char typed[16];
	uint8_t typedTo;
	uint8_t banks;             // the 8096's register at FFF0: which of its other 64 KB are in, from 8000 on
	uint8_t screen[0x800];
	uint8_t ram[0x8000];
	uint8_t more[0x10000];     // (the 8096 is an 8032 with this, so the 8032 here has it)
};

struct Pet {
	struct PetMachine m;
	enum PetModel model;
	struct PetRoms roms;
	struct Deck deck;
	struct Drive31 drive;      // (with the caller's disk and ROM in it, from before petPower)
	bool autostart;
	const uint8_t* program;
	size_t programSize;
	unsigned startsAt;
	bool draw;
	uint8_t picture[PET_LINES_MOST + 2 * PET_BORDER][PET_DOTS + 2 * PET_BORDER];  // 1 where it's lit; the first line and dot are after a border
	int16_t sound[C64_SOUND_MOST];
	size_t samples;
	const uint8_t* reads[32];  // what the CPU reads in each 2 KB; NULL is the inputs and outputs, or nothing
	uint64_t due;
	int told;                  // what a test program last wrote to 8BFF, where they give their result, or -1
};

void petInit(struct Pet* o);
bool petRuns(const struct Pet* o);
void petPower(struct Pet* o);
void petReset(struct Pet* o);
void petFrame(struct Pet* o);
double petFrameHz(const struct Pet* o);
static inline double petSoundHz(void) { return (double) PET_HZ / PET_SAMPLE_CYCLES; }
static inline unsigned petColumns(const struct Pet* o) { return o->m.model == PET_8032 ? 80 : 40; }
unsigned petLines(const struct Pet* o);      // of the picture, without a border
// A key by its place: the line it's on times 8, and its bit
void petKey(struct Pet* o, unsigned at, bool held);
// Two joysticks' lines as enum C64_UP has them, and whether the program looks for them
void petPads(struct Pet* o, uint8_t first, uint8_t second);
static inline bool petWantsStick(const struct Pet* o) { return o->m.stickReads < 30; }
bool petReady(const struct Pet* o);
void petType(struct Pet* o, const char* text);
void petTape(struct Pet* o, const struct ArqTape* tape);
void petDisk(struct Pet* o, struct ArqDisk* disk);
void petPlay(struct Pet* o, bool down);
void petLoaded(struct Pet* o);

#endif
