// i_dos.h: What the game needs from the operating system: the start and the
// end of the program, the command line, text output, and the game's files.
#ifndef RETAL_I_DOS_H
#define RETAL_I_DOS_H

#include <stdint.h>
#include <stdio.h>

// How start-up went, which is also the program's exit code.
enum PlatformStatus {
  kPlatformOk = 0,
  kPlatformFileUnreadable = 1,    // a game file is missing or cannot be read
  kPlatformUnsupportedVideo = 1,  // the host could not be started
  kPlatformRestoreFailed = 2,     // the display or the menu failed
  kPlatformUnsupportedDos = 3     // not used: DOS older than 3.30
};

typedef struct PlatformState {
  uint16_t VideoDetectResult;  // the display card (enum VideoMode, i_video.h)
} PlatformState;

extern PlatformState g_platform;

// Fits the display card that PlatformSelectEga has chosen, or a VGA, and
// starts the emulated PC. Always returns kPlatformOk.
enum PlatformStatus PlatformInitialize(void);

// These do nothing here, and the second always returns 1. On a PC the game
// has to put back the video mode and the interrupts that it has changed.
void PlatformRestore(void);
uint8_t PlatformEnvironmentIsRestored(void);

// Does nothing here. On a PC the game stops the motors of the floppy drives
// once it has read what it needs.
void FloppyMotorOff(void);

// Puts the display card in the state after a change of video mode: a black
// screen. The mode is always 320x200 with 16 colours, whatever `mode` says.
void PlatformSetVideoMode(uint8_t mode);

// Chooses the display card of the emulated PC: an EGA if `ega` is nonzero,
// otherwise a VGA. Call this before PlatformInitialize.
void PlatformSelectEga(uint8_t ega);

// Ends the program with exit code `code`. If the game files could not be
// loaded, the user is told why first. Does not return.
_Noreturn void PlatformExit(uint8_t code);

enum {
  kDosCommandArgumentCapacity = 16
};  // more than these are ignored

// The arguments of the command line, without the program's name.
typedef struct DosCommandLine {
  uint8_t count;
  const char *arguments[kDosCommandArgumentCapacity];
} DosCommandLine;

// Ends the program with an error and the help text if an option is left in
// `argv` that starts with two dashes. Call this when the host and the machine
// have taken theirs.
void DosCheckOptions(int argc, char **argv);

// Stores main's argc and argv for DosReadCommandLine. They are not copied.
void DosSetArguments(int argc, char **argv);

void DosReadCommandLine(DosCommandLine *command_line);

// Reads an unsigned decimal number, up to the first character that is not a
// digit. No digits give 0, and a number above 65535 wraps.
uint16_t DosParseUnsigned(const char *text);

// Prints a string and a line end on standard output. Errors are ignored.
void DosPuts(const char *text);

// Sets the one directory in which the game's files are looked for: RETAL.00,
// RETAL.01 and the pilot log. Without this call they are looked for in the
// current directory and then in the one that the environment variable
// RETAL_ORIGINAL names. If `root` is longer than 1007 characters, the current
// directory is used.
void ResourceIoSetRoot(const char *root);

// Opens the game file `name` with a mode of fopen. Tries the name as it is
// and then in lower case. Returns 0 if neither can be opened.
FILE *DosOpenGameFile(const char *name, const char *mode);

enum {
  kDosPathCapacity = 1024
};

// The same, and stores the path of the file that it opened in `path`, which
// has kDosPathCapacity bytes or is 0.
FILE *DosOpenGameFileAt(const char *name, const char *mode, char *path);

// The game's art, maps, models and sound driver are in two files, RETAL.00
// and RETAL.01 (resource.h). The first ResourceIoRead reads both into memory,
// and everything after that comes from there. If a file is missing, cannot
// be read or is too short, every read fails and PlatformExit says why.

// Reads `length` bytes at `offset` of resource file `file_id`, 0 or 1. Returns
// 0 if it got them all.
uint8_t ResourceIoRead(uint8_t file_id, uint32_t offset, uint8_t *buffer,
                       uint16_t length);

// Does nothing here. On a PC it closes the resource file that is open.
void ResourceIoClose(void);

#endif  // RETAL_I_DOS_H
