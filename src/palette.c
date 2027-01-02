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

// The VIC's are six hues and their opposites at two strengths, black and white: each a brightness, an angle and a strength, set by eye after the
// names the Programmer's Reference Guide gives them
void paletteVic(uint32_t out[16]) {
	static const struct { double y; int angle; double strength; } colors[16] = {
		{ 0, 0, 0 }, { 1, 0, 0 }, { 0.33, 110, 0.21 }, { 0.70, 290, 0.17 }, { 0.40, 50, 0.24 }, { 0.58, 230, 0.24 }, { 0.28, 352, 0.25 }, { 0.80, 172, 0.24 },
		{ 0.50, 140, 0.20 }, { 0.76, 140, 0.13 }, { 0.70, 110, 0.11 }, { 0.86, 290, 0.10 }, { 0.73, 50, 0.13 }, { 0.82, 230, 0.14 }, { 0.68, 352, 0.14 },
		{ 0.91, 172, 0.15 },
	};
	for (int i = 0; i < 16; i++) {
		double const y = colors[i].y, angle = colors[i].angle * 3.14159265358979 / 180, u = colors[i].strength * cos(angle), v = colors[i].strength * sin(angle) * 1.4;
		double const rgb[3] = { y + 1.140 * v, y - 0.395 * u - 0.581 * v, y + 2.032 * u };
		out[i] = 0;
		for (int n = 0; n < 3; n++) {
			out[i] = out[i] << 8 | (uint32_t) lrint(255.0 * (rgb[n] < 0 ? 0 : rgb[n] > 1 ? 1 : rgb[n]));
		}
	}
}

void paletteVdc(uint32_t out[16]) {
	for (uint32_t i = 0; i < 16; i++) {
		// (Dark yellow is brown, as Commodore's monitors for it have it)
		uint32_t const light = i & 1 ? 0x55 : 0, green = i == 12 ? 0x55 : i & 4 ? 0xAA : 0;
		out[i] = ((i & 8 ? 0xAA : 0) + light) << 16 | (green + light) << 8 | ((i & 2 ? 0xAA : 0) + light);
	}
}

// The TED's are 15 hues, each at eight levels of brightness, and black, which has one. The data sheet names them; their angles are set by eye after
// those names
void paletteTed(uint32_t out[128]) {
	static const double level[8] = { 0.17, 0.21, 0.26, 0.31, 0.43, 0.56, 0.71, 1.0 };
	// Black, white, red, cyan, purple, green, blue, yellow, orange, brown, yellow-green, pink, blue-green, light blue, dark blue, light green
	static const int16_t angles[16] = { -1, -1, 110, 290, 55, 235, 350, 172, 130, 148, 200, 80, 262, 325, 10, 218 };
	for (unsigned i = 0; i < 128; i++) {
		int const hue = angles[i & 15];
		double const y = i & 15 ? level[i >> 4] : 0, angle = hue * 3.14159265358979 / 180, strength = hue < 0 ? 0 : 0.15;
		double const u = strength * cos(angle), v = strength * sin(angle) * 1.4;
		double const rgb[3] = { y + 1.140 * v, y - 0.395 * u - 0.581 * v, y + 2.032 * u };
		out[i] = 0;
		for (int n = 0; n < 3; n++) {
			out[i] = out[i] << 8 | (uint32_t) lrint(255.0 * (rgb[n] < 0 ? 0 : rgb[n] > 1 ? 1 : rgb[n]));
		}
	}
}
