/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQCMDR_C64_H
#define ARQCMDR_C64_H

#include "drive.h"
#include "cart.h"
#include "cia.h"
#include "m6502.h"
#include "sid.h"
#include "tape.h"
#include "vic2.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The Commodore 64: a 6510, which is a 6502 with a port, at about 1 MHz; a VIC-II that takes the bus in the other half
// of each cycle, and in the CPU's when it needs more; a SID; two 6526 CIAs; 64 KB of RAM; and a cassette port. After
// Commodore's Programmer's Reference Guide and service manual.
//
// Time is counted in the CPU's cycles. Each of its accesses runs the VIC-II for the cycle first; the CIAs, the SID and
// the cassette are brought up to the present when they're looked at or have something to tell.

enum C64Video { C64_PAL, C64_NTSC, C64_NTSC_OLD, C64_PAL_N };

// The ROMs, which are the player's own: NULL for one that isn't there. Without them only a cartridge that needs none of
// the three runs.
enum { C64_BASIC_SIZE = 0x2000, C64_KERNAL_SIZE = 0x2000, C64_CHARS_SIZE = 0x1000 };
struct C64Roms {
	const uint8_t *basic, *kernal, *chars;
#if C64_IS_128
	const uint8_t *basicLow, *basicHigh, *kernal128;  // at 4000, 8000 and C000; chars has its own set after the C64's
	const uint8_t *internal, *external;               // 32 KB at 8000, for a socket inside and a cartridge, or NULL
#endif
	uint16_t readyWait, readyWaitEnd;  // where the KERNAL's loop is that waits for a key, for our own ROMs; 0: where Commodore's is
};

// The keyboard's matrix: a key is the CIA's port A line times 8 and its port B line
enum C64Key {
	C64_KEY_DELETE, C64_KEY_RETURN, C64_KEY_RIGHT, C64_KEY_F7, C64_KEY_F1, C64_KEY_F3, C64_KEY_F5, C64_KEY_DOWN,
	C64_KEY_3, C64_KEY_W, C64_KEY_A, C64_KEY_4, C64_KEY_Z, C64_KEY_S, C64_KEY_E, C64_KEY_LEFT_SHIFT,
	C64_KEY_5, C64_KEY_R, C64_KEY_D, C64_KEY_6, C64_KEY_C, C64_KEY_F, C64_KEY_T, C64_KEY_X,
	C64_KEY_7, C64_KEY_Y, C64_KEY_G, C64_KEY_8, C64_KEY_B, C64_KEY_H, C64_KEY_U, C64_KEY_V,
	C64_KEY_9, C64_KEY_I, C64_KEY_J, C64_KEY_0, C64_KEY_M, C64_KEY_K, C64_KEY_O, C64_KEY_N,
	C64_KEY_PLUS, C64_KEY_P, C64_KEY_L, C64_KEY_MINUS, C64_KEY_PERIOD, C64_KEY_COLON, C64_KEY_AT, C64_KEY_COMMA,
	C64_KEY_POUND, C64_KEY_ASTERISK, C64_KEY_SEMICOLON, C64_KEY_HOME, C64_KEY_RIGHT_SHIFT, C64_KEY_EQUALS, C64_KEY_UP_ARROW, C64_KEY_SLASH,
	C64_KEY_1, C64_KEY_LEFT_ARROW, C64_KEY_CONTROL, C64_KEY_2, C64_KEY_SPACE, C64_KEY_COMMODORE, C64_KEY_Q, C64_KEY_STOP,
	C64_KEYS,
	C64_KEY_RESTORE = C64_KEYS,  // not in the matrix: it's on the CPU's NMI
	C64_KEY_FREEZE,              // the button on a freezer cartridge
	C64_KEYS_ALL,
};

// A joystick's lines; held is 1
enum { C64_UP = 1, C64_DOWN = 2, C64_LEFT = 4, C64_RIGHT = 8, C64_FIRE = 16 };

enum { C64_SOUND_MOST = 1200, C64_NEVER = 0x7FFFFFFF };

// What's saved: everything but the ROMs and the tape's image
struct C64Machine {
	struct M6502 cpu;
	struct Vic2 vic;
	struct Cia cia[2];
	struct Sid sid;
	struct CartState cart;
	uint64_t clock;            // cycles since power
	uint64_t ciaAt[2], sidAt;  // how far each of these has been run
	uint64_t ciaDue[2], todDue, tapeDue;
	uint64_t tapeStops;        // when the cassette's motor, switched off, comes to a stop (UINT64_MAX: it isn't about to)
	uint32_t todPart;          // what's left over of the mains' last period
	uint8_t portOut, portWays; // the 6510's port: what's written, and which lines are outputs
	uint8_t portHeld;          // its lines that nothing drives, which hold what they last were until portFades
	uint64_t portFades;
	uint8_t nmiLine, restore, penLine;
	uint8_t freeze;            // the freezer cartridge's button is held
	uint8_t cpuBus;
	uint8_t keys[8];           // a byte for each of port A's lines
	uint8_t pads[2];           // the joysticks in ports 1 and 2
	uint8_t pots[2][2];        // each port's two paddle lines
	uint64_t potAt;            // when the SID's look at them was last thought of
	uint8_t potPorts;          // the ports the program last read those of, a bit each
	uint8_t potLooked;         // for how many frames more it counts as reading some
	uint8_t potLooks;          // how steadily it has of late
	uint8_t paddles;           // steadily enough to be a game for paddles
	uint8_t turned;            // the player is using a paddle, where that's found out by itself
	uint8_t mouse[2];          // how far a mouse has gone, for whoever keeps it
	uint8_t lookedWith;        // port A's lines as the program last read port B
	uint8_t lookedBefore;      // and those before them, when they were others
	uint8_t looked;            // the ports the program itself has read this frame, a bit each
	uint8_t looks[2];          // how steadily it has of late
	uint8_t firstStick;        // it uses the joystick in port 1, by that
	// The cassette: PLAY is down, its level, and what's left of the pulse when the motor is off
	uint8_t asks;              // how many frames BASIC has been busy since it last waited for a line, from 1; 0 before it has
	uint8_t play, tapeLevel, tapeMoves, tapeOver;
	uint32_t tapeLeft;
	uint32_t tapePart;         // what's left over of a cycle where the tape was timed with another computer's clock
	struct ArqTapeAt tape;
	uint64_t driveAt;          // how far the disk drive has been run
	uint32_t frame;
	uint8_t started;           // what was to be typed for the player has been
#if C64_IS_128
	struct Mmu mmu;
	struct Z80 second;
	struct Vdc vdc;
	uint64_t vdcAt;            // how far that has been run
	uint8_t edges[64], edgeCount;  // what the fast serial port has sent that the drive hasn't seen
	uint8_t zPart;             // what's left over of the Z80's clock
	uint8_t waits;             // the 8502 hasn't had the bus since the reset
	uint8_t speed, half;       // D030: 1 for 2 MHz; and which half of a cycle the CPU is at (board.inc)
	uint8_t moreLines;         // D02F: the lines K0 to K2
	uint8_t moreKeys[3];
	uint8_t caps, wide;        // the CAPS LOCK and 40/80 DISPLAY keys are down
	uint8_t color[0x800];
	uint8_t ram[0x20000];
#else
	uint8_t color[0x400];
	uint8_t ram[0x10000];
#endif
	uint8_t typed;             // how much of the line that loads a disk's starter has been
	uint8_t again;             // it's the second one that's loaded, as the first did nothing
	uint8_t loadedTo[2];       // where the last LOAD ended when RUN was typed
};

struct C64 {
	struct C64Machine m;
	enum C64Video video;
	bool laterCias;  // it has the 6526A of later C64s. For the next c64Power
	struct C64Roms roms;
	struct Cart cart;
	const struct ArqTape* tape;
	struct Drive drive;        // device 8 on the serial bus, there once it has a ROM
	// The picture, a color of 0 to 15 a byte, and whether this frame's is wanted
	uint8_t picture[VIC2_ROWS_MOST][VIC2_DOTS];
	bool draw;
	// Once BASIC is ready it's given what loads the tape, the disk's first program, or this program (a .prg's bytes; the caller's), and runs it
	bool autostart;
	const uint8_t* program;
	size_t programSize;
	int16_t sound[C64_SOUND_MOST];
	size_t samples;
	// What the CPU and the VIC-II see in each 4 KB, made from the port, the cartridge and CIA 2; NULL is not memory
	const uint8_t* reads[16];
	const uint8_t* last;       // the last of reads, while that's watched
	uint8_t* writes[16];
	const uint8_t* vicReads[4];
	bool io;
	uint32_t at;               // the address the CPU reads, or 10000 and the byte it writes
	int told;                  // what a test program last wrote to D7FF, where they give their result, or -1
	uint64_t due;              // the first of the times above
#if C64_IS_128
	// The same for each 256 bytes in C128 mode, and the last page, which has the MMU in it
	const uint8_t* pages[256];
	uint8_t* pagesTo[256];
	const uint8_t* lastPage;
	uint8_t* lastTo;
	uint8_t *colorCpu, *colorVic;
	bool drawWide;             // as draw, for the 80-column chip's
	uint8_t wide[VDC_LINES][VDC_DOTS];  // the 80-column chip's picture, of colors from 0 to 15
#endif
};

void c64Init(struct C64* o);
// Sets which video chip it has. Call c64Power after.
void c64SetVideo(struct C64* o, enum C64Video video);
double c64Hz(const struct C64* o);         // the CPU's cycles a second
double c64FrameHz(const struct C64* o);
double c64SoundHz(const struct C64* o);
unsigned c64Rows(const struct C64* o);

// Whether it can run at all with the ROMs and the cartridge it has
bool c64Runs(const struct C64* o);
void c64Power(struct C64* o);
void c64Reset(struct C64* o);
// Runs until the picture is whole; its sound is in o->sound
void c64Frame(struct C64* o);
// One instruction, for a trace
void c64Step(struct C64* o);

void c64Key(struct C64* o, enum C64Key key, bool held);
void c64Pads(struct C64* o, uint8_t first, uint8_t second);
// The port of the joystick the program uses, from 0. Most use port 2's (1), which is what this says until one is seen to read port 1
// all the time and never port 2.
unsigned c64StickPort(const struct C64* o);
// A port's paddle lines (from 0): FF with nothing there, less as a paddle turns right, 0 for a joystick's second button
void c64Pots(struct C64* o, unsigned port, uint8_t x, uint8_t y);
// Whether the program reads the paddle lines all the time. Many games for joysticks read them once or a few times as they start.
bool c64UsesPaddles(const struct C64* o);
// Puts a tape in from its start, or takes it out (NULL); it stays the caller's
void c64Tape(struct C64* o, const struct ArqTape* tape);
// Changes the disk in the drive, which is there from the next power on if it has a ROM (o->drive.rom, set before c64Power, with the
// first disk in o->drive.disk); it stays the caller's
void c64Disk(struct C64* o, struct ArqDisk* disk);
void c64Play(struct C64* o, bool down);
bool c64TapeRuns(const struct C64* o);     // the motor is on and PLAY is down
// Whether BASIC is waiting for a line to be typed, and typing up to 10 characters (in PETSCII) into its buffer
bool c64Ready(const struct C64* o);
void c64Type(struct C64* o, const char* text);
// Call after o->m is put back from a save state
void c64Loaded(struct C64* o);

#endif
