/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "palette.h"

#include <math.h>

// The VIC-II makes each color from one of nine levels of brightness and one of 16 phases of the color signal, as Philip
// Timmermann measured them ("Calculating the color palette of the VIC II", 2001 and 2017)
void paletteVic2(uint32_t out[16]) {
	static const uint8_t level[16] = { 0, 32, 10, 20, 12, 16, 8, 24, 12, 8, 16, 10, 15, 24, 15, 20 };
	static const int8_t phase[16] = { -1, -1, 4, 12, 2, 10, 15, 7, 5, 6, 4, -1, -1, 10, 15, -1 };
	for (int i = 0; i < 16; i++) {
		double const y = level[i] / 32.0, angle = (phase[i] + 0.5) * 3.14159265358979 / 8.0;
		double const u = phase[i] < 0 ? 0 : cos(angle) * 0.133, v = phase[i] < 0 ? 0 : sin(angle) * 0.188;
		double const rgb[3] = { y + 1.140 * v, y - 0.395 * u - 0.581 * v, y + 2.032 * u };
		out[i] = 0;
		for (int n = 0; n < 3; n++) {
			// From a PAL set's gamma of 2.8 to a PC monitor's 2.2
			double const c = rgb[n] < 0 ? 0 : rgb[n] > 1 ? 1 : rgb[n];
			out[i] = out[i] << 8 | (uint32_t) lrint(255.0 * pow(c, 2.8 / 2.2));
		}
	}
}
