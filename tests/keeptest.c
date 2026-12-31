/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// keeptest <core.so> <system folder>: checks what cartridges keep with the computer off, as a frontend sees it: the
// EasyFlash's flash chips and the GMod2's EEPROM, their save files and their saved states. The cartridges are made here.
#include "libretro.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks, failures;
static const char* folder;

static void check(const char* what, unsigned is, unsigned should) {
	checks++;
	if (is != should) {
		failures++;
		printf("%s: %02X, not %02X\n", what, is, should);
	}
}

// --- A cartridge's program: what it writes and reads one after another, copied to RAM first. Each read goes to the next of the results

enum { CODE_MOST = 0xE00, RESULTS_FLASH = 0xF80, RESULTS_EEPROM = 0x400 };

static uint8_t code[CODE_MOST];
static unsigned length, results, resultsAt;

static void emit(unsigned op, unsigned a) {
	if (length + 6 > CODE_MOST) {
		printf("the program is too long\n");
		exit(1);
	}
	code[length++] = (uint8_t) op, code[length++] = (uint8_t) a, code[length++] = (uint8_t) (a >> 8);
}

static void put(unsigned a, unsigned v) {
	code[length++] = 0xA9, code[length++] = (uint8_t) v;
	emit(0x8D, a);
}

static unsigned get(unsigned a) {
	emit(0xAD, a);
	emit(0x8D, resultsAt + results);
	return results++;
}

static void start(unsigned at) { length = results = 0, resultsAt = at; }

static void stop(unsigned at) { emit(0x4C, at + length); }

// Copies the pages at from to to, and goes there
static unsigned copier(uint8_t* out, unsigned from, unsigned to) {
	unsigned n = 0;
	out[n++] = 0x78, out[n++] = 0xA2, out[n++] = 0;
	unsigned const loop = n;
	for (unsigned i = 0; i < CODE_MOST; i += 0x100) {
		uint8_t const move[] = { 0xBD, (uint8_t) (from + i), (uint8_t) ((from + i) >> 8), 0x9D, (uint8_t) (to + i), (uint8_t) ((to + i) >> 8) };
		memcpy(out + n, move, sizeof(move));
		n += sizeof(move);
	}
	uint8_t const end[] = { 0xE8, 0xD0, (uint8_t) (loop - (n + 3)), 0x4C, (uint8_t) to, (uint8_t) (to >> 8) };
	memcpy(out + n, end, sizeof(end));
	return n + sizeof(end);
}

static size_t header(uint8_t* out, unsigned type, unsigned exrom, unsigned game) {
	memset(out, 0, 0x40);
	memcpy(out, "C64 CARTRIDGE   ", 16);
	out[0x13] = 0x40, out[0x14] = 1, out[0x17] = (uint8_t) type, out[0x18] = (uint8_t) exrom, out[0x19] = (uint8_t) game;
	return 0x40;
}

static size_t chip(uint8_t* out, unsigned address, const uint8_t* rom) {
	uint8_t const head[16] = { 'C', 'H', 'I', 'P', 0, 0, 0x20, 0x10, 0, 2, 0, 0, (uint8_t) (address >> 8), 0, 0x20, 0 };
	memcpy(out, head, 16);
	memcpy(out + 16, rom, 0x2000);
	return 0x2010;
}

// --- The frontend

#define CORE(X) X(retro_init) X(retro_deinit) X(retro_run) X(retro_reset) X(retro_unload_game) X(retro_set_environment) X(retro_set_video_refresh) \
	X(retro_set_audio_sample) X(retro_set_audio_sample_batch) X(retro_set_input_poll) X(retro_set_input_state) X(retro_load_game) \
	X(retro_serialize_size) X(retro_serialize) X(retro_unserialize) X(retro_get_memory_data) X(retro_get_memory_size)
#define DECLARE(name) static __typeof__(name)* p_##name;
CORE(DECLARE)

static bool environment(unsigned command, void* data) {
	switch (command) {
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: return true;
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char**) data = folder; return true;
	default: return false;
	}
}
static void picture(const void* data, unsigned width, unsigned height, size_t pitch) { (void) data, (void) width, (void) height, (void) pitch; }
static void sample(int16_t left, int16_t right) { (void) left, (void) right; }
static size_t samples(const int16_t* data, size_t frames) { (void) data; return frames; }
static void poll(void) { }
static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id) { (void) port, (void) device, (void) index, (void) id; return 0; }

static void load(const uint8_t* cartridge, size_t size) {
	struct retro_game_info const game = { "keeptest.crt", cartridge, size, NULL };
	if (!p_retro_load_game(&game)) {
		printf("the cartridge wasn't loaded\n");
		exit(1);
	}
}

static void run(unsigned frames) {
	while (frames--) {
		p_retro_run();
	}
}

static unsigned mask = 0xFF;  // the bits of a result that count

static unsigned result(unsigned n) { return mask & ((const uint8_t*) p_retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM))[resultsAt + n]; }

static uint8_t* saveFile(size_t* size) {
	*size = p_retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
	return p_retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
}

// The same for both: the save file is there again after the cartridge is put in again, a state brings it back too, and both are the same
// after another load
static void keeps(const char* name, const uint8_t* cartridge, size_t length_, unsigned first, unsigned fresh, unsigned kept) {
	char what[64];
	size_t size, again;
	load(cartridge, length_);
	run(40);
	snprintf(what, sizeof(what), "%s, new", name);
	check(what, result(first), fresh);
	uint8_t* const file = malloc(saveFile(&size) ? size : 1);
	memcpy(file, saveFile(&size), size);
	size_t const stateSize = p_retro_serialize_size();
	uint8_t* const state = malloc(stateSize), *const second = malloc(stateSize);
	snprintf(what, sizeof(what), "%s, a state is saved", name);
	check(what, p_retro_serialize(state, stateSize), true);
	p_retro_unload_game();

	load(cartridge, length_);
	memcpy(saveFile(&again), file, size);
	run(40);
	snprintf(what, sizeof(what), "%s, with its save file", name);
	check(what, result(first), kept);
	p_retro_reset();
	run(40);
	snprintf(what, sizeof(what), "%s, after a reset", name);
	check(what, result(first), kept);
	p_retro_unload_game();

	load(cartridge, length_);
	snprintf(what, sizeof(what), "%s, a state is loaded", name);
	check(what, p_retro_unserialize(state, stateSize), true);
	snprintf(what, sizeof(what), "%s, the save file from a state", name);
	check(what, memcmp(saveFile(&again), file, size) != 0, 0);
	snprintf(what, sizeof(what), "%s, the state saved again", name);
	check(what, p_retro_serialize(second, stateSize) && !memcmp(state, second, stateSize), true);
	p_retro_reset();
	run(40);
	snprintf(what, sizeof(what), "%s, started again after a state", name);
	check(what, result(first), kept);
	p_retro_unload_game();
	free(file), free(state), free(second);
}

// --- The EasyFlash

static void command(unsigned base, unsigned what) { put(base + 0x555, 0xAA), put(base + 0x2AA, 0x55), put(base + 0x555, what); }

static void program(unsigned base, unsigned at, unsigned v) { command(base, 0xA0), put(base + at, v); }

static void easyFlash(void) {
	enum { BANK = 0xDE00, LOW = 0x8000, HIGH = 0xE000 };
	static uint8_t low[0x2000], high[0x2000], cartridge[0x5000];
	start(RESULTS_FLASH);
	put(BANK, 9);
	unsigned const first = get(LOW);
	put(BANK, 1);
	unsigned const empty = get(LOW + 0x123);
	program(LOW, 0x123, 0x5A);
	unsigned const written = get(LOW + 0x123);
	program(LOW, 0x123, 0xF0);
	unsigned const twice = get(LOW + 0x123);
	command(LOW, 0x90);
	unsigned const maker = get(LOW), device = get(LOW + 1), other = get(HIGH + 1);
	put(LOW, 0xF0);
	unsigned const back = get(LOW + 0x123);
	program(HIGH, 0x10, 0x77);
	unsigned const upper = get(HIGH + 0x10);
	put(LOW + 0x200, 0x12);
	unsigned const alone = get(LOW + 0x200);
	put(BANK, 0);
	unsigned const file = get(LOW + 5);
	put(BANK, 9);
	program(LOW, 0, 0x3C);
	put(BANK, 1);
	command(LOW, 0x80), put(LOW + 0x555, 0xAA), put(LOW + 0x2AA, 0x55), put(LOW, 0x30);
	unsigned const erased = get(LOW + 0x123), upperStill = get(HIGH + 0x10);
	put(BANK, 0);
	unsigned const fileErased = get(LOW + 5);
	put(BANK, 9);
	unsigned const nextSector = get(LOW);
	put(0xDF80, 0x99);
	unsigned const ram = get(0xDF80);
	stop(0x200);

	memset(low, 0x11, sizeof(low)), memset(high, 0xFF, sizeof(high));
	copier(high, 0xE100, 0x200);
	memcpy(high + 0x100, code, CODE_MOST);
	for (unsigned i = 0x1FFA; i < 0x2000; i += 2) {
		high[i] = 0, high[i + 1] = 0xE0;
	}
	size_t n = header(cartridge, 32, 1, 0);
	n += chip(cartridge + n, 0x8000, low);
	n += chip(cartridge + n, 0xA000, high);

	load(cartridge, n);
	run(40);
	check("flash, a bank the file hasn't", result(empty), 0xFF);
	check("flash, written", result(written), 0x5A);
	check("flash, written twice", result(twice), 0x50);
	check("flash, the maker", result(maker), 0x01);
	check("flash, the device", result(device), 0xA4);
	check("flash, the other chip meanwhile", result(other), 0xFF);
	check("flash, after that", result(back), 0x50);
	check("flash, the second chip", result(upper), 0x77);
	check("flash, a write without a command", result(alone), 0xFF);
	check("flash, the file's own", result(file), 0x11);
	check("flash, erased", result(erased), 0xFF);
	check("flash, the second chip after that", result(upperStill), 0x77);
	check("flash, the same sector's other bank", result(fileErased), 0xFF);
	check("flash, the next sector", result(nextSector), 0x3C);
	check("the EasyFlash's RAM", result(ram), 0x99);
	size_t size;
	uint8_t* const save = malloc(saveFile(&size) ? size : 1);
	memcpy(save, saveFile(&size), size);
	p_retro_unload_game();

	keeps("EasyFlash", cartridge, n, first, 0xFF, 0x3C);

	// Another version of the same game doesn't get the first one's
	cartridge[0x40 + 16 + 0x1000] ^= 1;
	load(cartridge, n);
	memcpy(saveFile(&size), save, size);
	run(40);
	check("flash, another file's save", result(first), 0xFF);
	p_retro_unload_game();
	free(save);
}

// --- The GMod2

enum { REGISTER = 0xDE00, SELECT = 0x40, CLOCK = 0x20, DATA = 0x10 };

static void bits(unsigned v, unsigned count) {
	while (count--) {
		unsigned const line = SELECT | (v >> count & 1 ? DATA : 0);
		put(REGISTER, line), put(REGISTER, line | CLOCK);
	}
	put(REGISTER, SELECT);
}

static void letGo(void) { put(REGISTER, 0); }

static void writeWord(unsigned at, unsigned v) { bits(0x1400 | at, 13), bits(v, 16), letGo(); }

// The place of 17 results: the 0 before it, and the word's bits
static unsigned readWord(unsigned at) {
	bits(0x1800 | at, 13);
	unsigned const n = get(REGISTER);
	for (unsigned i = 0; i < 16; i++) {
		put(REGISTER, SELECT | CLOCK);
		get(REGISTER);
		put(REGISTER, SELECT);
	}
	letGo();
	return n;
}

static unsigned word(unsigned n) {
	unsigned v = 0;
	for (unsigned i = 1; i <= 16; i++) {
		v = v << 1 | result(n + i) >> 7;
	}
	return v;
}

static void gmod2(void) {
	static uint8_t rom[0x2000], cartridge[0x3000];
	start(RESULTS_EEPROM);
	unsigned const before = readWord(0x155);
	writeWord(0x155, 0x1234);  // (not allowed yet)
	unsigned const shut = readWord(0x155);
	bits(0x1300, 13), letGo();
	writeWord(0x155, 0xA5C3);
	put(REGISTER, SELECT);
	unsigned const ready = get(REGISTER);
	letGo();
	unsigned const written = readWord(0x155);
	bits(0x1000, 13), letGo();
	writeWord(0x155, 0);
	unsigned const shutAgain = readWord(0x155);
	stop(0xC000);

	memset(rom, 0xFF, sizeof(rom));
	memcpy(rom, "\x09\x80\x09\x80\xC3\xC2\xCD\x38\x30", 9);
	copier(rom + 9, 0x8100, 0xC000);
	memcpy(rom + 0x100, code, CODE_MOST);
	size_t n = header(cartridge, 60, 0, 1);
	n += chip(cartridge + n, 0x8000, rom);

	load(cartridge, n);
	run(40);
	check("EEPROM, empty", word(before), 0xFFFF);
	check("EEPROM, the 0 before a word", result(before) >> 7, 0);
	check("EEPROM, a write before it's allowed", word(shut), 0xFFFF);
	check("EEPROM, ready", result(ready) >> 7, 1);
	check("EEPROM, written", word(written), 0xA5C3);
	check("EEPROM, a write when it isn't allowed again", word(shutAgain), 0xA5C3);
	p_retro_unload_game();
	mask = 0x80;
	keeps("GMod2", cartridge, n, before + 2, 0x80, 0);  // (the word's second bit: 1 when it's empty)
	mask = 0xFF;
}

int main(int argc, char** argv) {
	void* const core = argc == 3 ? dlopen(argv[1], RTLD_NOW) : NULL;
	if (!core) {
		printf("%s\n", argc == 3 ? dlerror() : "keeptest <core.so> <system folder>");
		return 1;
	}
	folder = argv[2];
#define FIND(name) p_##name = (__typeof__(name)*) dlsym(core, #name);
	CORE(FIND)
	p_retro_set_environment(environment);
	p_retro_set_video_refresh(picture);
	p_retro_set_audio_sample(sample);
	p_retro_set_audio_sample_batch(samples);
	p_retro_set_input_poll(poll);
	p_retro_set_input_state(input);
	p_retro_init();
	easyFlash();
	gmod2();
	p_retro_deinit();
	printf("%u checks, %u failures\n", checks, failures);
	return failures != 0;
}
