/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Runs a cartridge, tape or program with no window: cmdrrun ROMS-FOLDER [FILE] [options]
//   -f N        frames to run (600)          -n          an NTSC C64
//   -s N        save a picture every N frames, or only at the end
//   -o NAME     where: NAME-000600.ppm       -w FILE     the sound, as 16-bit samples
//   -g FILE     a program to load and run with the cartridge there
//   -i FILE     a disk in the drive (or as FILE itself), with dos1541-325302-01+901229-05.bin among the ROMs
//   -k N:KEY    hold a key (its number in c64.h) for 10 frames from frame N
//   -z N        press a freezer cartridge's button at frame N
//   -q          the disk has no notch: it can't be written to
//   -t TEXT     type it once BASIC is ready (/ is Return)  -p N:BITS   joystick 1 and 2 from frame N on (bits 0-4; 8-12)
//   -h          a hash of every picture and all the sound, for comparing builds
//   -e          stop when the program writes to D7FF, as test programs do: 0 is a pass
//   -c FILE     compare the last picture with one from a file (384 x 272 or 247, a color a byte)
//   -m N        the SID: 6581 or 8580        -v N        the VIC-II: 1 NTSC, 2 the first NTSC, 3 PAL-N
//   -r          save and load the state before every frame
//   -b          only time it
//   -u HEX      what's in memory here in place of the screen's text
//   -x HEX      each time the CPU gets here: when, and the last of the program's own instructions before, loops left out
//   -y FILE     all its memory at the end, as it is
//   -W HEX      each time the byte here changes: when, and the instruction
//   -T N:FILE   another tape from frame N on: a side turned over
//   -P N:HEX:HEX  put a byte here at frame N (up to 16 of these)
//   -Q N        stop once the tape has for N frames
//   -E          the addresses in the system ROMs that the program itself jumps to, for docs/ROMSPEC.md: not what's there
//   -L          a trace of the program's own instructions for the whole run, each run of the same address once
//   -H          with -L: our own ROMs' part left out too
//   -S          each change of the serial bus's lines, for docs/ROMSPEC.md: who pulls which low, and how long after the last
//   -d N:COUNT  a trace of COUNT instructions from frame N on
#include "c64.h"
#include "t64.h"
#include "palette.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint8_t* load(const char* path, size_t* size) {
	FILE* const f = fopen(path, "rb");
	if (!f) {
		return NULL;
	}
	fseek(f, 0, SEEK_END);
	*size = (size_t) ftell(f);
	rewind(f);
	uint8_t* const data = malloc(*size + 1);
	*size = data ? fread(data, 1, *size, f) : 0;
	fclose(f);
	return data;
}

static uint8_t* rom(const char* folder, const char* name, size_t size) {
	char path[1024];
	snprintf(path, sizeof(path), "%s/%s", folder, name);
	size_t got = 0;
	uint8_t* const data = load(path, &got);
	if (!data || got != size) {
		fprintf(stderr, "no %s\n", path);
		free(data);
		return NULL;
	}
	return data;
}

// Our own ROMs come with a list of symbols, an address and a name a line
static void symbols(const char* folder, struct C64Roms* roms) {
	char path[1024], line[128], name[100];
	snprintf(path, sizeof(path), "%s/symbols.txt", folder);
	FILE* const f = fopen(path, "r");
	unsigned at = 0;
	while (f && fgets(line, sizeof(line), f)) {
		if (sscanf(line, "%x %99s", &at, name) == 2) {
			roms->readyWait = !strcmp(name, "ready_wait") ? (uint16_t) at : roms->readyWait;
			roms->readyWaitEnd = !strcmp(name, "ready_wait_end") ? (uint16_t) at : roms->readyWaitEnd;
		}
	}
	if (f) {
		fclose(f);
	}
}

// Whether an address is read from the KERNAL or BASIC, or a copy of them
static bool inSystem(const struct C64* o, unsigned a) {
	const uint8_t* const page = o->reads[a >> 12];
	const struct C64Roms* const r = &o->roms;
	if (page == o->m.ram + (a & 0xF000) && r->kernal && r->basic && (a >= 0xE000 || a >> 13 == 5)) {
		// a program's copy of them in RAM, which may have bytes changed
		const uint8_t* const rom = a >= 0xE000 ? r->kernal : r->basic;
		unsigned const from = a & 0x1FE0;
		unsigned same = 0;
		for (unsigned i = 0; i < 32; i++) {
			same += rom[from + i] == o->m.ram[(a & 0xE000) + from + i];
		}
		return same >= 24;
	}
	return page && ((r->kernal && page >= r->kernal && page < r->kernal + C64_KERNAL_SIZE) || (r->basic && page >= r->basic && page < r->basic + C64_BASIC_SIZE));
}

// One instruction, and whether it was the program's own JSR or JMP to the system, or an RTS to where the system didn't call from: counted by
// where to
static uint32_t entries[0x10000];
static bool returns[0x10000];
static uint32_t leaves[0x10000];
// The same for where it reads the system's ROMs as data: the address that's in the instruction, or in the pointer
static uint32_t looks[0x10000];
static void stepSeen(struct C64* o) {
	enum { JSR = 0x20, JMP = 0x4C, JMP_THROUGH = 0x6C, RTS = 0x60 };
	unsigned const pc = o->m.cpu.pc;
	bool const own = !inSystem(o, pc) && o->reads[pc >> 12];
	uint8_t const op = o->reads[pc >> 12] ? o->reads[pc >> 12][pc & 0xFFF] : 0;
	if (own) {
		enum { LDA_INDIRECT = 0xB1 };
		static const uint8_t reads[] = { 0xAD, 0xBD, 0xB9, 0xAE, 0xBE, 0xAC, 0xBC, 0xCD, 0xDD, 0xD9, 0x2C, 0x4D, 0x5D, 0x59, 0x6D, 0x7D, 0x79, 0x2D, 0x0D };
		uint8_t const low = o->reads[(pc + 1) >> 12 & 15] ? o->reads[(pc + 1) >> 12 & 15][(pc + 1) & 0xFFF] : 0;
		uint8_t const high = o->reads[(pc + 2) >> 12 & 15] ? o->reads[(pc + 2) >> 12 & 15][(pc + 2) & 0xFFF] : 0;
		unsigned at = 0;
		if (op == LDA_INDIRECT) {
			at = o->m.ram[low] | (unsigned) o->m.ram[(low + 1) & 0xFF] << 8;
		} else if (memchr(reads, op, sizeof(reads))) {
			at = low | (unsigned) high << 8;
		}
		looks[at] += at >= 0xA000 && inSystem(o, at);
	}
	if (!own && op == JSR) {
		returns[(pc + 3) & 0xFFFF] = true;
	}
	c64Step(o);
	unsigned const to = o->m.cpu.pc;
	const uint8_t* const top = o->roms.kernal + 0x1FFA;
	bool const interrupt = to == (unsigned) (top[0] | top[1] << 8) || to == (unsigned) (top[4] | top[5] << 8);
	// (and where the system goes in a cartridge that has a BASIC of its own at A000)
	if (!own && (op == JSR || op == JMP || op == JMP_THROUGH) && inSystem(o, pc) && to >> 13 == 5 && !inSystem(o, to)) {
		leaves[to]++;
	}
	// (or the system's own RTS, to an address that the program put on the stack)
	if (!own && op == RTS && inSystem(o, pc) && inSystem(o, to) && !returns[to] && !interrupt) {
		entries[to]++;
	}
	if (own && (op == JSR || op == JMP || op == JMP_THROUGH || (op == RTS && !returns[to])) && inSystem(o, to) && !interrupt) {
		entries[to]++;
	}
}

// One instruction, and what it or the drive did to the serial bus
static void stepBus(struct C64* o) {
	static unsigned last = 0x100;
	static uint64_t at;
	c64Step(o);
	unsigned const out = o->m.cia[1].pra & o->m.cia[1].ddra;
	unsigned const own = (out >> 3 & 1 ? SERIAL_ATN : 0) | (out >> 4 & 1 ? SERIAL_CLOCK : 0) | (out >> 5 & 1 ? SERIAL_DATA : 0);
	unsigned const now = own | (unsigned) drivePulls(&o->drive) << 4;
	if (now != last) {
		printf("bus %llu +%llu computer %c%c%c drive %c%c\n", (unsigned long long) o->m.clock, (unsigned long long) (o->m.clock - at), now & SERIAL_ATN ? 'A' : '-',
			now & SERIAL_CLOCK ? 'C' : '-', now & SERIAL_DATA ? 'D' : '-', now >> 4 & SERIAL_CLOCK ? 'C' : '-', now >> 4 & SERIAL_DATA ? 'D' : '-');
		last = now, at = o->m.clock;
	}
}

static uint64_t hash(uint64_t h, const void* data, size_t size) {
	const uint8_t* const p = data;
	for (size_t i = 0; i < size; i++) {
		h = (h ^ p[i]) * UINT64_C(0x100000001B3);
	}
	return h;
}

static void picture(const struct C64* o, const char* name, unsigned frame) {
	char path[1024];
	snprintf(path, sizeof(path), "%s-%06u.ppm", name, frame);
	FILE* const f = fopen(path, "wb");
	if (!f) {
		return;
	}
	uint32_t palette[16];
	paletteVic2(palette);
	fprintf(f, "P6\n%d %u\n255\n", VIC2_DOTS, c64Rows(o));
	for (unsigned y = 0; y < c64Rows(o); y++) {
		for (unsigned x = 0; x < VIC2_DOTS; x++) {
			uint32_t const c = palette[o->picture[y][x] & 15];
			fputc((int) (c >> 16), f), fputc((int) (c >> 8 & 255), f), fputc((int) (c & 255), f);
		}
	}
	fclose(f);
}

// The text on the screen, as a file: what a test program has to say
static int screenAt = -1;  // (-u ADDRESS: this memory in the screen's place)
static void screen(const struct C64* o, const char* name) {
	char path[512];
	snprintf(path, sizeof(path), "%s.txt", name ? name : "screen");
	FILE* const f = fopen(path, "w");
	if (!f) {
		return;
	}
	unsigned const at = screenAt >= 0 ? (unsigned) screenAt & 0xFC00u : (~o->m.cia[1].pra & 3u) << 14 | (o->m.vic.reg[0x18] & 0xF0u) << 6;
	for (unsigned n = 0; n < 1000; n++) {
		unsigned const c = o->m.ram[at + n], plain = c & 0x7F;
		fputc(plain < 0x20 ? (int) (plain | 0x40) : plain < 0x40 ? (int) plain : plain < 0x60 ? (int) (plain - 0x40 + 'a' - 1) : '#', f);
		if (n % 40 == 39) {
			fputc('\n', f);
		}
	}
	fclose(f);
}

// The instruction that's next; false for one of the system's own ROMs', which aren't looked into (docs/ROMS.md)
static bool hidesOurs;
static bool traceLine(const struct C64* o, char* line, size_t size) {
	const struct M6502* const c = &o->m.cpu;
	unsigned const part = c->pc >> 13;
	const uint8_t* const page = o->reads[c->pc >> 12];
	// (our own may be seen: only those say where they wait)
	if ((hidesOurs || !o->roms.readyWait) && page && (part == 7 ? page == o->roms.kernal + (c->pc & 0x1000) : part == 5 && page == o->roms.basic + (c->pc & 0x1000))) {
		return false;
	}
	uint8_t code[3];
	for (unsigned i = 0; i < 3; i++) {
		unsigned const a = (c->pc + i) & 0xFFFF;
		code[i] = o->reads[a >> 12] ? o->reads[a >> 12][a & 0xFFF] : 0;
	}
	snprintf(line, size, "%04X %02X %02X %02X a=%02X x=%02X y=%02X s=%02X p=%02X port=%02X lines=%d line=%u.%u irq=%X cia=%02X/%02X vic=%02X", c->pc, code[0], code[1], code[2],
		c->a, c->x, c->y, c->s, c->p, o->m.portOut, o->m.cart.lines, o->m.vic.raster, o->m.vic.cycle, c->irq, o->m.cia[0].flags, o->m.cia[0].mask, o->m.vic.flags);
	return true;
}

// For leaving loops out of a trace: whether this instruction hasn't run in the last 200
static bool fresh(unsigned pc) {
	static unsigned seen[0x10000], ran;
	bool const is = !seen[pc] || ran - seen[pc] > 200;
	seen[pc] = ++ran;
	return is;
}

// The CPU as it ran the last of the program's own instructions, shown when it gets to an address
static void watched(struct C64* o, unsigned at, unsigned frame) {
	enum { KEPT = 256 };
	static struct { uint16_t pc; uint8_t a, x, y, s, p, code[3]; unsigned frame; } ring[KEPT];
	static unsigned count;
	const struct M6502* const c = &o->m.cpu;
	if (c->pc == at) {
		printf("frame %u at %04X: a=%02X x=%02X y=%02X s=%02X\n", frame, at, c->a, c->x, c->y, c->s);
		for (unsigned i = count > KEPT ? count - KEPT : 0; i < count; i++) {
			unsigned const n = i % KEPT;
			printf(" %u %04X %02X%02X%02X a=%02X x=%02X y=%02X s=%02X p=%02X\n", ring[n].frame, ring[n].pc, ring[n].code[0], ring[n].code[1], ring[n].code[2],
				ring[n].a, ring[n].x, ring[n].y, ring[n].s, ring[n].p);
		}
		count = 0;
	}
	const uint8_t* const page = o->reads[c->pc >> 12];
	if (!page || (page >= o->roms.kernal && page < o->roms.kernal + C64_KERNAL_SIZE) || (page >= o->roms.basic && page < o->roms.basic + C64_BASIC_SIZE) || !fresh(c->pc)) {
		return;
	}
	unsigned const n = count++ % KEPT;
	ring[n].pc = c->pc, ring[n].a = c->a, ring[n].x = c->x, ring[n].y = c->y, ring[n].s = c->s, ring[n].p = c->p, ring[n].frame = frame;
	for (unsigned i = 0; i < 3; i++) {
		unsigned const a = (c->pc + i) & 0xFFFF;
		ring[n].code[i] = o->reads[a >> 12] ? o->reads[a >> 12][a & 0xFFF] : 0;
	}
}

// It does nothing but interrupts: the same instruction is next again after an RTI or a BRK
static bool circles(struct C64* o) {
	const struct M6502* const c = &o->m.cpu;
	const uint8_t* const page = o->reads[c->pc >> 12];
	uint8_t const code = page ? page[c->pc & 0xFFF] : 0xEA;
	static unsigned last[2], times;
	unsigned const now = c->pc | (unsigned) c->y << 16 | (unsigned) c->x << 24;
	static bool returned;
	times = now == last[1] && (returned || code == 0x40 || code == 0) ? times + 1 : 0;
	returned = code == 0x40 || code == 0;
	last[1] = last[0], last[0] = now;
	return times > 50;
}

// The CPU has stopped: goes back to a frame shortly before (was) and shows what it ran up to there
static void showStop(struct C64* o, const struct C64Machine* was, unsigned frame) {
	enum { LINES = 20000 };
	static char lines[LINES][200];
	unsigned count = 0;
	o->m = *was;
	c64Loaded(o);
	while (!o->m.cpu.jammed && !circles(o)) {
		if (fresh(o->m.cpu.pc)) {
			count += traceLine(o, lines[count % LINES], sizeof(lines[0]));
		}
		c64Step(o);
	}
	printf("stopped in frame %u\n", frame);
	for (unsigned i = count > LINES ? count - LINES : 0; i < count; i++) {
		puts(lines[i % LINES]);
	}
}

int main(int argc, char** argv) {
	const char *compare = NULL, *file = NULL, *name = "shot", *type = NULL, *wave = NULL, *memory = NULL, *with = NULL, *disk = NULL;
	unsigned frames = 600, every = 0, padCount = 0;
	unsigned potAt = 0, pot = 0xFFFF;  // both ports' paddle lines from a frame on
	unsigned quiet = 0, still = 0;  // stops once the tape has, for this many frames
	unsigned freezeAt = 0, keyAt = 0, key = 0;
	unsigned traceAt = 0, traceCount = 0;
	int watch = -1, change = -1;
	bool enters = false, bus = false, whole = false;
	unsigned turnAt = 0, pokeCount = 0;
	struct { unsigned frame, at, byte; } pokes[16];
	char turned[1024] = "";
	bool ends = false, stops = false, folds = false, notched = true;
	int video = C64_PAL, sidModel = SID_6581;
	bool laterCias = false;  // -L 1: a later C64's
	bool ntsc = false, hashes = false, replay = false, bench = false;
	struct { unsigned frame, bits; } pads[64];
	if (argc < 2) {
		fprintf(stderr, "cmdrrun ROMS-FOLDER [FILE] [-f N] [-n] [-s N] [-o NAME] [-w FILE] [-t TEXT] [-p N:BITS] [-h] [-r] [-b]\n");
		return 2;
	}
	for (int i = 2; i < argc; i++) {
		if (argv[i][0] != '-') {
			file = argv[i];
			continue;
		}
		char const c = argv[i][1];
		if (strchr("nhrbejlqESLH", c)) {
			enters |= c == 'E', bus |= c == 'S', whole |= c == 'L', hidesOurs |= c == 'H';
			stops |= c == 'j', notched &= c != 'q', folds |= c == 'l';
			ends |= c == 'e', ntsc |= c == 'n', hashes |= c == 'h', replay |= c == 'r', bench |= c == 'b';
			continue;
		}
		const char* const v = ++i < argc ? argv[i] : "";
		switch (c) {
		case 'f': frames = (unsigned) atoi(v); break;
		case 's': every = (unsigned) atoi(v); break;
		case 'o': name = v; break;
		case 'c': compare = v; break;
		case 'k': sscanf(v, "%u:%u", &keyAt, &key); break;
		case 'z': freezeAt = (unsigned) atoi(v); break;
		case 'g': with = v; break;
		case 'i': disk = v; break;
		case 'W': change = (int) (strtoul(v, NULL, 16) & 0xFFFF); break;
		case 'T': sscanf(v, "%u:%1023[^\n]", &turnAt, turned); break;
		case 'P':
			if (pokeCount < 16 && sscanf(v, "%u:%x:%x", &pokes[pokeCount].frame, &pokes[pokeCount].at, &pokes[pokeCount].byte) == 3) {
				pokeCount++;
			}
			break;
		case 'Q': quiet = (unsigned) atoi(v); break;
		case 'a': sscanf(v, "%u:%x", &potAt, &pot); break;
		case 'u': screenAt = (int) strtoul(v, NULL, 16); break;
		case 'v': video = atoi(v) & 3; break;
		case 'm': sidModel = atoi(v) == 8580 ? SID_8580 : SID_6581; break;
		case 'L': laterCias = atoi(v) != 0; break;
		case 'w': wave = v; break;
		case 'x': watch = (int) strtoul(v, NULL, 16); break;
		case 'y': memory = v; break;
		case 'd': sscanf(v, "%u:%u", &traceAt, &traceCount); break;
		case 't': type = v; break;
		case 'p':
			if (padCount < 64 && sscanf(v, "%u:%x", &pads[padCount].frame, &pads[padCount].bits) == 2) {
				padCount++;
			}
			break;
		default: fprintf(stderr, "no option -%c\n", c); return 2;
		}
	}
	struct C64* const o = malloc(sizeof(*o));
	struct C64Machine* const kept = malloc(sizeof(*kept));
	static struct DriveState keptDrive;
	c64Init(o);
	o->roms.basic = rom(argv[1], "basic-901226-01.bin", C64_BASIC_SIZE);
	o->roms.kernal = rom(argv[1], "kernal-901227-03.bin", C64_KERNAL_SIZE);
	symbols(argv[1], &o->roms);
	o->roms.chars = rom(argv[1], "chargen-901225-01.bin", C64_CHARS_SIZE);
	c64SetVideo(o, ntsc ? C64_NTSC : (enum C64Video) video);
	size_t size = 0;
	uint8_t* const data = file ? load(file, &size) : NULL;
	struct ArqTape* tape = NULL;
	if (file) {
		const char* const dot = strrchr(file, '.');
		const char* wrong = "";
		if (!data) {
			fprintf(stderr, "can't read %s\n", file);
			return 1;
		}
		if (dot && !strcasecmp(dot, ".prg")) {
			o->program = data, o->programSize = size;
		} else if (dot && !strcasecmp(dot, ".t64")) {
			o->program = t64Program(data, size, &o->programSize);
		} else if (dot && (!strcasecmp(dot, ".d64") || !strcasecmp(dot, ".g64") || !strcasecmp(dot, ".nib"))) {
			disk = file;
		} else if (dot && !strcasecmp(dot, ".tap")) {
			tape = arqTapeOpen(data, size);
			if (!tape) {
				fprintf(stderr, "not a tape\n");
				return 1;
			}
		} else if (!cartOpen(&o->cart, data, size, &wrong)) {
			fprintf(stderr, "%s\n", wrong);
			return 1;
		}
	}
	if (with) {
		o->program = load(with, &o->programSize);
	}
	if (disk) {
		size_t length = 0;
		uint8_t* const image = load(disk, &length);
		o->drive.locked = !notched;
		o->drive.disk = image ? arqDiskOpenCommodore(image, length) : NULL;
		o->drive.rom = rom(argv[1], "dos1541-325302-01+901229-05.bin", DRIVE_ROM_SIZE);
		free(image);
		if (!o->drive.disk || !o->drive.rom) {
			fprintf(stderr, "no disk\n");
			return 1;
		}
	}
	if (o->cart.type == CART_GAME_SYSTEM) {
		uint8_t* const own = rom(argv[1], "kernal-390852-01.bin", C64_KERNAL_SIZE);
		o->roms.kernal = own ? own : o->roms.kernal;
		o->roms.readyWaitEnd = own ? 0 : o->roms.readyWaitEnd;
	}
	if (!c64Runs(o)) {
		return 1;
	}
	o->tape = tape;
	sidSetModel(&o->m.sid, (enum SidModel) sidModel);
	o->laterCias = laterCias;
	c64Power(o);
	o->m.started = type && disk ? 2 : 0;  // (what's typed is what starts, then)
	FILE* const sound = wave ? fopen(wave, "wb") : NULL;
	uint64_t h = UINT64_C(0xCBF29CE484222325), samples = 0;
	clock_t const start = clock();
	for (unsigned n = 1; n <= frames; n++) {
		if (type && *type && c64Ready(o)) {
			char text[2] = { (char) toupper((unsigned char) *type++) };
			text[0] = text[0] == '/' ? '\r' : text[0];
			c64Type(o, text);
		}
		uint8_t first = 0, second = 0;
		for (unsigned i = 0; i < padCount; i++) {
			if (n >= pads[i].frame) {
				first = pads[i].bits & 31, second = pads[i].bits >> 8 & 31;
			}
		}
		c64Pads(o, first, second);
		for (unsigned i = 0; i < 2; i++) {
			c64Pots(o, i, potAt && n >= potAt ? (uint8_t) (pot >> 8) : 0xFF, potAt && n >= potAt ? (uint8_t) pot : 0xFF);
		}
		for (unsigned i = 0; i < pokeCount; i++) {
			if (n == pokes[i].frame) {
				o->m.ram[pokes[i].at & 0xFFFF] = (uint8_t) pokes[i].byte;
			}
		}
		if (turnAt && n == turnAt) {
			size_t length = 0;
			uint8_t* const side = load(turned, &length);
			tape = side ? arqTapeOpen(side, length) : NULL;
			if (!tape) {
				fprintf(stderr, "can't use %s\n", turned);
				return 1;
			}
			c64Tape(o, tape);
		}
		if (keyAt && n >= keyAt && n <= keyAt + 10) {
			c64Key(o, (enum C64Key) key, n < keyAt + 10);
		}
		c64Key(o, C64_KEY_FREEZE, freezeAt && n >= freezeAt && n < freezeAt + 5);
		for (; n >= traceAt && traceCount; traceCount--) {
			char line[200];
			if ((!folds || fresh(o->m.cpu.pc)) && traceLine(o, line, sizeof(line))) {
				puts(line);
			}
			c64Step(o);
		}
		if (replay) {
			// Every frame is run twice from the same state, the first time for nothing
			*kept = o->m, keptDrive = o->drive.s;
			// (What has been written to the disk is part of a state)
			size_t const wrote = o->drive.disk ? arqDiskChangesSize(o->drive.disk) : 0;
			uint8_t* const changes = malloc(wrote + 1);
			bool const has = wrote && changes && arqDiskChangesSave(o->drive.disk, changes, wrote);
			c64Frame(o);
			memset(&o->m, 0xA5, sizeof(o->m));
			if (has && !arqDiskChangesLoad(o->drive.disk, changes, wrote)) {
				puts("the disk's changes don't load");
			}
			free(changes);
			o->m = *kept, o->drive.s = keptDrive;
			c64Loaded(o);
		}
		if (stops && n % 25 == 1) {
			*kept = o->m;
		}
		while (whole && !o->m.vic.frame) {
			static unsigned last = 0x10000;
			char line[200];
			if (o->m.cpu.pc != last && traceLine(o, line, sizeof(line))) {
				puts(line);
				last = o->m.cpu.pc;
			}
			c64Step(o);
		}
		while (bus && !o->m.vic.frame) {
			stepBus(o);
		}
		while (enters && !o->m.vic.frame) {
			stepSeen(o);
		}
		while (change >= 0 && !o->m.vic.frame) {
			uint8_t const was = o->m.ram[change];
			unsigned const pc = o->m.cpu.pc;
			c64Step(o);
			if (o->m.ram[change] != was) {
				printf("frame %u: %04X %02X to %02X by %04X\n", n, (unsigned) change, was, o->m.ram[change], pc);
			}
		}
		while (watch >= 0 && !o->m.vic.frame) {
			watched(o, (unsigned) watch, n);
			c64Step(o);
		}
		c64Frame(o);
		bool round = false;
		if (stops) {
			static struct C64Machine now;
			now = o->m;
			size_t const samples = o->samples;
			for (int i = 0; i < 120 && !round; i++) {
				round = circles(o);
				c64Step(o);
			}
			o->m = now;
			c64Loaded(o);
			o->samples = samples;
		}
		if (stops && (round || o->m.cpu.jammed)) {
			showStop(o, kept, n);
			return 1;
		}
		samples += o->samples;
		if (ends && o->told >= 0) {
			if (o->told) {
				screen(o, name);
			}
			printf("%s %02X after %u frames\n", o->told ? "FAIL" : "PASS", (unsigned) o->told, n);
			return o->told ? 1 : 0;
		}
		if (sound) {
			fwrite(o->sound, 2, o->samples, sound);
		}
		if (quiet) {
			still = c64TapeRuns(o) && !o->m.tapeOver ? 0 : still + 1;
			if (still >= quiet && n > 600) {
				frames = n;
			}
			o->draw = still + 60 > quiet;
		}
		if (hashes) {
			h = hash(h, o->picture, sizeof(o->picture));
			h = hash(h, o->sound, o->samples * 2);
		}
		if (!bench && (every ? !(n % every) : n == frames)) {
			picture(o, name, n);
		}
	}
	if (bench && hashes) {
		printf("looks %u %u port %u ", o->m.looks[0], o->m.looks[1], c64StickPort(o) + 1);
	}
	if (ends) {
		printf("NONE, pc %04X%s\n", o->m.cpu.pc, o->m.cpu.jammed ? " (stopped)" : "");
		return 1;
	}
	if (compare) {
		uint8_t* const want = load(compare, &size);
		// (Theirs starts at line 16, or 28 on NTSC, 32 dots before the display)
		unsigned const rows = (unsigned) (size / 384), skip = vic2FirstLine((enum Vic2Model) o->m.vic.model) - (rows == 272 ? 16 : 28);
		unsigned wrong = 0, first = 0;
		for (unsigned y = 0; want && y + skip < rows && y < c64Rows(o); y++) {
			for (unsigned x = 0; x < 384; x++) {
				if (o->picture[y][x + VIC2_LEFT - 32] != want[(y + skip) * 384 + x] && !wrong++) {
					first = y << 16 | x;
				}
			}
		}
		printf("%s, %u dots differ, the first at row %u, dot %u\n", want && !wrong ? "PASS" : "FAIL", wrong, first >> 16, first & 0xFFFF);
		if (wrong) {
			picture(o, name, frames);
		}
		return wrong != 0;
	}
	FILE* const all = memory ? fopen(memory, "wb") : NULL;
	if (all) {
		fwrite(o->m.ram, 1, sizeof(o->m.ram), all);
		fclose(all);
	}
	double const took = (double) (clock() - start) / CLOCKS_PER_SEC;
	for (unsigned a = 0; enters && a < 0x10000; a++) {
		if (looks[a]) {
			printf("reads %04X %u\n", a, looks[a]);
		}
		if (leaves[a]) {
			printf("leaves for %04X %u\n", a, leaves[a]);
		}
		if (entries[a]) {
			printf("enters %04X %u\n", a, entries[a]);
		}
	}
	printf("%u frames, %llu samples, pc %04X%s, %.1f times full speed", frames, (unsigned long long) samples, o->m.cpu.pc,
		o->m.cpu.jammed ? " (stopped)" : "", frames / c64FrameHz(o) / (took > 0 ? took : 1e-6));
	if (tape) {
		printf("%s", c64Ready(o) ? ", BASIC waits" : "");
		printf(", tape block %u of %u, byte %u%s", o->m.tape.block, tape->count, o->m.tape.byte, o->m.tapeOver ? " (over)" : "");
	}
	if (hashes) {
		printf(", %016llx", (unsigned long long) h);
	}
	printf("\n");
	if (sound) {
		fclose(sound);
	}
	return 0;
}
