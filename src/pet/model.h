/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQCMDR_PET_MODEL_H
#define ARQCMDR_PET_MODEL_H

#include "pet.h"
#include "tape.h"

#include <stddef.h>
#include <stdint.h>

// The model a program is for, as its .prg has it: what it's made of tells BASIC 4's and the 80 columns' from the rest, which are the 3032's.
enum PetModel petModelOf(const uint8_t* program, size_t size);
// The same for a tape, from the programs on it
enum PetModel petModelOfTape(const struct ArqTape* tape);

#endif
