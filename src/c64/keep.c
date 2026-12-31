/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The flash chips are Am29F040s, after AMD's data sheet: 512 KB each, in eight sectors. A write or an erase is over at once.
// The EEPROM is an M93C86 as 1024 words, after ST's data sheet.
#include "keep.h"

#include <stdlib.h>
#include <string.h>

static const char head[] = "CMDRFLSH";

// --- The save file: the head, whose file it is (4 bytes), a bit for each sector written to (2), and the two chips

static uint8_t* saved(const struct Keep* k, unsigned chip, unsigned address) { return k->save + KEEP_HEAD + chip * KEEP_CHIP + address; }

static uint8_t* shown(const struct Keep* k, unsigned chip, unsigned address) {
	return k->rom + (address >> 13) * 2 * KEEP_IDENT + chip * KEEP_IDENT + (address & (KEEP_IDENT - 1));
}

static bool isWritten(const struct Keep* k, unsigned sector) { return k->save[12 + sector / 8] >> sector % 8 & 1; }

static void startSave(struct Keep* k, uint32_t crc) {
	memset(k->save, 0, KEEP_HEAD + 2 * KEEP_CHIP);
	memcpy(k->save, head, 8);
	for (unsigned i = 0; i < 4; i++) {
		k->save[8 + i] = (uint8_t) (crc >> 8 * i);
	}
}

// From the cartridge to the save file, or back
static void copySector(struct Keep* k, unsigned sector, bool toSave) {
	unsigned const chip = sector / 8, first = sector % 8 * KEEP_SECTOR;
	for (unsigned at = first; at < first + KEEP_SECTOR; at += KEEP_IDENT) {
		memcpy(toSave ? saved(k, chip, at) : shown(k, chip, at), toSave ? shown(k, chip, at) : saved(k, chip, at), KEEP_IDENT);
	}
}

static void write(struct Keep* k, unsigned chip, unsigned address) {
	unsigned const sector = chip * 8 + address / KEEP_SECTOR;
	if (!isWritten(k, sector)) {
		k->save[12 + sector / 8] |= (uint8_t) (1 << sector % 8);
		copySector(k, sector, true);
	}
}

struct Keep* keepOpen(uint8_t* rom, bool flash, uint32_t crc) {
	struct Keep* const k = calloc(1, sizeof(*k));
	if (!k) {
		return NULL;
	}
	k->flash = flash;
	k->rom = rom;
	memset(k->s.eeprom, 0xFF, sizeof(k->s.eeprom));
	if (flash) {
		k->save = malloc(KEEP_HEAD + 2 * KEEP_CHIP);
		if (!k->save) {
			free(k);
			return NULL;
		}
		startSave(k, crc);
		// AMD's, an Am29F040, and no sector is protected
		for (unsigned i = 0; i < KEEP_IDENT; i++) {
			k->ident[i] = (i & 3) == 0 ? 0x01 : (i & 3) == 1 ? 0xA4 : 0;
		}
	}
	keepReset(k);
	return k;
}

void keepClose(struct Keep* k) {
	if (k) {
		free(k->save);
		free(k);
	}
}

void keepReset(struct Keep* k) {
	memset(&k->s, 0, offsetof(struct KeepState, eeprom));
	k->s.out = 1;
}

uint8_t* keepSave(struct Keep* k, size_t* size) {
	*size = k->flash ? KEEP_HEAD + 2 * KEEP_CHIP : KEEP_EEPROM;
	return k->flash ? k->save : k->s.eeprom;
}

void keepSaveLoaded(struct Keep* k, uint32_t crc) {
	if (!k->flash) {
		return;
	}
	uint32_t whose = 0;
	for (unsigned i = 0; i < 4; i++) {
		whose |= (uint32_t) k->save[8 + i] << 8 * i;
	}
	if (memcmp(k->save, head, 8) || whose != crc) {
		startSave(k, crc);
		return;
	}
	for (unsigned i = 0; i < KEEP_SECTORS; i++) {
		if (isWritten(k, i)) {
			copySector(k, i, false);
		}
	}
}

// --- The flash chips

enum { READY, UNLOCKED, COMMAND, PROGRAM, ERASE, ERASE_UNLOCKED, ERASE_WHAT };

bool keepFlash(struct Keep* k, unsigned chip, unsigned address, uint8_t data) {
	uint8_t* const step = &k->s.step[chip];
	unsigned const a = address & 0x7FF;
	bool const was = k->s.identify[chip];
	if (*step == PROGRAM) {
		// (Bits only go from 1 to 0)
		write(k, chip, address);
		*shown(k, chip, address) &= data;
		*saved(k, chip, address) = *shown(k, chip, address);
		*step = READY;
		return false;
	}
	if (data == 0xF0) {
		*step = READY;
		k->s.identify[chip] = 0;
		return was;
	}
	switch (*step) {
	case READY: case ERASE: *step = a == 0x555 && data == 0xAA ? (uint8_t) (*step + 1) : READY; break;
	case UNLOCKED: case ERASE_UNLOCKED: *step = a == 0x2AA && data == 0x55 ? (uint8_t) (*step + 1) : READY; break;
	case COMMAND:
		*step = READY;
		if (a == 0x555) {
			k->s.identify[chip] = data == 0x90;
			*step = data == 0xA0 ? PROGRAM : data == 0x80 ? ERASE : READY;
		}
		break;
	default:
		*step = READY;
		for (unsigned i = 0; i < 8; i++) {
			if ((data == 0x10 && a == 0x555) || (data == 0x30 && i == address / KEEP_SECTOR)) {
				k->save[12 + chip] |= (uint8_t) (1 << i);
				memset(saved(k, chip, i * KEEP_SECTOR), 0xFF, KEEP_SECTOR);
				copySector(k, chip * 8 + i, false);
			}
		}
	}
	return was != (k->s.identify[chip] != 0);
}

// --- The EEPROM. An instruction is a 1, two bits that say what, and ten of the word's address

enum { WAITING, INSTRUCTION, READING, WRITING, WRITTEN };

static void put(struct KeepState* s, unsigned word, uint16_t v) {
	s->eeprom[2 * word] = (uint8_t) (v >> 8), s->eeprom[2 * word + 1] = (uint8_t) v;
}

static uint16_t get(const struct KeepState* s, unsigned word) { return (uint16_t) (s->eeprom[2 * word] << 8 | s->eeprom[2 * word + 1]); }

static void instruction(struct KeepState* s) {
	unsigned const what = s->bits >> 10 & 3, address = s->bits & 0x3FF;
	s->address = (uint16_t) address;
	s->count = 0;
	s->all = what == 0;
	s->phase = WAITING;
	switch (what) {
	case 2:
		s->phase = READING;
		s->bits = get(s, address);
		s->out = 0;  // (a 0 comes before the word)
		break;
	case 1: s->phase = WRITING; break;
	case 3: s->phase = WRITTEN, s->bits = 0xFFFF; break;
	default:
		switch (address >> 8) {
		case 0: s->writable = 0; break;
		case 1: s->phase = WRITING; break;
		case 2: s->phase = WRITTEN, s->bits = 0xFFFF; break;
		default: s->writable = 1;
		}
	}
}

void keepEeprom(struct Keep* k, bool selected, bool clock, bool data) {
	struct KeepState* const s = &k->s;
	if (!selected) {
		// What was to be written is as it's let go
		if (s->selected && s->phase == WRITTEN && s->writable) {
			for (unsigned i = s->all ? 0 : s->address; i <= (s->all ? 0x3FFu : s->address); i++) {
				put(s, i, s->bits);
			}
		}
		s->phase = WAITING;
		s->out = 1;
	} else if (clock && !s->clock) {
		switch (s->phase) {
		case WAITING:
			if (data) {
				s->phase = INSTRUCTION, s->count = 0, s->bits = 0;
			}
			break;
		case INSTRUCTION:
			s->bits = (uint16_t) (s->bits << 1 | data);
			if (++s->count == 12) {
				instruction(s);
			}
			break;
		case READING:
			if (s->count == 16) {
				s->address = (s->address + 1) & 0x3FF, s->bits = get(s, s->address), s->count = 0;
			}
			s->out = s->bits >> 15;
			s->bits = (uint16_t) (s->bits << 1);
			s->count++;
			break;
		case WRITING:
			s->bits = (uint16_t) (s->bits << 1 | data);
			if (++s->count == 16) {
				s->phase = WRITTEN;
			}
			break;
		default: break;
		}
	}
	s->selected = selected, s->clock = clock;
}

// --- With the machine's state

size_t keepStateSize(const struct Keep* k) { return sizeof(k->s) + (k->flash ? KEEP_HEAD + 2 * KEEP_CHIP : 0); }

void keepStateSave(const struct Keep* k, uint8_t* out) {
	memcpy(out, &k->s, sizeof(k->s));
	if (k->flash) {
		memcpy(out + sizeof(k->s), k->save, KEEP_HEAD);
		memcpy(out + sizeof(k->s) + KEEP_HEAD, k->rom, 2 * KEEP_CHIP);
	}
}

void keepStateLoad(struct Keep* k, const uint8_t* in) {
	memcpy(&k->s, in, sizeof(k->s));
	for (unsigned i = 0; i < 2; i++) {
		k->s.step[i] = k->s.step[i] > ERASE_WHAT ? READY : k->s.step[i];
	}
	k->s.address &= 0x3FF;
	if (k->flash) {
		memcpy(k->rom, in + sizeof(k->s) + KEEP_HEAD, 2 * KEEP_CHIP);
		// (whose it is stays: a state is only loaded with the game it was made with)
		memcpy(k->save + 12, in + sizeof(k->s) + 12, 2);
		memset(k->save + KEEP_HEAD, 0, 2 * KEEP_CHIP);
		for (unsigned i = 0; i < KEEP_SECTORS; i++) {
			if (isWritten(k, i)) {
				copySector(k, i, true);
			}
		}
	}
}
