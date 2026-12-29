// a_main.c: The start and the end of the program. It reads the command line,
// takes over the machine, loads the sound driver, shows the title pages and
// runs the main menu. When the player quits, it shuts all of that down.

#include "a_main.h"

#include <stdlib.h>
#include <string.h>

#include "a_fly.h"
#if RETAL_PROFILE_OUTPUT
#include "c_pilot.h"
#endif  // RETAL_PROFILE_OUTPUT
#include "retal.h"
#include "m_segments.h"
#include "m_sfx.h"
#include "f_menu.h"
#include "v_palette.h"
#include "v_video.h"
#include "i_host.h"
#include "i_machine.h"
#include "i_dos.h"
#include "i_pilot.h"
#include "i_irq.h"
#include "resource.h"
#include "s_sortie.h"

// What the command line asks for. The original has no such options.
typedef struct ProgramOptions {
  uint8_t smoke_mode;  // /M: start up, and quit at once
  uint8_t title_only;  // /T: show the title pages, and quit
  uint8_t skip_title;  // /S: go straight to the menu
  uint8_t zulu_alert;  // /Z: go straight to a Zulu Alert
} ProgramOptions;

// The command line and the options read from it.
static DosCommandLine g_command_line;
static ProgramOptions g_program_options;

// Reads the command line. The options for a flight go to g_flight_session
// (a_fly.h). Anything that is not an option is the directory with the game's
// files.
static inline void ParseProgramOptions(const DosCommandLine *command_line,
                                       ProgramOptions *options) {
  uint8_t argument_index;

  memset(options, 0, sizeof(*options));
  for (argument_index = 0; argument_index < command_line->count;
       ++argument_index) {
    const char *argument = command_line->arguments[argument_index];
    uint8_t option = argument[1];

    // A switch is '/' (as on DOS) or '-' and one letter, perhaps
    // with a ':' or '=' value. Anything else, a Unix path included, names
    // the game directory.
    if ((argument[0] != '/' && argument[0] != '-') || option == 0 ||
        (argument[2] != '\0' && argument[2] != ':' && argument[2] != '=')) {
      ResourceIoSetRoot(argument);
      continue;
    }
    if (option >= 'a' && option <= 'z') {
      option -= 'a' - 'A';
    }
    switch (option) {
      case 'S':
        options->skip_title = 1;
        break;
      case 'T':
        options->title_only = 1;
        break;
      case 'M':
        options->smoke_mode = 1;
        break;
      case 'E':
        // port-only: drive an EGA instead of the VGA.
        PlatformSelectEga(1);
        break;
      case 'Z':
        options->zulu_alert = 1;
        break;
      case '1':
        options->zulu_alert = 1;
        g_flight_session.one_frame = 1;
        break;
      case 'C':
        options->zulu_alert = 1;
        g_flight_session.combat_smoke = 1;
        break;
      // Turns off collisions with objects, hits by missiles, and crashes into
      // the ground. This one does not start a Zulu Alert by itself.
      case 'N':
        g_flight_session.collision_disable_flags = kCollisionDisableAll;
        break;
#if RETAL_PROFILE_OUTPUT
      // Turns on the dots on the ground, which cost time to draw. In flight the
      // X key does the same.
      case 'X':
        g_pilot_log.layout.flight_options |= kFlightOptionGroundGrid;
        break;
      // The four ways to measure a flight. A number of frames may follow, as in
      // /P:300, and without one it is 600.
      case 'P':
      case 'G':
      case 'L':
      case 'A': {
        const char *value = argument + 2;
        uint16_t frames;

        if (*value == ':' || *value == '=') {
          ++value;
        }
        frames = DosParseUnsigned(value);
        if (frames == 0) {
          frames = 600;
        }
        options->zulu_alert = 1;
        if (option == 'P') {
          g_flight_session.profile_frames = frames;
        } else if (option == 'G') {
          g_flight_session.game_profile_frames = frames;
        } else if (option == 'L') {
          g_flight_session.live_flight_frames = frames;
        } else {
          g_flight_session.arc_watch_frames = frames;
        }
        break;
      }
#else
      // Without the profile switches these two just start a Zulu Alert.
      case 'P':
      case 'A':
        options->zulu_alert = 1;
        break;
#endif  // RETAL_PROFILE_OUTPUT
      default:
        ResourceIoSetRoot(argument);
        break;
    }
  }
}

enum {
  kSoundDriverResource = 15
};

// Loads the sound driver, a program of its own that is entered at its first
// byte, and lets it look for a sound device. Until this has run, sound commands
// do nothing.
static inline void LoadSoundDriver(void) {
  uint8_t *image = Seg8At(0);
  uint16_t image_end;

  // Do not cache the driver, nor the Ocean logo, which is read next.
  --g_resource_should_cache;
  ReadResourceFromRetalFile(kSoundDriverResource, image, 0, &image_end);
  SfxDriverInstall(image);
  Sfx(kSfxInitDriver | kSfxDeviceAny);
  IrqServicesReleaseVoiceTick();  // the timer may now run the music
}

// Ends the sound, the interrupts and the screen, and closes the window.
//
// The timer interrupt calls the sound driver. It cannot come between these
// calls, because it runs only when the game lets emulated time pass.
// (ShutdownAndExit, 0203.)
static void ShutDownMachine(void) {
  Sfx(kSfxStopAllCues);
  Sfx(kSfxInitDriver | kSfxDeviceNone);
  ResourceIoClose();
  IrqServicesShutdown();
  PlatformRestore();
  HostShutdown();
}

// The resource error handler during the first title pages: a file that
// cannot be read ends the program.
//
// port-only: the exit code is not 0, the original's, so that a script notices.
static void ShutdownAndExit(uint16_t selector) {
  (void)selector;
  ShutDownMachine();
  PlatformExit(kPlatformFileUnreadable);
}

// asm: Main 0000..022e -> RestoreVideoModeAndTerminate
// deliberate D024 0076: the game's files may be in any directory.
int main(int argc, char **argv) {
  enum PlatformStatus status;
  enum MenuStatus menu_status = kMenuOk;
  HostOptions host = {0};

  host.argc = argc;
  host.argv = argv;
  if (HostShowHelp(argc, argv)) {
    return kPlatformOk;
  }
  if (HostInitialize(&host) != 0) {
    return kPlatformUnsupportedVideo;
  }
  MachineInitialize(&host);
  // Every way out of the process, a Zulu Alert run's included, closes the
  // host (its window, its sound, a headless capture).
  atexit(HostShutdown);
  DosCheckOptions(host.argc, host.argv);
  DosSetArguments(host.argc, host.argv);
  DosReadCommandLine(&g_command_line);
  ParseProgramOptions(&g_command_line, &g_program_options);
  g_resource_error_handler = ShutdownAndExit;
  InstallCriticalErrorHandler();
  if (g_program_options.zulu_alert) {
    return RunZuluAlert();
  }

  status = PlatformInitialize();
  ResourceCacheReset();
  if (status == kPlatformOk &&
      SetupVideoAndBuildScanlineTable(g_platform.VideoDetectResult) !=
          kDisplayOk) {
    status = kPlatformRestoreFailed;
  }
  if (status == kPlatformOk) {
    IrqServicesInitialize();
  }
  if (status == kPlatformOk && !g_program_options.smoke_mode) {
    LoadSoundDriver();
  }
  if (status == kPlatformOk && g_program_options.title_only) {
    RunBootTitleSequence();
    DosPuts("retal-c title sequence complete");
  } else if (status == kPlatformOk && !g_program_options.smoke_mode) {
    if (!g_program_options.skip_title) {
      RunBootTitleSequence();
    } else {
      // port-only: /S skips the title pages, which would have loaded this.
      LoadResidentArt();
    }
    // From now on, ask for the disk and try again.
    g_resource_error_handler = PrintInsertDiskAndResumeLoading;
    menu_status = RunMainMenuAndGame();
    if (menu_status != kMenuOk) {
      DosPuts("retal-c menu failed");
      status = kPlatformRestoreFailed;
    }
  }
  ShutDownMachine();
  if (status != kPlatformOk) {
    return status;
  }
  if (!PlatformEnvironmentIsRestored()) {
    PlatformRestore();
    return kPlatformRestoreFailed;
  }

  DosPuts("retal-c platform ready; startup state restored");
  return kPlatformOk;
}

#define TITLE_BUFFER_CAPACITY 0xff00
// Where the credits go in the buffer. kCreditStencils depends on this.
#define TITLE_OVERLAY_OFFSET 0x1006
#define TITLE_CHECKPOINT_COUNT 5

enum TitleCheckpoint {
  kTitleCheckpointOcean = 0,
  kTitleCheckpointTitle,
  kTitleCheckpointCredits,
  kTitleCheckpointCheyenneMountain,
  kTitleCheckpointTacticalAirCommand
};

typedef struct TitleCheckpointInfo {
  uint16_t selector;  // the picture's resource
  uint8_t palette;    // its palette, for TitlePalette
  uint16_t timeout;   // how long it is shown, in game ticks
} TitleCheckpointInfo;

// The title pages.
static const TitleCheckpointInfo kTitleCheckpointTable
    [TITLE_CHECKPOINT_COUNT] = {
        {0, 2, 250},           // the Ocean logo, 2.5 seconds
        {1, 3, 750},           // the title, 7.5 seconds
        {2, 13, SECONDS(10)},  // a cockpit with the credits over it
        {4, 4, SECONDS(10)},   // Cheyenne Mountain
        {5, 7, SECONDS(10)},   // Tactical Air Command
};

// The palettes of the title pages, each under its number in the original's
// table. (PaletteTableBase, 6afa.)
static const PalettePreset kTitlePalette2 = {
    {{{0x00, 0x00, 0x00}, {0x50, 0x1f, 0x10}, {0x4f, 0x4f, 0x4f},
      {0x65, 0x20, 0x10}, {0x80, 0x30, 0x10}, {0x5f, 0x5f, 0x5f},
      {0x90, 0x40, 0x00}, {0xa0, 0x50, 0x00}, {0x70, 0x70, 0x70},
      {0xc0, 0x60, 0x10}, {0xd0, 0x80, 0x20}, {0xa0, 0xa0, 0xa0},
      {0xe0, 0xb0, 0x40}, {0xf0, 0xd0, 0x70}, {0xf0, 0xd0, 0x70},
      {0xf0, 0xf0, 0xf0}}},
    {{0x00, 0x08, 0x08, 0x08, 0x03, 0x08, 0x03, 0x03, 0x07, 0x07, 0x0b,
      0x0b, 0x0b, 0x0f, 0x0f, 0x0f}}};

static const PalettePreset kTitlePalette3 = {
    {{{0x00, 0x00, 0x00}, {0x10, 0x25, 0x65}, {0x4f, 0x23, 0x33},
      {0x10, 0x30, 0x7f}, {0x6b, 0x23, 0x47}, {0x00, 0x40, 0x8a},
      {0x87, 0x23, 0x53}, {0x20, 0x50, 0x9f}, {0x9f, 0x43, 0x7b},
      {0x30, 0x60, 0x9f}, {0x40, 0x7f, 0xba}, {0x70, 0x80, 0xc0},
      {0x80, 0xb0, 0xe0}, {0xb0, 0xd0, 0xf0}, {0xf0, 0xf0, 0x70},
      {0xf0, 0xf0, 0xf0}}},
    {{0x00, 0x08, 0x01, 0x01, 0x05, 0x01, 0x05, 0x09, 0x05, 0x03, 0x07,
      0x07, 0x0b, 0x0b, 0x0e, 0x0f}}};

static const PalettePreset kTitlePalette4 = {
    {{{0x00, 0x00, 0x00}, {0x5a, 0x1f, 0x00}, {0x55, 0x45, 0x45},
      {0x6f, 0x40, 0x00}, {0x7f, 0x5a, 0x10}, {0x95, 0x60, 0x20},
      {0x8f, 0x7f, 0x6a}, {0x9f, 0x7f, 0x40}, {0xb0, 0xa0, 0x50},
      {0x10, 0xb0, 0xd0}, {0xb5, 0xb5, 0x6a}, {0xb5, 0xb5, 0xa5},
      {0x40, 0xd0, 0xe0}, {0x80, 0xf0, 0xf0}, {0xe0, 0xe0, 0x90},
      {0xf0, 0xf0, 0xe0}}},
    {{0x00, 0x08, 0x08, 0x04, 0x06, 0x06, 0x07, 0x0c, 0x0c, 0x0b, 0x0e,
      0x07, 0x0b, 0x0b, 0x0e, 0x0f}}};

static const PalettePreset kTitlePalette7 = {
    {{{0x00, 0x00, 0x00}, {0x4f, 0x00, 0x00}, {0x00, 0x00, 0x6a},
      {0x45, 0x45, 0x45}, {0x65, 0x25, 0x00}, {0x00, 0x00, 0x90},
      {0x7a, 0x40, 0x20}, {0x5a, 0x5a, 0x5a}, {0x00, 0x7f, 0x00},
      {0x95, 0x55, 0x30}, {0x2f, 0x30, 0xdf}, {0x7a, 0x7a, 0x7a},
      {0xb0, 0x75, 0x45}, {0x00, 0xbf, 0x00}, {0xd0, 0xa5, 0x6a},
      {0xd0, 0xd0, 0xd0}}},
    {{0x00, 0x00, 0x01, 0x08, 0x08, 0x01, 0x06, 0x07, 0x02, 0x06, 0x09,
      0x07, 0x0c, 0x0a, 0x0e, 0x0f}}};

static const PalettePreset kTitlePalette13 = {
    {{{0x00, 0x00, 0x00}, {0x00, 0x00, 0x37}, {0x1f, 0x17, 0x47},
      {0x0f, 0x1f, 0x57}, {0x27, 0x27, 0x5f}, {0x2f, 0x2f, 0x6b},
      {0x3b, 0x2f, 0x7b}, {0x4b, 0x33, 0x8f}, {0x63, 0x37, 0xa3},
      {0x7f, 0x43, 0x97}, {0x97, 0x4b, 0x93}, {0xbb, 0x57, 0x57},
      {0xcb, 0x77, 0x57}, {0xd3, 0xa3, 0x53}, {0xf3, 0xe3, 0x53},
      {0xf3, 0xf3, 0xf3}}},
    {{0x00, 0x00, 0x00, 0x00, 0x08, 0x01, 0x01, 0x05, 0x05, 0x0c, 0x0c,
      0x0d, 0x0d, 0x0e, 0x0e, 0x0f}}};

static inline const PalettePreset *TitlePalette(uint8_t index) {
  switch (index) {
    case 2:
      return &kTitlePalette2;
    case 3:
      return &kTitlePalette3;
    case 4:
      return &kTitlePalette4;
    case 7:
      return &kTitlePalette7;
    default:
      return &kTitlePalette13;
  }
}

static void SelectTitlePalette(uint8_t palette) {
  SelectPalette(TitlePalette(palette), 0);
}

// The title pages are unpacked into segment 2. The menu keeps its background
// there later.
#define TITLE_BUFFER Seg2At(0)

// Reads a resource into the title buffer at `load_offset`. The rest of the
// buffer is cleared.
static void DecodeTitleResource(uint16_t selector, uint16_t load_offset) {
  uint16_t image_end;

  memset(TITLE_BUFFER, 0, TITLE_BUFFER_CAPACITY);
  ReadResourceFromRetalFile(selector, TITLE_BUFFER, load_offset, &image_end);
}

static inline void Present(void) {
  FlipPageAndUpdatePalette();
}

// Draws a full-screen picture on the hidden page, and selects its palette.
// (BlitFullScreenImageResource, e43d.)
static void ReadAndBlitFullScreenImage(uint16_t selector, uint16_t palette) {
  DecodeTitleResource(selector, 0);
  BlitFullScreen(TITLE_BUFFER);
  SelectTitlePalette(palette);
  FloppyMotorOff();
}

// asm: BlitImageAndWait e44f..e452 -> BlitImageAndWaitCx
// asm: BlitImageAndWaitCx e452..e45c
//   -> caller WaitKbOrJoystickNonSticky
// Shows one of the title pages that is a full-screen picture.
static void RenderFull(enum TitleCheckpoint checkpoint) {
  const TitleCheckpointInfo *info = &kTitleCheckpointTable[checkpoint];

  ReadAndBlitFullScreenImage(info->selector, info->palette);
  Present();
}

// Shows the cockpit without the credits.
static inline void RenderCockpitSplash(void) {
  ReadAndBlitFullScreenImage(2, 13);
  FlipPageAndUpdatePalette();
}

// Shows the Ocean logo, 240x76 at (40,70), with its music.
static inline void RenderOcean(void) {
  DecodeTitleResource(0, 0);
  FloppyMotorOff();
  Blit(TITLE_BUFFER, 0, 70, 40, 30, 76);
  Sfx(kSfxPlayScore | kSfxScoreOceanSting);
  Present();
}

// Shows the cockpit with the credits over it, in three pieces.
static void ShowCredits(void) {
  // For each piece: where it is in the buffer, y, x, the width in groups of 8
  // pixels, and the height. The first offset is TITLE_OVERLAY_OFFSET.
  static const uint16_t kCreditStencils[3 * 5] = {
      0x1006, 41,  56, 26, 60,   // the title
      0x1c36, 136, 8,  38, 21,   // the design
      0x2272, 167, 40, 30, 22};  // the copyright
  const uint16_t *region;

  ReadAndBlitFullScreenImage(2, 13);
  // settled doc/port/memory-model.md 0141..0147: the original reads the credits
  //   once and keeps them in segment 3. Here they go into the title buffer each
  //   time, which the picture no longer needs, and from the second time on they
  //   come from the resource cache.
  DecodeTitleResource(3, TITLE_OVERLAY_OFFSET);
  FloppyMotorOff();
  for (region = kCreditStencils;
       region != kCreditStencils + sizeof(kCreditStencils) / sizeof(uint16_t);
       region += 5) {
    BlitStencil(TITLE_BUFFER, region[0], region[1], region[2], region[3],
                region[4], 0, 0, 15);
  }
  Present();
}

void RunBootTitleSequence(void) {
  uint8_t first_pass;
  FlipPageAndUpdatePalette();
  SelectTitlePalette(2);
  ClearAllVideoPages();
  RenderOcean();
  (void)WaitKbOrJoystickNonSticky(
      kTitleCheckpointTable[kTitleCheckpointOcean].timeout);
  // Cache what is read from now on: the pages then go round without the disk.
  ResourceCacheReset();
  // The music gets louder with each step from here to the main menu.
  Sfx(kSfxSetMasterVolume | kSfxVolumeTitle);
  Sfx(kSfxPlayScore | kSfxScoreTitleTheme);
  // The title, the credits, the cockpit alone, and round again until a key is
  // pressed. The first time round, a key at the title only cuts that page
  // short, because the artwork has yet to be loaded.
  for (first_pass = 1;; first_pass = 0) {
    RenderFull(kTitleCheckpointTitle);
    if (WaitKbOrJoystickNonSticky(
            kTitleCheckpointTable[kTitleCheckpointTitle].timeout) !=
            kWaitTimedOut &&
        !first_pass) {
      break;
    }
    if (first_pass) {
      // This stays in memory, so there is no need to cache it.
      --g_resource_should_cache;
      LoadResidentArt();
      ++g_resource_should_cache;
    }
    ShowCredits();
    if (WaitKbOrJoystickNonSticky(
            kTitleCheckpointTable[kTitleCheckpointCredits].timeout) !=
        kWaitTimedOut) {
      break;
    }
    RenderCockpitSplash();
    if (WaitKbOrJoystickNonSticky(SECONDS(5)) != kWaitTimedOut) {
      break;
    }
  }
  // From here a failed read asks for the disk and tries again.
  g_resource_error_handler = PrintInsertDiskAndResumeLoading;
  // The last two pages are shown once, so do not cache them.
  --g_resource_should_cache;
  Sfx(kSfxSetMasterVolume | kSfxVolumeCheyenneMountain);
  RenderFull(kTitleCheckpointCheyenneMountain);
  (void)WaitKbOrJoystickNonSticky(
      kTitleCheckpointTable[kTitleCheckpointCheyenneMountain].timeout);
  Sfx(kSfxSetMasterVolume | kSfxVolumeTacticalAirCommand);
  RenderFull(kTitleCheckpointTacticalAirCommand);
  (void)WaitKbOrJoystickNonSticky(
      kTitleCheckpointTable[kTitleCheckpointTacticalAirCommand].timeout);
}
