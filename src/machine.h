/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQCMDR_MACHINE_H
#define ARQCMDR_MACHINE_H

#include "c64.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// One of Commodore's computers as the frontend's core sees it. Each has one of these and its state to itself; what a machine doesn't have is NULL.
// Keys have the C64's names (enum C64Key), which are on all their keyboards.

// A ROM of the machine's: what it is for a player, and the names and CRC-32s it's known by. The CRC tells that it is what its name says
struct MachineRom {
	const char* what;
	size_t size;
	bool needed;  // it doesn't run without, but for a cartridge that says so itself (runs)
	struct {
		const char* name;
		uint32_t crc;
	} files[8];
};
enum { MACHINE_ROMS_MOST = 12 };

// What's put in it before it's switched on. A cartridge may come as several files, each a chip of it
enum { MACHINE_PARTS_MOST = 4 };
struct MachinePart {
	const char* name;            // the file's, with its ending
	const uint8_t* data;         // the caller's until close
	size_t size;
};
struct MachineGame {
	const uint8_t* const* roms;  // as its list has them, NULL for one that isn't there; the caller's until close
	const char* name;            // the game's file
	struct MachinePart parts[MACHINE_PARTS_MOST];  // none for a tape or a disk
	unsigned partCount;
	struct ArqDisk* disk;
	const struct ArqTape* tape;
	bool chosen;                 // the player has chosen the machine, and not its folder or the game
};

// The picture: bytes of 0 to 255 that number its colors, pitch to a row, and how much of each side of it is border
struct MachinePicture {
	const uint8_t* dots;
	unsigned pitch, width, height;
	unsigned left, right, top, bottom;
	double aspect;  // a dot's width by its height
	unsigned colors; // what's added to each byte for its number in the palette
};

struct Machine {
	const char* name;
	const char* key;              // as the option and the folders in the system folder have it
	const struct MachineRom* roms;
	unsigned romCount;
	unsigned tape;                // its number in a .tap (enum ArqTapeComputer)
	unsigned driveRom, driveRomOr;  // which of them is the disk drive's, and one that does as well
	// Whether a cartridge or a program is for it, by its ending and bytes: 0 no, 1 it may be, 2 it is
	unsigned (*claims)(const struct MachineGame* game);
	// False with *wrong set, if the game isn't one it can run
	bool (*open)(const struct MachineGame* game, const char** wrong);
	void (*close)(void);
	bool (*runs)(void);           // with the ROMs and the cartridge it has
	void (*setVideo)(enum C64Video video);  // before power; one without the other two takes the nearest
	bool (*pal)(void);
	void (*setAutostart)(bool on);
	void (*power)(void);
	void (*frame)(bool draw);
	double (*frameHz)(void);
	double (*soundHz)(void);
	const int16_t* (*sound)(size_t* samples);
	void (*picture)(struct MachinePicture* out);
	void (*palette)(uint32_t out[256]);  // 0xRRGGBB
	void (*press)(enum C64Key key, bool held);  // from C64_KEYS_ALL on they are the C128's own (enum C128Key)
	void (*pads)(uint8_t first, uint8_t second);  // its joystick ports, in its own order
	unsigned padCount;
	unsigned (*stickPort)(void);  // the one the program uses, from 0
	void (*pots)(unsigned port, uint8_t x, uint8_t y);
	bool (*usesPaddles)(void);
	struct Sid* sid;              // for the sound options
	uint8_t* turned;              // whether the player uses the stick as one, in its state
	const uint8_t* potPorts;      // the ports the program last read those of, a bit each; NULL with one port
	void (*insertTape)(const struct ArqTape* tape);
	bool (*tapeRuns)(void);
	void (*insertDisk)(struct ArqDisk* disk);
	void* drive;                  // its disk drive's state, which is saved apart
	size_t driveSize;
	const uint8_t* driveMotor;    // whether that turns
	void (*driveFlush)(void);
	void* state;                  // what's saved, but for the drive's
	size_t stateSize;
	void (*loaded)(void);
	uint8_t* ram;                 // for cheats and achievements
	size_t ramSize;
};

extern const struct Machine machineC64, machineVic20, machineC128, machinePlus4, machineC16, machinePet;
// The one the core has on (libretro.c)
const struct Machine* coreMachine(void);
#if !C64_IS_128 && !DRIVE_IS_2031  // (c128.h gives its names to the C128, and pet.h has another drive)
// The C64 itself, for what only it has: its SID, its ports' paddles and mice, and cartridges that keep something
extern struct C64 c64;
#endif
// The VIC-20's memory beyond its own, for the next time it's opened: a set of VIC20_3K and so on, or -1 for what the game wants
extern int vic20Memory;
// The PET's model (enum PetModel), for the next time it's opened, or -1 for what the game wants
extern int petModel;
// The C128's 40/80 DISPLAY key is down, for the next time it's switched on
extern bool c128Wide;
// The C128's own keys, by the names of its enum (c128.h), which the frontend's side can't include
#define C128_KEY_NUMBERS(X) \
	X(HELP) X(PAD_8) X(PAD_5) X(TAB) X(PAD_2) X(PAD_4) X(PAD_7) X(PAD_1) X(ESCAPE) X(PAD_PLUS) X(PAD_MINUS) X(LINE_FEED) X(PAD_ENTER) X(PAD_6) X(PAD_9) X(PAD_3) \
	X(ALT) X(PAD_0) X(PAD_PERIOD) X(UP) X(DOWN) X(LEFT) X(RIGHT) X(NO_SCROLL) X(CAPS)

#endif
