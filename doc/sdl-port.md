# The SDL Port

f29-retaliator-sdl is the game code of the DOS version of F29 Retaliator, translated to C, running
on a small emulated PC. This document describes how the parts work together, what the port does
differently from the original, and what it leaves out. [`src/README.md`](../src/README.md) lists the
source files. How the game itself works is described in
[`doc/game/`](https://github.com/dmitryor/f29-retaliator-dos-c/tree/main/doc/game) of the DOS
version of this code, which the comments call retal-c.

## Architecture

The original is a 16-bit real-mode program that controls the whole machine: it installs its own
interrupt handlers, writes to the registers of the display card, and times itself by the PC's timer
chip. The port has three layers in its place:

```
game        a_ c_ f_ s_ r_ v_ m_    rules, menus, simulation, 3-D renderer;
            cockpit.c resource.c    the original's procedures in C
                 |
emulated PC      i_machine.c        clock, timer interrupt, display frames
                 i_vga.c i_video.c  display card and drawing routines
                 i_irq.c i_input.c  keyboard, mouse, joystick
                 i_audio.c i_opl2.c PC speaker and AdLib
                 i_dos.c i_pilot.c  command line, game files, pilot log
                 |
host             i_sdl3.c           window, sound and input through SDL3
                 i_headless.c       no window, virtual clock, for tests
```

- **The game** does not know that it runs on a modern system. It has the original's procedures,
  names and order of execution, and the goal is the same behaviour: rules, data, random numbers and
  pictures. The machine instructions are not reproduced.
- **The emulated PC** has only what the game uses. It is not a general emulator and does not execute
  8086 code.
- **The host** connects the emulated PC to the system. `src/i_host.h` has its interface: a clock, a
  wait, one picture, sound samples and input events. A new host needs only these. Outside the hosts,
  only `src/i_pilot.c` has code for a particular system, to replace the pilot log safely.

## Time and interrupts

On a PC the timer interrupts the game 500 times a second, wherever it is. Each interrupt moves the
sound effects on, and every fifth one is a tick of the game clock, which has 100 a second.

Nothing interrupts the game here. When it reads the clock, looks for input, waits for the display or
idles in a loop, `src/i_machine.c` runs the interrupts and display frames that have become due, in
the order of their times. Input is taken at the same points. The game therefore needs no locks, and
nothing it reads can change between two such calls.

Emulated time follows the host's clock. If the program was stopped for more than 100 ms, for example
while the computer was asleep, the rest of that time is dropped.

## Threads

SDL needs the main thread for the window, so the SDL program has two threads. The main thread
handles events and shows pictures. The game and the emulated PC run on the second one. Keys, mouse
movement and the joystick's state go to the game, and the newest picture comes back. Neither thread
waits for the other to finish anything, so the game and its sound continue while the window is
moved.

`retal-headless` has one thread and a clock that jumps ahead whenever the game waits. The same
options always give the same run.

## Display

The real adapter keeps the four bits of a pixel in four separate planes and has many registers. The
emulated one (`src/i_vga.c`) has one byte for each pixel, so a page of the game is a plain picture
320 pixels wide. `src/i_video.c` has the game's drawing routines. They read and write in the
original's order and leave the same pixels, but keep only the part of the adapter's state that the
game uses: the fill colour, which pixels and colour bits a write may change, and the eight pixels
last read.

At every emulated retrace, 70 a second on the VGA and 60 on the EGA, the card makes a picture. The
window shows the newest one whenever the real display refreshes. A 60 Hz display therefore skips
some pictures instead of tearing.

The game draws with 16 colours at 320x200. The window stretches this to 4:3, the shape of the
monitors of the time, unless `--square` is given.

## Sound

In the original, the sound driver is a separate 8086 program in the game's files, and it changes its
own code. `src/m_sfx.c` has its procedures in C. It works on the driver image loaded from the user's
files, so none of the driver's music or effects is in this repository. For every score and effect it
sends the same bytes to the same ports as the original driver does in an emulator.

Music plays on the AdLib, whose chip is in `src/i_opl2.c`, derived from Nuked OPL3. All sound
effects come from the PC speaker (`src/i_audio.c`). Two details of the speaker matter:

- The driver sets a new pitch up to 500 times a second. The timer chip takes it only when the
  current half of the wave has ended. Restarting the wave each time would silence or distort every
  low tone.
- The level of the speaker beside the music, and the three low-pass filters that stand for its small
  cone, follow DOSBox-X.

The SDL program keeps about 50 ms of sound ready. The clocks of the computer and of the sound device
never agree exactly, so it plays up to 1% faster or slower to keep that amount.

## Memory

The original has its pictures, models and objects in eight areas outside its ordinary data. Each is
an array of 64 KiB here (`src/m_segments.h`), in which a 16-bit offset names a place. The game's
data contains such offsets, and the code calculates with them, so they are not replaced by pointers:

- **Entities**, the objects of the world, have the original's layout and places. Their links are
  16-bit words (`EntityLink`), because the original compares them as numbers.
- **Models** are named by their offset, and 0 means none. Offset 0 is also a real address, so test
  the offset and never the pointer that `ModelDescriptorAt` returns.
- **`Entity.draw_fn`** is a code pointer in the original. Here it is a number that selects one of
  four draw routines.
- **The resource cache** follows the original's rules, but is an array as large as the memory that a
  PC with 640 KiB would leave.

## Arithmetic

The game depends on 16-bit integers that wrap. In the compiler that the C code was first written
for, Open Watcom, `int` has 16 bits. In a modern one it has 32, and the same expression can give
another result: `(obj_class - 0x52) <= 1`, with an unsigned 16-bit `obj_class`, is true only for
0x52 and 0x53 with a 16-bit `int`, but for every smaller class too with a 32-bit one.

Comparisons, divisions, right shifts, conversions to a wider type, tests for 0 and array indexes are
affected. Where a value could leave 16 bits, the code has a cast or a helper of `src/m_math.h`, such
as `SubI16`. **A cast that looks redundant is usually needed.** The maintainer checks these places
with a script before each release.

`char` is unsigned (`-funsigned-char`, or `/J`). With GCC and Clang, signed overflow is told to wrap
(`-fwrapv`). `CMakeLists.txt` sets these options.

A division that overflows raises an interrupt on a PC, and the original uses that to abandon the
model it is drawing. Here `Idiv32x16` finds the overflow and leaves the model with `longjmp`
(`src/r_render3d.c`).

## Differences from the original

| Subject | Original | This port |
|---|---|---|
| Speed | As many frames as the PC can draw, at most one for each retrace | The same rule, but a modern computer reaches the limit of 70 a second |
| Game files | Read from disk when needed, only from `\RETAL` | Read once at the start, from the directory given, the current one or `$RETAL_ORIGINAL` |
| Missing game file | The program ends, or asks for the disk | A message with the places searched, and exit status 1 |
| Pilot log | Written over the old one | Written beside the old one and then renamed, so an interrupted save loses nothing |
| Joystick | Measured through the game port | A gamepad or joystick, converted to the times that the game port would give |
| Keyboard layout | Always British, whatever keyboard is connected | Follows the user's layout for letters, digits and punctuation: on a French keyboard, the key marked A is A |
| Command line | No switches | Switches to skip pages, to test and to measure ([`README.md`](../README.md)) |

**The Pilot Authorisation page** asks for a sector from the manual. The version on Steam accepts any
answer, and this port does the same.

**The frame rate has an effect on the game.** Movement is scaled by the time that a frame took, but
missiles turn once in each frame. The number of frames therefore affects how a missile intercepts.
This is the original's rule, and the port draws more frames than the PCs of 1990 did.

There are also smaller differences:

- Every program that draws lines, such as the HUD's, is read up to its end mark. The original also
  reads the byte after it, which does nothing.
- The speed limits of the enemy fighters are the same for all of them. The original looks them up
  with a wrong index, which can reach bytes of its own code that change during a flight.
- For the player's collisions, the class of the aircraft comes from its model, as for all other
  objects. The original never sets that field for the player.

## Defects kept from the original

The original's defects are part of its behaviour, and comments in the code mark them. Examples:

- After a pause the sound is on, even if the player had switched it off (`src/a_fly.c`).
- An enemy fighter does not fire when due north lies between its nose and the player, because the
  angle between them is not taken the shorter way (`src/s_combat.c`).
- A wreck whose hit points are used up exactly is counted 6554 times in the score if it has 10 of
  them (`ApplyDamageStageCore`).
- When the queue of area damage is full, a mark is cleared in the wrong place, and the object
  dropped from the queue cannot be damaged for the rest of the flight (`QueueAreaDamage`).
- A fighter's patrol route shares its memory with a decoy, which overwrites the route when it is
  dropped (`src/s_combat.c`).

## Omissions

| Not included | What happens |
|---|---|
| Head to head | The emulated PC has no serial port, so the page reports COMM PORT ERROR! The rules of the match are translated |
| MT-32 | The driver's part for it is translated, but no MT-32 is emulated. The driver finds none and uses the AdLib |
| EGA in flight | `/E` gives an EGA for the title and the menus. A flight then ends the program |
| CGA, Tandy and PCjr | Their drawing routines are not translated |
| Serial, bus and InPort mice | Only the PS/2 mouse is there. The host's mouse takes its place |
| Opcode `0x58` of the music | It runs bytes of the score as 8086 code. No score uses it |

## Tests

`tools/regress.py` runs `retal-headless` through fixed scenarios and needs the user's own game
files.

- **Against the DOS version of this C code**, retal-c: three flights must end in the same state. The
  longest has 300 frames, and its final position and attitude agree only if the arithmetic, the
  order of the calls and the random numbers all do.
- **Against earlier versions of this port:** pictures and sound must have the hashes in
  `tests/characterization.txt`. They cover the title, the menus, two Zulu Alert flights, a mission
  with its debrief, and every view, display page and weapon key. GCC, Clang and a build with
  sanitizers give the same ones. These hashes show that a change or another compiler altered
  nothing. They do not prove that the port agrees with the original.

The sound effects were also compared with the original driver under DOSBox-X. Their spectra differ
by 2.5 dB on average. The original differs from itself by 2.6 dB between two CPU speeds.
