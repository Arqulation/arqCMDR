# What our system ROMs have to do

The specification that docs/ROMS.md asks for. The ROMs are written from this and the guide alone. "PRG" is the Commodore 64
Programmer's Reference Guide, with the section's name. "Seen" is an address the guide doesn't give, found in the source of
programs that call it, with how many of the hardware test programs do.

## The three files

| File | Size | Seen by the CPU at |
|---|---|---|
| kernal | 8192 | E000 |
| basic | 8192 | A000 |
| chars | 4096 | D000: capitals with graphics, then their reverses, then small letters with capitals, then their reverses |

The BASIC interpreter may use both files' space, but nothing may need more. PRG "Commodore 64 fundamental memory map".

## Start (PRG, "KERNAL power-up activities")

1. FFFC gives the start. Stack pointer reset, decimal mode off, interrupts off.
2. A cartridge is one with C3 C2 CD 38 30 at 8004 (PRG, the autostart cartridge's description). If there, jump through 8000
   before anything else is set up; NMI's cartridge entry is through 8002.
3. The CIAs, SID and processor port set; a 60 Hz timer interrupt from CIA 1's timer A, on PAL and NTSC machines alike.
4. RAM tested without harm from 0300 up to the first place that isn't RAM. Bottom of memory 0800, screen 0400.
5. The vectors at 0314 to 0333 set, the screen cleared, the editor's variables reset, then through A000 into BASIC. A002 is
   BASIC's warm start.
6. The first screen is our own words. It must say how many BASIC bytes are free, and end with READY. on a line of its own.

## The calls (PRG, "User callable KERNAL routines")

Every entry in the guide's table from FF81 to FFF3, at its address, with its registers in and out, its errors and its
"registers affected": what the guide says is kept must be kept. The calls the table shows as going through a vector at
0314 to 0333 must do so, since programs replace those.

## Variables (PRG, "Commodore 64 memory map")

Every variable the guide names in pages 0, 2 and 3 is at its address with its meaning, where programs can use it. At least:
the processor port; BASIC's pointers from 2B to 38; ST at 90; the clock at A0 to A2; the file's number, device, name and
addresses from AC to BC; the key held at C5 and CB; the keys waiting at C6 and 0277; reverse at C7; the cursor from CC to D6;
the line links; the color at 0286; the screen's page at 0288; the longest key queue at 0289; repeat at 028A; the shift keys at
028D; the PAL or NTSC flag at 02A6; the tape buffer at 033C.

## Interrupts

- FFFE keeps A, then X, then Y on the stack, tells BRK from IRQ, and goes through 0316 or 0314. Programs that take over 0314
  rely on that order.
- The default IRQ: the clock, the cursor's blinking, the tape motor's switch, the keyboard, then CIA 1's flags read, the
  registers back and RTI.
- FFFA goes through 0318. RESTORE with RUN/STOP held is the warm start.

## Addresses programs use that the guide doesn't give

| Address | Seen | What the program needs there |
|---|---|---|
| EA31 | 29 | The default IRQ's whole work, reached by JMP with A, X and Y on the stack |
| EA81 | 86 | Only its end: Y, X and A back from the stack, then RTI |
| AB1E | 27 | Prints the text at A (low) and Y (high), up to a 0 byte |
| BDCD | 22 | Prints the number in X (low) and A (high) in decimal |
| FDA3 | 15 | Sets the CIAs and the timer interrupt as at the start |
| E518 | 15 | Sets the VIC-II and the screen editor as at the start, and clears the screen |
| E544 | 3 | Clears the screen |
| FD15 | 4 | Sets the vectors at 0314 to 0333 as at the start |
| A474 | 4 | Back to BASIC's READY. |

More will be added as programs are seen to need them. Fixed addresses come first in the layout; everything else goes around
them. A routine longer than its gap is a JMP there.

## Tape

LOAD, and the header, data and end-of-tape blocks of the standard tape format, each held twice, with their check bytes.

The guide has no pulse lengths. These were measured from ordinary tapes' .tap files, whose every byte and check byte
decodes with them. A pulse is the time from one falling edge at the port to the next, in cycles of a PAL machine:

| Pulse | Cycles | Read as this between |
|---|---|---|
| Short (S) | 384 | up to 456 |
| Medium (M) | 528 | 456 to 608 |
| Long (L) | 688 | 608 to 900 |

- A byte is 20 pulses: L M, then its eight bits from the lowest, then a bit that makes the number of 1s odd. A 0 is S M and
  a 1 is M S.
- A block is held twice. Each copy is nine countdown bytes, 89 to 81 (hex) in the first copy and 09 to 01 in the second,
  then the data, then a byte that is all the data bytes exclusive-ored together. After it comes one L, then shorts.
- Before the first copy there are 27,136 shorts for a header, 5,376 for the data after it. Between the copies there is the L
  and 80 shorts; after the second copy the L and 79 shorts. Then silence: about 320,000 cycles after a header.
- A header block's data is 192 bytes, the first of them its kind: 1 for a program that can move, 3 for one that can't.
- Real tapes run a few percent fast or slow, and change speed as they play, so a loader has to follow the leader's own speed.

## BASIC (PRG, chapters 1 and 2, and appendices)

- Every statement, function and operator of the guide, with its abbreviations and error messages. The messages are the
  guide's words, since programs and players know them.
- A program is stored from 0801: a link, the line number, the line with its keywords as one byte each, a 0; two 0s end it.
  The keyword's byte is in the guide's table. Programs are loaded already in this form, so it has to be exact.
- Numbers, strings, arrays and variables are stored as the guide shows them.
- SYS takes A, X, Y and P from 030C to 030F and puts them back there (PRG memory map).

## The characters

Drawn anew. The codes and their order are the guide's screen display codes. Graphics that join with their neighbors have to
reach the same edges at the same dots, or pictures made of them come apart: lines are two dots wide.

## For the emulator

- Besides the three files, a list of symbols, with `ready_wait` and `ready_wait_end`: the loop where the editor waits for a key.
  The emulator types a LOAD there.
