/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Cartridges, after the published description of the .crt format (Peter Schepers's CRT.txt and its later additions),
// which says what each board does.
#include "cart.h"

#include "crc32.h"

#include <stdlib.h>
#include <string.h>

static uint32_t be(const uint8_t* p, unsigned bytes) {
	uint32_t v = 0;
	while (bytes--) {
		v = v << 8 | *p++;
	}
	return v;
}

// The lines a board has at reset, whatever its file says; CART_NONE's for one that isn't known
static unsigned startLines(enum CartType type, unsigned said) {
	switch (type) {
	case CART_PLAIN: return said;
	case CART_OCEAN: case CART_POWER: case CART_SUPER_GAMES: case CART_WESTERMANN: case CART_FINAL_1: case CART_FINAL_3: case CART_WARP_SPEED:
	case CART_ZAXXON: case CART_COMAL_80: case CART_KINGSOFT: return CART_16K;
	case CART_ACTION_REPLAY: case CART_ATOMIC_POWER: case CART_SIMONS_BASIC: case CART_FUN_PLAY: case CART_FASTLOAD: case CART_REX:
	case CART_GAME_SYSTEM: case CART_DINAMIC: case CART_MAGIC_DESK: case CART_STRUCTURED_BASIC: case CART_RGCD: case CART_GMOD2: case CART_RETRO_REPLAY: return CART_8K;
	case CART_SNAPSHOT_5: case CART_EASYFLASH: case CART_MAX_BASIC: return CART_ULTIMAX;
	case CART_EXPERT: case CART_MAGIC_FORMEL: return CART_OFF;
	default: return CART_NONE;
	}
}

// Puts size bytes in a half of a bank, over and over until it's full
static void put(uint8_t* half, const uint8_t* data, size_t size) {
	for (size_t at = 0; at < CART_HALF; at += size) {
		memcpy(half + at, data, size < CART_HALF - at ? size : CART_HALF - at);
	}
}

// A chip at an address in a bank. (One of 4 KB at F000 answers at E000 too.)
static bool putChip(struct Cart* c, unsigned bank, unsigned address, const uint8_t* data, size_t size) {
	if (bank >= CART_BANKS_MOST || !size || size > CART_BANK || size & (size - 1)) {
		return false;
	}
	uint8_t* const at = c->rom + (size_t) bank * CART_BANK;
	bool const low = address < 0xA000;
	if (size == CART_BANK) {
		memcpy(at, data, size);
	} else if (!low || address >= 0x8000) {
		put(at + (low ? 0 : CART_HALF), data, size);
	}
	if (low && size == CART_HALF && (c->type == CART_OCEAN || c->type == CART_ACTION_REPLAY || c->type == CART_ATOMIC_POWER || c->type == CART_RETRO_REPLAY)) {
		put(at + CART_HALF, data, size);  // (a ROM that's at both)
	}
	c->banks = bank >= c->banks ? bank + 1 : c->banks;
	return true;
}

static bool openPlain(struct Cart* c, const uint8_t* data, size_t size) {
	// (A dump with where it loads in front)
	if (size % 0x1000 == 2) {
		data += 2, size -= 2;
	}
	if (size != 0x1000 && size != 0x2000 && size != 0x4000) {
		return false;
	}
	bool const starts = size >= 9 && !memcmp(data + 4, "\xC3\xC2\xCD\x38\x30", 5);
	const uint8_t* const vectors = data + size - 6;
	bool const ultimax = !starts && vectors[3] >= 0x80 && (vectors[3] < 0xA0 || vectors[3] >= 0xE0);
	if (!starts && !ultimax) {
		return false;
	}
	c->type = CART_PLAIN;
	c->start = ultimax ? CART_ULTIMAX : size == 0x4000 ? CART_16K : CART_8K;
	return putChip(c, 0, ultimax && size < 0x4000 ? 0xE000 : 0x8000, data, size);
}

// Cartridges that read both joysticks all the time, but start or play with port 1's only, by the CRC of the file: nothing in how they
// read them tells. Most others that read both go by either, and a few by port 2's only
static const uint32_t firstSticks[] = { 0x185F2310, 0x6D8F51A4, 0xD5A4BBD6, 0x4B211F27, 0x13D082C1, 0x29424408, 0x16A574F9 };

// Cartridges that have the KERNAL set its timer before anything has written the PAL flag it goes by (02A6), and later hide the I/O with
// interrupts on: when the timer's falls in that moment nothing can answer it. With a RAM that comes up with 0 there it always does, and
// otherwise it's the picture's place that decides
static const uint32_t luckyOnes[] = { 0x6CCE06EB };

bool cartOpen(struct Cart* c, const uint8_t* data, size_t size, const char** wrong) {
	memset(c, 0, sizeof(*c));
	*wrong = "it isn't a C64 cartridge";
	c->rom = malloc((size_t) CART_BANKS_MOST * CART_BANK);
	if (!c->rom) {
		return false;
	}
	memset(c->rom, 0xFF, (size_t) CART_BANKS_MOST * CART_BANK);
	unsigned said = CART_OFF;
	bool upper = false;  // it has ROMs of their own at A000
	c->crc = arqCrc32(data, size);
	for (unsigned n = 0; n < sizeof(firstSticks) / sizeof(*firstSticks); n++) {
		c->firstStick |= firstSticks[n] == c->crc;
	}
	for (unsigned n = 0; n < sizeof(luckyOnes) / sizeof(*luckyOnes); n++) {
		c->lucky |= luckyOnes[n] == c->crc;
	}
	if (size < 0x40 || memcmp(data, "C64 CARTRIDGE   ", 16)) {
		if (!openPlain(c, data, size)) {
			cartClose(c);
			return false;
		}
	} else {
		c->type = (enum CartType) be(data + 0x16, 2);
		c->subtype = data[0x1A];
		said = (data[0x18] ? CART_EXROM : 0u) | (data[0x19] ? CART_GAME : 0u);
		c->start = (uint8_t) startLines(c->type, said);
		if (c->start == CART_NONE) {
			*wrong = "it's on a board that isn't known yet";
			cartClose(c);
			return false;
		}
		memcpy(c->name, data + 0x20, 32);
		// (Some files say their header is shorter than it is)
		size_t at = be(data + 0x10, 4);
		at = at < 0x40 || at > size ? 0x40 : at;
		bool any = false;
		upper = false;
		while (at + 0x10 <= size && !memcmp(data + at, "CHIP", 4)) {
			size_t const packet = be(data + at + 4, 4), chip = be(data + at + 0x0E, 2), left = size - at - 0x10;
			unsigned bank = be(data + at + 0x0A, 2);
			// This one's are as they're written to its register
			if (c->type == CART_FUN_PLAY && bank < 0x40) {
				bank = (bank >> 3 & 7) | (bank & 1) << 3;
			}
			// (Some files say a ROM is larger than what they have of it)
			unsigned const address = be(data + at + 0x0C, 2);
			upper |= address >= 0xA000;
			size_t const there = chip < left ? chip : left;
			for (size_t from = 0; from < there;) {
				size_t part = CART_BANK;
				while (part > there - from) {
					part /= 2;
				}
				if (part < 0x100 || !putChip(c, bank, address + (unsigned) from, data + at + 0x10 + from, part)) {
					break;
				}
				from += part;
				any = true;
			}
			at += packet >= chip + 0x10 ? packet : chip + 0x10;
		}
		if (!any) {
			*wrong = "its file has no ROM that can be read";
			cartClose(c);
			return false;
		}
	}
	unsigned banks = 1;
	while (banks < c->banks) {
		banks *= 2;
	}
	c->banks = banks;
	if (c->type == CART_OCEAN) {
		// (Two boards share the number: one has nothing at A000, as its file says, but for one with ROMs there)
		c->start = upper || said == CART_16K ? CART_16K : CART_8K;
	}
	if (c->type == CART_PLAIN && (c->start == CART_OFF || (c->start == CART_16K && !upper))) {
		// (A file that says its ROM is never seen has that wrong, and so has one of 8K that says it's of 16K: with nothing at A000 BASIC is there, and
		// some call it)
		bool filled = false;
		for (unsigned i = 0; i < CART_HALF; i++) {
			filled |= c->rom[CART_HALF + i] != 0xFF;
		}
		c->start = filled ? CART_16K : CART_8K;
	}
	if (c->type == CART_PLAIN && c->start == CART_ULTIMAX && c->rom[CART_BANK - 4] == 0xFF && c->rom[CART_BANK - 3] == 0xFF) {
		// (Nor can one be in Ultimax mode with nothing to start from)
		c->start = CART_8K;
	}
	if (c->type == CART_EASYFLASH) {
		c->banks = CART_BANKS_MOST;  // (what its file leaves out is empty)
	}
	if (c->type == CART_EASYFLASH || c->type == CART_GMOD2) {
		c->keep = keepOpen(c->rom, c->type == CART_EASYFLASH, c->crc);
		if (!c->keep) {
			*wrong = "there isn't enough memory";
			cartClose(c);
			return false;
		}
	}
	c->ultimax = c->start == CART_ULTIMAX;
	c->ramShut = c->type == CART_RETRO_REPLAY && c->subtype == 0;
	c->watchesLow = c->type == CART_ZAXXON || c->type == CART_FASTLOAD;
	return true;
}

void cartClose(struct Cart* c) {
	keepClose(c->keep);
	free(c->rom);
	memset(c, 0, sizeof(*c));
	c->type = CART_NONE;
	c->start = CART_OFF;
}

void cartReset(const struct Cart* c, struct CartState* s) {
	memset(s, 0, sizeof(*s));
	if (c->keep) {
		keepReset(c->keep);
	}
	s->lines = c->rom ? c->start : CART_OFF;
	s->charged = 512;
	s->ramLow = c->type == CART_SNAPSHOT_5;  // (its register is 0 at reset, which is its RAM's to be seen)
	s->atKernal = c->type == CART_MAGIC_FORMEL;
	if (c->type == CART_EXPERT && c->rom) {
		memcpy(s->ram, cartLow(c, s), CART_RAM);  // (the program its owner has loaded into its RAM)
	}
	if (c->type == CART_RGCD && c->subtype == 1) {
		s->low = (uint8_t) (c->banks - 1);
	}
}

void cartLoaded(const struct Cart* c, struct CartState* s) {
	s->lines &= 3;
	s->low = c->rom ? s->low & (c->banks - 1) : 0;
	s->high = c->rom ? s->high & (c->banks - 1) : 0;
	s->nmi = s->nmi != 0;
	s->ramLow = s->ramLow != 0;
	s->ramHigh = s->ramHigh != 0;
	s->ramBank &= CART_RAMS - 1;
	s->atKernal = s->atKernal != 0;
	s->freezing = s->freezing != 0;
	s->frozen = s->frozen != 0;
}

static void bank(const struct Cart* c, struct CartState* s, unsigned low, unsigned high) {
	s->low = (uint8_t) (low & (c->banks - 1));
	s->high = (uint8_t) (high & (c->banks - 1));
}

// The Action Replay's register, and those of the boards after it. What each shows with 22 written is as measured on real ones
// (the test suite's nordicpower/readme.txt).
static void replayMap(const struct Cart* c, struct CartState* s) {
	uint8_t const data = s->control;
	bool const retro = c->type == CART_RETRO_REPLAY;
	unsigned const n = (data >> 3 & 3) | (retro ? (data >> 5 & 4) | (s->control2 >> 2 & 8) : 0);
	bank(c, s, n, n);
	s->ramBank = (uint8_t) (retro ? n & 3 : 0);
	s->ramLow = data >> 5 & 1;
	s->ramHigh = 0;
	s->lines = (uint8_t) ((data & 1 ? 0 : CART_GAME) | (data & 2 ? CART_EXROM : 0));
	if ((data & 0x23) == 0x22) {
		if (c->type == CART_ATOMIC_POWER || (retro && c->subtype == 1)) {
			// ROM at 8000 and RAM at A000
			s->lines = CART_16K;
			s->ramLow = 0;
			s->ramHigh = 1;
		} else if (retro) {
			s->ramLow = 0;
		}
	}
	// Until its program has said that it has seen the button, a board shows its ROM at E000 and nothing else, whatever is written:
	// read from real Retro Replays and Nordic Replays (the test suite's rr-freeze)
	s->atKernal = s->frozen;
	if (s->frozen) {
		s->lines = CART_OFF;
		s->ramLow = s->ramHigh = 0;
		if (retro && data & 0x20 && !(s->control2 & 2)) {
			s->high &= 0xFC;
		}
	}
}

static void writeReplay(const struct Cart* c, struct CartState* s, uint8_t data) {
	if (!s->off) {
		s->control = data;
		s->off = data >> 2 & 1;
		if (data & 0x40) {
			s->frozen = s->nmi = 0;
		}
		replayMap(c, s);
	}
}

enum { RETRO_BANKS_IO = 2, RETRO_NO_FREEZE = 4, RETRO_REU = 0x40, RETRO_ONCE = RETRO_BANKS_IO | RETRO_NO_FREEZE | RETRO_REU };

// Its second register: three of its bits can be written only once
static void writeRetro2(const struct Cart* c, struct CartState* s, uint8_t data) {
	if (!s->off) {
		s->control2 = s->written ? (uint8_t) ((data & ~RETRO_ONCE) | (s->control2 & RETRO_ONCE)) : data;
		s->written = 1;
		s->control = (uint8_t) ((s->control & ~0x98) | (data & 0x98));
		replayMap(c, s);
	}
}

// Where in the RAM or ROM the Retro Replay's I/O pages look: DF00's is 9F00, or with room left for a RAM expansion, DE00's is 9E00
static bool retroIo(const struct CartState* s, unsigned address, unsigned* at) {
	bool const second = address & 0x100;
	if (s->off || s->frozen || second == (s->control2 & RETRO_REU ? 1 : 0)) {
		return false;
	}
	*at = 0x1E00 | (address & 0x1FF);
	return true;
}

static uint8_t* retroRam(struct CartState* s) { return s->ram + (s->control2 & RETRO_BANKS_IO ? s->ramBank * (size_t) CART_RAM : 0); }

// Magic Formel's registers are a 6821's, two ports of 6 and 7 lines. Address lines 6 and 7 pick the register, and what's written
// is the address's low 6 bits, with the data's bit 1 as port B's last line. Worked out from what the cartridge's own program does:
// port A has the ROM's bank, port B the page of RAM at DE00, and that last line shows the ROM at E000 when it's 1.
static void writeFormel(const struct Cart* c, struct CartState* s, unsigned address, uint8_t data) {
	unsigned const port = address >> 7 & 1, value = address & 0x3F;
	if (address & 0x40) {
		s->portControl[port] = (uint8_t) value;
		if (port && (value & 0x38) == 0x30) {
			s->nmi = 0;  // (its line CB2 made low lets go of the NMI)
		}
	} else if (!(s->portControl[port] & 4)) {
		return;  // (which lines are outputs: all of them, once its program has started)
	} else if (!port) {
		bank(c, s, value & 7, value & 7);
	} else {
		s->control = value & 0x1F;
		s->atKernal = data >> 1 & 1;
	}
}

void cartWriteIo(const struct Cart* c, struct CartState* s, unsigned address, uint8_t data, uint64_t clock) {
	bool const second = address & 0x100;
	switch (c->type) {
	case CART_ACTION_REPLAY: case CART_ATOMIC_POWER:
		if (!second) {
			writeReplay(c, s, data);
		} else if (s->control & 0x20 && !s->off && !s->frozen) {
			s->ram[0x1F00 | (address & 0xFF)] = data;
		}
		break;
	case CART_RETRO_REPLAY: {
		unsigned at;
		if ((address & 0x1FE) == 0) {
			if (address & 1) {
				writeRetro2(c, s, data);
			} else {
				writeReplay(c, s, data);
			}
		} else if (s->control & 0x20 && retroIo(s, address, &at)) {
			retroRam(s)[at] = data;
		}
		break;
	}
	case CART_FINAL_3:
		if ((address & 0x1FF) == 0x1FF && !s->off) {
			bank(c, s, data & 3, data & 3);
			s->lines = (uint8_t) ((data & 0x20 ? CART_GAME : 0) | (data & 0x10 ? CART_EXROM : 0));
			s->nmi = !(data & 0x40);
			s->off = data >> 7;
		}
		break;
	case CART_SIMONS_BASIC:
		if (!second) {
			s->lines = data & 1 ? CART_16K : CART_8K;
		}
		break;
	case CART_OCEAN:
		if (!second) {
			bank(c, s, data & 0x3F, data & 0x3F);
		}
		break;
	case CART_MAGIC_FORMEL:
		if (second) {
			writeFormel(c, s, address, data);
		} else {
			s->ram[(s->control & 0x1F) << 8 | (address & 0xFF)] = data;
		}
		break;
	case CART_FUN_PLAY:
		if (!second) {
			unsigned const n = (data >> 3 & 7) | (data & 1) << 3;
			bank(c, s, n, n);
			s->lines = (data & 0xC6) == 0x86 ? CART_OFF : CART_8K;
		}
		break;
	case CART_SUPER_GAMES:
		if (second && !s->off) {
			bank(c, s, data & 3, data & 3);
			s->lines = data & 4 ? CART_OFF : CART_16K;
			s->off = data >> 3 & 1;
		}
		break;
	case CART_FINAL_1: s->lines = second ? CART_16K : CART_OFF; break;
	case CART_GAME_SYSTEM:
		if (!second) {
			bank(c, s, address & 0x3F, address & 0x3F);
			s->lines = CART_8K;
		}
		break;
	case CART_WARP_SPEED: s->lines = second ? CART_OFF : CART_16K; break;
	case CART_MAGIC_DESK:
		if (!second) {
			bank(c, s, data & 0x3F, data & 0x3F);
			s->lines = data & 0x80 ? CART_OFF : CART_8K;
		}
		break;
	case CART_SNAPSHOT_5:
		if (!second && !s->off) {
			s->nmi = 0;
			unsigned const n = (data >> 2 & 1) | (data >> 3 & 2) | (data >> 3 & 4);
			bank(c, s, n, n);
			s->ramLow = !(data & 10);
			s->lines = (uint8_t) ((data & 1 ? CART_GAME : 0) | (data & 2 ? 0 : CART_EXROM));
			s->lines = data & 8 ? CART_OFF : s->lines;
			s->off = data >> 3 & 1;
		}
		break;
	case CART_COMAL_80:
		if (!second) {
			bank(c, s, data & 3, data & 3);
			s->lines = data & 0x20 ? CART_OFF : CART_16K;
		}
		break;
	case CART_STRUCTURED_BASIC: cartReadIo(c, s, address, 0, clock); break;
	case CART_EASYFLASH:
		if (second) {
			s->ram[address & 0xFF] = data;
		} else if (address & 2) {
			// Bit 2 set, the cartridge says what GAME is; clear, a jumper does, which starts it in Ultimax mode
			s->control = data;
			s->lines = (uint8_t) ((data & 4 ? (data & 1 ? 0 : CART_GAME) : 0) | (data & 2 ? 0 : CART_EXROM));
		} else {
			bank(c, s, data & 0x3F, data & 0x3F);
		}
		break;
	case CART_KINGSOFT:
		if (!second) {
			s->lines = CART_ULTIMAX;
			s->high = (uint8_t) (c->banks > 1 ? 1 : 0);
		}
		break;
	case CART_RGCD:
		if (!second && !s->off) {
			unsigned const n = data & 7;
			bank(c, s, c->subtype == 1 ? ~n : n, 0);
			s->off = data >> 3 & 1;
			s->lines = s->off ? CART_OFF : CART_8K;
		}
		break;
	case CART_GMOD2:
		if (!second) {
			bank(c, s, data & 0x3F, data & 0x3F);
			s->control = data;
			s->lines = data & 0x40 ? CART_OFF : CART_8K;
			keepEeprom(c->keep, data & 0x40, data & 0x20, data & 0x10);
		}
		break;
	default: break;
	}
}

uint8_t cartReadIo(const struct Cart* c, struct CartState* s, unsigned address, uint8_t bus, uint64_t clock) {
	bool const second = address & 0x100;
	switch (c->type) {
	case CART_ACTION_REPLAY: case CART_ATOMIC_POWER:
		return !second || s->off || s->frozen ? bus : (s->control & 0x20 ? s->ram : cartLow(c, s))[0x1F00 | (address & 0xFF)];
	case CART_RETRO_REPLAY: {
		unsigned at;
		if ((address & 0x1FE) == 0 && !s->off) {
			return (uint8_t) ((s->control & 0x98) | (s->control2 & (RETRO_BANKS_IO | RETRO_REU | 0x20)));
		}
		return retroIo(s, address, &at) ? (s->control & 0x20 ? retroRam(s) : cartLow(c, s))[at] : bus;
	}
	case CART_FINAL_3: case CART_WARP_SPEED: case CART_FINAL_1: {
		uint8_t const v = cartLow(c, s)[0x1E00 | (address & 0x1FF)];
		if (c->type == CART_FINAL_1) {
			s->lines = second ? CART_16K : CART_OFF;
		}
		return v;
	}
	case CART_MAGIC_FORMEL: return second ? bus : s->ram[(s->control & 0x1F) << 8 | (address & 0xFF)];
	case CART_FASTLOAD:
		if (!second) {
			s->charged = clock + 512;
			s->lines = CART_8K;
			return bus;
		}
		return cartLow(c, s)[0x1F00 | (address & 0xFF)];
	case CART_EXPERT: s->atKernal = s->ramHigh = second && s->atKernal; return bus;
	case CART_WESTERMANN: s->lines = second ? CART_8K : s->lines; return bus;
	case CART_REX: s->lines = !second ? s->lines : (address & 0xFF) < 0xC0 ? CART_OFF : CART_8K; return bus;
	// A read goes back to the first bank: a loader does it last, and returns to code in that bank
	case CART_GAME_SYSTEM:
		if (!second) {
			bank(c, s, 0, 0);
			s->lines = CART_8K;
		}
		return bus;
	case CART_DINAMIC:
		if (!second) {
			bank(c, s, address & 15, address & 15);
		}
		return bus;
	case CART_SNAPSHOT_5: return second || s->off ? bus : cartLow(c, s)[0x1E00 | (address & 0xFF)];
	case CART_STRUCTURED_BASIC:
		if (!second) {
			unsigned const n = address & 3;
			bank(c, s, n >> 1, n >> 1);
			s->lines = n == 3 ? CART_OFF : CART_8K;
		}
		return bus;
	case CART_EASYFLASH: return second ? s->ram[address & 0xFF] : bus;
	case CART_KINGSOFT:
		if (!second) {
			s->lines = CART_16K;
			s->high = 0;
		}
		return bus;
	case CART_GMOD2: return second ? bus : (uint8_t) ((bus & 0x7F) | keepEepromOut(c->keep) << 7);
	default: return bus;
	}
}

bool cartWriteRom(const struct Cart* c, const struct CartState* s, unsigned address, uint8_t data) {
	unsigned const chip = address >> 13 == 7;
	if (!c->keep || !c->keep->flash || (!chip && address >> 13 != 4)) {
		return false;
	}
	return keepFlash(c->keep, chip, (unsigned) (chip ? s->high : s->low) * CART_HALF | (address & (CART_HALF - 1)), data);
}

bool cartPress(const struct Cart* c, struct CartState* s) {
	switch (c->type) {
	case CART_RETRO_REPLAY:
		if (s->control2 & RETRO_NO_FREEZE) {
			return false;
		}
		break;
	case CART_ACTION_REPLAY: case CART_ATOMIC_POWER: case CART_FINAL_3: case CART_SNAPSHOT_5: case CART_MAGIC_FORMEL: case CART_EXPERT: break;
	default: return false;
	}
	s->freezing = s->nmi = 1;
	return true;
}

void cartFreeze(const struct Cart* c, struct CartState* s) {
	s->freezing = c->type == CART_EXPERT;  // (once that's on, every NMI brings its RAM back: its own program makes some for that)
	s->off = 0;
	switch (c->type) {
	case CART_ACTION_REPLAY: case CART_ATOMIC_POWER: case CART_RETRO_REPLAY:
		s->control = 0;
		s->frozen = 1;
		replayMap(c, s);
		break;
	case CART_FINAL_3:
		bank(c, s, 0, 0);
		s->lines = CART_ULTIMAX;
		break;
	case CART_SNAPSHOT_5:
		bank(c, s, 0, 0);
		s->ramLow = 1;
		s->lines = CART_ULTIMAX;
		break;
	case CART_EXPERT: s->nmi = 0, s->atKernal = s->ramHigh = 1; break;  // (until its program reads DE00)
	case CART_MAGIC_FORMEL: s->atKernal = 1; break;  // (in the bank it was in: each has a program for this)
	default: break;
	}
}

void cartReadLow(const struct Cart* c, struct CartState* s, unsigned address, uint64_t clock) {
	if (c->type == CART_ZAXXON) {
		s->high = (uint8_t) (address >> 12 & 1 & (c->banks - 1));
	} else if (c->type == CART_FASTLOAD) {
		s->charged = clock + 512;
	}
}
