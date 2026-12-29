// i_pilot.h: Reading and writing the pilot log, the file with the saved
// pilots. What is in the file is up to the caller.
#ifndef RETAL_I_PILOT_H
#define RETAL_I_PILOT_H

#include <stdint.h>

enum PilotLogIoStatus {
  kPilotLogIoOk = 0,
  kPilotLogIoTrailingIgnored,  // read: all there, but the file is longer
  kPilotLogIoOpenFailed,       // it cannot be opened; write: no such file
  kPilotLogIoShortFile,        // read: the file is shorter than `length`
  kPilotLogIoWriteFailed,      // write: some other failure
  kPilotLogIoDiskFull,         // write: not every byte fitted
  kPilotLogIoWriteProtected,   // not used: the disk is write-protected
  kPilotLogIoDiskMissing       // not used: no disk in the drive
};

// Does nothing here. On a PC it keeps DOS from stopping the game when there is
// a problem with a disk.
void InstallCriticalErrorHandler(void);

// Reads the first `length` bytes of the file at `path`. The buffer
// `transient_image` must have room for one more, which is asked for to find
// out whether the file goes on.
enum PilotLogIoStatus PilotLogReadDos(const char *path,
                                      uint8_t *transient_image,
                                      uint16_t length);

// Writes `length` bytes of `image` to the start of the file at `path`. What
// an existing file has after that stays there.
//
// A file that does not exist is created only if `create_missing` is nonzero.
// Otherwise the result is kPilotLogIoOpenFailed, and so it is for a file that
// is read-only. With `create_missing`, a file that is read-only or cannot be
// made gives kPilotLogIoWriteFailed. A path that starts with a backslash always
// gives kPilotLogIoOpenFailed (i_pilot.c).
//
// If the save is interrupted, the old file is still whole, except in the few
// cases where it cannot be replaced (i_pilot.c).
enum PilotLogIoStatus PilotLogWriteDos(const char *path, const uint8_t *image,
                                       uint16_t length,
                                       uint16_t create_missing);

#endif  // RETAL_I_PILOT_H
