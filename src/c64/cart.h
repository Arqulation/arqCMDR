/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQCMDR_CART_H
#define ARQCMDR_CART_H

// What's in the C64's expansion port: a cartridge's ROM, and the board that puts it in the computer's memory. The
// boards have the numbers the .crt format gives them.

#include "keep.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum CartType {
	CART_PLAIN = 0, CART_ACTION_REPLAY = 1, CART_POWER = 2, CART_FINAL_3 = 3, CART_SIMONS_BASIC = 4, CART_OCEAN = 5, CART_EXPERT = 6,
	CART_FUN_PLAY = 7, CART_SUPER_GAMES = 8, CART_ATOMIC_POWER = 9, CART_FASTLOAD = 10, CART_WESTERMANN = 11, CART_REX = 12,
	CART_FINAL_1 = 13, CART_MAGIC_FORMEL = 14, CART_GAME_SYSTEM = 15, CART_WARP_SPEED = 16, CART_DINAMIC = 17, CART_ZAXXON = 18,
	CART_MAGIC_DESK = 19, CART_SNAPSHOT_5 = 20, CART_COMAL_80 = 21, CART_STRUCTURED_BASIC = 22, CART_EASYFLASH = 32, CART_RETRO_REPLAY = 36, CART_KINGSOFT = 54,
	CART_RGCD = 57, CART_GMOD2 = 60, CART_MAX_BASIC = 61, CART_NONE = 0xFF,
};

// The two lines that say what the computer's memory shows, each 1 when the cartridge leaves it alone
enum { CART_GAME = 1, CART_EXROM = 2, CART_OFF = 3, CART_8K = 1, CART_16K = 0, CART_ULTIMAX = 2 };

enum { CART_HALF = 0x2000, CART_BANK = 2 * CART_HALF, CART_BANKS_MOST = 64, CART_RAM = 0x2000, CART_RAMS = 4 };

// What's saved
struct CartState {
	uint8_t lines;          // CART_GAME and CART_EXROM
	uint8_t low, high;      // the banks at ROML and ROMH
	uint8_t control;        // the board's register, as last written
	uint8_t off;            // it takes no more notice until a reset
	uint8_t ramLow;         // its RAM is at ROML
	uint8_t ramHigh;        // its RAM is at ROMH
	uint8_t ramBank;        // which 8 KB of it
	uint8_t control2, written;  // the Retro Replay's second register, and whether it's been written
	uint8_t atKernal;       // ROMH is at E000 for the CPU, with the rest of the memory as if no cartridge was there
	uint8_t portControl[2]; // Magic Formel's
	uint8_t nmi;
	uint8_t freezing;       // its button has been pressed, and the CPU hasn't come to its NMI yet
	uint8_t frozen;         // an Action Replay's program hasn't said yet that it has seen the button
	uint64_t charged;       // when Fastload's capacitor turns its ROM off
	uint8_t ram[CART_RAM * CART_RAMS];
};

struct Cart {
	enum CartType type;
	uint8_t subtype;
	uint8_t start;          // the lines at reset
	uint8_t* rom;           // CART_BANK bytes a bank: ROML's half, then ROMH's
	unsigned banks;         // a power of 2
	uint32_t crc;
	bool firstStick;        // it's known to read both joysticks and to be played with the one in port 1
	bool lucky;             // it's known to start only from some of the states a computer can come on in
	char name[33];
	bool ultimax;           // its program starts at reset without the computer's ROMs
	bool ramShut;           // its RAM at ROML is written only in Ultimax mode; the computer's own is, otherwise
	bool watchesLow;        // it wants to know of each read of ROML
	struct Keep* keep;      // what it keeps with the computer off, or NULL
};

// A cartridge from a .crt file, or from a ROM alone (4, 8 or 16 KB). False when it isn't one, or is on a board that isn't
// known, with why in wrong.
bool cartOpen(struct Cart* c, const uint8_t* data, size_t size, const char** wrong);
void cartClose(struct Cart* c);

void cartReset(const struct Cart* c, struct CartState* s);
void cartLoaded(const struct Cart* c, struct CartState* s);
// Reads and writes at DE00-DFFF. A read gives what's on the bus when the board leaves it alone.
uint8_t cartReadIo(const struct Cart* c, struct CartState* s, unsigned address, uint8_t bus, uint64_t clock);
void cartWriteIo(const struct Cart* c, struct CartState* s, unsigned address, uint8_t data, uint64_t clock);
// Its freeze button is pressed: false when it has none, or one that does nothing now. The CPU then gets an NMI, and cartFreeze is
// for when it reads where that goes, which is when the board shows its own program.
bool cartPress(const struct Cart* c, struct CartState* s);
void cartFreeze(const struct Cart* c, struct CartState* s);
// A write to ROML or ROMH in Ultimax mode, for a board with flash chips. True when what they show is somewhere else now
bool cartWriteRom(const struct Cart* c, const struct CartState* s, unsigned address, uint8_t data);
// A read of ROML, for a board that watches them
void cartReadLow(const struct Cart* c, struct CartState* s, unsigned address, uint64_t clock);

static inline uint8_t* cartRam(struct CartState* s) { return s->ram + (size_t) s->ramBank * CART_RAM; }
// (A flash chip shows what it is for as long as a program has asked for that)
static inline const uint8_t* cartLow(const struct Cart* c, const struct CartState* s) {
	return c->keep && c->keep->s.identify[0] ? c->keep->ident : c->rom + (size_t) s->low * CART_BANK;
}
static inline const uint8_t* cartHigh(const struct Cart* c, const struct CartState* s) {
	return c->keep && c->keep->s.identify[1] ? c->keep->ident : c->rom + (size_t) s->high * CART_BANK + CART_HALF;
}

#endif
