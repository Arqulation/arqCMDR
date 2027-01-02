/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQCMDR_PALETTE_H
#define ARQCMDR_PALETTE_H

#include <stdint.h>

// The VIC-II's 16 colors as 0xRRGGBB
void paletteVic2(uint32_t out[16]);
// The VIC's
void paletteVic(uint32_t out[16]);

// The C128's 80-column chip's, by red 8, green 4, blue 2 and bright 1
void paletteVdc(uint32_t out[16]);
// The TED's, by color in bits 0 to 3 and brightness in 4 to 6
void paletteTed(uint32_t out[128]);

#endif
