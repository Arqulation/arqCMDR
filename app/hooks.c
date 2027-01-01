/* Copyright (c) 2026 Magnominus
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What arqCMDR adds to the shared app (app-hooks.h has what each hook is for).

#include "app-hooks.h"
#include "machine.h"
#include "rc_consoles.h"

static uint32_t cheevosConsole(const uint8_t* data, size_t size) {
	(void) data;
	(void) size;
	return coreMachine() == &machineVic20 ? RC_CONSOLE_VIC20 : RC_CONSOLE_COMMODORE_64;
}

const struct AppHooks appHooks = {
	.cheevosConsole = cheevosConsole,
};
