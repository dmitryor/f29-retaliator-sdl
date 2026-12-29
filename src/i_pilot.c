// i_pilot.c: Reads and writes the pilot log (i_pilot.h).
//
// The game does not accept a log that is only half written, and all pilots
// would be lost with it. So a save writes a new file beside the old one and
// then renames it to take the old one's place. If the machine crashes in the
// middle, the old log is still there. The original writes over the old one.
//
// That is done here too if the log cannot be replaced: the file has a second
// name (a hard link), it belongs to another user, or its directory takes no
// new files.

// For realpath, fchown, fchmod and fsync, which are not part of standard C.
#if !defined(_WIN32)
#define _XOPEN_SOURCE 700
#endif

#include "i_pilot.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <io.h>
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "i_dos.h"

// Whether `path` starts at the root of a DOS disk. The menus look for the log
// in the game directory and then in \RETAL, the directory of an installed game.
// There is no such directory here, so the second try never finds anything.
static uint8_t IsDosRootPath(const char *path) {
  return path[0] == '\\';
}

void InstallCriticalErrorHandler(void) {
}

enum PilotLogIoStatus PilotLogReadDos(const char *path,
                                      uint8_t *transient_image,
                                      uint16_t length) {
  FILE *file = IsDosRootPath(path) ? 0 : DosOpenGameFile(path, "rb");
  size_t observed;

  if (file == 0) {
    return kPilotLogIoOpenFailed;
  }
  observed = fread(transient_image, 1, (size_t)length + 1, file);
  fclose(file);
  if (observed < length) {
    return kPilotLogIoShortFile;
  }
  return observed > length ? kPilotLogIoTrailingIgnored : kPilotLogIoOk;
}

// Returns the path of the file itself if `path` is a symbolic link, so that
// the file is replaced and the link stays. Returns 0 if there is none, and on
// Windows for any link. The caller frees the path.
static char *ResolvePath(const char *path) {
#if defined(_WIN32)
  DWORD attributes = GetFileAttributesA(path);

  if (attributes == INVALID_FILE_ATTRIBUTES ||
      (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
    return 0;
  }
  return _strdup(path);
#else
  return realpath(path, 0);
#endif
}

// Gives `fresh` the owner, the group and the permissions of `log`. Returns 0
// if it worked. It also fails if `log` has a second name, because that would
// go on standing for the old file. On Windows it does nothing, and the new
// file has the permissions that its directory gives.
static uint8_t CopyOwnership(FILE *log, FILE *fresh) {
#if defined(_WIN32)
  (void)log;
  (void)fresh;
  return 0;
#else
  struct stat status;

  return fstat(fileno(log), &status) != 0 || status.st_nlink != 1 ||
         fchown(fileno(fresh), status.st_uid, status.st_gid) != 0 ||
         fchmod(fileno(fresh), status.st_mode & 07777) != 0;
#endif
}

// Writes `image` to `fresh`, then whatever `log` has after that many bytes,
// and waits until it is all on the disk. Returns 0 if it worked.
static uint8_t WriteFresh(FILE *log, FILE *fresh, const uint8_t *image,
                          uint16_t length) {
  uint8_t tail[512];
  size_t got;

  fwrite(image, 1, length, fresh);
  if (fseek(log, length, SEEK_SET) != 0) {
    return 1;
  }
  while ((got = fread(tail, 1, sizeof(tail), log)) != 0) {
    fwrite(tail, 1, got, fresh);
  }
  if (ferror(log) || ferror(fresh) || fflush(fresh) != 0) {
    return 1;
  }
#if defined(_WIN32)
  return _commit(_fileno(fresh)) != 0;
#else
  return fsync(fileno(fresh)) != 0;
#endif
}

// Renames `from` to `to` and so replaces it. Returns 0 if it worked.
static uint8_t MoveOver(const char *from, const char *to) {
#if defined(_WIN32)
  return MoveFileExA(from, to,
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == 0;
#else
  return rename(from, to) != 0;
#endif
}

// Replaces the log at `path`, which is open as `log`, by one that starts with
// `image`. Closes `log`. Returns 0 if it worked, otherwise the old log is
// unchanged.
static uint8_t ReplaceLog(const char *path, FILE *log, const uint8_t *image,
                          uint16_t length) {
  static const char kSuffix[] = ".new";
  char *target = ResolvePath(path);
  char *fresh_path = target != 0 ? malloc(strlen(target) + sizeof(kSuffix)) : 0;
  FILE *fresh = 0;
  uint8_t failed = 1;

  if (fresh_path != 0) {
    strcpy(fresh_path, target);
    strcat(fresh_path, kSuffix);
    fresh = fopen(fresh_path, "wb");
  }
  if (fresh != 0) {
    failed = CopyOwnership(log, fresh) || WriteFresh(log, fresh, image, length);
    failed |= fclose(fresh) != 0;
  }
  // Close it before the rename. Windows does not replace an open file.
  fclose(log);
  if (fresh != 0) {
    failed = failed || MoveOver(fresh_path, target);
    if (failed) {
      remove(fresh_path);
    }
  }
  free(fresh_path);
  free(target);
  return failed;
}

enum PilotLogIoStatus PilotLogWriteDos(const char *path, const uint8_t *image,
                                       uint16_t length,
                                       uint16_t create_missing) {
  char opened[kDosPathCapacity];
  FILE *file;
  size_t observed;

  if (IsDosRootPath(path)) {
    return kPilotLogIoOpenFailed;
  }
  // Opened for writing although ReplaceLog only reads it, so that a log which
  // the player has made read-only is left alone.
  file = DosOpenGameFileAt(path, "r+b", opened);
  if (file != 0) {
    if (ReplaceLog(opened, file, image, length) == 0) {
      return kPilotLogIoOk;
    }
    file = fopen(opened, "r+b");
  } else {
    if (!create_missing) {
      return kPilotLogIoOpenFailed;
    }
    // Is it there after all, but cannot be written to? Then do not create one.
    // It would get the name in lower case or go to the other directory, where
    // the next load does not look.
    file = DosOpenGameFile(path, "rb");
    if (file != 0) {
      fclose(file);
      return kPilotLogIoWriteFailed;
    }
    file = DosOpenGameFile(path, "wb");
  }
  if (file == 0) {
    return kPilotLogIoWriteFailed;
  }
  observed = fwrite(image, 1, length, file);
  if (fclose(file) != 0) {
    return kPilotLogIoWriteFailed;
  }
  return observed != length ? kPilotLogIoDiskFull : kPilotLogIoOk;
}
