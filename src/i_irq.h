// i_irq.h: Input and timing: the timer interrupt and the game clock, the
// keyboard, the PS/2 mouse, and the reading of the joystick.
#ifndef RETAL_I_IRQ_H
#define RETAL_I_IRQ_H

#include <stdint.h>

#include "i_input.h"

// How often the timer interrupt comes: 1193182 Hz / 2386 is 500 times a
// second. Do not change this alone. It also sets the speed of the game
// clock, which counts every fifth interrupt, and how long a sound effect
// lasts, because the sound driver moves its effects on at each interrupt.
#define RETAL_PIT_DIVISOR 2386

// Starts the timer interrupt and the game clock. From now on the game also
// hears of the keyboard and the mouse. A second call does nothing.
// (HijackIVT, f80e.)
void IrqServicesInitialize(void);

// Stops the timer interrupt, the keyboard and the mouse, and gives the timer
// the rate of the BIOS again. Does nothing if nothing is installed.
void IrqServicesShutdown(void);

// Returns 1 between IrqServicesInitialize and IrqServicesShutdown.
uint8_t IrqServicesAreInstalled(void);

// Copies the timer's counters, all from the same moment.
void IrqServicesSnapshotTimer(TimerState *snapshot);

// The low word of the game clock, in ticks of 10 ms.
uint16_t IrqServicesGameTickLow(void);

// Returns which bits of the game clock have changed since the last call, and
// starts afresh (game_tick_periods_elapsed_pending, i_input.h).
uint16_t IrqServicesTakeGameTickPeriodsElapsed(void);

// Sets the low word of the game clock to 0. The high word stays.
void IrqServicesResetGameTick(void);

// Stops the game clock (0) or lets it run (1).
void IrqServicesSetGameTickStep(uint16_t step);

// Hold the music, and let it go again. These count, so every Inhibit needs
// its Release. The first Release belongs to the hold that is there from the
// start, until the sound driver is loaded.
void IrqServicesInhibitVoiceTick(void);
void IrqServicesReleaseVoiceTick(void);

// Returns the code of the key pressed since the last call (i_input.h), or
// KEYBOARD_NO_KEY.
uint8_t IrqServicesReadKeyboardInput(void);

// For a loop that waits for an interrupt to change something: lets time pass
// until the next interrupt or frame, or for 1 ms (MachineIdle).
void IrqServicesIdle(void);

// Reads the joystick into g_joystick.Axes and JoystickButtonState. An axis
// that the host's joystick does not have is taken out of g_joystick.AxisMask,
// with the button of the same number, until EnableJoystickPolling.
void ReadGameportInput(void);

#endif  // RETAL_I_IRQ_H
