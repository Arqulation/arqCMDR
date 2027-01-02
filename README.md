# arqCMDR

An emulator of Commodore's 8-bit computers, for ARM and x86 handhelds and desktops: a libretro core and a standalone
app. It has the Commodore 64, the VIC-20, the Commodore 128, the Plus/4, the C16 and the PET, with cartridges, tapes, disks and programs
(`docs/ROADMAP.md` has what's still to come).

Tapes are `.tap` files or recordings (`.wav`).

It picks the computer by the game: by its file, by what a tape says it was made for, or by the name of its folder (`c64`,
`vic20`, `c128`, `plus4`, `c16` or `pet`), which a disk needs unless it has two sides: those are the C128's. "Computer" (Core Options > System) says which one instead.

## System ROMs

These go in the system folder, or in `vice/C64`, `vice/VIC20`, `vice/C128`, `vice/PLUS4`, `vice/PET` and `vice/DRIVES` in it (or `data` for `vice`). They're known by their contents,
and none is built in. Only cartridges made for the Max Machine run without them.

| File | What it is |
|---|---|
| `basic-901226-01.bin` | BASIC, 8 KB |
| `kernal-901227-03.bin` | The KERNAL, 8 KB |
| `chargen-901225-01.bin` | The characters, 4 KB |
| `kernal-390852-01.bin` | The C64 Games System's KERNAL, 8 KB: its cartridges use it, and one won't start without it |
| `dos1541-325302-01+901229-05.bin` | The 1541 disk drive's DOS, for games on disk |
| `basic-901486-01.bin` | The VIC-20's BASIC, 8 KB |
| `kernal-901486-07.bin` | The VIC-20's KERNAL, 8 KB |
| `kernal-901486-06.bin` | The American VIC-20's KERNAL, 8 KB: without it the other is used for both |
| `chargen-901460-03.bin` | The VIC-20's characters, 4 KB |
| `basiclo-318018-04.bin`, `basichi-318019-04.bin` | The C128's BASIC, two files of 16 KB. It needs the C64's BASIC and KERNAL too |
| `kernal-318020-05.bin` | The C128's KERNAL, 16 KB |
| `characters.390059-01.bin` | The C128's characters, 8 KB |
| `dos1571-310654-05.bin` | The 1571 disk drive's DOS, 32 KB, for the C128's disks. Without it the C128 uses the 1541's, which reads one side |
| `dos1581-318045-02.bin` | The 1581 disk drive's DOS, 32 KB: `.d81` disks need it |
| `basic-318006-01.bin` | The Plus/4's and the C16's BASIC, 16 KB |
| `kernal-318004-05.bin` | Their KERNAL, 16 KB |
| `kernal-318005-05.bin` | The American Plus/4's KERNAL, 16 KB: without it the other is used for both |
| `3plus1-317053-01.bin`, `3plus1-317054-01.bin` | The Plus/4's own programs, two files of 16 KB. Games don't need them |
| `characters-2.901447-10.bin` | The PET's characters, 2 KB |
| `basic-2.901465-01-02.bin`, `edit-2-n.901447-24.bin`, `kernal-2.901465-03.bin` | The CBM 3032's BASIC 2, its editor and KERNAL: 8, 2 and 4 KB. Most PET games run with these |
| `basic-4.901465-23-20-21.bin`, `edit-4-40-n-60Hz.901499-01.bin`, `kernal-4.901465-22.bin` | The CBM 4032's BASIC 4, its editor and KERNAL: 12, 2 and 4 KB |
| `edit-4-80-b-60Hz.901474-03.bin` | The CBM 8032's editor, 2 KB, with the 4032's BASIC and KERNAL |
| `basic-1.901439-09-05-02-06.bin`, `edit-1-n.901439-03.bin`, `kernal-1.901439-04-07.bin` | The PET 2001's: 8, 2 and 4 KB |
| `dos2031-901484-03+05.bin` | The 2031 disk drive's DOS, 16 KB, for the PET's disks |

## VIC-20 cartridges

A cartridge's file ends in where it goes in memory, as `.a0` or `.60`, and an archive may have several that belong together. One
that doesn't start by itself is started with the SYS in its name, as `(SYS 32592)`. "VIC-20 Memory" (Core Options > System) adds
RAM; on Auto a program gets what it needs by where it loads.

## C128 cartridges

A cartridge for the C128's own mode is a `.crt`, or a plain ROM file (`.bin`) of up to 32 KB. Ones that switch between banks don't work yet.

## Plus/4 and C16

They run tapes, disks, programs, and cartridges of up to 32 KB: a `.crt`, or a plain ROM file (`.bin`) in the folder `plus4` or `c16`. A program that RUN doesn't start is started at the address in its name, as `[SYS5389]` or
`[G3000]`. In the folder `c16` a game gets 64 KB, which many of them want. The few that need the C16's own 16 KB run with "Computer" on "C16 with 16 KB".

## PET

It runs programs, tapes and disks. "PET Model" (Core Options > System) is the PET 2001, the CBM 3032, 4032 or 8032. Auto looks at the program, also at one on
tape: the 8032, with its 80 columns, for one that uses them, the 4032 for one that needs BASIC 4, and the 3032 for all others. The 8032 has the 8096's memory too. The ROMs may have VICE's short names instead (`basic2`,
`edit2g`, `kernal2` and so on).

A game that looks for a joystick gets one. In the others the D-pad presses the number keys, which go round the 5 as a stick does, and A presses SPACE. A disk starts
with the first program on it.

## Controls

Each controller is a joystick: the D-pad or the left stick, with A to fire. The left stick is a paddle instead in a game
that reads one all the time, and the mouse with Controller 1 on Mouse. If the stick does nothing in a game for joysticks,
set Controller 1 to Joystick. "Left Stick as D-Pad" (Core Options > Input) turns the stick off for joysticks.

Select opens the on-screen keyboard, and the other buttons press keys that the options choose. While it's open, each stick
moves over its half of the keyboard and L2 and R2 type; the D-pad and A do too. Y holds a key down, X is DEL and Start is
RETURN. On a touch screen, touch the keys. For a controller without sticks, set "Two-Thumb Typing" (Core Options > Input) to
Buttons.

Two taps on SHIFT, CTRL or the Commodore key hold it, and the next lets it go. R3 moves the keyboard to the picture's other
end, and so does the arrow in its corner on a touch screen. These options, under Input too, apply at once:

| Option | Values | Default |
|---|---|---|
| Keyboard Typing Buttons: which press the highlighted keys (Auto: L2 and R2, or L and R with "Two-Thumb Typing" on Buttons) | Auto, L and R, L2 and R2 | Auto |
| Keyboard Opacity: how much of the picture the keys hide | 10% to 100%, in steps of 10 | 50% |
| Keyboard Position: where on the picture it opens | Bottom, Top | Bottom |

## Building

```sh
git submodule update --init
cmake -B build && make -C build
```

This makes `arq_cmdr_libretro.so`. `-DARQ_CMDR_APP=ON` builds the app too.

## Testing

- `cmdrrun` runs a file without a screen, saves pictures and sound, and prints checksums of them
  (`tests/cmdrrun.c` lists what it can do).
- `coretest` drives the libretro core and checks that save states replay exactly.

## Licence

GPL-2.0-or-later. Arqulators lists its own parts' licences.
