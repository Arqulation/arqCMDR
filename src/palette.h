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

#endif
