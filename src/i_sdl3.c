// i_sdl3.c: The host for playing (i_host.h): a window, sound, and the user's
// keyboard, mouse and joystick, by means of the SDL3 library.
//
// There are two threads. The main thread has the window. SDL calls it when
// something has happened (SDL_AppEvent) and then to draw (SDL_AppIterate).
// The game and the emulated PC run on the second thread (RunGame). The two
// hand each other these things, in g_shared unless noted:
//
//   input    main to game  the keys in order, how far the mouse has moved, the
//                          state of the joystick, and the wish to quit
//   picture  game to main  the newest picture
//   end      game to main  the exit code (g_exit_code) and an event
//   sound    game to SDL   samples, straight to the audio stream
//
// Neither thread waits for the other to finish anything. So the game and its
// sound go on while the window is moved or a picture is slow to show.
//
// The options:
//   --scale=N       the size of the window, times 320x240 (1..16, normally 3)
//   --fullscreen    start in full screen (Alt+Enter changes it)
//   --square        a picture of 320x200 with square pixels. Normally it is
//                   stretched to 4:3, the shape of the monitors of the time.
//   --mouse=off     leave the mouse alone. Normally the game gets it, and the
//                   window keeps the pointer (Ctrl+F10 changes it).
//
// The game's joystick is a gamepad if there is one, and otherwise any other
// joystick, such as a flight stick:
//
//                             gamepad        other joystick
//   joystick A, both axes     left stick     axes 1 and 2
//   joystick B, both axes     right stick    axes 3 and 4
//   buttons 1 and 2 of A      south, east    buttons 1 and 2
//   buttons 1 and 2 of B      west, north    buttons 3 and 4

#define SDL_MAIN_USE_CALLBACKS 1

#include "i_host.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "i_audio.h"
#include "i_vga.h"

enum {
  kKeyQueueSize = 256,
  kKeyRelease = 0x80,  // this bit of a key in the queue means a release
  kAltCode = 0x38      // the scancode of Alt
};

// What both threads use. Take `lock` before touching any of it.
typedef struct Shared {
  SDL_Mutex *lock;
  uint8_t keys[kKeyQueueSize];  // a ring of scancodes and kKeyRelease
  uint16_t key_head;            // the next one for the game
  uint16_t key_count;
  float mouse_dx;         // movement that the game has yet to take
  float mouse_dy;         //   (fractions stay until the next time)
  uint8_t mouse_buttons;  // bit 0 left, bit 1 right
  uint8_t mouse_dirty;    // 1 if the mouse has news for the game
  uint8_t pad_present;    // these three as in MachineJoystick
  int16_t pad_axes[4];
  uint8_t pad_buttons;
  uint8_t quit;           // 1 if the user wants to quit
  uint64_t frame_serial;  // how many pictures there have been
  // The newest one.
  uint32_t frame[kVgaWidth * kVgaHeight];
} Shared;

// For the main thread only.
static SDL_Window *g_window;
static SDL_Renderer *g_renderer;
static SDL_Texture *g_texture;
static SDL_Gamepad *g_gamepad;
static SDL_Joystick *g_stick;    // one that is not a gamepad
static uint8_t g_capture_mouse;  // 1 while the game gets the mouse
static uint64_t g_shown_serial;  // frame_serial of the picture last shown
static uint8_t g_needs_present;  // 1 if the window has to be drawn again
static SDL_Thread *g_game;
static uint32_t g_shown_frame[kVgaWidth * kVgaHeight];

// Our own events. The first says that there is a new picture. While one is on
// its way g_wake_pending is 1, so that there is never more than one. The other
// says that the game has ended.
static Uint32 g_frame_event;
static SDL_AtomicInt g_wake_pending;
static Uint32 g_ended_event;

// For both threads. SDL has its own lock for the sound, and g_audio is 0 if
// there is no sound device.
static Shared g_shared;
static SDL_AudioStream *g_audio;

// For the game's thread. The main thread sets the first two before that starts
// and reads the last two after the game has ended.
static int g_argc;
static char **g_argv;
static jmp_buf g_game_exit;
static int g_exit_code;
static char g_error[2048];  // what HostReportError was told, or empty

// The scancodes of the letters A..Z. A PC numbers its keys by their place on
// the keyboard, so these are not in order.
static const uint8_t kXtLetters[26] = {
    0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25,
    0x26, 0x32, 0x31, 0x18, 0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f,
    0x11, 0x2d, 0x15, 0x2c};

// Returns the PC's scancode for a key by its place on the keyboard, or 0 if
// the PC has no such key. Those that are on the keypad too have the scancode
// of that key (MachineKey, i_host.h).
static uint8_t XtScanCode(SDL_Scancode code) {
  if (code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_Z) {
    return kXtLetters[code - SDL_SCANCODE_A];
  }
  if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_0) {
    return (uint8_t)(0x02 + (code - SDL_SCANCODE_1));
  }
  if (code >= SDL_SCANCODE_F1 && code <= SDL_SCANCODE_F10) {
    return (uint8_t)(0x3b + (code - SDL_SCANCODE_F1));
  }
  // clang-format off
  switch (code) {
    case SDL_SCANCODE_RETURN: return 0x1c;
    case SDL_SCANCODE_ESCAPE: return 0x01;
    case SDL_SCANCODE_BACKSPACE: return 0x0e;
    case SDL_SCANCODE_TAB: return 0x0f;
    case SDL_SCANCODE_SPACE: return 0x39;
    case SDL_SCANCODE_MINUS: return 0x0c;
    case SDL_SCANCODE_EQUALS: return 0x0d;
    case SDL_SCANCODE_LEFTBRACKET: return 0x1a;
    case SDL_SCANCODE_RIGHTBRACKET: return 0x1b;
    case SDL_SCANCODE_BACKSLASH: return 0x2b;
    case SDL_SCANCODE_NONUSBACKSLASH: return 0x56;
    case SDL_SCANCODE_SEMICOLON: return 0x27;
    case SDL_SCANCODE_APOSTROPHE: return 0x28;
    case SDL_SCANCODE_GRAVE: return 0x29;
    case SDL_SCANCODE_COMMA: return 0x33;
    case SDL_SCANCODE_PERIOD: return 0x34;
    case SDL_SCANCODE_SLASH: return 0x35;
    case SDL_SCANCODE_CAPSLOCK: return 0x3a;
    case SDL_SCANCODE_F11: return 0x57;
    case SDL_SCANCODE_F12: return 0x58;
    case SDL_SCANCODE_SCROLLLOCK: return 0x46;
    case SDL_SCANCODE_NUMLOCKCLEAR: return 0x45;
    case SDL_SCANCODE_INSERT: return 0x52;
    case SDL_SCANCODE_HOME: return 0x47;
    case SDL_SCANCODE_PAGEUP: return 0x49;
    case SDL_SCANCODE_DELETE: return 0x53;
    case SDL_SCANCODE_END: return 0x4f;
    case SDL_SCANCODE_PAGEDOWN: return 0x51;
    case SDL_SCANCODE_RIGHT: return 0x4d;
    case SDL_SCANCODE_LEFT: return 0x4b;
    case SDL_SCANCODE_DOWN: return 0x50;
    case SDL_SCANCODE_UP: return 0x48;
    case SDL_SCANCODE_KP_DIVIDE: return 0x35;
    case SDL_SCANCODE_KP_MULTIPLY: return 0x37;
    case SDL_SCANCODE_KP_MINUS: return 0x4a;
    case SDL_SCANCODE_KP_PLUS: return 0x4e;
    case SDL_SCANCODE_KP_ENTER: return 0x1c;
    case SDL_SCANCODE_KP_1: return 0x4f;
    case SDL_SCANCODE_KP_2: return 0x50;
    case SDL_SCANCODE_KP_3: return 0x51;
    case SDL_SCANCODE_KP_4: return 0x4b;
    case SDL_SCANCODE_KP_5: return 0x4c;
    case SDL_SCANCODE_KP_6: return 0x4d;
    case SDL_SCANCODE_KP_7: return 0x47;
    case SDL_SCANCODE_KP_8: return 0x48;
    case SDL_SCANCODE_KP_9: return 0x49;
    case SDL_SCANCODE_KP_0: return 0x52;
    case SDL_SCANCODE_KP_PERIOD: return 0x53;
    case SDL_SCANCODE_LCTRL: return 0x1d;
    case SDL_SCANCODE_RCTRL: return 0x1d;
    case SDL_SCANCODE_LSHIFT: return 0x2a;
    case SDL_SCANCODE_RSHIFT: return 0x36;
    case SDL_SCANCODE_LALT: return 0x38;
    case SDL_SCANCODE_RALT: return 0x38;
    default: return 0;
  }
  // clang-format on
}

// The functions from here to HostPollEvents run on the game's thread.

// Runs the game from start to end, then tells the main thread.
static int SDLCALL RunGame(void *unused) {
  SDL_Event ended;

  (void)unused;
  if (setjmp(g_game_exit) == 0) {
    g_exit_code = GameMain(g_argc, g_argv);
  }
  SDL_zero(ended);
  ended.type = g_ended_event;
  // The program ends only when the main thread gets this event, so try until
  // there is room for it.
  while (!SDL_PushEvent(&ended)) {
    SDL_Delay(10);
  }
  return 0;
}

// Jumps back to RunGame from wherever the game is. The functions it leaves
// have nothing to clean up. The window and the sound are closed by the main
// thread.
void HostExit(int code) {
  g_exit_code = code;
  longjmp(g_game_exit, 1);
}

// Keeps the text for the main thread, which shows it in a message box when the
// game has ended (SDL_AppEvent).
void HostReportError(const char *text) {
  fprintf(stderr, "%s\n", text);
  SDL_strlcpy(g_error, text, sizeof(g_error));
}

// There is nothing left to do, SDL_AppInit has done it all on the main thread.
int HostInitialize(HostOptions *options) {
  (void)options;
  return 0;
}

// The main thread closes everything in SDL_AppQuit.
void HostShutdown(void) {
}

const char *HostUsage(void) {
  return "  --scale=N       size of the window, times 320x240 (1..16)\n"
         "  --fullscreen    start in full screen (Alt+Enter changes it)\n"
         "  --square        square pixels instead of a 4:3 picture\n"
         "  --mouse=off     leave the mouse alone (Ctrl+F10 changes it)\n";
}

uint64_t HostNowNs(void) {
  return SDL_GetTicksNS();
}

void HostSleepNs(uint64_t nanoseconds) {
  SDL_DelayNS(nanoseconds);
}

// The game makes its sound in batches, by the computer's clock, and the sound
// device plays it by a clock of its own. So a supply is kept in between, for
// a batch that comes a little late. HostQueueAudio keeps it near
// g_audio_target. SDL calls one sample a frame of sound.
enum {
  kAudioFrameBytes = (int)sizeof(int16_t),
  kAudioMinTargetFrames = kAudioRate * 50 / 1000,  // 50 ms
  // With fewer frames than this the supply counts as used up. While the speed
  // is being corrected it does not get down to 0, because SDL holds back a
  // few.
  kAudioDryFrames = 32,
  kAudioSilenceFrames = 1024
};

// How much sound to keep in supply. SDL_AppInit raises it to twice what the
// device takes at a time, if that is more.
static int g_audio_target = kAudioMinTargetFrames;

// Adds silence to the supply.
static void QueueSilence(int frames) {
  static const int16_t kSilence[kAudioSilenceFrames];

  while (frames > 0) {
    int part = frames < kAudioSilenceFrames ? frames : kAudioSilenceFrames;

    SDL_PutAudioStreamData(g_audio, kSilence, part * kAudioFrameBytes);
    frames -= part;
  }
}

// Adds samples to the supply and keeps it near g_audio_target. If there is too
// much, the sound is played up to 1% faster, and if too little, up to 1%
// slower, which nobody hears.
void HostQueueAudio(const int16_t *samples, int count) {
  static float ratio = 1.0f;
  int queued;
  float error;
  float wanted;

  if (g_audio == 0) {
    return;
  }
  queued = SDL_GetAudioStreamQueued(g_audio) / kAudioFrameBytes;
  // Used up, or far too much because the device has stopped playing: start
  // again with silence. The limit has to be this high. The supply reaches
  // about 125 ms at the start of the game and 150 ms after the computer has
  // been asleep, and both go away by playing faster.
  if (queued < kAudioDryFrames || queued > 4 * g_audio_target) {
    SDL_ClearAudioStream(g_audio);
    QueueSilence(g_audio_target);
    queued = g_audio_target;
  }
  error = (float)(queued - g_audio_target) / g_audio_target;
  if (error > 1.0f) {
    error = 1.0f;
  } else if (error < -1.0f) {
    error = -1.0f;
  }
  // In steps of 0.05%, so that the speed does not change with every batch.
  wanted = 1.0f + SDL_roundf(error * 20.0f) * 0.0005f;
  if (wanted != ratio) {
    ratio = wanted;
    SDL_SetAudioStreamFrequencyRatio(g_audio, ratio);
  }
  SDL_PutAudioStreamData(g_audio, samples, count * kAudioFrameBytes);
}

// Stores the picture for the main thread and wakes it, unless it is the same
// as the last one, as on a menu page where nothing moves.
void HostPresent(const uint32_t *pixels) {
  uint8_t changed = 0;

  SDL_LockMutex(g_shared.lock);
  if (g_shared.frame_serial == 0 ||
      memcmp(g_shared.frame, pixels, sizeof(g_shared.frame)) != 0) {
    memcpy(g_shared.frame, pixels, sizeof(g_shared.frame));
    ++g_shared.frame_serial;
    changed = 1;
  }
  SDL_UnlockMutex(g_shared.lock);
  if (changed && SDL_CompareAndSwapAtomicInt(&g_wake_pending, 0, 1)) {
    SDL_Event wake;

    SDL_zero(wake);
    wake.type = g_frame_event;
    if (!SDL_PushEvent(&wake)) {
      SDL_SetAtomicInt(&g_wake_pending, 0);
    }
  }
}

uint8_t HostPollEvents(void) {
  uint8_t keys[kKeyQueueSize];
  uint16_t key_count;
  uint16_t index;
  int16_t dx = 0;
  int16_t dy = 0;
  uint8_t mouse_buttons;
  uint8_t mouse_dirty;
  uint8_t pad_present;
  int16_t pad_axes[4];
  uint8_t pad_buttons;
  uint8_t quit;

  SDL_LockMutex(g_shared.lock);
  key_count = g_shared.key_count;
  for (index = 0; index < key_count; ++index) {
    keys[index] = g_shared.keys[(g_shared.key_head + index) % kKeyQueueSize];
  }
  g_shared.key_head =
      (uint16_t)((g_shared.key_head + key_count) % kKeyQueueSize);
  g_shared.key_count = 0;
  mouse_dirty = g_shared.mouse_dirty;
  if (mouse_dirty) {
    dx = (int16_t)g_shared.mouse_dx;
    dy = (int16_t)g_shared.mouse_dy;
    g_shared.mouse_dx -= dx;
    g_shared.mouse_dy -= dy;
    g_shared.mouse_dirty = 0;
  }
  mouse_buttons = g_shared.mouse_buttons;
  pad_present = g_shared.pad_present;
  memcpy(pad_axes, g_shared.pad_axes, sizeof(pad_axes));
  pad_buttons = g_shared.pad_buttons;
  quit = g_shared.quit;
  SDL_UnlockMutex(g_shared.lock);

  if (quit) {
    MachineQuit();
  }
  for (index = 0; index < key_count; ++index) {
    MachineKey((uint8_t)(keys[index] & ~kKeyRelease),
               (keys[index] & kKeyRelease) == 0);
  }
  MachineJoystick(pad_present, pad_axes, pad_buttons);
  if (mouse_dirty) {
    MachineMouse(dx, dy, mouse_buttons);
  }
  return key_count != 0;
}

// The functions from here on run on the main thread.

// Returns the PC's scancode for a key, or 0 if there is none.
//
// The game takes its keyboard for a British one. Its commands are letters, G
// for the gear and A for the autopilot, so what counts is what is printed on
// a key, not where it is: on a French keyboard, which has A and Q swapped,
// the key marked A must send A. This is so for the letters, the digits and
// the signs that a British keyboard types without Shift. All other keys go by
// their place (XtScanCode).
//
// What a key types with Shift or Alt does not matter here. Otherwise a key
// could be released with another scancode than it was pressed with.
static uint8_t XtCode(const SDL_KeyboardEvent *key) {
  static const struct {
    char label;
    uint8_t code;
  } kPunctuation[] = {{'-', 0x0c},  {'=', 0x0d},  {'[', 0x1a}, {']', 0x1b},
                      {';', 0x27},  {'\'', 0x28}, {'`', 0x29}, {'#', 0x2b},
                      {'\\', 0x56}, {',', 0x33},  {'.', 0x34}, {'/', 0x35}};
  SDL_Keycode label =
      SDL_GetKeyFromScancode(key->scancode, SDL_KMOD_NONE, true);
  size_t index;

  if (label >= SDLK_A && label <= SDLK_Z) {
    return kXtLetters[label - SDLK_A];
  }
  if (label >= SDLK_1 && label <= SDLK_9) {
    return (uint8_t)(0x02 + (label - SDLK_1));
  }
  if (label == SDLK_0) {
    return 0x0b;
  }
  for (index = 0; index < sizeof(kPunctuation) / sizeof(kPunctuation[0]);
       ++index) {
    if (label == (SDL_Keycode)(unsigned char)kPunctuation[index].label) {
      return kPunctuation[index].code;
    }
  }
  return XtScanCode(key->scancode);
}

// Puts a scancode, with kKeyRelease for a release, in the queue for the game.
// If the queue is full the key is lost.
static void QueueCode(uint8_t code) {
  SDL_LockMutex(g_shared.lock);
  if (g_shared.key_count < kKeyQueueSize) {
    g_shared.keys[(g_shared.key_head + g_shared.key_count) % kKeyQueueSize] =
        code;
    ++g_shared.key_count;
  }
  SDL_UnlockMutex(g_shared.lock);
}

// Where the Alt key is. It waits until something else is pressed with it, and
// never gets to the game alone. Otherwise Alt+Enter, and Alt+Tab to another
// program, would count as "press any key".
static enum {
  kAltUp,
  kAltWaiting,
  kAltPassedOn
} g_alt;

// Passes Alt on if it waits. Call this before another key or a button goes to
// the game.
static void PassAltOn(void) {
  if (g_alt == kAltWaiting) {
    QueueCode(kAltCode);
    g_alt = kAltPassedOn;
  }
}

// Passes a press or a release on to the game. A key that is held repeats its
// press, as on a PC.
static void QueueKey(const SDL_KeyboardEvent *key) {
  uint8_t code = XtCode(key);

  if (code == 0) {
    return;
  }
  if (code == kAltCode) {
    if (key->down) {
      if (g_alt == kAltUp) {
        g_alt = kAltWaiting;
      }
    } else {
      if (g_alt == kAltPassedOn) {
        QueueCode(kAltCode | kKeyRelease);
      }
      g_alt = kAltUp;
    }
    return;
  }
  if (key->down) {
    PassAltOn();
  }
  QueueCode((uint8_t)(code | (key->down ? 0 : kKeyRelease)));
}

// Reads the gamepad, or else the other joystick, and stores its state for the
// game.
static void UpdateStick(void) {
  // In the order of MachineJoystick's buttons.
  static const SDL_GamepadButton kFaceButtons[4] = {
      SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST,
      SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH};
  int16_t axes[4] = {0, 0, 0, 0};
  uint8_t buttons = 0;
  uint8_t present = 0;
  int index;

  if (g_gamepad != 0) {
    present = 0x0f;
    axes[0] = SDL_GetGamepadAxis(g_gamepad, SDL_GAMEPAD_AXIS_LEFTX);
    axes[1] = SDL_GetGamepadAxis(g_gamepad, SDL_GAMEPAD_AXIS_LEFTY);
    axes[2] = SDL_GetGamepadAxis(g_gamepad, SDL_GAMEPAD_AXIS_RIGHTX);
    axes[3] = SDL_GetGamepadAxis(g_gamepad, SDL_GAMEPAD_AXIS_RIGHTY);
    for (index = 0; index < 4; ++index) {
      if (SDL_GetGamepadButton(g_gamepad, kFaceButtons[index])) {
        buttons |= (uint8_t)(1u << index);
      }
    }
  } else if (g_stick != 0) {
    int count = SDL_GetNumJoystickAxes(g_stick);

    for (index = 0; index < 4 && index < count; ++index) {
      axes[index] = SDL_GetJoystickAxis(g_stick, index);
      present |= (uint8_t)(1u << index);
    }
    count = SDL_GetNumJoystickButtons(g_stick);
    for (index = 0; index < 4 && index < count; ++index) {
      if (SDL_GetJoystickButton(g_stick, index)) {
        buttons |= (uint8_t)(1u << index);
      }
    }
  }
  if (buttons != 0) {
    PassAltOn();
  }
  SDL_LockMutex(g_shared.lock);
  g_shared.pad_present = present;
  memcpy(g_shared.pad_axes, axes, sizeof(axes));
  g_shared.pad_buttons = buttons;
  SDL_UnlockMutex(g_shared.lock);
}

// Opens the first gamepad and the first other joystick, unless one of the kind
// is open. A second one takes over when the first is unplugged.
static void OpenSticks(void) {
  int count = 0;
  int index;
  SDL_JoystickID *ids = SDL_GetJoysticks(&count);

  for (index = 0; ids != 0 && index < count; ++index) {
    if (SDL_IsGamepad(ids[index])) {
      if (g_gamepad == 0) {
        g_gamepad = SDL_OpenGamepad(ids[index]);
      }
    } else if (g_stick == 0) {
      g_stick = SDL_OpenJoystick(ids[index]);
    }
  }
  SDL_free(ids);
  UpdateStick();
}

// The mouse buttons as MachineMouse wants them.
static uint8_t MouseButtons(SDL_MouseButtonFlags state) {
  return (uint8_t)(((state & SDL_BUTTON_LMASK) ? 1 : 0) |
                   ((state & SDL_BUTTON_RMASK) ? 2 : 0));
}

// Gives the mouse to the game, or takes it away. While the game has it, the
// pointer is hidden and cannot leave the window, so the title says how to get
// it back. SDL also gives it back while another window is in front.
static void CaptureMouse(uint8_t capture) {
  g_capture_mouse = capture;
  SDL_SetWindowRelativeMouseMode(g_window, capture != 0);
  SDL_SetWindowTitle(g_window, capture
                                   ? "F29 Retaliator - Ctrl+F10 frees the mouse"
                                   : "F29 Retaliator");
  if (!capture) {
    // The game does not hear of a button that is let go of from now on.
    SDL_LockMutex(g_shared.lock);
    g_shared.mouse_buttons = 0;
    g_shared.mouse_dirty = 1;
    SDL_UnlockMutex(g_shared.lock);
  }
}

// SDL calls this first: takes the options, opens the window and the sound
// device, and starts the game's thread.
SDL_AppResult SDL_AppInit(void **appstate, int argc, char *argv[]) {
  HostOptions options;
  const char *value;
  int scale = 3;
  int height = 240;
  uint8_t fullscreen = 0;
  uint8_t mouse = 1;
  SDL_AudioSpec spec = {SDL_AUDIO_S16, 1, kAudioRate};

  (void)appstate;
  if (HostShowHelp(argc, argv)) {
    return SDL_APP_SUCCESS;
  }
  options.argc = argc;
  options.argv = argv;
  while ((value = HostTakeOption(&options, "--scale")) != 0) {
    scale = atoi(value);
  }
  while (HostTakeOption(&options, "--fullscreen") != 0) {
    fullscreen = 1;
  }
  while (HostTakeOption(&options, "--square") != 0) {
    height = kVgaHeight;
  }
  while ((value = HostTakeOption(&options, "--mouse")) != 0) {
    mouse = strcmp(value, "off") != 0;
  }
  if (scale < 1 || scale > 16) {
    scale = 3;
  }
  g_argc = options.argc;
  g_argv = options.argv;

  SDL_SetAppMetadata("F29 Retaliator", 0, 0);
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return SDL_APP_FAILURE;
  }
  // The game can be played without these two.
  if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
    fprintf(stderr, "No sound: %s\n", SDL_GetError());
  }
  if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
    fprintf(stderr, "No joystick: %s\n", SDL_GetError());
  }
  if (!SDL_CreateWindowAndRenderer(
          "F29 Retaliator", kVgaWidth * scale, height * scale,
          SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
              (fullscreen ? SDL_WINDOW_FULLSCREEN : 0),
          &g_window, &g_renderer)) {
    fprintf(stderr, "SDL_CreateWindowAndRenderer: %s\n", SDL_GetError());
    return SDL_APP_FAILURE;
  }
  // Pictures are shown at the pace of the real display. The game goes at that
  // of the emulated one.
  SDL_SetRenderVSync(g_renderer, 1);
  SDL_SetRenderLogicalPresentation(g_renderer, kVgaWidth, height,
                                   SDL_LOGICAL_PRESENTATION_LETTERBOX);
  g_texture =
      SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_XRGB8888,
                        SDL_TEXTUREACCESS_STREAMING, kVgaWidth, kVgaHeight);
  if (g_texture == 0) {
    fprintf(stderr, "SDL_CreateTexture: %s\n", SDL_GetError());
    return SDL_APP_FAILURE;
  }
  // How to enlarge the picture. If a pixel of the game does not come out as a
  // whole number of pixels on the display, as with 200 rows stretched to 4:3,
  // PIXELART blends only the edges between them, and all rows look equally
  // high. SDL before 3.4 does not have it, and some rows are higher there.
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (!SDL_SetTextureScaleMode(g_texture, SDL_SCALEMODE_PIXELART))
#endif
  {
    SDL_SetTextureScaleMode(g_texture, SDL_SCALEMODE_NEAREST);
  }
  // The system may refuse the full screen, and then the pointer stays.
  if (fullscreen && SDL_SyncWindow(g_window) &&
      (SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN) != 0) {
    SDL_HideCursor();
  }
  // Without a sound device the game runs in silence.
  g_audio =
      SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, 0, 0);
  if (g_audio != 0) {
    SDL_AudioSpec device;
    int device_frames = 0;

    if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(g_audio), &device,
                                 &device_frames) &&
        device.freq > 0) {
      int frames = (int)((int64_t)device_frames * kAudioRate / device.freq);

      if (2 * frames > g_audio_target) {
        g_audio_target = 2 * frames;
      }
    }
    SDL_ResumeAudioStreamDevice(g_audio);
  }

  g_shared.lock = SDL_CreateMutex();
  g_frame_event = SDL_RegisterEvents(2);
  g_ended_event = g_frame_event + 1;
  if (g_shared.lock == 0 || g_frame_event == 0) {
    fprintf(stderr, "SDL: %s\n", SDL_GetError());
    return SDL_APP_FAILURE;
  }
  if (mouse) {
    CaptureMouse(1);
  }
  // Have SDL_AppIterate called only after an event, not all the time.
  SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "waitevent");
  g_needs_present = 1;
  // Before the game starts, because it gives up a joystick that does not
  // answer the first time.
  OpenSticks();
  g_game = SDL_CreateThread(RunGame, "game", 0);
  if (g_game == 0) {
    fprintf(stderr, "SDL_CreateThread: %s\n", SDL_GetError());
    return SDL_APP_FAILURE;
  }
  return SDL_APP_CONTINUE;
}

// SDL calls this for each event.
SDL_AppResult SDL_AppEvent(void *appstate, SDL_Event *event) {
  (void)appstate;
  if (event->type == g_ended_event) {
    if (g_error[0] != '\0') {
      SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "F29 Retaliator", g_error,
                               g_window);
    }
    return g_exit_code == 0 ? SDL_APP_SUCCESS : SDL_APP_FAILURE;
  }
  switch (event->type) {
    case SDL_EVENT_QUIT:
      // The game ends when it next looks for input, and g_ended_event follows.
      SDL_LockMutex(g_shared.lock);
      g_shared.quit = 1;
      SDL_UnlockMutex(g_shared.lock);
      break;
    case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
      SDL_HideCursor();
      break;
    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
      SDL_ShowCursor();
      break;
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
      g_needs_present = 1;
      break;
    case SDL_EVENT_KEY_DOWN:
      if (event->key.scancode == SDL_SCANCODE_RETURN &&
          (event->key.mod & SDL_KMOD_ALT) != 0) {
        if (!event->key.repeat) {
          SDL_SetWindowFullscreen(g_window, (SDL_GetWindowFlags(g_window) &
                                             SDL_WINDOW_FULLSCREEN) == 0);
        }
        break;
      }
      if (event->key.scancode == SDL_SCANCODE_F10 &&
          (event->key.mod & SDL_KMOD_CTRL) != 0) {
        if (!event->key.repeat) {
          CaptureMouse(!g_capture_mouse);
        }
        break;
      }
      QueueKey(&event->key);
      break;
    case SDL_EVENT_KEY_UP:
      QueueKey(&event->key);
      break;
    case SDL_EVENT_MOUSE_MOTION:
      // The pointer may pass over the window while another one is in front.
      if (g_capture_mouse &&
          (SDL_GetWindowFlags(g_window) & SDL_WINDOW_INPUT_FOCUS) != 0) {
        SDL_LockMutex(g_shared.lock);
        g_shared.mouse_dx += event->motion.xrel;
        g_shared.mouse_dy += event->motion.yrel;
        g_shared.mouse_buttons = MouseButtons(event->motion.state);
        g_shared.mouse_dirty = 1;
        SDL_UnlockMutex(g_shared.lock);
      }
      break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
      if (g_capture_mouse) {
        PassAltOn();
        SDL_LockMutex(g_shared.lock);
        g_shared.mouse_buttons = MouseButtons(SDL_GetMouseState(0, 0));
        g_shared.mouse_dirty = 1;
        SDL_UnlockMutex(g_shared.lock);
      }
      break;
    // SDL reports a gamepad as a joystick too.
    case SDL_EVENT_JOYSTICK_ADDED:
      OpenSticks();
      break;
    case SDL_EVENT_GAMEPAD_REMOVED:
      if (g_gamepad != 0 &&
          SDL_GetGamepadID(g_gamepad) == event->gdevice.which) {
        SDL_CloseGamepad(g_gamepad);
        g_gamepad = 0;
      }
      OpenSticks();
      break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
      UpdateStick();
      break;
    case SDL_EVENT_JOYSTICK_REMOVED:
      if (g_stick != 0 && SDL_GetJoystickID(g_stick) == event->jdevice.which) {
        SDL_CloseJoystick(g_stick);
        g_stick = 0;
      }
      OpenSticks();
      break;
    case SDL_EVENT_JOYSTICK_AXIS_MOTION:
      if (g_stick != 0 && g_gamepad == 0 &&
          SDL_GetJoystickID(g_stick) == event->jaxis.which) {
        UpdateStick();
      }
      break;
    case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
    case SDL_EVENT_JOYSTICK_BUTTON_UP:
      if (g_stick != 0 && g_gamepad == 0 &&
          SDL_GetJoystickID(g_stick) == event->jbutton.which) {
        UpdateStick();
      }
      break;
    default:
      break;
  }
  return SDL_APP_CONTINUE;
}

// SDL calls this after events: shows the newest picture, if there is one that
// has not been shown. Showing it waits for the display. If the game is faster,
// the pictures in between are left out.
SDL_AppResult SDL_AppIterate(void *appstate) {
  uint8_t fresh;

  (void)appstate;
  // Before the picture is taken, so that a newer one sends an event again.
  SDL_SetAtomicInt(&g_wake_pending, 0);
  // Only copy the picture while the lock is held, so that the game does not
  // have to wait for the graphics card.
  SDL_LockMutex(g_shared.lock);
  fresh = g_shared.frame_serial != g_shown_serial;
  if (fresh) {
    memcpy(g_shown_frame, g_shared.frame, sizeof(g_shown_frame));
    g_shown_serial = g_shared.frame_serial;
  }
  SDL_UnlockMutex(g_shared.lock);
  if (fresh) {
    SDL_UpdateTexture(g_texture, 0, g_shown_frame,
                      kVgaWidth * (int)sizeof(uint32_t));
  }
  if (fresh || g_needs_present) {
    g_needs_present = 0;
    SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 255);
    SDL_RenderClear(g_renderer);
    SDL_RenderTexture(g_renderer, g_texture, 0, 0);
    SDL_RenderPresent(g_renderer);
  }
  return SDL_APP_CONTINUE;
}

// SDL calls this last: makes sure that the game has ended and closes
// everything. If the game ran, the process ends here with the game's exit
// code, because SDL itself would only make it 0 or 1.
void SDL_AppQuit(void *appstate, SDL_AppResult result) {
  uint8_t game_ran = g_game != 0;

  (void)appstate;
  (void)result;
  if (g_game != 0) {
    SDL_LockMutex(g_shared.lock);
    g_shared.quit = 1;
    SDL_UnlockMutex(g_shared.lock);
    SDL_WaitThread(g_game, 0);
    g_game = 0;
  }
  if (g_gamepad != 0) {
    SDL_CloseGamepad(g_gamepad);
    g_gamepad = 0;
  }
  if (g_stick != 0) {
    SDL_CloseJoystick(g_stick);
    g_stick = 0;
  }
  if (g_audio != 0) {
    SDL_DestroyAudioStream(g_audio);
    g_audio = 0;
  }
  if (g_texture != 0) {
    SDL_DestroyTexture(g_texture);
    g_texture = 0;
  }
  if (g_renderer != 0) {
    SDL_DestroyRenderer(g_renderer);
    g_renderer = 0;
  }
  if (g_window != 0) {
    SDL_DestroyWindow(g_window);
    g_window = 0;
  }
  if (g_shared.lock != 0) {
    SDL_DestroyMutex(g_shared.lock);
    g_shared.lock = 0;
  }
  if (game_ran) {
    SDL_Quit();
    exit(g_exit_code);
  }
}
