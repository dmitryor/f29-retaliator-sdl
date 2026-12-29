// i_headless.c: The host for tests (i_host.h). It has no window and no sound.
// Keys come from the command line, and pictures and sound go to files.
//
// It has a clock of its own, which stands still while the game works and
// jumps ahead whenever the machine waits. So the same options always give
// the same run, and it takes no longer than the work itself.
//
// The options, with all times in milliseconds of that clock:
//
//   --keys=T:KEY,T:KEY,...   press KEY at time T, for 60 ms
//   --hold=T:KEY:MS          press KEY at time T, for MS
//   --shot=T:FILE            write the first picture from time T on to FILE
//   --shot-every=MS:PREFIX   write a picture every MS, to PREFIX000000.ppm,
//                            PREFIX000001.ppm and so on
//   --quit=T                 end the run at time T
//   --wav=FILE               write the sound to FILE
//
// KEY is a name from kKeyNames, a letter, a digit, or x and a scancode in
// hexadecimal (x1c). Pictures are PPM files, which have no compression.

#include "i_host.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "i_audio.h"
#include "i_vga.h"

enum {
  kMaxEvents = 512,  // presses and releases; more are ignored
  kMaxShots = 64,    // --shot options; more are ignored
  kKeyHoldMs = 60
};

typedef struct KeyEvent {
  uint64_t at_ns;
  uint8_t code;
  uint8_t release;
} KeyEvent;

typedef struct Shot {
  uint64_t at_ns;
  char path[256];
  uint8_t done;
} Shot;

static uint64_t g_now_ns;  // the clock

// The keys, in the order of their times.
static KeyEvent g_events[kMaxEvents];
static int g_event_count;
static int g_next_event;

// --shot.
static Shot g_shots[kMaxShots];
static int g_shot_count;

// --shot-every.
static uint64_t g_shot_every_ns;  // 0 without the option
static uint64_t g_next_periodic_ns;
static unsigned g_periodic_index;
static char g_shot_prefix[256];

static uint64_t g_quit_ns;  // 0 to run until the game ends

// --wav.
static FILE *g_wav;
static uint32_t g_wav_samples;

typedef struct KeyName {
  const char *name;
  uint8_t code;
} KeyName;

// Scancodes by name. Keys that are on the keypad too have the scancode of
// that key (MachineKey, i_host.h).
static const KeyName kKeyNames[] = {
    {"esc", 0x01},       {"enter", 0x1c},     {"space", 0x39},
    {"tab", 0x0f},       {"backspace", 0x0e}, {"lshift", 0x2a},
    {"rshift", 0x36},    {"ctrl", 0x1d},      {"alt", 0x38},
    {"up", 0x48},        {"down", 0x50},      {"left", 0x4b},
    {"right", 0x4d},     {"kp8", 0x48},       {"kp2", 0x50},
    {"kp4", 0x4b},       {"kp6", 0x4d},       {"kp5", 0x4c},
    {"pgup", 0x49},      {"pgdn", 0x51},      {"home", 0x47},
    {"end", 0x4f},       {"ins", 0x52},       {"del", 0x53},
    {"f1", 0x3b},        {"f2", 0x3c},        {"f3", 0x3d},
    {"f4", 0x3e},        {"f5", 0x3f},        {"f6", 0x40},
    {"f7", 0x41},        {"f8", 0x42},        {"f9", 0x43},
    {"f10", 0x44},       {"minus", 0x0c},     {"equals", 0x0d},
    {"comma", 0x33},     {"period", 0x34},    {"slash", 0x35},
    {"semicolon", 0x27}, {"kpplus", 0x4e},    {"kpminus", 0x4a},
};

// The letters and their scancodes, row by row as on the keyboard.
static const char kLetters[] = "qwertyuiopasdfghjklzxcvbnm";
static const uint8_t kLetterCodes[] = {
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19,  // q to p
    0x1e, 0x1f, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26,        // a to l
    0x2c, 0x2d, 0x2e, 0x2f, 0x30, 0x31, 0x32};                   // z to m

// Finds the scancode of a KEY of the options. Returns 0 if there is none.
static int LookUpKey(const char *name, uint8_t *code) {
  size_t index;

  for (index = 0; index < sizeof(kKeyNames) / sizeof(kKeyNames[0]); ++index) {
    if (strcmp(name, kKeyNames[index].name) == 0) {
      *code = kKeyNames[index].code;
      return 1;
    }
  }
  if (name[0] != '\0' && name[1] == '\0') {
    const char *letter = strchr(kLetters, tolower((unsigned char)name[0]));

    if (letter != 0) {
      *code = kLetterCodes[letter - kLetters];
      return 1;
    }
    if (name[0] >= '1' && name[0] <= '9') {
      *code = (uint8_t)(0x02 + (name[0] - '1'));
      return 1;
    }
    if (name[0] == '0') {
      *code = 0x0b;
      return 1;
    }
  }
  if (name[0] == 'x') {
    *code = (uint8_t)strtoul(name + 1, 0, 16);
    return 1;
  }
  return 0;
}

// Puts a press or a release in its place in g_events.
static void AddKeyEvent(uint64_t at_ns, uint8_t code, uint8_t release) {
  int index;

  if (g_event_count == kMaxEvents) {
    return;
  }
  index = g_event_count++;
  while (index > 0 && g_events[index - 1].at_ns > at_ns) {
    g_events[index] = g_events[index - 1];
    --index;
  }
  g_events[index].at_ns = at_ns;
  g_events[index].code = code;
  g_events[index].release = release;
}

static void AddPress(uint64_t at_ms, const char *name, uint64_t hold_ms) {
  uint8_t code;

  if (!LookUpKey(name, &code)) {
    fprintf(stderr, "headless: unknown key '%s'\n", name);
    return;
  }
  AddKeyEvent(at_ms * 1000000u, code, 0);
  AddKeyEvent((at_ms + hold_ms) * 1000000u, code, 1);
}

static void ParseKeys(const char *spec) {
  char buffer[4096];
  char *item;

  snprintf(buffer, sizeof(buffer), "%s", spec);
  for (item = strtok(buffer, ","); item != 0; item = strtok(0, ",")) {
    char *colon = strchr(item, ':');

    if (colon != 0) {
      *colon = '\0';
      AddPress(strtoull(item, 0, 10), colon + 1, kKeyHoldMs);
    }
  }
}

static void ParseHold(const char *spec) {
  char buffer[256];
  char *first;
  char *second;

  snprintf(buffer, sizeof(buffer), "%s", spec);
  first = strchr(buffer, ':');
  second = first != 0 ? strchr(first + 1, ':') : 0;
  if (second == 0) {
    return;
  }
  *first = '\0';
  *second = '\0';
  AddPress(strtoull(buffer, 0, 10), first + 1, strtoull(second + 1, 0, 10));
}

static void ParseShot(const char *spec) {
  const char *colon = strchr(spec, ':');

  if (colon == 0 || g_shot_count == kMaxShots) {
    return;
  }
  g_shots[g_shot_count].at_ns = strtoull(spec, 0, 10) * 1000000u;
  snprintf(g_shots[g_shot_count].path, sizeof(g_shots[0].path), "%s",
           colon + 1);
  ++g_shot_count;
}

int HostInitialize(HostOptions *options) {
  const char *value;

  while ((value = HostTakeOption(options, "--keys")) != 0) {
    ParseKeys(value);
  }
  while ((value = HostTakeOption(options, "--hold")) != 0) {
    ParseHold(value);
  }
  while ((value = HostTakeOption(options, "--shot")) != 0) {
    ParseShot(value);
  }
  while ((value = HostTakeOption(options, "--shot-every")) != 0) {
    const char *colon = strchr(value, ':');

    g_shot_every_ns = strtoull(value, 0, 10) * 1000000u;
    g_next_periodic_ns = g_shot_every_ns;
    snprintf(g_shot_prefix, sizeof(g_shot_prefix), "%s",
             colon != 0 ? colon + 1 : "shot");
  }
  while ((value = HostTakeOption(options, "--quit")) != 0) {
    g_quit_ns = strtoull(value, 0, 10) * 1000000u;
  }
  while ((value = HostTakeOption(options, "--wav")) != 0) {
    if (g_wav != 0) {
      fclose(g_wav);
    }
    g_wav = fopen(value, "wb");
    if (g_wav != 0) {
      static const uint8_t kHeader[44] = {0};

      fwrite(kHeader, 1, sizeof(kHeader), g_wav);
    }
  }
  return 0;
}

// Stores the low `bytes` bytes of `value`, the lowest first, as WAV files
// have them.
static void PutLe(uint8_t *at, uint32_t value, int bytes) {
  int index;

  for (index = 0; index < bytes; ++index) {
    at[index] = (uint8_t)(value >> (8 * index));
  }
}

void HostQueueAudio(const int16_t *samples, int count) {
  int index;

  if (g_wav == 0) {
    return;
  }
  for (index = 0; index < count; ++index) {
    uint8_t bytes[2];

    PutLe(bytes, (uint16_t)samples[index], 2);
    fwrite(bytes, 1, 2, g_wav);
  }
  g_wav_samples += (uint32_t)count;
}

// Writes the header of the WAV file, now that its length is known: one
// channel, 16 bits, kAudioRate samples a second.
static void FinishWav(void) {
  uint8_t header[44];

  if (g_wav == 0) {
    return;
  }
  memcpy(header, "RIFF", 4);
  PutLe(header + 4, 36 + g_wav_samples * 2, 4);
  memcpy(header + 8, "WAVEfmt ", 8);
  PutLe(header + 16, 16, 4);
  PutLe(header + 20, 1, 2);
  PutLe(header + 22, 1, 2);
  PutLe(header + 24, kAudioRate, 4);
  PutLe(header + 28, kAudioRate * 2, 4);
  PutLe(header + 32, 2, 2);
  PutLe(header + 34, 16, 2);
  memcpy(header + 36, "data", 4);
  PutLe(header + 40, g_wav_samples * 2, 4);
  fseek(g_wav, 0, SEEK_SET);
  fwrite(header, 1, sizeof(header), g_wav);
  fclose(g_wav);
  g_wav = 0;
}

void HostShutdown(void) {
  FinishWav();
}

const char *HostUsage(void) {
  return "  --keys=T:KEY,...    press KEY at time T, in ms\n"
         "  --hold=T:KEY:MS     press KEY at time T, for MS\n"
         "  --shot=T:FILE       write the first picture from time T on\n"
         "  --shot-every=MS:PREFIX  write a picture every MS\n"
         "  --wav=FILE          write the sound\n"
         "  --quit=T            end at time T\n";
}

// main of a_main.c has HostShutdown called at exit, and that finishes the WAV
// file.
void HostExit(int code) {
  exit(code);
}

void HostReportError(const char *text) {
  fprintf(stderr, "%s\n", text);
}

int main(int argc, char **argv) {
  return GameMain(argc, argv);
}

uint64_t HostNowNs(void) {
  return g_now_ns;
}

// Even a wait of 0 moves the clock, by 1 us, so that no loop runs for ever.
void HostSleepNs(uint64_t nanoseconds) {
  g_now_ns += nanoseconds != 0 ? nanoseconds : 1000;
}

static void WritePpm(const char *path, const uint32_t *pixels) {
  FILE *file = fopen(path, "wb");
  int index;

  if (file == 0) {
    fprintf(stderr, "headless: cannot write %s\n", path);
    return;
  }
  fprintf(file, "P6\n%d %d\n255\n", kVgaWidth, kVgaHeight);
  for (index = 0; index < kVgaWidth * kVgaHeight; ++index) {
    uint8_t rgb[3] = {(uint8_t)(pixels[index] >> 16),
                      (uint8_t)(pixels[index] >> 8), (uint8_t)pixels[index]};

    fwrite(rgb, 1, 3, file);
  }
  fclose(file);
}

void HostPresent(const uint32_t *pixels) {
  int index;

  for (index = 0; index < g_shot_count; ++index) {
    if (!g_shots[index].done && g_now_ns >= g_shots[index].at_ns) {
      g_shots[index].done = 1;
      WritePpm(g_shots[index].path, pixels);
    }
  }
  if (g_shot_every_ns != 0 && g_now_ns >= g_next_periodic_ns) {
    char path[300];

    snprintf(path, sizeof(path), "%s%06u.ppm", g_shot_prefix,
             g_periodic_index++);
    WritePpm(path, pixels);
    g_next_periodic_ns += g_shot_every_ns;
  }
}

uint8_t HostPollEvents(void) {
  uint8_t keyed = 0;

  while (g_next_event < g_event_count &&
         g_events[g_next_event].at_ns <= g_now_ns) {
    const KeyEvent *event = &g_events[g_next_event++];

    MachineKey(event->code, !event->release);
    keyed = 1;
  }
  if (g_quit_ns != 0 && g_now_ns >= g_quit_ns) {
    MachineQuit();
  }
  return keyed;
}
