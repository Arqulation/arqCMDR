# Our own system ROMs

The C64 needs three ROMs: the KERNAL, BASIC and the characters. Commodore's are the player's to bring. These will be ours,
built in, so that games start without any files; the player's own are used whenever they're there.

## The rules

- Written from published descriptions of what the ROMs do, and from tests that call them and look at what comes back.
- Commodore's ROMs, and anyone's disassembly, listing or commented source of them, aren't read for this. Nor is the source of
  other replacements.
- Two sides that don't mix. One writes the specification and the tests: what each entry does, from the manuals, and what
  goes in and comes out of the real ROMs run as a sealed box. The other writes the ROMs from the specification alone, and
  hasn't seen a trace or a listing of Commodore's.
- The specification says where each statement comes from: a manual's page, or a test's name.
- The characters are drawn anew on the 8 by 8 grid. They keep the codes and the meaning of each, and not Commodore's dots.
- An address a program is seen to call or read, which no manual gives, goes in the specification as that address and what
  the program needs from it, found by watching the program and not the ROM.

## What it has to do, in order

1. Start: the vectors, the memory and the chips set as the manual says they are after reset, and an autostarting cartridge
   entered (Programmer's Reference Guide, "Commodore 64 fundamental memory map").
2. The documented calls at FF81 to FFF3, the vectors at 0314 to 0333, and the documented variables in pages 0 to 3.
3. The interrupt: the keyboard, the clock, the cursor.
4. The screen editor.
5. Cassette loading, and then the serial bus.
6. BASIC V2, from the guide's description of its statements, its number format and its stored programs. Most games on tape and
   disk need only SYS, POKE, LOAD, RUN and a little arithmetic.

## How it's checked

- Each call: the same inputs to both ROMs, and the documented outputs compared.
- Then the cartridges, tapes and programs, each with ours and with the player's.
