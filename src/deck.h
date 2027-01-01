/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQCMDR_DECK_H
#define ARQCMDR_DECK_H

#include "tape.h"

#include <stdbool.h>
#include <stdint.h>

// Commodore's cassette deck, as the computer sees it: a motor it switches, a line that says a key is down, and the level read.
// Times are in the computer's cycles.

struct DeckState {
	uint64_t due;       // the next change of the level (UINT64_MAX: none is coming)
	uint64_t stops;     // when the motor, switched off, comes to a stop (UINT64_MAX: it isn't about to)
	struct ArqTapeAt at;
	uint32_t left;      // what's left of the pulse while it stands still
	uint32_t part;      // what's left over of a cycle where the tape was timed with another computer's clock
	uint8_t play, motor, level, moves, over;
};

struct Deck {
	const struct ArqTape* tape;  // the caller's, NULL for none
	uint32_t hz;                 // the computer's cycles a second
};

void deckPower(struct DeckState* s);
// Another tape, or none, from its start
void deckTape(struct Deck* d, struct DeckState* s, uint64_t clock, const struct ArqTape* tape);
void deckMotor(const struct Deck* d, struct DeckState* s, uint64_t clock, bool on);
void deckPlay(const struct Deck* d, struct DeckState* s, uint64_t clock, bool down);
static inline uint64_t deckDue(const struct DeckState* s) { return s->stops < s->due ? s->stops : s->due; }
// Call when deckDue has come: true if the level changed (s->level)
bool deckRun(const struct Deck* d, struct DeckState* s, uint64_t clock);
void deckLoaded(const struct Deck* d, struct DeckState* s, uint64_t clock);

#endif
