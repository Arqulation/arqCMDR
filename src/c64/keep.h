/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQCMDR_KEEP_H
#define ARQCMDR_KEEP_H

// What a cartridge keeps when the computer is off: the EasyFlash's two flash chips, which programs write to, and the GMod2's
// serial EEPROM.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { KEEP_CHIP = 0x80000, KEEP_SECTOR = 0x10000, KEEP_SECTORS = 16, KEEP_HEAD = 16, KEEP_EEPROM = 0x800, KEEP_IDENT = 0x2000 };

// What's saved of it with the machine's state, before the flash chips themselves
struct KeepState {
	uint8_t step[2];        // how far each flash chip is into a command
	uint8_t identify[2];    // it shows what it is in place of what's in it
	uint8_t selected, clock;  // the EEPROM's lines
	uint8_t phase;
	uint8_t count;          // the bits of this phase so far
	uint8_t out;            // its data line
	uint8_t writable;
	uint8_t all;            // the write is for every word
	uint8_t unused;
	uint16_t address;
	uint16_t bits;
	uint8_t eeprom[KEEP_EEPROM];  // a word's high byte first
};

struct Keep {
	struct KeepState s;
	bool flash;             // the EasyFlash's; otherwise the GMod2's
	uint8_t* rom;           // the cartridge's, a bank's 8 KB of the first chip and then the second's
	// What's in the save file, for the flash: which file it belongs to, which sectors have been written to, and those. A sector
	// that never was stays as it is in the cartridge's file
	uint8_t* save;
	uint8_t ident[KEEP_IDENT];
};

// For a cartridge's ROM of 64 banks (flash), or for the EEPROM. NULL when there's no memory for it
struct Keep* keepOpen(uint8_t* rom, bool flash, uint32_t crc);
void keepClose(struct Keep* k);
void keepReset(struct Keep* k);

// The save file's bytes, for the frontend to fill and to write
uint8_t* keepSave(struct Keep* k, size_t* size);
// They've been filled: puts them in the cartridge, or starts again when they aren't this one's
void keepSaveLoaded(struct Keep* k, uint32_t crc);

// A write to one of the flash chips, at an address in it. True when what it shows is somewhere else now
bool keepFlash(struct Keep* k, unsigned chip, unsigned address, uint8_t data);

// The EEPROM's three inputs, and its output
void keepEeprom(struct Keep* k, bool selected, bool clock, bool data);
static inline bool keepEepromOut(const struct Keep* k) { return k->s.out != 0; }

size_t keepStateSize(const struct Keep* k);
void keepStateSave(const struct Keep* k, uint8_t* out);
void keepStateLoad(struct Keep* k, const uint8_t* in);

#endif
