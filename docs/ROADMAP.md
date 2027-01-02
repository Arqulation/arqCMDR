# Roadmap

arqCMDR emulates Commodore's 8-bit computers. Each milestone is done when the test programs for its chips pass, or their
failures are listed here, and every game of its kind starts and answers the controller.

## 1. C64 cartridges and tapes

- [x] The 6510 (Arqulators' 6502) with its port, and the memory map the PLA makes
- [x] The VIC-II (new in Arqulators), a cycle at a time: PAL, NTSC and the first NTSC chip
- [x] The SID (new in Arqulators): 6581 and 8580
- [x] The two CIAs (Arqulators' 6526), the keyboard and the joysticks
- [x] Cartridge boards, by the .crt format's numbers
- [x] Tapes (.tap), loaded several times faster by default, and programs (.prg)
- [x] The on-screen keyboard, and keys on the pad's buttons
- [x] Save states
- [ ] The CPU, CIA, VIC-II and SID test programs
- [ ] Every cartridge in the set starts and answers input, those that use joystick port 1 by themselves: all but one that wants the first C64's KERNAL
- [ ] Every tape in the set loads: all but a few of the 1,613 do (the first side of each game). Six to look into: two stay white after the last block, two run into their own protection's trap, one starts with interrupts on, and one's loader draws its color bars before it reads the timer, so on some lines a 0 comes out as a 1 and it depends on when PLAY goes down whether it starts
- [x] The freezers' buttons, Magic Formel, the Expert, the Retro Replay and Nordic Replay
- [x] What games save in an EasyFlash or a GMod2, in the save file and in states
- [ ] The board left out for now: Pagefox
- [x] The C64GS by itself, and the Max Machine's cartridges at 60 Hz (they use nothing else a C64 doesn't have)
- [x] Paddles, the 1351 mouse and a joystick's second button
- [ ] The light guns and pens
- [x] Speed on the slowest handheld (an RK3566, one core): 2.2 to 3.3 times full speed in four disk games, their loading included. No other modes needed
- [x] Cheats, and .t64 archives

## 2. The 1541 and disks

- [x] The drive whole: its own 6502, two 6522s, the ROM the player has, and the head over the disk's surface. Its 46 test programs
  pass
- [x] .nib, .g64 and .d64, never written to: changes are kept beside the saves, and there's a blank disk to save on
- [x] Noise where nothing was written, which protections look for, also where a .nib heard something else the second time round
- [ ] Every game on disk starts
- [x] Speed on the slowest handheld while a disk loads: 3.2 times full speed (the drive's waiting costs next to nothing)
- [x] Repairs for exact dumps known to have lost something a protection checks, matched by a track's CRC, never by name
- [ ] A fast start for the games that still load correctly with it

## 3. VIC-20

- [x] The VIC (6560 and 6561; new in Arqulators), memory expansions and the 6522s: 67 of 67 test programs pass
- [x] Cartridges, one file or several, and those started with a SYS
- [x] Tapes
- [x] Disks, with the memory their first program needs
- [x] Every cartridge in the set starts at 50 and 60 Hz: 287 of 288, the other a bad dump
- [x] Every cartridge that starts answers the joystick, keys or paddles
- [x] Paddles, found by themselves in the games that read them all the time

## 4. C128, Plus/4 and C16, PET

- [x] The C128's own mode, its C64 mode and CP/M, with the Z80, the MMU, both screens and 2 MHz
- [x] The 1571 and the 1581, reading and writing
- [x] The C128's tapes and programs, and its disks started by themselves
- [x] The C128's cartridges, as files to open
- [ ] The 8563 where a program changes it in the middle of the picture
- [ ] Memory expansions
- [x] The Plus/4 and the C16: the TED, and their cartridges, tapes, programs and 1541 disks
- [ ] The 1551
- [x] The PET: the 2001, 3032, 4032 and 8032 (with the 8096's memory), programs, tapes and the 2031 disk drive
- [ ] A printer, and the PET's second tape deck
