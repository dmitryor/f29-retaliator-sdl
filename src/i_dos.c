// i_dos.c: What the game needs from the operating system (i_dos.h). In order:
// the display card and the end of the program, the command line, text output,
// and the game's files.

#include "i_dos.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "i_host.h"
#include "i_machine.h"
#include "resource.h"
#include "i_video.h"
#include "i_vga.h"

PlatformState g_platform;

static uint8_t g_select_ega;
static int g_argc;
static char **g_argv;

void PlatformSelectEga(uint8_t ega) {
  g_select_ega = ega;
}

// The original looks for the display card here (DetectVideoHW, d5ca), and
// what it finds decides how the game draws.
enum PlatformStatus PlatformInitialize(void) {
  g_platform.VideoDetectResult = g_select_ega ? kVideoModeEga : kVideoModeVga;
  VgaReset(g_select_ega ? kVgaCardEga : kVgaCardVga);
  MachineService();
  return kPlatformOk;
}

void PlatformRestore(void) {
}

uint8_t PlatformEnvironmentIsRestored(void) {
  return 1;
}

void FloppyMotorOff(void) {
}

void PlatformSetVideoMode(uint8_t mode) {
  (void)mode;
  VgaReset(g_select_ega ? kVgaCardEga : kVgaCardVga);
}

// What is wrong with the game files, or empty (LoadResourceFiles).
static char g_resource_problem[1400];

// The game ends this way if it cannot load something before the title is up
// (ShutdownAndExit, a_main.c). The original does so without a word. Here the
// reason is mostly that the game files are not where they are looked for, so
// the user is told.
void PlatformExit(uint8_t code) {
  if (g_resource_problem[0] != '\0') {
    char text[1700];

    snprintf(text, sizeof(text),
             "%s\n\n"
             "Copy RETAL.00 and RETAL.01 from your F29 Retaliator disks into "
             "the directory the game is started in, or name the directory "
             "that holds them on the command line.",
             g_resource_problem);
    HostReportError(text);
  }
  HostExit(code);
}

const char *HostTakeOption(HostOptions *options, const char *name) {
  size_t length = strlen(name);
  int index;

  for (index = 1; index < options->argc; ++index) {
    const char *argument = options->argv[index];

    if (strncmp(argument, name, length) == 0 &&
        (argument[length] == '\0' || argument[length] == '=')) {
      const char *value =
          argument[length] == '=' ? argument + length + 1 : argument + length;

      memmove(&options->argv[index], &options->argv[index + 1],
              (size_t)(options->argc - index) * sizeof(options->argv[0]));
      --options->argc;
      return value;
    }
  }
  return 0;
}

enum {
  kHelpCapacity = 1500
};

// Writes the help text to `text`, which has room for kHelpCapacity characters,
// after what is there already.
static void AppendHelp(char *text) {
  size_t used = strlen(text);

  snprintf(text + used, kHelpCapacity - used,
           "Usage: retal [OPTION...] [DIRECTORY]\n\n"
           "DIRECTORY has RETAL.00 and RETAL.01.\n\n"
           "  /S              skip the title\n"
           "  /T              the title only\n"
           "  /Z              start in a Zulu Alert flight\n"
           "  /N              no collisions\n"
           "  /E              an EGA card (title and menus only)\n"
           "  --sound=adlib   music on an AdLib (normal)\n"
           "  --sound=speaker the PC speaker only\n"
           "  --sound=none    no sound\n"
           "%s\n"
           "README.md has the switches for tests.",
           HostUsage());
}

uint8_t HostShowHelp(int argc, char **argv) {
  int index;

  for (index = 1; index < argc; ++index) {
    if (strcmp(argv[index], "--help") == 0) {
      char text[kHelpCapacity] = "";

      AppendHelp(text);
      DosPuts(text);
      return 1;
    }
  }
  return 0;
}

void DosCheckOptions(int argc, char **argv) {
  int index;

  for (index = 1; index < argc; ++index) {
    if (strncmp(argv[index], "--", 2) == 0) {
      char text[kHelpCapacity];

      snprintf(text, sizeof(text), "There is no option %.100s.\n\n",
               argv[index]);
      AppendHelp(text);
      HostReportError(text);
      HostExit(2);
    }
  }
}

void DosSetArguments(int argc, char **argv) {
  g_argc = argc;
  g_argv = argv;
}

void DosReadCommandLine(DosCommandLine *command_line) {
  int index;

  command_line->count = 0;
  for (index = 1;
       index < g_argc && command_line->count < kDosCommandArgumentCapacity;
       ++index) {
    command_line->arguments[command_line->count++] = g_argv[index];
  }
}

uint16_t DosParseUnsigned(const char *text) {
  uint16_t value = 0;

  while (*text >= '0' && *text <= '9') {
    value = (uint16_t)(value * 10 + (uint16_t)(*text - '0'));
    ++text;
  }
  return value;
}

void DosPuts(const char *text) {
  fputs(text, stdout);
  fputc('\n', stdout);
  fflush(stdout);
}

// The directory from ResourceIoSetRoot, and whether there is one.
static char g_root[kDosPathCapacity];
static uint8_t g_root_set;

void ResourceIoSetRoot(const char *root) {
  size_t length = strlen(root);

  // Leaves room for a slash and the name of a file.
  if (length + 16 >= sizeof(g_root)) {
    length = 0;
  }
  memcpy(g_root, root, length);
  g_root[length] = '\0';
  g_root_set = 1;
}

// Opens `name` in `directory`, as it is or else in lower case. An empty
// directory is the current one. Stores the path in `opened` unless that is 0.
static FILE *OpenIn(const char *directory, const char *name, const char *mode,
                    char *opened) {
  char path[kDosPathCapacity];
  size_t length = strlen(directory);
  size_t index;
  FILE *file;

  if (length + strlen(name) + 2 >= sizeof(path)) {
    return 0;
  }
  memcpy(path, directory, length);
  if (length != 0 && path[length - 1] != '/' && path[length - 1] != '\\') {
    path[length++] = '/';
  }
  strcpy(path + length, name);
  file = fopen(path, mode);
  if (file == 0) {
    for (index = length; path[index] != '\0'; ++index) {
      path[index] = (char)tolower((unsigned char)path[index]);
    }
    file = fopen(path, mode);
  }
  if (file != 0 && opened != 0) {
    memcpy(opened, path, strlen(path) + 1);
  }
  return file;
}

FILE *DosOpenGameFileAt(const char *name, const char *mode, char *path) {
  const char *original;
  FILE *file;

  if (g_root_set) {
    return OpenIn(g_root, name, mode, path);
  }
  file = OpenIn("", name, mode, path);
  original = getenv("RETAL_ORIGINAL");
  if (file == 0 && original != 0) {
    file = OpenIn(original, name, mode, path);
  }
  return file;
}

FILE *DosOpenGameFile(const char *name, const char *mode) {
  return DosOpenGameFileAt(name, mode, 0);
}

// One of the two resource files, in memory. Once both are there a load cannot
// fail any more, so the game never asks for its disk.
typedef struct ResourceFile {
  uint8_t *bytes;
  uint32_t size;
} ResourceFile;

enum ResourceFilesState {
  kResourceFilesUnread = 0,
  kResourceFilesRead = 1,
  kResourceFilesFailed = 2
};

static ResourceFile g_resource_files[2];
static uint8_t g_resource_files_state;

// Returns how long resource file `file_id` has to be: the largest offset in
// its table of contents (ResourceLocators), which is that of the entry after
// the last resource.
static uint32_t CatalogueEnd(uint16_t file_id) {
  const uint8_t *entry = ResourceLocators[file_id];
  uint32_t end = 0;
  uint16_t index;

  for (index = 0; index < RESOURCE_LOCATOR_MAX_ENTRY_COUNT; ++index) {
    uint32_t offset = (uint32_t)entry[0] | ((uint32_t)entry[1] << 8) |
                      ((uint32_t)entry[2] << 16);

    if (offset > end) {
      end = offset;
    }
    entry += RESOURCE_LOCATOR_ENTRY_SIZE;
  }
  return end;
}

// Notes that the file `name` is not there, and where it was looked for.
static void ReportMissingFile(const char *name) {
  const char *first = "the current directory";
  const char *second = getenv("RETAL_ORIGINAL");

  if (g_root_set) {
    first = g_root[0] != '\0' ? g_root : first;
    second = 0;
  }
  snprintf(g_resource_problem, sizeof(g_resource_problem),
           "The game file %s was not found in %s%s%.200s.", name, first,
           second != 0 ? " or in " : "", second != 0 ? second : "");
}

// Reads the whole file `name` into `file`. Returns 0 if it worked. If not, it
// returns 1 and stores the reason in g_resource_problem.
static uint8_t ReadResourceFile(const char *name, ResourceFile *file) {
  enum {
    kChunk = 0x10000
  };
  FILE *handle = DosOpenGameFile(name, "rb");
  uint32_t capacity = 0;
  uint8_t failed = 0;

  if (handle == 0) {
    ReportMissingFile(name);
    return 1;
  }
  for (;;) {
    size_t got;

    if (file->size == capacity) {
      uint8_t *grown = realloc(file->bytes, capacity + kChunk);

      if (grown == 0) {
        failed = 1;
        break;
      }
      file->bytes = grown;
      capacity += kChunk;
    }
    got = fread(file->bytes + file->size, 1, capacity - file->size, handle);
    file->size += (uint32_t)got;
    if (got == 0) {
      break;
    }
  }
  if (failed || ferror(handle)) {
    snprintf(g_resource_problem, sizeof(g_resource_problem),
             "The game file %s could not be read.", name);
    fclose(handle);
    return 1;
  }
  fclose(handle);
  return 0;
}

// Reads both files and checks that they are long enough. Returns as
// ReadResourceFile does.
static uint8_t LoadResourceFiles(void) {
  static const char *const kNames[2] = {"RETAL.00", "RETAL.01"};
  uint16_t file_id;

  for (file_id = 0; file_id < 2; ++file_id) {
    ResourceFile *file = &g_resource_files[file_id];
    uint32_t needed = CatalogueEnd(file_id);

    if (ReadResourceFile(kNames[file_id], file) != 0) {
      return 1;
    }
    if (file->size < needed) {
      snprintf(g_resource_problem, sizeof(g_resource_problem),
               "The game file %s is incomplete: it has %lu bytes, and the "
               "game reads %lu.",
               kNames[file_id], (unsigned long)file->size,
               (unsigned long)needed);
      return 1;
    }
  }
  return 0;
}

// asm: LoadResourceFromFile d22e..d27f
// gap d22e..d27f: the first load reads both files whole, and every load
//   after that reads memory. The original keeps one of the files open, and
//   seeks and reads each time.
// deliberate D024 d22e..d27f: the original finds the files only in \RETAL on
//   the current drive (ResourcePath, d395). doc/sdl-port.md, "Differences
//   from the original", has the places searched here.
uint8_t ResourceIoRead(uint8_t file_id, uint32_t offset, uint8_t *buffer,
                       uint16_t length) {
  const ResourceFile *file = &g_resource_files[file_id];

  if (g_resource_files_state == kResourceFilesUnread) {
    g_resource_files_state =
        LoadResourceFiles() == 0 ? kResourceFilesRead : kResourceFilesFailed;
  }
  if (g_resource_files_state != kResourceFilesRead || offset > file->size ||
      length > file->size - offset) {
    return 1;
  }
  memcpy(buffer, file->bytes + offset, length);
  return 0;
}

void ResourceIoClose(void) {
}
