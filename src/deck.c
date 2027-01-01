/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "deck.h"

#include <string.h>

// How long the motor goes on turning once it's switched off, in cycles. A game whose music plays as it loads can have it off for a thousandth
// of a second each frame, and a tape that stood still for that would have its waves too long
enum { COASTS = 20000 };

static bool turns(const struct Deck* d, const struct DeckState* s) { return d->tape && s->play && s->motor; }

// The next change of level is planned, or put off while the tape stands still
static void plan(const struct Deck* d, struct DeckState* s, uint64_t clock) {
	bool moves = turns(d, s);
	if (!moves && s->moves && s->play && d->tape) {
		s->stops = s->stops == UINT64_MAX ? clock + COASTS : s->stops;
		moves = clock < s->stops;
	}
	if (moves == turns(d, s)) {
		s->stops = UINT64_MAX;
	}
	if (moves && !s->moves) {
		s->due = clock + s->left + 1;
	} else if (!moves && s->moves) {
		s->left = s->due > clock ? (uint32_t) (s->due - clock) : 0;
	}
	if (!moves) {
		s->due = UINT64_MAX;
	}
	s->moves = moves;
}

void deckPower(struct DeckState* s) {
	memset(s, 0, sizeof(*s));
	arqTapeSeek(&s->at, 0);
	s->level = 1;
	s->due = s->stops = UINT64_MAX;
}

void deckTape(struct Deck* d, struct DeckState* s, uint64_t clock, const struct ArqTape* tape) {
	d->tape = NULL;
	plan(d, s, clock);
	d->tape = tape;
	arqTapeSeek(&s->at, 0);
	s->level = 1;
	s->left = s->part = 0;
	s->over = 0;
	plan(d, s, clock);
}

void deckMotor(const struct Deck* d, struct DeckState* s, uint64_t clock, bool on) {
	s->motor = on;
	plan(d, s, clock);
}

void deckPlay(const struct Deck* d, struct DeckState* s, uint64_t clock, bool down) {
	s->play = down;
	plan(d, s, clock);
}

bool deckRun(const struct Deck* d, struct DeckState* s, uint64_t clock) {
	enum { BLANK_SECONDS = 10 };
	if (clock >= s->stops) {
		plan(d, s, clock);
	}
	if (clock < s->due) {
		return false;
	}
	if (s->over) {
		s->play = 0;
		plan(d, s, clock);
		return false;
	}
	uint32_t clocks = 0;
	uint8_t level = 0;
	if (arqTapeNext(d->tape, &s->at, false, &clocks, &level) != ARQ_TAPE_PULSE) {
		// What's left of the tape is blank, and at its end the deck lets its keys up
		s->over = 1;
		s->due += (uint64_t) BLANK_SECONDS * d->hz;
		return false;
	}
	bool const changes = level != s->level;
	s->level = level;
	if (d->tape->hz != d->hz) {
		uint64_t const all = (uint64_t) clocks * d->hz + s->part;
		clocks = (uint32_t) (all / d->tape->hz);
		s->part = (uint32_t) (all % d->tape->hz);
	}
	s->due += clocks ? clocks : 1;
	return changes;
}

void deckLoaded(const struct Deck* d, struct DeckState* s, uint64_t clock) {
	s->play = s->play != 0, s->motor = s->motor != 0, s->level = s->level != 0, s->over = s->over != 0;
	if (d->tape) {
		arqTapeLoaded(d->tape, &s->at);
		s->part %= d->tape->hz;
	}
	if (!d->tape || !s->play || s->motor || s->stops > clock + COASTS) {
		s->stops = UINT64_MAX;
	}
	s->moves = s->stops != UINT64_MAX || turns(d, s);
	if (!s->moves) {
		s->due = UINT64_MAX;
	} else if (s->due + 1000 < clock) {
		s->due = clock;
	}
}
