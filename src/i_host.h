// i_host.h: What the emulated PC needs from the system it runs on, and what
// that system tells it.
//
// A "host" is the code for one kind of system: i_sdl3.c for a window with
// sound, i_headless.c for tests without either. It supplies a clock, a way to
// wait, a place for the pictures and the sound to go, and the keys, the mouse
// and the joystick. The game itself never sees it, only the PC that
// i_machine.c makes of it.
//
// The host also starts the game (GameMain), on whatever thread it likes: the
// headless host on the only one there is, the SDL host on a second one,
// because SDL wants the main thread for the window. The Host functions below
// are called on the game's thread, and the host has to call the Machine
// functions there too.
#ifndef RETAL_I_HOST_H
#define RETAL_I_HOST_H

#include <stdint.h>

// The arguments of the process. The host and the machine take out the options
// that are for them, and the rest is the game's command line.
typedef struct HostOptions {
  int argc;
  char **argv;
} HostOptions;

// Takes the first argument `name` or `name=value` out of `options` and
// returns its value, or "" if it has none. Returns 0 if there is no such
// argument. An option can be given more than once, so call this until it
// returns 0. No host has to supply this one, it is in i_dos.c.
const char *HostTakeOption(HostOptions *options, const char *name);

// If `argv` has --help, prints the help text and returns 1. The program then
// ends, so call this before anything is opened. It is in i_dos.c too.
uint8_t HostShowHelp(int argc, char **argv);

// The game itself. This is main of a_main.c, which CMakeLists.txt gives this
// name. Returns the exit code of the process.
int GameMain(int argc, char **argv);

// Returns the lines about the host's own options for the help text.
const char *HostUsage(void);

// Gets the host ready and takes its options out of `options`. Returns 0 if it
// worked.
int HostInitialize(HostOptions *options);

// Tells the host that the game is done with it. Called when the game has shut
// the machine down and again when the process ends, so it has to work twice.
void HostShutdown(void);

// Ends the game, and with it the process. `code` is its exit code. Does not
// return.
_Noreturn void HostExit(int code);

// Tells the user why the game is about to end. HostExit follows. `text` is
// plain text with an empty line between paragraphs.
void HostReportError(const char *text);

// Returns the time in nanoseconds, from a clock that never goes back.
uint64_t HostNowNs(void);

// Waits until about so much time has passed on that clock.
void HostSleepNs(uint64_t nanoseconds);

// Shows one picture of 320x200 pixels, each 0x00RRGGBB.
void HostPresent(const uint32_t *pixels);

// Plays `count` samples after those of the calls before: one channel, 16
// bits, kAudioRate (i_audio.h) a second.
void HostQueueAudio(const int16_t *samples, int count);

// Passes on what the user has done since the last call, with the Machine
// functions below. Returns 1 if that included a key.
uint8_t HostPollEvents(void);

// The rest is for the host to call.

// A key has been pressed (`down` 1) or released (0). `make_code` is its
// scancode as on the first PCs, 0x01..0x58. The arrow keys have the scancodes
// of the keypad keys with the same arrows, and the game cannot tell the two
// apart.
void MachineKey(uint8_t make_code, uint8_t down);

// The mouse has moved by `dx` to the right and `dy` down, in counts of the
// mouse, or its buttons have changed. `buttons` has those that are held: bit
// 0 left, bit 1 right.
void MachineMouse(int16_t dx, int16_t dy, uint8_t buttons);

// The state of the joystick. A PC can have two joysticks, A and B, with two
// axes and two buttons each:
//   axes_present  which axes there are: bit 0 A sideways, bit 1 A forward and
//                 back, bits 2 and 3 the same for B
//   axes          where each of them is, -32768..32767
//   buttons       those that are held: bits 0 and 1 of A, bits 2 and 3 of B
void MachineJoystick(uint8_t axes_present, const int16_t axes[4],
                     uint8_t buttons);

// The user wants to end the program. Does not return.
_Noreturn void MachineQuit(void);

#endif  // RETAL_I_HOST_H
