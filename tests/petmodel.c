/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// petmodel FILE...: the PET each tape or program is for, as the core picks it
#include "model.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char** argv) {
	static const char* const names[] = { [PET_2001] = "2001", [PET_3032] = "3032", [PET_4032] = "4032", [PET_8032] = "8032" };
	for (int i = 1; i < argc; i++) {
		FILE* const f = fopen(argv[i], "rb");
		if (!f) {
			continue;
		}
		fseek(f, 0, SEEK_END);
		size_t size = (size_t) ftell(f);
		rewind(f);
		uint8_t* const data = malloc(size + 1);
		size = data ? fread(data, 1, size, f) : 0;
		fclose(f);
		char const* const dot = strrchr(argv[i], '.');
		struct ArqTape* const tape = size && dot && strcmp(dot, ".prg") ? arqTapeOpen(data, size) : NULL;
		bool const good = tape && arqTapeToPulses(tape);
		printf("%s %s\n", good ? names[petModelOfTape(tape)] : tape ? "nothing" : names[petModelOf(data, size)], argv[i]);
		arqTapeClose(tape);
		free(data);
	}
	return 0;
}
