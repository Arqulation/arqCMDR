/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef T64_H
#define T64_H

#include <stddef.h>
#include <stdint.h>

// A .t64 archive: programs that were on a tape, without the tape. Its first one, as a .prg's bytes (its address, then what goes
// there), which the caller frees; NULL if there is none.
uint8_t* t64Program(const uint8_t* data, size_t size, size_t* programSize);

#endif
