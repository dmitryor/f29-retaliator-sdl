// i_irq.c: Input and timing (i_irq.h): the timer interrupt, and what the
// host reports of the keyboard, the mouse and the joystick. What the keys and
// the joystick times mean is worked out in i_input.c.

#include "i_irq.h"

#include "m_math.h"
#include "m_sfx.h"
#include "i_input.h"
#include "i_machine.h"
#include "i_local.h"

static uint8_t g_installed;
static TimerState g_timer_state;

// The joystick as the host last reported it (MachineJoystick, i_host.h).
static uint8_t g_stick_axes;
static int16_t g_stick_position[4];
static uint8_t g_stick_buttons;

void MachineJoystick(uint8_t axes_present, const int16_t axes[4],
                     uint8_t buttons) {
  uint8_t index;

  g_stick_axes = axes_present & 0x0f;
  for (index = 0; index < 4; ++index) {
    g_stick_position[index] = axes[index];
  }
  g_stick_buttons = buttons & 0x0f;
}

// Stores the joystick buttons. A button counts only while the axis with its
// number is in use. (StoreJoystickButtons, 2d0c.)
static inline void StoreJoystickButtons(void) {
  g_input_state.JoystickButtonState = g_stick_buttons & g_joystick.AxisMask;
}

// Reads the joystick buttons again, so that they are at most 20 ms old when the
// game looks at them. ReadGameportInput has to run first, to find out which
// axes, and so which buttons, there are. (PollAmstradMouseOrButtons, 2d1a.)
static inline void PollAmstradMouseOrButtons(void) {
  if ((g_input_state.JoystickButtonState & kJoystickButtonsUnread) == 0) {
    StoreJoystickButtons();
  }
}

// The timer interrupt, 500 times a second. Each one moves the sound effects
// on. Every fifth one is a tick of the game clock, and on the odd ticks, 50
// times a second, it also reads the joystick buttons and plays the music.
// (Int08hTimerHandler, f87e.)
static void TimerInterruptHandler(void) {
  g_sfx_driver_far_ptr(kSfxServiceCueTones, 0);
  if (TimerStateAdvance(&g_timer_state) &&
      (g_timer_state.GameTickLow & 1) != 0) {
    PollAmstradMouseOrButtons();
    if (g_timer_state.VoiceTickInhibit == 0) {
      g_timer_state.VoiceTickInhibit |= kVoiceTickBusy;
      g_sfx_driver_far_ptr(kSfxTickVoices, 0);
      g_timer_state.VoiceTickInhibit = 0;
    }
  }
}

// The keyboard interrupt, at each press and each release of a key. A release
// is the scancode with bit 7 set, as a PC's keyboard sends it. The keyboard
// belongs to the game only from IrqServicesInitialize to IrqServicesShutdown.
// (KbIsr, 2b58.)
void MachineKey(uint8_t make_code, uint8_t down) {
  if (!g_installed) {
    return;
  }
  KeyboardHandleScanCode(&g_input_state,
                         (uint8_t)((make_code & 0x7f) | (down ? 0 : 0x80)));
}

// On a PC this times how long a bit stays on for each axis (i_input.h). Here
// the times are made up from the positions that the host reports. `times` has
// what is left of kJoystickRange when the bit goes off: 1 less than half of it
// with the stick at rest, 2 with the stick fully to the right or towards the
// player, and 0x2fff at the other end. An axis that the host's joystick does
// not have keeps 0 and goes out of AxisMask, like one that does not answer on
// a PC. (ReadGameportInput, 2c37.)
void ReadGameportInput(void) {
  uint16_t times[4] = {0, 0, 0, 0};
  uint8_t pending = g_joystick.AxisMask;
  uint8_t index;

  MachineService();
  if (pending != 0) {
    StoreJoystickButtons();
  }
  for (index = 0; index < 4; ++index) {
    uint8_t bit = (uint8_t)(1u << index);

    if ((pending & bit) && (g_stick_axes & bit)) {
      int32_t left = kJoystickDefaultCentre - (int32_t)g_stick_position[index] *
                                                  (kJoystickRange / 2 - 1) /
                                                  32768;

      // The time of a stick at rest becomes its centre
      // (SetMissingJoystickCentres). kJoystickDefaultCentre would count as not
      // measured, and then the first place that the stick is moved to becomes
      // the centre. On a PC a stick hardly ever gives exactly that time, but
      // here most do.
      if (left == kJoystickDefaultCentre) {
        --left;
      }
      times[index] = (uint16_t)left;
      pending &= (uint8_t)~bit;
    }
  }
  StoreJoystickAxes(times);
  g_joystick.AxisMask ^= pending;
  g_input_state.JoystickButtonState &= g_joystick.AxisMask;
}

// The mouse buttons at the last packet. (@@Smc_Ps2LastButtons, 299a.)
static uint8_t g_ps2_buttons;

// `dx` and `dy` are the low 8 bits of signed 9-bit numbers. Their signs are
// in `status`, bit 4 for X and bit 5 for Y. The buttons are in its bits 0
// (left) and 1 (right), the other way round than in MouseButtonState, and
// are stored only when they change. (HandlePs2MouseEvent, 296c.)
void HandlePs2MouseEvent(uint8_t status, uint8_t dx, uint8_t dy) {
  uint8_t buttons;

  g_input_state.MouseY += (status & 0x20) != 0 ? dy | 0xff00 : dy;
  g_input_state.MouseX += (status & 0x10) != 0 ? dx | 0xff00 : dx;
  buttons = status & 3;
  if (buttons != g_ps2_buttons) {
    g_ps2_buttons = buttons;
    g_input_state.MouseButtonState =
        (uint8_t)((g_input_state.MouseButtonState & 0xfc) | (buttons & 1) << 1 |
                  buttons >> 1);
  }
}

// Passes the movement on in the packets that a PS/2 mouse would send. In one
// of these Y grows away from the player, the other way round than on the
// host, and each axis can move by 255 counts at most, so a longer movement
// takes several.
void MachineMouse(int16_t dx, int16_t dy, uint8_t buttons) {
  if (!g_installed) {
    return;
  }
  dy = (int16_t)-dy;
  do {
    int16_t step_x = dx > 255 ? 255 : dx < -255 ? -255 : dx;
    int16_t step_y = dy > 255 ? 255 : dy < -255 ? -255 : dy;
    uint8_t status = (uint8_t)(0x08 | (buttons & 3) | (step_x < 0 ? 0x10 : 0) |
                               (step_y < 0 ? 0x20 : 0));

    HandlePs2MouseEvent(status, (uint8_t)step_x, (uint8_t)step_y);
    dx = (int16_t)(dx - step_x);
    dy = (int16_t)(dy - step_y);
  } while (dx != 0 || dy != 0);
}

void IrqServicesInitialize(void) {
  if (g_installed) {
    return;
  }
  TimerStateInitialize(&g_timer_state);
  InputStateInitialize(&g_input_state);
  MachineSetTimerHandler(TimerInterruptHandler);
  MachineSetTimerDivisor(RETAL_PIT_DIVISOR);
  g_installed = 1;
}

// asm: RestoreBiosVectors f837..f85a
// asm: RestoreBiosTimerRate f85f..f861 -> SetTimerDivisor
void IrqServicesShutdown(void) {
  if (!g_installed) {
    return;
  }
  MachineSetTimerDivisor(0);
  MachineSetTimerHandler(0);
  g_installed = 0;
}

uint8_t IrqServicesAreInstalled(void) {
  return g_installed;
}

void IrqServicesIdle(void) {
  MachineIdle();
}

void IrqServicesSnapshotTimer(TimerState *snapshot) {
  MachineService();
  *snapshot = g_timer_state;
}

uint16_t IrqServicesGameTickLow(void) {
  MachineService();
  return g_timer_state.GameTickLow;
}

void IrqServicesResetGameTick(void) {
  MachineService();
  g_timer_state.GameTickLow = 0;
}

void IrqServicesSetGameTickStep(uint16_t step) {
  g_timer_state.GameTickStep = (uint8_t)step;
}

void IrqServicesInhibitVoiceTick(void) {
  ++g_timer_state.VoiceTickInhibit;
}

void IrqServicesReleaseVoiceTick(void) {
  --g_timer_state.VoiceTickInhibit;
}

uint16_t IrqServicesTakeGameTickPeriodsElapsed(void) {
  uint16_t elapsed;

  MachineService();
  elapsed = g_timer_state.game_tick_periods_elapsed_pending;
  g_timer_state.game_tick_periods_elapsed_pending = 0;
  return elapsed;
}

uint8_t IrqServicesReadKeyboardInput(void) {
  uint8_t value;

  MachineService();
  value = ReadKeyboardInput(&g_input_state);
  return value;
}
