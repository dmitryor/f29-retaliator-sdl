// i_input.h: What the player is doing with the keyboard, the mouse and the
// joystick, and the counters of the game clock. The interrupt handlers of
// i_irq.c fill these in and the game reads them. They change only while the
// game is in a call to the emulated machine (i_machine.h).
//
// The fields with capitals in their names have the names of the original's
// variables.
#ifndef RETAL_I_INPUT_H
#define RETAL_I_INPUT_H

#include <stdint.h>

// No key: what ReadKeyboardInput returns, and what the last scancode is, if
// nothing has been pressed since the last look.
#define KEYBOARD_NO_KEY 0xff

// The codes of the keys that do not type a character (all of them are in the
// tables of i_input.c). The arrow keys and Esc have the codes of Ctrl and a
// letter: Up is Ctrl-E, Down Ctrl-X, Left Ctrl-S and Right Ctrl-D, as in the
// word processors of the time, and Esc is Ctrl-Q.
enum {
  kKeyRight = 0x04,
  kKeyUp = 0x05,
  kKeyBackspace = 0x08,
  kKeyEnter = 0x0d,
  kKeyEscape = 0x11,
  kKeyLeft = 0x13,
  kKeyDown = 0x18,
  kKeyF1 = 0x80,  // F1..F12 are 0x80..0x8b
  kKeyF5 = 0x84,
  kKeyF10 = 0x89,
  kKeyF11 = 0x8a,
  kKeyF12 = 0x8b,
  kKeyShiftF1 = 0x90  // and with Shift 0x90..0x9b
};

// The size of KbKeysDown: a bit for each of the scancodes 0..0x7f.
#define KEYBOARD_KEYS_DOWN_BYTES 16

// The counters of the timer interrupt. It comes 500 times a second, and
// every fifth one moves the game clock on by a tick, 100 times a second.
typedef struct TimerState {
  // Interrupts since the start, in 16 bits (they wrap after 131 seconds).
  uint16_t interrupt_count;
  // The game clock in ticks of 10 ms, low and high word.
  uint16_t GameTickLow;
  uint16_t GameTickHi;
  // Which bits of GameTickLow have changed since the game last took this
  // (IrqServicesTakeGameTickPeriodsElapsed). Bit n changes every 2^n ticks,
  // so it tells the game that work due that often is due again. In a slow
  // frame such work is done once, however often it was due.
  uint16_t game_tick_periods_elapsed_pending;
  // Interrupts left until the next tick, 5 down to 1.
  uint8_t Tick5Counter;
  // What a tick adds to the clock: 1, or 0 while the game is paused.
  // (Smc_GameTickStep, f89b.)
  uint8_t GameTickStep;
  // The music plays only while this is 0. It counts the reasons to hold the
  // music: 1 from the start until the sound driver is loaded, and 1 during a
  // flight. Bit 7 (kVoiceTickBusy) is set while the driver is working on the
  // music.
  // (Smc_VoiceTickInhibit, f8ba.)
  uint8_t VoiceTickInhibit;
} TimerState;

enum {
  kVoiceTickBusy = 0x80
};

// The keyboard, the mouse, and the buttons of the joystick. (KbKeysDown to
// KbLastScancodeLatch, 2e4a.)
typedef struct InputState {
  // Which keys are held. The key with scancode n is the bit 0x80 >> (n & 7)
  // of byte n >> 3, which KEY_IS_DOWN looks up.
  uint8_t KbKeysDown[KEYBOARD_KEYS_DOWN_BYTES];
  // The scancode of the key pressed last, or KEYBOARD_NO_KEY once it has
  // been read. Keys are not queued: a second one replaces the first.
  uint8_t KbLastScancodeLatch;
  // How far the mouse has moved since the start, in counts of the mouse.
  // MouseX grows to the right and MouseY away from the player. Both wrap, so
  // only the change since an earlier look means anything.
  int16_t MouseX;
  int16_t MouseY;
  // The mouse buttons: bit 1 left, bit 0 right.
  uint8_t MouseButtonState;
  // The buttons of joystick A in bits 0 and 1, and of joystick B in 2 and 3.
  // A button counts only while the axis of the same number is in AxisMask.
  // Bit 7 (kJoystickButtonsUnread) means that the joystick has not been read
  // since it was turned on, so the other bits say nothing yet.
  uint8_t JoystickButtonState;
} InputState;

// Nonzero while the key with this scancode is held.
#define KEY_IS_DOWN(state, scancode) \
  ((state)->KbKeysDown[(scancode) >> 3] & (0x80 >> ((scancode) & 7)))

// The scancodes of the keys that change what another key does.
enum {
  kScancodeCtrl = 0x1d,
  kScancodeLeftShift = 0x2a,
  kScancodeRightShift = 0x36,
  kScancodeAlt = 0x38
};

// The sticks of the joysticks. The hardware cannot say where a stick is. It
// can only be timed: the further the stick is to the right or towards the
// player, the longer a bit stays on. So all positions below are times, in
// counts of the timer chip. It counts by twos here, so 12288 are 5 ms.
typedef struct JoystickState {
  // The axes in use: bits 0 and 1 are joystick A sideways and forward, which
  // the game steers with. Bits 2 and 3 are joystick B, which steers nothing.
  // ReadGameportInput takes out the axes that do not answer.
  uint8_t AxisMask;
  // Where each stick is: 0 in the centre, and up to the value of its centre
  // either way.
  int16_t Axes[4];
  // The time that each axis takes with the stick at rest. It is
  // kJoystickDefaultCentre until SetMissingJoystickCentres has measured it.
  int16_t Centres[4];
} JoystickState;

enum {
  // Half the longest time, 2.6 ms. In `Centres` it also means "not measured
  // yet", so an axis that measures exactly this is measured again.
  // (JoystickDefaultCentre, equates.inc.)
  kJoystickDefaultCentre = 6144,
  // The longest an axis is waited for, 5 ms. After that it counts as not
  // there. (JoystickTimeoutCounts, equates.inc.)
  kJoystickRange = 12288,
  kJoystickButtonsUnread = 0x80
};

extern InputState g_input_state;
extern JoystickState g_joystick;

// Whether any key is held.
uint8_t KeyboardAnyKeyPressed(const InputState *state);

// Takes the place where the stick is now as its centre, for the axes in
// `axes` (bits as in AxisMask) that have none yet. The player has to let go
// of the stick for this. An axis with less than 0x10 counts is left alone,
// because that is too short to be a real reading.
void SetMissingJoystickCentres(uint8_t axes);

// Forgets the centres of the sticks, so that the next
// SetMissingJoystickCentres takes them again. Part of the J key.
void ResetJoystickCentres(void);

// Sets JoystickButtonState from the low byte of `state` and AxisMask from
// the high byte. With 0 in the high byte the joystick is off.
void SetJoystickState(uint16_t state);

// Turns the joystick on, with all four axes. The next ReadGameportInput
// drops the axes that are not there.
void EnableJoystickPolling(void);

// Turns the joystick off, unless `carry` is nonzero. A flight that was
// started with a key or the mouse, not with a joystick button, is flown
// without the joystick. (`carry` was the processor's carry flag.)
void DisableJoystickIfNoCarry(uint8_t carry);

#endif  // RETAL_I_INPUT_H
