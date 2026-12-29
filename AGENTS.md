# Agent guide

Instructions for coding agents. `README.md` has the options, the keys and the
hashes of the game files, and `doc/sdl-port.md` explains how the port works.

## Building for a user

1. Find out the system and which tools are there. Ask before you install
   anything.
2. Build with a preset:

   | System | Preset | Needs |
   |---|---|---|
   | Linux with an SDL3 package, macOS | `default` | a C compiler, CMake 3.21+, SDL3 |
   | Windows with Visual Studio, older Linux | `fetch-sdl3` | the same without SDL3, and Git |
   | Tests only, no window | `headless` | a C compiler and CMake |

   ```bash
   cmake --preset default
   cmake --build --preset default --parallel
   ```

   The packages for each system are in `README.md`. **On Linux, install the
   packages listed there for `fetch-sdl3` before you configure.** Without them
   SDL3 builds, but the game has no window or no sound.

3. The programs are `build/retal` and `build/retal-headless`, or
   `build\Release\retal.exe` and `build\Release\retal-headless.exe` with Visual
   Studio.

With MSYS2 (UCRT64) instead of Visual Studio, install its `gcc`, `cmake` and
`ninja` packages. CI does not cover this build:

```bash
cmake -S . -B build-mingw -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DRETAL_FETCH_SDL3=ON -DCMAKE_EXE_LINKER_FLAGS=-static
cmake --build build-mingw --parallel
```

## Game files

The program needs `RETAL.00` and `RETAL.01` of the DOS version.

- **Ask the user where their copy is.** If they have none, point them to the
  store page in `README.md`. Do not search the web for the files, and do not
  download them.
- Compare their MD5 hashes with those in `README.md`. With other files the
  program may start and then misbehave.
- Copy the files, or give their directory on the command line:
  `build/retal DIRECTORY`. Do not overwrite or delete an existing `RETAL.LOG`:
  it has the user's pilots.
- Never commit them, nor pictures or sounds made from them.

## Checking the build

Without the game files, this must end with status 1 and the message that
`RETAL.00` was not found:

```bash
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy build/retal
```

With them, this must print only lines that start with `ok`. It needs Python 3:

```bash
python3 tools/regress.py build/retal-headless DIRECTORY
```

`build/retal` opens a window and waits for keys, so leave it to the user, or use
`retal-headless`, which takes keys and saves pictures (`src/i_headless.c`).

## Changing the code

- **The original's defects are kept.** Do not correct what looks wrong in the
  rules of the game. `doc/sdl-port.md` has examples.
- **The many global variables and the missing boundary checks are intentional.**
  Do not replace the globals with parameters or context structures, and do not
  add checks of the game's data. `README.md`, "Studying the code", has the
  reasons.
- **Do not remove casts that look redundant.** The game depends on 16-bit
  arithmetic, and a new expression whose value can leave 16 bits needs a cast
  ("Arithmetic" in `doc/sdl-port.md`).
- Do not change the compiler options for `char`, overflow and aliasing in
  `CMakeLists.txt`.
- If hashes of `tools/regress.py` change, look at the pictures and find out why
  before you use `--update`.
- Run `python3 tools/format.py` after a change of the C source. It needs
  clang-format 18.1.3. `doc/c_style.md` has the rest of the style, comments
  included, and `src/README.md` says which module owns what.
- `CONTRIBUTING.md` says how a change gets into the project.
