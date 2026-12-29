// i_input.c: Keeps track of the keys that are held, turns scancodes into key
// codes, and turns joystick times into stick positions (i_input.h,
// i_local.h). Nothing here touches the emulated machine, except that
// KeyboardAnyKeyPressed lets its time pass. The interrupt handlers and the
// reading of the joystick are in i_irq.c and call this.

#include "i_input.h"

#include "m_math.h"
#include "i_machine.h"
#include "i_local.h"

InputState g_input_state;

// asm: JoystickAxes 2c0f..2c17
// All four axes on, the sticks in the centre, no centre measured yet.
JoystickState g_joystick = {
    0x0f,
    {0, 0, 0, 0},
    {kJoystickDefaultCentre, kJoystickDefaultCentre, kJoystickDefaultCentre,
     kJoystickDefaultCentre}};

// The code of each key, by scancode, without and with Shift. The keyboard is
// the British one. A key that types a character has its ASCII code (the
// pound sign is 0x9c, as in DOS). Esc and the keypad have the codes of Ctrl and
// a letter (i_input.h has those of the arrows without Shift). The other codes
// are the game's own:
//   0x80..0x8b  F1..F12              0x8c  Num Lock     0xfb  Ctrl
//   0x90..0x9b  the same with Shift  0x8d  Caps Lock    0xfc  Alt
//   0x8f        keypad 5             0x8e  Scroll Lock  0xfd  left Shift
//   0xff        no key                                  0xfe  right Shift
// (KbScancodeUnshifted 2d8d, KbScancodeShifted 2de6.)
static const uint8_t KbScancodeUnshifted[0x59] = {
    // 0x00: none, Esc, 1 2 3 4 5 6
    0xff, 0x11, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36,
    // 0x08: 7 8 9 0 - =, Backspace, Tab
    0x37, 0x38, 0x39, 0x30, 0x2d, 0x3d, 0x08, 0x09,
    // 0x10: q w e r t y u i
    0x71, 0x77, 0x65, 0x72, 0x74, 0x79, 0x75, 0x69,
    // 0x18: o p [ ], Enter, Ctrl, a s
    0x6f, 0x70, 0x5b, 0x5d, 0x0d, 0xfb, 0x61, 0x73,
    // 0x20: d f g h j k l ;
    0x64, 0x66, 0x67, 0x68, 0x6a, 0x6b, 0x6c, 0x3b,
    // 0x28: ' `, left Shift, # z x c v
    0x27, 0x60, 0xfd, 0x23, 0x7a, 0x78, 0x63, 0x76,
    // 0x30: b n m , . /, right Shift, keypad *
    0x62, 0x6e, 0x6d, 0x2c, 0x2e, 0x2f, 0xfe, 0x2a,
    // 0x38: Alt, Space, Caps Lock, F1..F5
    0xfc, 0x20, 0x8d, 0x80, 0x81, 0x82, 0x83, 0x84,
    // 0x40: F6..F10, Num Lock, Scroll Lock, Home
    0x85, 0x86, 0x87, 0x88, 0x89, 0x8c, 0x8e, 0x0b,
    // 0x48: Up, PgUp, keypad -, Left, keypad 5, Right, keypad +, End
    0x05, 0x12, 0x2d, 0x13, 0x8f, 0x04, 0x2b, 0x0c,
    // 0x50: Down, PgDn, Ins, Del, none, none, \ F11
    0x18, 0x03, 0x16, 0x07, 0xff, 0xff, 0x5c, 0x8a,
    // 0x58: F12
    0x8b};

static const uint8_t KbScancodeShifted[0x59] = {
    // 0x00: none, Esc, ! " pound $ % ^
    0xff, 0x11, 0x21, 0x22, 0x9c, 0x24, 0x25, 0x5e,
    // 0x08: & * ( ) _ +, Backspace, Tab
    0x26, 0x2a, 0x28, 0x29, 0x5f, 0x2b, 0x08, 0x0a,
    // 0x10: Q W E R T Y U I
    0x51, 0x57, 0x45, 0x52, 0x54, 0x59, 0x55, 0x49,
    // 0x18: O P { }, Enter, Ctrl, A S
    0x4f, 0x50, 0x7b, 0x7d, 0x0d, 0xfb, 0x41, 0x53,
    // 0x20: D F G H J K L :
    0x44, 0x46, 0x47, 0x48, 0x4a, 0x4b, 0x4c, 0x3a,
    // 0x28: @, the ` key (Shift-F12's code), left Shift, ~ Z X C V
    0x40, 0x9b, 0xfd, 0x7e, 0x5a, 0x58, 0x43, 0x56,
    // 0x30: B N M < > ?, right Shift, keypad *
    0x42, 0x4e, 0x4d, 0x3c, 0x3e, 0x3f, 0xfe, 0x2a,
    // 0x38: Alt, Space, Caps Lock, F1..F5
    0xfc, 0x20, 0x8d, 0x90, 0x91, 0x92, 0x93, 0x94,
    // 0x40: F6..F10, Num Lock, Scroll Lock, Home
    0x95, 0x96, 0x97, 0x98, 0x99, 0x8c, 0x8e, 0x0b,
    // 0x48: Up, PgUp, keypad -, Left, keypad 5, Right, keypad +, End
    0x12, 0x12, 0x2d, 0x01, 0x8f, 0x06, 0x2b, 0x0c,
    // 0x50: Down, PgDn, Ins, Del, none, none, | F11
    0x03, 0x03, 0x16, 0x07, 0xff, 0xff, 0x7c, 0x9a,
    // 0x58: F12
    0x9b};

// The codes of the keypad with Ctrl, from scancode 0x47 on.
static const uint8_t KbCtrlKeypadCodes[11] = {
    0x14, 0x14, 0x14, 0x2d,  // Home, Up, PgUp, -
    0x01, 0x8f, 0x06, 0x2b,  // Left, 5, Right, +
    0x02, 0x02, 0x02};       // End, Down, PgDn

// asm: KbCheckLetter 2ad7..2ae3
// Whether `value` is an ASCII letter of either case.
static inline uint8_t IsLetter(uint8_t value) {
  value = (value & 0xdf) - 'A';
  return value < 26;
}

void TimerStateInitialize(TimerState *state) {
  state->interrupt_count = 0;
  state->GameTickLow = 0;
  state->GameTickHi = 0;
  state->game_tick_periods_elapsed_pending = 0;
  state->Tick5Counter = 1;
  state->GameTickStep = 1;
  state->VoiceTickInhibit = 1;
}

void InputStateInitialize(InputState *state) {
  uint16_t index;

  for (index = 0; index < KEYBOARD_KEYS_DOWN_BYTES; ++index) {
    state->KbKeysDown[index] = 0;
  }
  state->KbLastScancodeLatch = KEYBOARD_NO_KEY;
  state->MouseX = 0;
  state->MouseY = 0;
  state->MouseButtonState = 0;
  state->JoystickButtonState = kJoystickButtonsUnread;
}

// asm: KbIsr 2b58..2bda
void KeyboardHandleScanCode(InputState *state, uint16_t scan_code) {
  static const uint8_t PixelMaskTable[8] = {
      0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01};
  uint16_t bucket = (scan_code >> 3) & 0x0f;
  uint8_t mask = PixelMaskTable[scan_code & 7];

  if ((scan_code & 0x80) == 0) {
    state->KbKeysDown[bucket] |= mask;
    state->KbLastScancodeLatch = scan_code;
  } else {
    state->KbKeysDown[bucket] &= (uint8_t)~mask;
  }
  // The buttons of the Amstrad PC1512's mouse arrive as the scancodes 0x7d
  // and 0x7e. Their low two bits are the bit of MouseButtonState.
  if ((scan_code & 0x7f) >= 0x7d && (scan_code & 0x7f) < 0x7f) {
    mask = scan_code & 3;
    if ((scan_code & 0x80) == 0) {
      state->MouseButtonState |= mask;
    } else {
      state->MouseButtonState &= (uint8_t)~mask;
    }
  }
}

// asm: ReadKeyboardInput 2a5c..2a94
// asm: KbApplyCapsAndCtrl 2a94..2ab2
// asm: KbTranslateCtrlSpecialKey 2ab2..2ac6
// asm: KbTranslateCtrlKeypad 2ac6..2ad7
// Shift chooses the table, and then Ctrl may change the code. It turns A..Z
// into 1..26 and F1..F12 into 0xa0..0xab, whether Shift is held or not, and
// gives the keypad codes of its own. Other keys stay as they are with Ctrl.
// Ctrl pressed alone also gets the code of Ctrl-F12, 0xab.
//
// Caps Lock is a key like any other, 0x8d, and does not change the letters. The
// original has code that switches its lamp and swaps the case, but Main turns
// that off by patching the key's code (Smc_CapsLockKeyCode).
uint8_t ReadKeyboardInput(InputState *state) {
  const uint8_t *table = KbScancodeUnshifted;
  uint16_t scan_code;
  uint8_t translated;

  // The left and the right Shift key.
  if (KEY_IS_DOWN(state, kScancodeLeftShift) != 0 ||
      KEY_IS_DOWN(state, kScancodeRightShift) != 0) {
    table = KbScancodeShifted;
  }

  scan_code = state->KbLastScancodeLatch;
  state->KbLastScancodeLatch = KEYBOARD_NO_KEY;
  if (scan_code >= 0x59) {
    return KEYBOARD_NO_KEY;
  }

  translated = table[scan_code];
  if (KEY_IS_DOWN(state, kScancodeCtrl) != 0) {
    if (IsLetter(translated)) {
      return ((translated & 0xdf) - 'A') + 1;
    }
    if (translated < 0x80) {
      if ((uint8_t)(scan_code - 0x47) < 0x0b) {
        return KbCtrlKeypadCodes[scan_code - 0x47];
      }
      return translated;
    }
    // 0x80..0x8b and, with Shift, 0x90..0x9b are F1..F12.
    if ((translated & 0x0f) < 12) {
      return (translated & 0x0f) + 0xa0;
    }
  }
  return translated;
}

// asm: WaitForAllKeysUp 2ae3..2af9
uint8_t KeyboardAnyKeyPressed(const InputState *state) {
  uint16_t index;

  MachineService();
  for (index = 0; index < KEYBOARD_KEYS_DOWN_BYTES; ++index) {
    if (state->KbKeysDown[index] != 0) {
      return 1;
    }
  }
  return 0;
}

// asm: StoreJoystickAxes 2ccb..2cff
// The times come in as what was left of kJoystickRange, so subtracting them
// from it gives the counts that the axis took. An axis with no time (0)
// comes out as a stick pushed hard to one side.
void StoreJoystickAxes(const uint16_t times[4]) {
  uint16_t index;

  for (index = 0; index < 4; ++index) {
    int16_t centre = g_joystick.Centres[index];
    int16_t reading = SubI16(kJoystickRange - times[index], centre);

    g_joystick.Axes[index] = reading < centre ? reading : centre;
  }
}

// asm: SetMissingJoystickCentres 2bda..2c0f
void SetMissingJoystickCentres(uint8_t axes) {
  uint16_t index;

  for (index = 0; index < 4; ++index) {
    int16_t time;

    if ((axes & 1) == 0 ||
        g_joystick.Centres[index] != kJoystickDefaultCentre) {
      goto advance_axis;
    }
    // Axes[] is relative to the default centre, so adding that gives the
    // counts back.
    time = AddI16(g_joystick.Axes[index], kJoystickDefaultCentre);
    if (time >= 16) {
      g_joystick.Centres[index] = time;
      g_joystick.Axes[index] = 0;
    }
  advance_axis:
    axes >>= 1;
  }
}

// asm: ResetJoystickCentres 2c17..2c27
void ResetJoystickCentres(void) {
  uint16_t index;

  for (index = 0; index < 4; ++index) {
    g_joystick.Centres[index] = kJoystickDefaultCentre;
  }
}

// asm: EnableJoystickPolling 2c2c..2c37
void SetJoystickState(uint16_t state) {
  g_input_state.JoystickButtonState = (uint8_t)state;
  g_joystick.AxisMask = state >> 8;
}

void EnableJoystickPolling(void) {
  SetJoystickState(0x0f00 | kJoystickButtonsUnread);
}

// asm: DisableJoystickIfNoCarry 2c27..2c2c
void DisableJoystickIfNoCarry(uint8_t carry) {
  if (!carry) {
    SetJoystickState(0);
  }
}
