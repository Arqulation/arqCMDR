/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "c64.h"
#include "start.h"
#include "cbm.h"
#include "crc32.h"
#include "disks.h"
#include "files.h"
#include "keys.h"
#include "libretro.h"
#include "machine.h"
#include "options.h"
#include "osk.h"
#include "stickdpad.h"
#include "tapes.h"
#include "ted.h"
#include "vic20.h"

#include <file/archive_file.h>
#include <file/file_path.h>
#include <lists/string_list.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static retro_environment_t environ_cb;
static retro_video_refresh_t video_cb;
static retro_audio_sample_batch_t audio_batch_cb;
static retro_input_poll_t input_poll_cb;
static retro_input_state_t input_state_cb;
static retro_log_printf_t logger;

// The computers, and the one that's on
static const struct Machine* const machines[] = { &machineC64, &machineVic20, &machineC128, &machinePlus4, &machineC16, &machinePet };
enum { MACHINES = sizeof(machines) / sizeof(*machines) };
static const struct Machine* machine = &machineC64;
const struct Machine* coreMachine(void) { return machine; }
static bool loaded;
static char gamePath[4096];
static uint8_t* parts[MACHINE_PARTS_MOST];  // a cartridge's or program's files
static uint8_t* roms[MACHINE_ROMS_MOST];    // as the machine's list has them
static bool onDisk;
static uint16_t colors[256];
enum { DOTS_MOST = 800, ROWS_MOST = 400 };  // (the C128's 80 columns)
static uint16_t video[DOTS_MOST * ROWS_MOST];
static bool fastTape;
// The part of the picture that's shown
static unsigned showX, showY, showWidth, showHeight;

// --- The options

// A button can also push the stick up, which many games jump with
enum { PUSH_UP = C64_KEYS_ALL };

// The machine's keys as the options name them
static const struct KeysName keyNames[] = {
	{ "Space", C64_KEY_SPACE }, { "Return", C64_KEY_RETURN }, { "Joystick Up", PUSH_UP }, { "Run/Stop", C64_KEY_STOP }, { "F1", C64_KEY_F1 },
	{ "F3", C64_KEY_F3 }, { "F5", C64_KEY_F5 }, { "F7", C64_KEY_F7 }, { "Commodore", C64_KEY_COMMODORE }, { "Control", C64_KEY_CONTROL },
	{ "Shift", C64_KEY_LEFT_SHIFT }, { "Right Shift", C64_KEY_RIGHT_SHIFT }, { "Restore", C64_KEY_RESTORE },
	{ "Freeze Button", C64_KEY_FREEZE }, { "Left Arrow", C64_KEY_LEFT_ARROW },
	{ "Up Arrow", C64_KEY_UP_ARROW }, { "Home", C64_KEY_HOME }, { "Delete", C64_KEY_DELETE }, { "Cursor Down", C64_KEY_DOWN },
	{ "Cursor Right", C64_KEY_RIGHT }, { "0", C64_KEY_0 }, { "1", C64_KEY_1 }, { "2", C64_KEY_2 }, { "3", C64_KEY_3 }, { "4", C64_KEY_4 },
	{ "5", C64_KEY_5 }, { "6", C64_KEY_6 }, { "7", C64_KEY_7 }, { "8", C64_KEY_8 }, { "9", C64_KEY_9 }, { "A", C64_KEY_A }, { "B", C64_KEY_B },
	{ "C", C64_KEY_C }, { "D", C64_KEY_D }, { "E", C64_KEY_E }, { "F", C64_KEY_F }, { "G", C64_KEY_G }, { "H", C64_KEY_H }, { "I", C64_KEY_I },
	{ "J", C64_KEY_J }, { "K", C64_KEY_K }, { "L", C64_KEY_L }, { "M", C64_KEY_M }, { "N", C64_KEY_N }, { "O", C64_KEY_O }, { "P", C64_KEY_P },
	{ "Q", C64_KEY_Q }, { "R", C64_KEY_R }, { "S", C64_KEY_S }, { "T", C64_KEY_T }, { "U", C64_KEY_U }, { "V", C64_KEY_V }, { "W", C64_KEY_W },
	{ "X", C64_KEY_X }, { "Y", C64_KEY_Y }, { "Z", C64_KEY_Z }, { "Plus", C64_KEY_PLUS }, { "Minus", C64_KEY_MINUS }, { NULL, -1 },
};
#define KEY_OPTION(key, button, first) { "arq_cmdr_key_" key, button " Button's Key", button " Button", \
	"The key this button of controller 1 presses.", NULL, "input_keys", { { NULL, NULL } }, first }
#define SWITCH_VALUES { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }

static struct retro_core_option_v2_definition optionDefinitions[] = {
	{ "arq_cmdr_machine", "Computer", NULL,
		"Auto: the one the game is for, by its file or the name of its folder. Applies to the next game that's loaded.",
		NULL, "system", { { "auto", "Auto" }, { "c64", "C64" }, { "vic20", "VIC-20" }, { "c128", "C128" }, { "plus4", "Plus/4" }, { "c16", "C16 with 16 KB" }, { "pet", "PET" }, { NULL, NULL } }, "auto" },
	{ "arq_cmdr_pet_model", "PET Model", NULL,
		"Auto: the 8032, which has 80 columns, for a program made for it, the 4032 for one that uses BASIC 4's words, and the 3032 for the others. "
		"Applies to the next game that's loaded.",
		NULL, "system", { { "auto", "Auto" }, { "2001", "PET 2001 (BASIC 1)" }, { "3032", "CBM 3032 (BASIC 2)" }, { "4032", "CBM 4032 (BASIC 4)" },
			{ "8032", "CBM 8032 (80 Columns)" }, { NULL, NULL } }, "auto" },
	{ "arq_cmdr_vic20_memory", "VIC-20 Memory", NULL,
		"RAM beyond the VIC-20's own 5 KB. Auto: what a program needs, by where it loads, and none for a cartridge, a tape or a disk. "
		"Applies to the next game that's loaded.",
		NULL, "system", { { "auto", "Auto" }, { "none", "None" }, { "3k", "3 KB" }, { "8k", "8 KB" }, { "16k", "16 KB" }, { "24k", "24 KB" }, { "35k", "35 KB" },
			{ NULL, NULL } }, "auto" },
	{ "arq_cmdr_c128_screen", "C128 Screen", NULL,
		"The screen a C128 starts with. Auto: 80 columns for a game whose name says it's for that, as in [80 column], else 40. "
		"The picture shows the one its text goes to, also when a program changes that. Applies on Restart.",
		NULL, "system", { { "auto", "Auto" }, { "40", "40 Columns" }, { "80", "80 Columns" }, { NULL, NULL } }, "auto" },
	{ "arq_cmdr_region", "Region", NULL,
		"Auto: what the disk's loader needs, where it's a known one that works on one of them only. Else NTSC for a game whose "
		"name says it was sold in the USA or Japan and not Europe, or that it's for the Max Machine, or whose tape says so, "
		"and PAL for the others. "
		"PAL: 50 frames a second. NTSC: 60 a second. Applies on Restart.",
		NULL, "system", { { "auto", "Auto" }, { "pal", "PAL (50 Hz)" }, { "ntsc", "NTSC (60 Hz)" }, { "ntsc_old", "Early C64 NTSC (60 Hz)" }, { NULL, NULL } }, "auto" },
	{ "arq_cmdr_borders", "Borders", NULL,
		"How much of the border round the picture shows. Some games draw in it.",
		NULL, "video", { { "full", "Full" }, { "small", "Small" }, { "none", "None" }, { NULL, NULL } }, "small" },
	{ "arq_cmdr_sid", "Sound Chip", NULL,
		"6581: the first C64s', with a darker filter, which plays recorded sounds loudly. 8580: the later ones', "
		"with a cleaner sound.",
		NULL, "audio", { { "6581", "6581" }, { "8580", "8580" }, { NULL, NULL } }, "6581" },
	{ "arq_cmdr_controller", "Controller 1", NULL,
		"Auto: a joystick, whose left stick is a paddle in a game that reads one all the time. Paddles: the left sticks of controllers 1 "
		"and 2, and A. Mouse: a 1351, by a mouse or the left stick, with A and B.",
		NULL, "input", { { "auto", "Auto" }, { "joystick", "Joystick" }, { "paddles", "Paddles" }, { "mouse", "Mouse" }, { NULL, NULL } }, "auto" },
	{ "arq_cmdr_left_stick_dpad", "Left Stick as D-Pad", NULL,
		"The left stick presses the D-pad too. Off: the game ignores the left stick. A paddle or a mouse has it whatever this says.",
		NULL, "input", SWITCH_VALUES, "enabled" },
	{ "arq_cmdr_port", "Joystick Port", NULL,
		"The port controller 1 is in; controller 2 is in the other. Auto: the port the game is seen to read. If "
		"a game doesn't answer, try the other.",
		NULL, "input", { { "auto", "Auto" }, { "1", "Port 1" }, { "2", "Port 2" }, { NULL, NULL } }, "auto" },
	{ "arq_cmdr_osk", "On-Screen Keyboard", NULL,
		"Select opens a keyboard over the picture. Each stick moves over its half, and L2 and R2 type; the D-pad and A do too. "
		"Y holds a key down, X deletes and Start is Return. On a touch screen, touch the keys.",
		NULL, "input", SWITCH_VALUES, "enabled" },
	{ "arq_cmdr_osk_thumbs", "Two-Thumb Typing", NULL,
		"How two thumbs type on the on-screen keyboard. Buttons, for a controller without sticks: the D-pad moves over the "
		"left half and A, B, X and Y over the right, and L and R type.",
		NULL, "input", { { "sticks", "Sticks" }, { "buttons", "Buttons" }, { NULL, NULL } }, "sticks" },
	{ "arq_cmdr_osk_type", "Keyboard Typing Buttons", NULL,
		"Which buttons press the highlighted keys of the on-screen keyboard. Auto: L2 and R2 with sticks, L and R with Two-Thumb "
		"Typing on Buttons.",
		NULL, "input", { { "auto", "Auto" }, { "l_r", "L and R" }, { "l2_r2", "L2 and R2" }, { NULL, NULL } }, "auto" },
	{ "arq_cmdr_osk_opacity", "Keyboard Opacity", NULL,
		"How much of the picture the on-screen keyboard's keys hide.",
		NULL, "input", { OSK_OPACITY_VALUES, { NULL, NULL } }, "50" },
	{ "arq_cmdr_osk_place", "Keyboard Position", NULL,
		"Where on the picture the on-screen keyboard opens.",
		NULL, "input", { { "bottom", "Bottom" }, { "top", "Top" }, { NULL, NULL } }, "bottom" },
	KEY_OPTION("b", "B", "Space"),
	KEY_OPTION("start", "Start", "F1"),
	KEY_OPTION("x", "X", "Return"),
	KEY_OPTION("y", "Y", "Joystick Up"),
	KEY_OPTION("l", "L", "F3"),
	KEY_OPTION("r", "R", "F5"),
	KEY_OPTION("l2", "L2", "F7"),
	KEY_OPTION("r2", "R2", "Run/Stop"),
	KEY_OPTION("l3", "L3", "Y"),
	KEY_OPTION("r3", "R3", "N"),
	{ "arq_cmdr_autostart", "Start Tapes, Disks and Programs", NULL,
		"Types the commands that load and run a tape or a disk once BASIC is ready. Off: type them yourself. Applies on Restart.",
		NULL, "media", SWITCH_VALUES, "enabled" },
	{ "arq_cmdr_tape_loading", "Tape Loading", NULL,
		"Fast: the computer runs many times faster while the tape plays. Real Time: as long as the tape took.",
		NULL, "media", { { "fast", "Fast" }, { "real", "Real Time" }, { NULL, NULL } }, "fast" },
	{ "arq_cmdr_voice_1", "Voice 1", NULL, "The sound chip's first voice.", NULL, "advanced", SWITCH_VALUES, "enabled" },
	{ "arq_cmdr_voice_2", "Voice 2", NULL, "The sound chip's second voice.", NULL, "advanced", SWITCH_VALUES, "enabled" },
	{ "arq_cmdr_voice_3", "Voice 3", NULL, "The sound chip's third voice.", NULL, "advanced", SWITCH_VALUES, "enabled" },
	{ NULL, NULL, NULL, NULL, NULL, NULL, { { NULL, NULL } }, NULL },
};

static struct retro_core_option_v2_category categories[] = {
	{ "system", "System", "The computer, its memory and its region." },
	{ "video", "Video", "The picture's borders." },
	{ "audio", "Audio", "The sound chip." },
	{ "input", "Input", "The joysticks and the on-screen keyboard." },
	{ "input_keys", "Input: Keys", "The keys controller 1's other buttons press." },
	{ "media", "Media and Saves", "Tapes, disks and programs." },
	{ "advanced", "Advanced", "Switches to mute the sound chip's voices, for ripping music." },
	{ NULL, NULL, NULL },
};
static struct retro_core_options_v2 options = { categories, optionDefinitions };

// The pad's buttons with a key of their own
static const struct {
	unsigned id;
	const char* option;
	int key;  // until the player picks another
} buttons[] = {
	{ RETRO_DEVICE_ID_JOYPAD_B, "arq_cmdr_key_b", C64_KEY_SPACE },
	{ RETRO_DEVICE_ID_JOYPAD_START, "arq_cmdr_key_start", C64_KEY_F1 },
	{ RETRO_DEVICE_ID_JOYPAD_X, "arq_cmdr_key_x", C64_KEY_RETURN },
	{ RETRO_DEVICE_ID_JOYPAD_Y, "arq_cmdr_key_y", PUSH_UP },
	{ RETRO_DEVICE_ID_JOYPAD_L, "arq_cmdr_key_l", C64_KEY_F3 },
	{ RETRO_DEVICE_ID_JOYPAD_R, "arq_cmdr_key_r", C64_KEY_F5 },
	{ RETRO_DEVICE_ID_JOYPAD_L2, "arq_cmdr_key_l2", C64_KEY_F7 },
	{ RETRO_DEVICE_ID_JOYPAD_R2, "arq_cmdr_key_r2", C64_KEY_STOP },
	{ RETRO_DEVICE_ID_JOYPAD_L3, "arq_cmdr_key_l3", C64_KEY_Y },
	{ RETRO_DEVICE_ID_JOYPAD_R3, "arq_cmdr_key_r3", C64_KEY_N },
};
enum { BUTTONS = sizeof(buttons) / sizeof(*buttons) };
static int buttonKeys[BUTTONS];
static bool oskWanted = true;
static enum { PLUG_AUTO, PLUG_JOYSTICK, PLUG_PADDLES, PLUG_MOUSE } plugged;
static bool stickWanted = true;
static unsigned stickNamed;  // what the descriptors last called the sticks: stickJob of each port
static int firstPort = -1;  // where controller 1 is, from 0; -1 for where the game looks

// The keyboard on the screen, laid out as the C64's own, with the function keys along the top
#define K(label, row, x, width, key) { label, row, x, width, 0, C64_KEY_##key }
static const struct OskKey keyboardKeys[] = {
	K("F1\nF2", 0, 0, 3, F1), K("F3\nF4", 0, 3, 3, F3), K("F5\nF6", 0, 6, 3, F5), K("F7\nF8", 0, 9, 3, F7), K("STOP\nRUN", 0, 13, 4, STOP),
	K("REST", 0, 17, 4, RESTORE), K("HOME\nCLR", 0, 21, 4, HOME), K("DEL\nINST", 0, 25, 4, DELETE),
	K("{", 1, 0, 2, LEFT_ARROW), K("1\n!", 1, 2, 2, 1), K("2\n\"", 1, 4, 2, 2), K("3\n#", 1, 6, 2, 3), K("4\n$", 1, 8, 2, 4), K("5\n%", 1, 10, 2, 5),
	K("6\n&", 1, 12, 2, 6), K("7\n'", 1, 14, 2, 7), K("8\n(", 1, 16, 2, 8), K("9\n)", 1, 18, 2, 9), K("0", 1, 20, 2, 0), K("+", 1, 22, 2, PLUS),
	K("-", 1, 24, 2, MINUS), K("GBP", 1, 26, 3, POUND),
	K("CTRL", 2, 0, 3, CONTROL), K("Q", 2, 3, 2, Q), K("W", 2, 5, 2, W), K("E", 2, 7, 2, E), K("R", 2, 9, 2, R), K("T", 2, 11, 2, T),
	K("Y", 2, 13, 2, Y), K("U", 2, 15, 2, U), K("I", 2, 17, 2, I), K("O", 2, 19, 2, O), K("P", 2, 21, 2, P), K("@", 2, 23, 2, AT),
	K("*", 2, 25, 2, ASTERISK), K("^\nPI", 2, 27, 2, UP_ARROW),
	K("SHIFT\n\1", 3, 0, 4, LEFT_SHIFT), K("A", 3, 4, 2, A), K("S", 3, 6, 2, S), K("D", 3, 8, 2, D), K("F", 3, 10, 2, F), K("G", 3, 12, 2, G),
	K("H", 3, 14, 2, H), K("J", 3, 16, 2, J), K("K", 3, 18, 2, K), K("L", 3, 20, 2, L), K(":\n[", 3, 22, 2, COLON), K(";\n]", 3, 24, 2, SEMICOLON),
	K("=", 3, 26, 2, EQUALS),
	K("C=", 4, 0, 3, COMMODORE), K("Z", 4, 3, 2, Z), K("X", 4, 5, 2, X), K("C", 4, 7, 2, C), K("V", 4, 9, 2, V), K("B", 4, 11, 2, B),
	K("N", 4, 13, 2, N), K("M", 4, 15, 2, M), K(",\n<", 4, 17, 2, COMMA), K(".\n>", 4, 19, 2, PERIOD), K("/\n?", 4, 21, 2, SLASH),
	K("RETURN", 4, 23, 6, RETURN),
	K("SHIFT\n\1", 5, 0, 5, RIGHT_SHIFT), K("SPACE", 5, 5, 14, SPACE), K("CRSR ~\nCRSR ^", 5, 19, 5, DOWN), K("CRSR }\nCRSR {", 5, 24, 5, RIGHT),
};
#undef K
// What only the C128 has, for a page of their own. It has them in C64 mode too, where programs don't read most
#define X(name) KEY_128_##name,
enum { KEY_128 = C64_KEYS_ALL - 1, C128_KEY_NUMBERS(X) KEYS_MOST };
#undef X
#define M(label, row, x, width, key) { label, row, x, width, 0, KEY_128_##key }
static const struct OskKey moreKeys[] = {
	M("ESC", 0, 0, 4, ESCAPE), M("TAB", 0, 4, 4, TAB), M("ALT", 0, 8, 4, ALT), M("CAPS", 0, 12, 4, CAPS), M("7", 0, 18, 3, PAD_7),
	M("8", 0, 21, 3, PAD_8), M("9", 0, 24, 3, PAD_9), M("+", 0, 27, 3, PAD_PLUS), M("HELP", 1, 0, 5, HELP), M("LINE", 1, 5, 5, LINE_FEED),
	M("NO SCR", 1, 10, 6, NO_SCROLL), M("4", 1, 18, 3, PAD_4), M("5", 1, 21, 3, PAD_5), M("6", 1, 24, 3, PAD_6), M("-", 1, 27, 3, PAD_MINUS),
	M("^", 2, 4, 4, UP), M("1", 2, 18, 3, PAD_1), M("2", 2, 21, 3, PAD_2), M("3", 2, 24, 3, PAD_3), M("ENTR", 2, 27, 3, PAD_ENTER),
	M("{", 3, 0, 4, LEFT), M("~", 3, 4, 4, DOWN), M("}", 3, 8, 4, RIGHT), M("0", 3, 18, 6, PAD_0), M(".", 3, 24, 3, PAD_PERIOD),
};
#undef M
static const struct OskPage morePage = { "C128 KEYS", moreKeys, sizeof(moreKeys) / sizeof(*moreKeys), NULL, NULL };
static const struct OskPage keyboardPage = { "KEYBOARD", keyboardKeys, sizeof(keyboardKeys) / sizeof(*keyboardKeys), "DEL", "RETURN" };

// What a controller's left stick is
enum StickJob { STICK_NOTHING, STICK_DPAD, STICK_PADDLE, STICK_MOUSE };

static enum StickJob stickJob(unsigned port) {
	if (plugged == PLUG_MOUSE && port == 0) {
		return STICK_MOUSE;
	}
	if (plugged == PLUG_PADDLES || (plugged == PLUG_AUTO && machine->usesPaddles())) {
		return STICK_PADDLE;
	}
	return stickWanted ? STICK_DPAD : STICK_NOTHING;
}

static unsigned stickJobs(void) { return stickJob(0) | (unsigned) stickJob(1) << 4; }

static void giveDescriptors(void) {
	static const struct OskPage* const pages[] = { &keyboardPage, &morePage };
	oskUse(pages, !loaded || !oskWanted ? 0 : machine == &machineC128 ? 2 : 1);
	static struct retro_input_descriptor d[2 * (5 + 2) + BUTTONS + 2];
	static char names[BUTTONS][24];
	static const struct {
		unsigned id;
		const char* name;
	} stick[5] = {
		{ RETRO_DEVICE_ID_JOYPAD_UP, "Up" }, { RETRO_DEVICE_ID_JOYPAD_DOWN, "Down" }, { RETRO_DEVICE_ID_JOYPAD_LEFT, "Left" },
		{ RETRO_DEVICE_ID_JOYPAD_RIGHT, "Right" }, { RETRO_DEVICE_ID_JOYPAD_A, "Fire" },
	};
	unsigned n = 0;
	for (unsigned port = 0; port < 2; port++) {
		for (int i = 0; i < 5; i++) {
			d[n++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_JOYPAD, 0, stick[i].id, stick[i].name };
		}
	}
	static const char* const sticks[4][2] = { { NULL, NULL }, { "Left / Right", "Up / Down" }, { "Paddle", NULL }, { "Mouse X", "Mouse Y" } };
	for (unsigned port = 0; port < 2; port++) {
		for (unsigned axis = 0; axis < 2; axis++) {
			const char* const name = sticks[stickJob(port)][axis];
			if (name) {
				d[n++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT,
					axis ? RETRO_DEVICE_ID_ANALOG_Y : RETRO_DEVICE_ID_ANALOG_X, name };
			}
		}
	}
	stickNamed = stickJobs();
	for (int i = 0; i < BUTTONS; i++) {
		for (const struct KeysName* k = keyNames; k->name; k++) {
			if (k->key == buttonKeys[i]) {
				snprintf(names[i], sizeof(names[i]), k->key == PUSH_UP ? "%s" : "Key: %s", k->name);
				d[n++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, buttons[i].id, names[i] };
			}
		}
	}
	if (oskHas()) {
		d[n++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "On-Screen Keyboard" };
	}
	d[n] = (struct retro_input_descriptor) { 0 };
	environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, d);
}

// The part of the picture the Borders option shows
static bool setShown(void) {
	struct MachinePicture p;
	machine->picture(&p);
	unsigned const most = optionIs(environ_cb, "arq_cmdr_borders", "none") ? 0 : optionIs(environ_cb, "arq_cmdr_borders", "full") ? 999 : 16;
	// (Full is as much at the sides as both have)
	unsigned const side = p.left < p.right ? p.left : p.right, sides = most < side ? most : side;
	unsigned const above = most < p.top ? most : p.top, below = most < p.bottom ? most : p.bottom;
	unsigned const x = p.left - sides, y = p.top - above, width = p.width - p.left - p.right + 2 * sides, height = p.height - p.top - p.bottom + above + below;
	unsigned const wide = width < DOTS_MOST ? width : DOTS_MOST, high = height < ROWS_MOST ? height : ROWS_MOST;
	bool const changed = x != showX || y != showY || wide != showWidth || high != showHeight;
	showX = x, showY = y, showWidth = wide, showHeight = high;
	return changed;
}

static void setGeometry(void);

static void readOptions(void) {
	optionsRefresh(environ_cb);
	if (loaded && setShown()) {
		setGeometry();
	}
	if (machine->sid) {
		sidSetModel(machine->sid, optionIs(environ_cb, "arq_cmdr_sid", "8580") ? SID_8580 : SID_6581);
		static const char* const voices[] = { "arq_cmdr_voice_1", "arq_cmdr_voice_2", "arq_cmdr_voice_3" };
		machine->sid->muted = 0;
		for (int i = 0; i < 3; i++) {
			machine->sid->muted |= (uint8_t) (optionIs(environ_cb, voices[i], "disabled") ? 1 << i : 0);
		}
	}
	fastTape = !optionIs(environ_cb, "arq_cmdr_tape_loading", "real");
	firstPort = optionIs(environ_cb, "arq_cmdr_port", "1") ? 0 : optionIs(environ_cb, "arq_cmdr_port", "2") ? 1 : -1;
	plugged = optionIs(environ_cb, "arq_cmdr_controller", "joystick") ? PLUG_JOYSTICK : optionIs(environ_cb, "arq_cmdr_controller", "paddles") ? PLUG_PADDLES :
		optionIs(environ_cb, "arq_cmdr_controller", "mouse") ? PLUG_MOUSE : PLUG_AUTO;
	oskWanted = !optionIs(environ_cb, "arq_cmdr_osk", "disabled");
	oskPadThumbs(optionIs(environ_cb, "arq_cmdr_osk_thumbs", "buttons"));
	oskTypeWith(optionIs(environ_cb, "arq_cmdr_osk_type", "l_r") ? OSK_TYPE_L_R :
		optionIs(environ_cb, "arq_cmdr_osk_type", "l2_r2") ? OSK_TYPE_L2_R2 : OSK_TYPE_AUTO);
	oskAtTop(optionIs(environ_cb, "arq_cmdr_osk_place", "top"));
	const char* const opacity = optionValue(environ_cb, "arq_cmdr_osk_opacity");
	oskOpacity(opacity ? (unsigned) atoi(opacity) : 50);
	stickWanted = !optionIs(environ_cb, "arq_cmdr_left_stick_dpad", "disabled");
	for (int i = 0; i < BUTTONS; i++) {
		buttonKeys[i] = keysOption(environ_cb, buttons[i].option, keyNames, buttons[i].key);
	}
	if (loaded) {
		giveDescriptors();
	}
}

// --- The frontend

// A VIC-20 cartridge's chips, by where they go
#define CHIPS "a0|b0|20|40|60|70|80"
#define CARTRIDGES "crt|bin|" CHIPS
#define PROGRAMS "prg|t64"
#define TAPES "tap|wav"
#define DISKS "d64|g64|nib|nbz|d71|g71|d81"
#define GAME_FILES CARTRIDGES "|" PROGRAMS "|" TAPES "|" DISKS "|m3u"

void retro_set_environment(retro_environment_t cb) {
	environ_cb = cb;
	static const struct retro_controller_description pads[] = { { "Joystick", RETRO_DEVICE_JOYPAD } };
	static const struct retro_controller_info info[] = { { pads, 1 }, { pads, 1 }, { NULL, 0 } };
	cb(RETRO_ENVIRONMENT_SET_CONTROLLER_INFO, (void*) info);
	arqVfsSetup(cb);
	keysOptions(optionDefinitions, "arq_cmdr_key_", keyNames);
	optionsGive(cb, &options);
	struct retro_log_callback log;
	logger = cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &log) ? log.log : NULL;
}

void retro_set_video_refresh(retro_video_refresh_t cb) { video_cb = cb; }
void retro_set_audio_sample(retro_audio_sample_t cb) { (void) cb; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { audio_batch_cb = cb; }
void retro_set_input_poll(retro_input_poll_t cb) { input_poll_cb = cb; }
void retro_set_input_state(retro_input_state_t cb) { input_state_cb = cb; }
void retro_init(void) {}
void retro_deinit(void) {}
unsigned retro_api_version(void) { return RETRO_API_VERSION; }
void retro_set_controller_port_device(unsigned port, unsigned device) { (void) port, (void) device; }

void retro_get_system_info(struct retro_system_info* info) {
	memset(info, 0, sizeof(*info));
	info->library_name = "arqCMDR";
	info->library_version = "0.1";
	info->valid_extensions = GAME_FILES;
	info->need_fullpath = false;
	info->block_extract = false;
}

static void getGeometry(struct retro_game_geometry* g) {
	memset(g, 0, sizeof(*g));
	g->base_width = showWidth;
	g->base_height = showHeight;
	g->max_width = machine == &machineC128 || machine == &machinePet ? DOTS_MOST : VIC2_DOTS;
	g->max_height = machine == &machineC128 || machine == &machinePet ? ROWS_MOST : (int) TED_ROWS_MOST > (int) VIC2_ROWS_MOST ? (int) TED_ROWS_MOST : (int) VIC2_ROWS_MOST;
	struct MachinePicture p;
	machine->picture(&p);
	g->aspect_ratio = (float) (g->base_width * p.aspect / g->base_height);
}

static void setGeometry(void) {
	struct retro_game_geometry g;
	getGeometry(&g);
	environ_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &g);
}

void retro_get_system_av_info(struct retro_system_av_info* info) {
	memset(info, 0, sizeof(*info));
	getGeometry(&info->geometry);
	info->timing.fps = machine->frameHz();
	info->timing.sample_rate = machine->soundHz();
}

unsigned retro_get_region(void) {
	return machine->pal() ? RETRO_REGION_PAL : RETRO_REGION_NTSC;
}

// --- Input

static bool keysDown[KEYS_MOST];

static void press(int key) {
	if (key >= 0 && key < KEYS_MOST) {
		keysDown[key] = true;
	}
}

static void pressOsk(const struct OskKey* key) {
	press((int) key->code);
}

// The player's keyboard: each key where it is on the C64's, but for the signs that have a key of their own
static const struct KeysHeld heldKeys[] = {
	{ RETROK_a, C64_KEY_A, -1 }, { RETROK_b, C64_KEY_B, -1 }, { RETROK_c, C64_KEY_C, -1 }, { RETROK_d, C64_KEY_D, -1 },
	{ RETROK_e, C64_KEY_E, -1 }, { RETROK_f, C64_KEY_F, -1 }, { RETROK_g, C64_KEY_G, -1 }, { RETROK_h, C64_KEY_H, -1 },
	{ RETROK_i, C64_KEY_I, -1 }, { RETROK_j, C64_KEY_J, -1 }, { RETROK_k, C64_KEY_K, -1 }, { RETROK_l, C64_KEY_L, -1 },
	{ RETROK_m, C64_KEY_M, -1 }, { RETROK_n, C64_KEY_N, -1 }, { RETROK_o, C64_KEY_O, -1 }, { RETROK_p, C64_KEY_P, -1 },
	{ RETROK_q, C64_KEY_Q, -1 }, { RETROK_r, C64_KEY_R, -1 }, { RETROK_s, C64_KEY_S, -1 }, { RETROK_t, C64_KEY_T, -1 },
	{ RETROK_u, C64_KEY_U, -1 }, { RETROK_v, C64_KEY_V, -1 }, { RETROK_w, C64_KEY_W, -1 }, { RETROK_x, C64_KEY_X, -1 },
	{ RETROK_y, C64_KEY_Y, -1 }, { RETROK_z, C64_KEY_Z, -1 }, { RETROK_0, C64_KEY_0, -1 }, { RETROK_1, C64_KEY_1, -1 },
	{ RETROK_2, C64_KEY_2, -1 }, { RETROK_3, C64_KEY_3, -1 }, { RETROK_4, C64_KEY_4, -1 }, { RETROK_5, C64_KEY_5, -1 },
	{ RETROK_6, C64_KEY_6, -1 }, { RETROK_7, C64_KEY_7, -1 }, { RETROK_8, C64_KEY_8, -1 }, { RETROK_9, C64_KEY_9, -1 },
	{ RETROK_BACKQUOTE, C64_KEY_LEFT_ARROW, -1 }, { RETROK_MINUS, C64_KEY_PLUS, -1 }, { RETROK_EQUALS, C64_KEY_MINUS, -1 },
	{ RETROK_INSERT, C64_KEY_POUND, -1 }, { RETROK_HOME, C64_KEY_HOME, -1 }, { RETROK_BACKSPACE, C64_KEY_DELETE, -1 },
	{ RETROK_DELETE, C64_KEY_DELETE, -1 }, { RETROK_LEFTBRACKET, C64_KEY_AT, -1 }, { RETROK_RIGHTBRACKET, C64_KEY_ASTERISK, -1 },
	{ RETROK_BACKSLASH, C64_KEY_EQUALS, -1 }, { RETROK_END, C64_KEY_UP_ARROW, -1 }, { RETROK_SEMICOLON, C64_KEY_COLON, -1 },
	{ RETROK_QUOTE, C64_KEY_SEMICOLON, -1 }, { RETROK_COMMA, C64_KEY_COMMA, -1 }, { RETROK_PERIOD, C64_KEY_PERIOD, -1 },
	{ RETROK_SLASH, C64_KEY_SLASH, -1 }, { RETROK_RETURN, C64_KEY_RETURN, -1 }, { RETROK_KP_ENTER, C64_KEY_RETURN, -1 },
	{ RETROK_SPACE, C64_KEY_SPACE, -1 }, { RETROK_LSHIFT, C64_KEY_LEFT_SHIFT, -1 }, { RETROK_RSHIFT, C64_KEY_RIGHT_SHIFT, -1 },
	{ RETROK_TAB, C64_KEY_CONTROL, -1 }, { RETROK_LCTRL, C64_KEY_COMMODORE, -1 }, { RETROK_ESCAPE, C64_KEY_STOP, -1 },
	{ RETROK_PAGEUP, C64_KEY_RESTORE, -1 }, { RETROK_PAGEDOWN, C64_KEY_FREEZE, -1 }, { RETROK_F1, C64_KEY_F1, -1 }, { RETROK_F2, C64_KEY_F1, C64_KEY_LEFT_SHIFT },
	{ RETROK_F3, C64_KEY_F3, -1 }, { RETROK_F4, C64_KEY_F3, C64_KEY_LEFT_SHIFT }, { RETROK_F5, C64_KEY_F5, -1 },
	{ RETROK_F6, C64_KEY_F5, C64_KEY_LEFT_SHIFT }, { RETROK_F7, C64_KEY_F7, -1 }, { RETROK_F8, C64_KEY_F7, C64_KEY_LEFT_SHIFT },
	{ RETROK_DOWN, C64_KEY_DOWN, -1 }, { RETROK_UP, C64_KEY_DOWN, C64_KEY_RIGHT_SHIFT }, { RETROK_RIGHT, C64_KEY_RIGHT, -1 },
	{ RETROK_LEFT, C64_KEY_RIGHT, C64_KEY_RIGHT_SHIFT },
	// (The C128's own, which the others don't have)
	{ RETROK_KP0, KEY_128_PAD_0, -1 }, { RETROK_KP1, KEY_128_PAD_1, -1 }, { RETROK_KP2, KEY_128_PAD_2, -1 }, { RETROK_KP3, KEY_128_PAD_3, -1 },
	{ RETROK_KP4, KEY_128_PAD_4, -1 }, { RETROK_KP5, KEY_128_PAD_5, -1 }, { RETROK_KP6, KEY_128_PAD_6, -1 }, { RETROK_KP7, KEY_128_PAD_7, -1 },
	{ RETROK_KP8, KEY_128_PAD_8, -1 }, { RETROK_KP9, KEY_128_PAD_9, -1 }, { RETROK_KP_PERIOD, KEY_128_PAD_PERIOD, -1 },
	{ RETROK_KP_PLUS, KEY_128_PAD_PLUS, -1 }, { RETROK_KP_MINUS, KEY_128_PAD_MINUS, -1 }, { RETROK_LALT, KEY_128_ALT, -1 },
	{ RETROK_CAPSLOCK, KEY_128_CAPS, -1 }, { RETROK_F9, KEY_128_ESCAPE, -1 }, { RETROK_F10, KEY_128_TAB, -1 }, { RETROK_F11, KEY_128_HELP, -1 },
	{ RETROK_F12, KEY_128_LINE_FEED, -1 }, { RETROK_SCROLLOCK, KEY_128_NO_SCROLL, -1 }, { RETROK_UNKNOWN, -1, -1 },
};

static int leftStick(unsigned port, unsigned axis) {
	return input_state_cb(port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, axis);
}

static uint8_t paddle(unsigned port) {
	int const x = 128 - leftStick(port, RETRO_DEVICE_ID_ANALOG_X) / 256;
	return (uint8_t) (x > 255 ? 255 : x < 0 ? 0 : x);
}

// What's on each port's paddle lines, and the joysticks' lines that a paddle's or a mouse's buttons are on
static void readPots(bool pads[2][16], uint8_t lines[2], unsigned at) {
	struct C64Machine* const m = &c64.m;
	uint8_t pots[2][2] = { { 0xFF, 0xFF }, { 0xFF, 0xFF } };
	bool const* const p = pads[0];
	if (plugged == PLUG_MOUSE) {
		// (Its counts go up to the right and away from the player; the lines have their last six bits)
		static const unsigned axes[2] = { RETRO_DEVICE_ID_ANALOG_X, RETRO_DEVICE_ID_ANALOG_Y }, moves[2] = { RETRO_DEVICE_ID_MOUSE_X, RETRO_DEVICE_ID_MOUSE_Y };
		for (unsigned i = 0; i < 2; i++) {
			int const stick = leftStick(0, axes[i]), by = input_state_cb(0, RETRO_DEVICE_MOUSE, 0, moves[i]) + (abs(stick) > 0x1800 ? stick / 0x1000 : 0);
			m->mouse[i] = (uint8_t) (m->mouse[i] + (i ? -by : by));
			pots[at][i] = (uint8_t) (64 + 2 * (m->mouse[i] & 63));
		}
		lines[0] = (uint8_t) ((p[RETRO_DEVICE_ID_JOYPAD_A] || input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_LEFT) ? C64_FIRE : 0) |
			(p[RETRO_DEVICE_ID_JOYPAD_B] || input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_RIGHT) ? C64_UP : 0));
	} else {
		// Auto takes the stick for a paddle from when it's moved until the joystick is
		if (lines[0] & ~C64_FIRE || plugged == PLUG_JOYSTICK) {
			*machine->turned = 0;
		} else if (machine->usesPaddles() && abs(leftStick(0, RETRO_DEVICE_ID_ANALOG_X)) > 0x1800) {
			*machine->turned = 1;
		}
		if (plugged == PLUG_PADDLES || (*machine->turned && machine->usesPaddles())) {
			// (In the port the program looks at them in, unless the player has picked it)
			unsigned const port = firstPort < 0 && machine->potPorts && *machine->potPorts ? !(*machine->potPorts & 1) : at;
			pots[port][0] = paddle(0), pots[port][1] = paddle(1);
			uint8_t const held = (uint8_t) ((p[RETRO_DEVICE_ID_JOYPAD_A] ? C64_LEFT : 0) | (pads[1][RETRO_DEVICE_ID_JOYPAD_A] ? C64_RIGHT : 0));
			lines[port == at ? 0 : 1] = held, lines[port == at ? 1 : 0] = 0;
		} else if (p[RETRO_DEVICE_ID_JOYPAD_B] && machine == &machineC64) {
			// A joystick's second button, which some later games have
			pots[firstPort < 0 && machine->potPorts && *machine->potPorts ? !(*machine->potPorts & 1) : at][0] = 0;
		}
	}
	machine->pots(0, pots[0][0], pots[0][1]);
	machine->pots(1, pots[1][0], pots[1][1]);
}

static void readInput(void) {
	static const struct {
		unsigned id;
		uint8_t line;
	} stick[5] = {
		{ RETRO_DEVICE_ID_JOYPAD_UP, C64_UP }, { RETRO_DEVICE_ID_JOYPAD_DOWN, C64_DOWN }, { RETRO_DEVICE_ID_JOYPAD_LEFT, C64_LEFT },
		{ RETRO_DEVICE_ID_JOYPAD_RIGHT, C64_RIGHT }, { RETRO_DEVICE_ID_JOYPAD_A, C64_FIRE },
	};
	memset(keysDown, 0, sizeof(keysDown));
	keysRead(input_state_cb, heldKeys, press);
	bool pads[2][16];
	if (stickNamed != stickJobs()) {
		giveDescriptors();
	}
	for (unsigned port = 0; port < 2; port++) {
		unsigned const pushed = stickJob(port) == STICK_DPAD ? stickDpadHeld(input_state_cb, port) : 0;
		for (unsigned id = 0; id < 16; id++) {
			pads[port][id] = input_state_cb(port, RETRO_DEVICE_JOYPAD, 0, id) || pushed >> id & 1;
		}
	}
	if (oskHas()) {
		oskUpdate(oskButtons(input_state_cb, 0, pads[0][RETRO_DEVICE_ID_JOYPAD_SELECT]));
		oskForEachDown(pressOsk);
	}
	if (oskTakesPad()) {
		memset(pads[0], 0, sizeof(pads[0]));
	}
	uint8_t lines[2] = { 0, 0 };
	for (unsigned port = 0; port < 2; port++) {
		for (int i = 0; i < 5; i++) {
			lines[port] |= pads[port][stick[i].id] ? stick[i].line : 0;
		}
	}
	for (int i = 0; i < BUTTONS; i++) {
		if (pads[0][buttons[i].id] && !(plugged == PLUG_MOUSE && buttons[i].id == RETRO_DEVICE_ID_JOYPAD_B)) {
			lines[0] |= buttonKeys[i] == PUSH_UP ? C64_UP : 0;
			press(buttonKeys[i]);
		}
	}
	for (int key = 0; key < (machine->tape == ARQ_TAPE_C16 || machine == &machineC128 ? KEYS_MOST : C64_KEYS_ALL); key++) {
		machine->press((enum C64Key) key, keysDown[key]);
	}
	unsigned const at = firstPort < 0 || machine->padCount < 2 ? machine->stickPort() : (unsigned) firstPort;
	// (While the keyboard is open the stick types, and a paddle or a mouse stays where it was)
	if (!oskTakesPad()) {
		readPots(pads, lines, at);
	}
	machine->pads(lines[at], lines[!at]);
}

// Frames run for each one shown while a tape plays, with Tape Loading on Fast
enum { FAST_FRAMES = 12 };

// --- Cheats: AAAA:VV in hex, as the other cores have them, or the POKE A,V that magazines printed, in decimal; several are joined
// by + or on lines of their own. Each is written to the RAM before every frame.

enum { CHEATS_MOST = 64 };
static struct {
	uint16_t address;
	uint8_t value;
} cheats[CHEATS_MOST];
static unsigned cheatCount;

void retro_cheat_reset(void) { cheatCount = 0; }

static bool cheatAdd(const char* code) {
	bool any = false;
	while (*code) {
		code += strspn(code, " \t\r\n+:");
		if (!*code) {
			break;
		}
		bool const poke = !strncasecmp(code, "POKE", 4);
		code += poke ? 4 : 0;
		char* end;
		unsigned long const address = strtoul(code, &end, poke ? 10 : 16);
		end += strspn(end, " ");
		if (end == code || *end != (poke ? ',' : ':')) {
			return false;
		}
		code = end + 1;
		unsigned long const value = strtoul(code, &end, poke ? 10 : 16);
		if (end == code || address > 0xFFFF || value > 0xFF || cheatCount == CHEATS_MOST) {
			return false;
		}
		code = end;
		cheats[cheatCount].address = (uint16_t) address;
		cheats[cheatCount++].value = (uint8_t) value;
		any = true;
	}
	return any;
}

void retro_cheat_set(unsigned index, bool enabled, const char* code) {
	(void) index;
	if (enabled && code && !cheatAdd(code)) {
		struct retro_message message = { "arqCMDR: a cheat code wasn't understood (AAAA:VV in hex, or POKE A,V)", 240 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
	}
}

static void cheatsApply(void) {
	for (unsigned i = 0; i < cheatCount; i++) {
		if (cheats[i].address < machine->ramSize) {
			machine->ram[cheats[i].address] = cheats[i].value;
		}
	}
}

static bool saveTaken;  // the frontend's save file is in the cartridge

// A cartridge's save, which the frontend has filled by now
static void takeSave(void) {
	if (c64.cart.keep && !saveTaken) {
		keepSaveLoaded(c64.cart.keep, c64.cart.crc);
	}
	saveTaken = true;
}

void retro_run(void) {
	takeSave();
	input_poll_cb();
	bool updated = false;
	if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &updated) && updated) {
		readOptions();
	}
	readInput();
	int av = RETRO_AV_ENABLE_VIDEO;
	bool dupe = false;
	bool const hidden = environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &av) && !(av & RETRO_AV_ENABLE_VIDEO) &&
		environ_cb(RETRO_ENVIRONMENT_GET_CAN_DUPE, &dupe) && dupe;
	for (int i = 1; i < FAST_FRAMES && fastTape && machine->tapeRuns(); i++) {
		machine->frame(false);
	}
	if (!machine->tapeRuns()) {
		cheatsApply();  // (not while a tape loads, which may be using the memory for something else)
	}
	machine->frame(!hidden);
	static int16_t sound[2 * C64_SOUND_MOST];
	size_t samples;
	const int16_t* const heard = machine->sound(&samples);
	for (size_t i = 0; i < samples; i++) {
		sound[2 * i] = sound[2 * i + 1] = heard[i];
	}
	audio_batch_cb(sound, samples);
	if (onDisk) {
		if (!*machine->driveMotor) {
			machine->driveFlush();
		}
		disksFrame(*machine->driveMotor);
	}
	if (machine == &machineC128 && setShown()) {
		setGeometry();  // (a program has gone to its other screen)
	}
	if (hidden) {
		video_cb(NULL, showWidth, showHeight, showWidth * sizeof(uint16_t));
		return;
	}
	struct MachinePicture p;
	machine->picture(&p);
	for (unsigned y = 0; y < showHeight; y++) {
		const uint8_t* const in = p.dots + (y + showY) * p.pitch + showX;
		const uint16_t* const these = colors + p.colors;
		uint16_t* const out = video + y * showWidth;
		for (unsigned x = 0; x < showWidth; x++) {
			out[x] = these[in[x]];
		}
	}
	oskDraw(video, showWidth, showWidth, showHeight);
	video_cb(video, showWidth, showHeight, showWidth * sizeof(uint16_t));
}


// --- Loading

// The computer's ROMs, by the names emulators give them, in the system folder or one of these in it; the CRC-32 tells
// that each is what its name says
static uint8_t* loadRom(const struct MachineRom* r) {
	char folders[8][32] = { "", "arqcmdr/" };
	char upper[16];
	snprintf(upper, sizeof(upper), "%s", machine->key);
	for (char* c = upper; *c; c++) {
		*c = (char) (*c >= 'a' && *c <= 'z' ? *c - 32 : *c);
	}
	// (VICE has the C16's with the Plus/4's)
	const char* const theirs = machine == &machineC16 ? "PLUS4" : upper;
	snprintf(folders[2], sizeof(folders[2]), "vice/%s/", theirs);
	snprintf(folders[3], sizeof(folders[3]), "%s/", machine->key);
	snprintf(folders[4], sizeof(folders[4]), "%s/", upper);
	snprintf(folders[5], sizeof(folders[5]), "vice/DRIVES/");
	// (VICE's own folder of them)
	snprintf(folders[6], sizeof(folders[6]), "data/%s/", theirs);
	snprintf(folders[7], sizeof(folders[7]), "data/DRIVES/");
	for (size_t f = 0; f < sizeof(folders) / sizeof(*folders); f++) {
		for (int i = 0; r->files[i].name; i++) {
			char path[256];
			snprintf(path, sizeof(path), "%s%s", folders[f], r->files[i].name);
			size_t size = 0;
			uint8_t* const rom = arqSystemFile(environ_cb, path, &size);
			if (rom && size == r->size && arqCrc32(rom, size) == r->files[i].crc) {
				return rom;
			}
			free(rom);
		}
	}
	return NULL;
}

static void loadRoms(void) {
	for (unsigned i = 0; i < machine->romCount; i++) {
		free(roms[i]);
		roms[i] = loadRom(&machine->roms[i]);
	}
}

static bool nameHas(const char* word) {
	const char* const slash = strrchr(gamePath, '/');
	return strstr(slash ? slash + 1 : gamePath, word) != NULL;
}

static unsigned loaderHertz;  // what the loader of the game's first disk needs, or 0. (At a restart another disk may be in)

// The video chip, by the option, the disk, the tape or the game's name (No-Intro's, with where it was sold in brackets)
static void setVideo(void) {
	const char* const region = optionValue(environ_cb, "arq_cmdr_region");
	const struct ArqTape* const tape = tapesIn();
	// (The Max Machine was sold in Japan, so its cartridges are for 60 Hz wherever else they went)
	bool const sixty = nameHas("(MAX)") || ((nameHas("USA") || nameHas("Japan")) && !nameHas("Europe") && !nameHas("World"));
	enum C64Video video = sixty ? C64_NTSC : C64_PAL;
	if (tape && tape->video < 4) {
		static const uint8_t videos[4] = { C64_PAL, C64_NTSC, C64_NTSC_OLD, C64_PAL_N };
		video = tape->video ? (enum C64Video) videos[tape->video] : video;
	}
	video = loaderHertz ? loaderHertz == 60 ? C64_NTSC : C64_PAL : video;
	video = region && !strcmp(region, "pal") ? C64_PAL : region && !strcmp(region, "ntsc") ? C64_NTSC : region && !strcmp(region, "ntsc_old") ? C64_NTSC_OLD : video;
	machine->setVideo(video);
	c128Wide = optionIs(environ_cb, "arq_cmdr_c128_screen", "80") || (!optionIs(environ_cb, "arq_cmdr_c128_screen", "40") && nameHas("80 col"));
	machine->setAutostart(!optionIs(environ_cb, "arq_cmdr_autostart", "disabled"));
}

// The files of a cartridge or a program: the game's own, or those of an archive. Several are a VIC-20's chips, whose endings say where they go
static void readGame(const struct retro_game_info* game, struct MachineGame* g) {
	static char names[MACHINE_PARTS_MOST][512];
	const char* const path = game->path ? game->path : "";
	const char* const hash = strchr(path, '#');
	char archive[4096];
	snprintf(archive, sizeof(archive), "%.*s", hash ? (int) (hash - path) : (int) strlen(path), path);
	bool const chip = hash && disksIs(path, CHIPS);  // (a frontend gives the first of an archive, and the others are wanted too)
	if (path_is_compressed_file(archive) && (!hash || chip)) {
		struct string_list* const games = file_archive_get_file_list(archive, chip ? CHIPS : CARTRIDGES "|" PROGRAMS);
		for (size_t i = 0; games && i < games->size && g->partCount < MACHINE_PARTS_MOST; i++) {
			if (i && !disksIs(games->elems[i].data, CHIPS)) {
				break;
			}
			char inner[4096 + 512];
			void* data = NULL;
			int64_t length = 0;
			snprintf(inner, sizeof(inner), "%s#%s", archive, games->elems[i].data);
			if (!file_archive_compressed_read(inner, &data, NULL, &length) || length <= 0) {
				free(data);
				continue;
			}
			snprintf(names[g->partCount], sizeof(names[0]), "%s", games->elems[i].data);
			parts[g->partCount] = data;
			g->parts[g->partCount] = (struct MachinePart) { names[g->partCount], data, (size_t) length };
			g->partCount++;
		}
		string_list_free(games);
		if (g->partCount) {
			snprintf(gamePath, sizeof(gamePath), "%s", names[0]);
		}
		return;
	}
	size_t size = 0;
	if (game->data && game->size) {
		parts[0] = malloc(game->size);
		if (parts[0]) {
			memcpy(parts[0], game->data, game->size);
			size = game->size;
		}
	} else {
		parts[0] = *path ? arqReadFile(path, &size) : NULL;
	}
	if (parts[0] && size) {
		const char* const slash = strrchr(path, '/');
		snprintf(names[0], sizeof(names[0]), "%s", slash ? slash + 1 : path);
		g->parts[0] = (struct MachinePart) { names[0], parts[0], size };
		g->partCount = 1;
	}
}

// Whether a folder of the game's is named after a machine
static bool folderIs(const struct Machine* m, const char* path) {
	size_t const length = strlen(m->key);
	for (const char* at = path; at; at = strchr(at, '/')) {
		at += *at == '/';
		if (!strncasecmp(at, m->key, length) && at[length] == '/') {
			return true;
		}
	}
	return false;
}

// The machine for a game: the option's, or what the game says it's for, or its folder, or the C64
static const struct Machine* choose(const struct MachineGame* g, const char* path) {
	const char* const wanted = optionValue(environ_cb, "arq_cmdr_machine");
	const struct Machine* best = NULL;
	unsigned most = 0;
	for (unsigned n = 0; n < MACHINES; n++) {
		const struct Machine* const m = machines[n];
		if (wanted && !strcmp(wanted, m->key)) {
			return m;
		}
		unsigned const claim = g->partCount ? m->claims(g) : g->tape ? g->tape->computer == m->tape ? 2 : 0 : g->disk && arqDiskHeads(g->disk) == 2 ? m == &machineC128 ? 2 : 0 : 1;
		// (A tape or a disk made for another computer may be in the wrong folder, but one that says the C64 may only not say)
		unsigned const sure = claim == 2 && g->tape && !g->tape->computer ? 1 : claim;
		unsigned const all = sure * 2 + (folderIs(m, path) ? 3 : 0);
		if (claim + folderIs(m, path) && all > most) {
			best = m, most = all;
		}
	}
	return best ? best : &machineC64;
}

static void evenHalves(struct ArqTape* tape) {
	if (machine->tape == ARQ_TAPE_C16) {
		arqTapeEvenHalves(tape);
	}
}

static void insertTape(struct ArqTape* tape) {
	if (loaded) {
		evenHalves(tape);
		machine->insertTape(tape);
	}
}

static struct ArqDisk* firstDisk;  // the one that's in before the machine is on

// A disk goes in, or comes out (NULL)
static void insertDisk(struct ArqDisk* disk, unsigned side) {
	(void) side;
	if (loaded) {
		machine->insertDisk(disk);
	} else {
		firstDisk = disk;
	}
}

static struct ArqDisk* openDisk(const uint8_t* data, size_t size, const char* name) {
	(void) name;
	struct ArqDisk* const disk = arqDiskOpenCommodore(data, size);
	// (A 1581's: 80 tracks of 10 sectors on each of two sides, and maybe a byte after those for each of DOS's)
	enum { SMALL = 819200, SMALL_ERRORS = 3200 };
	return disk || (size != SMALL && size != SMALL + SMALL_ERRORS) ? disk : arqDiskOpenSectors(data, SMALL, 2, 10, 2);
}

// A disk as the 1541's DOS formats it, for a game to save on: every sector is free but the map's and the first of the directory's
static uint8_t* blankDisk(size_t* size) {
	enum { TRACKS = 35, DIRECTORY = 18 };
	size_t sectors = 0, map = 0;
	for (unsigned t = 1; t <= TRACKS; t++) {
		map = t == DIRECTORY ? sectors * 256 : map;
		sectors += cbmSectors(t);
	}
	*size = sectors * 256;
	uint8_t* const disk = calloc(1, *size);
	if (!disk) {
		return NULL;
	}
	uint8_t* const m = disk + map;
	m[0] = DIRECTORY, m[1] = 1, m[2] = 'A';
	for (unsigned t = 1; t <= TRACKS; t++) {
		uint32_t const free = ((1u << cbmSectors(t)) - 1) & ~(t == DIRECTORY ? 3u : 0u);
		m[4 * t] = (uint8_t) (cbmSectors(t) - (t == DIRECTORY ? 2 : 0));
		m[4 * t + 1] = (uint8_t) free, m[4 * t + 2] = (uint8_t) (free >> 8), m[4 * t + 3] = (uint8_t) (free >> 16);
	}
	memset(m + 0x90, 0xA0, 27);
	memcpy(m + 0x90, "SAVES", 5);
	memcpy(m + 0xA2, "AQ\xA0" "2A", 5);
	m[256 + 1] = 0xFF;
	return disk;
}

static unsigned startsDisk(struct ArqDisk* disk, const char* name) {
	(void) name;
	return c64Starts(disk);
}

// The game's disks: a file, an archive's or a playlist's
static bool openDisks(const struct retro_game_info* game) {
	static struct DisksKind const commodore = { .open = openDisk, .close = arqDiskClose, .changed = arqDiskChanged, .changesSize = arqDiskChangesSize,
		.changesMost = arqDiskChangesMost, .changesSave = arqDiskChangesSave, .changesLoad = arqDiskChangesLoad };
	size_t size = 0;
	uint8_t* const blank = blankDisk(&size);
	struct DisksGame const how = { .extensions = DISKS, .cylinders = 84, .heads = 1, .insert = insertDisk, .blank = blank, .blankSize = size, .kind = &commodore,
		.starts = startsDisk };
	bool const good = blank && disksOpen(environ_cb, logger, game, &how);
	free(blank);
	return good;
}

static void unload(void) {
	if (onDisk) {
		machine->driveFlush();
	}
	machine->close();
	loaded = false;
	tapesClose();
	disksClose();
	firstDisk = NULL;
	onDisk = false;
	loaderHertz = 0;
	saveTaken = false;
	for (int i = 0; i < MACHINE_PARTS_MOST; i++) {
		free(parts[i]);
		parts[i] = NULL;
	}
	for (int i = 0; i < MACHINE_ROMS_MOST; i++) {
		free(roms[i]);
		roms[i] = NULL;
	}
	oskUse(NULL, 0);
}

static void readMemory(void) {
	static const struct { const char* name; int blocks; } sizes[] = {
		{ "none", 0 }, { "3k", VIC20_3K }, { "8k", VIC20_8K }, { "16k", VIC20_BLOCK1 | VIC20_BLOCK2 }, { "24k", VIC20_24K }, { "35k", VIC20_ALL },
	};
	static const char* const models[] = { "2001", "3032", "4032", "8032" };
	petModel = -1;
	for (int n = 0; n < 4; n++) {
		petModel = optionIs(environ_cb, "arq_cmdr_pet_model", models[n]) ? n : petModel;
	}
	vic20Memory = -1;
	for (size_t n = 0; n < sizeof(sizes) / sizeof(*sizes); n++) {
		vic20Memory = optionIs(environ_cb, "arq_cmdr_vic20_memory", sizes[n].name) ? sizes[n].blocks : vic20Memory;
	}
}

bool retro_load_game(const struct retro_game_info* game) {
	if (!game) {
		return false;
	}
	enum retro_pixel_format format = RETRO_PIXEL_FORMAT_RGB565;
	if (!environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format)) {
		return false;
	}
	snprintf(gamePath, sizeof(gamePath), "%s", game->path ? game->path : "");
	optionsRefresh(environ_cb);
	static struct TapesGame const tapes = { .extensions = TAPES, .others = CARTRIDGES "|" PROGRAMS "|" DISKS, .insert = insertTape };
	bool const onTape = tapesOpen(environ_cb, game, &tapes);
	bool const alone = arqHasExtension(gamePath, "m3u") ? false : disksIs(gamePath, CARTRIDGES "|" PROGRAMS);
	onDisk = !onTape && !alone && openDisks(game);
	struct MachineGame g = { .roms = (const uint8_t* const*) roms, .tape = onTape ? tapesIn() : NULL, .disk = onDisk ? firstDisk : NULL };
	if (!onTape && !onDisk) {
		readGame(game, &g);
		if (!g.partCount) {
			unload();
			arqLoadError(environ_cb, logger, "arqCMDR", "the game couldn't be read");
			return false;
		}
	}
	g.name = gamePath;
	machine = choose(&g, game->path ? game->path : "");
	const char* const wanted = optionValue(environ_cb, "arq_cmdr_machine");
	g.chosen = wanted && !strcmp(wanted, machine->key);
	uint32_t palette[256] = { 0 };
	machine->palette(palette);
	for (int i = 0; i < 256; i++) {
		colors[i] = (uint16_t) ((palette[i] >> 19 & 31) << 11 | (palette[i] >> 10 & 63) << 5 | (palette[i] >> 3 & 31));
	}
	loadRoms();
	readMemory();
	if (onDisk && !roms[machine->driveRom] && !roms[machine->driveRomOr]) {
		const char* const what = machine->roms[machine->driveRom].what;
		unload();
		arqLoadError(environ_cb, logger, "arqCMDR", "%s isn't in the system folder, and a game on disk needs it", what);
		return false;
	}
	if (onDisk && arqDiskKind(firstDisk) == ARQ_DISK_SECTORS && machine != &machineC128) {
		unload();
		arqLoadError(environ_cb, logger, "arqCMDR", "%s", "this is a 1581's disk, which only the C128 has a drive for: set Computer to C128");
		return false;
	}
	const char* wrong = "the game couldn't be read";
	evenHalves(onTape ? tapesIn() : NULL);
	if (!machine->open(&g, &wrong)) {
		unload();
		arqLoadError(environ_cb, logger, "arqCMDR", "%s", wrong);
		return false;
	}
	if (!machine->runs()) {
		unsigned missing = 0;
		while (missing + 1 < machine->romCount && (roms[missing] || !machine->roms[missing].needed)) {
			missing++;
		}
		const char* const what = machine->roms[missing].what;
		unload();
		arqLoadError(environ_cb, logger, "arqCMDR", "%s isn't in the system folder, and this game needs it", what);
		return false;
	}
	loaderHertz = onDisk && machine == &machineC64 ? c64LoaderHertz(firstDisk) : 0;
	setVideo();
	machine->power();
	loaded = true;
	readOptions();
	setShown();
	giveDescriptors();
	if (logger) {
		logger(RETRO_LOG_INFO, "arqCMDR: %s, %s, %s\n", machine->name, onTape ? "tape" : onDisk ? "disk" : disksIs(gamePath, PROGRAMS) ? "program" : "cartridge", retro_get_region() == RETRO_REGION_PAL ? "50 Hz" : "60 Hz");
	}
	return true;
}

bool retro_load_game_special(unsigned type, const struct retro_game_info* info, size_t num) {
	(void) type, (void) info, (void) num;
	return false;
}

void retro_unload_game(void) {
	unload();
}

void retro_reset(void) {
	bool const was = machine->pal();
	double const hz = machine->frameHz();
	setVideo();
	machine->power();
	readOptions();
	if (machine->pal() != was || machine->frameHz() != hz) {
		setShown();
		struct retro_system_av_info info;
		retro_get_system_av_info(&info);
		environ_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &info);
	}
}

// --- Save states: the machine's own, the keyboard's on the screen, which tape is in, and with a disk the drive's and what's written

enum { STATE_VERSION = 1, STATE_HEAD = 8 };

// (Where the drive's starts)
static size_t stateDrive(void) { return STATE_HEAD + machine->stateSize + OSK_STATE_SIZE + 1; }

// A state of another computer's has another version
static uint8_t stateVersion(void) {
	unsigned n = 0;
	while (n + 1 < MACHINES && machines[n] != machine) {
		n++;
	}
	return (uint8_t) (STATE_VERSION + 16 * n);
}

size_t retro_serialize_size(void) {
	// (A cartridge that keeps something is never there with a disk)
	return loaded ? stateDrive() + (onDisk ? machine->driveSize + disksStateSize() : c64.cart.keep ? keepStateSize(c64.cart.keep) : 0) : 0;
}

bool retro_serialize(void* data, size_t size) {
	if (!loaded || size < retro_serialize_size()) {
		return false;
	}
	takeSave();
	uint8_t* const out = data;
	uint32_t const length = (uint32_t) machine->stateSize;
	// (What's half written stays so, here and in the state: a write put on the disk in two parts isn't quite the same)
	memcpy(out, "CMDR", 4);
	out[4] = stateVersion(), out[5] = (uint8_t) length, out[6] = (uint8_t) (length >> 8), out[7] = (uint8_t) (length >> 16);
	memcpy(out + STATE_HEAD, machine->state, length);
	oskSave(out + STATE_HEAD + length);
	out[STATE_HEAD + length + OSK_STATE_SIZE] = tapesSave();
	if (onDisk) {
		memcpy(out + stateDrive(), machine->drive, machine->driveSize);
		return disksSave(out + stateDrive() + machine->driveSize);
	}
	if (c64.cart.keep) {
		keepStateSave(c64.cart.keep, out + stateDrive());
	}
	return true;
}

bool retro_unserialize(const void* data, size_t size) {
	takeSave();
	const uint8_t* const in = data;
	uint32_t const length = (uint32_t) machine->stateSize;
	if (onDisk) {
		machine->driveFlush();  // (what's half written goes to the disk as it was, not to the state's)
	}
	if (!loaded || size < retro_serialize_size() || memcmp(in, "CMDR", 4) || in[4] != stateVersion() ||
		(in[5] | (uint32_t) in[6] << 8 | (uint32_t) in[7] << 16) != length || !tapesLoad(in[STATE_HEAD + length + OSK_STATE_SIZE]) ||
		(onDisk && !disksLoad(in + stateDrive() + machine->driveSize, disksStateSize()))) {
		return false;
	}
	uint8_t const model = machine->sid ? machine->sid->model : 0, muted = machine->sid ? machine->sid->muted : 0;
	memcpy(machine->state, in + STATE_HEAD, length);
	if (machine->sid) {
		machine->sid->model = model, machine->sid->muted = muted;  // (the options' own)
	}
	if (onDisk) {
		memcpy(machine->drive, in + stateDrive(), machine->driveSize);
	}
	if (c64.cart.keep) {
		keepStateLoad(c64.cart.keep, in + stateDrive());
	}
	machine->loaded();
	oskLoad(in + STATE_HEAD + length, OSK_STATE_SIZE);
	return true;
}

void* retro_get_memory_data(unsigned id) {
	size_t size;
	if (loaded && id == RETRO_MEMORY_SAVE_RAM && c64.cart.keep) {
		return keepSave(c64.cart.keep, &size);
	}
	return loaded && id == RETRO_MEMORY_SYSTEM_RAM ? machine->ram : NULL;
}

size_t retro_get_memory_size(unsigned id) {
	size_t size = 0;
	if (loaded && id == RETRO_MEMORY_SAVE_RAM && c64.cart.keep) {
		keepSave(c64.cart.keep, &size);
		return size;
	}
	return loaded && id == RETRO_MEMORY_SYSTEM_RAM ? machine->ramSize : 0;
}
