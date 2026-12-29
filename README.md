# f29-retaliator-sdl

A port of the **DOS version of F29 Retaliator** (Digital Image Design, 1990) to
modern Linux, macOS and Windows, using SDL3.

The game code is a C translation of the original DOS executable, module for
module and procedure for procedure, made from its disassembly. It was first
written as a DOS program,
[f29-retaliator-dos-c](https://github.com/dmitryor/f29-retaliator-dos-c).
The comments and the documents here call that program retal-c, and compare the
two. This version replaces its 16-bit DOS machinery. The PC that the game
expects (its clock, keyboard, sound hardware and display adapter) is emulated in
software, and the picture goes to a window.

**You need your own copy of the original game for DOS.** If you do not have it,
please [buy it on Steam](https://store.steampowered.com/app/1302270/F29_Retaliator/).
Its pictures, models, music and theatres of war are read from `RETAL.00` and
`RETAL.01`, which are not in this repository. You can
[check that you have the right files](#game-files).

## Quick start

1. Install a C compiler, CMake and SDL3:

   | System | Command |
   |---|---|
   | Debian 13+, Ubuntu 25.04+ | `sudo apt install build-essential cmake libsdl3-dev` |
   | Fedora | `sudo dnf install gcc cmake SDL3-devel` |
   | Arch | `sudo pacman -S base-devel cmake sdl3` |
   | macOS (Homebrew) | `brew install cmake sdl3` |
   | Windows | Visual Studio with C++, CMake and Git; the build fetches SDL3 |

2. Get the source, with `git clone` or as a ZIP file from GitHub, and build it in
   its directory:

   ```bash
   cmake --preset default
   cmake --build --preset default
   ```

   On Windows, use `fetch-sdl3` instead of `default` in both commands.

3. Copy your `RETAL.00` and `RETAL.01` (and `RETAL.LOG`, if you have a pilot
   log) into this directory and run:

   ```bash
   ./build/retal
   ```

   With Visual Studio, run `build\Release\retal.exe` from this directory.

   Git ignores those files here, so they stay out of commits. If the game
   cannot find them it says where it looked and exits with status 1.

## Game files

The recommended way to get these files is to buy the original game, which is sold
on [Steam](https://store.steampowered.com/app/1302270/F29_Retaliator/). That is
the DOS version, which this port needs, and the port is developed and tested
with its files:

| File | Bytes | MD5 |
|---|---:|---|
| `RETAL.00` | 239,200 | `d663514267971da6cbffd8ad6e838585` |
| `RETAL.01` | 359,172 | `0428285b4a2d49b532a3d5652643ac81` |

To get the MD5 hashes of your files, use `md5sum RETAL.00 RETAL.01` on Linux,
`md5 RETAL.00 RETAL.01` on macOS, or `certutil -hashfile RETAL.00 MD5` on
Windows, once for each file. The program checks only that the files are long
enough, so files of another release may load and then misbehave. Compare the
hashes before reporting a fault.

`RETAL.LOG`, the pilot log, is optional: the game makes one.

## Build options

The presets need CMake 3.21+; the build itself needs CMake 3.16+ and a C11
compiler (GCC, Clang or MSVC). Without presets:

```bash
cmake -S . -B build
cmake --build build --config Release
```

| Preset | Equivalent option | Builds |
|---|---|---|
| `default` | | `retal` and `retal-headless`, with an installed SDL3 |
| `fetch-sdl3` | `-DRETAL_FETCH_SDL3=ON` | the same, downloading and building SDL3 |
| `headless` | `-DRETAL_BUILD_SDL3=OFF` | `retal-headless` only; SDL3 is not needed |

`retal` is the game. `retal-headless` is the same game on a virtual clock
with no window, for scripted runs and tests.

Configuring stops with the install commands above if SDL3 is not found.
An SDL3 installed outside the system paths is found through CMake's
`CMAKE_PREFIX_PATH`.

`fetch-sdl3` is for systems with no SDL3 package (Windows, older Linux
releases). On Linux, SDL3 only gets the video and audio backends whose
headers are installed when it is built, so install those first or the game
has no window or no sound:

```bash
sudo apt install libx11-dev libxext-dev libxrandr-dev libxcursor-dev \
  libxi-dev libxss-dev libxtst-dev libwayland-dev libxkbcommon-dev \
  libegl1-mesa-dev libgl1-mesa-dev libasound2-dev libpulse-dev \
  libpipewire-0.3-dev
```

## Run

```bash
./build/retal
```

The game files and the pilot log are looked for in the directory named on the
command line, and nowhere else. Without one, the current directory is tried and
then `$RETAL_ORIGINAL`.

`--help` lists the main options. The game's own are a `/` or `-` and one letter:

| Switch | Effect |
|---|---|
| (none) | title sequence, then the main menu |
| `/S` | skip the title sequence |
| `/T` | title sequence only |
| `/Z` | straight into a Zulu Alert flight, without sound; the program ends with it |
| `/N` | no collisions, no hits by missiles, no crashes into the ground |
| `/E` | an EGA card instead of the VGA: for the title and the menus only, because a flight ends the program |
| `/M` | set the machine up and end, as a test |

These are for tests and measurements. All but `/X` start a Zulu Alert by
themselves, and `/1`, `/C`, `/P` and `/L` print a summary at the end. `/P` and
`/G` do not show the pictures that they draw:

| Switch | Effect |
|---|---|
| `/1` | one frame |
| `/C` | one frame with the cannon fired |
| `/P:n` | `n` frames of a fixed arc |
| `/A:n` | the same arc, to look at |
| `/G:n`, `/L:n` | `n` frames of the ordinary flight |
| `/X` | the grid of dots on the ground; it is on anyway, unless the pilot log has it off |

`retal` also takes these:

| Option | Effect |
|---|---|
| `--scale=N` | size of the window, times 320x240 (3 without it) |
| `--fullscreen` | start in full screen; Alt+Enter changes it at any time |
| `--square` | square pixels instead of the 4:3 picture of a monitor |
| `--mouse=off` | leave the mouse alone; normally the game gets it. Ctrl+F10 changes it at any time |

Both programs take `--sound=adlib` (the default: an AdLib card and the PC
speaker), `--sound=speaker` (no AdLib, as on a PC without a card) or
`--sound=none`. As in the original, music plays on the AdLib and the flight's
cues on the speaker.

### Initial pages

Press a key to leave the title. After it come:

1. **Pilot authorisation.** The game asks for a sector from the manual. Type one
   or two letters or digits and press Enter. Any answer will do, as in the
   version on Steam.
2. **Insert the disk with the log.** This comes only when there is no
   `RETAL.LOG`. Press Esc to go on with an empty one.
3. **Enrolment.** Type a name, press Enter, and answer Y to a new pilot. Later,
   Up and Down show the pilots in the log, and Enter takes the one shown.
4. **The main menu.** 6 is a Zulu Alert, a flight against 23 fighters. 2 chooses
   the theatre of war and 7 leads to its missions: 1 chooses one there, and then
   6 accepts it.

**Save with Esc in the main menu.** Only this writes the pilot log. The first
time, the game asks for the correct disk: press Enter, because Esc there gives
up the save. The question QUIT TO DOS? comes after the save, so N goes on
playing with the log saved. Closing the window ends the game at once and saves
nothing.

### Takeoff

A mission starts on the runway with the brakes on. **Release them with B before
you open the throttle.** At 70% thrust or more, the brakes damage the aircraft
and the flight ends.

### Keys in flight

| Key | Effect |
|---|---|
| Up, Down | nose down, nose up |
| Left, Right | roll; Ctrl with an arrow key turns faster |
| `=`, `-` | throttle by a little; `+` and `_` (with Shift) by a lot |
| Z | supercruise |
| B, F, G | wheel brakes, flaps, landing gear |
| A, L | autopilot, wings level |
| Enter, Shift+F1 to Shift+F10 | next weapon, or one directly |
| T | look for a target now; without one the game also looks by itself |
| Backspace | drop the target |
| Space | fire |
| C, V | chaff, flare |
| E, S | electronic countermeasures, stealth |
| 1, 2, 3 | next page of the left, middle and right display |
| R | radar range |
| H, M, I | HUD, displays, colour of the HUD |
| F1 to F4 | views ahead, back, left and right |
| F5, F10, F11 | ahead without a cockpit, ahead and back over a low panel |
| F6, F7, F8, F9 | from behind the aircraft, from the south, from the north, from above |
| F12 | from behind the last missile |
| 9, 0 | the same as F11 and F12 |
| PgUp, PgDn | nearer and farther, in the outside views |
| D, X | detail, grid of dots on the ground |
| `.` | damping of the controls |
| P | pause; P again blanks the screen, and any other key goes on |
| Q | all sounds, effects only, silence |
| J, K | joystick on and centred, joystick off |
| Esc | twice within 2.5 seconds to eject; once to end the flight, when stopped on a runway or under the parachute |

They are the original's, from `KeyActionTable` in [`src/a_fly.c`](src/a_fly.c).
The game follows your keyboard layout, so press the key that has the letter,
digit or sign on it. On a French keyboard, for example, A is the key marked A,
although a British keyboard has Q in that place. All keys without one of these
characters, such as the arrows, work by their place on the keyboard.

### Joystick and mouse

A connected gamepad is the original's joystick: the left stick is joystick A,
the right stick B, and the face buttons are A1, A2, B1 and B2. Without a gamepad
the first other joystick is used, such as a flight stick, with its first four
axes and buttons.

**Start the flight with a button of it.** The last page before a flight waits
for a key or a button, and only a button makes the joystick steer. In flight, J
turns it on. Press J too if you connect it after the game has started. With `/Z`
there is no such page, and the joystick steers from the start.

Only joystick A steers. The buttons act as keys: at first A1 and B1 fire, and
A2 and B2 are T. To give one another key, hold Alt during a flight, press the
key, and then the button. The choice is kept in the pilot log. Enter cannot be
chosen, because Alt+Enter changes to full screen.

The mouse steers too, and a movement of it has priority over the joystick and the
arrow keys. Its left button fires and its right one is T, and both can be
changed in the same way.

**Ctrl+F10 frees the mouse**, and gives it back to the game. While the game has
it, the pointer cannot leave the window. It is also free while another window is
in front. With `--mouse=off` the game does not take it.

### Headless operation

`retal-headless` takes `--keys=T:KEY,...`, `--hold=T:KEY:MS`,
`--shot=T:FILE.ppm`, `--shot-every=MS:PREFIX`, `--wav=FILE` and `--quit=T` (times in
milliseconds of emulated time); see `src/i_headless.c`.

## Studying the code

The source also shows how a flight simulator drew a 3-D world on the PCs of 1990,
without floating-point arithmetic or 3-D hardware. Good places to start:

| Technique | Where |
|---|---|
| Fixed-point arithmetic, sine tables and rotation matrices in 16-bit integers | [`src/m_math.h`](src/m_math.h) |
| Search trees that find the objects near the camera without visiting all of them | [`src/s_objects.h`](src/s_objects.h) |
| Drawing from far to near, levels of detail, clipping, and models stored as byte code | [`src/r_render3d.h`](src/r_render3d.h) |
| Filling polygons eight pixels at a time | [`src/v_span.h`](src/v_span.h) |
| Three display pages, with an instrument panel that is redrawn only where it has changed | [`src/v_video.h`](src/v_video.h) |

These are the original's methods. The port itself is not written for speed,
because the pixels go to an emulated display card.

How the game works, subsystem by subsystem, is described in
[`doc/game/`](https://github.com/dmitryor/f29-retaliator-dos-c/tree/main/doc/game) of the
DOS version.

Two properties of the game code go against modern programming rules, and both
are intentional:

- **It uses a great many global variables.** The original keeps its state at
  fixed addresses.
- **It trusts its data and checks few boundaries.** An index or an offset from
  the game's files is used as it is, as in the original.

Both follow the original, and they were crucial for the 16-bit DOS version that
this code comes from: passing the state through parameters and pointers, and
checking every access, would have made that program too large and too slow. They
are not defects. Please do not attempt to fix them.

For this reason, use only unaltered game files, and a pilot log that you trust.
A damaged or modified file can crash the program or make it misbehave.

## Layout

| Path | Contents |
|---|---|
| [`src/`](src/README.md) | the game and the emulated PC, in one directory; the prefix of a file's name gives its module |
| [`doc/sdl-port.md`](doc/sdl-port.md) | how the port works, and what differs from the original |
| [`doc/c_style.md`](doc/c_style.md) | the style of the source |
| [`tests/`](tests) | the hashes that `regress.py` compares with |
| [`tools/format.py`](tools/format.py) | the layout of the C source |
| [`tools/regress.py`](tools/regress.py) | the tests |
| [`AGENTS.md`](AGENTS.md) | instructions for coding agents that build or change the port |
| [`REVISION`](REVISION) | identifies the private commit that this release was made from |
| [`LICENSES/`](LICENSES) | the licence of `src/i_opl2.c` |

The prefixes in `src/` are `a_` for the application, `c_` campaign, `f_` front
end, `s_` simulation, `r_` and `v_` graphics, `m_` the core, and `i_` the
emulated PC and the hosts. `cockpit.c` and `resource.c` are modules of one file
and have no prefix.

## Verification

```bash
python3 tools/regress.py build/retal-headless .
```

checks the profile flights against the values retal-c's DOS image reports
(the 300-frame scripted flight's final pose depends on the flight model, AI,
collision, the random stream and call order), and screenshot and sound
hashes against `tests/characterization.txt`. It needs only `RETAL.00` and
`RETAL.01` in the directory. [`doc/sdl-port.md`](doc/sdl-port.md)
describes how the port works, and how it differs from the original.

## Status

Playable from the title sequence through the menus, campaign missions,
Zulu Alert and the debrief, with the original's music and sound effects.
Not yet implemented: the head-to-head serial link (no UART is fitted), and
MT-32 output (the driver's MPU-401 path is translated, but no MT-32 is
emulated).

## Development

The work is done in a private repository, and this one gets its releases, one
commit each. [`REVISION`](REVISION) has a hash that identifies the source of a
release to the maintainer. [`CONTRIBUTING.md`](CONTRIBUTING.md) says how changes
are taken. The tools used include Ghidra, in the early stages, and the AI
assistants Claude and GPT.

## Legal

This is an unofficial, non-commercial project to preserve the game, keep it
playable on modern computers, and show how 3-D games were programmed for the PCs
of its time. It is not affiliated with, authorized by or endorsed by Digital
Image Design, the game's publishers or any current rights holder. The name *F29
Retaliator* is used only to say which game this is. The game and all original
material remain the property of their owners.

This project does not replace the game. It needs the data files of your own
copy, and it does not supply them or help to find them.

The game code is a translation of the original DOS program. It contains that
program's texts, such as the menus and the mission briefings, its small font,
the line drawings of the cockpit, and its tables and scripts. None of the game's
data files is included, nor the pictures, models and music in them, and the port
does not run without those files.

This project's own code is under the MIT licence ([`LICENSE`](LICENSE)). That
licence covers nothing that belongs to the owners of the original game.

`src/i_opl2.c`, the AdLib's sound chip, is derived from
[Nuked OPL3](https://github.com/nukeykt/Nuked-OPL3) by Nuke.YKT and is under the
GNU LGPL, version 2.1 or later
([`LICENSES/LGPL-2.1.txt`](LICENSES/LGPL-2.1.txt)).

If you hold rights in the game and have a concern, please open an issue or
contact the maintainer through GitHub. You will get a prompt answer.
